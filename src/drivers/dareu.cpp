// DAREU EM901X receiver (260D:1074) and USB cable (260D:1090), verified on hardware.
// Battery query from the official EM901X AIM-WL driver v1.0 (GetPower / SendCommand); protocol analysis:
// github.com/wushuai0802/myfinder-device-battery/blob/main/engine/upstream-protocols.md
// Unlike the Kysona transport, Feature 08 is sent on FF02:0002 and Input 09 arrives on
// the sibling FF01:0000 collection. Only command 04 is needed; no initialization/settings.
// Reply: [09][04][status=0]...[6=percent][7=charging]. No reply checksum rule is established.
#include "drivers.h"

#include <cwctype>

namespace {

// Identifies the receiver/mouse a HID collection belongs to, so two devices with the same product
// id are paired and polled separately. A Windows path looks like
//   \\?\hid#vid_260d&pid_1074&mi_01&col01#7&2a2b3c4d&0&0000#{guid}
// and the two collections of one receiver differ only in "&colNN" and the last "&NNNN" of the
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

struct Pair {
    const HidColl* input = nullptr;
    const HidColl* feature = nullptr;
    int inputs = 0;
    int features = 0;
};

}  // namespace

void PollDareu(PollContext& ctx) {
    const USHORT vid = 0x260D;
    // Prefer a valid cable reading over potentially cached receiver telemetry. A second receiver or
    // cable of the same model is still reported: every physical device is paired and claimed on its
    // own instead of stopping after the first answer.
    bool emittedCable = false;
    for (USHORT pid : { USHORT(0x1090), USHORT(0x1074) }) {
        if (pid == 0x1074 && emittedCable) break;
        auto inputs = ctx.Find(vid, pid, [](const HidColl& c) {
            return c.iface == 1 && c.page() == 0xFF01 && c.usage() == 0 && c.inLen() == 17;
        });
        auto features = ctx.Find(vid, pid, [](const HidColl& c) {
            return c.iface == 1 && c.page() == 0xFF02 && c.usage() == 2 && c.featLen() == 17;
        });
        // Pair the input and feature collections of each physical device by its path. An input is
        // never paired with the feature collection of another receiver that shares the product id;
        // a device whose collections are duplicated is skipped rather than guessed.
        std::vector<std::wstring> order;
        std::vector<Pair> pairs;
        auto at = [&](const std::wstring& key) {
            for (size_t i = 0; i < order.size(); i++)
                if (order[i] == key) return i;
            order.push_back(key);
            pairs.push_back(Pair{});
            return order.size() - 1;
        };
        for (const HidColl* c : inputs) {
            Pair& p = pairs[at(DeviceKey(c->path))];
            p.inputs++;
            p.input = c;
        }
        for (const HidColl* c : features) {
            Pair& p = pairs[at(DeviceKey(c->path))];
            p.features++;
            p.feature = c;
        }
        bool emitted = false;
        for (size_t i = 0; i < pairs.size(); i++) {
            const Pair& p = pairs[i];
            if (p.inputs != 1 || p.features != 1) continue;
            const std::wstring& instance = order[i];
            if (!instance.empty() && ctx.IsInstanceClaimed(instance)) continue;

            HidDev input, feature;
            if (!input.Open(*p.input) || !feature.OpenFeatureOnly(*p.feature)) continue;
            std::vector<BYTE> req(17, 0), r;
            req[0] = 0x08;
            req[1] = 0x04;
            req[16] = 0x49;  // 0x55 minus the sum of bytes 0..15
            input.Flush();
            if (!feature.SetFeature(req)) continue;
            ULONGLONG end = GetTickCount64() + 1000;
            for (int reports = 0; reports < 32; reports++) {
                int left = (int)((LONGLONG)end - (LONGLONG)GetTickCount64());
                if (left <= 0 || input.Read(r, left) < 0) break;
                if (r.size() != 17 || r[0] != 0x09 || r[1] != 0x04 || r[2] != 0 || r[6] > 100) continue;
                DeviceObservation o;
                o.identity.source = DeviceSource::Builtin;
                o.identity.vid = vid;
                o.identity.pid = pid;
                o.identity.instance = instance;
                o.identity.legacyKey = L"dareu:" + Hex4(vid) + L":" + Hex4(pid);
                o.name = L"DAREU EM901X";
                o.kind = DeviceKind::Mouse;
                o.via = pid == 0x1090 ? L"USB cable" : L"2.4 GHz receiver";
                o.percent = r[6];
                o.charging = r[7] != 0;
                ctx.Add(o, instance);
                emitted = true;
                if (pid == 0x1090) emittedCable = true;
                break;
            }
        }
        if (emitted) ctx.Claim(vid, pid);  // keep legacy fallbacks from probing this product again
    }
}
