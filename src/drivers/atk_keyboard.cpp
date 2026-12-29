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
// VGN V98pro V2 (2.4 GHz receiver 320F:5088) also shares this Evision ("weisheng") FF1C:0092 channel.
// Protocol source: official VGN VHUB 4.0.11 (WsServe::getElectricQuantity / readBuffer) plus live
// hardware probes on a VGN V98pro V2 2.4G Dongle (awake battery reading and asleep RF-timeout NAK).
//   Request (64 B): [04][00][00][1A][06][00][00][00][00 ...] (read-only WsCmd.GetBatterLevel)
//   Reply   (64 B): [04][00][00][1A][06][00][00][00][percent 0..100][charging 0/1/2][00 ...]
//   Asleep  (64 B): [04][00][00][FF][06][00 ...] returned by the dongle after ~1000 ms when asleep.
// Only the 2.4 GHz receiver (320F:5088) is enabled here; USB cable mode (320F:5055) is not enabled.
#include "drivers.h"

#include <algorithm>
#include <climits>

namespace {

constexpr USHORT kVid = 0x320F, kReceiver = 0x5088, kCable = 0x5055;
constexpr ULONGLONG kReceiverIntervalMs = 10 * 60 * 1000;
constexpr ULONGLONG kVgnV98ProV2OverallBudgetMs = 4000;
constexpr ULONGLONG kVgnV98ProV2ExchangeBudgetMs = 1500;

int RemainingMs(ULONGLONG end) {
    const ULONGLONG now = GetTickCount64();
    if (now >= end) return 0;
    const ULONGLONG left = end - now;
    return left > static_cast<ULONGLONG>(INT_MAX) ? INT_MAX : static_cast<int>(left);
}

std::wstring TrimTrailingSpaces(std::wstring name) {
    while (!name.empty() && name.back() == L' ') name.pop_back();
    return name;
}

bool IsVgnV98ProV2Receiver(const std::wstring& product) {
    const std::wstring trimmed = TrimTrailingSpaces(product);
    // "VGN V98pro V2 2.4G Dongle" is verified on hardware and in VGN VHUB 4.0.11 deviceList;
    // "VGN V98 PRO V2 2.4G Dongle" is the alternate dongleName in VGN VHUB 4.0.11 (未实机验证).
    return _wcsicmp(trimmed.c_str(), L"VGN V98pro V2 2.4G Dongle") == 0 ||
           _wcsicmp(trimmed.c_str(), L"VGN V98 PRO V2 2.4G Dongle") == 0;
}

bool ReadVgnV98ProV2Battery(const HidColl& c, ULONGLONG overallDeadline, int& percent, bool& charging) {
    if (RemainingMs(overallDeadline) <= 0) return false;
    HidDev d;
    if (!d.Open(c)) return false;
    if (RemainingMs(overallDeadline) <= 0) return false;
    d.Flush();

    const ULONGLONG exchangeDeadline =
        std::min(overallDeadline, GetTickCount64() + kVgnV98ProV2ExchangeBudgetMs);
    std::vector<BYTE> req(64, 0);
    req[0] = 0x04;
    req[3] = 0x1A;  // WsCmd.GetBatterLevel
    req[4] = 0x06;

    const int writeTimeout = std::min(RemainingMs(exchangeDeadline), 500);
    if (writeTimeout <= 0 || !d.Write(req, writeTimeout)) return false;

    std::vector<BYTE> r;
    for (;;) {
        const int left = RemainingMs(exchangeDeadline);
        if (left <= 0) return false;
        const int n = d.Read(r, left);
        // Timeout or immediate read error ends this attempt; do not spin until the deadline.
        if (n < 0) return false;
        if (n != 64 || r.size() < 64) continue;
        // Dongle RF timeout NAK when the keyboard is asleep or switched off: stop waiting now.
        if (r[0] == 0x04 && r[1] == req[1] && r[2] == req[2] && r[3] == 0xFF && r[4] == req[4])
            return false;
        if (!std::equal(req.begin(), req.begin() + 8, r.begin())) continue;
        if (r[8] > 100 || r[9] > 2) return false;
        percent = r[8];
        charging = r[9] == 1 || r[9] == 2;
        return true;
    }
}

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

// Polls every PD87M receiver; returns true when at least one PD87M observation was emitted.
bool PollPd87m(PollContext& ctx) {
    if (ctx.IsClaimed(kVid, kReceiver)) return false;
    bool handled = false;
    for (const HidColl* c : ctx.Find(kVid, kReceiver, [](const HidColl& c) {
             return c.iface == 1 && c.page() == 0xFF1C && c.usage() == 0x0092 &&
                    c.inLen() == 64 && c.outLen() == 64;
         })) {
        if (_wcsicmp(HidProduct(*c).c_str(), L"PD87M 2.4G") != 0) continue;
        if (ctx.IsInstanceClaimed(*c)) continue;
        // One vendor collection per receiver: its path is the stable instance hint, so two PD87M
        // receivers are reported independently instead of stopping after the first.
        DeviceObservation o;
        o.identity.source = DeviceSource::Builtin;
        o.identity.vid = kVid;
        o.identity.pid = kReceiver;
        o.identity.legacyKey = L"pd87m:5088";
        o.identity.instance = c->path;
        o.name = L"PD87M";
        o.kind = DeviceKind::Keyboard;
        o.via = L"2.4 GHz receiver";
        o.graceSec = 1800;
        if (!ReadBattery(*c, o.percent, o.charging, true)) o.asleep = true;
        ctx.Add(o, c->path);
        handled = true;
    }
    return handled;
}

// Polls every VGN V98pro V2 2.4 GHz receiver; returns true when at least one observation was emitted.
bool PollVgnV98ProV2(PollContext& ctx) {
    if (ctx.IsClaimed(kVid, kReceiver)) return false;
    bool handled = false;
    for (const HidColl* c : ctx.Find(kVid, kReceiver, [](const HidColl& c) {
             return c.iface == 1 && c.page() == 0xFF1C && c.usage() == 0x0092 &&
                    c.inLen() == 64 && c.outLen() == 64 && c.featLen() == 0;
         })) {
        if (ctx.IsInstanceClaimed(*c)) continue;
        // One absolute deadline of at most 4 s per matching collection, starting before the
        // product-string control transfer so name lookup and battery exchange share one budget.
        const ULONGLONG overallDeadline = GetTickCount64() + kVgnV98ProV2OverallBudgetMs;
        if (!IsVgnV98ProV2Receiver(HidProduct(*c))) continue;
        // One vendor collection per receiver: its path is the stable instance hint, so two
        // receivers are reported independently instead of stopping after the first.
        DeviceObservation o;
        o.identity.source = DeviceSource::Builtin;
        o.identity.vid = kVid;
        o.identity.pid = kReceiver;
        o.identity.instance = c->path;
        o.name = L"VGN V98pro V2";
        o.kind = DeviceKind::Keyboard;
        o.via = L"2.4 GHz receiver";
        o.graceSec = 1800;
        if (!ReadVgnV98ProV2Battery(*c, overallDeadline, o.percent, o.charging)) o.asleep = true;
        ctx.Add(o, c->path);
        handled = true;
    }
    return handled;
}

}  // namespace

void PollAtkKeyboard(PollContext& ctx) {
    bool handledReceiver = PollPd87m(ctx);
    if (PollVgnV98ProV2(ctx)) handledReceiver = true;
    static ULONGLONG lastAsk = 0;
    static int lastPercent = -1;
    static bool lastCharging = false;
    bool cableHandled = false;
    for (USHORT pid : { kCable, kReceiver }) {  // the cable wins when both are connected
        if (ctx.IsClaimed(kVid, pid)) continue;
        if (pid == kReceiver && cableHandled) continue;
        bool cable = pid == kCable;
        const wchar_t* product = cable ? L"ATK V75X" : L"ATK V75X 2.4G Dongle";
        for (const HidColl* c : ctx.Find(kVid, pid, [](const HidColl& c) { return c.page() == 0xFF1C && c.usage() == 0x0092; })) {
            if (ctx.IsInstanceClaimed(*c)) continue;
            std::wstring name = HidProduct(*c);
            while (!name.empty() && name.back() == L' ') name.pop_back();
            if (_wcsicmp(name.c_str(), product) != 0) continue;
            // The cable and receiver of one V75X are one logical keyboard (shared key), so this
            // observation carries no instance hint and stays single-instance across both links.
            DeviceObservation o;
            o.identity.source = DeviceSource::Builtin;
            o.identity.vid = kVid;
            o.identity.pid = pid;
            o.identity.legacyKey = L"atk_keyboard:5088";
            o.name = L"ATK V75X";
            o.kind = DeviceKind::Keyboard;
            o.via = cable ? L"USB cable" : L"2.4 GHz receiver";
            o.graceSec = 1800;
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
                o.asleep = true;  // no reply: asleep, off or busy; keep the last value
            } else {
                o.percent = ask ? percent : lastPercent;
                o.charging = ask ? charging : lastCharging;
                if (o.percent < 0) o.asleep = true;
            }
            ctx.Add(o, c->path);
            handledReceiver = true;
            if (cable) cableHandled = true;
            break;
        }
    }
    // Keep the generic fallbacks off the receiver model (and the cable) once anything was handled.
    if (handledReceiver) ctx.Claim(kVid, kReceiver);
    if (cableHandled) ctx.Claim(kVid, kCable);
}
