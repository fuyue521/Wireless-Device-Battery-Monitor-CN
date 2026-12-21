// Exercise the production VGN OMNISOUND (ZHOUTING) driver with a simulated HID transport; no
// hardware is opened and no vendor software is involved. Only the lowest HidDev/HidProduct layer
// is replaced; PollVgn, its parsing and the core MakeIdentity are the real production code.
#include "../src/drivers/drivers.h"

#include <cstdio>
#include <string>
#include <vector>

namespace {

int failures = 0;

bool Expect(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++failures;
    }
    return ok;
}

bool ExpectInt(long long actual, long long expected, const char* what) {
    if (actual != expected) {
        std::fprintf(stderr, "FAIL: %s (expected %lld, actual %lld)\n", what, expected, actual);
        ++failures;
        return false;
    }
    return true;
}

constexpr int kOverallBudgetMs = 4000;
constexpr int kExchangeBudgetMs = 800;
// HidDev::SetOutputAndRead sends the output report through a control transfer that HidIoctl bounds
// at 1000 ms, and only then waits up to its timeout argument for the first input report.
constexpr int kSendControlMaxMs = 1000;
constexpr USHORT kVid = 0x372E;
constexpr USHORT kPid = 0x10BB;

struct FakeTransport {
    std::vector<std::vector<BYTE>> replies;  // frames answered in order
    bool openOk = true;
    bool sendFail = false;  // SetOutputAndRead returns -1, like a failed write or no reply
    std::wstring product = L"VGN OMNISOUND (ZHOUTING) 2.4 GHz";
    int flushDelayMs = 0;
    int sendCostMs = 0;    // actual time the internal send control transfer takes (<= 1000 ms)
    int sendDelayMs = 0;   // delay after the send before the first reply is ready (inside the read wait)
    int replyDelayMs = 0;  // same, but takes precedence over sendDelayMs when non-zero
    bool slowNoise = false;  // every read waits out a slice of its timeout and answers noise

    int opens = 0;
    int flushes = 0;
    int sends = 0;
    int reads = 0;
    int closes = 0;
    int productQueries = 0;
    std::vector<std::wstring> openedPaths;
    std::vector<std::vector<BYTE>> sent;
    std::vector<int> sendTimeouts;
    std::vector<int> readTimeouts;
    ULONGLONG openAt = 0;
    ULONGLONG sendAt = 0;
    bool sentAny = false;
};

FakeTransport fake;

void Reset() { fake = FakeTransport(); }

void CheckTimedCall(int timeoutMs, const char* what) {
    if (!ExpectInt(timeoutMs > 0, 1, what)) return;
    const ULONGLONG now = GetTickCount64();
    if (fake.openAt != 0) {
        const long long leftOverall = (long long)kOverallBudgetMs - (long long)(now - fake.openAt);
        Expect((long long)timeoutMs <= leftOverall + 5,
               "timeout does not exceed what is left of the one 4000 ms deadline set before opening");
    }
    if (fake.sentAny) {
        const long long leftExchange = (long long)kExchangeBudgetMs - (long long)(now - fake.sendAt);
        Expect((long long)timeoutMs <= leftExchange + 5,
               "timeout does not exceed what is left of the 800 ms exchange deadline from the first send");
    }
}

void CheckSetOutputAndReadBudget(int timeoutMs) {
    if (fake.openAt == 0) return;
    const ULONGLONG now = GetTickCount64();
    const long long leftOverall = (long long)kOverallBudgetMs - (long long)(now - fake.openAt);
    Expect((long long)timeoutMs + kSendControlMaxMs <= leftOverall + 5,
           "SetOutputAndRead's read wait plus the bounded 1000 ms internal send fits the 4000 ms overall deadline");
}

HidColl Collection(USHORT vid = kVid, USHORT pid = kPid, USHORT page = 0x000C, USHORT usage = 0x0001,
                   USHORT inLen = 32, USHORT outLen = 64, const wchar_t* path = L"vgn-control") {
    HidColl c;
    c.path = path;
    c.vid = vid;
    c.pid = pid;
    c.caps.UsagePage = page;
    c.caps.Usage = usage;
    c.caps.InputReportByteLength = inLen;
    c.caps.OutputReportByteLength = outLen;
    return c;
}

// A reply that carries report ID 0x55 followed by command 0x65 and the percentage.
std::vector<BYTE> Numbered(int percent, size_t len = 32) {
    std::vector<BYTE> r(len, 0);
    if (len > 0) r[0] = 0x55;
    if (len > 1) r[1] = 0x65;
    if (len > 2) r[2] = (BYTE)percent;
    if (len > 3) r[3] = 0x02;
    return r;
}

// A reply without a report ID: the first payload byte is 0x65, then the percentage.
std::vector<BYTE> Unnumbered(int percent, size_t len = 32) {
    std::vector<BYTE> r(len, 0);
    if (len > 0) r[0] = 0x65;
    if (len > 1) r[1] = (BYTE)percent;
    return r;
}

std::vector<BYTE> Noise() {
    std::vector<BYTE> r(32, 0);
    r[0] = 0x02;
    r[1] = 0x7C;
    return r;
}

void CheckObservation(PollContext& ctx, const HidColl& c, int percent, const std::wstring& expectedName,
                      const char* what) {
    if (!ExpectInt((long long)ctx.observations.size(), 1, what)) return;
    const DeviceObservation& o = ctx.observations[0];
    Expect(o.identity.source == DeviceSource::Builtin, "identity source is Builtin");
    Expect(o.identity.vid == kVid && o.identity.pid == kPid, "identity keeps the exact receiver VID/PID");
    Expect(o.identity.container.empty() && o.identity.instance.empty() && o.identity.legacyKey.empty(),
           "driver leaves container/instance/legacyKey empty for the core to build a model identity");
    Expect(o.name == expectedName, "display name uses the product string or its fallback");
    Expect(o.kind == DeviceKind::Headset, "observation kind is Headset");
    Expect(o.via == L"2.4 GHz receiver", "observation via is the 2.4 GHz receiver");
    ExpectInt(o.percent, percent, "observation carries the real percentage");
    Expect(!o.charging, "the protocol has no charging bit, so charging stays false");
    Expect(!o.full, "100% is not turned into full");
    Expect(!o.asleep, "a successful reading is not asleep");
    Expect(o.connected, "a successful reading keeps the default connected state");
    ExpectInt(o.millivolts, 0, "no voltage is invented");
    ExpectInt(o.graceSec, 1800, "grace is 1800 seconds");
    Expect(o.detail.empty() && o.levelText.empty(), "no extra detail or level text");
    Expect(ctx.IsClaimed(kVid, kPid), "success claims the model");
    Expect(ctx.IsInstanceClaimed(c), "success claims the collection instance");
    const DeviceIdentity id = MakeIdentity(o.identity);
    Expect(id.key == L"builtin:372E:10BB", "the core builds the model-level identity key");
    Expect(id.instance.empty() && id.container.empty() && id.legacyKey.empty(),
           "the core-generated identity has no instance hints");
    ObservationIdentity other;
    other.source = DeviceSource::Builtin;
    other.vid = kVid;
    other.pid = kPid;
    Expect(MakeIdentity(other) == id, "display name, path and product string do not feed identity");
}

}  // namespace

// Stand-ins for the Win32 HID transport. The production PollVgn and parsing are linked unchanged.
bool HidDev::Open(const HidColl& c) {
    ++fake.opens;
    fake.openedPaths.push_back(c.path);
    fake.openAt = GetTickCount64();
    if (!fake.openOk) return false;
    c_ = c;
    return true;
}
void HidDev::Close() { ++fake.closes; }
void HidDev::Flush() {
    ++fake.flushes;
    if (fake.flushDelayMs > 0) Sleep((DWORD)fake.flushDelayMs);
}
int HidDev::SetOutputAndRead(const std::vector<BYTE>& data, std::vector<BYTE>& buf, int timeoutMs) {
    ++fake.sends;
    fake.sent.push_back(data);
    fake.sendTimeouts.push_back(timeoutMs);
    const ULONGLONG now = GetTickCount64();
    if (!fake.sentAny) {
        fake.sentAny = true;
        fake.sendAt = now;
    }
    CheckTimedCall(timeoutMs, "SetOutputAndRead timeout is positive and within the remaining budget");
    CheckSetOutputAndReadBudget(timeoutMs);
    // Model the two stages of CN HidDev::SetOutputAndRead separately: first the bounded control send
    // (up to 1000 ms), then the read wait that only accepts a reply arriving within timeoutMs.
    if (fake.sendCostMs > 0) Sleep((DWORD)fake.sendCostMs);
    if (fake.sendFail) return -1;
    if (fake.slowNoise) {
        buf = Noise();
        return (int)buf.size();
    }
    if (fake.replies.empty()) return -1;
    const int delay = fake.replyDelayMs > 0 ? fake.replyDelayMs : fake.sendDelayMs;
    if (delay > timeoutMs) {
        Sleep((DWORD)timeoutMs);
        return -1;
    }
    if (delay > 0) Sleep((DWORD)delay);
    buf = fake.replies.front();
    fake.replies.erase(fake.replies.begin());
    return (int)buf.size();
}
int HidDev::Read(std::vector<BYTE>& buf, int timeoutMs) {
    ++fake.reads;
    fake.readTimeouts.push_back(timeoutMs);
    CheckTimedCall(timeoutMs, "Read timeout is positive and within the remaining budget");
    if (fake.slowNoise) {
        if (GetTickCount64() - fake.sendAt > 3000) return -1;  // hard stop if a wrong driver resets the budget
        const int pause = timeoutMs > 0 && timeoutMs < 120 ? timeoutMs : 120;
        if (pause > 0) Sleep((DWORD)pause);
        buf = Noise();
        return (int)buf.size();
    }
    if (fake.replies.empty()) return -1;
    buf = fake.replies.front();
    fake.replies.erase(fake.replies.begin());
    return (int)buf.size();
}
std::wstring HidProduct(const HidColl&) {
    ++fake.productQueries;
    return fake.product;
}

namespace {

void TestNumberedReply() {
    Reset();
    PollContext ctx;
    const HidColl c = Collection();
    ctx.colls = { c };
    fake.replies = { Numbered(90) };
    PollVgn(ctx);
    ExpectInt(fake.opens, 1, "a matching collection is opened once");
    ExpectInt(fake.flushes, 1, "the queue is flushed after opening");
    ExpectInt(fake.sends, 1, "exactly one battery request is sent");
    if (fake.sent.size() == 1)
        Expect(fake.sent[0] == std::vector<BYTE>({ 0x55, 0x65, 0x01 }),
               "the only request is the three-byte read-only frame 55 65 01");
    ExpectInt(fake.productQueries, 1, "HidProduct is queried once on the successful path");
    CheckObservation(ctx, c, 90, fake.product, "a numbered 55 65 reply produces exactly one observation");
}

void TestFramesAndBounds() {
    // Unnumbered reply on the minimal 3-byte input / 63-byte output collection.
    Reset();
    PollContext minimal;
    const HidColl minColl = Collection(kVid, kPid, 0x000C, 0x0001, 3, 63, L"vgn-min");
    minimal.colls = { minColl };
    fake.replies = { Unnumbered(75, 2) };
    PollVgn(minimal);
    ExpectInt(fake.sends, 1, "the unnumbered reply still comes from one request");
    CheckObservation(minimal, minColl, 75, fake.product,
                     "an unnumbered reply and the 3/63-byte boundary lengths are accepted");

    // 100% is valid and stays neither charging nor full.
    Reset();
    PollContext full;
    full.colls = { Collection() };
    fake.replies = { Numbered(100) };
    PollVgn(full);
    CheckObservation(full, full.colls[0], 100, fake.product, "100% is a valid reading");
    if (full.observations.size() == 1)
        Expect(!full.observations[0].charging && !full.observations[0].full,
               "100% keeps charging=false and full=false");

    // 0% is valid.
    Reset();
    PollContext emptyBattery;
    emptyBattery.colls = { Collection() };
    fake.replies = { Numbered(0) };
    PollVgn(emptyBattery);
    CheckObservation(emptyBattery, emptyBattery.colls[0], 0, fake.product, "0% is a valid reading");
}

void TestNoiseAndTruncation() {
    Reset();
    PollContext ctx;
    const HidColl c = Collection();
    ctx.colls = { c };
    fake.replies = { Noise(), Numbered(42) };
    PollVgn(ctx);
    ExpectInt(fake.sends, 1, "an unrelated notification does not cause a second request");
    CheckObservation(ctx, c, 42, fake.product, "a valid frame after an unrelated notification is accepted");

    Reset();
    PollContext truncatedThenValid;
    truncatedThenValid.colls = { Collection() };
    fake.replies = { { 0x55, 0x65 }, Numbered(55) };
    PollVgn(truncatedThenValid);
    ExpectInt(fake.sends, 1, "a truncated frame does not cause a retry");
    CheckObservation(truncatedThenValid, truncatedThenValid.colls[0], 55, fake.product,
                     "listening continues after a truncated frame within the same budget");

    // A truncated frame alone never yields a reading.
    for (int shape = 0; shape < 2; ++shape) {
        Reset();
        PollContext ctx3;
        ctx3.colls = { Collection() };
        fake.replies = { shape == 0 ? std::vector<BYTE>{ 0x55, 0x65 } : std::vector<BYTE>{ 0x65 } };
        PollVgn(ctx3);
        Expect(ctx3.observations.empty() && ctx3.claimed.empty() && ctx3.claimedInstances.empty(),
               "a truncated reply produces no observation and no claim");
        ExpectInt(fake.productQueries, 0, "a truncated reply never queries the product name");
        ExpectInt(fake.sends, 1, "a truncated reply does not trigger another request");
    }

    // Noise alone and then a failed read.
    Reset();
    PollContext ctx4;
    ctx4.colls = { Collection() };
    fake.replies = { Noise() };
    PollVgn(ctx4);
    Expect(ctx4.observations.empty() && ctx4.claimed.empty() && ctx4.claimedInstances.empty(),
           "noise followed by a failed read produces no observation and no claim");
    ExpectInt(fake.productQueries, 0, "a read failure never queries the product name");
    ExpectInt(fake.sends, 1, "a read failure does not resend the request");
}

void TestOutOfRange() {
    const std::vector<std::vector<BYTE>> invalid = { Numbered(101), Unnumbered(101), Numbered(255),
                                                     Unnumbered(255) };
    for (const auto& reply : invalid) {
        Reset();
        PollContext ctx;
        ctx.colls = { Collection() };
        // A later valid frame must not wash away the already recognised out-of-range target frame.
        fake.replies = { reply, Numbered(33), Unnumbered(44) };
        PollVgn(ctx);
        Expect(ctx.observations.empty() && ctx.claimed.empty() && ctx.claimedInstances.empty(),
               "an out-of-range target frame is rejected without clamping or claiming");
        ExpectInt(fake.productQueries, 0, "an out-of-range target frame never queries the product name");
        ExpectInt(fake.sends, 1, "an out-of-range target frame does not resend the request");
    }
}

void TestFailuresAndRetry() {
    // Open fails.
    Reset();
    fake.openOk = false;
    PollContext ctx;
    ctx.colls = { Collection() };
    fake.replies = { Numbered(80) };
    PollVgn(ctx);
    ExpectInt(fake.opens, 1, "a matching collection is attempted once");
    ExpectInt(fake.sends, 0, "an open failure sends no request");
    ExpectInt(fake.productQueries, 0, "an open failure never queries the product name");
    Expect(ctx.observations.empty() && ctx.claimed.empty() && ctx.claimedInstances.empty(),
           "an open failure produces no reading and no claim");

    // Request write / first reply fails.
    Reset();
    fake.sendFail = true;
    PollContext ctxWrite;
    ctxWrite.colls = { Collection() };
    fake.replies = { Numbered(80) };
    PollVgn(ctxWrite);
    ExpectInt(fake.sends, 1, "a failed request is sent once and not retried");
    ExpectInt(fake.productQueries, 0, "a failed request never queries the product name");
    Expect(ctxWrite.observations.empty() && ctxWrite.claimed.empty() && ctxWrite.claimedInstances.empty(),
           "a failed request produces no reading and no claim");

    // No reply at all, then a fresh PollContext retries and succeeds.
    Reset();
    PollContext silent;
    silent.colls = { Collection() };
    fake.replies.clear();
    PollVgn(silent);
    ExpectInt(fake.sends, 1, "a silent receiver gets the request exactly once");
    ExpectInt(fake.productQueries, 0, "a silent receiver never triggers a product query");
    Expect(silent.observations.empty() && silent.claimed.empty() && silent.claimedInstances.empty(),
           "silence produces no reading and no claim");
    PollContext retry;
    const HidColl c = Collection();
    retry.colls = { c };
    fake.replies = { Numbered(77) };
    PollVgn(retry);
    ExpectInt(fake.sends, 2, "a new PollContext can retry with another single request");
    ExpectInt(fake.opens, 2, "a new PollContext reopens the matching collection");
    Expect(!silent.IsClaimed(kVid, kPid), "the failed context remains unclaimed");
    CheckObservation(retry, c, 77, fake.product, "retry after silence succeeds with one observation");
}

void TestFilteringAndClaims() {
    // Empty enumeration: zero I/O.
    Reset();
    PollContext none;
    PollVgn(none);
    Expect(fake.opens == 0 && fake.sends == 0 && fake.reads == 0 && fake.flushes == 0 &&
               fake.productQueries == 0 && none.observations.empty(),
           "no collections means zero HID I/O and no observation");

    auto rejected = [](const HidColl& c, const char* what) {
        Reset();
        PollContext ctx;
        ctx.colls = { c };
        fake.replies = { Numbered(50) };
        PollVgn(ctx);
        const bool idle =
            fake.opens == 0 && fake.flushes == 0 && fake.sends == 0 && fake.reads == 0 && fake.productQueries == 0;
        Expect(idle, what);
        Expect(ctx.observations.empty() && ctx.claimed.empty() && ctx.claimedInstances.empty(), what);
    };
    rejected(Collection(0x372F, kPid), "wrong VID is rejected before any HID I/O");
    rejected(Collection(kVid, 0x10BD), "another ZHOU PID is rejected before any HID I/O");
    rejected(Collection(kVid, 0x106C), "an existing AULA 372E PID is rejected before any HID I/O");
    rejected(Collection(kVid, kPid, 0xFF02, 0x0002), "the FF02 vendor collection is rejected before any HID I/O");
    rejected(Collection(kVid, kPid, 0x000C, 0x0002), "a wrong usage on the control page is rejected");
    rejected(Collection(kVid, kPid, 0x0001, 0x0001), "a wrong usage page is rejected");
    rejected(Collection(kVid, kPid, 0x000C, 0x0001, 3, 0), "a media-key collection without output is rejected");
    rejected(Collection(kVid, kPid, 0x000C, 0x0001, 3, 62), "an output length of 62 is rejected");
    rejected(Collection(kVid, kPid, 0x000C, 0x0001, 2, 64), "an input length of 2 is rejected");

    // Pre-set model claim: zero I/O.
    Reset();
    PollContext claimed;
    const HidColl c = Collection();
    claimed.colls = { c };
    claimed.Claim(kVid, kPid);
    fake.replies = { Numbered(88) };
    PollVgn(claimed);
    Expect(fake.opens == 0 && fake.flushes == 0 && fake.sends == 0 && fake.reads == 0 &&
               fake.productQueries == 0,
           "an already model-claimed receiver causes zero HID I/O");
    Expect(claimed.observations.empty() && claimed.claimedInstances.empty(),
           "a skipped model adds no observation");

    // Pre-set instance claim: zero I/O.
    Reset();
    PollContext inst;
    const HidColl ci = Collection();
    inst.colls = { ci };
    inst.ClaimInstance(ci);
    fake.replies = { Numbered(88) };
    PollVgn(inst);
    Expect(fake.opens == 0 && fake.flushes == 0 && fake.sends == 0 && fake.reads == 0 &&
               fake.productQueries == 0,
           "an already instance-claimed collection causes zero HID I/O");
    Expect(inst.observations.empty() && !inst.IsClaimed(kVid, kPid),
           "a skipped instance adds no observation and no model claim");

    // Two matching collections in one round: the first success is reported and the second is untouched.
    Reset();
    PollContext two;
    const HidColl first = Collection(kVid, kPid, 0x000C, 0x0001, 32, 64, L"vgn-first");
    const HidColl second = Collection(kVid, kPid, 0x000C, 0x0001, 32, 64, L"vgn-second");
    two.colls = { first, second };
    fake.replies = { Numbered(66) };
    PollVgn(two);
    ExpectInt(fake.opens, 1, "after one successful observation the round does not open another collection");
    Expect(fake.openedPaths.size() == 1 && fake.openedPaths[0] == L"vgn-first",
           "the first matching collection is the one processed");
    Expect(!two.IsInstanceClaimed(second), "the untouched matching collection is not claimed");
    CheckObservation(two, first, 66, fake.product, "multiple matching collections yield one observation");
}

void TestProductNameAndFallback() {
    Reset();
    PollContext ctx;
    const HidColl c = Collection();
    ctx.colls = { c };
    fake.product = L"";
    fake.replies = { Numbered(61) };
    PollVgn(ctx);
    ExpectInt(fake.productQueries, 1, "the product string is queried only after a valid reading");
    CheckObservation(ctx, c, 61, L"VGN OMNISOUND (ZHOUTING)",
                     "an empty product string falls back to the model name");
}

void TestDeadlines() {
    // Endless unrelated notifications: the first wait and the continued listening share one absolute
    // 800 ms deadline. The fake honours each passed timeout in small slices.
    Reset();
    PollContext ctx;
    ctx.colls = { Collection() };
    fake.slowNoise = true;
    const ULONGLONG start = GetTickCount64();
    PollVgn(ctx);
    const ULONGLONG elapsed = GetTickCount64() - start;
    ExpectInt(fake.sends, 1, "an endless unrelated stream does not resend the request");
    Expect(fake.reads >= 2, "the driver keeps listening for the real battery frame within the exchange budget");
    Expect(ctx.observations.empty() && ctx.claimed.empty() && ctx.claimedInstances.empty(),
           "an endless unrelated stream produces no reading and no claim");
    ExpectInt(fake.productQueries, 0, "a failed exchange never queries the product name");
    Expect(elapsed <= 800 + 600, "the exchange phase ends within the 800 ms budget (wide wall-clock guard)");

    // A slow first notification consumes part of the same 800 ms budget: the following read gets
    // only the remaining time instead of a fresh window.
    Reset();
    PollContext delayed;
    const HidColl c = Collection();
    delayed.colls = { c };
    fake.sendDelayMs = 140;
    fake.replies = { Noise(), Numbered(64) };
    PollVgn(delayed);
    ExpectInt(fake.sends, 1, "a slow unrelated notification does not cause a retry");
    CheckObservation(delayed, c, 64, fake.product,
                     "a valid battery frame after a slow notification is accepted");
    if (!fake.readTimeouts.empty())
        Expect(fake.readTimeouts[0] > 0 && fake.readTimeouts[0] <= 800 - 100,
               "the continued listen gets only the remaining part of the original 800 ms budget");

    // Open/flush and the bounded internal send consume most of the overall 4000 ms deadline. The
    // first read wait must be capped by what remains after reserving the full 1000 ms send. A reply
    // arriving inside that capped wait is accepted, and too little budget is left to reserve the
    // product-name query, so the known fallback name is used.
    Reset();
    PollContext late;
    const HidColl cl = Collection();
    late.colls = { cl };
    fake.flushDelayMs = 2350;
    fake.sendCostMs = 1000;
    fake.replyDelayMs = 250;
    fake.replies = { Numbered(73) };
    PollVgn(late);
    const ULONGLONG lateElapsed = fake.openAt != 0 ? GetTickCount64() - fake.openAt : 0;
    if (!fake.sendTimeouts.empty())
        Expect(fake.sendTimeouts[0] > 0 && fake.sendTimeouts[0] <= 700,
               "the first read wait is capped by what remains after the bounded 1000 ms send");
    ExpectInt(fake.productQueries, 0, "too little budget left skips the product query instead of overrunning");
    CheckObservation(late, cl, 73, L"VGN OMNISOUND (ZHOUTING)",
                     "a reply inside the capped wait is accepted and uses the fallback name");
    Expect(lateElapsed <= 4000 + 500, "the whole poll stays inside the 4000 ms budget (wide wall-clock guard)");
}

void TestSetOutputAndReadBudget() {
    // Slow Open/Flush leaves less than the bounded internal send time. No positive read wait can
    // fit with a 1000 ms send inside the overall deadline, so no call may be started and the reply
    // that would only become ready after the deadline must not be accepted.
    Reset();
    PollContext noRoom;
    noRoom.colls = { Collection() };
    fake.flushDelayMs = 3300;
    fake.sendCostMs = 1000;
    fake.replies = { Numbered(70) };
    PollVgn(noRoom);
    const ULONGLONG noRoomElapsed = fake.openAt != 0 ? GetTickCount64() - fake.openAt : 0;
    ExpectInt(fake.sends, 0, "no send starts when the bounded send plus a positive read wait cannot fit");
    Expect(noRoom.observations.empty() && noRoom.claimed.empty() && noRoom.claimedInstances.empty(),
           "a reply after a too-slow send is not accepted and produces no claim");
    ExpectInt(fake.productQueries, 0, "no product query is made when the exchange cannot fit");
    Expect(noRoomElapsed <= 4000 + 400,
           "opening, flushing and giving up stay inside the overall budget (wide wall-clock guard)");

    // With the full overall budget, a send control transfer taking its full 1000 ms still lets a
    // valid reply through inside the deadline, and the product name can still be shown.
    Reset();
    PollContext slowSend;
    const HidColl cs = Collection();
    slowSend.colls = { cs };
    fake.sendCostMs = 1000;
    fake.replies = { Numbered(84) };
    PollVgn(slowSend);
    CheckObservation(slowSend, cs, 84, fake.product,
                     "a valid reply after a 1000 ms send is accepted inside the overall deadline");
    ExpectInt(fake.productQueries, 1, "the product name is queried after a valid reading when the budget allows");
    const ULONGLONG slowSendElapsed = fake.openAt != 0 ? GetTickCount64() - fake.openAt : 0;
    Expect(slowSendElapsed <= 4000 + 500,
           "the send, read wait and product query stay inside the budget (wide wall-clock guard)");

    // Tight overall budget: a reply that would only arrive after the capped read wait (past the
    // overall deadline) is not accepted, and no claim or product-name query is produced.
    Reset();
    PollContext lateReply;
    lateReply.colls = { Collection() };
    fake.flushDelayMs = 2350;
    fake.sendCostMs = 1000;
    fake.replyDelayMs = 700;
    fake.replies = { Numbered(71) };
    PollVgn(lateReply);
    const ULONGLONG lateReplyElapsed = fake.openAt != 0 ? GetTickCount64() - fake.openAt : 0;
    ExpectInt(fake.sends, 1, "a tight overall budget still gets exactly one bounded request");
    Expect(lateReply.observations.empty() && lateReply.claimed.empty() && lateReply.claimedInstances.empty(),
           "a reply that arrives only after the overall deadline is rejected without a claim");
    ExpectInt(fake.productQueries, 0, "a timed-out exchange never queries the product name");
    Expect(lateReplyElapsed <= 4000 + 400,
           "the send plus the capped read wait do not overrun the 4000 ms deadline (wide wall-clock guard)");
}

}  // namespace

int main() {
    TestNumberedReply();
    TestFramesAndBounds();
    TestNoiseAndTruncation();
    TestOutOfRange();
    TestFailuresAndRetry();
    TestFilteringAndClaims();
    TestProductNameAndFallback();
    TestDeadlines();
    TestSetOutputAndReadBudget();
    if (failures != 0) {
        std::fprintf(stderr, "VGN driver tests failed: %d expectation(s)\n", failures);
        return 1;
    }
    std::puts("VGN driver tests passed");
    return 0;
}
