// VGN OMNISOUND (ZHOUTING) headset on its 2.4 GHz receiver (372E:10BB), control collection
// 000C:0001 (input report length >= 3, output report length >= 63; report ID 0x55).
//
// Protocol source: VGN V HUB 4.0.8 renderer bundle, HdServe.getBattery (pid 4283 branch of
// ReadHidBuffer): the battery read is output report 0x55 with payload 0x65 0x01 (everything else
// zero). The reply is an input report starting with report ID 0x55, then 0x65, then the real
// percentage; an unnumbered reply (0x65, percentage) is accepted too. V HUB forces charging = false
// for this dongle: no charging bit is known and 100% is not treated as full.
// Precedent only (not a CN hardware verification): upstream commit 2c90c5c src/drivers/vgn.cpp and
// tests/vgn_driver_test.cpp. The wired variant and Siren V2 share the frame shape in V HUB but are
// not enabled here. This is the only request and it is read-only: it does not change configuration,
// lighting or mode, so no other request is sent (not even for the name or compatibility).
// 未实机验证 / not verified on hardware in CN.
//
// Budget (cooperative, not a real-time hard guarantee): one deadline of 4000 ms per matching
// collection is taken before Open. The exchange (output control send wait, first reply wait and
// continued listening after unrelated notifications) takes its waiting timeouts from one origin and
// at most 800 ms, capped by the overall deadline. SetOutputAndReadBounded is given only that
// remaining exchange budget and takes its send wait and first read wait from it; continued Read
// calls use the same exchangeEnd and never get a fresh window. Every timeout argument is positive
// and is only the time left in the same budget; unrelated frames, parse failures and timeouts do
// not reset it. As with the existing HID primitives, cancel/reap after CancelIoEx
// (GetOverlappedResult(TRUE)), synchronously completing IOCTLs, OS scheduling and HidProduct's
// CreateFile/Close cannot be pre-empted, so the wall clock can exceed the budget when the driver or
// OS stalls. HidProduct uses the existing 1000 ms cooperative control bound and has no timeout
// argument, so it is only called when at least 1050 ms of the overall budget remain; otherwise the
// already known fallback name is used.
#include "drivers.h"

namespace {

constexpr USHORT kVgnVid = 0x372E;
constexpr USHORT kZhouWirelessPid = 0x10BB;
constexpr USHORT kControlPage = 0x000C;
constexpr USHORT kControlUsage = 0x0001;
constexpr BYTE kReportId = 0x55;
constexpr BYTE kReadBattery = 0x65;
constexpr ULONGLONG kOverallBudgetMs = 4000;
constexpr ULONGLONG kExchangeBudgetMs = 800;
constexpr LONGLONG kNameQueryReserveMs = 1050;  // HidProduct's bounded control transfer is 1000 ms
const wchar_t* const kFallbackName = L"VGN OMNISOUND (ZHOUTING)";

enum class BatteryReply { None, Valid, Invalid };

// Numbered reply: [0] report ID 0x55, [1] 0x65, [2] percentage.
// Unnumbered reply (HidDev::Read already dropped the leading 0 report ID): [0] 0x65, [1] percentage.
// A target frame with a percentage above 100 is Invalid for the whole round and is never clamped.
BatteryReply ParseBattery(const std::vector<BYTE>& reply, int& percent) {
    if (reply.size() >= 3 && reply[0] == kReportId && reply[1] == kReadBattery) {
        percent = reply[2];
        return percent <= 100 ? BatteryReply::Valid : BatteryReply::Invalid;
    }
    if (reply.size() >= 2 && reply[0] == kReadBattery) {
        percent = reply[1];
        return percent <= 100 ? BatteryReply::Valid : BatteryReply::Invalid;
    }
    return BatteryReply::None;
}

int RemainingMs(ULONGLONG end) {
    const LONGLONG left = (LONGLONG)end - (LONGLONG)GetTickCount64();
    return left > 0 ? (int)left : 0;
}

// False for every failed or invalid exchange; `percent` is only meaningful on true.
bool QueryBattery(HidDev& d, ULONGLONG overallDeadline, int& percent) {
    // The exchange phase (output control send, first reply wait and continued listening) gets one
    // origin and at most 800 ms from it, never more than what is left of the overall 4000 ms budget
    // (open/flush are already paid for out of that same deadline).
    ULONGLONG exchangeEnd = GetTickCount64() + kExchangeBudgetMs;
    if (exchangeEnd > overallDeadline) exchangeEnd = overallDeadline;
    const int exchangeBudget = RemainingMs(exchangeEnd);
    if (exchangeBudget <= 0) return false;

    std::vector<BYTE> reply;
    // One read-only request: report ID 0x55, payload 0x65 0x01. The collection has no interrupt OUT
    // pipe, so it goes out with HidD_SetOutputReport and the first reply comes back from the same
    // call. SetOutputAndReadBounded takes its send wait and first read wait from this one remaining
    // exchange budget, so a slow send cannot extend the 800 ms waiting origin (non-pre-emptible
    // completion/cancel reap can still delay return; see the header). It is never sent again, not
    // even after an unrelated frame or a timeout.
    if (d.SetOutputAndReadBounded({ kReportId, kReadBattery, 0x01 }, reply, exchangeBudget) < 0) return false;
    BatteryReply state = ParseBattery(reply, percent);
    if (state == BatteryReply::Invalid) return false;
    if (state == BatteryReply::Valid) return true;

    // Continue listening in the same exchange budget for the battery frame that may sit behind
    // unrelated notifications. A confirmed out-of-range target frame ends the round at once; a
    // timed-out or failed Read ends this collection's attempt.
    for (;;) {
        const int left = RemainingMs(exchangeEnd);
        if (left <= 0) return false;
        if (d.Read(reply, left) < 0) return false;
        state = ParseBattery(reply, percent);
        if (state == BatteryReply::Invalid) return false;
        if (state == BatteryReply::Valid) return true;
    }
}

}  // namespace

void PollVgn(PollContext& ctx) {
    if (ctx.IsClaimed(kVgnVid, kZhouWirelessPid)) return;
    for (const HidColl* c : ctx.Find(kVgnVid, kZhouWirelessPid, [](const HidColl& h) {
             return h.page() == kControlPage && h.usage() == kControlUsage && h.inLen() >= 3 && h.outLen() >= 63;
         })) {
        if (ctx.IsInstanceClaimed(*c)) continue;
        // One absolute deadline for this matching collection, started before its first device operation.
        const ULONGLONG deadline = GetTickCount64() + kOverallBudgetMs;

        HidDev d;
        if (!d.Open(*c)) continue;
        // Open is a non-pre-emptible device operation: if it used up the whole overall budget, do
        // not issue the untimed Flush or anything else for this collection.
        if (RemainingMs(deadline) <= 0) continue;
        d.Flush();

        int percent = 0;
        if (!QueryBattery(d, deadline, percent)) continue;

        DeviceObservation o;
        o.identity.source = DeviceSource::Builtin;
        o.identity.vid = kVgnVid;
        o.identity.pid = kZhouWirelessPid;
        o.kind = DeviceKind::Headset;
        o.via = L"2.4 GHz receiver";
        o.percent = percent;
        // No charging bit is known: charging and full stay false, even at 100%.
        o.graceSec = 1800;  // keep the last reading dimmed while the headset is asleep
        o.name = kFallbackName;
        // HidProduct is another HID control transfer, bounded by 1000 ms but without a timeout
        // argument. Only query it after a valid reading and only when the remaining overall budget
        // can pay for it; otherwise keep the fallback name without exceeding the deadline.
        if ((LONGLONG)deadline - (LONGLONG)GetTickCount64() >= kNameQueryReserveMs) {
            const std::wstring product = HidProduct(*c);
            if (!product.empty()) o.name = product;
        }
        ctx.Add(o, c->path);
        ctx.Claim(kVgnVid, kZhouWirelessPid);
        return;
    }
}
