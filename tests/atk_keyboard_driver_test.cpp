// Exercise the shared FK5275/ATK/VGN Evision keyboard driver with captured replies and a simulated transport.
#include "../src/drivers/drivers.h"

#include <cassert>
#include <cstdio>
#include <cwchar>
#include <map>

namespace {

std::map<std::wstring, std::vector<std::vector<BYTE>>> replies;
std::vector<std::vector<BYTE>> writes;
int opens = 0;
int reads = 0;
bool openOk = true, writeOk = true, immediateReadFail = false;

bool IsVgnCollection(const HidColl& c) {
    const std::wstring& s = c.product.empty() ? c.path : c.product;
    return _wcsnicmp(s.c_str(), L"VGN V98", 7) == 0 || _wcsnicmp(c.path.c_str(), L"vgn", 3) == 0;
}

HidColl Collection(const wchar_t* path = L"PD87M 2.4G", USHORT pid = 0x5088, const wchar_t* product = nullptr) {
    HidColl c;
    c.path = path;
    c.product = product ? product : L"";
    c.vid = 0x320F;
    c.pid = pid;
    c.iface = 1;
    c.caps.UsagePage = 0xFF1C;
    c.caps.Usage = 0x0092;
    c.caps.InputReportByteLength = 64;
    c.caps.OutputReportByteLength = 64;
    return c;
}

std::vector<BYTE> Request() {
    std::vector<BYTE> request(64, 0);
    request[0] = 0x04;
    request[1] = 0x20;
    request[3] = 0x1A;
    request[4] = 0x06;
    return request;
}

std::vector<BYTE> Reply(BYTE percent = 53, BYTE charging = 0) {
    auto reply = Request();
    reply[8] = percent;
    reply[9] = charging;
    return reply;
}

std::vector<BYTE> VgnRequest() {
    std::vector<BYTE> request(64, 0);
    request[0] = 0x04;
    request[3] = 0x1A;
    request[4] = 0x06;
    return request;
}

std::vector<BYTE> VgnReply(BYTE percent = 0x49, BYTE charging = 0) {
    auto reply = VgnRequest();
    reply[8] = percent;
    reply[9] = charging;
    return reply;
}

std::vector<BYTE> VgnAsleepNak() {
    std::vector<BYTE> nak(64, 0);
    nak[0] = 0x04;
    nak[3] = 0xFF;
    nak[4] = 0x06;
    return nak;
}

PollContext PollScript(std::vector<HidColl> colls,
                       std::map<std::wstring, std::vector<std::vector<BYTE>>> script,
                       bool claimed = false) {
    replies = std::move(script);
    writes.clear();
    opens = 0;
    reads = 0;
    PollContext ctx;
    ctx.colls = std::move(colls);
    if (claimed)
        for (const auto& c : ctx.colls) ctx.Claim(c.vid, c.pid);
    PollAtkKeyboard(ctx);
    return ctx;
}

PollContext Poll(std::vector<std::vector<BYTE>> response, HidColl c = Collection(), bool claimed = false) {
    return PollScript({ c }, { { c.path, std::move(response) } }, claimed);
}

}  // namespace

bool HidDev::Open(const HidColl& c) {
    ++opens;
    if (!openOk) return false;
    c_ = c;
    h_ = reinterpret_cast<HANDLE>(1);
    return true;
}
void HidDev::Close() { h_ = INVALID_HANDLE_VALUE; }
void HidDev::Flush() {}
bool HidDev::Write(const std::vector<BYTE>& request, int timeoutMs) {
    assert(timeoutMs > 0 && timeoutMs <= 500);
    writes.push_back(request);
    if (c_.path.find(L"ATK") == 0) {
        // Model the legacy response echoing its dynamic sequence number.
        assert(request.size() == 32 && request[0] == 4 && request[3] == 0x1A && request[4] == 0);
        for (auto& reply : replies[c_.path]) {
            reply[1] = request[1];
            reply[2] = request[2];
            reply[4] = 0;
        }
    }
    return writeOk;
}
int HidDev::Read(std::vector<BYTE>& out, int timeoutMs) {
    ++reads;
    assert(timeoutMs > 0 && timeoutMs <= (IsVgnCollection(c_) ? 1500 : 100));
    if (immediateReadFail) return -1;
    auto& queue = replies[c_.path];
    if (queue.empty()) {
        Sleep(timeoutMs);
        return -1;
    }
    out = queue.front();
    queue.erase(queue.begin());
    return (int)out.size();
}
std::wstring HidProduct(const HidColl& c) { return c.product.empty() ? c.path : c.product; }

int main() {
    // User's unplugged and charging captures differ at byte 9 only, with byte 8 fixed at 0x35.
    auto ctx = Poll({ Reply() });
    assert(writes.size() == 1 && writes[0] == Request());
    assert(ctx.observations.size() == 1);
    {
        const auto& o = ctx.observations[0];
        assert(o.percent == 53 && !o.charging && !o.asleep);
        assert(o.identity.source == DeviceSource::Builtin && o.identity.vid == 0x320F && o.identity.pid == 0x5088);
        assert(o.identity.legacyKey == L"pd87m:5088");
        assert(o.identity.instance == L"PD87M 2.4G" && o.identity.container.empty());
        assert(o.name == L"PD87M" && o.kind == DeviceKind::Keyboard && o.via == L"2.4 GHz receiver");
        assert(o.graceSec == 1800);
    }
    assert(ctx.IsClaimed(0x320F, 0x5088) && ctx.IsInstanceClaimed(L"PD87M 2.4G"));
    ctx = Poll({ Reply(53, 1) });
    assert(writes.size() == 1 && ctx.observations.size() == 1 && ctx.observations[0].charging &&
           ctx.observations[0].percent == 53);
    ctx = Poll({ Reply(0) });
    assert(ctx.observations[0].percent == 0 && !ctx.observations[0].asleep);
    ctx = Poll({ Reply(100, 1) });
    assert(ctx.observations[0].percent == 100 && ctx.observations[0].charging);

    // Ignore unrelated, truncated and incorrectly echoed reports before the real reply.
    std::vector<std::vector<BYTE>> noise = { { 4, 0x20, 0, 0x1A } };
    for (size_t i = 0; i < 8; ++i) {
        auto wrong = Reply();
        wrong[i] ^= 1;
        noise.push_back(wrong);
    }
    auto truncated = Reply();
    truncated.pop_back();
    noise.push_back(truncated);
    noise.push_back(Reply(52));
    ctx = Poll(noise);
    assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 52);

    ctx = Poll({ Reply(101) });
    assert(ctx.observations[0].asleep && ctx.observations[0].percent == -1);
    assert(ctx.observations[0].graceSec == 1800);
    ctx = Poll({ Reply(53, 2) });
    assert(ctx.observations[0].asleep && !ctx.observations[0].charging);
    ULONGLONG start = GetTickCount64();
    ctx = Poll({});
    assert(GetTickCount64() - start < 1500);
    assert(ctx.observations.size() == 1 && ctx.observations[0].asleep && ctx.observations[0].percent == -1);
    assert(ctx.observations[0].identity.legacyKey == L"pd87m:5088");

    // Shared VID/PID alone must never select another keyboard or collection.
    std::vector<HidColl> rejected = { Collection(L"Other FK5275 2.4G"), Collection(L"PD87M 2.4G", 0x5055) };
    auto wrong = Collection(); wrong.vid = 0x046A; rejected.push_back(wrong);
    wrong = Collection(); wrong.iface = 0; rejected.push_back(wrong);
    wrong = Collection(); wrong.caps.UsagePage = 0xFFEF; rejected.push_back(wrong);
    wrong = Collection(); wrong.caps.Usage = 0; rejected.push_back(wrong);
    wrong = Collection(); wrong.caps.InputReportByteLength = 32; rejected.push_back(wrong);
    wrong = Collection(); wrong.caps.OutputReportByteLength = 32; rejected.push_back(wrong);
    for (const auto& collection : rejected) {
        ctx = Poll({ Reply() }, collection);
        assert(opens == 0 && writes.empty() && ctx.observations.empty());
    }
    ctx = Poll({ Reply() }, Collection(), true);
    assert(opens == 0 && writes.empty() && ctx.observations.empty());
    openOk = false;
    ctx = Poll({});
    assert(writes.empty() && ctx.observations[0].asleep);
    openOk = true;
    writeOk = false;
    ctx = Poll({ Reply() });
    assert(ctx.observations[0].asleep && ctx.observations[0].percent == -1);
    writeOk = true;

    // Preserve ATK receiver throttling and cache while PD87M updates on each application poll.
    ctx = Poll({ Reply(72) }, Collection(L"ATK V75X 2.4G Dongle"));
    assert(ctx.observations.size() == 1);
    {
        const auto& o = ctx.observations[0];
        assert(o.name == L"ATK V75X" && o.percent == 72 && !o.asleep);
        assert(o.identity.source == DeviceSource::Builtin && o.identity.vid == 0x320F && o.identity.pid == 0x5088);
        assert(o.identity.legacyKey == L"atk_keyboard:5088");
        assert(o.identity.instance.empty() && o.identity.container.empty());
        assert(o.via == L"2.4 GHz receiver" && o.graceSec == 1800);
    }
    assert(writes.size() == 1);
    ctx = Poll({ Reply(51, 1) });
    assert(writes.size() == 1 && ctx.observations[0].percent == 51 && ctx.observations[0].charging);
    assert(ctx.observations[0].identity.legacyKey == L"pd87m:5088");
    ctx = Poll({}, Collection(L"ATK V75X 2.4G Dongle"));
    assert(writes.empty() && ctx.observations[0].percent == 72 && !ctx.observations[0].charging);
    ctx = Poll({ Reply(90, 2) }, Collection(L"ATK V75X", 0x5055));
    assert(writes.size() == 1 && ctx.observations[0].percent == 90 && ctx.observations[0].charging);
    assert(ctx.observations[0].via == L"USB cable");
    assert(ctx.observations[0].identity.pid == 0x5055 &&
           ctx.observations[0].identity.legacyKey == L"atk_keyboard:5088");
    assert(ctx.observations[0].identity.instance.empty());
    assert(ctx.IsClaimed(0x320F, 0x5088) && ctx.IsClaimed(0x320F, 0x5055));

    // Two PD87M receivers (same receiver product id, distinct HID paths) are separate instances.
    {
        HidColl a = Collection(L"pd87m-a", 0x5088, L"PD87M 2.4G");
        HidColl b = Collection(L"pd87m-b", 0x5088, L"PD87M 2.4G");
        ctx = PollScript({ a, b }, { { L"pd87m-a", { Reply(61) } }, { L"pd87m-b", { Reply(27, 1) } } });
        assert(writes.size() == 2 && opens == 2);
        assert(ctx.observations.size() == 2);
        assert(ctx.observations[0].identity.instance == L"pd87m-a" && ctx.observations[0].percent == 61);
        assert(ctx.observations[1].identity.instance == L"pd87m-b" && ctx.observations[1].percent == 27 &&
               ctx.observations[1].charging);
        assert(ctx.observations[0].identity.legacyKey == L"pd87m:5088" &&
               ctx.observations[1].identity.legacyKey == L"pd87m:5088");
        assert(ctx.IsInstanceClaimed(L"pd87m-a") && ctx.IsInstanceClaimed(L"pd87m-b"));
        assert(ctx.IsClaimed(0x320F, 0x5088));
    }

    // A PD87M receiver and an ATK V75X on its cable (both 320F:5088 receiver ids) coexist: the
    // model claim is deferred so one keyboard no longer suppresses the other.
    {
        HidColl pd = Collection(L"pd87m-recv", 0x5088, L"PD87M 2.4G");
        HidColl cable = Collection(L"ATK V75X", 0x5055);
        ctx = PollScript({ pd, cable }, { { L"pd87m-recv", { Reply(64) } }, { L"ATK V75X", { Reply(91, 2) } } });
        assert(writes.size() == 2 && opens == 2);
        assert(ctx.observations.size() == 2);
        assert(ctx.observations[0].identity.pid == 0x5088 && ctx.observations[0].identity.legacyKey == L"pd87m:5088" &&
               ctx.observations[0].identity.instance == L"pd87m-recv" && ctx.observations[0].percent == 64);
        assert(ctx.observations[1].identity.pid == 0x5055 &&
               ctx.observations[1].identity.legacyKey == L"atk_keyboard:5088" &&
               ctx.observations[1].identity.instance.empty() && ctx.observations[1].percent == 91 &&
               ctx.observations[1].charging && ctx.observations[1].via == L"USB cable");
        assert(ctx.IsClaimed(0x320F, 0x5088) && ctx.IsClaimed(0x320F, 0x5055));
    }

    // VGN V98pro V2 2.4G Dongle: real hardware awake reading (0x49 = 73%, not charging) and charging states.
    {
        HidColl vgn = Collection(L"VGN V98pro V2 2.4G Dongle");
        ctx = Poll({ VgnReply(0x49, 0) }, vgn);
        assert(writes.size() == 1 && writes[0] == VgnRequest());
        assert(ctx.observations.size() == 1);
        const auto& o = ctx.observations[0];
        assert(o.percent == 73 && !o.charging && !o.full && !o.asleep);
        assert(o.identity.source == DeviceSource::Builtin && o.identity.vid == 0x320F && o.identity.pid == 0x5088);
        assert(o.identity.legacyKey.empty() && o.identity.instance == vgn.path && o.identity.container.empty());
        assert(o.name == L"VGN V98pro V2" && o.kind == DeviceKind::Keyboard && o.via == L"2.4 GHz receiver");
        assert(o.graceSec == 1800);
        assert(ctx.IsClaimed(0x320F, 0x5088) && ctx.IsInstanceClaimed(vgn.path));

        ctx = Poll({ VgnReply(73, 1) }, vgn);
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 73 &&
               ctx.observations[0].charging && !ctx.observations[0].full && !ctx.observations[0].asleep);
        ctx = Poll({ VgnReply(100, 2) }, vgn);
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 100 &&
               ctx.observations[0].charging && !ctx.observations[0].full);
        ctx = Poll({ VgnReply(0, 0) }, vgn);
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 0 && !ctx.observations[0].asleep);

        // Case-insensitive product match with trailing spaces, plus VGN VHUB alternate spacing.
        ctx = Poll({ VgnReply(80, 0) }, Collection(L"vgn-trim", 0x5088, L"vgn v98pro v2 2.4g dongle   "));
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 80);
        ctx = Poll({ VgnReply(81, 0) }, Collection(L"vgn-alt", 0x5088, L"VGN V98 PRO V2 2.4G Dongle"));
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 81);

        // Asleep RF-timeout NAK (04 00 00 FF 06 ...) ends the attempt immediately and marks asleep.
        ULONGLONG nakStart = GetTickCount64();
        ctx = Poll({ VgnAsleepNak(), VgnReply(50, 0) }, vgn);
        assert(GetTickCount64() - nakStart < 500);
        assert(reads == 1 && ctx.observations.size() == 1 && ctx.observations[0].asleep &&
               ctx.observations[0].percent == -1 && !ctx.observations[0].charging &&
               ctx.observations[0].graceSec == 1800);

        // Skip unrelated, truncated and wrong-header frames; reject out-of-range replies immediately.
        std::vector<std::vector<BYTE>> vgnNoise = { { 4, 0, 0, 0x1A } };
        for (size_t i = 0; i < 8; ++i) {
            auto bad = VgnReply(60, 0);
            bad[i] ^= 1;
            vgnNoise.push_back(bad);
        }
        auto shortVgn = VgnReply(60, 0);
        shortVgn.pop_back();
        vgnNoise.push_back(shortVgn);
        vgnNoise.push_back(VgnReply(62, 0));
        ctx = Poll(vgnNoise, vgn);
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 62);

        ctx = Poll({ VgnReply(101, 0), VgnReply(50, 0) }, vgn);
        assert(reads == 1 && ctx.observations[0].asleep && ctx.observations[0].percent == -1);
        ctx = Poll({ VgnReply(73, 3), VgnReply(50, 0) }, vgn);
        assert(reads == 1 && ctx.observations[0].asleep && !ctx.observations[0].charging);

        // Immediate transport read error must not spin until the deadline.
        immediateReadFail = true;
        ctx = Poll({ VgnReply(73, 0) }, vgn);
        immediateReadFail = false;
        assert(reads == 1 && ctx.observations[0].asleep && ctx.observations[0].percent == -1);

        // Silent timeout stays bounded within the exchange budget and marks asleep.
        ULONGLONG tStart = GetTickCount64();
        ctx = Poll({}, vgn);
        assert(GetTickCount64() - tStart < 2500);
        assert(reads == 1 && ctx.observations[0].asleep && ctx.observations[0].percent == -1);

        // Open and write failures mark asleep cleanly.
        openOk = false;
        ctx = Poll({}, vgn);
        assert(writes.empty() && ctx.observations[0].asleep);
        openOk = true;
        writeOk = false;
        ctx = Poll({ VgnReply(73, 0) }, vgn);
        assert(ctx.observations[0].asleep && ctx.observations[0].percent == -1);
        writeOk = true;

        // Exact matching: other VGN models, cable PID, wrong collection shape or pre-claimed VID/PID are ignored.
        std::vector<HidColl> vgnRejected = {
            Collection(L"VGN V98pro 2.4G Dongle"),
            Collection(L"VGN V98 PRO 2.4G Dongle"),
            Collection(L"VGN V98pro V3 2.4G Dongle"),
            Collection(L"VGN S99 2.4G Dongle"),
            Collection(L"VGN V98pro V2"),
            Collection(L"VGN V98pro V2", 0x5055),
            Collection(L"VGN V98pro V2 2.4G Dongle", 0x5055),
        };
        auto badColl = vgn; badColl.vid = 0x391D; vgnRejected.push_back(badColl);
        badColl = vgn; badColl.iface = 0; vgnRejected.push_back(badColl);
        badColl = vgn; badColl.caps.UsagePage = 0xFFEF; vgnRejected.push_back(badColl);
        badColl = vgn; badColl.caps.Usage = 0; vgnRejected.push_back(badColl);
        badColl = vgn; badColl.caps.InputReportByteLength = 32; vgnRejected.push_back(badColl);
        badColl = vgn; badColl.caps.OutputReportByteLength = 32; vgnRejected.push_back(badColl);
        badColl = vgn; badColl.caps.FeatureReportByteLength = 64; vgnRejected.push_back(badColl);
        for (const auto& collection : vgnRejected) {
            ctx = Poll({ VgnReply(73, 0) }, collection);
            assert(opens == 0 && writes.empty() && ctx.observations.empty());
        }
        ctx = Poll({ VgnReply(73, 0) }, vgn, true);
        assert(opens == 0 && writes.empty() && ctx.observations.empty());

        // Two VGN V98pro V2 receivers are reported independently by HID path.
        HidColl a = Collection(L"vgn-a", 0x5088, L"VGN V98pro V2 2.4G Dongle");
        HidColl b = Collection(L"vgn-b", 0x5088, L"VGN V98pro V2 2.4G Dongle");
        ctx = PollScript({ a, b }, { { L"vgn-a", { VgnReply(73, 0) } }, { L"vgn-b", { VgnReply(42, 1) } } });
        assert(writes.size() == 2 && opens == 2 && ctx.observations.size() == 2);
        assert(ctx.observations[0].identity.instance == L"vgn-a" && ctx.observations[0].percent == 73);
        assert(ctx.observations[1].identity.instance == L"vgn-b" && ctx.observations[1].percent == 42 &&
               ctx.observations[1].charging);

        // Coexistence: PD87M receiver + VGN V98pro V2 receiver + ATK V75X cable all report in one pass.
        HidColl pd = Collection(L"pd87m-co", 0x5088, L"PD87M 2.4G");
        HidColl vgnCo = Collection(L"vgn-co", 0x5088, L"VGN V98pro V2 2.4G Dongle");
        HidColl atkCable = Collection(L"ATK V75X", 0x5055);
        ctx = PollScript({ pd, vgnCo, atkCable },
                         { { L"pd87m-co", { Reply(64) } },
                           { L"vgn-co", { VgnReply(73, 0) } },
                           { L"ATK V75X", { Reply(91, 2) } } });
        assert(writes.size() == 3 && opens == 3 && ctx.observations.size() == 3);
        assert(ctx.observations[0].name == L"PD87M" && ctx.observations[0].percent == 64);
        assert(ctx.observations[1].name == L"VGN V98pro V2" && ctx.observations[1].percent == 73);
        assert(ctx.observations[2].name == L"ATK V75X" && ctx.observations[2].percent == 91);
        assert(ctx.IsClaimed(0x320F, 0x5088) && ctx.IsClaimed(0x320F, 0x5055));
    }

    std::puts("atk keyboard / PD87M / VGN V98pro V2 driver test passed");
}
