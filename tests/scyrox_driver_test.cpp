// Exercise the Scyrox V12M driver with a simulated HID transport; no hardware access.
#include "../src/drivers/drivers.h"

#include <cassert>
#include <cstdio>

namespace {
std::vector<std::vector<BYTE>> replies;
std::vector<std::vector<BYTE>> writes;
int opens = 0;
bool openOk = true;

HidColl Collection(USHORT vid = 0x395A, USHORT pid = 0x0006, USHORT page = 0xFF00, USHORT usage = 0x0002,
                   USHORT inLen = 64, USHORT outLen = 64) {
    HidColl c;
    c.vid = vid;
    c.pid = pid;
    c.path = L"scyrox-receiver";
    c.caps.UsagePage = page;
    c.caps.Usage = usage;
    c.caps.InputReportByteLength = inLen;
    c.caps.OutputReportByteLength = outLen;
    return c;
}

std::vector<BYTE> Profile(BYTE level, BYTE active = 0, BYTE stage = 2, BYTE error = 0) {
    std::vector<BYTE> r(64, 0);
    r[0] = 0x08;
    r[1] = 0x01;
    r[3] = 0x01;  // not the end frame
    r[4] = active;
    r[5] = active;
    r[7] = stage;
    r[20] = level;
    r[62] = error;
    return r;
}

PollContext Poll(std::vector<std::vector<BYTE>> input, HidColl c = Collection()) {
    replies = std::move(input);
    writes.clear();
    opens = 0;
    PollContext ctx;
    ctx.colls = { c };
    PollScyrox(ctx);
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
    assert(timeoutMs > 0 && timeoutMs <= 1500);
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

    // One read-only profile query: 64-byte output 08 01 .. 09; battery at byte 20 of the active profile.
    {
        auto ctx = Poll({ Profile(80) });
        assert(opens == 1 && writes.size() == 1);
        assert(writes[0].size() == 64 && writes[0][0] == 0x08 && writes[0][1] == 0x01 &&
               writes[0][63] == 0x09);
        assert(ctx.observations.size() == 1 && ctx.IsClaimed(0x395A, 0x0006));
        const auto& o = ctx.observations[0];
        assert(o.identity.source == DeviceSource::Builtin);
        assert(o.identity.vid == 0x395A && o.identity.pid == 0x0006);
        assert(o.identity.legacyKey == L"scyrox:0006" && o.identity.instance.empty());
        assert(o.name == L"Scyrox V12M" && o.kind == DeviceKind::Mouse);
        assert(o.via == L"2.4 GHz receiver" && o.percent == 80 && !o.charging && o.graceSec == 1800);
    }

    // Boundary percentages 0 and 100 are valid; other profiles/stages are accepted as active frame.
    for (BYTE level : { BYTE(0), BYTE(100) }) {
        auto ctx = Poll({ Profile(level, 3, 5) });
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == level);
    }

    // Axis frames and non-active/error frames are skipped before a valid active profile frame.
    {
        std::vector<BYTE> axis(64, 0); axis[0] = 0x23;
        auto wrongProfile = Profile(50); wrongProfile[4] = 2; wrongProfile[5] = 1;
        auto noStage = Profile(50, 0, 0);
        auto error = Profile(50, 0, 2, 1);
        auto ctx = Poll({ axis, wrongProfile, noStage, error, Profile(42, 1, 3) });
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 42);
    }

    // End frame (byte 3 = 0), out-of-range level, silence and failed open produce nothing and no claim.
    {
        auto end = Profile(50); end[3] = 0;
        assert(Poll({ end }).observations.empty());
        assert(Poll({ Profile(101) }).observations.empty());
        auto ctx = Poll({});
        assert(ctx.observations.empty() && !ctx.IsClaimed(0x395A, 0x0006));
        openOk = false;
        ctx = Poll({ Profile(50) });
        assert(writes.empty() && ctx.observations.empty());
        openOk = true;
    }

    // Layout gates and already-claimed model.
    for (int fault = 0; fault < 6; ++fault) {
        auto c = Collection();
        if (fault == 0) c.vid = 0x395B;
        if (fault == 1) c.pid = 0x0007;
        if (fault == 2) c.caps.UsagePage = 0xFF01;
        if (fault == 3) c.caps.Usage = 0x0001;
        if (fault == 4) c.caps.InputReportByteLength = 63;
        if (fault == 5) c.caps.OutputReportByteLength = 63;
        auto ctx = Poll({ Profile(50) }, c);
        assert(opens == 0 && writes.empty() && ctx.observations.empty());
    }
    {
        PollContext ctx;
        ctx.colls = { Collection() };
        ctx.Claim(0x395A, 0x0006);
        PollScyrox(ctx);
        assert(opens == 0 && writes.empty() && ctx.observations.empty());
    }

    std::puts("scyrox driver test passed");
    return 0;
}
