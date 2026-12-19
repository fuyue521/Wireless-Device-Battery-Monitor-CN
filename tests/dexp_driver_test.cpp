// Exercise the DEXP GS Flare driver with a simulated HID transport; no hardware access.
#include "../src/drivers/drivers.h"

#include <cassert>
#include <cstdio>

namespace {
std::vector<std::vector<BYTE>> replies;
std::vector<std::vector<BYTE>> writes;
int opens = 0;
bool openOk = true;

HidColl Collection(USHORT vid = 0x32C2, USHORT pid = 0x0027, USHORT page = 0xFF0F, USHORT usage = 0x0001,
                   USHORT inLen = 32, USHORT outLen = 16) {
    HidColl c;
    c.vid = vid;
    c.pid = pid;
    c.path = L"dexp-receiver";
    c.caps.UsagePage = page;
    c.caps.Usage = usage;
    c.caps.InputReportByteLength = inLen;
    c.caps.OutputReportByteLength = outLen;
    return c;
}

std::vector<BYTE> Reply(BYTE level, bool linked, BYTE header = 0x0E, BYTE command = 0x20) {
    std::vector<BYTE> r(32, 0);
    r[0] = header;
    r[1] = command;
    r[8] = level;
    r[9] = linked ? BYTE(0x80) : BYTE(0x00);
    return r;
}

PollContext Poll(std::vector<std::vector<BYTE>> input, HidColl c = Collection()) {
    replies = std::move(input);
    writes.clear();
    opens = 0;
    PollContext ctx;
    ctx.colls = { c };
    PollDexp(ctx);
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
bool HidDev::Write(const std::vector<BYTE>& data, int timeoutMs) {
    assert(timeoutMs == 500);
    writes.push_back(data);
    return true;
}
int HidDev::Read(std::vector<BYTE>& out, int timeoutMs) {
    assert(timeoutMs > 0 && timeoutMs <= 200);
    if (replies.empty()) return -1;
    out = replies.front();
    replies.erase(replies.begin());
    return (int)out.size();
}
std::wstring Hex4(USHORT v) {
    wchar_t text[8];
    swprintf(text, 8, L"%04X", v);
    return text;
}

int main() {
    openOk = true;

    // One read-only status request: 16-byte output 0E 20, 32-byte reply with level at 8, link at 9.
    {
        auto ctx = Poll({ Reply(0x80 | 55, true) });
        assert(opens == 1 && writes.size() == 1);
        assert(writes[0].size() == 16 && writes[0][0] == 0x0E && writes[0][1] == 0x20);
        assert(ctx.observations.size() == 1 && ctx.IsClaimed(0x32C2, 0x0027));
        const auto& o = ctx.observations[0];
        assert(o.identity.source == DeviceSource::Builtin);
        assert(o.identity.vid == 0x32C2 && o.identity.pid == 0x0027);
        assert(o.identity.legacyKey == L"dexp:0027" && o.identity.instance.empty());
        assert(o.name == L"DEXP GS Flare" && o.kind == DeviceKind::Mouse);
        assert(o.via == L"2.4 GHz receiver" && o.percent == 55 && o.charging && o.connected);
    }

    // Boundary levels 0 and 100, not charging.
    for (BYTE level : { BYTE(0), BYTE(100) }) {
        auto ctx = Poll({ Reply(level, true) });
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == level &&
               !ctx.observations[0].charging && ctx.observations[0].connected);
    }

    // Mouse not linked: receiver stays listed offline with no invented level.
    {
        auto ctx = Poll({ Reply(55, false) });
        assert(ctx.observations.size() == 1 && !ctx.observations[0].connected &&
               ctx.observations[0].percent == -1 && !ctx.observations[0].charging);
    }

    // Linked but out-of-range level: connected, no percentage shown.
    {
        auto ctx = Poll({ Reply(0x7F, true) });
        assert(ctx.observations.size() == 1 && ctx.observations[0].connected &&
               ctx.observations[0].percent == -1);
    }

    // Malformed replies are skipped until a valid one arrives.
    {
        auto wrongHeader = Reply(50, true); wrongHeader[0] = 0x0F;
        auto wrongCommand = Reply(50, true); wrongCommand[1] = 0x21;
        auto tooShort = Reply(50, true); tooShort.resize(9);
        replies = { wrongHeader, wrongCommand, tooShort, Reply(42, true, 0x0E, 0x20) };
        writes.clear(); opens = 0;
        PollContext ctx;
        ctx.colls = { Collection() };
        PollDexp(ctx);
        assert(writes.size() == 1 && ctx.observations.size() == 1 && ctx.observations[0].percent == 42);
    }

    // Silence and failed open produce nothing and do not claim.
    {
        auto ctx = Poll({});
        assert(writes.size() == 1 && ctx.observations.empty() && !ctx.IsClaimed(0x32C2, 0x0027));
        openOk = false;
        ctx = Poll({ Reply(50, true) });
        assert(writes.empty() && ctx.observations.empty());
        openOk = true;
    }

    // Layout gates and already-claimed model.
    for (int fault = 0; fault < 6; ++fault) {
        auto c = Collection();
        if (fault == 0) c.vid = 0x32C3;
        if (fault == 1) c.pid = 0x0028;
        if (fault == 2) c.caps.UsagePage = 0xFF0E;
        if (fault == 3) c.caps.Usage = 0x0002;
        if (fault == 4) c.caps.InputReportByteLength = 31;
        if (fault == 5) c.caps.OutputReportByteLength = 15;
        auto ctx = Poll({ Reply(50, true) }, c);
        assert(opens == 0 && writes.empty() && ctx.observations.empty());
    }
    {
        PollContext ctx;
        ctx.colls = { Collection() };
        ctx.Claim(0x32C2, 0x0027);
        PollDexp(ctx);
        assert(opens == 0 && writes.empty() && ctx.observations.empty());
    }

    std::puts("dexp driver test passed");
    return 0;
}
