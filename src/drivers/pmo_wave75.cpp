// PMOKEY WAVE 75 (WOBKEY) on its USB cable (36B0:3009) and 2.4 GHz receiver (36B0:3002).
//
// Both endpoints expose a raw-HID collection (usage page FF60, usage 61; 65-byte reports on USB
// cable, 33-byte reports on the 2.4 GHz receiver). Battery is asked for with the vendor's
// three-step conversation, all read-only:
//
//   START  AA 10              -> AA 10 .. 55            (0x55 = success flag)
//   QUERY  AA 30 18           -> AA 30 18 .. 55 <level> <charging>
//   STOP   AA 11              -> AA 11 .. 55
//
// `18` is a fixed parameter (24), not a length. The query must be preceded by START, otherwise
// the firmware answers 0x0F (failure) — that detail cost a long afternoon.
//
// Values in the reply: byte 7 = 0x55 on success, byte 8 = level 0..100, byte 9 = charging (the
// wired 36B0:3009 endpoint leaves byte 9 at 0 even while actively charging over USB).
// Protocol taken from PMO Hub 2.1.7 (Electron; the constants CMD_START_COMM 0x10 /
// CMD_STOP_COMM 0x11 / CMD_GET_BATTERY_STATUS 0x30 and the reply layout live in app.asar),
// confirmed against the keyboard itself with a raw-HID probe before this driver was written.
#include "drivers.h"

namespace {

constexpr USHORT kVid = 0x36B0;
constexpr USHORT kWiredPid = 0x3009;
constexpr USHORT kDonglePid = 0x3002;

struct Endpoint { USHORT pid; bool wired; };
constexpr Endpoint kEndpoints[] = {
    { kWiredPid, true },   // check USB cable first so charging claims the silent 2.4 GHz dongle
    { kDonglePid, false },
};

// Waits for one reply carrying `command` and the success flag. Reports from other traffic on the
// same collection are skipped without restarting the deadline.
bool AwaitReply(HidDev& d, BYTE command, std::vector<BYTE>& reply, int timeoutMs)
{
    const ULONGLONG end = GetTickCount64() + (ULONGLONG)timeoutMs;
    while (true) {
        const ULONGLONG now = GetTickCount64();
        if (now >= end)
            return false;
        const int remaining = (int)(end - now);
        if (d.Read(reply, remaining) < 0)
            continue;  // timeout slice: keep waiting until the absolute deadline
        if (reply.size() >= 10 && reply[0] == 0xAA && reply[1] == command && reply[7] == 0x55)
            return true;
    }
}

}  // namespace

void PollPmoWave75(PollContext& ctx)
{
    for (const Endpoint& ep : kEndpoints) {
        if (ctx.IsClaimed(kVid, ep.pid))
            continue;
        for (const HidColl* c : ctx.Find(kVid, ep.pid, [](const HidColl& h) {
                 return h.page() == 0xFF60 && h.usage() == 0x61 && h.inLen() >= 10 && h.outLen() >= 3;
             })) {
            HidDev d;
            if (!d.Open(*c))
                continue;  // PMO Hub (or another app) holds the collection; the query needs a writable handle
            d.Flush();

            std::vector<BYTE> reply;
            if (!d.Write({ 0x00, 0xAA, 0x10 }))
                continue;  // START_COMM
            AwaitReply(d, 0x10, reply, 300);

            bool ok = false;
            for (int attempt = 0; attempt < 3 && !ok; attempt++)
            {
                if (!d.Write({ 0x00, 0xAA, 0x30, 0x18 }))
                    break;  // GET_BATTERY_STATUS
                ok = AwaitReply(d, 0x30, reply, 700);
            }

            d.Write({ 0x00, 0xAA, 0x11 });  // STOP_COMM: never leave the keyboard in command mode

            if (!ok || reply.size() < 10)
                continue;

            // Same single entry whether connected over USB cable or the 2.4 GHz receiver, so the
            // observation stays single-instance and keeps the existing "pmo:3002" key.
            DeviceObservation o;
            o.identity.source = DeviceSource::Builtin;
            o.identity.vid = kVid;
            o.identity.pid = ep.pid;
            o.identity.legacyKey = L"pmo:" + Hex4(kDonglePid);
            o.name = L"PMOKEY WAVE 75";
            o.via = ep.wired ? L"USB cable" : L"2.4 GHz receiver";
            o.kind = DeviceKind::Keyboard;
            o.percent = Clamp100(reply[8]);
            o.charging = reply[9] != 0 || (ep.wired && o.percent < 100);
            o.graceSec = 1800;  // keep last reading dimmed if the keyboard sleeps
            ctx.Add(o);
            ctx.Claim(kVid, ep.pid);
            if (ep.wired)
                ctx.Claim(kVid, kDonglePid);  // suppress silent 2.4 GHz receiver while plugged in
            return;
        }
    }
}
