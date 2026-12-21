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
// Wall-clock guards only catch hangs; a busy runner can delay wakeups by hundreds of milliseconds.
constexpr int kWallClockSlackMs = 1000;
constexpr int kExchangeWallGuardMs = kExchangeBudgetMs + kWallClockSlackMs;  // 1800 ms
constexpr int kOverallWallGuardMs = kOverallBudgetMs + kWallClockSlackMs;    // 5000 ms
// A timeout argument is compared with time left measured by a second GetTickCount64 call; allow
// scheduler delay between the driver's clock read and the fake's clock read. The direct argument
// caps below (800/750/740) still enforce the theoretical remaining budget.
constexpr long long kBudgetArgSlackMs = 250;
constexpr USHORT kVid = 0x372E;
constexpr USHORT kPid = 0x10BB;

struct FakeTransport {
    std::vector<std::vector<BYTE>> replies;  // frames answered in order
    bool openOk = true;
    bool sendFail = false;  // SetOutputAndRead returns -1, like a failed write or no reply
    std::wstring product = L"VGN OMNISOUND (ZHOUTING) 2.4 GHz";
    int openDelayMs = 0;   // time Open takes before it returns success
    int flushDelayMs = 0;
    int sendCostMs = 0;    // actual time the internal send control transfer takes (<= 1000 ms)
    int sendDelayMs = 0;   // delay after the send before the first reply is ready (inside the read wait)
    int replyDelayMs = 0;  // same, but takes precedence over sendDelayMs when non-zero
    bool slowNoise = false;  // every read waits out a slice of its timeout and answers noise

    int opens = 0;
    int flushes = 0;
    int sends = 0;
    int legacySends = 0;  // calls to the old timeout-after-send SetOutputAndRead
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
        Expect((long long)timeoutMs <= leftOverall + kBudgetArgSlackMs,
               "timeout does not exceed what is left of the one 4000 ms deadline set before opening");
    }
    if (fake.sentAny) {
        const long long leftExchange = (long long)kExchangeBudgetMs - (long long)(now - fake.sendAt);
        Expect((long long)timeoutMs <= leftExchange + kBudgetArgSlackMs,
               "timeout does not exceed what is left of the 800 ms exchange deadline from the first send");
    }
}

void CheckSetOutputAndReadBudget(int timeoutMs) {
    if (fake.openAt == 0) return;
    const ULONGLONG now = GetTickCount64();
    const long long leftOverall = (long long)kOverallBudgetMs - (long long)(now - fake.openAt);
    Expect((long long)timeoutMs + kSendControlMaxMs <= leftOverall + kBudgetArgSlackMs,
           "SetOutputAndRead's read wait plus the bounded 1000 ms internal send fits the 4000 ms overall deadline");
}

void CheckBoundedBudget(int budgetMs) {
    if (!ExpectInt(budgetMs > 0, 1, "SetOutputAndReadBounded budget is positive")) return;
    const ULONGLONG now = GetTickCount64();
    if (fake.openAt != 0) {
        const long long leftOverall = (long long)kOverallBudgetMs - (long long)(now - fake.openAt);
        Expect((long long)budgetMs <= leftOverall + kBudgetArgSlackMs,
               "the bounded call budget fits what is left of the 4000 ms overall deadline");
    }
    if (fake.sentAny) {
        const long long leftExchange = (long long)kExchangeBudgetMs - (long long)(now - fake.sendAt);
        Expect((long long)budgetMs <= leftExchange + kBudgetArgSlackMs,
               "the bounded call budget fits what is left of the 800 ms exchange origin");
    }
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

// Answers one reply inside the read-wait portion of a shared budget. A reply that would become
// ready only after waitBudgetMs is not accepted: the fake waits out the budget and returns -1.
int DeliverAfterSend(std::vector<BYTE>& buf, int waitBudgetMs) {
    if (fake.slowNoise) {
        buf = Noise();
        return (int)buf.size();
    }
    if (fake.replies.empty()) return -1;
    const int delay = fake.replyDelayMs > 0 ? fake.replyDelayMs : fake.sendDelayMs;
    if (delay > waitBudgetMs) {
        if (waitBudgetMs > 0) Sleep((DWORD)waitBudgetMs);
        return -1;
    }
    if (delay > 0) Sleep((DWORD)delay);
    buf = fake.replies.front();
    fake.replies.erase(fake.replies.begin());
    return (int)buf.size();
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
    if (fake.openDelayMs > 0) Sleep((DWORD)fake.openDelayMs);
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
    ++fake.legacySends;
    fake.sent.push_back(data);
    fake.sendTimeouts.push_back(timeoutMs);
    const ULONGLONG now = GetTickCount64();
    if (!fake.sentAny) {
        fake.sentAny = true;
        fake.sendAt = now;
    }
    CheckTimedCall(timeoutMs, "SetOutputAndRead timeout is positive and within the remaining budget");
    CheckSetOutputAndReadBudget(timeoutMs);
    // Legacy semantics: the bounded control send (up to 1000 ms), then a read wait of timeoutMs.
    if (fake.sendCostMs > 0) Sleep((DWORD)fake.sendCostMs);
    if (fake.sendFail) return -1;
    return DeliverAfterSend(buf, timeoutMs);
}
int HidDev::SetOutputAndReadBounded(const std::vector<BYTE>& data, std::vector<BYTE>& buf, int budgetMs) {
    ++fake.sends;
    fake.sent.push_back(data);
    fake.sendTimeouts.push_back(budgetMs);
    const ULONGLONG entry = GetTickCount64();
    if (!fake.sentAny) {
        fake.sentAny = true;
        fake.sendAt = entry;
    }
    CheckBoundedBudget(budgetMs);
    if (budgetMs <= 0) return -1;
    const ULONGLONG deadline = entry + (ULONGLONG)budgetMs;
    // Model CN HidDev::SetOutputAndReadBounded: the control send and the read wait share the one
    // budget from entry. The send can consume at most the budget; the read wait only sees what is
    // left after the send. When the send alone uses/exceeds the budget no reply is accepted or read.
    const int sendCost = fake.sendCostMs > budgetMs ? budgetMs : fake.sendCostMs;
    if (sendCost > 0) Sleep((DWORD)sendCost);
    int result = -1;
    if (!fake.sendFail && fake.sendCostMs < budgetMs) {
        const long long left = (long long)deadline - (long long)GetTickCount64();
        if (left > 0) result = DeliverAfterSend(buf, (int)left);
    }
    Expect(GetTickCount64() - entry <= (ULONGLONG)budgetMs + (ULONGLONG)kWallClockSlackMs,
           "SetOutputAndReadBounded returns inside its shared send+read budget (wide wall-clock guard)");
    return result;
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
    Expect(elapsed <= (ULONGLONG)kExchangeWallGuardMs,
           "the exchange phase ends within the 800 ms budget (wide wall-clock guard)");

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
        Expect(fake.readTimeouts[0] > 0 && fake.readTimeouts[0] <= 800 - 60,
               "the continued listen gets only the remaining part of the original 800 ms budget");

    // Open/flush leaves a tight overall budget. A send of 500 ms and a reply after 200 ms more fit
    // inside the shared 800 ms exchange budget; too little of the overall budget is left to reserve
    // the product-name query, so the known fallback name is used.
    Reset();
    PollContext late;
    const HidColl cl = Collection();
    late.colls = { cl };
    fake.flushDelayMs = 2350;
    fake.sendCostMs = 500;
    fake.replyDelayMs = 200;
    fake.replies = { Numbered(73) };
    PollVgn(late);
    const ULONGLONG lateElapsed = fake.openAt != 0 ? GetTickCount64() - fake.openAt : 0;
    if (!fake.sendTimeouts.empty())
        Expect(fake.sendTimeouts[0] > 0 && fake.sendTimeouts[0] <= 800,
               "the budgeted first call receives at most the remaining 800 ms exchange budget");
    ExpectInt(fake.productQueries, 0, "too little budget left skips the product query instead of overrunning");
    CheckObservation(late, cl, 73, L"VGN OMNISOUND (ZHOUTING)",
                     "send plus reply inside the shared budget is accepted and uses the fallback name");
    Expect(lateElapsed <= (ULONGLONG)kOverallWallGuardMs,
           "the whole poll stays inside the 4000 ms budget (wide wall-clock guard)");
}

void TestSetOutputAndReadBudget() {
    // Shared 800 ms exchange budget: a 500 ms send leaves only about 300 ms to wait, so a reply that
    // becomes ready 500 ms after the send (about 1000 ms after entry) must be rejected. The old
    // SetOutputAndRead (send bounded separately, then a fresh timeout) or a total-only budget would
    // accept this late value.
    Reset();
    PollContext lateValue;
    lateValue.colls = { Collection() };
    fake.sendCostMs = 500;
    fake.replyDelayMs = 500;
    fake.replies = { Numbered(66) };
    PollVgn(lateValue);
    const ULONGLONG lateValueElapsed = fake.openAt != 0 ? GetTickCount64() - fake.openAt : 0;
    ExpectInt(fake.legacySends, 0, "the driver uses SetOutputAndReadBounded, not the old timeout-after-send call");
    ExpectInt(fake.sends, 1, "one budgeted request is sent");
    Expect(lateValue.observations.empty() && lateValue.claimed.empty() && lateValue.claimedInstances.empty(),
           "a reply arriving after the shared 800 ms send+first-read budget is rejected");
    ExpectInt(fake.productQueries, 0, "a rejected late reply never queries the product name");
    Expect(lateValueElapsed <= (ULONGLONG)kExchangeWallGuardMs,
           "send and first read wait share the 800 ms budget (wide wall-clock guard)");

    // The send itself exceeds the 800 ms exchange budget: cancel, do not read, do not accept.
    Reset();
    PollContext slowSendOverBudget;
    slowSendOverBudget.colls = { Collection() };
    fake.sendCostMs = 900;
    fake.replies = { Numbered(67) };
    PollVgn(slowSendOverBudget);
    const ULONGLONG slowSendElapsed = fake.openAt != 0 ? GetTickCount64() - fake.openAt : 0;
    ExpectInt(fake.legacySends, 0, "the over-budget send still goes through the budgeted method");
    ExpectInt(fake.sends, 1, "the over-budget send is attempted once");
    ExpectInt(fake.reads, 0, "a send that consumes the whole exchange budget is not followed by a read");
    Expect(slowSendOverBudget.observations.empty() && slowSendOverBudget.claimed.empty() &&
               slowSendOverBudget.claimedInstances.empty(),
           "a send longer than the exchange budget never accepts a reply or claims");
    ExpectInt(fake.productQueries, 0, "an over-budget send never queries the product name");
    Expect(slowSendElapsed <= (ULONGLONG)kExchangeWallGuardMs,
           "an over-budget send is cancelled inside the 800 ms budget (wide wall-clock guard)");

    // A 500 ms send leaves about 300 ms; a reply ready after 250 ms is accepted at about 750 ms,
    // and the product name is still queried from the remaining overall budget.
    Reset();
    PollContext insideBudget;
    const HidColl cs = Collection();
    insideBudget.colls = { cs };
    fake.sendCostMs = 500;
    fake.replyDelayMs = 250;
    fake.replies = { Numbered(68) };
    PollVgn(insideBudget);
    const ULONGLONG insideBudgetElapsed = fake.openAt != 0 ? GetTickCount64() - fake.openAt : 0;
    ExpectInt(fake.legacySends, 0, "the in-budget slow send also uses the budgeted method");
    if (!fake.sendTimeouts.empty())
        Expect(fake.sendTimeouts[0] > 0 && fake.sendTimeouts[0] <= 800,
               "the budgeted call receives at most the remaining 800 ms exchange budget");
    CheckObservation(insideBudget, cs, 68, fake.product,
                     "a reply inside the remaining wait after a 500 ms send is accepted");
    ExpectInt(fake.productQueries, 1, "a valid in-budget reading can still query the product name");
    Expect(insideBudgetElapsed <= (ULONGLONG)kExchangeWallGuardMs,
           "send, read wait and reply stay inside the shared 800 ms exchange budget (wide wall-clock guard)");

    // Slow Open/Flush (3300 ms): only about 700 ms of the overall 4000 ms remains, so that caps the
    // exchange budget. A 500 ms send leaves about 200 ms; a reply at about 400 ms is rejected and
    // the total stays within the overall deadline.
    Reset();
    PollContext lateReply;
    lateReply.colls = { Collection() };
    fake.flushDelayMs = 3300;
    fake.sendCostMs = 500;
    fake.replyDelayMs = 400;
    fake.replies = { Numbered(69) };
    PollVgn(lateReply);
    const ULONGLONG lateReplyElapsed = fake.openAt != 0 ? GetTickCount64() - fake.openAt : 0;
    ExpectInt(fake.legacySends, 0, "the slow preamble path still uses the budgeted method");
    ExpectInt(fake.sends, 1, "the slow preamble path attempts one bounded request");
    Expect(lateReply.observations.empty() && lateReply.claimed.empty() && lateReply.claimedInstances.empty(),
           "a reply that would arrive after the overall-capped exchange budget is rejected without a claim");
    ExpectInt(fake.productQueries, 0, "a timed-out exchange never queries the product name");
    if (!fake.sendTimeouts.empty())
        Expect(fake.sendTimeouts[0] > 0 && fake.sendTimeouts[0] <= 750,
               "the exchange budget is capped by the remaining part of the 4000 ms overall deadline");
    Expect(lateReplyElapsed <= (ULONGLONG)kOverallWallGuardMs,
           "the slow preamble plus shared exchange budget stay within 4000 ms (wide wall-clock guard)");
}

void TestOpenDeadline() {
    // Open itself consumes the whole overall deadline: after it returns, no Flush, request, read,
    // product-name query, observation or claim may follow. The old code called the untimed Flush
    // immediately after Open.
    Reset();
    PollContext expiredInOpen;
    expiredInOpen.colls = { Collection() };
    fake.openDelayMs = 4100;
    fake.replies = { Numbered(74) };
    PollVgn(expiredInOpen);
    ExpectInt(fake.opens, 1, "the matching collection is opened once");
    ExpectInt(fake.flushes, 0, "no Flush is issued after Open when the overall deadline has already passed");
    Expect(fake.sends == 0 && fake.reads == 0 && fake.productQueries == 0,
           "an expired Open is followed by no request, read or product query");
    Expect(expiredInOpen.observations.empty() && expiredInOpen.claimed.empty() &&
               expiredInOpen.claimedInstances.empty(),
           "an Open that exhausts the deadline produces no observation and no claim");

    // Open still leaves budget: the normal path flushes the queue and reports the reading.
    Reset();
    PollContext openInTime;
    const HidColl c = Collection();
    openInTime.colls = { c };
    fake.openDelayMs = 500;
    fake.replies = { Numbered(74) };
    PollVgn(openInTime);
    ExpectInt(fake.flushes, 1, "Open with budget remaining still flushes the queue");
    CheckObservation(openInTime, c, 74, fake.product, "an Open within the deadline continues normally");

    // Open leaves budget but Flush consumes the rest: no bounded request, read, product name,
    // observation or claim may follow.
    Reset();
    PollContext expiredInFlush;
    expiredInFlush.colls = { Collection() };
    fake.flushDelayMs = 4100;
    fake.replies = { Numbered(75) };
    PollVgn(expiredInFlush);
    ExpectInt(fake.opens, 1, "the collection is opened before the flush overrun");
    ExpectInt(fake.flushes, 1, "Flush is still attempted while Open left budget");
    Expect(fake.sends == 0 && fake.reads == 0 && fake.productQueries == 0,
           "a Flush that exhausts the overall deadline is followed by no request, read or product name");
    Expect(expiredInFlush.observations.empty() && expiredInFlush.claimed.empty() &&
               expiredInFlush.claimedInstances.empty(),
           "a Flush that exhausts the deadline produces no observation and no claim");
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
    TestOpenDeadline();
    if (failures != 0) {
        std::fprintf(stderr, "VGN driver tests failed: %d expectation(s)\n", failures);
        return 1;
    }
    std::puts("VGN driver tests passed");
    return 0;
}
