// Corsair wireless headsets, mice and keyboards (VID 1B1C).
//  * Void / Void Pro / Void Elite / HS70 / HS80 family: output C9 64 -> [2] % (bit 7 = mic up), [4] status
//    (0 offline, 1-2 ok, 4-5 charging). From github.com/Sapd/HeadsetControl.
//  * "Bragi" devices (Virtuoso, Void V2, HS80 MAX, Slipstream mice/keyboards): wire bytes
//    02 <target> 02 <property> = GET; reply [1] source, [2] 02, [3] status (0 ok), [4..7] value LE.
//    Property 0F = battery (0..1000), 10 = charge state (1 charging, 3 full), 12 = product id (as in OpenRGB). Target 08 is the device
//    or receiver itself, 09+ are devices paired to a receiver. GET is read-only; we never switch the
//    device into software mode.
//  * Compx mice (e.g. Corsair Sabre V2 Pro Ultralight Wireless, 1B1C:2B2A):
//    17-byte report ID 08, command 03 = online status, command 04 = battery.
//    Byte 6 = percent, byte 7 = charging, bytes 8-9 = millivolts, byte 16 = checksum.
//    Uses HID collection FF02:0002. Protocol reference: HeyOkay/HaloBattery
//    protocol documentation; shared framing also used by the existing Kysona driver.
#include "drivers.h"
#include <algorithm>
#include <cwctype>

namespace {

// Identifies the physical device (receiver, cable or Bluetooth link) a HID collection belongs to,
// so several collections of one device are grouped and two identical receivers are polled
// separately. Copied from logitech.cpp; returns "" for a path of another shape, which keeps the
// old single-group behavior.
std::wstring PhysicalKey(const HidColl& c) {
    std::wstring p = c.path;
    for (auto& ch : p) ch = towlower(ch);
    size_t a = p.find(L'#');
    size_t b = a == std::wstring::npos ? a : p.find(L'#', a + 1);
    size_t e = b == std::wstring::npos ? b : p.find(L'#', b + 1);
    if (e == std::wstring::npos) return L"";
    std::wstring hw = p.substr(a + 1, b - a - 1), inst = p.substr(b + 1, e - b - 1);
    size_t col = hw.find(L"&col");
    if (col != std::wstring::npos) hw.erase(col, 6);
    size_t amp = inst.rfind(L'&');
    if (amp != std::wstring::npos) inst.erase(amp);
    return hw + L"#" + inst;
}

std::vector<std::wstring> PhysicalGroups(const std::vector<const HidColl*>& colls) {
    std::vector<std::wstring> groups;
    for (const HidColl* c : colls) {
        std::wstring k = PhysicalKey(*c);
        if (std::find(groups.begin(), groups.end(), k) == groups.end()) groups.push_back(k);
    }
    return groups;
}

const USHORT kVoidPids[] = { 0x1B1C, 0x1B27, 0x0A14, 0x0A16, 0x0A17, 0x0A1D, 0x0A1A, 0x1B2A, 0x1B23,
                             0x1B29, 0x0A55, 0x0A51, 0x0A52, 0x0A38, 0x0A4F, 0x0A2B, 0x0A75, 0x0A56 };
const USHORT kBragiPids[] = { 0x2A08, 0x2A02, 0x0A97, 0x0A64, 0x0A62, 0x0A3E, 0x0A3D, 0x2B00 };

// Corsair mice using the Compx battery protocol.
struct CorsairCompxModel { USHORT pid; const wchar_t* name; };
const CorsairCompxModel kCorsairCompxModels[] = {
    { 0x2B2A, L"Corsair Sabre V2 Pro Ultralight" },
};
const CorsairCompxModel* FindCorsairCompxModel(USHORT pid) {
    for (const auto& m : kCorsairCompxModels) if (m.pid == pid) return &m;
    return nullptr;
}

bool Contains(const USHORT* b, size_t n, USHORT v) { return std::find(b, b + n, v) != b + n; }
bool PollVoid(const HidColl& c, DeviceObservation& o, const std::wstring& instance) {
    HidDev d;
    if (!d.Open(c)) return false;
    d.Flush();
    std::vector<BYTE> r;
    if (!d.Write({ 0xC9, 0x64 })) return false;
    ULONGLONG end = GetTickCount64() + 1000;
    while (true) {
        int left = (int)((LONGLONG)end - (LONGLONG)GetTickCount64());
        if (left <= 0 || d.Read(r, left) < 5) return false;
        break;
    }
    BYTE st = r[4];
    o.identity.source = DeviceSource::Builtin;
    o.identity.vid = c.vid;
    o.identity.pid = c.pid;
    o.identity.legacyKey = L"corsair:" + Hex4(c.pid);
    o.identity.instance = instance;
    o.name = HidProduct(c);
    if (o.name.empty()) o.name = L"Corsair wireless headset";
    o.kind = DeviceKind::Headset;
    o.via = L"2.4 GHz receiver";
    o.connected = st != 0;
    o.charging = st == 4 || st == 5;
    if (st == 1 || st == 2 || o.charging) o.percent = Clamp100(r[2] & 0x7F);
    return true;
}
class Bragi {
public:
    explicit Bragi(const HidColl& c) : numbered_(c.outLen() == 64) { ok_ = d_.Open(c); }
    bool ok() const { return ok_; }
    // Returns true and sets `value` on success; `status` holds the reply status (0 = ok, 5 = no such property).
    // Two framings exist. "Prefixed" (older Bragi): 02 <target> 02 <prop>, reply 02 <source> 02 <status> <value>.
    // "Plain" (newer Slipstream receivers such as 1B1C:2B00, e.g. Scimitar Elite SE Wireless):
    // 00 <target> 02 <prop> (report ID 0), reply <source> 02 <status> <value>. The first framing that answers
    // is remembered for this handle.
    bool Get(BYTE target, BYTE prop, unsigned& value, int timeoutMs = 300) {
        if (mode_ != Plain && GetFramed(false, target, prop, value, timeoutMs)) { mode_ = Prefixed; return true; }
        if (mode_ == Prefixed) return false;
        if (GetFramed(true, target, prop, value, timeoutMs)) { mode_ = Plain; return true; }
        return false;
    }
private:
    bool GetFramed(bool plain, BYTE target, BYTE prop, unsigned& value, int timeoutMs) {
        std::vector<BYTE> req;
        if (plain) req = { 0x00, target, 0x02, prop };
        else req = numbered_ ? std::vector<BYTE>{ 0x02, target, 0x02, prop } : std::vector<BYTE>{ 0x00, 0x02, target, 0x02, prop };
        d_.Flush();
        if (!d_.Write(req)) return false;
        BYTE source = target == 0x08 ? 0x00 : 0x01;
        size_t o = plain ? 0 : 1;  // offset of the source byte in the reply
        ULONGLONG end = GetTickCount64() + timeoutMs;
        std::vector<BYTE> r;
        for (;;) {
            int left = (int)((LONGLONG)end - (LONGLONG)GetTickCount64());
            if (left <= 0) return false;
            int n = d_.Read(r, left);
            if (n < 0) return false;
            if ((size_t)n < o + 7) continue;
            if (r[o + 1] != 0x02 || r[o] != source) continue;  // notification or another app's reply
            if (r[o + 2] != 0x00) return false;
            value = r[o + 3] | (r[o + 4] << 8) | (r[o + 5] << 16) | ((unsigned)r[o + 6] << 24);
            return true;
        }
    }
    enum Mode { Unknown, Prefixed, Plain };
    HidDev d_;
    bool numbered_;
    bool ok_ = false;
    Mode mode_ = Unknown;
};

// Devices seen behind a receiver, identified by the product ID they report (property 12).
struct PairedModel { USHORT pid; const wchar_t* name; DeviceKind kind; };
const PairedModel kPairedModels[] = {
    { 0x1B7E, L"Corsair Dark Core RGB Pro SE", DeviceKind::Mouse },  // tested on Slipstream receiver 1BDC
};
const PairedModel* FindPaired(unsigned pid) {
    for (const auto& m : kPairedModels) if (m.pid == pid) return &m;
    return nullptr;
}

// Corsair Compx battery protocol (17-byte reports).
BYTE CorsairCompxChecksum(const BYTE* b) {
    unsigned sum = 0;
    for (int i = 0; i < 16; i++) sum += b[i];
    return (BYTE)(0x55 - sum);
}
bool CorsairCompxQuery(HidDev& d, BYTE cmd, std::vector<BYTE>& r) {
    std::vector<BYTE> req(17, 0);
    req[0] = 0x08;
    req[1] = cmd;
    req[16] = CorsairCompxChecksum(req.data());
    d.Flush();
    if (!d.Write(req)) return false;
    ULONGLONG end = GetTickCount64() + 500;
    for (;;) {
        int left = (int)((LONGLONG)end - (LONGLONG)GetTickCount64());
        if (left <= 0 || d.Read(r, left) < 17) return false;
        if (r[0] == 0x08 && r[1] == cmd && r[16] == CorsairCompxChecksum(r.data()))
            return true;
    }
}
enum class CompxResult { None, Offline, Online };

CompxResult PollCorsairCompx(const HidColl& c, USHORT vid, USHORT pid, const CorsairCompxModel& model,
                             const std::wstring& instance, DeviceObservation& o) {
    HidDev d;
    if (!d.Open(c)) return CompxResult::None;
    o.identity.source = DeviceSource::Builtin;
    o.identity.vid = vid;
    o.identity.pid = pid;
    o.identity.legacyKey = L"corsair:" + Hex4(pid);
    o.identity.instance = instance;
    std::vector<BYTE> r;
    bool answered = false;
    // Check whether the mouse is connected to the receiver.
    if (CorsairCompxQuery(d, 0x03, r)) { answered = true; o.connected = r[6] != 0; }
    // If command 03 is unsupported, try the battery query directly.
    if ((!answered || o.connected) && CorsairCompxQuery(d, 0x04, r)) {
        answered = true;
        o.connected = true;
        if (r[6] <= 100) o.percent = r[6];
        o.charging = r[7] != 0;
        o.millivolts = (r[8] << 8) | r[9];
    } else if (answered && o.connected) {
        // The receiver reports the mouse online, but the battery query failed.
        o.asleep = true;
    }
    if (!answered) return CompxResult::None;
    if (!o.connected) return CompxResult::Offline;
    o.name = model.name;
    o.kind = DeviceKind::Mouse;
    o.via = L"2.4 GHz receiver";
    o.graceSec = 1800;
    return CompxResult::Online;
}

}  // namespace
void PollCorsair(PollContext& ctx) {
    for (auto [vid, pid] : ctx.Products(0x1B1C)) {
        if (Contains(kVoidPids, std::size(kVoidPids), pid)) {
            auto colls = ctx.Find(vid, pid, [](const HidColl& c) { return (c.page() == 0xFFC5 || c.page() == 0xFF00) && c.outLen() > 0; });
            bool any = false;
            for (const std::wstring& g : PhysicalGroups(colls)) {
                if (!g.empty() && ctx.IsInstanceClaimed(g)) continue;
                for (const HidColl* c : colls) {
                    if (PhysicalKey(*c) != g) continue;
                    DeviceObservation o;
                    if (!PollVoid(*c, o, g)) continue;
                    ctx.Add(o, g);
                    any = true;
                    break;
                }
            }
            if (any) ctx.Claim(vid, pid);
            continue;
        }
        // Corsair mice using the Compx battery protocol.
        if (const CorsairCompxModel* model = FindCorsairCompxModel(pid)) {
            auto colls = ctx.Find(vid, pid, [](const HidColl& c) {
                return c.page() == 0xFF02 && c.usage() == 0x0002 && c.outLen() >= 17 && c.inLen() >= 17;
            });
            bool any = false;
            for (const std::wstring& g : PhysicalGroups(colls)) {
                if (!g.empty() && ctx.IsInstanceClaimed(g)) continue;
                for (const HidColl* c : colls) {
                    if (PhysicalKey(*c) != g) continue;
                    DeviceObservation o;
                    CompxResult r = PollCorsairCompx(*c, vid, pid, *model, g, o);
                    if (r == CompxResult::None) continue;
                    any = true;
                    if (r == CompxResult::Online) ctx.Add(o, g);
                    else ctx.ClaimInstance(g);
                    break;
                }
            }
            if (any) ctx.Claim(vid, pid);
            continue;
        }
        bool knownBragi = Contains(kBragiPids, std::size(kBragiPids), pid);
        auto colls = ctx.Find(vid, pid, [knownBragi](const HidColl& c) {
            bool sizes = (c.outLen() == 64 || c.outLen() == 65) && (c.inLen() == 64 || c.inLen() == 65);
            return sizes && (c.page() == 0xFF42 || (knownBragi && c.page() >= 0xFF00) || (knownBragi && c.iface == 4));
        });
        // A receiver can expose several Bragi collections; group them per physical device so each
        // receiver is queried once and two identical receivers are both polled.
        bool anyProduct = false;
        for (const std::wstring& g : PhysicalGroups(colls)) {
            bool any = false;
            for (const HidColl* c : colls) {
                if (PhysicalKey(*c) != g) continue;
                Bragi b(*c);
                if (!b.ok()) continue;
                std::wstring product = HidProduct(*c);
                // Paired devices behind a receiver first, then the device itself (wired / Bluetooth).
                for (BYTE target : { 0x09, 0x0A, 0x0B, 0x08 }) {
                    if (target == 0x08 && any) break;
                    unsigned level = 0;
                    bool ok = b.Get(target, 0x0F, level);
                    for (int retry = 0; ok && (level == 0 || level > 1000) && retry < 2; retry++) ok = b.Get(target, 0x0F, level);
                    if (!ok || level > 1000) continue;
                    // Each paired device behind a receiver is its own instance: the target id is the
                    // protocol's sub-device hint and the receiver path is its container.
                    const std::wstring instance = g + L"#target-" + std::to_wstring(target);
                    if (ctx.IsInstanceClaimed(instance)) continue;
                    DeviceObservation o;
                    o.identity.source = DeviceSource::Builtin;
                    o.identity.vid = vid;
                    o.identity.pid = pid;
                    o.identity.container = g;
                    o.identity.instance = L"target-" + std::to_wstring(target);
                    o.identity.legacyKey = L"corsair:" + Hex4(pid) + L":" + std::to_wstring(target);
                    o.name = product.empty() ? L"Corsair wireless device" : product;
                    o.kind = GuessKind(o.name);
                    // A receiver names itself, not the device behind it, and has mouse collections of its own.
                    // Property 12 is the paired device's product id (read-only); Corsair headsets use 0Axx.
                    unsigned devPid = 0;
                    if (target != 0x08 && b.Get(target, 0x12, devPid)) {
                        if (const PairedModel* m = FindPaired(devPid)) {
                            o.name = m->name;
                            o.kind = m->kind;
                        } else if ((devPid >> 8) == 0x0A) {
                            o.kind = DeviceKind::Headset;
                            if (product.find(L"Receiver") != std::wstring::npos) o.name = L"Corsair wireless headset";
                        }
                    }
                    // Corsair headsets and their receivers use product ids 0Axx (HS80 RGB receiver 0A6B names
                    // itself "... Wireless Gaming Receiver", and its collections look like a keyboard).
                    if (o.kind == DeviceKind::Other && (pid >> 8) == 0x0A) o.kind = DeviceKind::Headset;
                    if (o.kind == DeviceKind::Other) o.kind = KindFromCollections(ctx.colls, vid, pid);
                    o.via = target == 0x08 ? L"USB / Bluetooth" : L"Corsair receiver";
                    o.percent = Clamp100((int)(level + 5) / 10);
                    unsigned charge = 0;
                    if (b.Get(target, 0x10, charge)) o.charging = charge == 1 || charge == 3;
                    ctx.Add(o, instance);
                    any = true;
                }
                if (any) break;  // one working collection per receiver
            }
            if (any) anyProduct = true;
        }
        if (anyProduct) ctx.Claim(vid, pid);
    }
}
