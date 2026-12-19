// Exercise the iLovBee B98 (258A:01BB) receiver driver with a simulated HID transport.
#include "../src/drivers/drivers.h"

#include <cassert>
#include <cstdio>

namespace {
std::vector<std::vector<BYTE>> replies;
std::vector<std::vector<BYTE>> writes;
int opens = 0;
bool openOk = true;
bool writeOk = true;

HidColl Collection(USHORT pid = 0x01BB, USHORT page = 0xFF02, USHORT usage = 0x0002, USHORT inLen = 20,
                   USHORT outLen = 20,
                   const wchar_t* path = L"\\\\?\\hid#vid_258a&pid_01bb&mi_01&col01#7&1a2b3c&0&0000#{g}") {
    HidColl c;
    c.vid = 0x258A;
    c.pid = pid;
    c.iface = 1;
    c.path = path;
    c.caps.UsagePage = page;
    c.caps.Usage = usage;
    c.caps.InputReportByteLength = inLen;
    c.caps.OutputReportByteLength = outLen;
    return c;
}

// Device -> host frame: 13 <cmd> 01 00 <len> <payload> ... <sum8>.
std::vector<BYTE> Frame(BYTE cmd, std::vector<BYTE> payload) {
    std::vector<BYTE> r(20, 0);
    r[0] = 0x13;
    r[1] = cmd;
    r[2] = 0x01;
    r[4] = (BYTE)payload.size();
    for (size_t i = 0; i < payload.size() && 5 + i < 19; i++) r[5 + i] = payload[i];
    unsigned sum = 0;
    for (int i = 0; i < 19; i++) sum += r[i];
    r[19] = (BYTE)(sum & 0xFF);
    return r;
}

std::vector<BYTE> IdentityReply(BYTE last = 0x10) { return Frame(0x05, { 0x0A, 0x00, 0x00, 0x00, 0x00, last }); }
std::vector<BYTE> BatteryReply(BYTE level, BYTE flags = 0x00) { return Frame(0x4A, { level, flags }); }

// Host -> device request as first sent by the driver (packets byte 0, sum8 in byte 19).
std::vector<BYTE> Request(BYTE cmd) {
    std::vector<BYTE> f(20, 0);
    f[0] = 0x13;
    f[1] = cmd;
    f[19] = (BYTE)((0x13 + cmd) & 0xFF);
    return f;
}

PollContext Poll(std::vector<std::vector<BYTE>> input, std::vector<HidColl> colls) {
    replies = std::move(input);
    writes.clear();
    opens = 0;
    PollContext ctx;
    ctx.colls = std::move(colls);
    PollIlovbee(ctx);
    return ctx;
}

PollContext Poll(std::vector<std::vector<BYTE>> input, HidColl c = Collection()) {
    return Poll(std::move(input), std::vector<HidColl>{ c });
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
    writes.push_back(data);
    return writeOk;
}
int HidDev::Read(std::vector<BYTE>& out, int timeoutMs) {
    assert(timeoutMs > 0 && timeoutMs <= 4000);
    if (replies.empty()) return -1;
    out = replies.front();
    replies.erase(replies.begin());
    return (int)out.size();
}
std::wstring Hex4(USHORT v) {
    wchar_t s[8];
    swprintf(s, 8, L"%04X", v);
    return s;
}

int main() {
    // B98 on 2.4 GHz battery: identity code 0A 00 00 00 00 10, then 0x4A gives 88 % and flags 0x00.
    {
        auto ctx = Poll({ IdentityReply(), BatteryReply(88, 0x00) });
        assert(opens == 1 && writes.size() == 2);
        assert(writes[0] == Request(0x05));
        assert(writes[1] == Request(0x4A));
        assert(ctx.observations.size() == 1 && ctx.IsClaimed(0x258A, 0x01BB));
        const auto& o = ctx.observations[0];
        assert(o.identity.source == DeviceSource::Builtin);
        assert(o.identity.vid == 0x258A && o.identity.pid == 0x01BB);
        assert(o.identity.legacyKey == L"ilovbee:258A:01BB");
        assert(o.identity.instance == L"vid_258a&pid_01bb&mi_01#7&1a2b3c&0");
        assert(o.name == L"iLovBee B98" && o.kind == DeviceKind::Keyboard);
        assert(o.via == L"2.4 GHz receiver" && o.percent == 88);
        assert(!o.charging && !o.full && o.connected && !o.asleep);
        assert(o.graceSec == 1800);
    }

    // Charging: flags 0x10 (AULA F99 Pro document) sets charging; 100 % and 1 % are valid levels.
    {
        auto ctx = Poll({ IdentityReply(), BatteryReply(100, 0x10) });
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 100 && ctx.observations[0].charging);
        ctx = Poll({ IdentityReply(), BatteryReply(1, 0x00) });
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 1 && !ctx.observations[0].charging);
    }

    // A different model code on the same receiver id keeps the generic name.
    {
        auto ctx = Poll({ IdentityReply(0x77), BatteryReply(55, 0x00) });
        assert(ctx.observations.size() == 1 && ctx.observations[0].name == L"2.4G wireless keyboard" &&
               ctx.observations[0].percent == 55);
    }

    // Noise, echoes and damaged frames are skipped until the matching reply arrives.
    {
        std::vector<BYTE> noise = Frame(0x0A, { 0x01 });
        std::vector<BYTE> echo(20, 0);
        std::vector<BYTE> badSum = BatteryReply(50);
        badSum[19] ^= 0x01;
        auto ctx = Poll({ noise, IdentityReply(), echo, badSum, BatteryReply(37, 0x10) });
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 37 && ctx.observations[0].charging);
    }

    // Out-of-range levels (0 and 101) are rejected: no observation, receiver stays unclaimed.
    for (BYTE bad : { (BYTE)0, (BYTE)101 }) {
        auto ctx = Poll({ IdentityReply(), BatteryReply(bad) });
        assert(writes.size() == 2 && ctx.observations.empty() && !ctx.IsClaimed(0x258A, 0x01BB));
    }

    // Unrelated HID collections on the same receiver id are never opened.
    {
        auto ctx = Poll({}, std::vector<HidColl>{ Collection(0x01BB, 0xFF00, 0x0001, 6, 0), Collection(0x01BB, 0x0001, 0x0006, 16, 0) });
        assert(opens == 0 && writes.empty() && ctx.observations.empty() && !ctx.IsClaimed(0x258A, 0x01BB));
    }

    // Silence: both queries give up after one write and nothing is reported or claimed.
    {
        auto ctx = Poll({});
        assert(opens == 1 && writes.size() == 2 && ctx.observations.empty() && !ctx.IsClaimed(0x258A, 0x01BB));
        assert(ctx.claimedInstances.empty());
    }

    // Write failure stops immediately; an unopenable collection is skipped.
    {
        writeOk = false;
        auto ctx = Poll({ IdentityReply(), BatteryReply(88) });
        assert(writes.size() == 2 && ctx.observations.empty() && !ctx.IsClaimed(0x258A, 0x01BB));
        writeOk = true;

        openOk = false;
        ctx = Poll({ IdentityReply(), BatteryReply(88) });
        assert(opens == 1 && writes.empty() && ctx.observations.empty());
        openOk = true;
    }

    // Two identical receivers are polled and claimed per physical instance.
    {
        const wchar_t* p1 = L"\\\\?\\hid#vid_258a&pid_01bb&mi_01&col01#7&1a2b3c&0&0000#{g}";
        const wchar_t* p2 = L"\\\\?\\hid#vid_258a&pid_01bb&mi_01&col01#7&9f8e7d&0&0000#{g}";
        replies = { IdentityReply(), BatteryReply(71), IdentityReply(), BatteryReply(42) };
        writes.clear();
        opens = 0;
        PollContext ctx;
        ctx.colls = { Collection(0x01BB, 0xFF02, 0x0002, 20, 20, p1), Collection(0x01BB, 0xFF02, 0x0002, 20, 20, p2) };
        PollIlovbee(ctx);
        assert(opens == 2 && ctx.observations.size() == 2 && ctx.IsClaimed(0x258A, 0x01BB));
        assert(ctx.observations[0].percent == 71 && ctx.observations[1].percent == 42);
        assert(ctx.observations[0].identity.instance != ctx.observations[1].identity.instance);
        assert(ctx.claimedInstances.size() == 2);
    }

    printf("ilovbee_driver_test: PASS\n");
    return 0;
}