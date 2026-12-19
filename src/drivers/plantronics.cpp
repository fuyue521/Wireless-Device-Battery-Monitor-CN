// Plantronics / Poly headsets (Voyager 8200 UC) behind the BT600 USB Bluetooth adapter (047F:02EE / 02F7).
// Ported from HaloBattery (github.com/HeyOkay/HaloBattery, providers/plantronics.py, MIT; confirmed there on
// hardware), itself from HeadsetControl's plantronics_bt600.hpp.
// Report 07 on the vendor collection FFA2:0003, 64 bytes, zero-padded:
//   07 01 01 10 <len> <addr> 00 00 <op> <grp> <item> <value...>
//   addr 00 = the adapter, 20 = the headset; replies carry 00 (adapter) / 02 (headset).
// The adapter needs the attach sequence first (output report 06 01, a HELLO to the adapter, a HELLO to the
// headset). Then GET group 0A item 1A: <level> <level count> <charging> <minutes hi> <minutes lo>, and the
// percentage is level * 100 / (count - 1). Only the battery is read; no setting is written.
#include "drivers.h"

#include <algorithm>
#include <cwctype>

namespace {

constexpr USHORT kVid = 0x047F;
constexpr BYTE kReport = 0x07;
constexpr BYTE kAddrDongle = 0x00, kAddrHeadset = 0x20, kReplyDongle = 0x00, kReplyHeadset = 0x02;
constexpr BYTE kOpHello = 0x01, kOpGet = 0x02, kOpHelloAck = 0x08, kOpGetReply = 0x03;
constexpr BYTE kGrpHello = 0x01, kItemHello = 0x02, kGrpBattery = 0x0A, kItemBattery = 0x1A;

std::vector<BYTE> Frame(BYTE op, BYTE grp, BYTE item, BYTE addr) {
    std::vector<BYTE> f(64, 0);
    BYTE head[] = { kReport, 0x01, 0x01, 0x10, (BYTE)(op == kOpGet ? 0x06 : 0x07), addr, 0x00, 0x00, op, grp, item };
    std::copy(std::begin(head), std::end(head), f.begin());
    return f;
}

bool IsReply(const std::vector<BYTE>& r, int n, BYTE op, BYTE grp, BYTE item, BYTE addr) {
    return n > 10 && r[0] == kReport && r[1] == 0x01 && r[2] == 0x01 && r[3] == 0x10 && r[5] == addr && r[9] == grp &&
           r[10] == item && r[8] == op;
}

// Waits for the reply to (op, grp, item), skipping events; false after 16 reports or a 1 s silence.
bool Await(HidDev& d, BYTE op, BYTE grp, BYTE item, BYTE addr, std::vector<BYTE>& r) {
    for (int i = 0; i < 16; i++) {
        int n = d.Read(r, 1000);
        if (n <= 0) return false;
        if (IsReply(r, n, op, grp, item, addr)) return true;
    }
    return false;
}

bool ReadBattery(const HidColl& c, int& percent, bool& charging) {
    HidDev d;
    if (!d.Open(c)) return false;
    d.Flush();
    d.Write({ 0x06, 0x01 });  // the adapter's attach nudge; harmless if it is already attached
    std::vector<BYTE> r;
    d.Write(Frame(kOpHello, kGrpHello, kItemHello, kAddrDongle));
    Await(d, kOpHelloAck, kGrpHello, kItemHello, kReplyDongle, r);
    if (!d.Write(Frame(kOpHello, kGrpHello, kItemHello, kAddrHeadset)) ||
        !Await(d, kOpHelloAck, kGrpHello, kItemHello, kReplyHeadset, r))
        return false;  // headset off, out of range or not paired with the adapter
    if (!d.Write(Frame(kOpGet, kGrpBattery, kItemBattery, kAddrHeadset)) ||
        !Await(d, kOpGetReply, kGrpBattery, kItemBattery, kReplyHeadset, r) || r.size() < 14)
        return false;
    int level = r[11], count = r[12];
    if (count < 2 || level >= count) return false;  // not the adapter's own scale
    percent = level * 100 / (count - 1);
    charging = r[13] != 0;
    return true;
}

// Stable key of the physical adapter a collection belongs to: strips interface/collection numbers
// from a standard HID path so several collections of one adapter group together while two
// identical adapters stay apart. Paths of another shape are used verbatim.
std::wstring PhysicalDeviceKey(const HidColl& c) {
    std::wstring p = c.path;
    for (auto& ch : p) ch = (wchar_t)towlower(ch);
    size_t a = p.find(L'#');
    size_t b = a == std::wstring::npos ? a : p.find(L'#', a + 1);
    size_t e = b == std::wstring::npos ? b : p.find(L'#', b + 1);
    if (e == std::wstring::npos) return p;
    std::wstring hw = p.substr(a + 1, b - a - 1), inst = p.substr(b + 1, e - b - 1);
    size_t cut = hw.find(L"&mi_");
    size_t col = hw.find(L"&col");
    if (col != std::wstring::npos && (cut == std::wstring::npos || col < cut)) cut = col;
    if (cut != std::wstring::npos) hw.erase(cut);
    size_t amp = inst.rfind(L'&');
    if (amp != std::wstring::npos) inst.erase(amp);
    return hw + L"#" + inst;
}

}  // namespace

void PollPlantronics(PollContext& ctx) {
    for (USHORT pid : { (USHORT)0x02EE, (USHORT)0x02F7 }) {
        if (ctx.IsClaimed(kVid, pid)) continue;
        struct Group { std::wstring key; std::vector<const HidColl*> colls; };
        std::vector<Group> groups;
        for (const HidColl* c : ctx.Find(kVid, pid, [](const HidColl& c) { return c.page() == 0xFFA2 && c.usage() == 0x0003; })) {
            std::wstring key = PhysicalDeviceKey(*c);
            auto it = std::find_if(groups.begin(), groups.end(), [&](const Group& g) { return g.key == key; });
            if (it == groups.end()) groups.push_back({ key, { c } });
            else it->colls.push_back(c);
        }
        bool any = false;
        // One FFA2:0003 collection per BT600 adapter: every adapter is its own instance.
        for (const Group& group : groups) {
            std::wstring instance = Hex4(kVid) + L":" + Hex4(pid) + L":" + group.key;
            if (ctx.IsInstanceClaimed(instance)) continue;
            for (const HidColl* c : group.colls) {
                int percent = -1;
                bool charging = false;
                if (!ReadBattery(*c, percent, charging)) continue;
                DeviceObservation o;
                o.identity.source = DeviceSource::Builtin;
                o.identity.vid = kVid;
                o.identity.pid = pid;
                o.identity.instance = instance;
                o.identity.legacyKey = L"plantronics:" + Hex4(pid);
                o.name = L"Poly / Plantronics headset";
                o.kind = DeviceKind::Headset;
                o.via = L"BT600 adapter";
                o.percent = Clamp100(percent);
                o.charging = charging;
                ctx.Add(o, instance);
                any = true;
                break;
            }
        }
        if (any) ctx.Claim(kVid, pid);
    }
}
