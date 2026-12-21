// Exercise the real CN I-CHIP keyboard driver/decode with a simulated HID transport only.
#include "../src/drivers/drivers.h"

#include <cassert>
#include <cstdio>
#include <deque>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr USHORT kVid = 0x056D;
constexpr USHORT kPid = 0xC077;
constexpr int kWideWallBoundMs = 4500;  // only a hang guard, not a timing requirement

struct Frame {
    std::vector<BYTE> raw;
    int delayMs = 0;
    bool error = false;
};

struct TimedTimeout {
    int ms = 0;
    ULONGLONG at = 0;
};

std::deque<Frame> script;
std::vector<std::vector<BYTE>> writes;
std::vector<TimedTimeout> writeCalls;
std::vector<TimedTimeout> readCalls;
std::vector<std::wstring> openAttempts;
std::vector<std::wstring> events;
int flushCount = 0;
int productQueries = 0;
int otherHidOps = 0;
bool openOk = true;
bool writeOk = true;
int openDelayMs = 0;
int flushDelayMs = 0;
int writeDelayMs = 0;
int productDelayMs = 0;
int emptyReadSleepMs = 5;
std::wstring productString;
std::wstring productPath;

HidColl Collection(const std::wstring& path = L"ichip-056D-C077")
{
    HidColl c;
    c.path = path;
    c.vid = kVid;
    c.pid = kPid;
    c.iface = 1;
    c.caps.UsagePage = 0xFF00;
    c.caps.Usage = 0x0001;
    c.caps.InputReportByteLength = 64;
    c.caps.OutputReportByteLength = 64;
    c.caps.FeatureReportByteLength = 0;
    return c;
}

std::vector<BYTE> Reply(BYTE percent, BYTE voltage = 0x2A)
{
    std::vector<BYTE> r(64, 0);
    r[0] = 0x0A;
    r[1] = 0x05;
    r[14] = percent;
    r[15] = voltage;
    return r;
}

std::vector<BYTE> Request()
{
    std::vector<BYTE> r(64, 0);
    r[0] = 0x0A;
    r[1] = 0x05;
    return r;
}

void Reset()
{
    script.clear();
    writes.clear();
    writeCalls.clear();
    readCalls.clear();
    openAttempts.clear();
    events.clear();
    flushCount = 0;
    productQueries = 0;
    otherHidOps = 0;
    openOk = true;
    writeOk = true;
    openDelayMs = 0;
    flushDelayMs = 0;
    writeDelayMs = 0;
    productDelayMs = 0;
    emptyReadSleepMs = 5;
    productString = L"Yunzii B87 Wireless Keyboard";
    productPath.clear();
}

void ForgetIo()
{
    script.clear();
    writes.clear();
    writeCalls.clear();
    readCalls.clear();
    openAttempts.clear();
    events.clear();
    flushCount = 0;
    productQueries = 0;
    otherHidOps = 0;
    productPath.clear();
}

void Feed(std::vector<BYTE> raw, int delayMs = 0)
{
    Frame f;
    f.raw = std::move(raw);
    f.delayMs = delayMs;
    script.push_back(std::move(f));
}

void FeedError()
{
    Frame f;
    f.error = true;
    script.push_back(std::move(f));
}

void CheckBudget(ULONGLONG started)
{
    assert(otherHidOps == 0);
    if (!readCalls.empty())
        assert(!writeCalls.empty());
    for (const auto& call : writeCalls) {
        assert(call.ms > 0 && call.ms <= 1000);
        const long long totalLeft = 4000 - (long long)(call.at - started);
        assert(totalLeft >= -25);
        assert((long long)call.ms <= totalLeft + 25);
    }
    if (!writeCalls.empty()) {
        const ULONGLONG exchangeStart = writeCalls[0].at;
        for (const auto& call : readCalls) {
            assert(call.ms > 0 && call.ms <= 1000);
            const long long totalLeft = 4000 - (long long)(call.at - started);
            assert(totalLeft >= -25);
            assert((long long)call.ms <= totalLeft + 25);
            const long long exchangeLeft = 1000 - (long long)(call.at - exchangeStart);
            assert(exchangeLeft >= -25);
            assert((long long)call.ms <= exchangeLeft + 25);
        }
    }
}

void ExpectNoEffects(const PollContext& ctx)
{
    assert(ctx.observations.empty());
    assert(ctx.claimed.empty());
    assert(ctx.claimedInstances.empty());
    assert(openAttempts.empty());
    assert(flushCount == 0);
    assert(writes.empty());
    assert(writeCalls.empty());
    assert(readCalls.empty());
    assert(productQueries == 0);
    assert(otherHidOps == 0);
    assert(events.empty());
}

void ExpectCommonObservation(const DeviceObservation& o, const std::wstring& name)
{
    assert(o.identity.source == DeviceSource::Builtin);
    assert(o.identity.vid == kVid && o.identity.pid == kPid);
    assert(o.identity.container.empty());
    assert(o.identity.instance.empty());
    assert(o.identity.legacyKey.empty());
    assert(o.name == name);
    assert(o.kind == DeviceKind::Keyboard);
    assert(o.via == L"2.4 GHz receiver");
    assert(!o.charging && !o.full && !o.asleep && o.connected);
    assert(o.detail.empty() && o.levelText.empty());
    assert(o.graceSec == 0);
}

}  // namespace

bool HidDev::Open(const HidColl& c)
{
    openAttempts.push_back(c.path);
    events.push_back(L"open:" + c.path);
    if (openDelayMs > 0)
        Sleep((DWORD)openDelayMs);
    if (!openOk)
        return false;
    c_ = c;
    return true;
}

void HidDev::Close() {}

void HidDev::Flush()
{
    ++flushCount;
    events.push_back(L"flush");
    if (flushDelayMs > 0)
        Sleep((DWORD)flushDelayMs);
}

bool HidDev::Write(const std::vector<BYTE>& data, int timeoutMs)
{
    writeCalls.push_back({ timeoutMs, GetTickCount64() });
    writes.push_back(data);
    events.push_back(L"write");
    if (writeDelayMs > 0)
        Sleep((DWORD)writeDelayMs);
    return writeOk;
}

int HidDev::Read(std::vector<BYTE>& out, int timeoutMs)
{
    readCalls.push_back({ timeoutMs, GetTickCount64() });
    events.push_back(L"read");
    if (script.empty()) {
        int waitMs = timeoutMs < emptyReadSleepMs ? timeoutMs : emptyReadSleepMs;
        if (waitMs > 0)
            Sleep((DWORD)waitMs);
        return -1;
    }
    Frame f = std::move(script.front());
    script.pop_front();
    if (f.error)
        return -1;
    if (f.delayMs > 0)
        Sleep((DWORD)f.delayMs);
    // Same buffer contract as CN's HidDev::Read: at most inLen bytes, and a leading zero
    // report-id byte is dropped.
    if (f.raw.size() > c_.inLen())
        f.raw.resize(c_.inLen());
    const size_t off = (!f.raw.empty() && f.raw[0] == 0) ? 1 : 0;
    out.assign(f.raw.begin() + off, f.raw.end());
    return (int)out.size();
}

std::wstring HidProduct(const HidColl& c)
{
    ++productQueries;
    productPath = c.path;
    events.push_back(L"product");
    if (productDelayMs > 0)
        Sleep((DWORD)productDelayMs);
    return productString;
}

bool HidDev::OpenReadOnly(const HidColl&) { ++otherHidOps; return false; }
bool HidDev::OpenFeatureOnly(const HidColl&) { ++otherHidOps; return false; }
int HidDev::WriteAndRead(const std::vector<BYTE>&, std::vector<BYTE>&, int, bool*) { ++otherHidOps; return -1; }
int HidDev::SetOutputAndRead(const std::vector<BYTE>&, std::vector<BYTE>&, int) { ++otherHidOps; return -1; }
bool HidDev::SetFeature(const std::vector<BYTE>&) { ++otherHidOps; return false; }
bool HidDev::GetFeature(BYTE, std::vector<BYTE>&) { ++otherHidOps; return false; }
bool HidDev::GetFeatureByte(BYTE, BYTE&) { ++otherHidOps; return false; }
bool HidDev::GetInputReport(BYTE, std::vector<BYTE>&) { ++otherHidOps; return false; }

int main()
{
    // Success: exactly one observation with a device-reported millivolt value, both claims,
    // one exact 64-byte read request, and a product-only control transfer after the valid reply.
    {
        Reset();
        HidColl c = Collection();
        PollContext ctx;
        ctx.colls = { c };
        Feed(Reply(80, 0x2A));
        const ULONGLONG started = GetTickCount64();
        PollIChipKeyboard(ctx);
        const ULONGLONG elapsed = GetTickCount64() - started;
        assert(ctx.observations.size() == 1);
        const DeviceObservation& o = ctx.observations[0];
        ExpectCommonObservation(o, L"Yunzii B87 Wireless Keyboard");
        assert(o.percent == 80 && o.millivolts == 4200);
        assert(ctx.IsClaimed(kVid, kPid));
        assert(ctx.IsInstanceClaimed(c) && ctx.IsInstanceClaimed(c.path));
        assert(ctx.claimedInstances.size() == 1);
        assert(openAttempts.size() == 1 && openAttempts[0] == c.path);
        assert(flushCount == 1);
        assert(writes.size() == 1 && writes[0] == Request());
        assert(productQueries == 1 && productPath == c.path);
        const std::vector<std::wstring> order = { L"open:" + c.path, L"flush", L"write", L"read", L"product" };
        assert(events == order);
        CheckBudget(started);
        assert(elapsed < 2000);

        // The same round already processed this collection: no second open/write/read/name query.
        ForgetIo();
        Feed(Reply(90, 0x2A));
        PollIChipKeyboard(ctx);
        assert(ctx.observations.size() == 1);
        assert(openAttempts.empty() && flushCount == 0 && writes.empty() && readCalls.empty());
        assert(productQueries == 0 && events.empty() && otherHidOps == 0);
    }

    // Percent boundaries and independent percent/voltage pairs prove percent is [14] and mV is
    // [15] * 100, not estimated from voltage.
    {
        struct Sample { BYTE percent; BYTE voltage; int millivolts; };
        const Sample samples[] = {
            { 1, 0x24, 3600 }, { 100, 0x2A, 4200 }, { 35, 0x24, 3600 },
            { 35, 0x2A, 4200 }, { 80, 0x24, 3600 }, { 50, 0x30, 4800 },
        };
        for (const Sample& s : samples) {
            Reset();
            PollContext ctx;
            ctx.colls = { Collection() };
            Feed(Reply(s.percent, s.voltage));
            const ULONGLONG started = GetTickCount64();
            PollIChipKeyboard(ctx);
            assert(ctx.observations.size() == 1);
            const DeviceObservation& o = ctx.observations[0];
            ExpectCommonObservation(o, L"Yunzii B87 Wireless Keyboard");
            assert(o.percent == s.percent);
            assert(o.millivolts == s.millivolts);
            assert(ctx.IsClaimed(kVid, kPid) && ctx.claimedInstances.size() == 1);
            assert(writes.size() == 1 && writes[0] == Request());
            assert(productQueries == 1);
            CheckBudget(started);
        }
    }

    // Readable product names win; empty names and any case of "receiver" fall back.
    {
        struct NameCase { const wchar_t* product; const wchar_t* expected; };
        const NameCase cases[] = {
            { L"", L"I-CHIP wireless keyboard" },
            { L"I-CHIP 2.4G RECEIVER", L"I-CHIP wireless keyboard" },
            { L"Yunzii B87 receiver", L"I-CHIP wireless keyboard" },
            { L"MageGee Light87", L"MageGee Light87" },
            { L"Yunzii B87", L"Yunzii B87" },
        };
        for (const NameCase& n : cases) {
            Reset();
            productString = n.product;
            PollContext ctx;
            ctx.colls = { Collection() };
            Feed(Reply(60, 0x2A));
            const ULONGLONG started = GetTickCount64();
            PollIChipKeyboard(ctx);
            assert(ctx.observations.size() == 1);
            ExpectCommonObservation(ctx.observations[0], n.expected);
            assert(productQueries == 1);
            CheckBudget(started);
        }
    }

    // Identity contains only source + VID/PID; the name does not affect it and it is stable.
    {
        Reset();
        productString = L"Yunzii B87";
        PollContext first;
        first.colls = { Collection() };
        Feed(Reply(80, 0x2A));
        PollIChipKeyboard(first);
        assert(first.observations.size() == 1);

        Reset();
        productString = L"MageGee Light87";
        PollContext second;
        second.colls = { Collection() };
        Feed(Reply(35, 0x24));
        PollIChipKeyboard(second);
        assert(second.observations.size() == 1);

        const DeviceIdentity a = MakeIdentity(first.observations[0].identity);
        const DeviceIdentity b = MakeIdentity(second.observations[0].identity);
        ObservationIdentity hints;
        hints.source = DeviceSource::Builtin;
        hints.vid = kVid;
        hints.pid = kPid;
        const DeviceIdentity expected = MakeIdentity(hints);
        assert(a == b);
        assert(a == expected);
        assert(a.key == L"builtin:056D:C077");
        assert(a.container.empty() && a.instance.empty() && a.legacyKey.empty());
    }

    // The product-name control transfer is counted: a slow success still stays under the total
    // wall-clock guard, and an insufficient remainder suppresses the query and uses the fallback.
    {
        Reset();
        productDelayMs = 900;
        PollContext ctx;
        ctx.colls = { Collection() };
        Feed(Reply(80, 0x2A));
        const ULONGLONG started = GetTickCount64();
        PollIChipKeyboard(ctx);
        assert(ctx.observations.size() == 1 && ctx.observations[0].name == L"Yunzii B87 Wireless Keyboard");
        assert(productQueries == 1);
        CheckBudget(started);
        assert(GetTickCount64() - started < kWideWallBoundMs);
    }
    {
        Reset();
        flushDelayMs = 3100;
        productString = L"Yunzii B87";
        HidColl c = Collection();
        PollContext ctx;
        ctx.colls = { c };
        Feed(Reply(60, 0x2A));
        const ULONGLONG started = GetTickCount64();
        PollIChipKeyboard(ctx);
        const ULONGLONG elapsed = GetTickCount64() - started;
        assert(ctx.observations.size() == 1);
        const DeviceObservation& o = ctx.observations[0];
        ExpectCommonObservation(o, L"I-CHIP wireless keyboard");
        assert(o.percent == 60 && o.millivolts == 4200);
        assert(ctx.IsClaimed(kVid, kPid) && ctx.IsInstanceClaimed(c.path));
        assert(writes.size() == 1 && writes[0] == Request());
        assert(!writeCalls.empty() && writeCalls[0].ms > 0 && writeCalls[0].ms < 1000);
        assert(productQueries == 0 && productPath.empty());
        assert(events.size() == 4 && events.back() == L"read");
        CheckBudget(started);
        assert(elapsed < kWideWallBoundMs);
    }
    // A Read that fails immediately (e.g. a bad handle) ends this round after exactly one Read:
    // it must not spin until the exchange deadline or accept a later frame, and must not emit an
    // observation, claim or product-name query.
    {
        Reset();
        HidColl c = Collection();
        PollContext ctx;
        ctx.colls = { c };
        FeedError();
        Feed(Reply(80, 0x2A));
        const ULONGLONG started = GetTickCount64();
        PollIChipKeyboard(ctx);
        const ULONGLONG elapsed = GetTickCount64() - started;
        assert(ctx.observations.empty());
        assert(!ctx.IsClaimed(kVid, kPid) && ctx.claimedInstances.empty());
        assert(openAttempts.size() == 1 && flushCount == 1);
        assert(writes.size() == 1 && writes[0] == Request());
        assert(readCalls.size() == 1);
        assert(productQueries == 0 && productPath.empty());
        CheckBudget(started);
        assert(elapsed < 250);
    }
    // Regression: HidProduct is a bounded 1000 ms IOCTL plus CreateFileW/CloseHandle overhead.
    // With only ~1080 ms left (just short of the safer 1100 ms reserve), the old >=1000 ms
    // guard issued the product query; a 1100 ms product call then crossed the 4000 ms deadline.
    {
        Reset();
        flushDelayMs = 2920;
        productDelayMs = 1100;
        productString = L"Yunzii B87";
        HidColl c = Collection();
        PollContext ctx;
        ctx.colls = { c };
        Feed(Reply(60, 0x2A));
        const ULONGLONG started = GetTickCount64();
        PollIChipKeyboard(ctx);
        const ULONGLONG elapsed = GetTickCount64() - started;
        assert(ctx.observations.size() == 1);
        assert(ctx.observations[0].percent == 60 && ctx.observations[0].millivolts == 4200);
        assert(productQueries == 0);
        assert(productPath.empty());
        ExpectCommonObservation(ctx.observations[0], L"I-CHIP wireless keyboard");
        assert(ctx.IsClaimed(kVid, kPid) && ctx.IsInstanceClaimed(c.path));
        CheckBudget(started);
        assert(elapsed < kWideWallBoundMs);
    }
    // Enough remaining budget (> 1100 ms) still performs the same 1100 ms product-name call and
    // finishes the whole observation within 4000 ms.
    {
        Reset();
        flushDelayMs = 2600;
        productDelayMs = 1100;
        productString = L"Yunzii B87";
        HidColl c = Collection();
        PollContext ctx;
        ctx.colls = { c };
        Feed(Reply(60, 0x2A));
        const ULONGLONG started = GetTickCount64();
        PollIChipKeyboard(ctx);
        const ULONGLONG elapsed = GetTickCount64() - started;
        assert(ctx.observations.size() == 1);
        ExpectCommonObservation(ctx.observations[0], L"Yunzii B87");
        assert(productQueries == 1 && productPath == c.path);
        assert(ctx.IsClaimed(kVid, kPid) && ctx.IsInstanceClaimed(c.path));
        CheckBudget(started);
        assert(elapsed < kWideWallBoundMs);
    }

    // Every hard collection condition is required. Rejected collections cause no HID I/O at all.
    {
        std::vector<HidColl> rejected;
        { HidColl c = Collection(); c.vid = 0x056C; rejected.push_back(c); }
        { HidColl c = Collection(); c.pid = 0xC076; rejected.push_back(c); }
        { HidColl c = Collection(); c.iface = 0; rejected.push_back(c); }
        { HidColl c = Collection(); c.iface = 2; rejected.push_back(c); }
        { HidColl c = Collection(); c.caps.UsagePage = 0xFF01; rejected.push_back(c); }
        { HidColl c = Collection(); c.caps.UsagePage = 0x0001; rejected.push_back(c); }
        { HidColl c = Collection(); c.caps.Usage = 0x0002; rejected.push_back(c); }
        { HidColl c = Collection(); c.caps.Usage = 0x0000; rejected.push_back(c); }
        { HidColl c = Collection(); c.caps.InputReportByteLength = 63; rejected.push_back(c); }
        { HidColl c = Collection(); c.caps.InputReportByteLength = 65; rejected.push_back(c); }
        { HidColl c = Collection(); c.caps.OutputReportByteLength = 63; rejected.push_back(c); }
        { HidColl c = Collection(); c.caps.OutputReportByteLength = 65; rejected.push_back(c); }
        { HidColl c = Collection(); c.caps.FeatureReportByteLength = 1; rejected.push_back(c); }
        { HidColl c = Collection(); c.caps.FeatureReportByteLength = 64; rejected.push_back(c); }
        for (const HidColl& bad : rejected) {
            Reset();
            PollContext ctx;
            ctx.colls = { bad };
            Feed(Reply(80, 0x2A));
            const ULONGLONG started = GetTickCount64();
            PollIChipKeyboard(ctx);
            ExpectNoEffects(ctx);
            CheckBudget(started);
        }
        Reset();
        PollContext empty;
        Feed(Reply(80, 0x2A));
        PollIChipKeyboard(empty);
        ExpectNoEffects(empty);
    }

    // Model claim or instance claim suppresses opening; a claimed first collection does not hide
    // a second matching unclaimed collection. Success emits one observation and stops opening.
    {
        Reset();
        HidColl c = Collection();
        PollContext modelClaimed;
        modelClaimed.colls = { c };
        modelClaimed.Claim(kVid, kPid);
        Feed(Reply(80, 0x2A));
        const ULONGLONG started = GetTickCount64();
        PollIChipKeyboard(modelClaimed);
        assert(modelClaimed.observations.empty() && modelClaimed.claimedInstances.empty());
        assert(openAttempts.empty() && flushCount == 0 && writes.empty() && readCalls.empty());
        assert(productQueries == 0 && events.empty() && otherHidOps == 0);
        assert(modelClaimed.IsClaimed(kVid, kPid));
        CheckBudget(started);
    }
    {
        Reset();
        HidColl c = Collection();
        PollContext instanceClaimed;
        instanceClaimed.colls = { c };
        instanceClaimed.ClaimInstance(c.path);
        Feed(Reply(80, 0x2A));
        const ULONGLONG started = GetTickCount64();
        PollIChipKeyboard(instanceClaimed);
        assert(instanceClaimed.observations.empty());
        assert(!instanceClaimed.IsClaimed(kVid, kPid));
        assert(openAttempts.empty() && flushCount == 0 && writes.empty() && readCalls.empty());
        assert(productQueries == 0 && events.empty() && otherHidOps == 0);
        CheckBudget(started);
    }
    {
        Reset();
        HidColl a = Collection(L"ichip-a");
        HidColl b = Collection(L"ichip-b");
        PollContext ctx;
        ctx.colls = { a, b };
        ctx.ClaimInstance(a.path);
        Feed(Reply(55, 0x2A));
        const ULONGLONG started = GetTickCount64();
        PollIChipKeyboard(ctx);
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 55);
        ExpectCommonObservation(ctx.observations[0], L"Yunzii B87 Wireless Keyboard");
        assert(openAttempts.size() == 1 && openAttempts[0] == b.path);
        assert(ctx.IsClaimed(kVid, kPid) && ctx.IsInstanceClaimed(a.path) && ctx.IsInstanceClaimed(b.path));
        assert(ctx.claimedInstances.size() == 2);
        assert(productQueries == 1 && productPath == b.path);
        CheckBudget(started);
    }
    {
        Reset();
        HidColl a = Collection(L"ichip-a");
        HidColl b = Collection(L"ichip-b");
        PollContext ctx;
        ctx.colls = { a, b };
        Feed(Reply(75, 0x24));
        const ULONGLONG started = GetTickCount64();
        PollIChipKeyboard(ctx);
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 75);
        assert(ctx.observations[0].millivolts == 3600);
        assert(openAttempts.size() == 1 && openAttempts[0] == a.path);
        assert(ctx.IsClaimed(kVid, kPid) && ctx.IsInstanceClaimed(a.path) && !ctx.IsInstanceClaimed(b.path));
        assert(productQueries == 1 && productPath == a.path);
        CheckBudget(started);
    }

    // Noise can be skipped without a second request, and succeeding later in the same exchange
    // uses shrinking remaining timeouts.
    {
        Reset();
        HidColl c = Collection();
        PollContext ctx;
        ctx.colls = { c };
        const int delay = 40;
        std::vector<BYTE> wrongId = Reply(80, 0x2A);
        wrongId[0] = 0x0B;
        Feed(wrongId, delay);
        std::vector<BYTE> wrongCommand = Reply(80, 0x2A);
        wrongCommand[1] = 0x06;
        Feed(wrongCommand, delay);
        std::vector<BYTE> shortEcho = Reply(80, 0x2A);
        shortEcho.resize(15);
        Feed(shortEcho, delay);
        Feed({ 0x0A, 0x05 }, delay);
        Feed({ 0x0A }, delay);
        Feed({ 0x01, 0x02, 0x03 }, delay);
        Feed({ 0x00, 0x00, 0x00 }, delay);  // CN Read strips the leading zero report-id byte
        Feed(Reply(35, 0x24), delay);
        const ULONGLONG started = GetTickCount64();
        PollIChipKeyboard(ctx);
        assert(ctx.observations.size() == 1);
        ExpectCommonObservation(ctx.observations[0], L"Yunzii B87 Wireless Keyboard");
        assert(ctx.observations[0].percent == 35 && ctx.observations[0].millivolts == 3600);
        assert(ctx.IsClaimed(kVid, kPid) && ctx.IsInstanceClaimed(c.path));
        assert(writes.size() == 1 && writes[0] == Request());
        assert(openAttempts.size() == 1 && flushCount == 1 && productQueries == 1);
        assert(readCalls.size() == 8);
        for (const auto& call : readCalls)
            assert(call.ms > 0 && call.ms <= 1000);
        assert(readCalls.back().ms < readCalls.front().ms);
        assert(readCalls.back().at - readCalls.front().at >= 150);
        CheckBudget(started);
    }

    // A matching echo with an out-of-range percent invalidates the whole round: no clamp, no
    // observation/claim/name query, and a later valid-looking frame cannot wash it white.
    {
        for (BYTE bad : { BYTE(0), BYTE(101), BYTE(255) }) {
            Reset();
            HidColl c = Collection();
            PollContext ctx;
            ctx.colls = { c };
            Feed(Reply(bad, 0x2A));
            const ULONGLONG started = GetTickCount64();
            PollIChipKeyboard(ctx);
            assert(ctx.observations.empty());
            assert(!ctx.IsClaimed(kVid, kPid) && ctx.claimedInstances.empty());
            assert(openAttempts.size() == 1 && flushCount == 1 && writes.size() == 1);
            assert(!readCalls.empty() && productQueries == 0 && productPath.empty());
            CheckBudget(started);
        }
        for (BYTE bad : { BYTE(0), BYTE(101) }) {
            Reset();
            HidColl c = Collection();
            PollContext ctx;
            ctx.colls = { c };
            Feed(Reply(bad, 0x2A));
            Feed(Reply(80, 0x24));
            const ULONGLONG started = GetTickCount64();
            PollIChipKeyboard(ctx);
            assert(ctx.observations.empty());
            assert(!ctx.IsClaimed(kVid, kPid) && ctx.claimedInstances.empty());
            assert(writes.size() == 1 && productQueries == 0 && productPath.empty());
            CheckBudget(started);
        }
    }

    // Open failure: no flush/write/read/name query, no observation or claims; a fresh context can
    // retry successfully.
    {
        Reset();
        openOk = false;
        HidColl c = Collection();
        PollContext failed;
        failed.colls = { c };
        Feed(Reply(80, 0x2A));
        const ULONGLONG started = GetTickCount64();
        PollIChipKeyboard(failed);
        assert(failed.observations.empty());
        assert(!failed.IsClaimed(kVid, kPid) && failed.claimedInstances.empty());
        assert(openAttempts.size() == 1 && flushCount == 0 && writes.empty());
        assert(writeCalls.empty() && readCalls.empty() && productQueries == 0 && productPath.empty());
        CheckBudget(started);

        Reset();
        PollContext retry;
        retry.colls = { c };
        Feed(Reply(80, 0x2A));
        PollIChipKeyboard(retry);
        assert(retry.observations.size() == 1 && retry.observations[0].percent == 80);
        assert(retry.IsClaimed(kVid, kPid) && retry.IsInstanceClaimed(c.path));
        assert(openAttempts.size() == 1 && writes.size() == 1 && productQueries == 1);
    }

    // Write failure: one request is recorded, but there is no read, observation, claim or name
    // query; a fresh context succeeds.
    {
        Reset();
        writeOk = false;
        HidColl c = Collection();
        PollContext failed;
        failed.colls = { c };
        Feed(Reply(80, 0x2A));
        const ULONGLONG started = GetTickCount64();
        PollIChipKeyboard(failed);
        assert(failed.observations.empty());
        assert(!failed.IsClaimed(kVid, kPid) && failed.claimedInstances.empty());
        assert(openAttempts.size() == 1 && flushCount == 1 && writes.size() == 1);
        assert(!writeCalls.empty() && writeCalls[0].ms > 0 && writeCalls[0].ms <= 1000);
        assert(readCalls.empty() && productQueries == 0 && productPath.empty());
        CheckBudget(started);

        Reset();
        PollContext retry;
        retry.colls = { c };
        Feed(Reply(80, 0x2A));
        PollIChipKeyboard(retry);
        assert(retry.observations.size() == 1 && retry.observations[0].percent == 80);
        assert(retry.IsClaimed(kVid, kPid) && retry.IsInstanceClaimed(c.path));
        assert(openAttempts.size() == 1 && writes.size() == 1 && productQueries == 1);
    }

    // No reply: the read loop stays inside the one exchange and total budgets, never queries the
    // product name or claims anything, and a new context can retry successfully.
    {
        Reset();
        HidColl c = Collection();
        PollContext failed;
        failed.colls = { c };
        const ULONGLONG started = GetTickCount64();
        PollIChipKeyboard(failed);
        const ULONGLONG elapsed = GetTickCount64() - started;
        assert(failed.observations.empty());
        assert(!failed.IsClaimed(kVid, kPid) && failed.claimedInstances.empty());
        assert(openAttempts.size() == 1 && flushCount == 1 && writes.size() == 1 && writes[0] == Request());
        assert(!readCalls.empty());
        for (const auto& call : readCalls)
            assert(call.ms > 0 && call.ms <= 1000);
        assert(productQueries == 0 && productPath.empty());
        CheckBudget(started);
        assert(elapsed < 2500);

        Reset();
        PollContext retry;
        retry.colls = { c };
        Feed(Reply(80, 0x2A));
        PollIChipKeyboard(retry);
        assert(retry.observations.size() == 1 && retry.observations[0].percent == 80);
        assert(retry.IsClaimed(kVid, kPid) && retry.IsInstanceClaimed(c.path));
        assert(openAttempts.size() == 1 && writes.size() == 1 && productQueries == 1);
    }

    // The request write and response window share one 1000 ms origin: a slow write leaves only
    // the remainder for Read (no fresh 1000 ms window).
    {
        Reset();
        writeDelayMs = 700;
        HidColl c = Collection();
        PollContext ctx;
        ctx.colls = { c };
        Feed(Reply(80, 0x2A));
        const ULONGLONG started = GetTickCount64();
        PollIChipKeyboard(ctx);
        const ULONGLONG elapsed = GetTickCount64() - started;
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 80);
        ExpectCommonObservation(ctx.observations[0], L"Yunzii B87 Wireless Keyboard");
        assert(writes.size() == 1 && writes[0] == Request());
        assert(!readCalls.empty() && readCalls[0].ms > 0 && readCalls[0].ms <= 350);
        assert(productQueries == 1);
        CheckBudget(started);
        assert(elapsed < 2000);
    }

    std::puts("I-CHIP keyboard driver tests passed");
    return 0;
}
