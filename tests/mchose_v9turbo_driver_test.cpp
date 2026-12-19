// Exercise the production MCHOSE V9 Turbo family headset driver (3837:6009 / 600A / 600D dongle,
// bare "65 01" frame) with simulated replies; no hardware access.
#include "../src/drivers/drivers.h"

#include <algorithm>
#include <cassert>
#include <cstdio>

namespace {
std::vector<std::vector<BYTE>> pending;
int opens = 0;
int writes = 0;
bool openOk = true;
bool emptyProduct = false;

HidColl Collection(USHORT pid = 0x600A, USHORT page = 0xFF90, USHORT usage = 0x0001, USHORT outLen = 65,
                   USHORT inLen = 65) {
    HidColl c;
    c.path = L"mchose-v9turbo";
    c.vid = 0x3837;
    c.pid = pid;
    c.iface = 0;
    c.caps.UsagePage = page;
    c.caps.Usage = usage;
    c.caps.InputReportByteLength = inLen;
    c.caps.OutputReportByteLength = outLen;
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

PollContext Poll(std::vector<std::vector<BYTE>> replies, std::vector<HidColl> colls) {
    pending = std::move(replies);
    writes = 0;
    opens = 0;
    PollContext ctx;
    ctx.colls = std::move(colls);
    PollMchoseV9Turbo(ctx);
    return ctx;
}

PollContext Poll(std::vector<std::vector<BYTE>> replies, const HidColl& c) {
    return Poll(std::move(replies), std::vector<HidColl>{ c });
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
    assert(timeoutMs > 0 && timeoutMs <= 500);
    assert(data == (std::vector<BYTE>{ 0x55, 0x65, 0x01 }));
    ++writes;
    return true;
}
int HidDev::Read(std::vector<BYTE>& out, int timeoutMs) {
    assert(timeoutMs > 0 && timeoutMs <= 1000);
    if (pending.empty()) return -1;
    out = pending.front();
    pending.erase(pending.begin());
    return (int)out.size();
}
std::wstring HidProduct(const HidColl& c) {
    if (emptyProduct) return L"";
    return c.pid == 0x600A ? L"MCHOSE V9 Turbo+" : L"MCHOSE V9 Turbo";
}
std::wstring Hex4(USHORT v) {
    wchar_t text[8];
    swprintf(text, 8, L"%04X", v);
    return text;
}

int main() {
    openOk = true;
    emptyProduct = false;

    // Discharging, as a real V9 Turbo+ dongle answers on FF90:0001.
    {
        auto ctx = Poll({ Frame(64, 2) }, Collection(0x600A));
        assert(opens == 1 && writes == 1);
        assert(ctx.observations.size() == 1 && ctx.IsClaimed(0x3837, 0x600A));
        const auto& o = ctx.observations[0];
        assert(o.identity.source == DeviceSource::Builtin);
        assert(o.identity.vid == 0x3837 && o.identity.pid == 0x600A);
        assert(o.identity.legacyKey == L"mchose:600A" && o.identity.instance.empty());
        assert(o.name == L"MCHOSE V9 Turbo+" && o.kind == DeviceKind::Headset);
        assert(o.via == L"2.4 GHz receiver" && o.percent == 64);
        assert(o.connected && !o.charging && !o.full && !o.asleep && o.graceSec == 1800);
    }

    // Charging and fully charged; the second vendor collection FF82:0001 answers too.
    {
        auto ctx = Poll({ Frame(88, 3) }, Collection(0x600A));
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 88 &&
               ctx.observations[0].charging && !ctx.observations[0].full);
        ctx = Poll({ Frame(100, 4) }, Collection(0x600A));
        assert(ctx.observations.size() == 1 && ctx.observations[0].full && !ctx.observations[0].charging);
        ctx = Poll({ Frame(37, 2) }, Collection(0x600A, 0xFF82, 0x0001));
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 37);
    }

    // Headset off/asleep: dongle answers, entry stays asleep without a fake level.
    {
        auto ctx = Poll({ Frame(0, 26) }, Collection(0x600A));
        assert(ctx.observations.size() == 1 && ctx.observations[0].asleep &&
               ctx.observations[0].percent == -1);
    }

    // Unrelated traffic is ignored; a pushed frame with the same shape also counts.
    {
        auto ctx = Poll({ std::vector<BYTE>(64, 0), Frame(12, 2) }, Collection(0x600A));
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 12 && writes == 1);
        ctx = Poll({ Frame(51, 3) }, Collection(0x600A));
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 51 &&
               ctx.observations[0].charging);
    }

    // Nothing answers: no row, model stays unclaimed.
    {
        auto ctx = Poll({}, Collection(0x600A));
        assert(ctx.observations.empty() && !ctx.IsClaimed(0x3837, 0x600A) && writes == 1);
    }

    // Only FF90:0001 / FF82:0001 with 64-byte-or-longer reports carry this protocol.
    {
        auto ctx = Poll({ Frame(40, 2) }, Collection(0x600A, 0xFF21, 0x0001, 2, 2));
        assert(ctx.observations.empty() && !ctx.IsClaimed(0x3837, 0x600A));
        ctx = Poll({ Frame(40, 2) }, Collection(0x600A, 0xFF22, 0x0001));
        assert(ctx.observations.empty() && !ctx.IsClaimed(0x3837, 0x600A));
        ctx = Poll({ Frame(40, 2) }, Collection(0x6008));
        assert(ctx.observations.empty() && !ctx.IsClaimed(0x3837, 0x6008));
    }

    // The rest of the family uses the same frame but keeps its own key; both dongles report at once.
    {
        auto ctx = Poll({ Frame(30, 2) }, Collection(0x6009));
        assert(ctx.observations.size() == 1 && ctx.observations[0].identity.legacyKey == L"mchose:6009" &&
               ctx.IsClaimed(0x3837, 0x6009));
        ctx = Poll({ Frame(70, 2) }, Collection(0x600D));
        assert(ctx.observations.size() == 1 && ctx.observations[0].identity.legacyKey == L"mchose:600D" &&
               ctx.observations[0].percent == 70);
        ctx = Poll({ Frame(30, 2), Frame(70, 2) }, std::vector<HidColl>{ Collection(0x6009), Collection(0x600D) });
        assert(ctx.observations.size() == 2);
        assert(ctx.observations[0].identity.pid == 0x6009 && ctx.observations[1].identity.pid == 0x600D);
    }

    // Malformed frames/levels are rejected and do not claim the model.
    {
        auto ctx = Poll({ Frame(120, 2) }, Collection(0x600A));
        assert(ctx.observations.empty());
        auto bad = Frame(30, 2);
        bad[1] = 0x64;
        ctx = Poll({ bad }, Collection(0x600A));
        assert(ctx.observations.empty());
    }

    // Empty product strings get the per-PID fallback name.
    {
        emptyProduct = true;
        auto ctx = Poll({ Frame(64, 2) }, Collection(0x600A));
        assert(ctx.observations.size() == 1 && ctx.observations[0].name == L"MCHOSE V9 Turbo+");
        ctx = Poll({ Frame(64, 2) }, Collection(0x6009));
        assert(ctx.observations.size() == 1 && ctx.observations[0].name == L"MCHOSE V9 Turbo");
        emptyProduct = false;
    }

    // Already-claimed model and failed open are skipped.
    {
        opens = 0;
        writes = 0;
        PollContext claimed;
        claimed.colls = { Collection(0x600A) };
        claimed.Claim(0x3837, 0x600A);
        PollMchoseV9Turbo(claimed);
        assert(opens == 0 && claimed.observations.empty());
        openOk = false;
        auto ctx = Poll({ Frame(40, 2) }, Collection(0x6009));
        assert(opens == 1 && writes == 0 && ctx.observations.empty() && !ctx.IsClaimed(0x3837, 0x6009));
        openOk = true;
    }

    std::puts("mchose_v9turbo driver tests passed");
    return 0;
}
