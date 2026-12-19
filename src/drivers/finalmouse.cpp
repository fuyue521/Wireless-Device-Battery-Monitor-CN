// Finalmouse UltralightX (ULX) and Starlight X (SLX) on their 2.4 GHz dongles (VID 361D).
// Protocol from xpanel, Finalmouse's web configurator, as ported by:
//  * OpenMouse mouse-protocol (src/finalmouse/index.ts, src/drivers/finalmouse/hid.ts):
//    https://github.com/OpenMouse-Project/mouse-protocol
//  * FinalmousePollingRateSwitcher (shared/FinalmouseHid.cs, used with a ULX dongle):
//    https://github.com/xBambooz/FinalmousePollingRateSwitcher
//
// Frames on the vendor collection (usage page FF00), zero-padded to the report length:
//   [report id][inner length = 2 + n][0x80 | command][n][n payload bytes]
// A write with an empty payload is a GET; replies come back as input reports with the plain command.
//  * ULX dongle 0100 (FF00:0001): output report 04, replies on input report 05.
//  * SLX dongles 0300 / 0301 (FF00, usage not pinned down): output report 01, replies on input 02.
//    OpenMouse inferred these report ids from xpanel; battery readings through them are confirmed on
//    Starlight X hardware, as on the UltralightX.
// Only GETs are sent: the read xpanel starts with (ULX lift-off 21, SLX profile roster 57), then
// wake/all (96), which makes the dongle push its status burst. From that burst:
//  * 5:  battery voltage, mV u16 LE, mapped with xpanel's calibration curve
//  * 38: state of charge [percent][mV u16 LE] (preferred when present)
//  * 37: charging state (1 = charging)
//  * 36: link state (0 = no link to the mouse; xpanel clears the RSSI then)
// The mouse on its own cable (361D:0102, 0310, 0311) is not covered: its report ids are not known.
// Each dongle is a separate HID device: candidate collections are grouped by device, so two dongles
// of one model are polled and reported on their own while several candidate usages of one dongle
// still count as one device.
#include "drivers.h"

#include <algorithm>
#include <cmath>
#include <cwctype>

namespace {

constexpr USHORT kVid = 0x361D;
constexpr BYTE kVoltage = 5, kLink = 36, kCharging = 37, kStateOfCharge = 38, kWakeAll = 96;

struct Model {
    USHORT pid;
    const wchar_t* name;
    bool slx;
    BYTE outId, inId;  // vendor output / input report ids
    BYTE firstGet;     // the read xpanel sends before wake/all
};
const Model kModels[] = {
    { 0x0100, L"Finalmouse UltralightX", false, 0x04, 0x05, 21 },
    { 0x0300, L"Finalmouse Starlight X", true, 0x01, 0x02, 57 },
    { 0x0301, L"Finalmouse Starlight X", true, 0x01, 0x02, 57 },
};

// Identifies the dongle a HID collection belongs to. A Windows path looks like
//   \\?\hid#vid_361d&pid_0100&mi_01&col01#7&2a2b3c4d&0&0000#{guid}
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

// xpanel's voltage curve: linear between the calibration points, rounded to the nearest percent.
int PercentFromMillivolts(int mv) {
    static const int kMv[] = { 3000, 3620, 3660, 3740, 3880, 4170, 4380 };
    static const double kPct[] = { 0.2, 5, 10, 25, 50, 75, 100 };
    if (mv <= kMv[0]) return 0;
    for (size_t i = 1; i < sizeof(kMv) / sizeof(kMv[0]); ++i) {
        if (mv > kMv[i]) continue;
        double f = double(mv - kMv[i - 1]) / (kMv[i] - kMv[i - 1]);
        return (int)std::floor(kPct[i - 1] + (kPct[i] - kPct[i - 1]) * f + 0.5);
    }
    return 100;
}

struct Status {
    int soc = -1;       // state of charge, percent
    int mv = 0;         // battery voltage
    int charging = -1;  // -1 = not reported
    int link = -1;
};

bool ValidMillivolts(int mv) { return mv > 0 && mv < 5000; }

void Decode(const std::vector<BYTE>& r, BYTE inId, Status& st) {
    if (r.size() < 4 || r[0] != inId) return;
    size_t inner = std::min<size_t>(r[1], r.size() - 2);
    if (inner < 2) return;
    size_t n = std::min<size_t>(r[3], inner - 2);
    const BYTE* p = r.data() + 4;
    switch (r[2]) {
    case kVoltage:
        if (n >= 2 && ValidMillivolts(p[0] | p[1] << 8)) st.mv = p[0] | p[1] << 8;
        break;
    case kStateOfCharge:
        if (n >= 3 && p[0] <= 100) {
            st.soc = p[0];
            if (ValidMillivolts(p[1] | p[2] << 8)) st.mv = p[1] | p[2] << 8;
        }
        break;
    case kCharging:
        if (n >= 1) st.charging = p[0];
        break;
    case kLink:
        if (n >= 1) st.link = p[0];
        break;
    }
}

bool Get(HidDev& d, BYTE reportId, BYTE command) {
    return d.Write({ reportId, 2, (BYTE)(0x80 | command), 0 });
}

bool Query(HidDev& d, const Model& m, Status& st) {
    if (!Get(d, m.outId, m.firstGet) || !Get(d, m.outId, kWakeAll)) return false;
    // xpanel waits up to 1 s for the burst. Once the level is in, the charging state normally follows
    // within the same burst, so only wait briefly for it. The SLX's own percentage (38) is preferred
    // over its voltage, so keep waiting for it there.
    ULONGLONG end = GetTickCount64() + 1000;
    bool shortened = false;
    for (;;) {
        bool level = st.soc >= 0 || (!m.slx && st.mv > 0);
        if (level && st.charging >= 0) break;
        if (level && !shortened) {
            end = std::min(end, GetTickCount64() + 150);
            shortened = true;
        }
        int left = (int)((LONGLONG)end - (LONGLONG)GetTickCount64());
        std::vector<BYTE> r;
        if (left <= 0 || d.Read(r, left) < 0) break;
        Decode(r, m.inId, st);
    }
    return true;
}

}  // namespace

void PollFinalmouse(PollContext& ctx) {
    for (const Model& m : kModels) {
        auto colls = ctx.Find(kVid, m.pid, [&m](const HidColl& c) {
            return c.page() == 0xFF00 && (m.slx || c.usage() == 1) && c.inLen() >= 4 && c.outLen() >= 4;
        });
        std::vector<std::wstring> order;
        auto groups = GroupByDevice(colls, order);
        bool emitted = false;
        for (size_t g = 0; g < groups.size(); g++) {
            const std::wstring& instance = order[g];
            if (!instance.empty() && ctx.IsInstanceClaimed(instance)) continue;
            // The SLX vendor usage is not known; try usage 1 (the ULX one) first.
            std::vector<const HidColl*> candidates = groups[g];
            std::stable_sort(candidates.begin(), candidates.end(), [](const HidColl* a, const HidColl* b) {
                return (a->usage() == 1) > (b->usage() == 1);
            });
            for (const HidColl* c : candidates) {
                HidDev d;
                if (!d.Open(*c)) continue;
                Status st;
                if (!Query(d, m, st)) continue;
                DeviceObservation o;
                if (st.soc >= 0) {
                    o.percent = st.soc;
                } else if (st.mv > 0) {
                    o.percent = PercentFromMillivolts(st.mv);
                } else if (st.link == 0) {
                    o.asleep = true;  // the dongle answered, the mouse is asleep or off: keep the last value
                } else {
                    continue;  // no answer: the UI keeps the last reading dimmed during the grace period
                }
                o.identity.source = DeviceSource::Builtin;
                o.identity.vid = kVid;
                o.identity.pid = m.pid;
                o.identity.instance = instance;
                o.identity.legacyKey = L"finalmouse:" + Hex4(m.pid);
                o.name = m.name;
                o.kind = DeviceKind::Mouse;
                o.via = L"2.4 GHz receiver";
                o.millivolts = st.mv;
                o.charging = st.charging == 1;
                o.graceSec = 1800;
                ctx.Add(o, instance);
                emitted = true;
                break;
            }
        }
        if (emitted) ctx.Claim(kVid, m.pid);  // keep legacy fallbacks from probing this dongle again
    }
}
