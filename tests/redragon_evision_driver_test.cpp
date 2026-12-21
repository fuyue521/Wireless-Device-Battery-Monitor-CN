// Production Redragon Evision poller with a simulated HID transport.
// Protocol precedent: vendor-software USB capture of a K1NG M999 on a 320F:226F receiver
// (request 04 seqLE 1A 02, reply 97%/state 0) and upstream redragon_evision_driver_test.cpp.
// These are simulated transport results, not a CN hardware-verification claim.
#include "../src/drivers/drivers.h"

#include <algorithm>
#include <cstdio>
#include <deque>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr USHORT kVid = 0x320F, kPid = 0x226F;
constexpr int kExchangeBudgetMs = 1500;
constexpr int kOverallBudgetMs = 4000;
constexpr int kClockSlackMs = 2;

int failures = 0;
const char* current = "";

void Check(bool ok, const char* expression, int line) {
    if (!ok) {
        std::printf("FAIL [%s] line %d: %s\n", current, line, expression);
        ++failures;
    }
}
#define CHECK(x) Check((x), #x, __LINE__)

struct Reply {
    std::vector<BYTE> bytes;
    bool echoSeq = true;
    int seqDelta = 0;
    int delayMs = 0;
};

struct Call {
    bool write = false;
    int timeoutMs = 0;
    ULONGLONG atMs = 0;
};

std::deque<Reply> replies;
std::vector<Call> calls;
std::vector<std::vector<BYTE>> requests;
std::vector<BYTE> lastRequest;
std::wstring openedPath;
ULONGLONG openedAtMs = 0;
int opens = 0, flushes = 0, writes = 0, reads = 0, closes = 0, productCalls = 0;
bool openOk = true, writeOk = true;
int openDelayMs = 0, flushDelayMs = 0, writeDelayMs = 0;
int immediateReadErrors = 0;

void ClearTransport() {
    replies.clear();
    calls.clear();
    requests.clear();
    lastRequest.clear();
    openedPath.clear();
    openedAtMs = 0;
    opens = flushes = writes = reads = closes = productCalls = 0;
    openOk = writeOk = true;
    openDelayMs = flushDelayMs = writeDelayMs = 0;
    immediateReadErrors = 0;
}

void Begin(const char* name) {
    current = name;
    ClearTransport();
}

HidColl Collection(const wchar_t* path, USHORT vid = kVid, USHORT pid = kPid,
                   USHORT page = 0xFF1C, USHORT usage = 0x0092, const wchar_t* product = L"K1NG M999") {
    HidColl c;
    c.path = path;
    c.product = product;
    c.vid = vid;
    c.pid = pid;
    c.caps.UsagePage = page;
    c.caps.Usage = usage;
    c.caps.InputReportByteLength = 64;
    c.caps.OutputReportByteLength = 32;
    return c;
}

// Context shaped like the receiver: ordinary mouse and unrelated vendor interfaces precede the
// single vendor collection used by the protocol. The driver must select only the latter.
std::vector<HidColl> MixedReceiver() {
    return {
        Collection(L"mouse", kVid, kPid, 0x0001, 0x0002, L"USB Receiver Mouse"),
        Collection(L"other-vendor", kVid, kPid, 0xFF00, 0x0000, L"Other vendor collection"),
        Collection(L"vendor", kVid, kPid, 0xFF1C, 0x0092, L"K1NG M999"),
    };
}

std::vector<BYTE> Report(BYTE percent, BYTE state) {
    std::vector<BYTE> r = { 0x04, 0, 0, 0x1A, 0x02, 0, 0, 0, percent, state };
    r.resize(64, 0);
    return r;
}

std::vector<BYTE> CapturedKeepAlive() {
    std::vector<BYTE> r = { 0x04, 0xAA, 0x00, 0xAA, 0x00, 0, 0, 0, 0xFF, 0 };
    r.resize(64, 0);
    return r;
}

void PushReply(std::vector<BYTE> bytes, int delayMs = 0) {
    replies.push_back(Reply{ std::move(bytes), true, 0, delayMs });
}

USHORT RequestSequence() {
    if (lastRequest.size() < 3) return 0;
    return (USHORT)(lastRequest[1] | ((USHORT)lastRequest[2] << 8));
}

USHORT NextSequence(USHORT seq) {
    return seq == 0xFFFF ? 1 : (USHORT)(seq + 1);
}

void CheckExactRequest() {
    CHECK(requests.size() == 1);
    CHECK(lastRequest.size() == 32);
    if (lastRequest.size() != 32) return;
    CHECK(lastRequest[0] == 0x04);
    CHECK(lastRequest[3] == 0x1A);
    CHECK(lastRequest[4] == 0x02);
    for (size_t i = 5; i < lastRequest.size(); ++i) CHECK(lastRequest[i] == 0);
    CHECK(RequestSequence() != 0);
}

void CheckFixedIdentity(const DeviceObservation& o) {
    CHECK(o.identity.source == DeviceSource::Builtin);
    CHECK(o.identity.vid == kVid);
    CHECK(o.identity.pid == kPid);
    CHECK(o.identity.instance.empty());
    CHECK(o.identity.container.empty());
    CHECK(o.identity.legacyKey.empty());
    CHECK(o.name == L"Redragon wireless mouse");
    CHECK(o.kind == DeviceKind::Mouse);
    CHECK(o.via == L"2.4 GHz receiver");
    CHECK(o.connected);
    CHECK(!o.full);
    CHECK(o.millivolts == 0);
    CHECK(o.detail.empty());
    CHECK(o.levelText.empty());
    CHECK(o.graceSec == 1800);
}

const DeviceObservation* OneObservation(const PollContext& ctx) {
    CHECK(ctx.observations.size() == 1);
    return ctx.observations.size() == 1 ? &ctx.observations[0] : nullptr;
}

const DeviceObservation* CheckLive(const PollContext& ctx, int percent, bool charging) {
    const DeviceObservation* o = OneObservation(ctx);
    if (!o) return nullptr;
    CheckFixedIdentity(*o);
    CHECK(!o->asleep);
    CHECK(o->percent == percent);
    CHECK(o->charging == charging);
    CHECK(!o->full);
    return o;
}

const DeviceObservation* CheckAsleep(const PollContext& ctx) {
    const DeviceObservation* o = OneObservation(ctx);
    if (!o) return nullptr;
    CheckFixedIdentity(*o);
    CHECK(o->asleep);
    CHECK(o->percent == -1);
    CHECK(!o->charging);
    CHECK(!o->full);
    return o;
}

void CheckClaims(const PollContext& ctx, const std::wstring& path) {
    CHECK(ctx.IsClaimed(kVid, kPid));
    CHECK(ctx.IsInstanceClaimed(path));
}

void CheckNoIo() {
    CHECK(opens == 0);
    CHECK(flushes == 0);
    CHECK(writes == 0);
    CHECK(reads == 0);
    CHECK(calls.empty());
    CHECK(requests.empty());
    CHECK(productCalls == 0);
}

void CheckNoProduct() { CHECK(productCalls == 0); }

void CheckCallsBounded() {
    for (size_t i = 0; i < calls.size(); ++i) {
        const Call& c = calls[i];
        bool ok = c.timeoutMs > 0 && openedAtMs != 0 && c.atMs >= openedAtMs;
        LONGLONG elapsed = openedAtMs != 0 ? (LONGLONG)(c.atMs - openedAtMs) : -1;
        if (ok) {
            ok = (LONGLONG)c.timeoutMs <= kExchangeBudgetMs - elapsed + kClockSlackMs;
            ok = ok && (LONGLONG)c.timeoutMs <= kOverallBudgetMs - elapsed + kClockSlackMs;
        }
        if (!ok) {
            std::printf("FAIL [%s] %s call %zu timeout contract: timeout=%d elapsedSinceOpen=%lld\n",
                        current, c.write ? "Write" : "Read", i, c.timeoutMs, elapsed);
            ++failures;
        }
    }
}

void CheckWallBound() {
    if (!openedAtMs) return;
    const ULONGLONG wallMs = GetTickCount64() - openedAtMs;
    CHECK(wallMs < 3000);  // wide anti-hang bound around the 1500 ms exchange
    CHECK(wallMs < 5000);  // wide anti-hang bound around the 4000 ms whole attempt
}

}  // namespace

bool HidDev::Open(const HidColl& c) {
    ++opens;
    openedAtMs = GetTickCount64();
    openedPath = c.path;
    c_ = c;
    if (openDelayMs > 0) Sleep(openDelayMs);
    if (!openOk) return false;
    h_ = reinterpret_cast<HANDLE>(1);
    return true;
}

void HidDev::Close() {
    ++closes;
    h_ = INVALID_HANDLE_VALUE;
}

void HidDev::Flush() {
    ++flushes;
    if (flushDelayMs > 0) Sleep(flushDelayMs);
}

bool HidDev::Write(const std::vector<BYTE>& data, int timeoutMs) {
    ++writes;
    calls.push_back(Call{ true, timeoutMs, GetTickCount64() });
    requests.push_back(data);
    lastRequest = data;
    if (writeDelayMs > 0) Sleep(writeDelayMs);
    if (!writeOk) return false;
    // Echo the sequence actually sent by the driver. This avoids assuming a private initial value
    // while still letting each simulated frame be for this request (or deliberately offset from it).
    for (Reply& reply : replies) {
        if (!reply.echoSeq || data.size() < 3 || reply.bytes.size() < 3) continue;
        const USHORT seq = (USHORT)((data[1] | ((USHORT)data[2] << 8)) + reply.seqDelta);
        reply.bytes[1] = (BYTE)(seq & 0xFF);
        reply.bytes[2] = (BYTE)(seq >> 8);
    }
    return true;
}

int HidDev::Read(std::vector<BYTE>& buf, int timeoutMs) {
    ++reads;
    calls.push_back(Call{ false, timeoutMs, GetTickCount64() });
    if (replies.empty()) {
        if (immediateReadErrors > 0) {
            --immediateReadErrors;
            return -1;
        }
        if (timeoutMs > 0) Sleep((DWORD)timeoutMs);
        return -1;
    }
    Reply reply = replies.front();
    if (reply.delayMs > 0) {
        const int waitMs = timeoutMs > 0 ? std::min(reply.delayMs, timeoutMs) : 0;
        if (waitMs > 0) Sleep((DWORD)waitMs);
        if (reply.delayMs > timeoutMs) return -1;
    }
    replies.pop_front();
    buf = std::move(reply.bytes);
    return (int)buf.size();
}

std::wstring HidProduct(const HidColl&) {
    ++productCalls;
    return L"K1NG M999";  // a tempting dynamic name which no path may read or copy
}

int main() {
    // Captured request/reply precedent: 04 1C 00 1A 02 -> 04 1C 00 1A 02 00 00 00 61 00.
    // Only the sequence bytes are echoed from the actual production request; initial sequence is
    // deliberately not asserted. The 97% and state 0 are the captured literals.
    {
        Begin("captured 97% state 0: exact request, live observation and both claims");
        PollContext ctx;
        ctx.colls = MixedReceiver();
        PushReply(Report(97, 0));
        const ULONGLONG t0 = GetTickCount64();
        PollRedragonEvision(ctx);
        CHECK(GetTickCount64() - t0 < 3000);
        CHECK(opens == 1 && openedPath == L"vendor");
        CHECK(flushes == 1 && writes == 1 && reads == 1);
        CheckExactRequest();
        const DeviceObservation* o = CheckLive(ctx, 97, false);
        if (o) CHECK(MakeIdentity(o->identity).key == L"builtin:320F:226F");
        CheckClaims(ctx, L"vendor");
        CHECK(!ctx.IsInstanceClaimed(L"mouse") && !ctx.IsInstanceClaimed(L"other-vendor"));
        CheckNoProduct();
        CheckCallsBounded();
        CheckWallBound();
    }

    // Percent 0/100 and state 0/1/2 boundaries are valid; states 1 and 2 mean charging, never full.
    {
        struct Case { int percent; BYTE state; bool charging; };
        const Case cases[] = { { 0, 0, false }, { 100, 2, true }, { 55, 1, true } };
        for (const Case& tc : cases) {
            Begin("valid percentage/state boundary produces a live reading");
            PollContext ctx;
            ctx.colls.push_back(Collection(L"vendor"));
            std::vector<BYTE> reply = Report((BYTE)tc.percent, tc.state);
            if (tc.percent == 100) reply.resize(10);  // exactly the protocol's minimum reply length
            PushReply(std::move(reply));
            PollRedragonEvision(ctx);
            CHECK(opens == 1 && openedPath == L"vendor");
            CHECK(flushes == 1 && writes == 1 && reads == 1);
            CheckExactRequest();
            const DeviceObservation* o = CheckLive(ctx, tc.percent, tc.charging);
            if (o) CHECK(!o->full);
            CheckClaims(ctx, L"vendor");
            CheckNoProduct();
            CheckCallsBounded();
            CheckWallBound();
        }
    }

    // Two consecutive public polls use different, incrementing request sequences. A valid-looking
    // frame echoing round one's sequence is stale during round two and must be skipped; the frame
    // echoing round two's actual request is accepted. No private initial value is assumed.
    {
        Begin("two public polls increment sequence and a previous request's echoed frame is stale");
        PollContext first;
        first.colls.push_back(Collection(L"vendor-round-1"));
        PushReply(Report(61, 0));
        PollRedragonEvision(first);
        CHECK(opens == 1 && openedPath == L"vendor-round-1" && writes == 1 && reads == 1);
        CheckExactRequest();
        CheckLive(first, 61, false);
        CheckClaims(first, L"vendor-round-1");
        CheckNoProduct();
        CheckCallsBounded();
        CheckWallBound();
        const USHORT previousSeq = RequestSequence();
        const USHORT expectedNext = NextSequence(previousSeq);
        CHECK(expectedNext != previousSeq);

        ClearTransport();
        Reply stale{ Report(88, 1), false, 0, 0 };
        stale.bytes[1] = (BYTE)(previousSeq & 0xFF);
        stale.bytes[2] = (BYTE)(previousSeq >> 8);
        replies.push_back(stale);
        PushReply(Report(62, 2));
        PollContext second;
        second.colls.push_back(Collection(L"vendor-round-2"));
        PollRedragonEvision(second);
        CHECK(opens == 1 && openedPath == L"vendor-round-2" && flushes == 1 && writes == 1 && reads == 2);
        CheckExactRequest();
        CHECK(RequestSequence() == expectedNext);
        CHECK(RequestSequence() != previousSeq);
        CheckLive(second, 62, true);  // the stale 88%/charging frame did not win
        CheckClaims(second, L"vendor-round-2");
        CheckNoProduct();
        CheckCallsBounded();
        CheckWallBound();
    }

    // Keep-alive, malformed headers/commands/sequence/reserved bytes and a truncated frame are
    // noise: skip each within the same reply, never send another request, then accept the good frame.
    {
        Begin("keep-alive and mismatched/truncated frames are skipped without resending");
        PollContext ctx;
        ctx.colls = MixedReceiver();
        replies.push_back(Reply{ CapturedKeepAlive(), false, 0, 0 });
        { std::vector<BYTE> r = Report(66, 1); r[0] = 0x05; PushReply(std::move(r)); }  // wrong report id
        { std::vector<BYTE> r = Report(66, 1); r[3] = 0x1B; PushReply(std::move(r)); }  // wrong command
        replies.push_back(Reply{ Report(66, 1), true, 1, 0 });  // another sequence, not this request
        { std::vector<BYTE> r = Report(66, 1); r[5] = 1; PushReply(std::move(r)); }
        { std::vector<BYTE> r = Report(66, 1); r[6] = 1; PushReply(std::move(r)); }
        { std::vector<BYTE> r = Report(66, 1); r.resize(9); PushReply(std::move(r)); }
        PushReply(Report(42, 0));
        const int frames = (int)replies.size();
        PollRedragonEvision(ctx);
        CHECK(frames == 8 && reads == frames);
        CHECK(opens == 1 && openedPath == L"vendor" && flushes == 1 && writes == 1);
        CHECK(requests.size() == 1);
        CheckExactRequest();
        CheckLive(ctx, 42, false);  // none of the earlier valid-looking payloads won
        CheckClaims(ctx, L"vendor");
        CheckNoProduct();
        CheckCallsBounded();
        CheckWallBound();
    }

    // A confirmed reply for this request with 101% is terminal invalid: no clamp, no later-frame
    // laundering. It becomes the one sleep observation and the next round can retry with a new sequence.
    {
        Begin("percent 101 is terminal invalid, not clamped and not washed out by a later good frame");
        PollContext ctx;
        ctx.colls.push_back(Collection(L"vendor"));
        PushReply(Report(101, 0));
        PushReply(Report(42, 0));
        PollRedragonEvision(ctx);
        CHECK(opens == 1 && openedPath == L"vendor" && flushes == 1 && writes == 1);
        CHECK(reads == 1);  // stopped at the confirmed invalid value, did not consume the good frame
        CheckExactRequest();
        CheckAsleep(ctx);
        CheckClaims(ctx, L"vendor");
        CheckNoProduct();
        CheckCallsBounded();
        CheckWallBound();
        const USHORT failedSeq = RequestSequence();
        PollRedragonEvision(ctx);  // same-round repeat: model claim already set, no I/O or new observation
        CHECK(opens == 1 && flushes == 1 && writes == 1 && reads == 1 && ctx.observations.size() == 1);
        CheckNoProduct();

        ClearTransport();
        PollContext retry;
        retry.colls.push_back(Collection(L"vendor-next-round"));
        PushReply(Report(64, 0));
        PollRedragonEvision(retry);
        CHECK(opens == 1 && writes == 1 && reads == 1);
        CheckLive(retry, 64, false);
        CHECK(RequestSequence() == NextSequence(failedSeq));
        CheckClaims(retry, L"vendor-next-round");
        CheckNoProduct();
        CheckCallsBounded();
        CheckWallBound();
    }

    // State > 2 is likewise a terminal invalid reply, even if a subsequent frame looks good.
    {
        Begin("state 3 is terminal invalid and a later good frame does not make it live");
        PollContext ctx;
        ctx.colls.push_back(Collection(L"vendor"));
        PushReply(Report(55, 3));
        PushReply(Report(42, 0));
        PollRedragonEvision(ctx);
        CHECK(opens == 1 && openedPath == L"vendor" && flushes == 1 && writes == 1 && reads == 1);
        CheckExactRequest();
        CheckAsleep(ctx);
        CheckClaims(ctx, L"vendor");
        CheckNoProduct();
        CheckCallsBounded();
        CheckWallBound();
    }

    // Open failure still owns the first matching collection: one asleep observation and both claims,
    // no Flush/Write/Read. Same context is inert; a new round can try again with a fresh context.
    {
        Begin("open failure: one asleep observation, both claims, no write/read; retry next round");
        openOk = false;
        PollContext ctx;
        ctx.colls = MixedReceiver();
        PollRedragonEvision(ctx);
        CHECK(opens == 1 && openedPath == L"vendor" && flushes == 0 && writes == 0 && reads == 0);
        CHECK(requests.empty());
        CheckAsleep(ctx);
        CheckClaims(ctx, L"vendor");
        CheckNoProduct();
        CheckWallBound();
        PollRedragonEvision(ctx);
        CHECK(opens == 1 && flushes == 0 && writes == 0 && reads == 0 && ctx.observations.size() == 1);
        CheckNoProduct();

        ClearTransport();
        PollContext retry;
        retry.colls.push_back(Collection(L"vendor-retry"));
        PushReply(Report(73, 1));
        PollRedragonEvision(retry);
        CHECK(opens == 1 && flushes == 1 && writes == 1 && reads == 1);
        CheckLive(retry, 73, true);
        CheckClaims(retry, L"vendor-retry");
        CheckNoProduct();
        CheckCallsBounded();
        CheckWallBound();
    }

    // Write failure: one exact request was attempted, no meaningless Read, one sleep observation and
    // both claims. Retry happens only in a new PollContext and uses the next 16-bit sequence.
    {
        Begin("write failure: one attempt, zero reads, asleep+claims; next round retries with next seq");
        writeOk = false;
        PollContext ctx;
        ctx.colls = MixedReceiver();
        PollRedragonEvision(ctx);
        CHECK(opens == 1 && openedPath == L"vendor" && flushes == 1 && writes == 1 && reads == 0);
        CheckExactRequest();
        CheckAsleep(ctx);
        CheckClaims(ctx, L"vendor");
        CheckNoProduct();
        CheckCallsBounded();
        CheckWallBound();
        const USHORT failedSeq = RequestSequence();
        PollRedragonEvision(ctx);
        CHECK(opens == 1 && flushes == 1 && writes == 1 && reads == 0 && ctx.observations.size() == 1);
        CheckNoProduct();

        ClearTransport();
        PollContext retry;
        retry.colls.push_back(Collection(L"vendor-retry"));
        PushReply(Report(64, 2));
        PollRedragonEvision(retry);
        CHECK(opens == 1 && openedPath == L"vendor-retry" && flushes == 1 && writes == 1 && reads == 1);
        CheckExactRequest();
        CHECK(RequestSequence() == NextSequence(failedSeq));
        CheckLive(retry, 64, true);
        CheckClaims(retry, L"vendor-retry");
        CheckNoProduct();
        CheckCallsBounded();
        CheckWallBound();
    }

    // No reply/timed-out read: the single request is not repeated, the real blocking contract of
    // Read is modeled, timeouts are positive and within the remaining single-window budget.
    {
        Begin("no reply/timed-out read: one asleep observation, claims and no resent request");
        PollContext ctx;
        ctx.colls.push_back(Collection(L"vendor"));
        PollRedragonEvision(ctx);
        CHECK(opens == 1 && openedPath == L"vendor" && flushes == 1 && writes == 1);
        CHECK(reads >= 1);
        CHECK(requests.size() == 1);
        CheckExactRequest();
        CheckAsleep(ctx);
        CheckClaims(ctx, L"vendor");
        CheckNoProduct();
        CheckCallsBounded();
        CheckWallBound();
    }

    // A read error/timeout return (-1) is not a short noise frame. It must end this attempt
    // immediately: one Read only, no resent request, no retry spin until the exchange deadline,
    // and the same single asleep/unknown/non-charging observation with both claims. If a buggy
    // implementation calls Read again, the mock's second call blocks like a normal timeout.
    {
        Begin("immediate Read failure: one Read, immediate asleep observation, no resend or fake reading");
        immediateReadErrors = 1;
        PollContext ctx;
        ctx.colls.push_back(Collection(L"vendor"));
        const ULONGLONG started = GetTickCount64();
        PollRedragonEvision(ctx);
        const ULONGLONG elapsed = GetTickCount64() - started;
        CHECK(opens == 1 && openedPath == L"vendor" && flushes == 1 && writes == 1);
        CHECK(reads == 1);
        if (reads != 1) std::printf("  observed reads=%d (expected 1)\n", reads);
        CHECK(requests.size() == 1);
        CHECK(elapsed < 1000);  // wide guard: do not sit out the 1500 ms exchange on an immediate error
        if (elapsed >= 1000) std::printf("  observed elapsedMs=%llu (expected <1000)\n", (unsigned long long)elapsed);
        CheckExactRequest();
        CheckAsleep(ctx);
        CheckClaims(ctx, L"vendor");
        CheckNoProduct();
        CheckCallsBounded();
        CheckWallBound();
    }

    // Noise consumes wall time but never renews the exchange deadline. Four 320 ms keep-alives
    // total 1280 ms; the good reply is another 320 ms away, beyond the original 1500 ms budget.
    // The mock obeys the Read timeout, so the late good frame cannot be accepted by resetting time.
    {
        Begin("keep-alive arrivals do not reset the absolute exchange deadline");
        PollContext ctx;
        ctx.colls.push_back(Collection(L"vendor"));
        for (int i = 0; i < 4; ++i) PushReply(CapturedKeepAlive(), 320);
        PushReply(Report(42, 0), 320);
        PollRedragonEvision(ctx);
        CHECK(opens == 1 && openedPath == L"vendor" && flushes == 1 && writes == 1);
        CHECK(reads >= 3);  // the first noise frames were read and skipped, not treated as success
        CHECK(requests.size() == 1);
        CheckExactRequest();
        CheckAsleep(ctx);
        CheckClaims(ctx, L"vendor");
        CheckNoProduct();
        CheckCallsBounded();
        CheckWallBound();
    }

    // Open, Flush, Write and Read are all charged to the same origin: with 300+400+200 ms spent
    // before the reply, Write/Read timeouts must shrink accordingly instead of restarting at 1500.
    {
        Begin("open, flush and slow write share the exchange origin with reads");
        openDelayMs = 300;
        flushDelayMs = 400;
        writeDelayMs = 200;
        PollContext ctx;
        ctx.colls.push_back(Collection(L"vendor"));
        PushReply(Report(87, 1), 100);
        PollRedragonEvision(ctx);
        CHECK(opens == 1 && openedPath == L"vendor" && flushes == 1 && writes == 1 && reads == 1);
        CheckExactRequest();
        CheckLive(ctx, 87, true);
        CheckClaims(ctx, L"vendor");
        CheckNoProduct();
        CheckCallsBounded();
        CheckWallBound();
    }

    // Multiple matching collections: only the first is processed. The second is neither opened nor
    // claimed, and a same-round repeat is inert because the model is claimed.
    {
        Begin("multiple matching collections: only the first is opened, observed and instance-claimed");
        PollContext ctx;
        ctx.colls.push_back(Collection(L"mouse", kVid, kPid, 0x0001, 0x0002));
        ctx.colls.push_back(Collection(L"vendor-a"));
        ctx.colls.push_back(Collection(L"vendor-b"));
        PushReply(Report(61, 0));
        PollRedragonEvision(ctx);
        CHECK(opens == 1 && openedPath == L"vendor-a" && flushes == 1 && writes == 1 && reads == 1);
        CheckExactRequest();
        CheckLive(ctx, 61, false);
        CheckClaims(ctx, L"vendor-a");
        CHECK(!ctx.IsInstanceClaimed(L"vendor-b"));
        CheckNoProduct();
        CheckCallsBounded();
        CheckWallBound();
        PollRedragonEvision(ctx);
        CHECK(opens == 1 && openedPath == L"vendor-a" && writes == 1 && reads == 1 && ctx.observations.size() == 1);
        CHECK(!ctx.IsInstanceClaimed(L"vendor-b"));
        CheckNoProduct();
    }

    // The same one-attempt rule applies when the first matching collection fails to exchange.
    {
        Begin("multiple matching collections with write failure: one asleep observation, no second open");
        writeOk = false;
        PollContext ctx;
        ctx.colls.push_back(Collection(L"vendor-a"));
        ctx.colls.push_back(Collection(L"vendor-b"));
        PollRedragonEvision(ctx);
        CHECK(opens == 1 && openedPath == L"vendor-a" && flushes == 1 && writes == 1 && reads == 0);
        CheckExactRequest();
        CheckAsleep(ctx);
        CheckClaims(ctx, L"vendor-a");
        CHECK(!ctx.IsInstanceClaimed(L"vendor-b"));
        CheckNoProduct();
        CheckCallsBounded();
        CheckWallBound();
        PollRedragonEvision(ctx);
        CHECK(opens == 1 && writes == 1 && reads == 0 && ctx.observations.size() == 1);
        CheckNoProduct();
    }

    // Pre-existing model/instance claims suppress all HID I/O and output for this round.
    {
        Begin("pre-existing model claim: zero HID I/O, no observation, no instance claim");
        PollContext ctx;
        ctx.colls = MixedReceiver();
        ctx.Claim(kVid, kPid);
        PollRedragonEvision(ctx);
        CheckNoIo();
        CHECK(ctx.observations.empty());
        CHECK(ctx.IsClaimed(kVid, kPid));
        CHECK(ctx.claimedInstances.empty());
        CheckNoProduct();
    }
    {
        Begin("pre-existing instance claim: zero HID I/O, no observation, no new model claim");
        PollContext ctx;
        ctx.colls.push_back(Collection(L"vendor"));
        ctx.ClaimInstance(L"vendor");
        PollRedragonEvision(ctx);
        CheckNoIo();
        CHECK(ctx.observations.empty());
        CHECK(ctx.IsInstanceClaimed(L"vendor"));
        CHECK(!ctx.IsClaimed(kVid, kPid));
        CheckNoProduct();
    }

    // Every precise matching dimension is necessary. Shared vendor family/PID, ordinary mouse and
    // other-vendor pages/usages must cause no open, product query, observation or claim.
    {
        Begin("exact VID/PID/page/usage filtering: mismatches have zero HID I/O and no claims");
        struct Rejected { const char* label; HidColl coll; };
        std::vector<Rejected> rejected = {
            { "wrong VID (046D:226F FF1C:0092)", Collection(L"wrong-vid", 0x046D, kPid) },
            { "shared-family ATK PID 320F:5088 FF1C:0092", Collection(L"atk-pid", kVid, 0x5088) },
            { "ordinary mouse collection 0001:0002", Collection(L"ordinary-mouse", kVid, kPid, 0x0001, 0x0002) },
            { "other-vendor collection FF00:0000", Collection(L"other-vendor", kVid, kPid, 0xFF00, 0x0000) },
            { "target page FF1C with wrong usage 0091", Collection(L"wrong-usage", kVid, kPid, 0xFF1C, 0x0091) },
            { "unrelated vendor/page/product 046D:C547 FF00:0001",
              Collection(L"unrelated", 0x046D, 0xC547, 0xFF00, 0x0001) },
        };
        for (const Rejected& tc : rejected) {
            ClearTransport();
            current = tc.label;
            PollContext ctx;
            ctx.colls.push_back(tc.coll);
            PollRedragonEvision(ctx);
            CheckNoIo();
            CHECK(ctx.observations.empty());
            CHECK(ctx.claimed.empty());
            CHECK(ctx.claimedInstances.empty());
            CHECK(!ctx.IsClaimed(kVid, kPid));
            CheckNoProduct();
        }
        ClearTransport();
        current = "empty/no-match collection list";
        PollContext empty;
        PollRedragonEvision(empty);
        CheckNoIo();
        CHECK(empty.observations.empty());
        CHECK(empty.claimed.empty());
        CHECK(empty.claimedInstances.empty());
        CheckNoProduct();
    }

    // Stable Builtin+VID/PID identity survives a new path/product and success -> sleep. The public
    // reconciler owns retention: current percent is unknown while lastPercent keeps the last reading.
    {
        Begin("stable identity and public reconciler: live 97 then sleep keeps lastPercent, not current percent");
        PollContext liveCtx;
        liveCtx.colls.push_back(Collection(L"usb-port-1", kVid, kPid, 0xFF1C, 0x0092, L"K1NG M999"));
        PushReply(Report(97, 0));
        PollRedragonEvision(liveCtx);
        const DeviceObservation* live = CheckLive(liveCtx, 97, false);
        DeviceObservation liveCopy;
        Reconciler rec;
        if (live) {
            liveCopy = *live;
            CHECK(MakeIdentity(live->identity).key == L"builtin:320F:226F");
            const Reconciler::Result first = rec.Reconcile({ *live }, 1000);
            CHECK(first.snapshots.size() == 1);
            if (first.snapshots.size() == 1) {
                CHECK(first.snapshots[0].status.percent == 97);
                CHECK(first.snapshots[0].lastPercent == 97);
                CHECK(!first.snapshots[0].status.asleep);
            }
        }
        ClearTransport();
        writeOk = false;
        PollContext sleepCtx;
        sleepCtx.colls.push_back(Collection(L"usb-port-2", kVid, kPid, 0xFF1C, 0x0092, L"Other receiver name"));
        PollRedragonEvision(sleepCtx);
        const DeviceObservation* asleep = CheckAsleep(sleepCtx);
        if (live && asleep) {
            CHECK(MakeIdentity(asleep->identity).key == MakeIdentity(liveCopy.identity).key);
            CHECK(MakeIdentity(asleep->identity).key == L"builtin:320F:226F");
            const Reconciler::Result second = rec.Reconcile({ *asleep }, 2000);
            CHECK(second.snapshots.size() == 1);
            if (second.snapshots.size() == 1) {
                const DeviceSnapshot& snap = second.snapshots[0];
                CHECK(snap.identity.key == L"builtin:320F:226F");
                CHECK(snap.status.asleep && snap.status.percent == -1);
                CHECK(!snap.status.charging && !snap.status.full);
                CHECK(snap.lastPercent == 97);  // core retention, not a fake current value from driver
            }
            Reconciler fresh;
            const Reconciler::Result cold = fresh.Reconcile({ *asleep }, 1000);
            CHECK(cold.snapshots.size() == 1);
            if (cold.snapshots.size() == 1) {
                CHECK(cold.snapshots[0].status.asleep && cold.snapshots[0].status.percent == -1);
                CHECK(cold.snapshots[0].lastPercent == -1);
                CHECK(!cold.snapshots[0].status.charging && !cold.snapshots[0].status.full);
            }
        }
        CheckClaims(sleepCtx, L"usb-port-2");
        CheckNoProduct();
        CheckCallsBounded();
        CheckWallBound();
    }

    // Boundedness/wrap through the public entry only. A full 16-bit period of 65535 consecutive
    // increments (1..65535, then back to the start) must not repeat early, include zero, or grow
    // beyond 16 bits. The starting value is not observed or assumed.
    {
        Begin("16-bit sequence is bounded and wraps after one full public 65535-poll cycle");
        std::vector<unsigned char> seen(65536, 0);
        bool completed = true;
        int distinct = 0;
        USHORT firstSeq = 0, previousSeq = 0;
        for (int i = 0; i < 65535; ++i) {
            ClearTransport();
            replies.push_back(Reply{ Report(50, 0), true, 0, 0 });
            PollContext ctx;
            ctx.colls.push_back(Collection(L"vendor-wrap"));
            PollRedragonEvision(ctx);
            if (writes != 1 || reads != 1 || lastRequest.size() != 32 || ctx.observations.size() != 1 ||
                ctx.observations[0].asleep || ctx.observations[0].percent != 50) {
                CHECK(writes == 1 && reads == 1 && lastRequest.size() == 32 && ctx.observations.size() == 1 &&
                      !ctx.observations[0].asleep && ctx.observations[0].percent == 50);
                completed = false;
                break;
            }
            const USHORT seq = RequestSequence();
            if (seq == 0 || seen[seq] != 0 || (i > 0 && seq != NextSequence(previousSeq))) {
                CHECK(seq != 0);
                if (i > 0) CHECK(seq == NextSequence(previousSeq));
                CHECK(seen[seq] == 0);
                completed = false;
                break;
            }
            if (i == 0) firstSeq = seq;
            seen[seq] = 1;
            ++distinct;
            previousSeq = seq;
        }
        if (completed) {
            CHECK(distinct == 65535);
            CHECK(seen[0] == 0);
            ClearTransport();
            replies.push_back(Reply{ Report(51, 0), true, 0, 0 });
            PollContext wrapped;
            wrapped.colls.push_back(Collection(L"vendor-wrap"));
            PollRedragonEvision(wrapped);
            CHECK(writes == 1 && reads == 1 && wrapped.observations.size() == 1);
            CHECK(RequestSequence() == firstSeq);
            CHECK(RequestSequence() != 0);
            CheckExactRequest();
            CheckLive(wrapped, 51, false);
            CheckClaims(wrapped, L"vendor-wrap");
        }
        CheckNoProduct();
    }

    if (failures) {
        std::printf("Redragon Evision driver tests: %d failure(s)\n", failures);
        return 1;
    }
    std::printf("Redragon Evision driver tests passed (protocol, filtering, identity/claims, failures, budgets, wrap).\n");
    return 0;
}
