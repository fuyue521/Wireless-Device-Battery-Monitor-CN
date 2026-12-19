// Exercise the Fantech Raigor / 2.4 GHz Mouse dongle driver with a simulated HID transport.
#include "../src/drivers/drivers.h"

#include <cassert>
#include <cstdio>
#include <deque>

namespace {
std::deque<std::vector<BYTE>> frames;
int writes = 0, reads = 0, opens = 0;
bool openOk = true, writeOk = true;

HidColl Collection(USHORT pid = 0x0066, USHORT vid = 0x1EA7) {
    HidColl c;
    c.vid = vid;
    c.pid = pid;
    c.path = L"raigor-dongle";
    c.caps.UsagePage = 0xFFB5;
    c.caps.Usage = 1;
    c.caps.InputReportByteLength = c.caps.OutputReportByteLength = 8;
    return c;
}

std::vector<BYTE> Page(BYTE level) {
    return { 0xB5, 5, 0x94, 4, 0x35, 9, level, 0x38 };
}

PollContext Poll(HidColl c, std::deque<std::vector<BYTE>> f) {
    frames = std::move(f);
    opens = writes = reads = 0;
    PollContext ctx;
    ctx.colls = { c };
    PollRaigor(ctx);
    return ctx;
}
}  // namespace

bool HidDev::Open(const HidColl& c) {
    ++opens;
    if (!openOk) return false;
    c_ = c;
    h_ = reinterpret_cast<HANDLE>(1);
    overlapped_ = true;
    return true;
}
void HidDev::Close() { h_ = INVALID_HANDLE_VALUE; }
void HidDev::Flush() {}
bool HidDev::Write(const std::vector<BYTE>& q, int ms) {
    assert(q == (std::vector<BYTE>{ 0xB5, 5, 0, 0, 0, 0, 0, 0 }));
    assert(ms == 500);
    ++writes;
    return writeOk;
}
int HidDev::Read(std::vector<BYTE>& r, int ms) {
    assert(ms > 0 && ms <= 200);
    ++reads;
    if (frames.empty()) return -1;
    r = frames.front();
    frames.pop_front();
    return (int)r.size();
}
std::wstring HidProduct(const HidColl&) { return L"Raigor III Wireless Mouse"; }
std::wstring Hex4(USHORT n) {
    wchar_t b[5];
    swprintf(b, 5, L"%04X", n);
    return b;
}
DeviceKind KindFromCollections(const std::vector<HidColl>&, USHORT, USHORT) { return DeviceKind::Mouse; }

int main() {
    openOk = writeOk = true;
    for (USHORT pid : { USHORT(0x0066), USHORT(0x0064) }) {
        for (BYTE level : { BYTE(0), BYTE(64), BYTE(100) }) {
            auto ctx = Poll(Collection(pid), { Page(level) });
            assert(ctx.observations.size() == 1 && ctx.observations[0].percent == level &&
                   !ctx.observations[0].charging);
            const auto& o = ctx.observations[0];
            assert(o.identity.source == DeviceSource::Builtin);
            assert(o.identity.vid == 0x1EA7 && o.identity.pid == pid);
            assert(o.identity.legacyKey == L"raigor:1EA7:" + Hex4(pid));
            assert(o.name == L"Raigor III Wireless Mouse" && o.kind == DeviceKind::Mouse);
            assert(o.via == L"2.4 GHz receiver" && o.graceSec == 1800);
            assert(ctx.IsClaimed(0x1EA7, pid));
            PollRaigor(ctx);
            assert(opens == 1 && writes == 1);  // already claimed
        }
    }
    for (USHORT pid : { USHORT(0x0064), USHORT(0x0066) }) {
        auto c = Collection(pid, 0x32C2);
        auto ctx = Poll(c, { Page(57) });
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 57);
        assert(ctx.observations[0].identity.legacyKey == L"raigor:32C2:" + Hex4(pid));
        assert(ctx.IsClaimed(0x32C2, pid));
    }
    {
        auto c = Collection(0x0065, 0x32C2);
        auto ctx = Poll(c, { Page(57) });
        assert(ctx.observations.empty() && opens == 0);
    }
    {
        auto ctx = Poll(Collection(), { { 0xB5, 0x67, 1, 2, 3, 4, 9, 42 } });
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 42);
    }
    for (int fault = 0; fault < 5; ++fault) {
        auto bad = Page(64);
        if (fault == 0) bad[0] = 0;
        if (fault == 1) bad[1] = 0;
        if (fault == 2) bad[2] = 0;
        if (fault == 3) bad[3] = 0;
        if (fault == 4) bad[6] = 101;
        assert(Poll(Collection(), { bad }).observations.empty());
    }
    assert(Poll(Collection(), { { 0xB5 }, Page(64) }).observations.size() == 1);
    assert(Poll(Collection(), { { 0xB5, 0x67, 1, 2, 3, 4, 9, 255 } }).observations.empty());
    assert(Poll(Collection(), {}).observations.empty() && reads == 1);
    for (int fault = 0; fault < 8; ++fault) {
        auto c = Collection();
        if (fault == 0) ++c.vid;
        if (fault == 1) c.pid = 0xFFFF;
        if (fault == 2) ++c.caps.UsagePage;
        if (fault == 3) ++c.caps.Usage;
        if (fault == 4) ++c.caps.InputReportByteLength;
        if (fault == 5) ++c.caps.OutputReportByteLength;
        if (fault == 6) --c.caps.InputReportByteLength;
        if (fault == 7) --c.caps.OutputReportByteLength;
        assert(Poll(c, { Page(64) }).observations.empty() && opens == 0);
    }
    openOk = false;
    assert(Poll(Collection(), { Page(64) }).observations.empty() && writes == 0);
    openOk = true;
    writeOk = false;
    assert(Poll(Collection(), {}).observations.empty() && reads == 0);

    std::puts("Raigor driver tests passed");
    return 0;
}
