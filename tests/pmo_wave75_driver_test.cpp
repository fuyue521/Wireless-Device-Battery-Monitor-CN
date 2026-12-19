// Exercise the PMOKEY WAVE 75 driver with a simulated HID transport; no hardware commands are sent.
#include "../src/drivers/drivers.h"

#include <cassert>
#include <cstdio>

namespace {
std::vector<std::vector<BYTE>> replies;
std::vector<std::vector<BYTE>> writes;
std::vector<USHORT> openedPids;
bool openOk = true;
bool writeOk = true;

HidColl Collection(USHORT pid, USHORT len = 33, USHORT page = 0xFF60, USHORT usage = 0x0061) {
    HidColl c;
    c.vid = 0x36B0;
    c.pid = pid;
    c.iface = 1;
    c.path = pid == 0x3009 ? L"wired" : L"dongle";
    c.caps.UsagePage = page;
    c.caps.Usage = usage;
    c.caps.InputReportByteLength = len;
    c.caps.OutputReportByteLength = len;
    return c;
}

std::vector<BYTE> StartReply() {
    return { 0xAA, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x55, 0x00, 0x00 };
}

std::vector<BYTE> BatteryReply(BYTE percent, BYTE charging = 0, BYTE status = 0x55) {
    return { 0xAA, 0x30, 0x18, 0x00, 0x00, 0x00, 0x00, status, percent, charging };
}

void Reset() {
    replies.clear();
    writes.clear();
    openedPids.clear();
    openOk = true;
    writeOk = true;
}
}  // namespace

bool HidDev::Open(const HidColl& c) {
    c_ = c;
    openedPids.push_back(c.pid);
    return openOk;
}
bool HidDev::OpenFeatureOnly(const HidColl& c) { c_ = c; return openOk; }
void HidDev::Close() {}
void HidDev::Flush() {}
bool HidDev::Write(const std::vector<BYTE>& data, int) {
    writes.push_back(data);
    return writeOk;
}
int HidDev::Read(std::vector<BYTE>& out, int) {
    if (replies.empty()) return -1;
    out = replies.front();
    replies.erase(replies.begin());
    return (int)out.size();
}
std::wstring Hex4(USHORT v) {
    wchar_t text[8];
    swprintf(text, 8, L"%04X", v);
    return text;
}
int Clamp100(int v) { return v < 0 ? 0 : (v > 100 ? 100 : v); }

int main() {
    // 1. Wired USB cable (36B0:3009) takes precedence over silent 2.4 GHz dongle (36B0:3002),
    // shares the pmo:3002 key, infers charging when percent < 100, and claims the dongle.
    {
        Reset();
        PollContext ctx;
        ctx.colls = { Collection(0x3002, 33), Collection(0x3009, 65) };
        replies = { StartReply(), BatteryReply(64, 0) };
        PollPmoWave75(ctx);
        assert(ctx.observations.size() == 1);
        assert(openedPids.size() == 1 && openedPids[0] == 0x3009);
        assert(ctx.IsClaimed(0x36B0, 0x3009) && ctx.IsClaimed(0x36B0, 0x3002));
        const auto& o = ctx.observations[0];
        assert(o.identity.source == DeviceSource::Builtin);
        assert(o.identity.vid == 0x36B0 && o.identity.pid == 0x3009);
        assert(o.identity.legacyKey == L"pmo:3002" && o.identity.instance.empty());
        assert(o.name == L"PMOKEY WAVE 75");
        assert(o.kind == DeviceKind::Keyboard && o.via == L"USB cable");
        assert(o.percent == 64 && o.charging && o.graceSec == 1800);
        // Must send START, QUERY, and STOP_COMM.
        assert(writes.size() == 3);
        assert(writes[0] == (std::vector<BYTE>{ 0x00, 0xAA, 0x10 }));
        assert(writes[1] == (std::vector<BYTE>{ 0x00, 0xAA, 0x30, 0x18 }));
        assert(writes[2] == (std::vector<BYTE>{ 0x00, 0xAA, 0x11 }));
    }

    // 2. Wired at 100% with reply[9] == 0 is no longer marked charging.
    {
        Reset();
        PollContext ctx;
        ctx.colls = { Collection(0x3009, 65) };
        replies = { StartReply(), BatteryReply(100, 0) };
        PollPmoWave75(ctx);
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 100 && !ctx.observations[0].charging);
    }

    // 3. 2.4 GHz receiver (36B0:3002) reports wireless battery, charging flag, and graceSec = 1800.
    {
        Reset();
        PollContext ctx;
        ctx.colls = { Collection(0x3002, 33) };
        replies = { StartReply(), BatteryReply(65, 0) };
        PollPmoWave75(ctx);
        assert(ctx.observations.size() == 1 && ctx.IsClaimed(0x36B0, 0x3002));
        const auto& o = ctx.observations[0];
        assert(o.identity.source == DeviceSource::Builtin);
        assert(o.identity.vid == 0x36B0 && o.identity.pid == 0x3002);
        assert(o.identity.legacyKey == L"pmo:3002" && o.identity.instance.empty());
        assert(o.via == L"2.4 GHz receiver");
        assert(o.percent == 65 && !o.charging && o.graceSec == 1800);
    }

    // 4. Unrelated reports and failed status (0x0F) are skipped before a valid reply.
    {
        Reset();
        PollContext ctx;
        ctx.colls = { Collection(0x3002, 33) };
        std::vector<BYTE> noise = { 0x01, 0x02, 0x03 };
        replies = { noise, StartReply(), BatteryReply(50, 0, 0x0F), BatteryReply(72, 1, 0x55) };
        PollPmoWave75(ctx);
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 72 && ctx.observations[0].charging);
    }

    // 5. Non-matching HID collections are ignored without opening.
    {
        Reset();
        PollContext ctx;
        ctx.colls = {
            Collection(0x3002, 33, 0xFF00, 0x0001),
            Collection(0x3009, 9, 0xFF60, 0x0061),
        };
        PollPmoWave75(ctx);
        assert(ctx.observations.empty() && openedPids.empty());
    }

    puts("PMOKEY WAVE 75 driver tests passed");
}
