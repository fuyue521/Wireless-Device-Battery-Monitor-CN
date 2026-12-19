// Endgame Gear 4K wireless mice (OP1w 4k v1/v2, XM2w 4k v1/v2) on the shared 4K dongle 3367:1970.
// Protocol from github.com/johanneszab/vole (re/PROTOCOL.md, verified on OP1w 4k v1 and v2 with
// dongle FW 1.01) and github.com/Janlhin/Endgame_Gear_Web_Configurator (src/session.ts, transport.ts):
//   Config channel = vendor collection FF01:0002, feature report A1 (64 bytes, no checksum):
//     [A1][cmd][target][payload len][00 ...], payload from byte 16.
//   SET_FEATURE the request, wait ~150 ms, GET_FEATURE report A1. Reply byte 1 is the status:
//     01 ok, 03 busy (read again), 08 / 11 mouse asleep or out of range.
//   B4 (battery):    reply[16] = percent. No charging flag is decoded for this family.
//   0E (mouse info): reply[16..17] = 67 33 (VID), reply[18..19] = mouse PID, little endian.
//   0F (probe):      after a failed command the dongle stays silent until a 0F gets through, so we
//                    send it only on failure (sending it every poll keeps the mouse from sleeping).
// Only these read commands are used; the write / reset / re-pair commands are never sent.
// The older XM2we / OP1we "WE" family uses a different 17-byte protocol and is not handled here.
// Each 4K dongle is a separate HID device, so several dongles of this model are polled and reported
// on their own; the mouse paired to a dongle is still the single device behind that dongle.
#include "drivers.h"

#include <cwctype>
#include <map>
#include <string>

namespace {

const USHORT kVid = 0x3367;
const USHORT kDongle4K = 0x1970;

const wchar_t* MouseName(USHORT pid) {
    switch (pid) {
        case 0x1972: return L"Endgame Gear OP1w 4k";
        case 0x1984: return L"Endgame Gear OP1w 4k v2";
        case 0x1968: return L"Endgame Gear XM2w 4k";
        case 0x1982: return L"Endgame Gear XM2w 4k v2";
        default: return nullptr;
    }
}

// Identifies the dongle a HID collection belongs to. A Windows path looks like
//   \\?\hid#vid_3367&pid_1970&mi_01&col01#7&2a2b3c4d&0&0000#{guid}
// and the collections of one interface differ only in "&colNN" and the last "&NNNN" of the
// instance part. Paths of another shape (e.g. /dev/hidrawN on Linux) already name one device.
std::wstring DeviceKey(const std::wstring& path) {
    std::wstring p = path;
    for (auto& ch : p) ch = (wchar_t)towlower(ch);
    size_t a = p.find(L'#');
    size_t b = a == std::wstring::npos ? a : p.find(L'#', a + 1);
    size_t e = b == std::wstring::npos ? b : p.find(L'#', b + 1);
    if (e == std::wstring::npos) return p;
    std::wstring hw = p.substr(a + 1, b - a - 1), inst = p.substr(b + 1, e - b - 1);
    size_t col = hw.find(L"&col");
    if (col != std::wstring::npos) hw.erase(col, 6);
    size_t amp = inst.rfind(L'&');
    if (amp != std::wstring::npos) inst.erase(amp);
    return hw + L"#" + inst;
}

std::vector<std::vector<const HidColl*>> GroupByDevice(const std::vector<const HidColl*>& colls,
                                                       std::vector<std::wstring>& order) {
    std::vector<std::vector<const HidColl*>> groups;
    for (const HidColl* c : colls) {
        const std::wstring key = DeviceKey(c->path);
        size_t i = 0;
        while (i < order.size() && order[i] != key) i++;
        if (i == order.size()) {
            order.push_back(key);
            groups.push_back({});
        }
        groups[i].push_back(c);
    }
    return groups;
}

// Sends one command and returns the reply (out[0] = A1). Returns the status byte, or -1 on I/O error.
int Command(HidDev& d, BYTE cmd, BYTE target, std::vector<BYTE>& r) {
    std::vector<BYTE> req(64, 0);
    req[0] = 0xA1;
    req[1] = cmd;
    req[2] = target;
    if (!d.SetFeature(req)) return -1;
    for (int attempt = 0; attempt < 3; ++attempt) {
        Sleep(150 + attempt * 100);
        if (!d.GetFeature(0xA1, r) || r.size() < 20 || r[0] != 0xA1) return -1;
        if (r[1] != 0x03) return r[1];  // 03 = busy, read again
    }
    return 0x03;
}

}  // namespace

void PollEndgame(PollContext& ctx) {
    static std::map<std::wstring, const wchar_t*> lastName;  // by dongle instance: the mouse only identifies itself while awake
    auto colls = ctx.Find(kVid, kDongle4K, [](const HidColl& c) { return c.page() == 0xFF01 && c.usage() == 0x0002 && c.featLen() >= 64; });
    std::vector<std::wstring> order;
    auto groups = GroupByDevice(colls, order);
    bool emitted = false;
    for (size_t g = 0; g < groups.size(); g++) {
        const std::wstring& instance = order[g];
        if (!instance.empty() && ctx.IsInstanceClaimed(instance)) continue;
        bool got = false, awake = false, asleep = false;
        int percent = -1;
        for (const HidColl* c : groups[g]) {
            HidDev d;
            if (!d.OpenFeatureOnly(*c)) continue;
            std::vector<BYTE> r;
            int st = Command(d, 0xB4, 0x00, r);
            if (st != 0x01 && st != 0x08 && st != 0x11) {
                // Unexpected status or no answer: probe the dongle and the mouse once, then retry.
                std::vector<BYTE> p;
                Command(d, 0x0F, 0x01, p);
                Command(d, 0x0F, 0x0F, p);
                st = Command(d, 0xB4, 0x00, r);
            }
            awake = st == 0x01 && r[16] <= 100;
            asleep = st == 0x08 || st == 0x11;
            if (!awake && !asleep) continue;
            if (awake) {
                percent = r[16];
                std::vector<BYTE> info;
                if (Command(d, 0x0E, 0x00, info) == 0x01 && info[16] == 0x67 && info[17] == 0x33) {
                    const wchar_t* n = MouseName((USHORT)(info[18] | (info[19] << 8)));
                    if (n) lastName[instance] = n;
                }
            }
            got = true;
            break;
        }
        if (!got) continue;

        DeviceObservation o;
        o.identity.source = DeviceSource::Builtin;
        o.identity.vid = kVid;
        o.identity.pid = kDongle4K;
        o.identity.instance = instance;
        o.identity.legacyKey = L"endgame:" + Hex4(kDongle4K);
        auto it = lastName.find(instance);
        o.name = it != lastName.end() ? it->second : L"Endgame Gear 4k wireless mouse";
        o.kind = DeviceKind::Mouse;
        o.via = L"2.4 GHz receiver";
        o.asleep = asleep;  // 08 / 11: the mouse sleeps or is off; shown dimmed with the last known value
        if (awake) o.percent = percent;
        ctx.Add(o, instance);
        emitted = true;
    }
    if (emitted) ctx.Claim(kVid, kDongle4K);  // keep legacy fallbacks from probing the dongle again
}
