// HyperX wireless headsets and Pulsefire Haste 2 mice (HP VID 03F0, older Kingston VID 0951).
// Protocols: Pulsefire Haste 2 Core Wireless (03F0:0AB5) and Haste 2 Wireless (03F0:0F98) verified on hardware,
// see HasteWireless;
// Cloud III Wireless verified on hardware (03F0:0C9D) and github.com/Medprj/HyperXWM;
// Cloud III S from github.com/LennardKittner/HyperHeadset; Cloud Stinger Core from
// github.com/davidsantanaalves/HyperBatteryMonitor (also Cloud Core Wireless DTS 0951:173F, verified on hardware);
// the others follow github.com/Sapd/HeadsetControl.
// Each headset/dongle is a separate HID device, so two devices of one model are polled and reported
// on their own. The Haste 2 power-on settle window is tracked per device instance.
#include "drivers.h"

#include <cmath>
#include <cwctype>
#include <map>

namespace {

// Writes `req` and returns the first input report accepted by `match` within `timeoutMs`.
template <class Match>
bool Query(HidDev& d, const std::vector<BYTE>& req, std::vector<BYTE>& resp, int timeoutMs, Match match) {
    if (!d.Write(req)) return false;
    ULONGLONG end = GetTickCount64() + timeoutMs;
    for (;;) {
        int left = (int)((LONGLONG)end - (LONGLONG)GetTickCount64());
        if (left <= 0 || d.Read(resp, left) < 0) return false;
        if (match(resp)) return true;
    }
}

// Identifies the headset/dongle a HID collection belongs to. A Windows path looks like
//   \\?\hid#vid_03f0&pid_0f98&mi_02&col01#7&2a2b3c4d&0&0000#{guid}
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

// Shared identity of every HyperX model; the caller adds the instance hint.
void Init(DeviceObservation& o, const HidColl& c, const wchar_t* name) {
    o = DeviceObservation{};
    o.identity.source = DeviceSource::Builtin;
    o.identity.vid = c.vid;
    o.identity.pid = c.pid;
    o.identity.legacyKey = L"hyperx:" + Hex4(c.pid);
    o.name = name;
    o.kind = DeviceKind::Headset;
    o.via = L"2.4 GHz receiver";
}

// Cloud III Wireless: report 66 <cmd>; 82 -> [2] connected, 8A -> [2] charging, 89 -> [2..3] mV, [4] %.
bool Cloud3(const HidColl& c, DeviceObservation& o) {
    HidDev d;
    if (!d.Open(c)) return false;
    auto q = [&](BYTE cmd, std::vector<BYTE>& r) {
        return Query(d, { 0x66, cmd }, r, 800, [cmd](const std::vector<BYTE>& r) { return r.size() >= 5 && r[0] == 0x66 && r[1] == cmd; });
    };
    std::vector<BYTE> r;
    if (!q(0x82, r)) return false;
    Init(o, c, (c.pid == 0x069F || c.pid == 0x0995) ? L"HyperX Cloud II Core Wireless" : L"HyperX Cloud III Wireless");
    o.connected = r[2] != 0;
    if (o.connected) {
        if (q(0x8A, r)) o.charging = r[2] == 1;
        if (q(0x89, r) && r[4] <= 100) { o.percent = r[4]; o.millivolts = (r[2] << 8) | r[3]; }
    }
    return true;
}

// Cloud II Wireless (HP): report 06 FF BB <cmd>; 02 -> [7] %, 03 -> [4] charging.
bool Cloud2(const HidColl& c, DeviceObservation& o) {
    HidDev d;
    if (!d.Open(c)) return false;
    auto q = [&](BYTE cmd, std::vector<BYTE>& r) {
        return Query(d, { 0x06, 0xFF, 0xBB, cmd }, r, 1000,
                     [cmd](const std::vector<BYTE>& r) { return r.size() >= 8 && r[0] == 0x06 && r[1] == 0xFF && r[2] == 0xBB && r[3] == cmd; });
    };
    std::vector<BYTE> r;
    if (!q(0x02, r) || r[7] > 100) return false;
    Init(o, c, L"HyperX Cloud II Wireless");
    o.percent = r[7];
    o.millivolts = (r[5] << 8) | r[6];
    if (q(0x03, r)) o.charging = r[4] == 1;
    return true;
}

// Cloud II Wireless (Kingston 0951:1718): fixed 62-byte frame, reply 0B 00 BB <cmd>.
bool Cloud2Kingston(const HidColl& c, DeviceObservation& o) {
    HidDev d;
    if (!d.Open(c)) return false;
    auto q = [&](BYTE cmd, std::vector<BYTE>& r) {
        std::vector<BYTE> req = { 0x06, 0x00, 0x02, 0x00, 0x9A, 0x00, 0x00, 0x68, 0x4A, 0x8E, 0x0A, 0x00, 0x00, 0x00, 0xBB, cmd, 0x00 };
        return Query(d, req, r, 1000, [cmd](const std::vector<BYTE>& r) { return r.size() >= 8 && r[0] == 0x0B && r[2] == 0xBB && r[3] == cmd; });
    };
    std::vector<BYTE> r;
    if (!q(0x02, r) || r[7] > 100) return false;
    Init(o, c, L"HyperX Cloud II Wireless");
    o.percent = r[7];
    if (q(0x03, r)) o.charging = r[4] == 1;
    return true;
}

// Cloud Alpha Wireless: 21 BB <cmd>; 03 -> [3]==1 offline, 0C -> [3]==1 charging, 0B -> [3] %.
bool CloudAlpha(const HidColl& c, DeviceObservation& o) {
    HidDev d;
    if (!d.Open(c)) return false;
    auto q = [&](BYTE cmd, std::vector<BYTE>& r) {
        return Query(d, { 0x21, 0xBB, cmd }, r, 1000, [cmd](const std::vector<BYTE>& r) { return r.size() >= 4 && r[0] == 0x21 && r[2] == cmd; });
    };
    std::vector<BYTE> r;
    if (!q(0x03, r)) return false;
    Init(o, c, L"HyperX Cloud Alpha Wireless");
    o.connected = r[3] != 0x01;
    if (!o.connected) return true;
    if (q(0x0C, r)) o.charging = r[3] == 0x01;
    if (q(0x0B, r) && r[3] <= 100) o.percent = r[3];
    return true;
}

// Cloud Alpha 2 Wireless: [cmd][sub]; reply [cmd+1][sub]...; 52 01 -> [2] connected, 50 02 -> [2] %, [3] charging.
bool CloudAlpha2(const HidColl& c, DeviceObservation& o) {
    HidDev d;
    if (!d.Open(c)) return false;
    auto q = [&](BYTE cmd, BYTE sub, std::vector<BYTE>& r) {
        return Query(d, { cmd, sub }, r, 1000, [cmd, sub](const std::vector<BYTE>& r) { return r.size() >= 8 && r[0] == cmd + 1 && r[1] == sub; });
    };
    std::vector<BYTE> r;
    if (!q(0x52, 0x01, r)) return false;
    Init(o, c, L"HyperX Cloud Alpha 2 Wireless");
    o.connected = r[2] != 0;
    if (o.connected && q(0x50, 0x02, r) && r[2] <= 100) {
        o.percent = r[2];
        o.charging = r[3] == 0x01;
        o.millivolts = r[6] | (r[7] << 8);
    }
    return true;
}

// Pulsefire Haste 2 (Core) Wireless: NGENUITY's read-only battery query, the same 52 01 / 50 02 pair as
// Cloud Alpha 2, on the dongle's vendor collection (interface 2). 64-byte reports.
// From github.com/PMarinov1994/ngenuity-linux-cli (Haste 2 Wireless). Verified on a Core Wireless (03F0:0AB5) and on
// a Haste 2 Wireless (03F0:0F98, MI_02 FF00:0001, 64-byte reports; level matched NGENUITY, PR #312 by uzumakiprime);
// the 0D97 dongle is untested. Protocol notes: docs/hyperx_haste_2.md.
bool HasteWireless(const HidColl& c, DeviceObservation& o) {
    HidDev d;
    if (!d.Open(c)) return false;
    auto q = [&](BYTE cmd, BYTE sub, std::vector<BYTE>& r) {
        return Query(d, { cmd, sub }, r, 1000, [cmd, sub](const std::vector<BYTE>& r) { return r.size() >= 8 && r[0] == cmd + 1 && r[1] == sub; });
    };
    std::vector<BYTE> r;
    // After a reconnect the dongle floods the channel with unrelated reports (44 xx, 45 xx, FB xx) and the
    // link reply can miss the time limit, so a missing link reply is not an error: the battery query decides.
    bool linkKnown = q(0x52, 0x01, r);
    bool linked = !linkKnown || r[2] != 0;
    bool gotBattery = linked && q(0x50, 0x02, r) && r[2] <= 100;
    if (!linkKnown && !gotBattery) return false;

    // For about 5 s after it powers on the mouse reports 40% instead of its real level (measured 2026-11-17 on
    // a Core Wireless: 40% for 2-5 s, then 70%). A reading inside that settle window is not trusted. The first
    // poll after the app starts assumes the mouse has been on for a while. Tracked per dongle instance.
    struct LinkState { ULONGLONG linkUpAt = 0; bool polled = false; };
    static std::map<std::wstring, LinkState> linkStates;
    const ULONGLONG kSettleMs = 6000;
    ULONGLONG now = GetTickCount64();
    LinkState& state = linkStates[DeviceKey(c.path)];
    if (!linked) state.linkUpAt = 0;
    else if (state.linkUpAt == 0) state.linkUpAt = state.polled ? now : now - kSettleMs;
    state.polled = true;
    bool settled = now - state.linkUpAt >= kSettleMs;

    Init(o, c, c.pid == 0x0AB5 ? L"HyperX Pulsefire Haste 2 Core Wireless" : L"HyperX Pulsefire Haste 2 Wireless");
    o.kind = DeviceKind::Mouse;
    o.connected = linked;
    if (gotBattery && settled) {  // an unsettled reading stays unknown, so the tray keeps the last value dimmed
        o.percent = r[2];
        o.charging = r[3] == 0x01 || r[3] == 0x02;
        o.millivolts = r[6] | (r[7] << 8);
    }
    return true;
}

// Cloud Flight: 21 FF 05 -> [3..4] mV (above 0x100B means charging).
bool CloudFlight(const HidColl& c, DeviceObservation& o) {
    HidDev d;
    if (!d.Open(c)) return false;
    std::vector<BYTE> r;
    if (!Query(d, { 0x21, 0xFF, 0x05 }, r, 1000, [](const std::vector<BYTE>& r) { return r.size() >= 5; })) return false;
    int mv = (r[3] << 8) | r[4];
    Init(o, c, L"HyperX Cloud Flight");
    o.millivolts = mv;
    if (mv > 0x100B) {
        o.charging = true;
    } else if (mv <= 3648) {
        o.percent = Clamp100((int)(0.00125 * mv));
    } else if (mv > 3975) {
        o.percent = 100;
    } else {
        double v = mv;
        o.percent = Clamp100((int)std::lround(0.00000002547505 * std::pow(v, 4) - 0.0003900299 * std::pow(v, 3) +
                                               2.238321 * v * v - 5706.256 * v + 5452299.0));
    }
    return true;
}

// Cloud III S Wireless: report 0C [02 03 01 00 <cmd>]; reply [5] = cmd, [6] = value (FF = invalid).
//   02 -> [6] == 2 connected, 06 -> [6] %, 48 -> [6] 0 discharging / 1 charging / 2 full.
// From github.com/LennardKittner/HyperHeadset (cloud_iii_s_wireless.rs).
bool Cloud3S(const HidColl& c, DeviceObservation& o) {
    HidDev d;
    if (!d.Open(c)) return false;
    auto q = [&](BYTE cmd, std::vector<BYTE>& r) {
        return Query(d, { 0x0C, 0x02, 0x03, 0x01, 0x00, cmd }, r, 1000,
                     [cmd](const std::vector<BYTE>& r) { return r.size() >= 7 && r[0] == 0x0C && r[5] == cmd && r[6] != 0xFF; });
    };
    std::vector<BYTE> r;
    if (!q(0x02, r)) return false;
    Init(o, c, L"HyperX Cloud III S Wireless");
    o.connected = r[6] == 2;
    if (!o.connected) return true;
    if (q(0x06, r) && r[6] <= 100) o.percent = r[6];
    if (q(0x48, r)) o.charging = r[6] == 1 || r[6] == 2;
    return true;
}

// Cloud Stinger Core Wireless (+ 7.1): feature report FF on the FF00:0001 collection (MI_03 Col03).
// From github.com/davidsantanaalves/HyperBatteryMonitor (Devices/CloudStingerCoreWirelessDevice.cs, MIT);
// the PlayStation receiver 03F0:0A93 was verified on hardware there (PR #6: 52 queries, codes 03/05/06).
// SetFeature(command), wait 20 ms, GetFeature(FF):
//   connection: reply [11] == 1 means the headset is on.
//   battery:    reply [9] = 03 discharging / 05 charging / 06 full, [11..12] = battery mV (little endian).
// The PlayStation receivers (03F0:0A93, 0951:1713) can first hand back the previous report (FF 01 00 ...);
// their battery reply is FF 12 05, so on them the reply is read again (up to 10 x 20 ms) until it looks right.
// 0951:1713 (Kingston PlayStation receiver, same MI_03 layout as 0A93) was verified on hardware.
// 0951:173F (Kingston receiver of the Cloud Core Wireless DTS, same MI_03 layout) was verified on hardware:
// connection reply [11] == 1 when the headset is on, 3 when it is off; battery reply FF 12 05 with [9] == 03
// while discharging and 05 while charging. The mV-to-percent curve is the Stinger Core one, not calibrated for
// this model.
bool StingerCore(const HidColl& c, DeviceObservation& o) {
    static const std::vector<BYTE> kConnection = { 0xFF, 0x07, 0x00, 0xFD, 0x04, 0x00, 0x00, 0x02, 0x82, 0x03,
                                                   0x05, 0x29, 0x0F, 0x00, 0x00, 0x03, 0x68, 0x10, 0x00, 0x00 };
    static const std::vector<BYTE> kBattery = { 0xFF, 0x07, 0x00, 0xFD, 0x04, 0x0C, 0xF1, 0x02, 0x01, 0x04, 0xF0, 0x0C };
    // mV -> % in 10% steps, from the same source (separate curves while charging and on battery).
    static const int kPct[] = { 100, 90, 80, 70, 60, 50, 40, 30, 20, 10, 0 };
    static const int kChargingMv[] = { 4130, 4090, 4050, 4000, 3967, 3946, 3930, 3916, 3871, 3831, 3400 };
    static const int kDischargingMv[] = { 4121, 4042, 3954, 3905, 3838, 3785, 3763, 3738, 3700, 3651, 3517 };

    HidDev d;
    if (!d.Open(c)) return false;
    const bool ps = c.pid == 0x0A93 || c.pid == 0x1713 || c.pid == 0x173F;
    auto exchange = [&](const std::vector<BYTE>& cmd, std::vector<BYTE>& r, bool (*good)(const std::vector<BYTE>&)) {
        if (!d.SetFeature(cmd)) return false;
        for (int i = 0; i < (ps ? 10 : 1); i++) {
            Sleep(20);
            if (!d.GetFeature(0xFF, r) || r.size() < 13) return false;
            if (!ps || good(r)) return true;
        }
        return false;
    };
    auto fresh = [](const std::vector<BYTE>& r) { return !(r[1] == 0x01 && r[2] == 0x00); };
    auto battery = [](const std::vector<BYTE>& r) { return r[0] == 0xFF && r[1] == 0x12 && r[2] == 0x05; };

    std::vector<BYTE> r;
    // The connection reply's header isn't documented, so after 10 stale-looking reads the last one is used.
    if (!exchange(kConnection, r, fresh) && !(ps && r.size() >= 13 && !fresh(r))) return false;
    Init(o, c, c.pid == 0x173F ? L"HyperX Cloud Core Wireless" : L"HyperX Cloud Stinger Core Wireless");
    o.connected = r[11] == 0x01;
    if (!o.connected || !exchange(kBattery, r, battery)) return true;
    BYTE code = r[9];
    if (code != 0x03 && code != 0x05 && code != 0x06) return true;
    o.millivolts = r[11] | (r[12] << 8);
    o.charging = code == 0x05;
    o.percent = code == 0x06 ? 100 : Interpolate(o.millivolts, code == 0x05 ? kChargingMv : kDischargingMv, kPct, 11);
    return true;
}

struct Model {
    USHORT vid;
    std::vector<USHORT> pids;
    bool (*accept)(const HidColl&);  // which collection carries the protocol
    bool (*poll)(const HidColl&, DeviceObservation&);
};

const Model kModels[] = {
    { 0x03F0, { 0x05B7, 0x0C9D }, [](const HidColl& c) { return c.outLen() == 62 && c.inLen() == 62; }, Cloud3 },
    // Cloud II Core Wireless: same 66 <cmd> protocol as Cloud III Wireless, 64-byte reports (HyperHeadset).
    { 0x03F0, { 0x069F, 0x0995 }, [](const HidColl& c) { return c.page() >= 0xFF00 && c.outLen() >= 62 && c.inLen() >= 62; }, Cloud3 },
    // Cloud III S: report 0C lives on the 64/64-byte collection, which Windows lists under usage page 01C0
    // (not a vendor page). The FF13 (62-byte) and FFC0 (32-byte) collections don't carry it.
    { 0x03F0, { 0x06BE, 0x02CC }, [](const HidColl& c) { return c.outLen() == 64 && c.inLen() == 64; }, Cloud3S },
    { 0x03F0, { 0x0696, 0x018B, 0x0D93 }, [](const HidColl& c) { return c.page() == 0xFF90 && c.usage() == 0x0303; }, Cloud2 },
    { 0x0951, { 0x1718 }, [](const HidColl& c) { return c.outLen() == 62; }, Cloud2Kingston },
    { 0x03F0, { 0x098D }, [](const HidColl& c) { return c.page() >= 0xFF00 && c.outLen() >= 3; }, CloudAlpha },
    { 0x03F0, { 0x08BE }, [](const HidColl& c) { return c.page() == 0xFF13 && c.usage() == 0xFF00; }, CloudAlpha2 },
    // Pulsefire Haste 2 Wireless (0F98 tested, 0D97 untested) and Haste 2 Core Wireless (0AB5 tested) dongles.
    { 0x03F0, { 0x0AB5, 0x0D97, 0x0F98 }, [](const HidColl& c) { return c.page() >= 0xFF00 && c.outLen() >= 2 && c.inLen() >= 8; }, HasteWireless },
    { 0x0951, { 0x16C4, 0x1723, 0x1749 }, [](const HidColl& c) { return c.page() >= 0xFF00 && c.outLen() >= 3; }, CloudFlight },
    { 0x03F0, { 0x0E90 }, [](const HidColl& c) { return c.page() >= 0xFF00 && c.outLen() >= 3; }, CloudFlight },  // Cloud Flight (HP)
    // Cloud Stinger Core Wireless: PlayStation receivers (HP 0A93, Kingston 1713) and the original Kingston receiver, and the Cloud Core Wireless DTS receiver (Kingston 173F)
    { 0x03F0, { 0x0A93 }, [](const HidColl& c) { return c.page() == 0xFF00 && c.usage() == 0x0001 && c.featLen() >= 32; }, StingerCore },
    { 0x0951, { 0x170B, 0x1713, 0x173F }, [](const HidColl& c) { return c.page() == 0xFF00 && c.usage() == 0x0001 && c.featLen() >= 32; }, StingerCore },
};

}  // namespace

void PollHyperX(PollContext& ctx) {
    for (const auto& m : kModels) {
        for (USHORT pid : m.pids) {
            auto colls = ctx.Find(m.vid, pid, m.accept);
            std::vector<std::wstring> order;
            auto groups = GroupByDevice(colls, order);
            bool emitted = false;
            for (size_t g = 0; g < groups.size(); g++) {
                const std::wstring& instance = order[g];
                if (!instance.empty() && ctx.IsInstanceClaimed(instance)) continue;
                for (const HidColl* c : groups[g]) {
                    DeviceObservation o;
                    if (!m.poll(*c, o)) continue;
                    o.identity.instance = instance;
                    ctx.Add(o, instance);
                    emitted = true;
                    break;
                }
            }
            if (emitted) ctx.Claim(m.vid, pid);  // keep the generic HID fallback off this product
        }
    }
}
