// Simulated HID replies; checks read-only commands, validation, device filtering and instance claims.
#include "../src/drivers/drivers.h"
#include <cassert>
#include <cstdio>

namespace {
std::vector<std::vector<BYTE>> replies;
int opens = 0, queries = 0;
bool sendOk = true;
bool openOk = true;

HidColl Collection(const wchar_t* path = L"test-receiver", USHORT pid = 0x1002) {
    HidColl c;
    c.path = path;
    c.vid = 0x3057;
    c.pid = pid;
    c.caps.UsagePage = 0xFF05;
    c.caps.Usage = 1;
    c.caps.FeatureReportByteLength = 64;
    return c;
}
std::vector<BYTE> Reply(BYTE command, BYTE value) {
    std::vector<BYTE> r(64, 0);
    r[0] = 0x0E;
    r[1] = 0xA5;
    r[2] = command;
    r[3] = 1;
    r[4] = 1;
    r[5] = value;
    return r;
}
PollContext Poll(std::vector<std::vector<BYTE>> data, USHORT pid = 0x1002) {
    PollContext unplugged;
    PollVaxee(unplugged); // Reset driver state between independent test cases.
    replies = std::move(data);
    queries = 0;
    PollContext ctx;
    ctx.colls = {Collection()};
    ctx.colls[0].pid = pid;
    if (pid == 0x1011) ctx.colls[0].path = L"test-cable";
    PollVaxee(ctx);
    return ctx;
}
void ExpectStructured(const PollContext& ctx, USHORT pid, const wchar_t* legacyKey, const wchar_t* instance) {
    assert(ctx.out.empty());  // migrated driver must not write legacy status rows
    assert(ctx.observations.size() == 1);
    const auto& o = ctx.observations[0];
    assert(o.identity.source == DeviceSource::Builtin);
    assert(o.identity.vid == 0x3057 && o.identity.pid == pid);
    assert(o.identity.legacyKey == legacyKey);
    assert(o.identity.container.empty());
    assert(o.identity.instance == instance);
    assert(o.graceSec == 1800);
}
}  // namespace
bool HidDev::OpenFeatureOnly(const HidColl& c) {
    ++opens;
    if (!openOk) return false;
    c_ = c;
    h_ = reinterpret_cast<HANDLE>(1);
    return true;
}
void HidDev::Close() { h_ = INVALID_HANDLE_VALUE; }
bool HidDev::SetFeature(const std::vector<BYTE>& data) {
    auto expected = std::vector<BYTE>(64, 0);
    expected[0] = 0x0E;
    expected[1] = 0xA5;
    expected[2] = data[2];
    expected[3] = 1;
    expected[4] = 1;
    assert(data[2] == 0x0B || data[2] == 0x10);
    assert(data == expected);
    ++queries;
    return sendOk;
}
bool HidDev::GetFeature(BYTE id, std::vector<BYTE>& out) {
    assert(id == 0x0E);
    if (replies.empty()) return false;
    out = replies.front();
    replies.erase(replies.begin());
    return true;
}
int main() {
    auto ctx = Poll({Reply(0x0B, 13), Reply(0x10, 0)});
    ExpectStructured(ctx, 0x1002, L"vaxee:test-receiver", L"test-receiver");
    const auto& first = ctx.observations[0];
    assert(first.percent == 65 && !first.charging && first.connected);
    assert(first.name == L"VAXEE wireless mouse" && first.kind == DeviceKind::Mouse);
    assert(ctx.IsClaimed(0x3057, 0x1002) && ctx.IsInstanceClaimed(L"test-receiver") && queries == 2);
    assert(first.via == L"2.4 GHz receiver");
    int before = opens;
    PollVaxee(ctx);
    assert(opens == before && ctx.observations.size() == 1);
    ctx = Poll({Reply(0x0B, 12), Reply(0x10, 0)}, 0x2002); // 8K receiver
    ExpectStructured(ctx, 0x2002, L"vaxee:test-receiver", L"test-receiver");
    assert(ctx.observations[0].percent == 60);
    assert(ctx.observations[0].name == L"VAXEE 8K Wireless");
    assert(ctx.observations[0].via == L"2.4 GHz receiver" && ctx.IsClaimed(0x3057, 0x2002));
    ctx = Poll({Reply(0x0B, 14), Reply(0x10, 1)}, 0x1011);
    ExpectStructured(ctx, 0x1011, L"vaxee:test-cable", L"test-cable");
    assert(ctx.observations[0].percent == 70 && ctx.observations[0].charging);
    assert(ctx.observations[0].name == L"ZYGEN NP-01S V2 Wireless" && ctx.observations[0].via == L"USB cable");
    assert(ctx.IsClaimed(0x3057, 0x1011));
    PollContext unplugged;
    PollVaxee(unplugged);
    assert(unplugged.out.empty() && unplugged.observations.size() == 1 && !unplugged.observations[0].connected);
    const auto& gone = unplugged.observations[0];
    assert(gone.identity.source == DeviceSource::Builtin && gone.identity.vid == 0x3057 && gone.identity.pid == 0x1011);
    assert(gone.identity.legacyKey == L"vaxee:test-cable" && gone.identity.instance == L"test-cable");
    assert(gone.percent == -1 && !gone.charging && gone.connected == false);
    assert(unplugged.claimed.empty()); // No hardware is claimed when it is physically gone.
    PollContext unpluggedAgain;
    PollVaxee(unpluggedAgain);
    assert(unpluggedAgain.out.empty() && unpluggedAgain.observations.empty());
    ctx = Poll({Reply(0x0B, 20), Reply(0x10, 1)});
    ExpectStructured(ctx, 0x1002, L"vaxee:test-receiver", L"test-receiver");
    assert(ctx.observations[0].percent == 100 && ctx.observations[0].charging);
    ctx = Poll({Reply(0x0B, 0)});
    ExpectStructured(ctx, 0x1002, L"vaxee:test-receiver", L"test-receiver");
    assert(ctx.observations[0].percent == 0);
    ctx = Poll({Reply(0x0B, 21), Reply(0x0B, 7), Reply(0x10, 0)});
    ExpectStructured(ctx, 0x1002, L"vaxee:test-receiver", L"test-receiver");
    assert(ctx.observations[0].percent == 35 && queries == 3);
    ctx = Poll({Reply(0x0B, 21), Reply(0x10, 10)});
    assert(ctx.observations.empty() && ctx.out.empty() && ctx.claimed.empty());
    auto badHeader = Reply(0x0B, 10);
    badHeader[1] = 0;
    ctx = Poll({badHeader, std::vector<BYTE>(5)});
    assert(ctx.observations.empty() && ctx.out.empty());
    for (int offset : {0, 2, 4}) {
        auto bad = Reply(0x0B, 10);
        bad[offset] = 0;
        ctx = Poll({bad, bad});
        assert(ctx.observations.empty() && ctx.out.empty() && ctx.claimed.empty() && queries == 2);
    }
    // A stale battery reply must not be interpreted as a charging response.
    ctx = Poll({Reply(0x0B, 10), Reply(0x0B, 10)});
    ExpectStructured(ctx, 0x1002, L"vaxee:test-receiver", L"test-receiver");
    assert(ctx.observations[0].percent == 50 && !ctx.observations[0].charging);
    ctx = Poll({});
    assert(ctx.observations.empty() && ctx.out.empty());
    sendOk = false;
    ctx = Poll({Reply(0x0B, 10)});
    assert(ctx.observations.empty() && ctx.out.empty());
    sendOk = true;
    openOk = false;
    ctx = Poll({Reply(0x0B, 10)});
    assert(ctx.observations.empty() && ctx.out.empty() && queries == 0);
    openOk = true;
    ctx = {};
    auto wrongVendor = Collection(), wrongPid = Collection(), wrongPage = Collection();
    auto wrongUsage = Collection(), wrongLength = Collection();
    wrongVendor.vid = 0x1234;
    wrongPid.pid = 0x0002; // Do not send VAXEE commands to ZOWIE or other mice.
    wrongPage.caps.UsagePage = 1;
    wrongUsage.caps.Usage = 2;
    wrongLength.caps.FeatureReportByteLength = 63;
    ctx.colls = {wrongVendor, wrongPid, wrongPage, wrongUsage, wrongLength};
    before = opens;
    PollVaxee(ctx);
    assert(opens == before && ctx.observations.empty() && ctx.out.empty());

    // Two identical receivers on different HID collection paths are both reported and claimed per instance.
    {
        replies = {Reply(0x0B, 13), Reply(0x10, 0), Reply(0x0B, 9), Reply(0x10, 1)};
        queries = 0;
        PollContext multi;
        multi.colls = {Collection(L"test-receiver-a"), Collection(L"test-receiver-b")};
        PollVaxee(multi);
        assert(multi.out.empty() && multi.observations.size() == 2);
        const auto& a = multi.observations[0];
        const auto& b = multi.observations[1];
        assert(a.identity.source == DeviceSource::Builtin && a.identity.vid == 0x3057 && a.identity.pid == 0x1002);
        assert(a.identity.legacyKey == L"vaxee:test-receiver-a" && a.identity.instance == L"test-receiver-a" &&
               a.identity.container.empty());
        assert(b.identity.source == DeviceSource::Builtin && b.identity.vid == 0x3057 && b.identity.pid == 0x1002);
        assert(b.identity.legacyKey == L"vaxee:test-receiver-b" && b.identity.instance == L"test-receiver-b" &&
               b.identity.container.empty());
        assert(a.percent == 65 && !a.charging && a.graceSec == 1800);
        assert(b.percent == 45 && b.charging && b.graceSec == 1800);
        assert(multi.IsInstanceClaimed(L"test-receiver-a") && multi.IsInstanceClaimed(L"test-receiver-b"));
        assert(multi.IsClaimed(0x3057, 0x1002));
        assert(queries == 4);
    }
    puts("VAXEE driver tests passed");
}
