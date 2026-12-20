// iLovBee B98 wireless keyboard on its 2.4 GHz receiver (258A:01BB, USB product name
// "2.4G Wireless Receiver"; 258A is Sinowealth's vendor id).
//
// The receiver speaks the same BY / Sinowealth 0x13 frame as the AULA F75/F87/F99 and MCHOSE
// keyboards in aula.cpp; the protocol is documented for the AULA F99 Pro 2.4 GHz receiver in
// github.com/xx12ek/aula-f99-pro-hub, docs/PROTOCOL.md:
//   collection: usage page FF02, usage 0002, 20-byte input/output reports, report ID 0x13
//   request:    13 <cmd> <packets> 00 00 [00 ...] <sum8>   sum8 = sum(bytes[0..18]) & 0xFF
//   reply:      13 <cmd> 01 00 <len> <payload ...> <sum8>  payload starts at byte 5
//   * 0x4A GET_BATTERY: payload [level 1..100][flags]; flags 0x10 while charging on the cable
//     (AULA F99 Pro doc), the B98 reports 0x00 on 2.4 GHz battery.
//   * 0x05 GET_IDENTITY: 6-byte model code; the B98 returns 0A 00 00 00 00 10.
// Both frames were captured on a B98 (258A:01BB) with the receiver plugged in. Read-only: only
// these two GET commands are sent.
#include "drivers.h"

#include <algorithm>
#include <cstring>
#include <cwctype>

namespace {

constexpr USHORT kVid = 0x258A;
constexpr USHORT kPid = 0x01BB;
const BYTE kB98ModelCode[6] = { 0x0A, 0x00, 0x00, 0x00, 0x00, 0x10 };

// Identifies the physical receiver a HID collection belongs to, so two identical receivers are
// polled and claimed as separate instances instead of stopping after the first (as in aula.cpp).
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

BYTE Sum(const std::vector<BYTE>& b, size_t n) {
    unsigned s = 0;
    for (size_t i = 0; i < n; i++) s += b[i];
    return (BYTE)(s & 0xFF);
}

bool SendRequest(HidDev& d, BYTE cmd, BYTE packets) {
    std::vector<BYTE> req(20, 0);
    req[0] = 0x13;
    req[1] = cmd;
    req[2] = packets;
    req[19] = Sum(req, 19);
    return d.Write(req);
}

// Sends 13 <cmd> ... and waits for the matching reply, resending every 1.3 s within `totalMs`.
// The B98 answers in ~15 ms when awake; an idle keyboard can miss the first frame, so this keeps
// the single absolute deadline the other receiver drivers use.
bool Exchange(HidDev& d, BYTE cmd, std::vector<BYTE>& r, int totalMs) {
    const ULONGLONG start = GetTickCount64(), end = start + totalMs;
    const int kResendMs = 1300;
    int sent = 0;
    d.Flush();
    for (;;) {
        LONGLONG now = (LONGLONG)GetTickCount64();
        if (now >= (LONGLONG)end) return false;
        if (now >= (LONGLONG)start + (LONGLONG)sent * kResendMs) {
            if (!SendRequest(d, cmd, (BYTE)(sent & 1))) return false;
            ++sent;
        }
        LONGLONG nextSend = (LONGLONG)start + (LONGLONG)sent * kResendMs;
        int wait = (int)(std::min<LONGLONG>(nextSend, (LONGLONG)end) - now);
        if (wait < 1) wait = 1;
        ULONGLONG before = GetTickCount64();
        int n = d.Read(r, wait);
        // A read that fails at once is an I/O error (receiver unplugged), not a timeout: stop.
        if (n < 0 && (int)(GetTickCount64() - before) + 20 < wait) return false;
        if (n < 20) continue;  // timeout (resend or give up above) or a short unrelated report
        if (r[0] != 0x13) continue;
        if ((r[1] & 0x7F) != cmd) continue;  // the receiver also pushes unrelated 0x13 frames
        if (std::all_of(r.begin() + 4, r.begin() + 19, [](BYTE b) { return b == 0; })) continue;  // echo
        if (r[19] != Sum(r, 19)) continue;
        return true;
    }
}

bool IsB98Model(HidDev& d) {
    std::vector<BYTE> r;
    if (!Exchange(d, 0x05, r, 1300)) return false;
    return std::memcmp(&r[5], kB98ModelCode, 6) == 0;
}

}  // namespace

void PollIlovbee(PollContext& ctx) {
    if (ctx.IsClaimed(kVid, kPid)) return;
    auto colls = ctx.Find(kVid, kPid, [](const HidColl& c) {
        return c.page() == 0xFF02 && c.usage() == 0x0002 && c.outLen() >= 20 && c.inLen() >= 20;
    });
    std::vector<std::wstring> groups;
    for (const HidColl* c : colls) {
        std::wstring k = PhysicalKey(*c);
        if (std::find(groups.begin(), groups.end(), k) == groups.end()) groups.push_back(k);
    }
    bool any = false;
    for (const std::wstring& g : groups) {
        if (!g.empty() && ctx.IsInstanceClaimed(g)) continue;
        for (const HidColl* c : colls) {
            if (PhysicalKey(*c) != g) continue;
            HidDev d;
            if (!d.Open(*c)) continue;
            // The model code tells the B98 apart from other keyboards sharing this Sinowealth receiver id.
            bool b98 = IsB98Model(d);
            std::vector<BYTE> r;
            if (!Exchange(d, 0x4A, r, 4000)) continue;
            int level = r[5];
            if (level < 1 || level > 100) continue;
            DeviceObservation o;
            o.identity.source = DeviceSource::Builtin;
            o.identity.vid = kVid;
            o.identity.pid = kPid;
            o.identity.legacyKey = L"ilovbee:" + Hex4(kVid) + L":" + Hex4(kPid);
            o.identity.instance = g;
            o.name = b98 ? L"iLovBee B98" : L"2.4G wireless keyboard";
            o.kind = DeviceKind::Keyboard;
            o.via = L"2.4 GHz receiver";
            o.percent = level;
            o.charging = (r[6] >> 4) == 1;  // high nibble: 0x10 while charging on the cable
            // An idle keyboard sometimes misses the 4 s deadline; keep the last value until the next poll.
            o.graceSec = 1800;
            ctx.Add(o, g);
            any = true;
            break;  // one keyboard behind one receiver
        }
    }
    if (any) ctx.Claim(kVid, kPid);
}