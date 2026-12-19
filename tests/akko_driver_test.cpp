// Exercise the Akko dongle driver with a simulated HID transport; no hardware access.
#include "../src/drivers/drivers.h"

#include <cassert>
#include <cstdio>

namespace {
std::vector<std::vector<BYTE>> replies;
std::vector<std::vector<BYTE>> writes;
std::vector<USHORT> opened;
int opens = 0;
bool openOk = true;
bool writeOk = true;

HidColl Collection(USHORT pid = 0x000C, USHORT page = 0xFF1C, USHORT usage = 0x0092, USHORT len = 64) {
    HidColl c;
    c.vid = 0x38EE;
    c.pid = pid;
    c.iface = 1;
    c.path = L"akko-receiver";
    c.caps.UsagePage = page;
    c.caps.Usage = usage;
    c.caps.InputReportByteLength = len;
    c.caps.OutputReportByteLength = len;
    return c;
}

std::vector<BYTE> Reply(BYTE percent, BYTE charging = 0) {
    std::vector<BYTE> r(64, 0);
    r[0] = 0x04;
    r[3] = 0x1A;
    r[8] = percent;
    r[9] = charging;
    return r;
}

PollContext Poll(std::vector<std::vector<BYTE>> input, std::vector<HidColl> colls) {
    replies = std::move(input);
    writes.clear();
    opened.clear();
    opens = 0;
    PollContext ctx;
    ctx.colls = std::move(colls);
    PollAkko(ctx);
    return ctx;
}

PollContext Poll(std::vector<std::vector<BYTE>> input, HidColl c = Collection()) {
    return Poll(std::move(input), std::vector<HidColl>{ c });
}
}  // namespace

bool HidDev::Open(const HidColl& c) {
    ++opens;
    opened.push_back(c.pid);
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
    assert(timeoutMs > 0 && timeoutMs <= 400);
    if (c_.path == L"first") return -1;  // the silent receiver keeps its own reply queue empty
    if (replies.empty()) return -1;
    out = replies.front();
    replies.erase(replies.begin());
    return (int)out.size();
}

int main() {
    openOk = true;
    writeOk = true;
    // The only frame the driver may send: report 4, checksum of bytes 3..63 in 1..2, command 1A,
    // payload 03 00 00 55. The checksum is packed from the protocol definition, not recomputed here.
    std::vector<BYTE> expected(64, 0);
    expected[0] = 0x04;
    expected[1] = 0x72;
    expected[2] = 0x00;
    expected[3] = 0x1A;
    expected[4] = 0x03;
    expected[7] = 0x55;

    // Discharging 75 % on the V9 Dash Pro receiver (38EE:000C).
    {
        auto ctx = Poll({ Reply(75, 0) }, Collection(0x000C));
        assert(writes.size() == 1 && writes[0] == expected);
        assert(ctx.observations.size() == 1 && ctx.IsClaimed(0x38EE, 0x000C));
        const auto& o = ctx.observations[0];
        assert(o.identity.source == DeviceSource::Builtin);
        assert(o.identity.vid == 0x38EE && o.identity.pid == 0x000C);
        assert(o.identity.legacyKey == L"akko:38ee:000c" && o.identity.instance.empty());
        assert(o.name == L"Akko V9 Dash Pro" && o.kind == DeviceKind::Mouse);
        assert(o.via == L"2.4 GHz receiver" && o.percent == 75);
        assert(!o.charging && !o.full && !o.asleep && o.connected);
        assert(o.graceSec == 1800);
    }

    // Charging reply and the Dash V9 Ultra model (38EE:000F).
    {
        auto ctx = Poll({ Reply(100, 1) }, Collection(0x000F));
        assert(ctx.observations.size() == 1 && ctx.IsClaimed(0x38EE, 0x000F));
        const auto& o = ctx.observations[0];
        assert(o.identity.pid == 0x000F && o.identity.legacyKey == L"akko:38ee:000f");
        assert(o.name == L"Akko Dash V9 Ultra" && o.percent == 100 && o.charging && !o.full);
    }

    // 0 % is a valid reading.
    {
        auto ctx = Poll({ Reply(0, 0) }, Collection());
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 0);
    }

    // Unrelated, truncated and out-of-range replies are skipped until a matching one arrives.
    {
        std::vector<BYTE> noise(64, 0x11), wrongId = Reply(50), wrongType = Reply(50), badLevel = Reply(101);
        wrongId[0] = 0x05;
        wrongType[3] = 0x1B;
        auto ctx = Poll({ noise, std::vector<BYTE>{0x04, 0x1A}, wrongId, wrongType, badLevel, Reply(37, 1) },
                         Collection());
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 37 && ctx.observations[0].charging);
        assert(writes.size() == 1);
    }

    // Silence: two attempts, then nothing is reported and the model stays unclaimed.
    {
        auto ctx = Poll({});
        assert(writes.size() == 2 && ctx.observations.empty() && !ctx.IsClaimed(0x38EE, 0x000C));
        assert(ctx.claimedInstances.empty());
    }

    // Write failure stops immediately and does not retry.
    {
        writeOk = false;
        auto ctx = Poll({ Reply(50) });
        assert(writes.size() == 1 && ctx.observations.empty() && !ctx.IsClaimed(0x38EE, 0x000C));
        writeOk = true;
    }

    // A failed open reports nothing.
    {
        openOk = false;
        auto ctx = Poll({ Reply(50) });
        assert(opens == 1 && writes.empty() && ctx.observations.empty());
        openOk = true;
    }

    // Collection layout gates: page, usage, report lengths and PID are exact.
    for (int fault = 0; fault < 6; ++fault) {
        auto c = Collection();
        if (fault == 0) c.caps.UsagePage = 0xFF1B;
        if (fault == 1) c.caps.Usage = 0x0093;
        if (fault == 2) --c.caps.InputReportByteLength;
        if (fault == 3) --c.caps.OutputReportByteLength;
        if (fault == 4) c.pid = 0x000D;
        if (fault == 5) c.vid = 0x3554;
        auto ctx = Poll({ Reply(50) }, c);
        assert(opens == 0 && writes.empty() && ctx.observations.empty() && ctx.claimed.empty());
    }

    // Already claimed by an earlier driver: never opened.
    {
        PollContext ctx;
        ctx.colls = { Collection() };
        ctx.Claim(0x38EE, 0x000C);
        PollAkko(ctx);
        assert(opens == 0 && writes.empty() && ctx.observations.empty());
    }

    // The first collection being silent does not hide a second receiver of the same model.
    {
        auto c1 = Collection(), c2 = Collection();
        c1.path = L"first";
        c2.path = L"second";
        auto ctx = Poll({ Reply(42) }, std::vector<HidColl>{ c1, c2 });
        assert(opens == 2 && writes.size() == 3 && ctx.observations.size() == 1 && ctx.observations[0].percent == 42);
        assert(ctx.IsClaimed(0x38EE, 0x000C));
    }

    // Two different models in one poll are both reported.
    {
        auto ctx = Poll({ Reply(61), Reply(90) }, std::vector<HidColl>{ Collection(0x000C), Collection(0x000F) });
        assert(ctx.observations.size() == 2);
        assert(ctx.observations[0].percent == 61 && ctx.observations[1].percent == 90);
        assert(ctx.IsClaimed(0x38EE, 0x000C) && ctx.IsClaimed(0x38EE, 0x000F));
    }

    std::puts("akko driver test passed");
    return 0;
}
