// Exercise the AJAZZ AK992 driver with a simulated HID transport; no hardware access.
#include "../src/drivers/drivers.h"

#include <cassert>
#include <cstdio>

namespace {
enum class Kind { Valid, WrongId, WrongSeq, WrongCommand, NonZeroOffset, BadLevel, BadCharge, Short, Silent };
struct ReplySpec {
    Kind kind;
    BYTE percent;
    BYTE charging;
};
std::vector<ReplySpec> pending;
std::vector<std::vector<BYTE>> writes;
int opens = 0;
int reads = 0;
bool openOk = true;
bool writeOk = true;

HidColl Collection(USHORT vid = 0x320F, USHORT pid = 0x50C3, int iface = 1, USHORT page = 0xFF1C,
                   USHORT usage = 0x0092, USHORT len = 64, USHORT feat = 0) {
    HidColl c;
    c.vid = vid;
    c.pid = pid;
    c.iface = iface;
    c.path = L"ajazz-ak992-receiver";
    c.caps.UsagePage = page;
    c.caps.Usage = usage;
    c.caps.InputReportByteLength = len;
    c.caps.OutputReportByteLength = len;
    c.caps.FeatureReportByteLength = feat;
    return c;
}

PollContext Poll(std::vector<ReplySpec> replies, std::vector<HidColl> colls) {
    pending = std::move(replies);
    writes.clear();
    opens = reads = 0;
    PollContext ctx;
    ctx.colls = std::move(colls);
    PollAjazzAk992(ctx);
    return ctx;
}

PollContext Poll(std::vector<ReplySpec> replies, HidColl c = Collection()) {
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
    assert(timeoutMs == 300);
    writes.push_back(data);
    return writeOk;
}
int HidDev::Read(std::vector<BYTE>& out, int timeoutMs) {
    assert(timeoutMs > 0 && timeoutMs <= 600);
    ++reads;
    if (pending.empty()) return -1;
    ReplySpec spec = pending.front();
    pending.erase(pending.begin());
    if (spec.kind == Kind::Silent) return -1;
    assert(!writes.empty() && writes.back().size() == 4);
    const BYTE low = writes.back()[1], high = writes.back()[2];
    std::vector<BYTE> r(64, 0);
    r[0] = 0x04;
    r[1] = low;
    r[2] = high;
    r[3] = 0x1A;
    r[8] = spec.percent;
    r[9] = spec.charging;
    switch (spec.kind) {
        case Kind::WrongId: r[0] = 0x05; break;
        case Kind::WrongSeq: r[1] = (BYTE)(low + 1); break;
        case Kind::WrongCommand: r[3] = 0x1B; break;
        case Kind::NonZeroOffset: r[5] = 1; break;
        case Kind::BadLevel: r[8] = 101; break;
        case Kind::BadCharge: r[9] = 3; break;
        case Kind::Short: r.resize(9); break;
        default: break;
    }
    out = std::move(r);
    return (int)out.size();
}

int main() {
    openOk = writeOk = true;

    // One read-only EVision battery query, then a valid reply on the numbered 64-byte collection.
    {
        auto ctx = Poll({ { Kind::Valid, 85, 0 } });
        assert(opens == 1 && writes.size() == 1 && reads == 1);
        assert(writes[0][0] == 0x04 && writes[0][3] == 0x1A && writes[0].size() == 4);
        assert(ctx.observations.size() == 1 && ctx.IsClaimed(0x320F, 0x50C3));
        const auto& o = ctx.observations[0];
        assert(o.identity.source == DeviceSource::Builtin);
        assert(o.identity.vid == 0x320F && o.identity.pid == 0x50C3);
        assert(o.identity.legacyKey == L"ajazz-ak992:320F:50C3" && o.identity.instance.empty());
        assert(o.name == L"AJAZZ AK992" && o.kind == DeviceKind::Keyboard);
        assert(o.via == L"2.4 GHz receiver" && o.percent == 85);
        assert(!o.charging && !o.full && !o.asleep && o.connected);
        assert(o.graceSec == 1800);
    }

    // Charging states 1 and 2, plus the boundary levels 0 and 100.
    {
        auto ctx = Poll({ { Kind::Valid, 0, 1 } });
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 0 && ctx.observations[0].charging);
        ctx = Poll({ { Kind::Valid, 100, 2 } });
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 100 && ctx.observations[0].charging);
    }

    // Malformed and unrelated replies are skipped until a matching reply arrives.
    {
        std::vector<ReplySpec> input = {
            { Kind::WrongId, 50, 0 },      { Kind::WrongSeq, 50, 0 },    { Kind::WrongCommand, 50, 0 },
            { Kind::NonZeroOffset, 50, 0 }, { Kind::BadLevel, 101, 0 },   { Kind::BadCharge, 50, 3 },
            { Kind::Short, 50, 0 },        { Kind::Valid, 42, 1 },
        };
        auto ctx = Poll(input);
        assert(writes.size() == 1 && ctx.observations.size() == 1);
        assert(ctx.observations[0].percent == 42 && ctx.observations[0].charging);
    }

    // Silence and write failure never report 0 % or claim the model.
    {
        auto ctx = Poll({});
        assert(writes.size() == 1 && ctx.observations.empty() && !ctx.IsClaimed(0x320F, 0x50C3));
        writeOk = false;
        ctx = Poll({ { Kind::Valid, 50, 0 } });
        assert(writes.size() == 1 && ctx.observations.empty() && ctx.claimed.empty());
        writeOk = true;
    }

    // Failed open reports nothing.
    {
        openOk = false;
        auto ctx = Poll({ { Kind::Valid, 50, 0 } });
        assert(opens == 1 && reads == 0 && ctx.observations.empty());
        openOk = true;
    }

    // Collection layout gates.
    for (int fault = 0; fault < 7; ++fault) {
        auto c = Collection();
        if (fault == 0) c.iface = 0;
        if (fault == 1) c.caps.UsagePage = 0xFF1B;
        if (fault == 2) c.caps.Usage = 0x0093;
        if (fault == 3) --c.caps.InputReportByteLength;
        if (fault == 4) --c.caps.OutputReportByteLength;
        if (fault == 5) c.caps.FeatureReportByteLength = 1;
        if (fault == 6) c.pid = 0x50C4;
        auto ctx = Poll({ { Kind::Valid, 50, 0 } }, c);
        assert(opens == 0 && writes.empty() && reads == 0 && ctx.observations.empty());
    }

    // Already claimed by another driver: untouched.
    {
        PollContext ctx;
        ctx.colls = { Collection() };
        ctx.Claim(0x320F, 0x50C3);
        PollAjazzAk992(ctx);
        assert(opens == 0 && writes.empty() && ctx.observations.empty());
    }

    std::puts("ajazz_ak992 driver test passed");
    return 0;
}
