// Keychron wireless mice (VID 3434, e.g. M4), from Keychron's own web Launcher (launcher.keychron.com).
// 64-byte output report without report id: [01][00][81][01][0...][checksum], checksum (byte 63)
// = 0xA1 - sum(bytes 0..62). The reply [01][..][..][01][state][rate][vid lo][vid hi][pid lo][pid hi]
// [charging][battery %]... carries the mouse's own vendor id, which is checked so that only a
// genuine reply is accepted. Keychron keyboards do not report their battery this way (only over
// Bluetooth, which the Bluetooth fallback already covers).
// The 8K mice (M5 8K, G6 HE 8K ... on the TurboLink 8K receiver, Launcher protocol "8k_nordic") use
// the same request, but on the receiver bit 6 of the first byte is set (41 00 81 01 ...). Their reply
// [41][..][..][01][..][max rate][..]..[state][battery %][profile] has no vendor id; state 1 =
// charging, 3 is treated as 0.
// The 4K mice (M4 4K, M3 4K, M3 mini 4K, M6 4K ... on the Keychron 4K Link receiver, e.g. 3434:D038)
// use the Launcher protocol "4k" on the FF0A:0001 collection. The Launcher tells it apart from
// "8k_nordic" by the reply to 01 00 81 01: bytes 6/7 are 34 34 or 2D 36 on 8k_nordic, anything else
// means "4k". The battery request is the same 41 00 81 01 (bit 6 = ask the mouse over the receiver),
// but the reply is [41][..][..][01][..][state][battery %][profile]..[max rate]; state != 0 is shown
// as charging. 40 00 81 00 returns the paired mouse's product id at bytes 4/5, used for its name.
// The Nape Pro trackball (ZMK firmware) on the Link-KM receiver (3434:D026) uses neither: it is read
// through the receiver's VIA-style raw HID collection FF60:0061 (unnumbered 32-byte reports). B2 asks
// the receiver for its three slots (at bytes 2/7/12: vid BE16, pid BE16, status, 1 = connected) and
// A7 31 is tunnelled to the trackball; the reply A7 31 [battery %][charging] echoes the request.
// Sources: github.com/nvalis/nape_pro (docs/protocol-reference.md, src/nape_cli/receiver.py, checked
// on a real D026), github.com/gtun/KeychronNapeBatteryWidget (src/nape_battery.py) and
// github.com/ky0209/NapeBar. The same request works on the Nape Pro's own USB cable PID (3434:0440).
#include "drivers.h"

#include <algorithm>
#include <cwctype>

namespace {

void SetChecksum(std::vector<BYTE>& payload) {  // payload = 64 bytes without the report id
    unsigned sum = 0;
    for (int i = 0; i < 63; i++) sum += payload[i];
    payload[63] = (BYTE)(0xA1 - sum);
}

std::wstring CleanName(std::wstring n) {
    if (n.empty() || n.find(L"Link") != std::wstring::npos || n.find(L"Receiver") != std::wstring::npos) return L"Keychron mouse";
    return n;
}

}  // namespace

namespace {

constexpr USHORT kKeychronVid = 0x3434;

// Stable key of the physical device a collection belongs to: strips interface/collection numbers
// from a standard HID path so several collections of one receiver/mouse group together while two
// identical receivers stay apart. Paths of another shape are used verbatim.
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

std::wstring DeviceInstance(USHORT vid, USHORT pid, const std::wstring& key) {
    return Hex4(vid) + L":" + Hex4(pid) + L":" + key;
}

// Sends [cmd][00][81][sub] and waits up to 600 ms for a reply starting with cmd whose byte 3 is sub.
bool Query(HidDev& d, BYTE cmd, std::vector<BYTE>& r, BYTE sub = 0x01) {
    std::vector<BYTE> payload(64, 0);
    payload[0] = cmd;
    payload[2] = 0x81;
    payload[3] = sub;
    SetChecksum(payload);
    std::vector<BYTE> req(1, 0x00);  // report id 0 (unnumbered)
    req.insert(req.end(), payload.begin(), payload.end());
    d.Flush();
    if (!d.Write(req)) return false;
    ULONGLONG end = GetTickCount64() + 600;
    while ((LONGLONG)end - (LONGLONG)GetTickCount64() > 0) {
        int left = (int)((LONGLONG)end - (LONGLONG)GetTickCount64());
        if (d.Read(r, left) < 13) return false;
        if (r[0] == cmd && r[3] == sub) return true;
    }
    return false;
}

constexpr USHORT kLinkKm = 0xD026;     // Keychron Link-KM 2.4 GHz receiver
constexpr USHORT kNapeUsb = 0x0440;    // Nape Pro on its USB cable
constexpr USHORT kNapeInSlot = 0x4004; // product id the Link-KM reports for a paired Nape Pro

// Raw HID (FF60:61) request: report id 0 + 32 bytes. Waits up to 600 ms for a reply that starts with
// the request bytes; the channel also carries unsolicited notifications, which are skipped.
bool RawQuery(HidDev& d, std::initializer_list<BYTE> cmd, std::vector<BYTE>& r) {
    std::vector<BYTE> req(1, 0x00);
    req.insert(req.end(), cmd.begin(), cmd.end());
    req.resize(33, 0);
    d.Flush();
    if (!d.Write(req)) return false;
    ULONGLONG end = GetTickCount64() + 600;
    while ((LONGLONG)end - (LONGLONG)GetTickCount64() > 0) {
        int left = (int)((LONGLONG)end - (LONGLONG)GetTickCount64());
        int n = d.Read(r, left);
        if (n < 0) return false;
        if (n < (int)cmd.size() + 2) continue;
        bool match = true;
        size_t i = 0;
        for (BYTE b : cmd) match = match && r[i++] == b;
        if (match) return true;
    }
    return false;
}

// Nape Pro trackball, on the Link-KM receiver or on its USB cable.
void PollNape(PollContext& ctx) {
    auto predicate = [](const HidColl& c) { return c.page() == 0xFF60 && c.usage() == 0x61 && c.outLen() == 33; };
    // A receiver lists the trackball in a slot; the cable is only used when no receiver reported it,
    // so the cable and receiver links of one Nape stay a single row (old "keychron:nape" key).
    bool anyDongle = false;
    for (const DeviceGroup& group : GroupCollections(ctx.Find(kKeychronVid, kLinkKm, predicate))) {
        std::wstring instance = DeviceInstance(kKeychronVid, kLinkKm, group.key);
        if (ctx.IsInstanceClaimed(instance)) continue;
        for (const HidColl* c : group.colls) {
            HidDev d;
            if (!d.Open(*c)) continue;
            std::vector<BYTE> r;
            // Only ask when a Nape Pro sits in a receiver slot and is connected.
            if (!RawQuery(d, {0xB2}, r) || r.size() < 17) continue;
            bool connected = false;
            for (int off : {2, 7, 12})
                if (((r[off + 2] << 8) | r[off + 3]) == kNapeInSlot) connected = r[off + 4] == 1;
            if (!connected) continue;
            if (!RawQuery(d, {0xA7, 0x31}, r) || r[2] > 100) continue;
            DeviceObservation o;
            o.identity.source = DeviceSource::Builtin;
            o.identity.vid = kKeychronVid;
            o.identity.pid = kLinkKm;
            o.identity.instance = instance;
            o.identity.legacyKey = L"keychron:nape";
            o.name = L"Keychron Nape Pro";
            o.kind = DeviceKind::Mouse;
            o.via = L"2.4 GHz receiver";
            o.percent = r[2];
            o.charging = r[3] != 0;
            ctx.Add(o, instance);
            anyDongle = true;
            break;
        }
    }
    if (anyDongle) {
        ctx.Claim(kKeychronVid, kLinkKm);
        return;
    }
    bool anyCable = false;
    for (const DeviceGroup& group : GroupCollections(ctx.Find(kKeychronVid, kNapeUsb, predicate))) {
        std::wstring instance = DeviceInstance(kKeychronVid, kNapeUsb, group.key);
        if (ctx.IsInstanceClaimed(instance)) continue;
        for (const HidColl* c : group.colls) {
            HidDev d;
            if (!d.Open(*c)) continue;
            std::vector<BYTE> r;
            if (!RawQuery(d, {0xA7, 0x31}, r) || r[2] > 100) continue;
            DeviceObservation o;
            o.identity.source = DeviceSource::Builtin;
            o.identity.vid = kKeychronVid;
            o.identity.pid = kNapeUsb;
            o.identity.instance = instance;
            o.identity.legacyKey = L"keychron:nape";
            o.name = L"Keychron Nape Pro";
            o.kind = DeviceKind::Mouse;
            o.via = L"USB cable";
            o.percent = r[2];
            o.charging = r[3] != 0;
            ctx.Add(o, instance);
            anyCable = true;
            break;
        }
    }
    if (anyCable) ctx.Claim(kKeychronVid, kNapeUsb);
}

// Product ids the 4K Link reports for its paired mouse (Launcher's productFirmware table).
const wchar_t* Name4k(USHORT productId) {
    switch (productId) {
        case 0x0620: return L"Keychron M3 mini 4K";
        case 0x0621: return L"Keychron M4 4K";
        case 0x0622: return L"Keychron M3 mini 4K";
        case 0x0624: return L"Keychron M6 4K";
        case 0x07A0: return L"Keychron M3 4K";
    }
    return nullptr;
}

// Older Keychron mice (M1, M2, M3, M3 mini, M6, M7 ...) on the 1K 2.4 GHz receiver (3434:D030
// Type-A, D031 Type-C), as read by the "Keychron" desktop app (DeviceDriver.exe). The receiver
// exposes a vendor collection on usage page 0x8C (MI_01) with a 1001-byte feature report 0x51.
// SetFeature [51][cmd] queues a command, GetFeature 51 returns the reply [51][cmd][01 = ok]...
// Command 06 (device status) answers [51][06][01][00][vid lo][vid hi][pid lo][pid hi][..][..][..]
// [battery %][charging: 01]; the vid/pid are the mouse's own (e.g. 3434:D033 for an M3).
// Read-only; checked on a real M3 on the D030 receiver.
constexpr USHORT kLegacyA = 0xD030;    // 1K receiver, Type-A
constexpr USHORT kLegacyC = 0xD031;    // 1K receiver, Type-C
constexpr BYTE kLegacyReport = 0x51;
constexpr BYTE kLegacyStatus = 0x06;

std::wstring LegacyName(USHORT pid) {
    switch (pid) {
        case 0xD032: case 0xD033: return L"Keychron M3";
        case 0xD035: return L"Keychron M1";
        case 0xD036: case 0xD03E: return L"Keychron M3 mini";
        case 0xD03B: return L"Keychron M2";
        case 0xD03D: return L"Keychron M2 mini";
        case 0xD03F: return L"Keychron M6";
        case 0xD044: return L"Keychron M7";
        default: return L"Keychron mouse";
    }
}

void PollLegacy(PollContext& ctx) {
    for (USHORT rpid : {kLegacyA, kLegacyC}) {
        bool any = false;
        // Each 1K receiver is a separate physical device; two identical receivers are two instances.
        for (const DeviceGroup& group : GroupCollections(ctx.Find(kKeychronVid, rpid, [](const HidColl& c) {
                 return c.page() == 0x8C && c.featLen() >= 16;
             }))) {
            std::wstring instance = DeviceInstance(kKeychronVid, rpid, group.key);
            if (ctx.IsInstanceClaimed(instance)) continue;
            for (const HidColl* c : group.colls) {
                HidDev d;
                if (!d.Open(*c) && !d.OpenFeatureOnly(*c)) continue;
                if (!d.SetFeature({kLegacyReport, kLegacyStatus})) continue;
                std::vector<BYTE> r;
                bool got = false;
                for (int i = 0; i < 5 && !got; i++) {  // the reply is usually there at once; give the mouse up to ~200 ms
                    Sleep(40);
                    got = d.GetFeature(kLegacyReport, r) && r.size() >= 13 && r[0] == kLegacyReport && r[1] == kLegacyStatus;
                }
                if (!got || r[2] != 0x01 || (USHORT)(r[4] | (r[5] << 8)) != kKeychronVid || r[11] > 100) continue;
                USHORT mpid = (USHORT)(r[6] | (r[7] << 8));
                DeviceObservation o;
                o.identity.source = DeviceSource::Builtin;
                o.identity.vid = kKeychronVid;
                o.identity.pid = rpid;
                o.identity.instance = instance;
                o.identity.legacyKey = L"keychron:" + Hex4(mpid);
                o.name = LegacyName(mpid);
                o.kind = DeviceKind::Mouse;
                o.via = L"2.4 GHz receiver";
                o.percent = r[11];
                o.charging = r[12] == 0x01;
                ctx.Add(o, instance);
                any = true;
                break;
            }
        }
        if (any) ctx.Claim(kKeychronVid, rpid);
    }
}

}  // namespace

void PollKeychron(PollContext& ctx) {
    PollNape(ctx);
    PollLegacy(ctx);
    for (auto [vid, pid] : ctx.Products(kKeychronVid)) {
        bool any = false;
        // Each receiver or cable is its own physical device; group its vendor collections and
        // report every instance, so a second receiver of the same model is not skipped.
        for (const DeviceGroup& group : GroupCollections(ctx.Find(vid, pid, [](const HidColl& c) {
                 return c.page() >= 0xFF00 && c.outLen() == 65 && c.inLen() == 65;
             }))) {
            std::wstring instance = DeviceInstance(vid, pid, group.key);
            if (ctx.IsInstanceClaimed(instance)) continue;
            for (const HidColl* c : group.colls) {
                HidDev d;
                if (!d.Open(*c)) continue;
                std::vector<BYTE> r, r1;
                int percent = -1;
                bool charging = false, wireless = true;
                bool got1 = Query(d, 0x01, r1);
                USHORT tag = got1 ? (USHORT)(r1[6] | (r1[7] << 8)) : 0;
                if (got1 && c->page() == 0xFF0A && c->usage() == 0x01 && tag != 0x3434 && tag != 0x362D) {
                    // 4K mouse on the 4K Link receiver (Launcher protocol "4k"); the 8K layout does not apply.
                    if (!Query(d, 0x41, r) || r[6] < 1 || r[6] > 100) continue;
                    DeviceObservation o;
                    o.identity.source = DeviceSource::Builtin;
                    o.identity.vid = vid;
                    o.identity.pid = pid;
                    o.identity.instance = instance;
                    o.identity.legacyKey = L"keychron:" + Hex4(pid);
                    o.name = CleanName(HidProduct(*c));
                    std::vector<BYTE> st;
                    if (Query(d, 0x40, st, 0x00)) {
                        const wchar_t* n = Name4k((USHORT)(st[4] | (st[5] << 8)));
                        if (n) o.name = n;
                    }
                    o.kind = DeviceKind::Mouse;
                    o.via = L"2.4 GHz receiver";
                    o.percent = r[6];
                    o.charging = r[5] != 0;
                    ctx.Add(o, instance);
                    any = true;
                    break;
                }
                if (got1 && tag == 0x3434 && r1[11] <= 100) {
                    percent = r1[11];  // M4 and other mice on the classic protocol: the reply carries the vendor id
                    charging = r1[10] != 0;
                } else if (Query(d, 0x41, r) && r[10] <= 3 && r[11] <= 100) {
                    percent = r[11];  // 8K mouse on its receiver
                    charging = r[10] == 1;
                } else if (got1 && r1[10] <= 3 && r1[11] >= 1 && r1[11] <= 100 && r1[5] >= 1 && r1[5] <= 8) {
                    percent = r1[11];  // 8K mouse on the USB cable (no bit 6); byte 5 = highest polling rate level
                    charging = r1[10] == 1;
                    wireless = false;
                }
                if (percent < 0) continue;
                DeviceObservation o;
                o.identity.source = DeviceSource::Builtin;
                o.identity.vid = vid;
                o.identity.pid = pid;
                o.identity.instance = instance;
                o.identity.legacyKey = L"keychron:" + Hex4(pid);
                o.name = CleanName(HidProduct(*c));
                o.kind = DeviceKind::Mouse;
                o.via = wireless ? L"2.4 GHz receiver" : L"USB cable";
                o.percent = percent;
                o.charging = charging;
                ctx.Add(o, instance);
                any = true;
                break;
            }
        }
        if (any) ctx.Claim(vid, pid);
    }
}
