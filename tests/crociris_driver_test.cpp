// Exercise the CROCIRIS X7 receiver driver with a simulated HID transport; no hardware access.
#include "../src/drivers/drivers.h"

#include <cassert>
#include <cstdio>

namespace {
std::vector<std::vector<BYTE>> replies;
std::vector<std::vector<BYTE>> writes;
std::wstring product = L"CROCIRIS X7";
int opens = 0;
bool openOk = true;

HidColl Collection(USHORT vid = 0x36F9, USHORT pid = 0xAA20, USHORT page = 0xFF0A, USHORT usage = 0x0001,
                   USHORT inLen = 65, USHORT outLen = 65) {
    HidColl c;
    c.vid = vid;
    c.pid = pid;
    c.iface = 0;
    c.path = L"crociris-x7";
    c.caps.UsagePage = page;
    c.caps.Usage = usage;
    c.caps.InputReportByteLength = inLen;
    c.caps.OutputReportByteLength = outLen;
    return c;
}

std::vector<BYTE> Reply(BYTE percent, BYTE charging = 0, BYTE full = 0, BYTE header = 0x55, BYTE cmd = 0x12) {
    std::vector<BYTE> r = { header, cmd, 0x03, 0x00, charging, percent, full };
    return r;
}

PollContext Poll(std::vector<std::vector<BYTE>> input, HidColl c = Collection()) {
    replies = std::move(input);
    writes.clear();
    opens = 0;
    PollContext ctx;
    ctx.colls = { c };
    PollCrociris(ctx);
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
bool HidDev::Write(const std::vector<BYTE>& data, int timeoutMs) {
    assert(timeoutMs == 500);
    writes.push_back(data);
    return true;
}
int HidDev::Read(std::vector<BYTE>& out, int timeoutMs) {
    assert(timeoutMs == 100);
    if (replies.empty()) return -1;
    out = replies.front();
    replies.erase(replies.begin());
    return (int)out.size();
}
std::wstring HidProduct(const HidColl&) { return product; }

int main() {
    openOk = true;
    product = L"CROCIRIS X7";

    // One read-only GetDeviceStatus query on FF0A:0001, reply payload starts at byte 4.
    {
        auto ctx = Poll({ Reply(97, 0, 0) });
        assert(opens == 1 && writes.size() == 1);
        assert(writes[0].size() == 65 && writes[0][0] == 0x00 && writes[0][1] == 0xAA &&
               writes[0][2] == 0x12 && writes[0][3] == 0 && writes[0][4] == 0);
        assert(ctx.observations.size() == 1 && ctx.IsClaimed(0x36F9, 0xAA20));
        const auto& o = ctx.observations[0];
        assert(o.identity.source == DeviceSource::Builtin);
        assert(o.identity.vid == 0x36F9 && o.identity.pid == 0xAA20);
        assert(o.identity.legacyKey == L"crociris:x7" && o.identity.instance.empty());
        assert(o.name == L"CROCIRIS X7" && o.kind == DeviceKind::Mouse);
        assert(o.via == L"2.4 GHz receiver" && o.percent == 97);
        assert(!o.charging && !o.full && !o.asleep && o.connected && o.graceSec == 1800);
    }

    // Charging and full bits.
    {
        auto ctx = Poll({ Reply(100, 1, 1) });
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 100 &&
               ctx.observations[0].charging && ctx.observations[0].full);
    }

    // Level 0 while the mouse sleeps is never shown as a reading: the last value stays, dimmed.
    {
        auto ctx = Poll({ Reply(80, 0, 0) });
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 80);
        ctx = Poll({ Reply(0, 0, 0) });
        assert(ctx.observations.size() == 1 && ctx.observations[0].asleep &&
               ctx.observations[0].percent == 80);
        ctx = Poll({});
        assert(ctx.observations.size() == 1 && ctx.observations[0].asleep &&
               ctx.observations[0].percent == 80);
        ctx = Poll({ Reply(55, 1, 0) });
        assert(ctx.observations.size() == 1 && !ctx.observations[0].asleep &&
               ctx.observations[0].percent == 55 && ctx.observations[0].charging);
    }

    // Malformed replies are skipped until a matching reply arrives.
    {
        auto wrongHeader = Reply(50); wrongHeader[0] = 0x54;
        auto wrongCmd = Reply(50); wrongCmd[1] = 0x13;
        auto shortLen = Reply(50); shortLen[2] = 1;
        auto badCharge = Reply(50, 2);
        auto badLevel = Reply(101);
        auto truncated = Reply(50); truncated.resize(6);
        auto ctx = Poll({ wrongHeader, wrongCmd, shortLen, badCharge, badLevel, truncated, Reply(42, 0, 0) });
        assert(writes.size() == 1 && ctx.observations.size() == 1 && ctx.observations[0].percent == 42);
    }

    // Product-name fallback.
    {
        product.clear();
        auto ctx = Poll({ Reply(66) });
        assert(ctx.observations.size() == 1 && ctx.observations[0].name == L"CROCIRIS X7");
        product = L"CROCIRIS X7";
    }

    // Layout gates.
    for (int fault = 0; fault < 6; ++fault) {
        auto c = Collection();
        if (fault == 0) c.vid = 0x36FA;
        if (fault == 1) c.pid = 0xAA21;
        if (fault == 2) c.caps.UsagePage = 0xFF0B;
        if (fault == 3) c.caps.Usage = 0x0002;
        if (fault == 4) c.caps.InputReportByteLength = 5;
        if (fault == 5) c.caps.OutputReportByteLength = 4;
        auto ctx = Poll({ Reply(50) }, c);
        assert(opens == 0 && writes.empty() && ctx.observations.empty() && ctx.claimed.empty());
    }

    // Already-claimed model is never opened.
    {
        PollContext ctx;
        ctx.colls = { Collection() };
        ctx.Claim(0x36F9, 0xAA20);
        PollCrociris(ctx);
        assert(opens == 0 && writes.empty() && ctx.observations.empty());
    }

    // Failed open still keeps the dongle listed as asleep with the last value.
    {
        openOk = false;
        auto ctx = Poll({ Reply(50) });
        assert(opens == 1 && writes.empty() && ctx.observations.size() == 1 &&
               ctx.observations[0].asleep && ctx.observations[0].percent == 66);
        openOk = true;
    }

    std::puts("crociris driver test passed");
    return 0;
}
