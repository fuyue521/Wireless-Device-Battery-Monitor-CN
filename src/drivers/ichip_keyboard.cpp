// I-CHIP wireless keyboard receiver (056D:C077) on its 2.4 GHz dongle.
//
// Read-only battery query. Protocol source (upstream precedent, not CN hardware verification):
//   - upstream 2c90c5c src/drivers/ichip_keyboard.cpp and tests/ichip_keyboard_driver_test.cpp
//   - public protocol notes:
//     https://github.com/jordan-lee-code/yunzii-applet/blob/main/battery_reader.py
//     (battery_reader.py)
// Upstream recorded comparisons on a Yunzii B87 and a MageGee Light87 receiver. Those are only
// protocol precedents, not a CN hardware verification.
//
// The only request is the 64-byte battery read 0A 05 00...: report id 0A, read-battery command 05.
// It changes no settings, lighting or mode, and is not followed by a second battery request.
// A valid reply echoes 0A 05, reaches at least the percentage byte [14] and voltage byte [15]
// (16 bytes total), and reports a percentage in 1..100. millivolts is the device's raw voltage
// byte [15] * 100; it is never used to estimate the percentage. A matching echo with an
// out-of-range percentage invalidates the round (no clamp and no later frame can revive it).
// Other frames are skipped within the one exchange budget. Only a valid, ready-to-report reading
// may perform the product-string control transfer, which shares the same per-collection budget.
// Upstream's receiver caches the keyboard's last reported level; this driver caches nothing
// across polls and claims only after a valid observation.
#include "drivers.h"

#include <algorithm>
#include <cwctype>
#include <string>
#include <vector>

namespace {

constexpr USHORT kVid = 0x056D;
constexpr USHORT kPid = 0xC077;
constexpr BYTE kReportId = 0x0A;
constexpr BYTE kBatteryCommand = 0x05;
constexpr size_t kReportLength = 64;
constexpr size_t kPercentOffset = 14;
constexpr size_t kVoltageOffset = 15;
constexpr size_t kMinimumReplyLength = kVoltageOffset + 1;
constexpr ULONGLONG kTotalBudgetMs = 4000;
constexpr ULONGLONG kExchangeBudgetMs = 1000;
// HidProduct opens a handle, runs an overlapped HidIoctl bounded by kCtrlTimeoutMs = 1000 ms in
// hid.cpp, then closes the handle. Reserve 1100 ms so that whole control transfer (not just its
// IOCTL timeout) fits before the collection's single total deadline; otherwise keep the fallback.
constexpr ULONGLONG kProductQueryBudgetMs = 1100;

const wchar_t* const kFallbackName = L"I-CHIP wireless keyboard";

bool Matches(const HidColl& c)
{
    return c.iface == 1 && c.page() == 0xFF00 && c.usage() == 0x0001 && c.inLen() == kReportLength &&
           c.outLen() == kReportLength && c.featLen() == 0;
}

bool IsGenericProduct(const std::wstring& product)
{
    if (product.empty())
        return true;
    std::wstring lower = product;
    for (auto& ch : lower)
        ch = static_cast<wchar_t>(std::towlower(ch));
    return lower.find(L"receiver") != std::wstring::npos;
}

bool AwaitReading(HidDev& d, ULONGLONG exchangeEnd, int& percent, int& millivolts)
{
    std::vector<BYTE> reply;
    while (true) {
        const LONGLONG remaining = (LONGLONG)exchangeEnd - (LONGLONG)GetTickCount64();
        if (remaining <= 0)
            return false;
        // A failed Read is a timeout or transport error, not a malformed frame. End this round
        // immediately rather than spinning on a handle that may fail without consuming its timeout.
        if (d.Read(reply, (int)remaining) < 0)
            return false;
        if (reply.size() < kMinimumReplyLength || reply[0] != kReportId || reply[1] != kBatteryCommand)
            continue;
        const BYTE level = reply[kPercentOffset];
        if (level < 1 || level > 100)
            return false;
        percent = level;
        millivolts = reply[kVoltageOffset] * 100;
        return true;
    }
}

}  // namespace

void PollIChipKeyboard(PollContext& ctx)
{
    if (ctx.IsClaimed(kVid, kPid))
        return;
    for (const HidColl* c : ctx.Find(kVid, kPid, Matches)) {
        if (ctx.IsInstanceClaimed(*c))
            continue;

        const ULONGLONG started = GetTickCount64();
        const ULONGLONG totalEnd = started + kTotalBudgetMs;
        HidDev d;
        if (!d.Open(*c))
            continue;
        if (GetTickCount64() >= totalEnd)
            continue;
        d.Flush();
        if (GetTickCount64() >= totalEnd)
            continue;

        const ULONGLONG exchangeStart = GetTickCount64();
        const ULONGLONG exchangeEnd = std::min(totalEnd, exchangeStart + kExchangeBudgetMs);
        const LONGLONG writeLeft = (LONGLONG)exchangeEnd - (LONGLONG)GetTickCount64();
        if (writeLeft <= 0)
            continue;

        std::vector<BYTE> request(kReportLength, 0);
        request[0] = kReportId;
        request[1] = kBatteryCommand;
        if (!d.Write(request, (int)writeLeft))
            continue;

        int percent = -1;
        int millivolts = 0;
        if (!AwaitReading(d, exchangeEnd, percent, millivolts))
            continue;

        std::wstring name = kFallbackName;
        const ULONGLONG now = GetTickCount64();
        if (now < totalEnd && totalEnd - now >= kProductQueryBudgetMs) {
            const std::wstring product = HidProduct(*c);
            if (!IsGenericProduct(product))
                name = product;
        }

        DeviceObservation o;
        o.identity.source = DeviceSource::Builtin;
        o.identity.vid = kVid;
        o.identity.pid = kPid;
        o.name = name;
        o.kind = DeviceKind::Keyboard;
        o.via = L"2.4 GHz receiver";
        o.percent = percent;
        o.millivolts = millivolts;
        o.charging = false;
        o.full = false;
        o.asleep = false;
        o.connected = true;
        o.graceSec = 0;
        ctx.Add(o);
        ctx.Claim(kVid, kPid);
        ctx.ClaimInstance(*c);
        return;
    }
}
