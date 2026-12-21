// Redragon Evision 2.4 GHz receiver (320F:226F) battery and charging state.
// K1NG M999 and other Evision models sharing this receiver PID are representative only.
//
// Protocol precedents (not CN hardware verification):
//  * Upstream 2c90c5c: src/drivers/redragon_evision.cpp and
//    tests/redragon_evision_driver_test.cpp.
//  * The same Evision protocol in CN's existing ATK V75X driver
//    (src/drivers/atk_keyboard.cpp, from HaloBattery / ATK HUB).
//  * Vendor-software USB capture of a K1NG M999 on a 320F:226F receiver:
//    request 04 seqLE 1A 02, reply 97% with state 0. States 1/2 mean charging.
// The captured read-only battery query is the only request sent; no lighting, mode, configuration
// or firmware write is issued. full=false is never a full-charge claim.
// The upstream/capture hardware records are protocol evidence only. This CN driver is 未实机验证.
#include "drivers.h"

#include <algorithm>
#include <climits>

namespace {

constexpr USHORT kVid = 0x320F, kReceiver = 0x226F;
constexpr ULONGLONG kOverallBudgetMs = 4000;
constexpr ULONGLONG kExchangeBudgetMs = 1500;

int RemainingMs(ULONGLONG end)
{
    const ULONGLONG now = GetTickCount64();
    if (now >= end) return 0;
    const ULONGLONG left = end - now;
    return left > static_cast<ULONGLONG>(INT_MAX) ? INT_MAX : static_cast<int>(left);
}

bool ReadBattery(const HidColl& c, int& percent, bool& charging)
{
    static USHORT sequence = 0;
    sequence = (USHORT)(sequence % 0xFFFF + 1);

    // One origin before the first device operation. The exchange (write plus reads/skips) has a
    // stricter 1500 ms cap from that same origin; every timeout below is the remaining budget.
    const ULONGLONG start = GetTickCount64();
    const ULONGLONG deadline = start + kOverallBudgetMs;
    const ULONGLONG exchangeDeadline = std::min(deadline, start + kExchangeBudgetMs);

    HidDev d;
    if (!d.Open(c)) return false;
    if (RemainingMs(exchangeDeadline) <= 0) return false;
    d.Flush();

    std::vector<BYTE> request(32, 0);
    request[0] = 0x04;
    request[1] = (BYTE)(sequence & 0xFF);
    request[2] = (BYTE)(sequence >> 8);
    request[3] = 0x1A;
    request[4] = 0x02;

    const int writeTimeout = RemainingMs(exchangeDeadline);
    if (writeTimeout <= 0 || !d.Write(request, writeTimeout)) return false;

    std::vector<BYTE> reply;
    for (;;) {
        const int timeout = RemainingMs(exchangeDeadline);
        if (timeout <= 0) return false;
        const int n = d.Read(reply, timeout);
        // Timeout or immediate read error ends this attempt; do not spin until the deadline.
        if (n < 0) return false;
        // Malformed, short, keep-alive and non-matching frames are noise: skip and keep waiting
        // in the same absolute budget. A matched reply with out-of-range values is terminal.
        if (n < 10 || reply.size() < static_cast<size_t>(n)) continue;
        if (reply[0] != 0x04 || reply[1] != request[1] || reply[2] != request[2] ||
            reply[3] != 0x1A || reply[5] != 0 || reply[6] != 0)
            continue;
        if (reply[8] > 100 || reply[9] > 2) return false;
        percent = reply[8];
        charging = reply[9] == 1 || reply[9] == 2;
        return true;
    }
}

}  // namespace

void PollRedragonEvision(PollContext& ctx) {
    if (ctx.IsClaimed(kVid, kReceiver)) return;
    for (const HidColl* c : ctx.Find(kVid, kReceiver, [](const HidColl& c) {
             return c.page() == 0xFF1C && c.usage() == 0x0092;
         })) {
        if (ctx.IsInstanceClaimed(*c)) return;
        DeviceObservation o;
        o.identity.source = DeviceSource::Builtin;
        o.identity.vid = kVid;
        o.identity.pid = kReceiver;
        o.name = L"Redragon wireless mouse";
        o.kind = DeviceKind::Mouse;
        o.via = L"2.4 GHz receiver";
        o.graceSec = 1800;
        o.asleep = true;  // default: asleep with current percent unknown, not a fake reading
        int percent = -1;
        bool charging = false;
        if (ReadBattery(*c, percent, charging)) {
            o.percent = percent;
            o.charging = charging;
            o.asleep = false;
        }
        ctx.Add(o, c->path);
        ctx.Claim(kVid, kReceiver);
        return;  // a claimed instance is handled exactly once per round
    }
}
