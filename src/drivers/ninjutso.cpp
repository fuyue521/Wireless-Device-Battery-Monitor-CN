// Ninjutso mice:
//  * Sora V2, on its 1K receiver (1915:AE1C) or the USB cable (1915:AE11): NinjaForce bundled
//    out/renderer/assets/createSoraV2-DL6g5ddD.js, createSorav2.readState(). Feature report 05,
//    command 15: [9] battery (0 means 100%), [10] charging, [12] online. Indices include the report ID,
//    as in WebHID's returned DataView. On the cable the same query answers with [12] = 0 (tested on a
//    Sora V2), so the mouse counts as connected there, as with the Sprime PM1 (see sprime.cpp).
//    The "0 means 100%" rule is applied on the cable too; a full battery on the cable has not been captured yet.
//  * Ten / Ten Air (093A:EB01 receiver, 093A:E020 USB cable): NinjaForce (https://www.ninjaforce.co/)
//    and https://github.com/DrStopor/ninjutso-battery-tray. Feature report 06 (16 bytes) on
//    FF01:0001; commands 0x13 (online), 0x12 (battery %), 0x11 (charging), value at byte 8.
//    Verified on Ninjutso Ten Air (093A:EB01 and 093A:E020).
#include "drivers.h"

#include <algorithm>
#include <cwctype>

namespace {

bool QueryTen(HidDev& d, BYTE cmd, BYTE& value) {
    std::vector<BYTE> q(16, 0), r;
    q[0] = 0x06;
    q[1] = cmd;
    q[4] = 1;
    if (!d.SetFeature(q)) return false;
    for (int attempt = 0; attempt < 3; ++attempt) {
        Sleep(30);
        if (d.GetFeature(0x06, r) && r.size() == 16 && r[0] == 0x06 && r[1] == cmd) {
            value = r[8];
            return true;
        }
    }
    return false;
}

// Stable key of the physical mouse a collection belongs to: strips interface/collection numbers
// from a standard HID path so several collections of one device group together while two
// identical devices stay apart. Paths of another shape are used verbatim.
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

struct DeviceGroup {
    std::wstring key;
    std::vector<const HidColl*> colls;
};

std::vector<DeviceGroup> GroupCollections(const std::vector<const HidColl*>& colls) {
    std::vector<DeviceGroup> groups;
    for (const HidColl* c : colls) {
        std::wstring key = PhysicalDeviceKey(*c);
        auto it = std::find_if(groups.begin(), groups.end(), [&](const DeviceGroup& g) { return g.key == key; });
        if (it == groups.end()) groups.push_back({ key, { c } });
        else it->colls.push_back(c);
    }
    return groups;
}

void PollTen(PollContext& ctx) {
    for (auto [vid, pid] : ctx.Products(0x093A)) {
        if (pid != 0xEB01 && pid != 0xE020) continue;
        bool any = false;
        for (const DeviceGroup& group : GroupCollections(ctx.Find(vid, pid, [](const HidColl& c) {
                 return c.page() == 0xFF01 && c.usage() == 1 && c.featLen() == 16;
             }))) {
            std::wstring instance = Hex4(vid) + L":" + Hex4(pid) + L":" + group.key;
            if (ctx.IsInstanceClaimed(instance)) continue;
            for (const HidColl* c : group.colls) {
                HidDev d;
                if (!d.OpenFeatureOnly(*c)) continue;
                BYTE online = 0, percent = 0, charging = 0;
                if (!QueryTen(d, 0x13, online) || online != 1 || !QueryTen(d, 0x12, percent) || percent > 100 ||
                    !QueryTen(d, 0x11, charging))
                    continue;
                DeviceObservation o;
                o.identity.source = DeviceSource::Builtin;
                o.identity.vid = vid;
                o.identity.pid = pid;
                o.identity.instance = instance;
                o.identity.legacyKey = L"ninjutso-ten:" + Hex4(pid);
                o.name = HidProduct(*c);
                if (o.name.empty()) o.name = L"Ninjutso Ten / Ten Air";
                o.kind = DeviceKind::Mouse;
                o.via = pid == 0xE020 ? L"USB cable" : L"2.4 GHz receiver";
                o.percent = percent;
                o.charging = charging != 0;
                ctx.Add(o, instance);
                any = true;
                break;
            }
        }
        if (any) ctx.Claim(vid, pid);
    }
}

}  // namespace

void PollNinjutso(PollContext& ctx) {
    constexpr USHORT vid = 0x1915, receiverPid = 0xAE1C, cablePid = 0xAE11;
    for (USHORT pid : { receiverPid, cablePid }) {
        if (ctx.IsClaimed(vid, pid)) continue;
        bool cable = pid == cablePid;
        bool any = false;
        // Each receiver/cable is a separate physical device: report every instance of the model.
        for (const DeviceGroup& group : GroupCollections(ctx.Find(vid, pid, [](const HidColl& c) {
                 return c.page() == 0xFFA0 && c.usage() == 1 && c.featLen() >= 32;
             }))) {
            std::wstring instance = Hex4(vid) + L":" + Hex4(pid) + L":" + group.key;
            if (ctx.IsInstanceClaimed(instance)) continue;
            for (const HidColl* c : group.colls) {
                HidDev d;
                if (!d.OpenFeatureOnly(*c)) continue;
                std::vector<BYTE> req(32, 0);
                req[0] = 0x05;
                req[1] = 0x15;
                req[4] = 1;
                bool answered = false, connected = false, charging = false;
                int percent = -1;
                for (int attempt = 0; attempt < 4; ++attempt) {
                    if (attempt) Sleep(90);
                    if (!d.SetFeature(req)) break;
                    Sleep(15);
                    std::vector<BYTE> r;
                    if (!d.GetFeature(0x05, r) || r.size() < 13 || r[0] != 0x05 || r[1] != 0x15 || r[9] > 100) continue;
                    answered = true;
                    connected = cable || r[12] != 0;
                    percent = connected ? (r[9] == 0 ? 100 : r[9]) : -1;
                    charging = connected && r[10] != 0;
                    if (connected) break;
                }
                if (!answered) continue;
                DeviceObservation o;
                o.identity.source = DeviceSource::Builtin;
                o.identity.vid = vid;
                o.identity.pid = pid;
                o.identity.instance = instance;
                o.identity.legacyKey = L"ninjutso:" + Hex4(vid) + L":" + Hex4(pid);
                o.name = L"Ninjutso Sora V2";
                o.kind = DeviceKind::Mouse;
                o.via = cable ? L"USB cable" : L"2.4 GHz receiver";
                o.connected = connected;
                o.percent = percent;
                o.charging = charging;
                ctx.Add(o, instance);
                any = true;
                break;
            }
        }
        if (any) ctx.Claim(vid, pid);
    }
    PollTen(ctx);
}
