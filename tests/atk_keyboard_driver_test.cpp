// Exercise the shared FK5275/ATK keyboard driver with captured PD87M replies and a simulated transport.
#include "../src/drivers/drivers.h"

#include <cassert>
#include <cstdio>
#include <map>

namespace {

std::map<std::wstring, std::vector<std::vector<BYTE>>> replies;
std::vector<std::vector<BYTE>> writes;
int opens = 0;
bool openOk = true, writeOk = true;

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

PollContext PollScript(std::vector<HidColl> colls,
                       std::map<std::wstring, std::vector<std::vector<BYTE>>> script,
                       bool claimed = false) {
    replies = std::move(script);
    writes.clear();
    opens = 0;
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
    assert(timeoutMs > 0 && timeoutMs <= 100);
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
    assert(ctx.observations.size() == 1 && ctx.out.empty());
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

    std::puts("atk keyboard / PD87M driver test passed");
}
