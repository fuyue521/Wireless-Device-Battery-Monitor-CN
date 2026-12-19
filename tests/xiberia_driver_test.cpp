// Exercise the XIBERIA K03S Wireless 7.1 driver with a simulated HID transport; no hardware access.
#include "../src/drivers/drivers.h"

#include <cassert>
#include <cstdio>

namespace {
std::vector<std::vector<BYTE>> pending;
std::wstring product = L"XIBERIA K03S Wireless 7.1";
int opens = 0, reads = 0;
bool openOk = true, writeOk = true;

HidColl Collection() {
    HidColl c;
    c.vid = 0x36F9;
    c.pid = 0xC001;
    c.iface = 0;
    c.caps.UsagePage = 0xFF90;
    c.caps.Usage = 1;
    c.caps.InputReportByteLength = 64;
    c.caps.OutputReportByteLength = 64;
    return c;
}

std::vector<BYTE> Frame(BYTE level, BYTE state) {
    std::vector<BYTE> r(64, 0);
    r[0] = 0x55;
    r[1] = 0x65;
    r[2] = level;
    r[3] = state;
    return r;
}

PollContext Poll(std::vector<std::vector<BYTE>> frames, HidColl c = Collection(), bool claimed = false) {
    pending = std::move(frames);
    opens = reads = 0;
    PollContext ctx;
    ctx.colls = { c };
    if (claimed) ctx.Claim(c.vid, c.pid);
    PollXiberia(ctx);
    return ctx;
}
}  // namespace

bool HidDev::Open(const HidColl& c) {
    ++opens;
    if (!openOk) return false;
    c_ = c;
    h_ = reinterpret_cast<HANDLE>(1);
    overlapped_ = true;
    return true;
}
void HidDev::Close() { h_ = INVALID_HANDLE_VALUE; }
void HidDev::Flush() {}
std::wstring HidProduct(const HidColl&) { return product; }
int HidDev::Read(std::vector<BYTE>& out, int timeoutMs) {
    assert(timeoutMs > 0 && timeoutMs <= 1000);
    ++reads;
    if (pending.empty()) return -1;
    out = pending.front();
    pending.erase(pending.begin());
    return (int)out.size();
}
int HidDev::WriteAndRead(const std::vector<BYTE>& req, std::vector<BYTE>& out, int timeoutMs,
                         bool* writeSucceeded) {
    assert(timeoutMs > 0 && timeoutMs <= 1000);
    assert(req == Frame(1, 0));  // only the fixed, read-only battery request is permitted
    if (writeSucceeded) *writeSucceeded = writeOk;
    if (!writeOk) return -1;
    return Read(out, timeoutMs);
}

int main() {
    openOk = writeOk = true;
    product = L"XIBERIA K03S Wireless 7.1";

    // Discharging 45 % on the exact K03S receiver/product pair.
    {
        auto ctx = Poll({ Frame(45, 2) });
        assert(opens == 1 && ctx.observations.size() == 1 && ctx.IsClaimed(0x36F9, 0xC001));
        const auto& o = ctx.observations[0];
        assert(o.identity.source == DeviceSource::Builtin);
        assert(o.identity.vid == 0x36F9 && o.identity.pid == 0xC001);
        assert(o.identity.legacyKey == L"xiberia:k03s:c001" && o.identity.instance.empty());
        assert(o.name == L"XIBERIA K03S Wireless 7.1" && o.kind == DeviceKind::Headset);
        assert(o.via == L"2.4 GHz receiver" && o.percent == 45);
        assert(!o.asleep && !o.charging && !o.full && o.connected && o.graceSec == 1800);
    }

    // Echoes, unknown states, malformed frames and missing reads never become fake percentages.
    for (const auto& frame : { Frame(0, 0), Frame(1, 0), Frame(45, 3), Frame(100, 4), Frame(0, 0x1A),
                              Frame(45, 9), Frame(101, 2), std::vector<BYTE>{ 0x55, 0x65, 45, 2 } }) {
        auto ctx = Poll({ frame });
        assert(ctx.observations.size() == 1);
        const auto& o = ctx.observations[0];
        assert(o.percent == -1 && o.asleep && !o.charging);
    }
    {
        auto ctx = Poll({});
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == -1 &&
               ctx.observations[0].asleep);
    }
    {
        auto ctx = Poll({ Frame(0, 0), Frame(45, 2) });
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 45);
    }
    // State 0 with a level above 1 is external power: charging flag, no fresh percentage.
    {
        auto ctx = Poll({ Frame(52, 0) });
        assert(ctx.observations.size() == 1 && ctx.observations[0].charging &&
               !ctx.observations[0].asleep && ctx.observations[0].percent == -1);
    }
    {
        auto ctx = Poll({ Frame(0, 0x1A) });
        assert(ctx.observations.size() == 1 && ctx.observations[0].asleep &&
               ctx.observations[0].percent == -1);
    }
    for (BYTE level : { BYTE(0), BYTE(100) }) {
        auto ctx = Poll({ Frame(level, 2) });
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == level);
    }

    // Product string and layout gates.
    {
        product = L"XIBERIA S21 Wireless 7.1";
        auto ctx = Poll({ Frame(45, 2) });
        assert(ctx.observations.empty() && opens == 0);
        product = L"XIBERIA K03S Wireless 7.1";
        for (int change = 0; change < 7; ++change) {
            auto c = Collection();
            if (change == 0) c.pid = 0xF016;
            if (change == 1) c.caps.UsagePage = 0xFF82;
            if (change == 2) c.caps.Usage = 2;
            if (change == 3) c.caps.OutputReportByteLength = 65;
            if (change == 4) c.caps.InputReportByteLength = 65;
            if (change == 5) c.iface = 1;
            if (change == 6) c.vid = 0x291D;
            ctx = Poll({ Frame(45, 2) }, c);
            assert(ctx.observations.empty() && opens == 0);
        }
        ctx = Poll({ Frame(45, 2) }, Collection(), true);
        assert(ctx.observations.empty() && opens == 0);
    }

    // Constant unrelated traffic is bounded by the 32-read cap.
    {
        auto ctx = Poll(std::vector<std::vector<BYTE>>(100, Frame(0, 0)));
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == -1 && reads <= 32);
    }

    // Failed open or failed write still lists the dongle as asleep (never a fake level).
    {
        openOk = false;
        auto ctx = Poll({ Frame(45, 2) });
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == -1 &&
               ctx.observations[0].asleep && reads == 0);
        openOk = true;
        writeOk = false;
        ctx = Poll({ Frame(45, 2) });
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == -1 && reads == 0);
        writeOk = true;
    }

    std::puts("XIBERIA K03S driver tests passed");
    return 0;
}
