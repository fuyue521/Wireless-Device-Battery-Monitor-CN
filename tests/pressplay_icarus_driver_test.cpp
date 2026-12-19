// Exercise the Press Play ICARUS V2 / AJAZZ AJ159NL P NearLink pollers with simulated HID replies.
#include "../src/drivers/drivers.h"

#include <cassert>
#include <cstdio>

namespace {
std::vector<BYTE> reply;
std::vector<BYTE> inputReport;
int opens = 0;
int ajazzCommandIndex = 0;
bool openOk = true;

HidColl Collection(USHORT pid = 0x6434) {
    HidColl c;
    c.path = pid == 0x6425 ? L"AJAZZ_TEST_COLLECTION" : L"ICARUS_TEST_COLLECTION";
    c.vid = 0x7768;
    c.pid = pid;
    c.iface = 1;
    c.caps.UsagePage = 0xFFB2;
    c.caps.Usage = 1;
    c.caps.InputReportByteLength = c.caps.OutputReportByteLength = 64;
    return c;
}

std::vector<BYTE> AjazzStatus(int percent, int charging) {
    std::vector<BYTE> r(64, 0);
    r[0] = 0x06;
    r[1] = 0xFA;
    r[2] = 0x03;
    r[5] = 0x03;
    r[6] = (BYTE)percent;
    r[7] = (BYTE)charging;
    return r;
}
}  // namespace

bool HidDev::Open(const HidColl& c) {
    ++opens;
    if (!openOk) return false;
    c_ = c;
    h_ = reinterpret_cast<HANDLE>(1);
    overlapped_ = true;
    if (c.pid == 0x6425) ajazzCommandIndex = 0;
    return true;
}
void HidDev::Close() { h_ = INVALID_HANDLE_VALUE; }
void HidDev::Flush() {}
int HidDev::Read(std::vector<BYTE>& r, int) {
    if (inputReport.empty()) return -1;
    r = inputReport;
    inputReport.clear();
    return (int)r.size();
}
int HidDev::SetOutputAndRead(const std::vector<BYTE>& q, std::vector<BYTE>& r, int ms) {
    if (c_.pid == 0x6434) {
        std::vector<BYTE> expected(64, 0);
        expected[0] = 6;
        expected[1] = 5;
        assert(q == expected && ms == 500);
        r = reply;
        return r.empty() ? -1 : (int)r.size();
    }

    static const std::vector<std::vector<BYTE>> commands = {
        { 0x06, 0x05 }, { 0x06, 0x05 }, { 0x06, 0x07 },
        { 0x06, 0x11 }, { 0x06, 0x31, 0x3B }, { 0x06, 0x31, 0x05, 0x3B },
    };
    assert(c_.pid == 0x6425);
    assert(ajazzCommandIndex < (int)commands.size());
    assert(q == commands[ajazzCommandIndex]);
    ++ajazzCommandIndex;
    assert(ms == 250);
    r.assign(64, 0);
    r[0] = 0x06;
    r[1] = commands[ajazzCommandIndex - 1][1];  // ordinary command echo, not battery status
    return (int)r.size();
}

int main() {
    openOk = true;

    // ICARUS V2: only 06 05 / 06 05 26 reply with level at byte 13 is accepted.
    for (int level : { 0, 90, 100, 101 }) {
        PollContext c;
        c.colls = { Collection() };
        reply.assign(64, 0);
        reply[0] = 6;
        reply[1] = 5;
        reply[2] = 0x26;
        reply[13] = (BYTE)level;
        PollPressPlayIcarus(c);
        assert(c.observations.size() == (level <= 100 ? 1u : 0u));
        if (level <= 100) {
            const auto& o = c.observations[0];
            assert(o.identity.source == DeviceSource::Builtin);
            assert(o.identity.vid == 0x7768 && o.identity.pid == 0x6434);
            assert(o.identity.legacyKey == L"pressplay:icarus-v2" && o.identity.instance.empty());
            assert(o.name == L"Press Play ICARUS V2 Nearlink" && o.kind == DeviceKind::Mouse);
            assert(o.via == L"2.4 GHz receiver" && o.percent == level);
            assert(c.IsClaimed(0x7768, 0x6434));
            int before = opens;
            PollPressPlayIcarus(c);
            assert(opens == before);
        }
    }

    // AJAZZ: the six captured read-only output reports are sent, then 06 FA is decoded.
    {
        PollContext c;
        c.colls = { Collection(0x6425) };
        inputReport = AjazzStatus(100, 1);
        opens = 0;
        ajazzCommandIndex = 0;
        PollPressPlayIcarus(c);
        assert(ajazzCommandIndex == 6 && c.observations.size() == 1);
        assert(c.IsClaimed(0x7768, 0x6425));
        const auto& o = c.observations[0];
        assert(o.identity.source == DeviceSource::Builtin);
        assert(o.identity.vid == 0x7768 && o.identity.pid == 0x6425);
        assert(o.identity.legacyKey == L"ajazz:aj159nlp-nearlink" && o.identity.instance.empty());
        assert(o.name == L"AJAZZ AJ159NL P" && o.kind == DeviceKind::Mouse);
        assert(o.via == L"2.4 GHz receiver" && o.percent == 100 && o.charging);
    }

    // Cached AJAZZ reading remains available; startup commands are not replayed.
    {
        PollContext c;
        c.colls = { Collection(0x6425) };
        inputReport.clear();
        PollPressPlayIcarus(c);
        assert(ajazzCommandIndex == 6 && c.observations.size() == 1);
        assert(c.observations[0].percent == 100 && c.observations[0].charging);
    }

    // Malformed status frames and out-of-range values are rejected.
    for (int fault = 0; fault < 4; ++fault) {
        PollContext c;
        HidColl h = Collection(0x6425);
        h.path = L"AJAZZ_INVALID_" + std::to_wstring(fault);
        c.colls = { h };
        inputReport = AjazzStatus(75, 0);
        if (fault == 0) inputReport[2] ^= 1;
        if (fault == 1) inputReport[5] ^= 1;
        if (fault == 2) inputReport[6] = 101;
        if (fault == 3) inputReport[7] = 2;
        PollPressPlayIcarus(c);
        assert(c.observations.empty());
    }

    // Unrelated HID collections are ignored.
    for (int fault = 0; fault < 5; ++fault) {
        HidColl h = Collection(0x6425);
        h.path = L"AJAZZ_WRONG_COLLECTION_" + std::to_wstring(fault);
        if (fault == 0) h.iface = 0;
        if (fault == 1) h.vid++;
        if (fault == 2) h.pid++;
        if (fault == 3) h.caps.UsagePage++;
        if (fault == 4) h.caps.Usage++;
        PollContext c;
        c.colls = { h };
        opens = 0;
        PollPressPlayIcarus(c);
        assert(opens == 0 && c.observations.empty());
    }

    openOk = false;
    {
        PollContext c;
        c.colls = { Collection() };
        PollPressPlayIcarus(c);
        assert(c.observations.empty());
    }
    openOk = true;

    std::puts("Press Play / AJAZZ tests passed");
    return 0;
}
