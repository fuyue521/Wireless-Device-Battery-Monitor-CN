// PollSinowealthReceiver through the real CN driver/decoder and the existing default HidDev seam.
#include "../src/drivers/drivers.h"

#include <cstdio>
#include <utility>

namespace {

enum class CallKind { Open, SetFeature, GetFeature, Close };

struct Reply {
    bool ok;
    std::vector<BYTE> bytes;
};

struct Call {
    CallKind kind = CallKind::Open;
    ULONGLONG start = 0, end = 0;
    std::wstring path;
    std::vector<BYTE> data;
    BYTE reportId = 0;
    bool ok = false;
};

std::vector<Call> calls;
std::vector<Reply> getReplies;
std::vector<int> setResults;
std::vector<int> setDelays;
std::vector<int> getDelays;
int openDelayMs = 0;
int closeDelayMs = 0;
bool openOk = true;
int forbidden = 0;
int productCalls = 0;
int forbiddenTotal = 0;
int productTotal = 0;
HidColl lastOpened;

constexpr USHORT kVid = 0x258A;
constexpr USHORT kPid = 0x002F;
constexpr ULONGLONG kNoWaitGapMs = 80;

ULONGLONG Now() { return GetTickCount64(); }

HidColl MakeColl(const wchar_t* path, USHORT vid = kVid, USHORT pid = kPid) {
    HidColl c;
    c.product = L"Product string must neither select the device nor name it";
    c.path = path;
    c.vid = vid;
    c.pid = pid;
    c.iface = 1;
    c.caps.UsagePage = 0xFF00;
    c.caps.Usage = 0x0001;
    c.caps.FeatureReportByteLength = 8;
    c.caps.InputReportByteLength = 0;
    c.caps.OutputReportByteLength = 0;
    return c;
}

std::vector<BYTE> LinkRequest() { return { 0x05, 0x80, 0, 0, 0, 0, 0, 0 }; }
std::vector<BYTE> BatteryRequest() { return { 0x05, 0x90, 0, 0, 0, 0, 0, 0 }; }
std::vector<BYTE> LinkReply(BYTE link = 1) { return { 0x05, 0x80, link, 0, 0, 0, 0, 0 }; }
std::vector<BYTE> BatteryReply(BYTE percent = 94, BYTE marker = 0x11) {
    return { 0x05, 0x90, marker, percent, 0, 0, 0, 0 };
}

std::vector<Reply> Valid(BYTE percent = 94) {
    return { { true, LinkReply(1) }, { true, BatteryReply(percent) } };
}

void Reset() {
    forbiddenTotal += forbidden;
    productTotal += productCalls;
    forbidden = 0;
    productCalls = 0;
    calls.clear();
    getReplies.clear();
    setResults.clear();
    setDelays.clear();
    getDelays.clear();
    openDelayMs = 0;
    closeDelayMs = 0;
    openOk = true;
    lastOpened = HidColl{};
}

int PopDelay(std::vector<int>& queue) {
    if (queue.empty()) return 0;
    int delay = queue.front();
    queue.erase(queue.begin());
    return delay;
}

bool PopSetResult() {
    if (setResults.empty()) return true;
    bool ok = setResults.front() != 0;
    setResults.erase(setResults.begin());
    return ok;
}

Reply PopReply() {
    if (getReplies.empty()) return { false, {} };
    Reply reply = std::move(getReplies.front());
    getReplies.erase(getReplies.begin());
    return reply;
}

PollContext Poll(std::vector<HidColl> colls, std::vector<Reply> script) {
    getReplies = std::move(script);
    PollContext ctx;
    ctx.colls = std::move(colls);
    PollSinowealthReceiver(ctx);
    return ctx;
}

std::vector<Call> Controls() {
    std::vector<Call> result;
    for (const auto& call : calls)
        if (call.kind == CallKind::SetFeature || call.kind == CallKind::GetFeature) result.push_back(call);
    return result;
}

size_t CountKind(CallKind kind) {
    size_t count = 0;
    for (const auto& call : calls)
        if (call.kind == kind) ++count;
    return count;
}

bool NoClaims(const PollContext& ctx) { return ctx.claimed.empty() && ctx.claimedInstances.empty(); }

}  // namespace

bool HidDev::Open(const HidColl&) {
    ++forbidden;
    return false;
}

bool HidDev::OpenReadOnly(const HidColl&) {
    ++forbidden;
    return false;
}

bool HidDev::OpenFeatureOnly(const HidColl& c) {
    Call call;
    call.kind = CallKind::Open;
    call.start = Now();
    call.path = c.path;
    if (openDelayMs) Sleep((DWORD)openDelayMs);
    call.ok = openOk;
    c_ = c;
    if (openOk) {
        h_ = reinterpret_cast<HANDLE>(1);
        lastOpened = c;
    } else {
        h_ = INVALID_HANDLE_VALUE;
    }
    call.end = Now();
    calls.push_back(std::move(call));
    return openOk;
}

void HidDev::Close() {
    if (h_ == INVALID_HANDLE_VALUE) return;
    Call call;
    call.kind = CallKind::Close;
    call.start = Now();
    call.path = c_.path;
    if (closeDelayMs) Sleep((DWORD)closeDelayMs);
    h_ = INVALID_HANDLE_VALUE;
    call.ok = true;
    call.end = Now();
    calls.push_back(std::move(call));
}

bool HidDev::Write(const std::vector<BYTE>&, int) {
    ++forbidden;
    return false;
}

int HidDev::WriteAndRead(const std::vector<BYTE>&, std::vector<BYTE>&, int, bool* writeSucceeded) {
    ++forbidden;
    if (writeSucceeded) *writeSucceeded = false;
    return -1;
}

int HidDev::Read(std::vector<BYTE>&, int) {
    ++forbidden;
    return -1;
}

int HidDev::SetOutputAndRead(const std::vector<BYTE>&, std::vector<BYTE>&, int) {
    ++forbidden;
    return -1;
}

void HidDev::Flush() { ++forbidden; }

bool HidDev::SetFeature(const std::vector<BYTE>& data) {
    Call call;
    call.kind = CallKind::SetFeature;
    call.start = Now();
    call.path = c_.path;
    call.data = data;
    int delay = PopDelay(setDelays);
    if (delay) Sleep((DWORD)delay);
    call.ok = h_ != INVALID_HANDLE_VALUE && PopSetResult();
    call.end = Now();
    calls.push_back(std::move(call));
    return call.ok;
}

bool HidDev::GetFeature(BYTE reportId, std::vector<BYTE>& out) {
    Call call;
    call.kind = CallKind::GetFeature;
    call.start = Now();
    call.path = c_.path;
    call.reportId = reportId;
    int delay = PopDelay(getDelays);
    if (delay) Sleep((DWORD)delay);
    Reply reply = h_ == INVALID_HANDLE_VALUE ? Reply{ false, {} } : PopReply();
    call.ok = reply.ok;
    if (reply.ok) out = std::move(reply.bytes);
    else out.clear();
    call.data = out;
    call.end = Now();
    calls.push_back(std::move(call));
    return call.ok;
}

bool HidDev::GetFeatureByte(BYTE, BYTE&) {
    ++forbidden;
    return false;
}

bool HidDev::GetInputReport(BYTE, std::vector<BYTE>&) {
    ++forbidden;
    return false;
}

std::wstring HidProduct(const HidColl&) {
    ++productCalls;
    return L"must not query the product string";
}

int main() {
#define CHECK(expr)                                                                                     \
    do {                                                                                                \
        if (!(expr)) {                                                                                  \
            std::fprintf(stderr, "FAIL line %d: expected %s\n", __LINE__, #expr);                      \
            std::fflush(stderr);                                                                        \
            return 1;                                                                                   \
        }                                                                                               \
    } while (0)

    Reset();
    DeviceIdentity firstIdentity;
    auto FreshRetry = []() -> bool {
        Reset();
        HidColl c = MakeColl(L"receiver-retry");
        PollContext ctx = Poll({ c }, Valid(94));
        auto controls = Controls();
        return ctx.observations.size() == 1 && ctx.observations[0].percent == 94 &&
               ctx.IsClaimed(kVid, kPid) && ctx.IsInstanceClaimed(c) && ctx.claimed.size() == 1 &&
               ctx.claimedInstances.size() == 1 && controls.size() == 4 &&
               controls[0].kind == CallKind::SetFeature && controls[0].data == LinkRequest() && controls[0].ok &&
               controls[1].kind == CallKind::GetFeature && controls[1].reportId == 5 && controls[1].ok &&
               controls[2].kind == CallKind::SetFeature && controls[2].data == BatteryRequest() && controls[2].ok &&
               controls[3].kind == CallKind::GetFeature && controls[3].reportId == 5 && controls[3].ok;
    };

    // 0, 94 and 100 are real percentages. Each successful poll does exactly two feature exchanges
    // and only uses the zero-access feature open.
    const BYTE levels[] = { 0, 94, 100 };
    for (BYTE level : levels) {
        Reset();
        HidColl coll = MakeColl(L"receiver-success");
        ULONGLONG started = Now();
        PollContext ctx = Poll({ coll }, Valid(level));
        ULONGLONG elapsed = Now() - started;
        if (ctx.observations.size() != 1) {
            std::fprintf(stderr, "FAIL line %d: expected exactly 1 observation, got %zu\n", __LINE__,
                         ctx.observations.size());
            return 1;
        }

        auto controls = Controls();
        if (controls.size() != 4) {
            std::fprintf(stderr, "FAIL line %d: expected 4 feature controls, got %zu\n", __LINE__, controls.size());
            return 1;
        }
        CHECK(calls.front().kind == CallKind::Open && calls.front().ok && lastOpened.path == coll.path);
        CHECK(CountKind(CallKind::Open) == 1 && CountKind(CallKind::Close) == 1 &&
              calls.back().kind == CallKind::Close);
        CHECK(controls[0].kind == CallKind::SetFeature && controls[0].ok && controls[0].data == LinkRequest());
        CHECK(controls[1].kind == CallKind::GetFeature && controls[1].ok && controls[1].reportId == 5 &&
              controls[1].data == LinkReply(1));
        CHECK(controls[2].kind == CallKind::SetFeature && controls[2].ok && controls[2].data == BatteryRequest());
        CHECK(controls[3].kind == CallKind::GetFeature && controls[3].ok && controls[3].reportId == 5 &&
              controls[3].data == BatteryReply(level));
        CHECK(controls[1].start >= controls[0].end && controls[1].start - controls[0].end >= 80);
        CHECK(controls[3].start >= controls[2].end && controls[3].start - controls[2].end >= 80);
        CHECK(elapsed < 1500);

        const DeviceObservation& o = ctx.observations[0];
        CHECK(o.identity.source == DeviceSource::Builtin);
        CHECK(o.identity.vid == kVid && o.identity.pid == kPid);
        CHECK(o.identity.instance.empty() && o.identity.container.empty() && o.identity.legacyKey.empty());
        CHECK(o.name == L"Sinowealth wireless mouse");
        CHECK(o.kind == DeviceKind::Mouse && o.via == L"2.4 GHz receiver");
        CHECK(o.percent == level);
        CHECK(!o.charging && !o.full && !o.asleep && o.connected);
        CHECK(o.millivolts == 0 && o.graceSec == 0 && o.detail.empty() && o.levelText.empty());
        DeviceIdentity identity = MakeIdentity(o.identity);
        CHECK(identity.key == L"builtin:258A:002F");
        CHECK(identity.source == DeviceSource::Builtin && identity.vid == kVid && identity.pid == kPid);
        CHECK(identity.instance.empty() && identity.container.empty() && identity.legacyKey.empty());
        if (level == 0) firstIdentity = identity;
        else CHECK(identity == firstIdentity);
        CHECK(ctx.IsClaimed(kVid, kPid) && ctx.claimed.size() == 1);
        CHECK(ctx.IsInstanceClaimed(coll) && ctx.IsInstanceClaimed(coll.path) && ctx.claimedInstances.size() == 1);

        // The same round is already processed: no second open, command, wait or observation.
        calls.clear();
        getReplies.clear();
        setResults.clear();
        setDelays.clear();
        getDelays.clear();
        PollSinowealthReceiver(ctx);
        CHECK(calls.empty());
        CHECK(ctx.observations.size() == 1 && ctx.observations[0].percent == level);
        CHECK(ctx.claimed.size() == 1 && ctx.claimedInstances.size() == 1);
    }

    // Path and product string are not identity; another round reads again from the link query.
    Reset();
    HidColl other = MakeColl(L"receiver-different-path");
    other.product = L"Some other product string";
    PollContext otherCtx = Poll({ other }, Valid(87));
    CHECK(otherCtx.observations.size() == 1 && otherCtx.observations[0].percent == 87);
    CHECK(MakeIdentity(otherCtx.observations[0].identity) == firstIdentity);
    CHECK(otherCtx.observations[0].identity.instance.empty() && otherCtx.observations[0].identity.container.empty() &&
          otherCtx.observations[0].identity.legacyKey.empty());
    CHECK(otherCtx.IsClaimed(kVid, kPid) && otherCtx.IsInstanceClaimed(other));
    auto otherControls = Controls();
    CHECK(otherControls.size() == 4 && otherControls[0].data == LinkRequest() &&
          otherControls[2].data == BatteryRequest());

    HidColl coll = MakeColl(L"receiver-failures");

    // Open failure: no feature call and no claim; the next context retries from 05 80.
    Reset();
    openOk = false;
    {
        PollContext ctx = Poll({ coll }, Valid(94));
        CHECK(ctx.observations.empty() && NoClaims(ctx));
        CHECK(calls.size() == 1 && calls[0].kind == CallKind::Open && !calls[0].ok);
        CHECK(FreshRetry());
    }

    // A failed link SetFeature is not followed by a GetFeature or the battery command.
    Reset();
    setResults = { 0 };
    {
        PollContext ctx = Poll({ coll }, Valid(94));
        CHECK(ctx.observations.empty() && NoClaims(ctx));
        auto controls = Controls();
        CHECK(controls.size() == 1 && controls[0].kind == CallKind::SetFeature && !controls[0].ok &&
              controls[0].data == LinkRequest());
        CHECK(CountKind(CallKind::Close) == 1);
        CHECK(FreshRetry());
    }

    // A failed link GetFeature is final for this round, even if another reply is scripted.
    Reset();
    {
        PollContext ctx = Poll({ coll }, { { false, {} }, { true, BatteryReply(94) } });
        CHECK(ctx.observations.empty() && NoClaims(ctx));
        auto controls = Controls();
        CHECK(controls.size() == 2 && controls[0].kind == CallKind::SetFeature && controls[0].ok &&
              controls[1].kind == CallKind::GetFeature && !controls[1].ok);
        CHECK(CountKind(CallKind::Close) == 1);
        CHECK(FreshRetry());
    }

    // A failed second SetFeature cannot produce a reading or a claim.
    Reset();
    setResults = { 1, 0 };
    {
        PollContext ctx = Poll({ coll }, Valid(94));
        CHECK(ctx.observations.empty() && NoClaims(ctx));
        auto controls = Controls();
        CHECK(controls.size() == 3 && controls[0].data == LinkRequest() && controls[1].reportId == 5 &&
              controls[2].kind == CallKind::SetFeature && !controls[2].ok && controls[2].data == BatteryRequest());
        CHECK(CountKind(CallKind::Close) == 1);
        CHECK(FreshRetry());
    }

    // A failed battery GetFeature is final for this round.
    Reset();
    {
        PollContext ctx = Poll({ coll }, { { true, LinkReply(1) }, { false, {} } });
        CHECK(ctx.observations.empty() && NoClaims(ctx));
        auto controls = Controls();
        CHECK(controls.size() == 4 && controls[0].ok && controls[1].ok && controls[2].ok && !controls[3].ok);
        CHECK(CountKind(CallKind::Close) == 1);
        CHECK(FreshRetry());
    }

    // Invalid link replies: wrong link byte, header/length, or no bytes. Only 05 80 is sent.
    std::vector<std::vector<BYTE>> badLinks;
    badLinks.push_back(LinkReply(0));
    badLinks.push_back(LinkReply(2));
    badLinks.push_back(LinkReply(0xFF));
    {
        auto reply = LinkReply(1);
        reply[0] = 0x04;
        badLinks.push_back(reply);
        reply = LinkReply(1);
        reply[1] = 0x81;
        badLinks.push_back(reply);
        reply = LinkReply(1);
        reply.pop_back();
        badLinks.push_back(reply);
        reply = LinkReply(1);
        reply.push_back(0);
        badLinks.push_back(reply);
        badLinks.push_back({});
    }
    for (const auto& bad : badLinks) {
        Reset();
        PollContext ctx = Poll({ coll }, { { true, bad }, { true, BatteryReply(94) } });
        CHECK(ctx.observations.empty() && NoClaims(ctx));
        auto controls = Controls();
        CHECK(controls.size() == 2 && CountKind(CallKind::SetFeature) == 1);
        CHECK(controls[0].kind == CallKind::SetFeature && controls[0].ok && controls[0].data == LinkRequest());
        CHECK(controls[1].kind == CallKind::GetFeature && controls[1].ok && controls[1].reportId == 5 &&
              controls[1].data == bad);
        CHECK(CountKind(CallKind::Close) == 1);
    }
    CHECK(FreshRetry());

    // Invalid battery replies: marker, range, echo and length. No clamp, observation or claim.
    std::vector<std::vector<BYTE>> badBatteries;
    badBatteries.push_back(BatteryReply(94, 0x10));
    badBatteries.push_back(BatteryReply(94, 0x12));
    badBatteries.push_back(BatteryReply(101));
    badBatteries.push_back(BatteryReply(255));
    {
        auto reply = BatteryReply(94);
        reply[0] = 0x04;
        badBatteries.push_back(reply);
        reply = BatteryReply(94);
        reply[1] = 0x91;
        badBatteries.push_back(reply);
        reply = BatteryReply(94);
        reply.pop_back();
        badBatteries.push_back(reply);
        reply = BatteryReply(94);
        reply.push_back(0);
        badBatteries.push_back(reply);
        badBatteries.push_back({});
    }
    for (const auto& bad : badBatteries) {
        Reset();
        PollContext ctx = Poll({ coll }, { { true, LinkReply(1) }, { true, bad } });
        CHECK(ctx.observations.empty() && NoClaims(ctx));
        auto controls = Controls();
        CHECK(controls.size() == 4 && CountKind(CallKind::SetFeature) == 2 && CountKind(CallKind::GetFeature) == 2);
        CHECK(controls[0].kind == CallKind::SetFeature && controls[0].ok && controls[0].data == LinkRequest());
        CHECK(controls[1].kind == CallKind::GetFeature && controls[1].ok && controls[1].reportId == 5 &&
              controls[1].data == LinkReply(1));
        CHECK(controls[2].kind == CallKind::SetFeature && controls[2].ok && controls[2].data == BatteryRequest());
        CHECK(controls[3].kind == CallKind::GetFeature && controls[3].ok && controls[3].reportId == 5 &&
              controls[3].data == bad);
        CHECK(CountKind(CallKind::Close) == 1);
    }
    CHECK(FreshRetry());

    // Every filter field is required; a rejected collection is never opened and causes no I/O.
    std::vector<HidColl> rejected;
    {
        HidColl c = MakeColl(L"wrong-vid");
        c.vid = 0x258B;
        rejected.push_back(c);
        c = MakeColl(L"wrong-pid");
        c.pid = 0x0030;
        rejected.push_back(c);
        c = MakeColl(L"wrong-interface-zero");
        c.iface = 0;
        rejected.push_back(c);
        c = MakeColl(L"wrong-interface-two");
        c.iface = 2;
        rejected.push_back(c);
        c = MakeColl(L"wrong-page");
        c.caps.UsagePage = 0xFF01;
        rejected.push_back(c);
        c = MakeColl(L"wrong-usage");
        c.caps.Usage = 0x0002;
        rejected.push_back(c);
        c = MakeColl(L"short-feature-seven");
        c.caps.FeatureReportByteLength = 7;
        rejected.push_back(c);
        c = MakeColl(L"long-feature-nine");
        c.caps.FeatureReportByteLength = 9;
        rejected.push_back(c);
        c = MakeColl(L"input-present");
        c.caps.InputReportByteLength = 8;
        rejected.push_back(c);
        c = MakeColl(L"output-present");
        c.caps.OutputReportByteLength = 8;
        rejected.push_back(c);
    }
    for (const HidColl& badColl : rejected) {
        Reset();
        PollContext ctx = Poll({ badColl }, Valid(94));
        CHECK(ctx.observations.empty() && NoClaims(ctx) && calls.empty());
    }
    Reset();
    {
        PollContext empty;
        PollSinowealthReceiver(empty);
        CHECK(empty.observations.empty() && NoClaims(empty) && calls.empty());
    }

    // Model and instance claims are distinct, checked before any I/O, and cover only one instance.
    Reset();
    {
        PollContext ctx;
        ctx.colls = { coll };
        ctx.Claim(kVid, kPid);
        PollSinowealthReceiver(ctx);
        CHECK(ctx.observations.empty() && calls.empty() && ctx.claimed.size() == 1 && ctx.claimedInstances.empty());
    }
    Reset();
    {
        PollContext ctx;
        ctx.colls = { coll };
        ctx.ClaimInstance(coll);
        PollSinowealthReceiver(ctx);
        CHECK(ctx.observations.empty() && calls.empty() && !ctx.IsClaimed(kVid, kPid) && ctx.claimed.empty() &&
              ctx.claimedInstances.size() == 1);
    }
    Reset();
    {
        HidColl first = MakeColl(L"receiver-instance-already-claimed");
        HidColl second = MakeColl(L"receiver-other-instance");
        PollContext ctx;
        ctx.colls = { first, second };
        ctx.ClaimInstance(first);
        getReplies = Valid(73);
        PollSinowealthReceiver(ctx);
        CHECK(ctx.observations.size() == 1 && ctx.observations[0].percent == 73);
        CHECK(CountKind(CallKind::Open) == 1 && lastOpened.path == second.path);
        CHECK(ctx.IsClaimed(kVid, kPid) && ctx.IsInstanceClaimed(first) && ctx.IsInstanceClaimed(second));
        CHECK(ctx.claimed.size() == 1 && ctx.claimedInstances.size() == 2);
        auto controls = Controls();
        CHECK(controls.size() == 4 && controls[0].data == LinkRequest() && controls[2].data == BatteryRequest());
    }

    // A slow zero-access open consumes the one absolute budget: no control call or wait follows.
    Reset();
    openDelayMs = 3100;
    {
        HidColl slow = MakeColl(L"receiver-slow-open");
        ULONGLONG started = Now();
        PollContext ctx = Poll({ slow }, Valid(94));
        ULONGLONG elapsed = Now() - started;
        CHECK(ctx.observations.empty() && NoClaims(ctx));
        CHECK(Controls().empty() && CountKind(CallKind::Open) == 1 && CountKind(CallKind::Close) == 1);
        CHECK(calls.size() == 2 && calls.front().kind == CallKind::Open && calls.front().ok);
        CHECK(calls.front().end - calls.front().start >= 3000);
        CHECK(calls.back().start >= calls.front().end && calls.back().start - calls.front().end < kNoWaitGapMs);
        CHECK(elapsed >= 3000 && elapsed < 5000);
        CHECK(FreshRetry());
    }

    // The first exchange spends 1000 ms in each bounded control call plus the reply wait. Only
    // 05 80 is sent: the remaining budget cannot cover another worst-case exchange, and the
    // second wait never starts. A per-query reset or an unbounded append would send 05 90.
    Reset();
    setDelays = { 1000 };
    getDelays = { 1000 };
    {
        HidColl slow = MakeColl(L"receiver-slow-exchange");
        ULONGLONG started = Now();
        PollContext ctx = Poll({ slow }, Valid(94));
        ULONGLONG elapsed = Now() - started;
        CHECK(ctx.observations.empty() && NoClaims(ctx));
        auto controls = Controls();
        CHECK(controls.size() == 2 && CountKind(CallKind::SetFeature) == 1 && CountKind(CallKind::GetFeature) == 1);
        CHECK(controls[0].kind == CallKind::SetFeature && controls[0].ok && controls[0].data == LinkRequest());
        CHECK(controls[1].kind == CallKind::GetFeature && controls[1].ok && controls[1].reportId == 5 &&
              controls[1].data == LinkReply(1));
        CHECK(CountKind(CallKind::Close) == 1 && calls.back().kind == CallKind::Close);
        CHECK(calls.back().start >= controls[1].end && calls.back().start - controls[1].end < kNoWaitGapMs);
        CHECK(elapsed >= 2000 && elapsed < 5000);
        CHECK(FreshRetry());
    }

    forbiddenTotal += forbidden;
    productTotal += productCalls;
    CHECK(forbiddenTotal == 0);
    CHECK(productTotal == 0);
    std::puts("sinowealth receiver driver test passed");
    return 0;
#undef CHECK
}
