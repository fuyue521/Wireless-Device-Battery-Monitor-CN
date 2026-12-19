// Exercise the Thunderobot ML903 NearLink driver with a simulated HID transport; no hardware access.
#include "../src/drivers/drivers.h"

#include <cassert>
#include <cstdio>

namespace {
std::vector<BYTE> reply;
int opens = 0;
bool openOk = true;
bool writeOk = true;
bool hasReply = true;

HidColl Collection(USHORT vid = 0x369B, USHORT pid = 0x0024, USHORT page = 0xFFA0, USHORT usage = 0x0002,
                   USHORT inLen = 64, USHORT outLen = 64) {
    HidColl c;
    c.vid = vid;
    c.pid = pid;
    c.path = L"ml903-nearlink";
    c.caps.UsagePage = page;
    c.caps.Usage = usage;
    c.caps.InputReportByteLength = inLen;
    c.caps.OutputReportByteLength = outLen;
    return c;
}

std::vector<BYTE> Reply(BYTE level, BYTE header = 0xA1, BYTE marker = 0x25) {
    std::vector<BYTE> r(64, 0);
    r[0] = header;
    r[1] = 0x02;
    r[20] = 0x02;
    r[21] = marker;
    r[22] = level;
    return r;
}

PollContext Poll(std::vector<HidColl> colls) {
    opens = 0;
    PollContext ctx;
    ctx.colls = std::move(colls);
    PollMl903Nearlink(ctx);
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
int HidDev::WriteAndRead(const std::vector<BYTE>& req, std::vector<BYTE>& out, int timeoutMs,
                         bool* writeSucceeded) {
    assert(timeoutMs == 1000);
    assert(req.size() == 64 && req[0] == 0xA0 && req[1] == 0x02);
    if (writeSucceeded) *writeSucceeded = writeOk;
    if (!writeOk) return -1;
    if (!hasReply) return -1;
    out = reply;
    return (int)out.size();
}
std::wstring Hex4(USHORT v) {
    wchar_t text[8];
    swprintf(text, 8, L"%04X", v);
    return text;
}

int main() {
    openOk = writeOk = hasReply = true;
    struct Case { USHORT pid; const wchar_t* key; };
    const Case cases[] = {
        { 0x0024, L"thunderobot:ml903:nearlink" },
        { 0x0114, L"thunderobot:ml903:nearlink:0114" },
        { 0x0134, L"thunderobot:ml903:nearlink:0134" },
    };
    for (const Case& c : cases) {
        reply = Reply(73);
        auto ctx = Poll({ Collection(0x369B, c.pid) });
        assert(opens == 1 && ctx.observations.size() == 1 && ctx.IsClaimed(0x369B, c.pid));
        const auto& o = ctx.observations[0];
        assert(o.identity.source == DeviceSource::Builtin);
        assert(o.identity.vid == 0x369B && o.identity.pid == c.pid);
        assert(o.identity.legacyKey == c.key && o.identity.instance.empty());
        assert(o.name == L"Thunderobot ML903" && o.kind == DeviceKind::Mouse);
        assert(o.via == L"NearLink receiver" && o.percent == 73 && !o.asleep && o.graceSec == 1800);
        assert(!o.charging);
    }

    // Boundary levels 0 and 100, and a second receiver of another supported PID at once.
    for (BYTE level : { BYTE(0), BYTE(100) }) {
        reply = Reply(level);
        auto ctx = Poll({ Collection() });
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == level &&
               !ctx.observations[0].asleep);
    }
    // The driver has one global reply per query; each supported PID is polled independently.
    {
        reply = Reply(55);
        auto ctx = Poll({ Collection(0x369B, 0x0024), Collection(0x369B, 0x0134) });
        assert(ctx.observations.size() == 2);
        assert(ctx.observations[0].identity.pid == 0x0024 && ctx.observations[1].identity.pid == 0x0134);
    }

    // Malformed replies, silence and failed open keep the receiver listed as asleep, never a fake level.
    for (int fault = 0; fault < 5; ++fault) {
        reply = Reply(50);
        if (fault == 0) reply[0] = 0xA0;
        if (fault == 1) reply[1] = 0x03;
        if (fault == 2) reply[20] = 0x03;
        if (fault == 3) reply[21] = 0x26;
        if (fault == 4) reply[22] = 101;
        auto ctx = Poll({ Collection() });
        assert(ctx.observations.size() == 1 && ctx.observations[0].asleep &&
               ctx.observations[0].percent == -1 && ctx.IsClaimed(0x369B, 0x0024));
    }
    {
        reply = Reply(50);
        reply.resize(63);
        auto ctx = Poll({ Collection() });
        assert(ctx.observations.size() == 1 && ctx.observations[0].asleep &&
               ctx.observations[0].percent == -1);
    }
    hasReply = false;
    {
        auto ctx = Poll({ Collection() });
        assert(ctx.observations.size() == 1 && ctx.observations[0].asleep &&
               ctx.observations[0].percent == -1);
    }
    hasReply = true;
    writeOk = false;
    {
        auto ctx = Poll({ Collection() });
        assert(ctx.observations.size() == 1 && ctx.observations[0].asleep &&
               ctx.observations[0].percent == -1);
    }
    writeOk = true;
    openOk = false;
    {
        auto ctx = Poll({ Collection() });
        assert(opens == 1 && ctx.observations.size() == 1 && ctx.observations[0].asleep &&
               ctx.observations[0].percent == -1 && ctx.IsClaimed(0x369B, 0x0024));
    }
    openOk = true;

    // Layout gates and already-claimed PID.
    for (int fault = 0; fault < 6; ++fault) {
        auto c = Collection();
        if (fault == 0) c.vid = 0x369C;
        if (fault == 1) c.pid = 0x0025;
        if (fault == 2) c.caps.UsagePage = 0xFFA1;
        if (fault == 3) c.caps.Usage = 0x0003;
        if (fault == 4) c.caps.InputReportByteLength = 63;
        if (fault == 5) c.caps.OutputReportByteLength = 63;
        reply = Reply(50);
        auto ctx = Poll({ c });
        assert(opens == 0 && ctx.observations.empty());
    }
    {
        PollContext ctx;
        ctx.colls = { Collection() };
        ctx.Claim(0x369B, 0x0024);
        PollMl903Nearlink(ctx);
        assert(opens == 0 && ctx.observations.empty());
    }

    std::puts("ml903_nearlink driver test passed");
    return 0;
}
