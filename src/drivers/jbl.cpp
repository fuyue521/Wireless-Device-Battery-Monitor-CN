// Quantum 350 (0ECB:206B): JBL QuantumENGINE 2.9.4 registers BatteryLevelProp (HIDV1 GET 49)
// and HIDV1WirelessConnectionStateProp (GET 68) for Q350TV1. Each returns one payload byte.
// The Windows collection is documented in https://github.com/krisgfx9/Wireless-Device-Battery-Monitor/issues/259
//
// JBL Quantum 520 / 650 / 850 / 950 (and X variants) headsets, vendor 0ECB, "HIDV3" protocol on the
// vendor collection with usage page FF12 (64-byte reports: input 86, output 87, feature 88).
//   request (feature 88): [88][00 DD][01 00][01][00][02 00][feature lo][feature hi]
//            identifier DD00 = the device itself, command 0001 = get device info, 1 packet, index 0,
//            payload = the 2-byte feature id
//   reply   (input 86):   [86][00 DD][01 00][01][00][len lo][len hi][status lo][status hi]
//                         [feature lo][feature hi][size lo][size hi][value...]
//            status bit 15 set = error
// Battery = feature 000D, one byte: bit 7 charging, bits 0..6 percent.
// Read from JBL QuantumENGINE 2.9.4 (HIDV3Device / PowerFeature.Battery.HIDV3Left) and checked
// against a Quantum 650 Wireless on its 2.4 GHz dongle; the other models use the same code path there.
#include "drivers.h"

#include <algorithm>
#include <cwctype>

namespace {

constexpr USHORT kVid = 0x0ECB;
constexpr USHORT kBatteryFeature = 0x000D;

struct Model { USHORT pid; const wchar_t* name; bool dongle; };
constexpr Model kModels[] = {
    { 0x2125, L"JBL Quantum 650 Wireless", true },  { 0x2126, L"JBL Quantum 650 Wireless", false },
    { 0x213B, L"JBL Quantum 650X Wireless", true }, { 0x213D, L"JBL Quantum 650X Wireless", false },
    { 0x2127, L"JBL Quantum 950 Wireless", true },  { 0x2128, L"JBL Quantum 950 Wireless", false },
    { 0x213E, L"JBL Quantum 950X Wireless", true }, { 0x2140, L"JBL Quantum 950X Wireless", false },
    { 0x218D, L"JBL Quantum 520 Wireless", true },  { 0x218E, L"JBL Quantum 520 Wireless", false },
    { 0x21A7, L"JBL Quantum 520X Wireless", true }, { 0x21A9, L"JBL Quantum 520X Wireless", false },
    { 0x219A, L"JBL Quantum 850 Wireless", true },  { 0x219B, L"JBL Quantum 850 Wireless", false },
};

// Stable key of the physical device a collection belongs to: strips interface/collection numbers
// from a standard HID path so several collections of one headset group together while two
// identical dongles stay apart. Paths of another shape are used verbatim.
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

// Groups the matching collections by physical device while keeping first-seen order.
std::vector<std::vector<const HidColl*>> DeviceGroups(const std::vector<const HidColl*>& colls) {
    struct Group { std::wstring key; std::vector<const HidColl*> colls; };
    std::vector<Group> groups;
    for (const HidColl* c : colls) {
        std::wstring key = PhysicalDeviceKey(*c);
        auto it = std::find_if(groups.begin(), groups.end(), [&](const Group& g) { return g.key == key; });
        if (it == groups.end()) groups.push_back({ key, { c } });
        else it->colls.push_back(c);
    }
    std::vector<std::vector<const HidColl*>> out;
    for (const Group& g : groups) out.push_back(g.colls);
    return out;
}

std::wstring DeviceInstance(USHORT pid, const HidColl& c) {
    return Hex4(kVid) + L":" + Hex4(pid) + L":" + PhysicalDeviceKey(c);
}

// With the headset switched off the dongle does not answer at all, so a timeout means "not there".
bool GetBattery(HidDev& d, BYTE& info) {
    d.Flush();
    if (!d.SetFeature({ 0x88, 0x00, 0xDD, 0x01, 0x00, 0x01, 0x00, 0x02, 0x00, (BYTE)kBatteryFeature,
                        (BYTE)(kBatteryFeature >> 8) }))
        return false;
    ULONGLONG end = GetTickCount64() + 800;
    std::vector<BYTE> r;
    while ((LONGLONG)end - (LONGLONG)GetTickCount64() > 0) {
        int left = (int)((LONGLONG)end - (LONGLONG)GetTickCount64());
        if (d.Read(r, left) < 16) return false;
        // Only the reply to "get device info" sent to the device itself.
        if (r[0] != 0x86 || r[1] != 0x00 || r[2] != 0xDD || r[3] != 0x01 || r[4] != 0x00 || r[5] != 0x01) continue;
        if (r[10] & 0x80) return false;  // error status (bit 15)
        if (r[11] != (BYTE)kBatteryFeature || r[12] != (BYTE)(kBatteryFeature >> 8)) continue;
        if (r[13] == 0 && r[14] == 0) continue;  // empty feature value
        info = r[15];
        return (info & 0x7F) <= 100;
    }
    return false;
}

void PollQuantum350(PollContext& ctx) {
    constexpr USHORT pid = 0x206B;
    if (ctx.IsClaimed(kVid, pid)) return;
    bool any = false;
    // Each receiver exposes its own gamepad collection, so every physical device is an instance.
    for (const auto& group : DeviceGroups(ctx.Find(kVid, pid, [](const HidColl& c) {
             return c.iface == 3 && c.page() == 1 && c.usage() == 0 && c.featLen() >= 2;
         }))) {
        std::wstring instance = DeviceInstance(pid, *group[0]);
        if (ctx.IsInstanceClaimed(instance)) continue;
        for (const HidColl* c : group) {
            HidDev d;
            BYTE linked = 0, percent = 0;
            if (!d.OpenReadOnly(*c) || !d.GetFeatureByte(0x68, linked) || linked != 1 ||
                !d.GetFeatureByte(0x49, percent) || percent > 100) continue;
            DeviceObservation o;
            o.identity.source = DeviceSource::Builtin;
            o.identity.vid = kVid;
            o.identity.pid = pid;
            o.identity.instance = instance;
            o.identity.legacyKey = L"jbl:" + Hex4(pid);
            o.name = L"JBL Quantum 350 Wireless";
            o.kind = DeviceKind::Headset;
            o.via = L"2.4 GHz receiver";
            o.percent = percent;
            ctx.Add(o, instance);
            any = true;
            break;
        }
    }
    if (any) ctx.Claim(kVid, pid);
}

}  // namespace

void PollJbl(PollContext& ctx) {
    PollQuantum350(ctx);
    for (const Model& m : kModels) {
        if (ctx.IsClaimed(kVid, m.pid)) continue;
        bool any = false;
        // One FF12 vendor collection per headset: two identical dongles are two instances.
        for (const auto& group : DeviceGroups(ctx.Find(kVid, m.pid, [](const HidColl& c) {
                 return c.page() == 0xFF12 && c.featLen() >= 11 && c.inLen() >= 16;
             }))) {
            std::wstring instance = DeviceInstance(m.pid, *group[0]);
            if (ctx.IsInstanceClaimed(instance)) continue;
            for (const HidColl* c : group) {
                HidDev d;
                if (!d.Open(*c)) continue;
                BYTE info = 0;
                if (!GetBattery(d, info)) continue;
                DeviceObservation o;
                o.identity.source = DeviceSource::Builtin;
                o.identity.vid = kVid;
                o.identity.pid = m.pid;
                o.identity.instance = instance;
                o.identity.legacyKey = L"jbl:" + Hex4(m.pid);
                o.name = m.name;
                o.kind = DeviceKind::Headset;
                o.via = m.dongle ? L"2.4 GHz receiver" : L"USB cable";
                o.percent = info & 0x7F;
                o.charging = (info & 0x80) != 0;
                ctx.Add(o, instance);
                any = true;
                break;
            }
        }
        if (any) ctx.Claim(kVid, m.pid);
    }
}
