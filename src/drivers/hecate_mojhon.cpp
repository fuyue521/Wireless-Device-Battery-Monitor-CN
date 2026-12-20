// HECATE G5 Max headset and MOJHON gamepads. Untested here.
#include "drivers.h"

#include "ask.h"

namespace {

constexpr BYTE kHecateVidLo = 0x35, kHecateVidHi = 0xBB;
constexpr ULONGLONG kHecateBudgetMs = 4000;  // one absolute deadline for the query and the wake retries
constexpr int kHecateQueryWaitMs = 800;      // an awake headset answers in ~150 ms
constexpr int kHecateWakeMs = 60;            // SET_REPORT wake frames have no reply

struct HecateLink {
    USHORT pid;
    BYTE report;
    BYTE kind;
    const wchar_t* via;
    bool receiver;  // only the 2.4 GHz receiver has the cold-start wake sequence
};

enum class HecateReply { None, Empty, Level };

// Battery reply: receiver D0 35 BB 0A 00 01 LL CH, cable E0 35 BB 07 00 01 LL CH. A level of 0
// means the dongle is awake but the headset is off or charging over USB: no reading, but also not a
// cold dongle, so it stops the wake retries.
HecateReply ReadHecateBattery(const std::vector<BYTE>& r, const HecateLink& l, DeviceObservation& o) {
    if (r.size() < 8 || r[0] != l.report || r[1] != kHecateVidLo || r[2] != kHecateVidHi || r[3] != l.kind ||
        r[4] != 0x00 || r[5] != 0x01 || r[6] > 100)
        return HecateReply::None;
    if (r[6] == 0) return HecateReply::Empty;
    o.percent = r[6];
    o.charging = r[7] != 0;
    o.connected = true;
    return HecateReply::Level;
}

// Sends one 64-byte request (report, 35 BB b3 b4) on the candidate collections until a battery reply
// arrives or `deadline` passes. Each of the receiver's three FF02:0002 collections has its own
// report handler: on the reporter's dongle only one of them takes the D0 reports through WriteFile,
// the other two fail with ERROR_INVALID_FUNCTION.
HecateReply QueryHecate(const std::vector<const HidColl*>& colls, const HecateLink& l, BYTE b3, BYTE b4,
                        int waitMs, ULONGLONG deadline, DeviceObservation& o) {
    for (const HidColl* c : colls) {
        const LONGLONG left = (LONGLONG)deadline - (LONGLONG)GetTickCount64();
        if (left <= 0) break;
        HidDev d;
        if (!d.Open(*c)) continue;
        const int wait = waitMs < left ? waitMs : (int)left;
        bool empty = false;
        if (AskHid(d, HidFrame({ l.report, kHecateVidLo, kHecateVidHi, b3, b4 }, 64), wait,
                   [&](const std::vector<BYTE>& r) {
                       const HecateReply got = ReadHecateBattery(r, l, o);
                       if (got == HecateReply::Empty) empty = true;
                       return got != HecateReply::None;
                   }))
            return empty ? HecateReply::Empty : HecateReply::Level;
    }
    return HecateReply::None;
}

// Sends a report-ID 0xED wake frame (ED 01 or ED 35 BB 01). Per the capture in issue #574 the D0
// battery reports go out through WriteFile on one collection while the ED wake frames are taken by
// another collection through SET_REPORT (SetOutputAndRead). Try the interrupt OUT pipe on every
// candidate and then the SET_REPORT path on every candidate; a wake frame has no reply.
void WakeHecate(const std::vector<const HidColl*>& colls, const std::vector<BYTE>& frame, ULONGLONG deadline) {
    for (const HidColl* c : colls) {
        if ((LONGLONG)deadline - (LONGLONG)GetTickCount64() <= 0) return;
        HidDev d;
        if (!d.Open(*c)) continue;
        d.Write(frame);  // fails with ERROR_INVALID_FUNCTION where the collection has no interrupt OUT pipe
    }
    for (const HidColl* c : colls) {
        const LONGLONG left = (LONGLONG)deadline - (LONGLONG)GetTickCount64();
        if (left <= 0) return;
        HidDev d;
        if (!d.Open(*c)) continue;
        std::vector<BYTE> r;
        d.SetOutputAndRead(frame, r, left < kHecateWakeMs ? (int)left : kHecateWakeMs);
    }
}

}  // namespace

// HECATE G5 Max Wireless headset on its 2.4 GHz receiver (35BB:A00B) or USB cable (35BB:A211). Protocol
// captured from HECATE's software by a user and verified on the headset over both connections. Vendor collections FF02:0002 with 64-byte reports:
//   receiver  D0 35 BB 01 00 ...  ->  D0 35 BB 0A 00 01 LL CH
//   cable     E0 35 BB 01 00 ...  ->  E0 35 BB 07 00 01 LL CH     LL = level %, CH = charging
// The cable is asked first; both connections are one headset.
// A dongle that has just been plugged in (or has gone back to sleep) does not answer the D0 query yet.
// The vendor app wakes it with report-ID 0xED frames and then asks again (issue #574, capture in
// upstream #498 by byAmios):
//   ED 01 -> D0 35 BB 01 -> ED 35 BB 01 -> D0 35 BB 01 02 -> D0 35 BB 02 06
// A warm dongle answers the plain query, so the wake sequence only runs when that got no reply at all.
// The whole query has one absolute 4-second deadline (the documented slow-link exception): a cold
// dongle needs the extra exchanges, and an off headset must not stall longer.
void PollHecateG5(PollContext& ctx) {
    constexpr USHORT kVid = 0x35BB;
    for (const HecateLink& l : { HecateLink{ 0xA211, 0xE0, 0x07, L"USB cable", false },
                                 HecateLink{ 0xA00B, 0xD0, 0x0A, L"2.4 GHz receiver", true } }) {
        if (ctx.IsClaimed(kVid, l.pid)) continue;
        bool listed = false;
        for (const auto& o : ctx.observations) listed |= o.identity.legacyKey == L"hecate:g5max";
        if (listed) { ctx.Claim(kVid, l.pid); continue; }
        auto colls = ctx.Find(kVid, l.pid, [](const HidColl& c) {
            return c.page() == 0xFF02 && c.usage() == 0x0002 && c.inLen() == 64 && c.outLen() == 64;
        });
        if (colls.empty()) continue;
        DeviceObservation o;
        o.identity.source = DeviceSource::Builtin;
        o.identity.vid = kVid;
        o.identity.pid = l.pid;
        o.identity.legacyKey = L"hecate:g5max";
        o.name = L"HECATE G5 Max";
        o.kind = DeviceKind::Headset;
        o.via = l.via;
        o.graceSec = 600;
        o.connected = false;

        const ULONGLONG deadline = GetTickCount64() + kHecateBudgetMs;
        HecateReply got = QueryHecate(colls, l, 0x01, 0x00, kHecateQueryWaitMs, deadline, o);
        if (got == HecateReply::None && l.receiver) {
            WakeHecate(colls, HidFrame({ 0xED, 0x01 }, 64), deadline);
            got = QueryHecate(colls, l, 0x01, 0x00, kHecateQueryWaitMs, deadline, o);
            if (got == HecateReply::None) {
                WakeHecate(colls, HidFrame({ 0xED, 0x35, 0xBB, 0x01 }, 64), deadline);
                got = QueryHecate(colls, l, 0x01, 0x02, kHecateQueryWaitMs, deadline, o);
            }
            if (got == HecateReply::None)
                got = QueryHecate(colls, l, 0x02, 0x06, kHecateQueryWaitMs, deadline, o);
        }
        ctx.Add(o);
        ctx.Claim(kVid, l.pid);
    }
}

// MOJHON (BIGBIGWON) gamepads on their 2.4 GHz receiver or cable (E2B7:122C, e.g. Storm 2 / "GALE2"). Protocol
// from VigilWatt (MIT, github.com/evren-oct/vigil-watt, docs/hardware/brands/mojhon.md, from USB captures of
// the maker's app). Vendor collection FFAB, 64-byte frames (65 with report ID 0):
//   request  A5 04 04 SS             read register 04; SS = sum of the bytes before it
//   reply    A5 NN 04 LL CC .. SS    NN = frame length, LL = level %, CC = 01 charging
// No reply: the pad is off (the receiver stays enumerated).
void PollMojhon(PollContext& ctx) {
    constexpr USHORT kVid = 0xE2B7, kPid = 0x122C;
    if (ctx.IsClaimed(kVid, kPid)) return;
    auto colls = ctx.Find(kVid, kPid, [](const HidColl& c) { return c.page() == 0xFFAB && c.inLen() == 65 && c.outLen() == 65; });
    if (colls.empty()) return;
    HidDev d;
    if (!d.Open(*colls[0])) return;
    DeviceObservation o;
    o.identity.source = DeviceSource::Builtin;
    o.identity.vid = kVid;
    o.identity.pid = kPid;
    o.identity.legacyKey = L"mojhon:122c";
    o.name = L"MOJHON gamepad";
    o.kind = DeviceKind::Gamepad;
    o.via = L"2.4 GHz receiver";
    o.graceSec = 300;
    o.connected = false;
    AskHid(d, { 0x00, 0xA5, 0x04, 0x04, 0xAD }, 800, [&](const std::vector<BYTE>& r) {
        if (r.size() < 2) return false;
        size_t len = r[1];
        if (r[0] != 0xA5 || len < 5 || len > r.size() || r[2] != 0x04 || r[3] > 100) return false;
        BYTE sum = 0;
        for (size_t i = 0; i + 1 < len; i++) sum = (BYTE)(sum + r[i]);
        if (sum != r[len - 1]) return false;
        o.percent = r[3];
        o.charging = len > 5 && r[4] == 0x01;
        o.connected = true;
        return true;
    });
    ctx.Add(o);
    ctx.Claim(kVid, kPid);
}
