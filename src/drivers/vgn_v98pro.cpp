// VGN V98Pro V4 keyboard (2.4 GHz dongle 391D:2A03 / 2A04, USB cable 391D:200B / 200C).
// Protocol from official VGN VHUB (ByKeyboardServe / Beiyin SDK):
//   Interface 3, usage page FF60 / usage 0061, 64-byte input/output reports (Report ID 0x09).
//   Request:  [09][87][00][00][01][00][00][00 ...][checksum]
//             checksum = (0xFF - (sum(bytes[0..62]) & 0xFF)) & 0xFF
//   Reply:    [09][87][00][00][01][00][len >= 2][level 0..100][flags]...
//             flags: charging = (flags & 0xF0) != 0, full = (flags & 0x0F) != 0
//   Bubble:   [09][FE][05][level][flags] (battery change), [09][FE][02][00] (asleep/disconnected)
#include "drivers.h"

namespace {

constexpr USHORT kVid = 0x391D;
constexpr BYTE kReportId = 0x09;

bool IsCable(USHORT pid) { return pid == 0x200B || pid == 0x200C; }

// Returns true on a valid reading; sets asleep=true when the dongle reports the keyboard is asleep.
bool QueryBattery(const HidColl& c, int& percent, bool& charging, bool& asleep) {
    HidDev d;
    if (!d.Open(c)) return false;
    d.Flush();

    std::vector<BYTE> req(64, 0);
    req[0] = kReportId;
    req[1] = 0x87;  // getBatteryStatus
    req[4] = 0x01;  // totalPacketLength = 1
    unsigned sum = 0;
    for (size_t i = 0; i < 63; i++) sum += req[i];
    req[63] = (BYTE)((0xFF - (sum & 0xFF)) & 0xFF);

    if (!d.Write(req)) return false;

    ULONGLONG end = GetTickCount64() + 1000;
    std::vector<BYTE> r;
    while ((LONGLONG)end - (LONGLONG)GetTickCount64() > 0) {
        int left = (int)((LONGLONG)end - (LONGLONG)GetTickCount64());
        int n = d.Read(r, left > 200 ? 200 : left);
        if (n < 0) break;
        if (n >= 9 && r[0] == kReportId && r[1] == 0x87 && r[2] == 0x00 && r[6] >= 2) {
            if (r[7] <= 100) {
                percent = r[7];
                charging = (r[8] & 0xF0) != 0;
                return true;
            }
        }
        if (n >= 5 && r[0] == kReportId && r[1] == 0xFE) {
            if (r[2] == 0x05 && r[3] <= 100) {
                percent = r[3];
                charging = (r[4] & 0xF0) != 0;
                return true;
            }
            if (r[2] == 0x02 && r[3] == 0x00) {
                asleep = true;
                return false;
            }
        }
    }
    asleep = true;
    return false;
}

}  // namespace

void PollVgnV98Pro(PollContext& ctx) {
    // Single-instance per model: cable and 2.4 GHz dongle are two links of one keyboard and the
    // protocol exposes no per-device id, so no instance hint is set.
    // Check wired PIDs before 2.4 GHz dongle PIDs so cable wins when both are connected.
    for (USHORT pid : { (USHORT)0x200B, (USHORT)0x200C, (USHORT)0x2A03, (USHORT)0x2A04 }) {
        if (ctx.IsClaimed(kVid, pid)) continue;
        for (const HidColl* c : ctx.Find(kVid, pid, [](const HidColl& c) {
                 return c.page() == 0xFF60 && c.usage() == 0x0061 && c.inLen() == 64 && c.outLen() == 64;
             })) {
            int percent = -1;
            bool charging = false;
            bool asleep = false;
            bool ok = QueryBattery(*c, percent, charging, asleep);

            DeviceObservation o;
            o.identity.source = DeviceSource::Builtin;
            o.identity.vid = kVid;
            o.identity.pid = pid;
            o.identity.legacyKey = L"vgn_v98prov4:391D";
            o.name = L"VGN V98Pro V4";
            o.kind = DeviceKind::Keyboard;
            o.via = IsCable(pid) ? L"USB cable" : L"2.4 GHz receiver";
            o.graceSec = 1800;
            if (ok) {
                o.percent = percent;
                o.charging = charging;
            } else {
                o.asleep = true;
            }
            ctx.Add(o);
            ctx.Claim(kVid, pid);
            if (IsCable(pid)) {
                ctx.Claim(kVid, 0x2A03);
                ctx.Claim(kVid, 0x2A04);
            }
            return;
        }
    }
}
