// DAREU 2.4 GHz receiver 260D:0037 (PID 0037), the newer "TG" protocol used by dr.dareu.com.
// Protocol verified on hardware 2026-12-02 (read the keyboard battery as a percentage, matching the
// official web driver: 27% vs 27%). The collection filter, the single TargetId 0x10 and the 3 x 15 ms
// read window in this file were tightened after review and are NOT yet verified on hardware: if the
// level never appears on a real receiver, raise kReadAttempts/kReadGapMs before widening the filter.
//
// Protocol (reverse engineered from https://dr.dareu.com/js/device/tgdevice.js, v1.3.26):
//   * 65-byte feature report on the IF with FeatureReportByteLength == 65 (USB interface 3,
//     usage page 0x000C / usage 0x0001). Report id 0 (unnumbered).
//   * GetBatteryStatus request (64-byte payload after the report-id byte):
//       [0] = TargetId (paired sub-device; (index+1)<<4, so 0x10 for the first one)
//       [1] = HDR_SIZE  = 3
//       [2] = HDR_CLASS = CMD_CLASS.CLASS_POWER (7)
//       [3] = HDR_CMD   = PWR_CMD_BAT_STATUS(0) | GET_CMD(0x80) = 0x80
//       [4..] = 0
//   * Reply: data[0] (first payload byte) low nibble == 2 marks a valid response;
//       payload[6] = status, payload[7] = level (percent), payload[8] = max level (100),
//       payload[9] = critical flag. With hid.h's GetFeature (out[0] = report id) these are
//       out[1] (&0x0F == 2), out[7]/out[8]/out[9]/out[10].
//   * The receiver does not strictly validate TargetId for this GET, so 0x10 (the first paired
//     sub-device) is enough; no device writes, no DFU/vendor commands are used.
// A receiver exposes one such collection, and two receivers of this model are two separate HID
// devices, so every receiver is polled and reported on its own. The second paired sub-device behind
// one receiver is still not polled (existing single-sub-device behavior).
#include "drivers.h"

#include <cwctype>

namespace {

// One absolute deadline per receiver, checked before every HID call. HidDev bounds a single
// transfer at 1000 ms (hid.cpp's kCtrlTimeoutMs) and a transfer already in flight cannot be
// shortened from here, so this budget bounds everything except that one call: a receiver that never
// answers costs one timeout, and its loop stops 600 ms (plus at most one 1000 ms call and one 15 ms
// gap) after it starts. A warm feature transfer on this machine measures 8-55 ms, so the healthy
// round trip is two such transfers.
constexpr ULONGLONG kPollBudgetMs = 600;
constexpr int kReadAttempts = 3;  // GetFeature reads per request
constexpr int kReadGapMs = 15;    // gap before each read, so an idling keyboard can wake up

// Identifies the receiver a HID collection belongs to. A Windows path looks like
//   \\?\hid#vid_260d&pid_0037&mi_03&col01#7&2a2b3c4d&0&0000#{guid}
// and the collections of one interface differ only in "&colNN" and the last "&NNNN" of the
// instance part. Paths of another shape (e.g. /dev/hidrawN on Linux) already name one device.
std::wstring DeviceKey(const std::wstring& path) {
    std::wstring p = path;
    for (auto& ch : p) ch = (wchar_t)towlower(ch);
    size_t a = p.find(L'#');
    size_t b = a == std::wstring::npos ? a : p.find(L'#', a + 1);
    size_t e = b == std::wstring::npos ? b : p.find(L'#', b + 1);
    if (e == std::wstring::npos) return p;
    std::wstring hw = p.substr(a + 1, b - a - 1), inst = p.substr(b + 1, e - b - 1);
    size_t col = hw.find(L"&col");
    if (col != std::wstring::npos) hw.erase(col, 6);
    size_t amp = inst.rfind(L'&');
    if (amp != std::wstring::npos) inst.erase(amp);
    return hw + L"#" + inst;
}

std::vector<std::vector<const HidColl*>> GroupByDevice(const std::vector<const HidColl*>& colls,
                                                       std::vector<std::wstring>& order) {
    std::vector<std::vector<const HidColl*>> groups;
    for (const HidColl* c : colls) {
        const std::wstring key = DeviceKey(c->path);
        size_t i = 0;
        while (i < order.size() && order[i] != key) i++;
        if (i == order.size()) {
            order.push_back(key);
            groups.push_back({});
        }
        groups[i].push_back(c);
    }
    return groups;
}

}  // namespace

void PollDareu0037(PollContext& ctx) {
    const USHORT vid = 0x260D, pid = 0x0037;

    // The battery GET lives on interface 3, usage page 0x000C / usage 0x0001, 65-byte feature
    // report. Matching the length alone would also probe any other 65-byte feature collection the
    // same PID exposes, i.e. talk to a collection whose protocol we do not know.
    auto feats = ctx.Find(vid, pid, [](const HidColl& c) {
        return c.iface == 3 && c.page() == 0x0C && c.usage() == 0x01 && c.featLen() == 65;
    });
    if (feats.empty()) return;

    std::vector<std::wstring> order;
    auto groups = GroupByDevice(feats, order);
    bool emitted = false;
    for (size_t g = 0; g < groups.size(); g++) {
        const std::wstring& instance = order[g];
        if (!instance.empty() && ctx.IsInstanceClaimed(instance)) continue;
        const ULONGLONG deadline = GetTickCount64() + kPollBudgetMs;
        auto left = [&]() { return (LONGLONG)(deadline - GetTickCount64()); };

        int percent = -1;
        for (const HidColl* c : groups[g]) {
            if (left() <= 0) break;
            HidDev d;
            if (!d.OpenFeatureOnly(*c)) continue;

            std::vector<BYTE> req(65, 0);
            req[0] = 0;     // report id (unnumbered)
            req[1] = 0x10;  // HDR_STATUS = TargetId of the first paired sub-device
            req[2] = 3;     // HDR_SIZE
            req[3] = 7;     // HDR_CLASS = CLASS_POWER
            req[4] = 0x80;  // HDR_COMMAND = GET_CMD | PWR_CMD_BAT_STATUS
            if (!d.SetFeature(req)) continue;

            // An idling keyboard may need a moment before the receiver can fetch its level: three
            // reads 15 ms apart cover that, instead of one long window of retries that each cost a
            // timeout.
            std::vector<BYTE> resp;
            for (int i = 0; i < kReadAttempts && left() > 0; i++) {
                Sleep(kReadGapMs);
                if (!d.GetFeature(0, resp) || resp.size() < 11) continue;
                if ((resp[1] & 0x0F) != 2) continue;  // valid-response marker
                const BYTE level = resp[8];           // percent
                const BYTE maxLv = resp[9];           // normally 100
                if (level > 100 || maxLv == 0) continue;
                percent = (maxLv == 100) ? level : Clamp100((int)level * 100 / maxLv);
                break;
            }
            if (percent >= 0) break;
        }
        // No answer this round: report nothing rather than a cached level. A cache keyed by vendor
        // and product id is shared by every receiver of this model (two of them overwrite each
        // other, and unplugging one wipes the other's value) and it would show a ten-minute-old
        // reading as current. graceSec is what keeps the last value on screen through a transient
        // miss, for every driver.
        if (percent < 0) continue;

        DeviceObservation o;
        o.identity.source = DeviceSource::Builtin;
        o.identity.vid = vid;
        o.identity.pid = pid;
        o.identity.instance = instance;
        o.identity.legacyKey = L"dareu:" + Hex4(vid) + L":" + Hex4(pid);
        o.name = L"DAREU keyboard (2.4 GHz)";
        o.kind = DeviceKind::Keyboard;
        o.via = L"2.4 GHz receiver";
        o.percent = percent;
        o.graceSec = 600;  // the dongle stops answering while the keyboard sleeps
        ctx.Add(o, instance);
        emitted = true;
    }
    if (emitted) ctx.Claim(vid, pid);  // keep legacy fallbacks from probing this product again
}
