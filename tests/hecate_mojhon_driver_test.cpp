// Exercise the HECATE G5 Max and MOJHON gamepad drivers with a simulated HID transport.
#include "../src/drivers/drivers.h"

#include <cassert>
#include <cstdio>

namespace {
std::vector<std::vector<BYTE>> replies;
std::vector<std::vector<BYTE>> writes;
int opens = 0;
bool openOk = true;

HidColl Collection(USHORT vid, USHORT pid, USHORT page, USHORT usage, USHORT inLen, USHORT outLen) {
    HidColl c;
    c.vid = vid;
    c.pid = pid;
    c.path = L"test";
    c.caps.UsagePage = page;
    c.caps.Usage = usage;
    c.caps.InputReportByteLength = inLen;
    c.caps.OutputReportByteLength = outLen;
    return c;
}

HidColl Hecate(USHORT pid) {
    return Collection(0x35BB, pid, 0xFF02, 0x0002, 64, 64);
}
HidColl Mojhon() {
    return Collection(0xE2B7, 0x122C, 0xFFAB, 0x0000, 65, 65);
}

std::vector<BYTE> HecateReply(BYTE report, BYTE kind, BYTE level, BYTE charging) {
    std::vector<BYTE> r(64, 0);
    r[0] = report; r[1] = 0x35; r[2] = 0xBB; r[3] = kind; r[4] = 0x00; r[5] = 0x01;
    r[6] = level; r[7] = charging;
    return r;
}

std::vector<BYTE> MojhonReply(BYTE level, BYTE charging) {
    std::vector<BYTE> r = { 0xA5, 0x06, 0x04, level, charging, 0x00 };
    r[5] = 0;
    for (size_t i = 0; i + 1 < 6; ++i) r[5] = (BYTE)(r[5] + r[i]);
    return r;
}

void Reset() {
    replies.clear();
    writes.clear();
    opens = 0;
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
    return true;
}
int HidDev::Read(std::vector<BYTE>& out, int timeoutMs) {
    assert(timeoutMs > 0 && timeoutMs <= 800);
    if (replies.empty()) return -1;
    out = replies.front();
    replies.erase(replies.begin());
    return (int)out.size();
}

int main() {
    openOk = true;

    // HECATE G5 Max on its USB cable (35BB:A211): E0 35 BB 01 -> E0 35 BB 07 00 01 LL CH.
    {
        Reset();
        replies = { HecateReply(0xE0, 0x07, 82, 1) };
        PollContext ctx;
        ctx.colls = { Hecate(0xA211) };
        PollHecateG5(ctx);
        assert(opens == 1 && writes.size() == 1);
        assert(writes[0] == (std::vector<BYTE>{ 0xE0, 0x35, 0xBB, 0x01 }));
        assert(ctx.observations.size() == 1 && ctx.IsClaimed(0x35BB, 0xA211));
        const auto& o = ctx.observations[0];
        assert(o.identity.source == DeviceSource::Builtin);
        assert(o.identity.vid == 0x35BB && o.identity.pid == 0xA211);
        assert(o.identity.legacyKey == L"hecate:g5max" && o.identity.instance.empty());
        assert(o.name == L"HECATE G5 Max" && o.kind == DeviceKind::Headset);
        assert(o.via == L"USB cable" && o.percent == 82 && o.charging && o.connected && o.graceSec == 600);
    }

    // Receiver-only path (35BB:A00B): D0 35 BB 01 -> D0 35 BB 0A ...
    {
        Reset();
        replies = { HecateReply(0xD0, 0x0A, 37, 0) };
        PollContext ctx;
        ctx.colls = { Hecate(0xA00B) };
        PollHecateG5(ctx);
        assert(writes.size() == 1 && writes[0] == (std::vector<BYTE>{ 0xD0, 0x35, 0xBB, 0x01 }));
        assert(ctx.observations.size() == 1 && ctx.IsClaimed(0x35BB, 0xA00B));
        assert(ctx.observations[0].via == L"2.4 GHz receiver" && ctx.observations[0].percent == 37);
    }

    // Both links present: the cable answers first, the receiver is only claimed, never queried.
    {
        Reset();
        replies = { HecateReply(0xE0, 0x07, 64, 0) };
        PollContext ctx;
        ctx.colls = { Hecate(0xA211), Hecate(0xA00B) };
        PollHecateG5(ctx);
        assert(opens == 1 && writes.size() == 1 && ctx.observations.size() == 1);
        assert(ctx.observations[0].percent == 64 && ctx.observations[0].via == L"USB cable");
        assert(ctx.IsClaimed(0x35BB, 0xA211) && ctx.IsClaimed(0x35BB, 0xA00B));
    }

    // No reply and failed open still list the headset as disconnected without a fake level.
    {
        Reset();
        PollContext ctx;
        ctx.colls = { Hecate(0xA211) };
        PollHecateG5(ctx);
        assert(ctx.observations.size() == 1 && !ctx.observations[0].connected &&
               ctx.observations[0].percent == -1 && ctx.IsClaimed(0x35BB, 0xA211));
        openOk = false;
        Reset();
        ctx = {};
        ctx.colls = { Hecate(0xA211) };
        PollHecateG5(ctx);
        assert(ctx.observations.size() == 1 && !ctx.observations[0].connected);
        openOk = true;
    }

    // Malformed replies are skipped until a valid one arrives; layout and claim gates apply.
    {
        Reset();
        auto wrongReport = HecateReply(0xD0, 0x0A, 50, 0); wrongReport[0] = 0xE0;
        auto wrongKind = HecateReply(0xD0, 0x07, 50, 0);
        auto badLevel = HecateReply(0xD0, 0x0A, 101, 0);
        replies = { wrongReport, wrongKind, badLevel, HecateReply(0xD0, 0x0A, 44, 0) };
        PollContext ctx;
        ctx.colls = { Hecate(0xA00B) };
        PollHecateG5(ctx);
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 44);
        for (int fault = 0; fault < 4; ++fault) {
            Reset();
            auto c = Hecate(0xA00B);
            if (fault == 0) c.caps.UsagePage = 0xFF03;
            if (fault == 1) c.caps.Usage = 0x0001;
            if (fault == 2) --c.caps.InputReportByteLength;
            if (fault == 3) --c.caps.OutputReportByteLength;
            PollContext none;
            none.colls = { c };
            PollHecateG5(none);
            assert(opens == 0 && writes.empty() && none.observations.empty());
        }
        Reset();
        PollContext claimed;
        claimed.colls = { Hecate(0xA00B) };
        claimed.Claim(0x35BB, 0xA00B);
        PollHecateG5(claimed);
        assert(opens == 0 && writes.empty() && claimed.observations.empty());
    }

    // MOJHON gamepad (E2B7:122C): A5 04 04 AD read register 04.
    {
        Reset();
        replies = { MojhonReply(73, 0) };
        PollContext ctx;
        ctx.colls = { Mojhon() };
        PollMojhon(ctx);
        assert(opens == 1 && writes.size() == 1);
        assert(writes[0] == (std::vector<BYTE>{ 0x00, 0xA5, 0x04, 0x04, 0xAD }));
        assert(ctx.observations.size() == 1 && ctx.IsClaimed(0xE2B7, 0x122C));
        const auto& o = ctx.observations[0];
        assert(o.identity.source == DeviceSource::Builtin);
        assert(o.identity.vid == 0xE2B7 && o.identity.pid == 0x122C);
        assert(o.identity.legacyKey == L"mojhon:122c" && o.identity.instance.empty());
        assert(o.name == L"MOJHON gamepad" && o.kind == DeviceKind::Gamepad);
        assert(o.via == L"2.4 GHz receiver" && o.percent == 73 && !o.charging && o.connected &&
               o.graceSec == 300);
    }
    {
        Reset();
        replies = { MojhonReply(45, 1) };
        PollContext ctx;
        ctx.colls = { Mojhon() };
        PollMojhon(ctx);
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 45 &&
               ctx.observations[0].charging);
    }
    // No reply lists the pad as disconnected; bad checksums/headers are skipped until a valid frame.
    {
        Reset();
        auto badSum = MojhonReply(50, 0); badSum[5] ^= 1;
        auto badHeader = MojhonReply(50, 0); badHeader[0] = 0xA4;
        replies = { badSum, badHeader, MojhonReply(51, 0) };
        PollContext ctx;
        ctx.colls = { Mojhon() };
        PollMojhon(ctx);
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 51);
        Reset();
        PollContext silent;
        silent.colls = { Mojhon() };
        PollMojhon(silent);
        assert(silent.observations.size() == 1 && !silent.observations[0].connected &&
               silent.IsClaimed(0xE2B7, 0x122C));
        Reset();
        PollContext claimed;
        claimed.colls = { Mojhon() };
        claimed.Claim(0xE2B7, 0x122C);
        PollMojhon(claimed);
        assert(opens == 0 && writes.empty() && claimed.observations.empty());
        openOk = false;
        Reset();
        PollContext noOpen;
        noOpen.colls = { Mojhon() };
        PollMojhon(noOpen);
        assert(noOpen.observations.empty() && !noOpen.IsClaimed(0xE2B7, 0x122C));
        openOk = true;
    }

    std::puts("hecate_mojhon driver tests passed");
    return 0;
}
