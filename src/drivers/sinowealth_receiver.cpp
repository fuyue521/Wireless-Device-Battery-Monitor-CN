// Protocol reference (OpenMouse-Project mouse-protocol):
//   https://github.com/OpenMouse-Project/mouse-protocol/blob/main/docs/redragon-m690-pro-testing.md
// CN behavior follows the upstream 2c90c5c precedents:
//   src/drivers/sinowealth_receiver.cpp and tests/sinowealth_receiver_test.cpp.
// Those notes record the short reports on an M690 Pro and a check on an M602-KS. That is upstream
// evidence only: CN is 未实机验证 (not tested on hardware). The two read-only feature commands are
// 05 80 for the receiver link and 05 90 for the battery; neither changes device settings.
#include "drivers.h"

namespace {

constexpr USHORT kVid = 0x258A;
constexpr USHORT kPid = 0x002F;
constexpr BYTE kReportId = 0x05;
constexpr BYTE kLinkQuery = 0x80;
constexpr BYTE kBatteryQuery = 0x90;
constexpr BYTE kLinkOk = 0x01;
constexpr BYTE kBatteryMarker = 0x11;
constexpr DWORD kReplyWaitMs = 100;
// One absolute budget covers open, both exchanges, both fixed waits and cleanup. SetFeature and
// GetFeature have no timeout argument, but hid.cpp bounds each control transfer at 1000 ms.
constexpr ULONGLONG kBudgetMs = 4000;
constexpr ULONGLONG kControlWorstMs = 1000;
constexpr ULONGLONG kCleanupReserveMs = 100;

ULONGLONG RemainingMs(ULONGLONG deadline) {
    const ULONGLONG now = GetTickCount64();
    return now < deadline ? deadline - now : 0;
}

bool Query(HidDev& device, BYTE command, std::vector<BYTE>& reply, ULONGLONG deadline) {
    // Do not start a SetFeature unless its bounded worst case, the required wait, the following
    // GetFeature and a cleanup reserve can all fit. The wait is never used as the transfer timeout.
    if (RemainingMs(deadline) < kControlWorstMs + kReplyWaitMs + kControlWorstMs + kCleanupReserveMs) return false;
    std::vector<BYTE> request(8, 0);
    request[0] = kReportId;
    request[1] = command;
    if (!device.SetFeature(request)) return false;

    // Reserve the reply wait and its following worst-case GetFeature before sleeping.
    if (RemainingMs(deadline) < kReplyWaitMs + kControlWorstMs + kCleanupReserveMs) return false;
    Sleep(kReplyWaitMs);
    if (RemainingMs(deadline) < kControlWorstMs + kCleanupReserveMs) return false;
    if (!device.GetFeature(kReportId, reply)) return false;
    return reply.size() == 8 && reply[0] == kReportId && reply[1] == command;
}

}  // namespace

void PollSinowealthReceiver(PollContext& ctx) {
    if (ctx.IsClaimed(kVid, kPid)) return;
    for (const HidColl* c : ctx.Find(kVid, kPid, [](const HidColl& c) {
             return c.iface == 1 && c.page() == 0xFF00 && c.usage() == 0x0001 && c.featLen() == 8 &&
                    c.inLen() == 0 && c.outLen() == 0;
         })) {
        if (ctx.IsInstanceClaimed(*c)) continue;

        // One deadline per matched collection, set before the zero-access open. A slow open,
        // control call or wait consumes this same budget; it is never restarted for the second query.
        const ULONGLONG deadline = GetTickCount64() + kBudgetMs;
        HidDev device;
        if (!device.OpenFeatureOnly(*c)) continue;

        std::vector<BYTE> reply;
        if (!Query(device, kLinkQuery, reply, deadline) || reply[2] != kLinkOk) continue;
        if (!Query(device, kBatteryQuery, reply, deadline) || reply[2] != kBatteryMarker || reply[3] > 100) continue;

        DeviceObservation observation;
        observation.identity.source = DeviceSource::Builtin;
        observation.identity.vid = kVid;
        observation.identity.pid = kPid;
        observation.name = L"Sinowealth wireless mouse";
        observation.kind = DeviceKind::Mouse;
        observation.via = L"2.4 GHz receiver";
        observation.percent = reply[3];
        observation.graceSec = 0;
        ctx.Add(observation, c->path);
        ctx.Claim(kVid, kPid);
        break;
    }
}
