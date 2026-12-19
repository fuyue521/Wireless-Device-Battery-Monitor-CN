// Exercise the production MCHOSE first-generation headset driver (291D:385D dongle, "BLK" protocol)
// with simulated replies; no hardware access.
#include "../src/drivers/drivers.h"

#include <algorithm>
#include <cassert>
#include <cstdio>

namespace {
std::vector<std::vector<BYTE>> pending;
std::vector<std::vector<std::vector<BYTE>>> writeReplies;
int writes = 0;
int opens = 0;
bool openOk = true;
std::wstring product = L"MCHOSE V9 PRO";

HidColl Collection(USHORT page = 0xFF90, USHORT usage = 0x0001, USHORT outLen = 65, USHORT inLen = 65) {
    HidColl c;
    c.path = L"mchose-v9pro";
    c.vid = 0x291D;
    c.pid = 0x385D;
    c.iface = 0;
    c.caps.UsagePage = page;
    c.caps.Usage = usage;
    c.caps.InputReportByteLength = inLen;
    c.caps.OutputReportByteLength = outLen;
    return c;
}

std::vector<BYTE> Reply(BYTE level, BYTE state) {
    std::vector<BYTE> r(64, 0);
    r[0] = 0x55;
    r[1] = 0x65;
    r[2] = level;
    r[3] = state;
    return r;
}

PollContext Poll(std::vector<std::vector<BYTE>> replies, const HidColl& c = Collection(),
                 std::vector<std::vector<std::vector<BYTE>>> perWrite = {}) {
    pending = std::move(replies);
    writeReplies = std::move(perWrite);
    writes = 0;
    opens = 0;
    PollContext ctx;
    ctx.colls = { c };
    PollMchoseV9Pro(ctx);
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
    assert(timeoutMs > 0 && timeoutMs <= 500);
    assert(data == (std::vector<BYTE>{ 0x55, 0x65, 0x01 }));
    ++writes;
    if (writes <= (int)writeReplies.size()) {
        for (const auto& r : writeReplies[writes - 1]) pending.push_back(r);
    }
    return true;
}
int HidDev::Read(std::vector<BYTE>& out, int timeoutMs) {
    assert(timeoutMs > 0 && timeoutMs <= 1000);
    if (pending.empty()) return -1;
    out = pending.front();
    pending.erase(pending.begin());
    return (int)out.size();
}
std::wstring HidProduct(const HidColl&) { return product; }
std::wstring Hex4(USHORT v) {
    wchar_t text[8];
    swprintf(text, 8, L"%04X", v);
    return text;
}

int main() {
    openOk = true;
    product = L"MCHOSE V9 PRO";

    // Discharging: what a real V9 PRO dongle answered (55 65 28 02 = 40 %).
    {
        auto ctx = Poll({ Reply(40, 2) });
        assert(opens == 1 && writes == 1);
        assert(ctx.observations.size() == 1 && ctx.IsClaimed(0x291D, 0x385D));
        const auto& o = ctx.observations[0];
        assert(o.identity.source == DeviceSource::Builtin);
        assert(o.identity.vid == 0x291D && o.identity.pid == 0x385D);
        assert(o.identity.legacyKey == L"mchose:v9pro1" && o.identity.instance.empty());
        assert(o.name == L"MCHOSE V9 PRO" && o.kind == DeviceKind::Headset);
        assert(o.via == L"2.4 GHz receiver" && o.percent == 40);
        assert(o.connected && !o.charging && !o.full && !o.asleep && o.graceSec == 1800);
    }

    // Charging and fully charged states.
    {
        auto ctx = Poll({ Reply(55, 3) });
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 55 &&
               ctx.observations[0].charging && !ctx.observations[0].full);
        ctx = Poll({ Reply(100, 4) });
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 100 &&
               ctx.observations[0].full && !ctx.observations[0].charging);
    }

    // Headset switched off or asleep: the dongle still answers, so the entry stays with no fake 0 %.
    {
        auto ctx = Poll({ Reply(0, 26) });
        assert(ctx.observations.size() == 1 && ctx.observations[0].asleep &&
               ctx.observations[0].percent == -1);
    }

    // Unrelated traffic is ignored, the query is retried once within the deadline.
    {
        auto ctx = Poll({ std::vector<BYTE>(64, 0), Reply(12, 2) });
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 12 && writes == 1);
    }

    // Nothing answers twice: resend once, then the dongle stays listed as asleep.
    {
        auto ctx = Poll({});
        assert(ctx.observations.size() == 1 && ctx.observations[0].asleep &&
               ctx.observations[0].percent == -1 && writes == 2);
        assert(ctx.IsClaimed(0x291D, 0x385D));
    }

    // The first query goes unanswered; the resent one is answered.
    {
        auto ctx = Poll({}, Collection(), { {}, { Reply(66, 2) } });
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 66 &&
               !ctx.observations[0].asleep && writes == 2);
    }

    // 55 0A = headset off: asleep, no resend.
    {
        std::vector<BYTE> off(64, 0);
        off[0] = 0x55; off[1] = 0x0A;
        auto ctx = Poll({ off });
        assert(ctx.observations.size() == 1 && ctx.observations[0].asleep && writes == 1);
    }

    // An unknown state byte or level above 100 is not a level.
    {
        auto ctx = Poll({ Reply(30, 0x07) });
        assert(ctx.observations.size() == 1 && ctx.observations[0].asleep && ctx.observations[0].percent == -1);
        ctx = Poll({ Reply(120, 2) });
        assert(ctx.observations.size() == 1 && ctx.observations[0].asleep && ctx.observations[0].percent == -1);
    }

    // A different collection layout on the same id is not this protocol.
    {
        auto ctx = Poll({ Reply(40, 2) }, Collection(0xFF21, 0x0001));
        assert(ctx.observations.empty() && !ctx.IsClaimed(0x291D, 0x385D) && opens == 0);
    }

    // Product-name fallback and claimed model guard.
    {
        product.clear();
        auto ctx = Poll({ Reply(40, 2) });
        assert(ctx.observations.size() == 1 && ctx.observations[0].name == L"MCHOSE V9 PRO");
        product = L"MCHOSE V9 PRO";
        writes = 0;
        opens = 0;
        PollContext claimed;
        claimed.colls = { Collection() };
        claimed.Claim(0x291D, 0x385D);
        PollMchoseV9Pro(claimed);
        assert(opens == 0 && writes == 0 && claimed.observations.empty());
    }

    // Failed open produces nothing and does not claim.
    {
        openOk = false;
        auto ctx = Poll({ Reply(40, 2) });
        assert(opens == 1 && writes == 0 && ctx.observations.empty() && !ctx.IsClaimed(0x291D, 0x385D));
        openOk = true;
    }

    std::puts("mchose_v9pro driver tests passed");
    return 0;
}
