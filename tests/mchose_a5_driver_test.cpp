// Exercise the MCHOSE first-generation A5 mouse driver with a simulated feature-report transport.
#include "../src/drivers/drivers.h"

#include <cassert>
#include <cstdio>

namespace {
std::vector<std::vector<BYTE>> replies;
std::vector<std::vector<BYTE>> features;
std::vector<int> openedIfaces;
int opens = 0;
bool openOk = true;
bool setOk = true;

HidColl Collection(USHORT pid, USHORT page = 0xFFFF, USHORT featLen = 65, int iface = 2) {
    HidColl c;
    c.vid = 0x2023;
    c.pid = pid;
    c.iface = iface;
    c.path = L"mchose-a5-receiver";
    c.caps.UsagePage = page;
    c.caps.Usage = 0x0001;
    c.caps.FeatureReportByteLength = featLen;
    return c;
}

std::vector<BYTE> Request(size_t len = 65) {
    std::vector<BYTE> r(len, 0);
    r[0] = 0x00;
    r[3] = 0x02;
    r[4] = 0x02;
    r[5] = 0x00;
    r[6] = 0x83;
    return r;
}

// Windows-style reply: report ID first, then the A1 marker, page, command, charging, level.
std::vector<BYTE> Reply(BYTE level, BYTE charging, bool reportIdFirst = true, BYTE marker = 0xA1) {
    std::vector<BYTE> r(65, 0);
    size_t at = reportIdFirst ? 1 : 0;
    r[at] = marker;
    r[at + 4] = 0x00;
    r[at + 5] = 0x83;
    r[at + 6] = charging;
    r[at + 7] = level;
    return r;
}

void Reset() {
    replies.clear();
    features.clear();
    openedIfaces.clear();
    opens = 0;
}
}  // namespace

bool HidDev::OpenFeatureOnly(const HidColl& c) {
    ++opens;
    openedIfaces.push_back(c.iface);
    if (!openOk) return false;
    c_ = c;
    h_ = reinterpret_cast<HANDLE>(1);
    overlapped_ = true;
    return true;
}
void HidDev::Close() { h_ = INVALID_HANDLE_VALUE; }
bool HidDev::SetFeature(const std::vector<BYTE>& data) {
    features.push_back(data);
    return setOk;
}
bool HidDev::GetFeature(BYTE reportId, std::vector<BYTE>& out) {
    assert(reportId == 0x00);
    if (replies.empty()) return false;
    out = replies.front();
    replies.erase(replies.begin());
    return true;
}
std::wstring Hex4(USHORT v) {
    wchar_t text[8];
    swprintf(text, 8, L"%04X", v);
    return text;
}

int main() {
    openOk = setOk = true;

    // A receiver that never answers is not shown before the mouse has ever answered.
    {
        Reset();
        PollContext ctx;
        ctx.colls = { Collection(0xF015) };
        PollMchoseA5(ctx);
        assert(features.size() == 2);  // the retry at attempt 3 re-sends the request
        assert(ctx.observations.empty() && !ctx.IsClaimed(0x2023, 0xF015));
    }

    // Every model: one read-only feature request, reply with A1 marker and report ID first.
    struct Model { USHORT pid; const wchar_t* name; bool cable; };
    const Model models[] = {
        { 0xF013, L"MCHOSE A5 Pro / Pro Max", false },
        { 0xF015, L"MCHOSE A5 Pro / Pro Max", false },
        { 0xF017, L"MCHOSE A5 Pro", true },
        { 0xF018, L"MCHOSE A5 Pro Max", false },
        { 0xF019, L"MCHOSE A5 Pro Max", true },
    };
    for (const Model& m : models) {
        Reset();
        replies = { Reply(67, 1) };
        PollContext ctx;
        ctx.colls = { Collection(m.pid) };
        PollMchoseA5(ctx);
        assert(opens == 1 && features.size() == 1);
        assert(features[0] == Request());
        assert(ctx.observations.size() == 1 && ctx.IsClaimed(0x2023, m.pid));
        const auto& o = ctx.observations[0];
        assert(o.identity.source == DeviceSource::Builtin);
        assert(o.identity.vid == 0x2023 && o.identity.pid == m.pid);
        assert(o.identity.legacyKey == std::wstring(L"mchose-a5:") + Hex4(m.pid));
        assert(o.identity.instance.empty());
        assert(o.name == m.name && o.kind == DeviceKind::Mouse);
        assert(o.via == (m.cable ? L"USB cable" : L"2.4 GHz receiver"));
        assert(o.percent == 67 && o.charging && !o.asleep && o.connected);
    }

    // The alternate marker position (no leading report ID) and the clamp above 100 are accepted.
    {
        Reset();
        replies = { Reply(120, 0, false) };
        PollContext ctx;
        ctx.colls = { Collection(0xF013) };
        PollMchoseA5(ctx);
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 100 &&
               !ctx.observations[0].charging);
    }

    // Malformed replies are skipped until a valid one arrives in the same eight-read loop.
    {
        Reset();
        auto badMarker = Reply(50, 0, true, 0xA3);
        auto wrongPage = Reply(50, 0);
        wrongPage[5] = 0x01;
        auto wrongCommand = Reply(50, 0);
        wrongCommand[6] = 0x84;
        auto badLevel = Reply(0xFF, 0);
        replies = { badMarker, wrongPage, wrongCommand, badLevel, Reply(42, 0) };
        PollContext ctx;
        ctx.colls = { Collection(0xF015) };
        PollMchoseA5(ctx);
        assert(features.size() == 2 && ctx.observations.size() == 1 &&
               ctx.observations[0].percent == 42);
    }

    // After one valid answer, a silent wireless receiver stays listed as asleep with no fake 0 %.
    {
        Reset();
        replies = { Reply(55, 0) };
        PollContext first;
        first.colls = { Collection(0xF018) };
        PollMchoseA5(first);
        assert(first.observations.size() == 1 && first.observations[0].percent == 55);
        Reset();
        PollContext second;
        second.colls = { Collection(0xF018) };
        PollMchoseA5(second);
        assert(second.observations.size() == 1 && second.observations[0].asleep &&
               second.observations[0].percent == -1 && second.IsClaimed(0x2023, 0xF018));
    }

    // A cable that stops answering is never kept as an asleep row.
    {
        Reset();
        replies = { Reply(55, 0) };
        PollContext first;
        first.colls = { Collection(0xF019) };
        PollMchoseA5(first);
        assert(first.observations.size() == 1);
        Reset();
        PollContext second;
        second.colls = { Collection(0xF019) };
        PollMchoseA5(second);
        assert(second.observations.empty() && !second.IsClaimed(0x2023, 0xF019));
    }

    // Failed open / failed SetFeature produce nothing and do not claim.
    {
        Reset();
        openOk = false;
        PollContext ctx;
        ctx.colls = { Collection(0xF013) };
        PollMchoseA5(ctx);
        assert(opens == 1 && features.empty() && ctx.observations.empty());
        openOk = true;
        Reset();
        setOk = false;
        PollContext fail;
        fail.colls = { Collection(0xF013) };
        PollMchoseA5(fail);
        assert(features.size() == 1 && fail.observations.empty() && fail.claimed.empty());
        setOk = true;
    }

    // Interface 2 is preferred when the same product exposes several matching collections.
    {
        Reset();
        replies = { Reply(64, 0) };
        PollContext ctx;
        ctx.colls = { Collection(0xF013, 0xFFFF, 65, 1), Collection(0xF013, 0xFFFF, 65, 2) };
        PollMchoseA5(ctx);
        assert(openedIfaces.size() == 1 && openedIfaces[0] == 2);
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 64);
    }

    // Layout gates and already-claimed model: never opened.
    for (int fault = 0; fault < 4; ++fault) {
        Reset();
        auto c = Collection(0xF013);
        if (fault == 0) c.vid = 0x2024;
        if (fault == 1) c.pid = 0xF01A;
        if (fault == 2) c.caps.UsagePage = 0xFFFE;
        if (fault == 3) c.caps.FeatureReportByteLength = 64;
        PollContext ctx;
        ctx.colls = { c };
        PollMchoseA5(ctx);
        assert(opens == 0 && features.empty() && ctx.observations.empty());
    }
    {
        Reset();
        PollContext ctx;
        ctx.colls = { Collection(0xF013) };
        ctx.Claim(0x2023, 0xF013);
        PollMchoseA5(ctx);
        assert(opens == 0 && features.empty() && ctx.observations.empty());
    }

    std::puts("mchose_a5 driver test passed");
    return 0;
}
