// Fantech Helios Go XD5 wireless gaming mouse (Areson / SinoWealth MCU, PixArt PAW3370 sensor).
// VID 25A7, wired USB-C pid FA7B, 2.4 GHz dongle pid FA7C. The vendor configuration interface
// uses 17-byte feature reports with report id 0x08:
//   [08][cmd][0 x14][checksum], where the sum of all 17 bytes is 0x55 mod 256.
//   cmd 04 = get battery -> reply [6] = percent, [7] = charging.
// No handshake or configuration command is needed; the mouse answers a plain cmd 04.
// The feature report and the reply are on different HID collections of interface 1, so the
// command is written to one handle and all input collections are watched for the answer.
// A sleeping or switched-off mouse does not answer; the last value is kept (graceSec).
// Each mouse/receiver is a separate HID device: collections are grouped by device so two mice of
// one model are polled and reported on their own, and one mouse never reads the other's reply.
// Reply layout confirmed on hardware (dongle 25A7:FA7C) and against the captures in
// github.com/libratbag/libratbag issue #1893: [6] = percent, [7] = 1 when charging.
// Protocol: github.com/jarjut/xd5-go-web (docs/PROTOCOL_SPECIFICATION.md and src/core/protocol.ts),
// reverse engineered from Fantech's OemDrv.exe.
#include "drivers.h"

#include <algorithm>
#include <cwctype>
#include <memory>

namespace {

const USHORT kVid = 0x25A7;
const USHORT kPidWired = 0xFA7B;
const USHORT kPidDongle = 0xFA7C;
const USHORT kPidRedragon = 0xFA7E;

constexpr BYTE kReportId = 0x08;
constexpr size_t kPacketLen = 17;

// Identifies the mouse/receiver a HID collection belongs to. A Windows path looks like
//   \\?\hid#vid_25a7&pid_fa7c&mi_01&col01#7&2a2b3c4d&0&0000#{guid}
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

std::vector<BYTE> MakePacket(BYTE cmd) {
    std::vector<BYTE> p(kPacketLen, 0);
    p[0] = kReportId;
    p[1] = cmd;
    unsigned sum = 0;
    for (size_t i = 0; i < kPacketLen - 1; i++) sum += p[i];
    p[16] = (BYTE)(0x55 - sum);
    return p;
}

struct BatteryReply {
    int pct = -1;
    bool charging = false;
    bool checksumOk = false;
};

// The reply comes back as an input report. Whether the HID stack keeps the report id in
// the buffer varies, so accept the command byte at index 0 or 1. The two offsets under
// cmd 0 cover the WebHID layouts documented by the project we took the protocol from.
bool ParseBattery(const std::vector<BYTE>& r, BatteryReply& out) {
    unsigned sum = 0;
    for (size_t i = 0; i < r.size() && i < kPacketLen; i++) sum += r[i];
    bool chk = r.size() >= kPacketLen && (sum & 0xFF) == 0x55;

    auto plausible = [&](size_t power, size_t charge) {
        if (r.size() <= charge) return false;
        int p = r[power], c = r[charge];
        if (p < 1 || p > 100 || c > 1) return false;
        out = { p, c != 0, chk };
        return true;
    };

    if (r.size() >= 7 && r[0] == 0x04) {
        if (plausible(5, 6)) return true;
        if (plausible(4, 5)) return true;
    }
    if (r.size() >= 8 && r[1] == 0x04) return plausible(6, 7);
    return false;
}

void Remember(const BatteryReply& c, BatteryReply& found) {
    if (found.pct < 0 || (c.checksumOk && !found.checksumOk)) found = c;
}

// Sends the read-only cmd 0x04 on `cmd`, then watches `readers` for the reply.
bool QueryBattery(HidDev& cmd, const std::vector<HidDev*>& readers, int& pct, bool& charging) {
    std::vector<BYTE> req = MakePacket(0x04);
    cmd.Flush();
    if (!cmd.SetFeature(req)) return false;

    BatteryReply found;
    std::vector<BYTE> r;
    ULONGLONG end = GetTickCount64() + 500;
    while ((LONGLONG)end - (LONGLONG)GetTickCount64() > 0) {
        for (HidDev* d : readers) {
            int left = (int)((LONGLONG)end - (LONGLONG)GetTickCount64());
            if (left <= 0 || d->Read(r, std::min(left, 40)) < 6) continue;
            BatteryReply c;
            if (ParseBattery(r, c)) Remember(c, found);
        }
        if (found.checksumOk) break;
    }

    // Some firmware answers with the feature report instead of an input report.
    std::vector<BYTE> f;
    if (cmd.GetFeature(kReportId, f)) {
        BatteryReply c;
        if (ParseBattery(f, c)) Remember(c, found);
    }

    if (found.pct < 0) return false;
    pct = found.pct;
    charging = found.charging;
    return true;
}

}  // namespace

void PollFantech(PollContext& ctx) {
    for (auto [vid, pid] : ctx.Products(kVid)) {
        if (pid != kPidWired && pid != kPidDongle && pid != kPidRedragon) continue;

        std::vector<const HidColl*> all = ctx.Find(vid, pid, [](const HidColl&) { return true; });
        std::vector<std::wstring> order;
        auto groups = GroupByDevice(all, order);
        bool emitted = false;
        for (size_t g = 0; g < groups.size(); g++) {
            const std::wstring& instance = order[g];
            if (!instance.empty() && ctx.IsInstanceClaimed(instance)) continue;

            const HidColl* feat = nullptr;
            for (const HidColl* c : groups[g])
                if (c->featLen() >= kPacketLen) {
                    feat = c;
                    break;
                }
            if (!feat) continue;

            HidDev cmd;
            if (!cmd.Open(*feat) && !cmd.OpenFeatureOnly(*feat)) continue;

            // The vendor driver reads input report 08 on a different collection than the one it
            // writes feature report 08 to, so listen on every input collection of this device.
            std::vector<std::unique_ptr<HidDev>> opened;
            std::vector<HidDev*> readers;
            if (feat->inLen() >= 6) readers.push_back(&cmd);
            for (const HidColl* c : groups[g]) {
                if (c == feat || c->inLen() < 6) continue;
                auto d = std::make_unique<HidDev>();
                if (d->Open(*c)) {
                    opened.push_back(std::move(d));
                    readers.push_back(opened.back().get());
                }
            }

            int pct = -1;
            bool charging = false;
            if (!QueryBattery(cmd, readers, pct, charging)) continue;
            if (pid == kPidRedragon) pct = Clamp100(pct * 10);

            DeviceObservation o;
            o.identity.source = DeviceSource::Builtin;
            o.identity.vid = vid;
            o.identity.pid = pid;
            o.identity.instance = instance;
            o.identity.legacyKey = (pid == kPidRedragon ? L"redragon:" : L"fantech:") + Hex4(pid);
            o.name = (pid == kPidRedragon) ? L"Redragon Invader Pro" : L"Fantech Helios Go XD5";
            o.kind = DeviceKind::Mouse;
            o.via = pid == kPidWired ? L"USB cable" : L"2.4 GHz receiver";
            o.percent = pct;
            o.charging = charging;
            o.graceSec = 1800;
            ctx.Add(o, instance);
            emitted = true;
        }
        if (emitted) ctx.Claim(vid, pid);  // keep legacy fallbacks from probing this product again
    }
}
