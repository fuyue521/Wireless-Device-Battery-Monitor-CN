// Exercise the Kysona / CompX driver with a simulated HID transport; no hardware commands are sent.
#include "../src/drivers/drivers.h"

#include <cassert>
#include <cstdio>

namespace {
std::vector<std::vector<BYTE>> replies;
std::vector<USHORT> openedPids;
std::wstring productName = L"EWEADN 8K";

BYTE Checksum(const std::vector<BYTE>& b) {
    unsigned sum = 0;
    for (int i = 0; i < 16; i++) sum += b[i];
    return (BYTE)(0x55 - sum);
}

std::vector<BYTE> Reply03(BYTE online) {
    std::vector<BYTE> r(17, 0);
    r[0] = 0x08;
    r[1] = 0x03;
    r[5] = 0x01;
    r[6] = online;
    r[16] = Checksum(r);
    return r;
}

std::vector<BYTE> Reply04(BYTE percent, BYTE charging, USHORT mv) {
    std::vector<BYTE> r(17, 0);
    r[0] = 0x08;
    r[1] = 0x04;
    r[5] = 0x02;
    r[6] = percent;
    r[7] = charging;
    r[8] = (BYTE)(mv >> 8);
    r[9] = (BYTE)(mv & 0xFF);
    r[16] = Checksum(r);
    return r;
}

HidColl Collection(USHORT vid, USHORT pid, const std::wstring& product = L"") {
    HidColl c;
    c.vid = vid;
    c.pid = pid;
    c.iface = 1;
    c.path = L"hid";
    c.product = product;
    c.caps.UsagePage = 0xFF02;
    c.caps.Usage = 0x0002;
    c.caps.InputReportByteLength = 17;
    c.caps.OutputReportByteLength = 17;
    return c;
}
}  // namespace

bool HidDev::Open(const HidColl& c) { c_ = c; openedPids.push_back(c.pid); return true; }
bool HidDev::OpenFeatureOnly(const HidColl& c) { c_ = c; return true; }
void HidDev::Close() {}
void HidDev::Flush() {}
bool HidDev::Write(const std::vector<BYTE>&, int) { return true; }
int HidDev::Read(std::vector<BYTE>& out, int) {
    if (replies.empty()) return -1;
    out = replies.front();
    replies.erase(replies.begin());
    return (int)out.size();
}
std::wstring HidProduct(const HidColl& c) { return c.product.empty() ? productName : c.product; }
DeviceKind KindFromCollections(const std::vector<HidColl>&, USHORT, USHORT) { return DeviceKind::Mouse; }
std::wstring Hex4(USHORT v) {
    wchar_t text[8];
    swprintf(text, 8, L"%04X", v);
    return text;
}
const wchar_t* GWolvesModelName(USHORT) { return L""; }
bool GWolvesIsCable(USHORT) { return false; }

int main() {
    // 1. EWEADN 8K on 2.4 GHz receiver (3554:F517).
    {
        PollContext ctx;
        ctx.colls = { Collection(0x3554, 0xF517) };
        replies = { Reply03(1), Reply04(80, 0, 4126) };
        PollKysona(ctx);
        assert(ctx.observations.size() == 1 && ctx.IsClaimed(0x3554, 0xF517));
        const auto& o = ctx.observations[0];
        assert(o.name == L"EWEADN 8K" && o.via == L"2.4 GHz receiver");
        assert(o.percent == 80 && !o.charging && o.millivolts == 4126 && o.graceSec == 1800);
        assert(o.identity.source == DeviceSource::Builtin && o.identity.vid == 0x3554 && o.identity.pid == 0xF517);
        assert(o.identity.legacyKey == L"kysona:3554:F517" && o.identity.instance.empty());
    }

    // 2. EWEADN wired USB cable (3554:F515) reports USB cable and shares the 8K receiver's legacyKey.
    {
        openedPids.clear();
        PollContext ctx;
        ctx.colls = { Collection(0x3554, 0xF515, L"EWEADN Z7") };
        replies = { Reply03(1), Reply04(92, 1, 4150) };
        PollKysona(ctx);
        assert(ctx.observations.size() == 1 && ctx.IsClaimed(0x3554, 0xF515) && ctx.IsClaimed(0x3554, 0xF517));
        const auto& o = ctx.observations[0];
        assert(o.name == L"EWEADN Z7" && o.via == L"USB cable");
        assert(o.percent == 92 && o.charging && o.millivolts == 4150);
        assert(o.identity.source == DeviceSource::Builtin && o.identity.vid == 0x3554 && o.identity.pid == 0xF515);
        assert(o.identity.legacyKey == L"kysona:3554:F517" && o.identity.instance.empty());
        assert(o.graceSec == 1800);
    }

    // 2b. EWEADN USB cable (F515, "EWEADN Z7") and 8K receiver (F517, "EWEADN 8K") present together:
    //     cable wins, claims the 8K receiver without opening it, and only one entry is emitted.
    {
        openedPids.clear();
        PollContext ctx;
        ctx.colls = { Collection(0x3554, 0xF517, L"EWEADN 8K"), Collection(0x3554, 0xF515, L"EWEADN Z7") };
        replies = { Reply03(1), Reply04(85, 1, 4100), Reply03(1), Reply04(84, 0, 4090) };
        PollKysona(ctx);
        assert(ctx.observations.size() == 1);
        assert(openedPids.size() == 1 && openedPids[0] == 0xF515);
        assert(ctx.IsClaimed(0x3554, 0xF515) && ctx.IsClaimed(0x3554, 0xF517));
        assert(ctx.observations[0].identity.legacyKey == L"kysona:3554:F517" && ctx.observations[0].via == L"USB cable");
        assert(ctx.observations[0].percent == 85 && ctx.observations[0].charging);
    }

    // 2c. VXE R1 cable (F58C) is polled before receiver (F58A) despite having a higher PID, shares legacyKey.
    {
        openedPids.clear();
        PollContext ctx;
        ctx.colls = { Collection(0x3554, 0xF58A, L"VXE NordicMouse 1K Dongle"), Collection(0x3554, 0xF58C, L"VXE R1") };
        replies = { Reply03(1), Reply04(70, 1, 4000) };
        PollKysona(ctx);
        assert(ctx.observations.size() == 1);
        assert(openedPids.size() == 1 && openedPids[0] == 0xF58C);
        assert(ctx.IsClaimed(0x3554, 0xF58C) && ctx.IsClaimed(0x3554, 0xF58A));
        assert(ctx.observations[0].identity.legacyKey == L"kysona:3554:F58A" && ctx.observations[0].via == L"USB cable");
    }

    // 3. Offline mouse on 2.4 GHz dongle is claimed without adding an entry.
    {
        PollContext ctx;
        ctx.colls = { Collection(0x3554, 0xF517) };
        replies = { Reply03(0) };
        PollKysona(ctx);
        assert(ctx.observations.empty() && ctx.IsClaimed(0x3554, 0xF517));
    }

    // 4. Bad checksum reply is ignored.
    {
        PollContext ctx;
        ctx.colls = { Collection(0x3554, 0xF517) };
        auto bad = Reply04(50, 0, 3900);
        bad[16] ^= 0xFF;
        replies = { Reply03(1), bad, Reply04(77, 0, 4010) };
        PollKysona(ctx);
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 77 && ctx.observations[0].millivolts == 4010);
        assert(ctx.observations[0].identity.legacyKey == L"kysona:3554:F517" && ctx.observations[0].graceSec == 1800);
    }

    // 5. The same model on its USB cable and 2.4 GHz receiver has the same name; cable is polled
    //    first, claims the paired receiver, and shares legacyKey kysona:3554:F517.
    {
        openedPids.clear();
        PollContext ctx;
        ctx.colls = { Collection(0x3554, 0xF517), Collection(0x3554, 0xF515) };
        replies = { Reply03(1), Reply04(80, 1, 4126) };
        PollKysona(ctx);
        assert(ctx.observations.size() == 1);
        assert(openedPids.size() == 1 && openedPids[0] == 0xF515);
        assert(ctx.IsClaimed(0x3554, 0xF515) && ctx.IsClaimed(0x3554, 0xF517));
        const auto& o = ctx.observations[0];
        assert(o.name == L"EWEADN 8K" && o.via == L"USB cable" && o.charging);
        assert(o.percent == 80 && o.identity.legacyKey == L"kysona:3554:F517");
        assert(o.identity.source == DeviceSource::Builtin && o.identity.instance.empty());
    }

    puts("Kysona / EWEADN driver tests passed");
}
