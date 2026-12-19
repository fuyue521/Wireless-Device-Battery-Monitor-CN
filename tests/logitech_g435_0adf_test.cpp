#include "../src/drivers/logitech_g435_0adf.h"
// The Makefile builds this test without extra translation units; include the production poller so
// the simulated transport below also exercises PollLogitechG435's structured output.
#include "../src/drivers/logitech_g435_0adf.cpp"

#include <cassert>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

namespace {
int opens = 0;
std::map<std::wstring, std::vector<std::uint8_t>> repliesByPath;  // battery reply per dongle path
std::map<std::wstring, std::vector<std::uint8_t>> pendingByPath;

// Reply matching GET_BATTERY (the final "PA" OTA command 00 31), as captured in the driver header.
std::vector<std::uint8_t> BatteryReply(int mv) {
    std::vector<std::uint8_t> reply(64, 0);
    const std::uint8_t body[] = { 0x50, 0x49, 0x00, 0x07, 0x00, 0x06, 0x85, 0x00,
                                  (std::uint8_t)mv, (std::uint8_t)(mv >> 8) };
    for (size_t i = 0; i < sizeof(body); i++) reply[10 + i] = body[i];
    return reply;
}

bool IsGetBattery(const std::vector<BYTE>& d) {
    // Write buffer: [report id 0][cmd 0x80][len][crc lo][crc hi][body: 50 41 06 seq 01 00 31].
    return d.size() == 65 && d[1] == 0x80 && d[5] == 0x50 && d[6] == 0x41 && d[7] == 0x06 && d[9] == 0x01 &&
           d[10] == 0x00 && d[11] == 0x31;
}

HidColl Dongle(const std::wstring& path) {
    HidColl c;
    c.path = path;
    c.vid = 0x046D;
    c.pid = 0x0ADF;
    c.caps.UsagePage = 0xFF00;
    c.caps.Usage = 0x0001;
    c.caps.InputReportByteLength = 65;
    c.caps.OutputReportByteLength = 65;
    return c;
}

PollContext Context(std::vector<HidColl> colls) {
    opens = 0;
    repliesByPath.clear();
    pendingByPath.clear();
    PollContext ctx;
    ctx.colls = std::move(colls);
    return ctx;
}
}  // namespace

// Stand-ins for the Win32 HID transport. The production driver is linked unchanged.
bool HidDev::Open(const HidColl& c) {
    ++opens;
    c_ = c;
    h_ = reinterpret_cast<HANDLE>(1);
    overlapped_ = true;
    return true;
}
void HidDev::Close() { h_ = INVALID_HANDLE_VALUE; }
void HidDev::Flush() { pendingByPath[c_.path].clear(); }
bool HidDev::Write(const std::vector<BYTE>& data, int) {
    assert(data.size() == 65 && data[0] == 0);
    if (IsGetBattery(data) && repliesByPath.count(c_.path)) pendingByPath[c_.path] = repliesByPath[c_.path];
    return true;
}
int HidDev::Read(std::vector<BYTE>& out, int timeoutMs) {
    assert(timeoutMs > 0);
    auto& pending = pendingByPath[c_.path];
    if (pending.empty()) return -1;
    out = pending;
    pending.clear();
    return (int)out.size();
}
std::wstring Hex4(USHORT v) {
    wchar_t text[8];
    swprintf(text, 8, L"%04X", v);
    return text;
}

int main() {
    // CRC-16/XMODEM check value.
    const std::uint8_t check[] = { '1', '2', '3', '4', '5', '6', '7', '8', '9' };
    assert(G435Adf::Crc16(check, sizeof(check)) == 0x31C3);

    // Frame layout: cmd, body length, CRC (little endian) over the frame with the CRC zeroed.
    auto f = G435Adf::Frame(0x84, { 0x01 });
    assert(f.size() == 64 && f[0] == 0x84 && f[1] == 1 && f[4] == 0x01 && f[5] == 0);
    auto zeroed = f;
    zeroed[2] = zeroed[3] = 0;
    std::uint16_t crc = G435Adf::Crc16(zeroed.data(), zeroed.size());
    assert(f[2] == (crc & 0xFF) && f[3] == (crc >> 8));

    // GET_BATTERY command as sent by the original tool (sequence 5 after the init and mode steps).
    auto pa = G435Adf::Pa(0x06, 5, 1, { 0x00, 0x31 });
    assert((pa == std::vector<std::uint8_t>{ 0x50, 0x41, 0x06, 0x05, 0x01, 0x00, 0x31 }));

    // Battery reply (synthetic, built on the pattern the original tool matches): 3780 mV = 0x0EC4.
    std::vector<std::uint8_t> reply(64, 0);
    const std::uint8_t body[] = { 0x50, 0x49, 0x00, 0x07, 0x00, 0x06, 0x85, 0x00, 0xC4, 0x0E };
    for (size_t i = 0; i < sizeof(body); i++) reply[10 + i] = body[i];
    assert(G435Adf::ParseMillivolts(reply.data(), reply.size()) == 3780);

    // Implausible voltage (dongle answering itself) and missing reply are rejected.
    reply[18] = 0xD2;
    reply[19] = 0x00;
    assert(G435Adf::ParseMillivolts(reply.data(), reply.size()) == -1);
    std::vector<std::uint8_t> empty(64, 0);
    assert(G435Adf::ParseMillivolts(empty.data(), empty.size()) == -1);

    // Voltage curve.
    assert(G435Adf::Percent(4250) == 100 && G435Adf::Percent(4200) == 100);
    assert(G435Adf::Percent(3800) == 55 && G435Adf::Percent(3775) == 50);
    assert(G435Adf::Percent(3400) == 0 && G435Adf::Percent(3000) == 0);

    // Poller: one dongle answering 3800 mV -> 55 %, with structured identity and no grace period.
    {
        auto ctx = Context({ Dongle(L"g435-dongle") });
        repliesByPath[L"g435-dongle"] = BatteryReply(3800);
        PollLogitechG435(ctx);
        assert(opens == 1 && ctx.observations.size() == 1);
        assert(ctx.IsClaimed(0x046D, 0x0ADF));
        const auto& o = ctx.observations[0];
        assert(o.identity.source == DeviceSource::Builtin);
        assert(o.identity.vid == 0x046D && o.identity.pid == 0x0ADF);
        assert(o.identity.legacyKey == L"g435:0ADF" && !o.identity.instance.empty());
        assert(o.identity.container.empty() && o.graceSec == 0);
        assert(ctx.IsInstanceClaimed(o.identity.instance));
        assert(o.name == L"Logitech G435" && o.kind == DeviceKind::Headset && o.via == L"2.4 GHz receiver");
        assert(o.connected && o.percent == 55 && o.millivolts == 3800 && !o.charging && !o.asleep);
    }

    // Dongle present but the headset is off or out of range: listed as not connected, still claimed.
    {
        auto ctx = Context({ Dongle(L"g435-offline") });
        PollLogitechG435(ctx);
        assert(ctx.observations.size() == 1 && ctx.IsClaimed(0x046D, 0x0ADF));
        const auto& o = ctx.observations[0];
        assert(!o.connected && o.percent == -1 && o.millivolts == 0 && !o.charging);
        assert(o.identity.source == DeviceSource::Builtin && o.identity.vid == 0x046D && o.identity.pid == 0x0ADF);
        assert(o.identity.legacyKey == L"g435:0ADF" && !o.identity.instance.empty());
        assert(o.graceSec == 0 && ctx.IsInstanceClaimed(o.identity.instance));
    }

    // Two identical dongles: both are reported with distinct stable instance hints and one shared
    // legacy model key.
    {
        auto ctx = Context({ Dongle(L"g435-a"), Dongle(L"g435-b") });
        repliesByPath[L"g435-a"] = BatteryReply(4200);
        repliesByPath[L"g435-b"] = BatteryReply(3500);
        PollLogitechG435(ctx);
        assert(opens == 2 && ctx.observations.size() == 2 && ctx.IsClaimed(0x046D, 0x0ADF));
        assert(ctx.observations[0].percent == 100 && ctx.observations[0].millivolts == 4200);
        assert(ctx.observations[1].percent == 5 && ctx.observations[1].millivolts == 3500);
        for (const auto& o : ctx.observations) {
            assert(o.identity.source == DeviceSource::Builtin);
            assert(o.identity.vid == 0x046D && o.identity.pid == 0x0ADF);
            assert(o.identity.legacyKey == L"g435:0ADF" && !o.identity.instance.empty());
            assert(o.connected && o.graceSec == 0 && ctx.IsInstanceClaimed(o.identity.instance));
        }
        assert(ctx.observations[0].identity.instance != ctx.observations[1].identity.instance);
    }

    // Already claimed, or a collection that is not the vendor channel: nothing is opened.
    {
        PollContext claimed;
        claimed.colls = { Dongle(L"g435-claimed") };
        claimed.Claim(0x046D, 0x0ADF);
        opens = 0;
        PollLogitechG435(claimed);
        assert(opens == 0 && claimed.observations.empty());

        HidColl other = Dongle(L"g435-other");
        other.caps.UsagePage = 0xFF01;
        auto ctx = Context({ other });
        PollLogitechG435(ctx);
        assert(opens == 0 && ctx.observations.empty());
    }

    std::puts("logitech_g435_0adf_test: ok");
    return 0;
}
