// Exercise the HECATE G5 Max and MOJHON gamepad drivers with a simulated HID transport.
#include "../src/drivers/drivers.h"

#include <cassert>
#include <cstdio>
#include <functional>
#include <map>
#include <set>
#include <string>

namespace {
// Queued input reports per collection path (Read pops them).
std::map<std::wstring, std::vector<std::vector<BYTE>>> replies;
std::vector<std::vector<BYTE>> writes;          // frames accepted by Write (interrupt OUT pipe)
std::vector<std::wstring> writePaths;
std::vector<std::vector<BYTE>> controlFrames;   // frames handed to SetOutputAndRead (SET_REPORT)
std::vector<std::wstring> controlPaths;
std::set<std::wstring> writeBlocked;            // WriteFile fails (ERROR_INVALID_FUNCTION) on these
std::function<void(const std::wstring&, const std::vector<BYTE>&, bool)> onSend;
int opens = 0;
bool openOk = true;

HidColl Collection(USHORT vid, USHORT pid, USHORT page, USHORT usage, USHORT inLen, USHORT outLen,
                   const wchar_t* path = L"test") {
    HidColl c;
    c.vid = vid;
    c.pid = pid;
    c.path = path;
    c.caps.UsagePage = page;
    c.caps.Usage = usage;
    c.caps.InputReportByteLength = inLen;
    c.caps.OutputReportByteLength = outLen;
    return c;
}

HidColl Hecate(USHORT pid, const wchar_t* path = L"test") {
    return Collection(0x35BB, pid, 0xFF02, 0x0002, 64, 64, path);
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

// A 64-byte request built from its leading bytes, zero padded like HidDev::Write pads.
std::vector<BYTE> Frame(std::initializer_list<BYTE> head) {
    std::vector<BYTE> f(64, 0);
    size_t i = 0;
    for (BYTE b : head) f[i++] = b;
    return f;
}

void Queue(const wchar_t* path, std::vector<BYTE> frame) { replies[path].push_back(std::move(frame)); }

std::vector<BYTE> MojhonReply(BYTE level, BYTE charging) {
    std::vector<BYTE> r = { 0xA5, 0x06, 0x04, level, charging, 0x00 };
    r[5] = 0;
    for (size_t i = 0; i + 1 < 6; ++i) r[5] = (BYTE)(r[5] + r[i]);
    return r;
}

void Reset() {
    replies.clear();
    writes.clear();
    writePaths.clear();
    controlFrames.clear();
    controlPaths.clear();
    writeBlocked.clear();
    onSend = nullptr;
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
    if (writeBlocked.count(c_.path)) return false;  // ERROR_INVALID_FUNCTION: no interrupt OUT pipe
    writes.push_back(data);
    writePaths.push_back(c_.path);
    if (onSend) onSend(c_.path, data, false);
    return true;
}
int HidDev::SetOutputAndRead(const std::vector<BYTE>& data, std::vector<BYTE>& out, int timeoutMs) {
    assert(timeoutMs > 0 && timeoutMs <= 60);
    controlFrames.push_back(data);
    controlPaths.push_back(c_.path);
    if (onSend) onSend(c_.path, data, true);
    return -1;  // the wake frames sent in these tests have no reply
}
int HidDev::Read(std::vector<BYTE>& out, int timeoutMs) {
    assert(timeoutMs > 0 && timeoutMs <= 800);
    auto it = replies.find(c_.path);
    if (it == replies.end() || it->second.empty()) return -1;
    out = it->second.front();
    it->second.erase(it->second.begin());
    return (int)out.size();
}

int main() {
    openOk = true;

    // HECATE G5 Max on its USB cable (35BB:A211): E0 35 BB 01 -> E0 35 BB 07 00 01 LL CH.
    {
        Reset();
        Queue(L"test", HecateReply(0xE0, 0x07, 82, 1));
        PollContext ctx;
        ctx.colls = { Hecate(0xA211) };
        PollHecateG5(ctx);
        assert(opens == 1 && writes.size() == 1);
        assert(writes[0] == Frame({ 0xE0, 0x35, 0xBB, 0x01 }));
        assert(controlFrames.empty());
        assert(ctx.observations.size() == 1 && ctx.IsClaimed(0x35BB, 0xA211));
        const auto& o = ctx.observations[0];
        assert(o.identity.source == DeviceSource::Builtin);
        assert(o.identity.vid == 0x35BB && o.identity.pid == 0xA211);
        assert(o.identity.legacyKey == L"hecate:g5max" && o.identity.instance.empty());
        assert(o.name == L"HECATE G5 Max" && o.kind == DeviceKind::Headset);
        assert(o.via == L"USB cable" && o.percent == 82 && o.charging && o.connected && o.graceSec == 600);
    }

    // Receiver already awake (35BB:A00B): the plain D0 35 BB 01 query answers, no wake frame is sent.
    {
        Reset();
        Queue(L"test", HecateReply(0xD0, 0x0A, 37, 0));
        PollContext ctx;
        ctx.colls = { Hecate(0xA00B) };
        PollHecateG5(ctx);
        assert(writes.size() == 1 && writes[0] == Frame({ 0xD0, 0x35, 0xBB, 0x01 }) && controlFrames.empty());
        assert(ctx.observations.size() == 1 && ctx.IsClaimed(0x35BB, 0xA00B));
        assert(ctx.observations[0].via == L"2.4 GHz receiver" && ctx.observations[0].percent == 37);
    }

    // Both links present: the cable answers first, the receiver is only claimed, never queried.
    {
        Reset();
        Queue(L"test", HecateReply(0xE0, 0x07, 64, 0));
        PollContext ctx;
        ctx.colls = { Hecate(0xA211), Hecate(0xA00B) };
        PollHecateG5(ctx);
        assert(opens == 1 && writes.size() == 1 && ctx.observations.size() == 1 && controlFrames.empty());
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
        Queue(L"test", wrongReport);
        Queue(L"test", wrongKind);
        Queue(L"test", badLevel);
        Queue(L"test", HecateReply(0xD0, 0x0A, 44, 0));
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

    // Cold-start receiver (issue #574): three FF02:0002 collections, only col03 takes WriteFile (the
    // D0 battery frames) and the ED wake frames go through SET_REPORT on col04. Replay the reported
    // sequence: ED 01, D0 35 BB 01 (no reply), ED 35 BB 01, D0 35 BB 01 02 -> two replies.
    {
        Reset();
        writeBlocked = { L"col02", L"col04" };
        int stage = 0;
        onSend = [&](const std::wstring& path, const std::vector<BYTE>& f, bool control) {
            if (control) {
                if (path == L"col04" && f[0] == 0xED && f[1] == 0x01 && f[2] == 0x00) stage = 1;
                if (path == L"col04" && f[0] == 0xED && f[1] == 0x35 && f[2] == 0xBB && f[3] == 0x01) stage = 2;
                return;
            }
            if (path != L"col03" || f[0] != 0xD0) return;
            if (f[3] == 0x01 && f[4] == 0x00) {
                if (stage >= 2) Queue(L"col03", HecateReply(0xD0, 0x0A, 90, 0));
            } else if (f[3] == 0x01 && f[4] == 0x02 && stage >= 2) {
                // The dongle sends a 0x07 frame together with the 0x0A battery reply.
                std::vector<BYTE> other(64, 0);
                other[0] = 0xD0; other[1] = 0x35; other[2] = 0xBB; other[3] = 0x07; other[4] = 0x02;
                other[5] = 0x00; other[6] = 0xF4; other[7] = 0x07; other[8] = 0x7D; other[9] = 0x5C;
                Queue(L"col03", other);
                Queue(L"col03", HecateReply(0xD0, 0x0A, 90, 0));
            }
        };
        PollContext ctx;
        ctx.colls = { Hecate(0xA00B, L"col02"), Hecate(0xA00B, L"col03"), Hecate(0xA00B, L"col04") };
        PollHecateG5(ctx);
        assert(ctx.observations.size() == 1 && ctx.IsClaimed(0x35BB, 0xA00B));
        const auto& o = ctx.observations[0];
        assert(o.connected && o.percent == 90 && !o.charging && o.via == L"2.4 GHz receiver");
        bool ed01 = false, ed35 = false;
        for (size_t i = 0; i < controlFrames.size(); ++i) {
            if (controlPaths[i] != L"col04") continue;
            if (controlFrames[i] == Frame({ 0xED, 0x01 })) ed01 = true;
            if (controlFrames[i] == Frame({ 0xED, 0x35, 0xBB, 0x01 })) ed35 = true;
        }
        assert(ed01 && ed35);
        for (size_t i = 0; i < writes.size(); ++i) assert(writePaths[i] == L"col03");

        // Warm dongle again: the plain query answers and no wake frame is sent.
        controlFrames.clear();
        controlPaths.clear();
        writes.clear();
        writePaths.clear();
        onSend = [&](const std::wstring& path, const std::vector<BYTE>& f, bool control) {
            if (!control && path == L"col03" && f[0] == 0xD0 && f[3] == 0x01 && f[4] == 0x00)
                Queue(L"col03", HecateReply(0xD0, 0x0A, 89, 0));
        };
        PollContext warm;
        warm.colls = { Hecate(0xA00B, L"col02"), Hecate(0xA00B, L"col03"), Hecate(0xA00B, L"col04") };
        PollHecateG5(warm);
        assert(warm.observations.size() == 1 && warm.observations[0].percent == 89);
        assert(controlFrames.empty());
    }

    // Cold dongle that ignores ED 01 -> D0 35 BB 01 and D0 35 BB 01 02, and only answers the last
    // retry D0 35 BB 02 06.
    {
        Reset();
        writeBlocked = { L"col02", L"col04" };
        int stage = 0;
        onSend = [&](const std::wstring& path, const std::vector<BYTE>& f, bool control) {
            if (control) {
                if (path == L"col04" && f[0] == 0xED && f[1] == 0x01) stage = 1;
                if (path == L"col04" && f[0] == 0xED && f[1] == 0x35 && f[2] == 0xBB) stage = 2;
                return;
            }
            if (path == L"col03" && f[0] == 0xD0 && stage >= 2 && f[3] == 0x02 && f[4] == 0x06)
                Queue(L"col03", HecateReply(0xD0, 0x0A, 55, 1));
        };
        PollContext ctx;
        ctx.colls = { Hecate(0xA00B, L"col02"), Hecate(0xA00B, L"col03"), Hecate(0xA00B, L"col04") };
        PollHecateG5(ctx);
        assert(ctx.observations.size() == 1 && ctx.observations[0].connected);
        assert(ctx.observations[0].percent == 55 && ctx.observations[0].charging);
        bool tried0102 = false;
        for (const auto& f : writes) tried0102 |= f[0] == 0xD0 && f[3] == 0x01 && f[4] == 0x02;
        assert(tried0102);
    }

    // A 0 level is the awake dongle saying the headset is off: not reported as a reading, and no wake
    // sequence is sent.
    {
        Reset();
        Queue(L"test", HecateReply(0xD0, 0x0A, 0, 0));
        PollContext ctx;
        ctx.colls = { Hecate(0xA00B) };
        PollHecateG5(ctx);
        assert(ctx.observations.size() == 1 && !ctx.observations[0].connected && ctx.observations[0].percent == -1);
        assert(writes.size() == 1 && controlFrames.empty());
    }

    // A cold dongle that never answers is claimed as disconnected after the whole retry sequence,
    // without reporting a fake level.
    {
        Reset();
        writeBlocked = { L"col02", L"col04" };
        PollContext ctx;
        ctx.colls = { Hecate(0xA00B, L"col02"), Hecate(0xA00B, L"col03"), Hecate(0xA00B, L"col04") };
        PollHecateG5(ctx);
        assert(ctx.observations.size() == 1 && !ctx.observations[0].connected && ctx.observations[0].percent == -1 &&
               ctx.IsClaimed(0x35BB, 0xA00B));
        // D0 35 BB 01 (plain), ED 01, D0 35 BB 01, ED 35 BB 01, D0 35 BB 01 02, D0 35 BB 02 06.
        assert(writes.size() == 6 && controlFrames.size() == 6);
    }

    // MOJHON gamepad (E2B7:122C): A5 04 04 AD read register 04.
    {
        Reset();
        Queue(L"test", MojhonReply(73, 0));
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
        Queue(L"test", MojhonReply(45, 1));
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
        Queue(L"test", badSum);
        Queue(L"test", badHeader);
        Queue(L"test", MojhonReply(51, 0));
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
