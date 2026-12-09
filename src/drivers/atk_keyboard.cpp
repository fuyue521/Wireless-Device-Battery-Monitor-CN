// ATK V75X keyboard on its 2.4 GHz receiver (320F:5088) or its USB cable (320F:5055).
// Ported from HaloBattery (github.com/HeyOkay/HaloBattery, providers/atk_keyboard.py, MIT; confirmed there by
// its author on both), from ATK HUB 3.2.29's Evision keyboard driver (keyboard-info.util-*.js).
//   Output report 04 on FF1C:0092, 31 payload bytes: [04][seq lo][seq hi][1A][00 ...]
//   Input report 04: [04][seq lo][seq hi][1A][..][00 00][..][percent][state: 0 on battery, 1/2 charging]
// These ids are shared with other Evision keyboards, so the product name is checked as well.
// HaloBattery only asks over the receiver while the keyboard is being typed on, so a sleeping keyboard is
// not woken. This app does not watch keyboard input, so it asks at most every 10 minutes over the receiver
// instead (every poll on the cable, which powers the keyboard anyway).
// PD87M (FK5275 family) shares the receiver identity and FF1C:0092 channel. Protocol source: Wireshark +
// USBPcap capture of the Xuanpai local PD87M driver's FK5275 communication, plus unplugged/charging
// hardware probes. See docs/pd87m_protocol.md for the captured frames and verification results.
// Its official 64-byte status request starts 04 20 00 1A 06 00 00 00. The reply echoes that header,
// with percent at byte 8 and charging at byte 9 (0 unplugged, 1 charging, both captured at 53%).
// PD87M also accepts the ATK request, but uses the captured query on each normal application poll.
#include "drivers.h"

#include <algorithm>

namespace {

constexpr USHORT kVid = 0x320F, kReceiver = 0x5088, kCable = 0x5055;
constexpr ULONGLONG kReceiverIntervalMs = 10 * 60 * 1000;

bool ReadBattery(const HidColl& c, int& percent, bool& charging, bool pd87m) {
    static USHORT seq = 0;
    seq = (USHORT)(seq % 0xFFFF + 1);
    HidDev d;
    if (!d.Open(c)) return false;
    d.Flush();
    std::vector<BYTE> req(pd87m ? 64 : 32, 0);
    req[0] = 0x04;
    req[1] = pd87m ? 0x20 : (BYTE)(seq & 0xFF);
    req[2] = pd87m ? 0 : (BYTE)(seq >> 8);
    req[3] = 0x1A;
    if (pd87m) req[4] = 0x06;
    ULONGLONG end = GetTickCount64() + 1000;
    if (!d.Write(req, 500)) return false;
    std::vector<BYTE> r;
    for (;;) {
        int left = (int)((LONGLONG)end - (LONGLONG)GetTickCount64());
        if (left <= 0) return false;
        int n = d.Read(r, std::min(left, 100));
        if (n < 10 || r[0] != 0x04 || r[1] != req[1] || r[2] != req[2] || r[3] != 0x1A || r[5] || r[6])
            continue;
        if (pd87m && (n != 64 || !std::equal(req.begin(), req.begin() + 8, r.begin()))) continue;
        if (r[8] > 100 || r[9] > (pd87m ? 1 : 2)) return false;
        percent = r[8];
        charging = r[9] == 1 || r[9] == 2;
        return true;
    }
}

void PollPd87m(PollContext& ctx) {
    if (ctx.IsClaimed(kVid, kReceiver)) return;
    for (const HidColl* c : ctx.Find(kVid, kReceiver, [](const HidColl& c) {
             return c.iface == 1 && c.page() == 0xFF1C && c.usage() == 0x0092 &&
                    c.inLen() == 64 && c.outLen() == 64;
         })) {
        if (_wcsicmp(HidProduct(*c).c_str(), L"PD87M 2.4G") != 0) continue;
        DeviceStatus s;
        s.key = L"pd87m:5088";
        s.name = L"PD87M";
        s.kind = DeviceKind::Keyboard;
        s.via = L"2.4 GHz receiver";
        s.graceSec = 1800;
        if (!ReadBattery(*c, s.percent, s.charging, true)) s.asleep = true;
        ctx.Add(s, kVid, kReceiver);
        return;
    }
}

}  // namespace

void PollAtkKeyboard(PollContext& ctx) {
    PollPd87m(ctx);
    static ULONGLONG lastAsk = 0;
    static int lastPercent = -1;
    static bool lastCharging = false;
    for (USHORT pid : { kCable, kReceiver }) {  // the cable wins when both are connected
        if (ctx.IsClaimed(kVid, pid)) continue;
        bool cable = pid == kCable;
        const wchar_t* product = cable ? L"ATK V75X" : L"ATK V75X 2.4G Dongle";
        for (const HidColl* c : ctx.Find(kVid, pid, [](const HidColl& c) { return c.page() == 0xFF1C && c.usage() == 0x0092; })) {
            std::wstring name = HidProduct(*c);
            while (!name.empty() && name.back() == L' ') name.pop_back();
            if (_wcsicmp(name.c_str(), product) != 0) continue;
            DeviceStatus s;
            s.key = L"atk_keyboard:5088";  // one entry for the keyboard on either connection
            s.name = L"ATK V75X";
            s.kind = DeviceKind::Keyboard;
            s.via = cable ? L"USB cable" : L"2.4 GHz receiver";
            s.graceSec = 1800;
            ULONGLONG now = GetTickCount64();
            bool ask = cable || !lastAsk || now - lastAsk >= kReceiverIntervalMs;
            int percent = -1;
            bool charging = false;
            if (ask) {
                lastAsk = now;
                if (ReadBattery(*c, percent, charging, false)) {
                    lastPercent = percent;
                    lastCharging = charging;
                }
            }
            if (ask && percent < 0) {
                s.asleep = true;  // no reply: asleep, off or busy; keep the last value
            } else {
                s.percent = ask ? percent : lastPercent;
                s.charging = ask ? charging : lastCharging;
                if (s.percent < 0) s.asleep = true;
            }
            ctx.Add(s, kVid, pid);
            if (cable) ctx.Claim(kVid, kReceiver);
            return;
        }
    }
}
