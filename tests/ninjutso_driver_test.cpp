// Exercise the production driver with simulated replies; no hardware access.
#include "../src/drivers/drivers.h"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <deque>

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #cond);                            \
            std::abort();                                                                                              \
        }                                                                                                              \
    } while (0)

namespace {
std::deque<std::vector<BYTE>> replies;
std::vector<std::vector<BYTE>> writes;
int opens = 0, queries = 0, featureReads = 0;
bool openOk = true, sendOk = true;

HidColl Collection() {
    HidColl c;
    c.vid = 0x1915;
    c.pid = 0xAE1C;
    c.caps.UsagePage = 0xFFA0;
    c.caps.Usage = 1;
    c.caps.FeatureReportByteLength = 704;
    return c;
}

HidColl TenColl(USHORT pid = 0xEB01) {
    HidColl c;
    c.vid = 0x093A;
    c.pid = pid;
    c.path = L"test";
    c.caps.UsagePage = 0xFF01;
    c.caps.Usage = 1;
    c.caps.FeatureReportByteLength = 16;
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

std::vector<BYTE> TenReply(BYTE cmd, BYTE value) {
    std::vector<BYTE> r(16, 0);
    r[0] = 0x06;
    r[1] = cmd;
    r[8] = value;
    return r;
}

PollContext Poll(std::vector<std::vector<BYTE>> data) {
    replies.assign(data.begin(), data.end());
    writes.clear();
    queries = 0;
    featureReads = 0;
    PollContext ctx;
    ctx.colls = { Collection() };
    PollNinjutso(ctx);
    return ctx;
}

PollContext PollTenRun(std::deque<std::vector<BYTE>> data, HidColl c = TenColl()) {
    replies = std::move(data);
    writes.clear();
    opens = 0;
    queries = 0;
    featureReads = 0;
    PollContext ctx;
    ctx.colls = { c };
    PollNinjutso(ctx);
    return ctx;
}

PollContext PollTenMulti(std::deque<std::vector<BYTE>> data, std::vector<HidColl> colls) {
    replies = std::move(data);
    writes.clear();
    opens = 0;
    queries = 0;
    featureReads = 0;
    PollContext ctx;
    ctx.colls = std::move(colls);
    PollNinjutso(ctx);
    return ctx;
}

HidColl TenReceiver(const std::wstring& instance, USHORT pid = 0xEB01) {
    HidColl c = TenColl(pid);
    c.path = L"\\\\?\\hid#vid_093a&pid_" + Hex4(pid) + L"&mi_01&col01#" + instance + L"&0&0000#{guid}";
    return c;
}
}  // namespace

bool HidDev::OpenFeatureOnly(const HidColl& c) {
    c_ = c;
    h_ = reinterpret_cast<HANDLE>(1);
    ++opens;
    return openOk;
}
void HidDev::Close() { h_ = INVALID_HANDLE_VALUE; }
bool HidDev::SetFeature(const std::vector<BYTE>& data) {
    if (c_.vid == 0x093A) {
        CHECK(data.size() == 16);
        CHECK(data[0] == 0x06 && data[4] == 1);
        for (size_t i = 2; i < data.size(); ++i)
            if (i != 4) CHECK(data[i] == 0);
        writes.push_back(data);
        ++queries;
        return sendOk;
    }
    auto expected = std::vector<BYTE>(32, 0);
    expected[0] = 5;
    expected[1] = 0x15;
    expected[4] = 1;
    assert(data == expected);  // only the documented state query can be sent
    ++queries;
    return sendOk;
}
bool HidDev::GetFeature(BYTE id, std::vector<BYTE>& out) {
    if (c_.vid == 0x093A) {
        CHECK(id == 0x06);
        ++featureReads;
    } else {
        assert(id == 5);
    }
    if (replies.empty()) return false;
    out = replies.front();
    replies.pop_front();
    return true;
}
std::wstring HidProduct(const HidColl&) { return L"Ninjutso Ten Air"; }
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

    // Ninjutso Ten / Ten Air (093A:EB01 receiver, 093A:E020 cable)
    ctx = PollTenRun({ TenReply(0x13, 1), TenReply(0x12, 67), TenReply(0x11, 0) });
    CHECK(ctx.observations.size() == 1 && ctx.IsClaimed(0x093A, 0xEB01));
    CHECK(ctx.observations[0].percent == 67 && !ctx.observations[0].charging && ctx.observations[0].connected);
    CHECK(ctx.observations[0].name == L"Ninjutso Ten Air" && ctx.observations[0].kind == DeviceKind::Mouse);
    CHECK(ctx.observations[0].via == L"2.4 GHz receiver" &&
          ctx.observations[0].identity.legacyKey == L"ninjutso-ten:EB01");
    CHECK(ctx.observations[0].identity.source == DeviceSource::Builtin);
    CHECK(ctx.observations[0].identity.vid == 0x093A && ctx.observations[0].identity.pid == 0xEB01);
    CHECK(!ctx.observations[0].identity.instance.empty() &&
          ctx.IsInstanceClaimed(ctx.observations[0].identity.instance));
    CHECK(writes.size() == 3 && writes[0][1] == 0x13 && writes[1][1] == 0x12 && writes[2][1] == 0x11);

    ctx = PollTenRun({ TenReply(0x13, 0), TenReply(0x12, 67), TenReply(0x11, 0) });
    CHECK(ctx.observations.empty() && ctx.claimed.empty() && ctx.claimedInstances.empty() && writes.size() == 1);
    ctx = PollTenRun({ TenReply(0x13, 1), TenReply(0x12, 101), TenReply(0x11, 0) });
    CHECK(ctx.observations.empty() && ctx.claimed.empty() && ctx.claimedInstances.empty());
    ctx = PollTenRun({ { 0x06, 0 }, TenReply(0x13, 1), TenReply(0x12, 20), TenReply(0x11, 1) });
    CHECK(ctx.observations.size() == 1 && ctx.observations[0].charging && writes.size() == 3);

    for (BYTE pct : { 0, 100 }) {
        ctx = PollTenRun({ TenReply(0x13, 1), TenReply(0x12, pct), TenReply(0x11, 1) }, TenColl(0xE020));
        CHECK(ctx.observations.size() == 1 && ctx.observations[0].percent == pct && ctx.observations[0].charging);
        CHECK(ctx.observations[0].via == L"USB cable" && ctx.IsClaimed(0x093A, 0xE020));
        CHECK(ctx.observations[0].identity.legacyKey == L"ninjutso-ten:E020" &&
              ctx.observations[0].identity.pid == 0xE020);
    }

    auto tenWrongId = TenReply(0x13, 1);
    tenWrongId[0] = 7;
    for (auto bad : std::vector<std::vector<BYTE>>{ {}, { 0x06 }, tenWrongId, TenReply(0x12, 1), std::vector<BYTE>(17, 0) }) {
        ctx = PollTenRun({ bad, bad, bad, TenReply(0x13, 1) });
        CHECK(ctx.observations.empty() && ctx.claimed.empty() && ctx.claimedInstances.empty() &&
              writes.size() == 1 && featureReads == 3);
    }
    ctx = PollTenRun({});
    CHECK(ctx.observations.empty() && ctx.claimed.empty() && featureReads == 3);
    sendOk = false;
    ctx = PollTenRun({});
    CHECK(ctx.observations.empty() && featureReads == 0 && writes.size() == 1);
    sendOk = true;
    openOk = false;
    ctx = PollTenRun({});
    CHECK(ctx.observations.empty() && writes.empty());
    openOk = true;

    for (int variant = 0; variant < 7; ++variant) {
        auto c = TenColl();
        if (variant == 0) c.vid = 0x1234;
        if (variant == 1) c.pid = 0xEA01;
        if (variant == 2) c.caps.UsagePage = 0xFF00;
        if (variant == 3) c.caps.UsagePage = 0xFF02;
        if (variant == 4) c.caps.Usage = 2;
        if (variant == 5) c.caps.FeatureReportByteLength = 64;
        if (variant == 6) c.caps.FeatureReportByteLength = 0;
        ctx = PollTenRun({}, c);
        CHECK(opens == 0 && writes.empty() && ctx.claimed.empty() && ctx.observations.empty());
    }

    ctx = {};
    ctx.colls = { TenColl() };
    ctx.Claim(0x093A, 0xEB01);
    opens = 0;
    PollNinjutso(ctx);
    CHECK(opens == 0);

    // Two identical Ten receivers: both report, each with its own stable instance hint while the
    // shared legacy model key stays the same.
    ctx = PollTenMulti({ TenReply(0x13, 1), TenReply(0x12, 67), TenReply(0x11, 0),
                         TenReply(0x13, 1), TenReply(0x12, 42), TenReply(0x11, 1) },
                       { TenReceiver(L"7&11111111"), TenReceiver(L"7&22222222") });
    CHECK(ctx.observations.size() == 2 && writes.size() == 6);
    CHECK(ctx.observations[0].percent == 67 && !ctx.observations[0].charging);
    CHECK(ctx.observations[1].percent == 42 && ctx.observations[1].charging);
    for (const auto& o : ctx.observations) {
        CHECK(o.identity.source == DeviceSource::Builtin);
        CHECK(o.identity.vid == 0x093A && o.identity.pid == 0xEB01);
        CHECK(o.identity.legacyKey == L"ninjutso-ten:EB01" && !o.identity.instance.empty());
        CHECK(ctx.IsInstanceClaimed(o.identity.instance));
    }
    CHECK(ctx.observations[0].identity.instance != ctx.observations[1].identity.instance);
    CHECK(ctx.IsClaimed(0x093A, 0xEB01));

    puts("Ninjutso driver tests passed");
}
