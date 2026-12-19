// Niceboy MW400 wireless mouse on its 2.4 GHz "Wireless Receiver" (248A:FA02).
// Protocol from the Niceboy MW400 configuration app (Niceboy MW400.exe, WillGetBatteryThread and the
// RefreshBatteryStatus slot), its "Threadread bat" debug output, and replies read from an MW400:
//  * Collection: interface 0, the vendor collection with report 05 (usage 0001:0000, 33 bytes in and out).
//  * Request (interrupt OUT): [05][24][FA][48][00 ...]. The app sends it about every 27 s.
//  * Reply (input report 05): [05][xx][FA][48][lo][hi][charging][...]; the app only accepts [3] = 48.
//    raw = lo | hi << 8, millivolts = raw * 990 / 240. lo, hi and charging all 0: mouse not linked.
//  * Percent: the app's own table in 10% steps (>= 4200 mV 100%, 4100 90%, 4000 80%, 3900 70%,
//    3800 60%, 3700 50%, 3500 40%, 3400 30%, 3200 20%, else 10%).
//    Example: 05 49 FA 48 EA 03 00 = raw 1002 = 4133 mV = 90%, not charging.
// The 248A vendor id is shared by other Telink receivers (Machenike, Delux, Darmoshark, Ajazz), so only
// this exact product id is matched.
#include "drivers.h"

#include <algorithm>
#include <cwctype>

namespace {
constexpr USHORT kVendor = 0x248A, kMw400Receiver = 0xFA02;
constexpr BYTE kReport = 0x05;
constexpr int kReplyTimeoutMs = 500;

bool IsVendorCollection(const HidColl& c) {
    return c.iface == 0 && c.page() == 0x0001 && c.usage() == 0x0000 && c.inLen() == 33 && c.outLen() == 33;
}

int PercentFromMillivolts(int mv) {
    static const int kMv[] = { 4200, 4100, 4000, 3900, 3800, 3700, 3500, 3400, 3200 };
    static const int kPct[] = { 100, 90, 80, 70, 60, 50, 40, 30, 20 };
    for (size_t i = 0; i < sizeof(kMv) / sizeof(kMv[0]); i++)
        if (mv >= kMv[i]) return kPct[i];
    return 10;
}

bool IsBatteryReply(const std::vector<BYTE>& r) {
    return r.size() >= 7 && r[0] == kReport && r[2] == 0xFA && r[3] == 0x48;
}

// Waits for the battery reply, skipping any other report 05 traffic, until one absolute deadline.
bool ReadBatteryReply(HidDev& d, std::vector<BYTE>& r) {
    ULONGLONG end = GetTickCount64() + kReplyTimeoutMs;
    for (;;) {
        LONGLONG left = (LONGLONG)end - (LONGLONG)GetTickCount64();
        if (left <= 0 || d.Read(r, (int)left) < 0) return false;
        if (IsBatteryReply(r)) return true;
    }
}

// Stable key of the physical receiver a collection belongs to: strips interface/collection
// numbers from a standard HID path so several collections of one receiver group together while
// two identical receivers stay apart. Paths of another shape are used verbatim.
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

void PollNiceboy(PollContext& ctx) {
    if (ctx.IsClaimed(kVendor, kMw400Receiver)) return;
    struct Group { std::wstring key; std::vector<const HidColl*> colls; };
    std::vector<Group> groups;
    for (const HidColl* c : ctx.Find(kVendor, kMw400Receiver, IsVendorCollection)) {
        std::wstring key = PhysicalDeviceKey(*c);
        auto it = std::find_if(groups.begin(), groups.end(), [&](const Group& g) { return g.key == key; });
        if (it == groups.end()) groups.push_back({ key, { c } });
        else it->colls.push_back(c);
    }
    bool any = false;
    // Each 248A:FA02 receiver exposes one vendor collection: every receiver is its own instance.
    for (const Group& group : groups) {
        std::wstring instance = Hex4(kVendor) + L":" + Hex4(kMw400Receiver) + L":" + group.key;
        if (ctx.IsInstanceClaimed(instance)) continue;
        for (const HidColl* c : group.colls) {
            HidDev d;
            if (!d.Open(*c)) continue;
            d.Flush();
            std::vector<BYTE> r;
            if (!d.Write({ kReport, 0x24, 0xFA, 0x48 }) || !ReadBatteryReply(d, r)) continue;
            DeviceObservation o;
            o.identity.source = DeviceSource::Builtin;
            o.identity.vid = kVendor;
            o.identity.pid = kMw400Receiver;
            o.identity.instance = instance;
            o.identity.legacyKey = L"niceboy:" + Hex4(kMw400Receiver);
            o.name = L"Niceboy MW400";
            o.kind = DeviceKind::Mouse;
            o.via = L"2.4 GHz receiver";
            o.graceSec = 1800;
            if ((r[4] | r[5] | r[6]) == 0) {
                o.asleep = true;  // receiver answered, mouse asleep or off: keep the last level
            } else {
                o.millivolts = (r[4] | (r[5] << 8)) * 990 / 240;
                o.percent = PercentFromMillivolts(o.millivolts);
                o.charging = r[6] != 0;
            }
            ctx.Add(o, instance);
            any = true;
            break;
        }
    }
    if (any) ctx.Claim(kVendor, kMw400Receiver);
}
