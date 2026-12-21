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
// Budget: one absolute deadline of 4000 ms per matching collection is taken before Open. The whole
// exchange (the first read wait and the continued listening after unrelated notifications) shares
// one origin and at most 800 ms, capped by the overall deadline. HidDev::SetOutputAndRead first
// sends the output report through a control transfer bounded by 1000 ms (kCtrlTimeoutMs in hid.cpp)
// and only then waits up to its timeout argument, so the first read wait is additionally capped by
// overallDeadline - 1000 ms: the bounded send and the wait stay inside the same 4000 ms deadline.
// Every timeout argument is positive and is only the time left in that same budget; unrelated
// frames, parse failures and timeouts do not reset it. HidProduct is another control transfer
// bounded internally by 1000 ms and has no timeout argument, so it is only called when at least
// 1050 ms of the overall budget remain; otherwise the already known fallback name is used.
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
constexpr ULONGLONG kSendControlMaxMs = 1000;  // HidDev::SetOutputAndRead's SET_OUTPUT_REPORT ioctl bound (hid.cpp kCtrlTimeoutMs)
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
    // The exchange phase gets at most 800 ms from this point, never more than what is left of the
    // overall 4000 ms budget (open/flush are already paid for out of that same deadline).
    ULONGLONG exchangeEnd = GetTickCount64() + kExchangeBudgetMs;
    if (exchangeEnd > overallDeadline) exchangeEnd = overallDeadline;

    // HidDev::SetOutputAndRead sends the output report through its own control transfer bounded by
    // 1000 ms and only afterwards waits up to `timeoutMs` for the first input report. Reserve that
    // full bounded send out of the same overall deadline before choosing the first read wait, so
    // send + wait cannot push the call past the 4000 ms deadline even after a slow Open/Flush.
    const ULONGLONG sendGuardEnd = overallDeadline > kSendControlMaxMs ? overallDeadline - kSendControlMaxMs : 0;
    const ULONGLONG firstWaitEnd = exchangeEnd < sendGuardEnd ? exchangeEnd : sendGuardEnd;
    const int firstWait = RemainingMs(firstWaitEnd);
    if (firstWait <= 0) return false;

    std::vector<BYTE> reply;
    // One read-only request: report ID 0x55, payload 0x65 0x01. The collection has no interrupt OUT
    // pipe, so it goes out with HidD_SetOutputReport and the first reply comes back from the same
    // call. It is never sent again, not even after an unrelated frame or a timeout.
    if (d.SetOutputAndRead({ kReportId, kReadBattery, 0x01 }, reply, firstWait) < 0) return false;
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
