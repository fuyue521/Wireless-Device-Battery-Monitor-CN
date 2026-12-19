// Exercise the Solakaka SM809 Pro driver with a simulated HID transport; no hardware access.
#include "../src/drivers/drivers.h"

#include <cassert>
#include <cstdio>
#include <map>

namespace {
std::map<std::wstring, std::vector<std::vector<BYTE>>> reports;
int opens = 0;

HidColl Collection(USHORT pid, const wchar_t* path, USHORT page = 0x000A, USHORT length = 32) {
    HidColl c;
    c.path = path;
    c.vid = 0x04F3;
    c.pid = pid;
    c.caps.UsagePage = page;
    c.caps.Usage = 0;
    c.caps.InputReportByteLength = length;
    return c;
}

std::vector<BYTE> Status(bool active, BYTE percent, bool charging) {
    std::vector<BYTE> r(32, 0);
    BYTE head[] = { 0x04, (BYTE)(active ? 1 : 0), 0x01, 0x01, percent, (BYTE)(charging ? 1 : 0),
                    0x00, 0x00, 0x01, 0x11, 0x00, 0x01 };
    for (size_t i = 0; i < sizeof(head); i++) r[i] = head[i];
    return r;
}
}  // namespace

bool HidDev::OpenReadOnly(const HidColl& c) {
    c_ = c;
    h_ = reinterpret_cast<HANDLE>(1);
    overlapped_ = true;
    ++opens;
    return true;
}
void HidDev::Close() { h_ = INVALID_HANDLE_VALUE; }
int HidDev::Read(std::vector<BYTE>& out, int timeoutMs) {
    assert(timeoutMs > 0 && timeoutMs <= 5000);
    auto& queue = reports[c_.path];
    if (queue.empty()) return -1;
    out = queue.front();
    queue.erase(queue.begin());
    return (int)out.size();
}

int main() {
    auto receiver = Collection(0x026F, L"receiver");
    auto cable = Collection(0x026E, L"cable");

    // Receiver only, mouse on battery.
    {
        PollContext ctx;
        ctx.colls = { receiver };
        reports = { { L"receiver", { Status(true, 0x32, false) } } };
        PollSolakaka(ctx);
        assert(ctx.observations.size() == 1 && ctx.IsClaimed(0x04F3, 0x026F));
        const auto& o = ctx.observations[0];
        assert(o.identity.source == DeviceSource::Builtin);
        assert(o.identity.vid == 0x04F3 && o.identity.pid == 0x026F);
        assert(o.identity.legacyKey == L"solakaka:sm809pro" && o.identity.instance.empty());
        assert(o.name == L"Solakaka SM809 Pro" && o.kind == DeviceKind::Mouse);
        assert(o.percent == 50 && !o.charging && o.via == L"2.4 GHz receiver" && o.graceSec == 1800);
    }

    // Cable plugged in: receiver repeats LL=0, cable sends LL=1 and charging.
    {
        PollContext ctx;
        ctx.colls = { receiver, cable };
        reports = { { L"receiver", { Status(false, 0x3C, true) } },
                    { L"cable", { { 0x01, 0x00, 0x00 }, Status(true, 0x3C, true) } } };
        PollSolakaka(ctx);
        assert(ctx.observations.size() == 1 && ctx.IsClaimed(0x04F3, 0x026E) &&
               ctx.IsClaimed(0x04F3, 0x026F));
        const auto& o = ctx.observations[0];
        assert(o.identity.legacyKey == L"solakaka:sm809pro" && o.identity.pid == 0x026E);
        assert(o.percent == 60 && o.charging && o.via == L"USB cable");
    }

    // Mouse switched off: receiver pushes stale LL=0; no reading, but claimed.
    {
        PollContext ctx;
        ctx.colls = { receiver };
        reports = { { L"receiver", { Status(false, 0x3C, false) } } };
        PollSolakaka(ctx);
        assert(ctx.observations.empty() && ctx.IsClaimed(0x04F3, 0x026F));
    }

    // Persistent handle reused; queued reports are drained and the newest wins.
    {
        opens = 0;
        PollContext ctx;
        ctx.colls = { receiver };
        reports = { { L"receiver", { Status(true, 52, false), Status(true, 51, false) } } };
        PollSolakaka(ctx);
        assert(opens == 0 && ctx.observations.size() == 1 && ctx.observations[0].percent == 51);
    }

    // Unplugged receiver: stale handle dropped and reopened when it comes back.
    {
        PollContext ctx;
        PollSolakaka(ctx);
        ctx = {};
        ctx.colls = { receiver };
        reports = { { L"receiver", { Status(true, 49, false) } } };
        PollSolakaka(ctx);
        assert(opens == 1 && ctx.observations.size() == 1 && ctx.observations[0].percent == 49);
    }

    // Silent receiver: nothing invented, nothing claimed.
    {
        PollContext ctx;
        ctx.colls = { receiver };
        reports.clear();
        PollSolakaka(ctx);
        assert(ctx.observations.empty() && ctx.claimed.empty());
    }

    // Malformed frames are rejected.
    {
        PollContext ctx;
        ctx.colls = { receiver };
        auto badLink = Status(true, 50, false); badLink[1] = 2;
        auto badCharge = Status(true, 50, false); badCharge[5] = 7;
        auto otherId = Status(true, 50, false); otherId[0] = 0x05;
        reports = { { L"receiver", { Status(true, 0xFF, false), badLink, badCharge, otherId } } };
        PollSolakaka(ctx);
        assert(ctx.observations.empty() && ctx.claimed.empty());
    }

    // Exact matching only; claimed products are skipped.
    {
        opens = 0;
        PollContext ctx;
        ctx.colls = { Collection(0x3195, L"elan-touchpad"), Collection(0x026F, L"mouse-page", 0x0001, 8),
                      Collection(0x026F, L"feature-only", 0x000A, 0), Collection(0x026E, L"other-len", 0x000A, 64) };
        PollSolakaka(ctx);
        assert(opens == 0 && ctx.observations.empty());
        ctx = {};
        ctx.colls = { Collection(0x026F, L"claimed") };
        ctx.Claim(0x04F3, 0x026F);
        PollSolakaka(ctx);
        assert(opens == 0 && ctx.observations.empty());
    }

    std::puts("Solakaka driver tests passed (receiver, cable, switched off, queue, timeout, malformed, filtering).");
    return 0;
}
