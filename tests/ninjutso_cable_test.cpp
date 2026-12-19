// Sora V2 receiver and USB cable (1915:AE1C / AE11), from PR #242. The Ten / Ten Air tests are in
// ninjutso_driver_test.cpp. Exercises the production driver with simulated replies; no hardware access.
#include "../src/drivers/drivers.h"

#include <cassert>
#include <cstdio>

namespace {
std::vector<std::vector<BYTE>> replies;
int opens = 0, queries = 0;
bool sendOk = true;

HidColl Collection() {
    HidColl c;
    c.vid = 0x1915;
    c.pid = 0xAE1C;
    c.caps.UsagePage = 0xFFA0;
    c.caps.Usage = 1;
    c.caps.FeatureReportByteLength = 704;
    return c;
}

std::vector<BYTE> Status(BYTE battery, bool charging = false, bool online = true) {
    std::vector<BYTE> r(32, 0);
    r[0] = 5;
    r[1] = 0x15;
    r[9] = battery;
    r[10] = charging;
    r[12] = online;
    return r;
}

HidColl Cable() {
    HidColl c = Collection();
    c.pid = 0xAE11;
    return c;
}

HidColl SoraReceiver(const std::wstring& instance) {
    HidColl c = Collection();
    c.path = L"\\\\?\\hid#vid_1915&pid_ae1c&mi_02&col01#" + instance + L"&0&0000#{guid}";
    return c;
}

PollContext Poll(std::vector<std::vector<BYTE>> data, std::vector<HidColl> colls = { Collection() }) {
    replies = std::move(data);
    queries = 0;
    PollContext ctx;
    ctx.colls = std::move(colls);
    PollNinjutso(ctx);
    return ctx;
}
}  // namespace

bool HidDev::OpenFeatureOnly(const HidColl& c) {
    c_ = c;
    h_ = reinterpret_cast<HANDLE>(1);
    ++opens;
    return true;
}
void HidDev::Close() { h_ = INVALID_HANDLE_VALUE; }
bool HidDev::SetFeature(const std::vector<BYTE>& data) {
    auto expected = std::vector<BYTE>(32, 0);
    expected[0] = 5;
    expected[1] = 0x15;
    expected[4] = 1;
    assert(data == expected);  // only the documented state query can be sent
    ++queries;
    return sendOk;
}
bool HidDev::GetFeature(BYTE id, std::vector<BYTE>& out) {
    assert(id == 5);
    if (replies.empty()) return false;
    out = replies.front();
    replies.erase(replies.begin());
    return true;
}
std::wstring HidProduct(const HidColl&) { return L""; }  // used by the Ten driver, not reached here
std::wstring Hex4(USHORT value) {
    wchar_t s[8];
    swprintf(s, 8, L"%04X", value);
    return s;
}

int main() {
    auto ctx = Poll({ Status(32) });
    assert(ctx.observations.size() == 1 && ctx.IsClaimed(0x1915, 0xAE1C));
    {
        const auto& o = ctx.observations[0];
        assert(o.percent == 32 && o.connected && !o.charging);
        assert(o.name == L"Ninjutso Sora V2" && o.identity.legacyKey == L"ninjutso:1915:AE1C");
        assert(o.identity.source == DeviceSource::Builtin);
        assert(o.identity.vid == 0x1915 && o.identity.pid == 0xAE1C);
        assert(!o.identity.instance.empty() && ctx.IsInstanceClaimed(o.identity.instance));
        assert(o.kind == DeviceKind::Mouse && o.via == L"2.4 GHz receiver");
    }
    assert(queries == 1);
    int before = opens;
    PollNinjutso(ctx);
    assert(opens == before && ctx.observations.size() == 1);

    ctx = Poll({ Status(0, true) });
    assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 100 && ctx.observations[0].charging);
    ctx = Poll({ Status(32, true, false), Status(31) });
    assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 31 && queries == 2);
    ctx = Poll({ Status(0, true, false), Status(0, true, false), Status(0, true, false), Status(0, true, false) });
    assert(ctx.observations.size() == 1 && !ctx.observations[0].connected && !ctx.observations[0].charging &&
           ctx.observations[0].percent == -1);
    assert(queries == 4);

    auto wrongId = Status(32), wrongCommand = Status(32);
    wrongId[0] = 4;
    wrongCommand[1] = 0x28;
    ctx = Poll({ wrongId, wrongCommand, std::vector<BYTE>(12), Status(101) });
    assert(ctx.observations.empty() && ctx.claimed.empty() && ctx.claimedInstances.empty() && queries == 4);
    ctx = Poll({});
    assert(ctx.observations.empty() && ctx.claimed.empty() && queries == 4);
    sendOk = false;
    ctx = Poll({ Status(32) });
    assert(ctx.observations.empty() && queries == 1);
    sendOk = true;

    ctx = {};
    auto otherVendor = Collection(), otherProduct = Collection(), otherPage = Collection();
    auto otherUsage = Collection(), shortReport = Collection();
    otherVendor.vid = 0x1234;
    otherProduct.pid = 0xAE8C;  // 8K receiver is outside the verified scope
    otherPage.caps.UsagePage = 1;
    otherUsage.caps.Usage = 2;
    shortReport.caps.FeatureReportByteLength = 31;
    ctx.colls = { otherVendor, otherProduct, otherPage, otherUsage, shortReport };
    before = opens;
    PollNinjutso(ctx);
    assert(opens == before && ctx.observations.empty());

    // USB cable (1915:AE11): the status byte [12] stays 0 there, so the mouse counts as connected.
    // Same fields as a reply captured from a Sora V2 on the cable: 05 15 00 00 01 00 00 00 00 4C 01 00 00 ...
    ctx = Poll({ Status(0x4C, true, false) }, { Cable() });
    assert(ctx.observations.size() == 1 && ctx.IsClaimed(0x1915, 0xAE11) && queries == 1);
    assert(ctx.observations[0].connected && ctx.observations[0].percent == 76 && ctx.observations[0].charging);
    assert(ctx.observations[0].identity.legacyKey == L"ninjutso:1915:AE11" && ctx.observations[0].via == L"USB cable");
    assert(ctx.observations[0].identity.vid == 0x1915 && ctx.observations[0].identity.pid == 0xAE11 &&
           !ctx.observations[0].identity.instance.empty());
    assert(ctx.observations[0].name == L"Ninjutso Sora V2" && ctx.observations[0].kind == DeviceKind::Mouse);
    before = opens;
    PollNinjutso(ctx);  // already claimed: not opened again
    assert(opens == before && ctx.observations.size() == 1);

    // Receiver and cable plugged in together: one entry each, receiver first.
    ctx = Poll({ Status(40), Status(41, true, false) }, { Collection(), Cable() });
    assert(ctx.observations.size() == 2 && queries == 2 && ctx.IsClaimed(0x1915, 0xAE1C) &&
           ctx.IsClaimed(0x1915, 0xAE11));
    assert(ctx.observations[0].via == L"2.4 GHz receiver" && ctx.observations[0].percent == 40 &&
           !ctx.observations[0].charging);
    assert(ctx.observations[1].via == L"USB cable" && ctx.observations[1].percent == 41 &&
           ctx.observations[1].connected && ctx.observations[1].charging);
    assert(ctx.observations[0].identity.legacyKey == L"ninjutso:1915:AE1C" &&
           ctx.observations[1].identity.legacyKey == L"ninjutso:1915:AE11");
    assert(ctx.observations[0].identity.instance != ctx.observations[1].identity.instance);

    // A receiver claimed by an earlier poll does not stop the cable from being read.
    replies = { Status(55, true, false) };
    queries = 0;
    ctx = {};
    ctx.colls = { Collection(), Cable() };
    ctx.Claim(0x1915, 0xAE1C);
    PollNinjutso(ctx);
    assert(ctx.observations.size() == 1 && ctx.observations[0].via == L"USB cable" &&
           ctx.observations[0].percent == 55 && queries == 1);

    // Two identical Sora V2 receivers: both report, each with its own stable instance hint while
    // the shared legacy model key stays the same.
    ctx = Poll({ Status(40), Status(41, true, true) }, { SoraReceiver(L"7&11111111"), SoraReceiver(L"7&22222222") });
    assert(ctx.observations.size() == 2 && queries == 2 && ctx.IsClaimed(0x1915, 0xAE1C));
    assert(ctx.observations[0].percent == 40 && !ctx.observations[0].charging);
    assert(ctx.observations[1].percent == 41 && ctx.observations[1].charging);
    for (const auto& o : ctx.observations) {
        assert(o.identity.source == DeviceSource::Builtin);
        assert(o.identity.vid == 0x1915 && o.identity.pid == 0xAE1C);
        assert(o.identity.legacyKey == L"ninjutso:1915:AE1C" && !o.identity.instance.empty());
        assert(ctx.IsInstanceClaimed(o.identity.instance));
    }
    assert(ctx.observations[0].identity.instance != ctx.observations[1].identity.instance);
    puts("Ninjutso driver tests passed");
}
