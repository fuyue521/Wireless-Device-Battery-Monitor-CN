#include "../src/drivers/drivers.h"
#include <cassert>
#include <cstdio>
#include <map>
#include <utility>
#include <vector>

namespace {
std::map<std::wstring, std::vector<std::vector<BYTE>>> replies;
std::vector<std::vector<BYTE>> legacyWrites;
bool openOk = true, writeOk = true;
int opens = 0;
HidColl Collection(const wchar_t* path = L"astro-test", USHORT pid = 0x0B0B) {
    HidColl c;
    c.path = path;
    c.vid = 0x046D; c.pid = pid;
    c.caps.UsagePage = 0xFF32; c.caps.Usage = 0x74;
    c.caps.InputReportByteLength = c.caps.OutputReportByteLength = 64;
    return c;
}
HidColl LegacyCollection(const wchar_t* path = L"astro-legacy") {
    HidColl c;
    c.path = path;
    c.vid = 0x9886; c.pid = 0x002C;
    c.iface = 6;
    c.caps.UsagePage = 0xFF32; c.caps.Usage = 0x74;
    c.caps.InputReportByteLength = c.caps.OutputReportByteLength = 64;
    return c;
}
std::vector<BYTE> Reply(BYTE level, BYTE dock = 0) {
    return {2, 12, 6, 0, 6, 12, level, 100, dock};
}
// Gen 4 / Gen 3 / A20 replies: [02][02][len][payload...] (status 02 = OK).
std::vector<BYTE> LegacyReply(BYTE value) { return {2, 2, 1, value}; }
PollContext Poll(std::vector<std::vector<BYTE>> data, HidColl c = Collection()) {
    replies.clear();
    replies[c.path] = std::move(data);
    legacyWrites.clear();
    PollContext ctx; ctx.colls = {c}; PollAstro(ctx); return ctx;
}
PollContext PollMany(std::vector<HidColl> colls,
                     std::map<std::wstring, std::vector<std::vector<BYTE>>> script) {
    replies = std::move(script);
    legacyWrites.clear();
    PollContext ctx; ctx.colls = std::move(colls); PollAstro(ctx); return ctx;
}
}  // namespace
std::wstring Hex4(USHORT v) { wchar_t b[8]; swprintf(b, 8, L"%04X", v); return b; }  // used by the Gen 3 / Gen 4 / A20 paths
bool HidDev::Open(const HidColl& c) { ++opens; c_ = c; return openOk; }
void HidDev::Close() {}
void HidDev::Flush() {}
bool HidDev::Write(const std::vector<BYTE>& data, int) {
    if (data.size() == 2) {  // Gen 4 / Gen 3 / A20 status or battery query
        legacyWrites.push_back(data);
        return writeOk;
    }
    std::vector<BYTE> expected(64, 0);
    expected[0] = 2; expected[1] = 12; expected[2] = 3;
    expected[4] = 6; expected[5] = 12;
    assert(data == expected); return writeOk;
}
int HidDev::Read(std::vector<BYTE>& out, int timeout) {
    assert(timeout > 0 && timeout <= 1000);
    auto& queue = replies[c_.path];
    if (queue.empty()) return -1;
    out = queue.front(); queue.erase(queue.begin()); return (int)out.size();
}
int main() {
    auto ctx = Poll({Reply(99)});
    assert(ctx.observations.size() == 1 && ctx.out.empty());
    const auto& first = ctx.observations[0];
    assert(first.identity.source == DeviceSource::Builtin);
    assert(first.identity.vid == 0x046D && first.identity.pid == 0x0B0B);
    assert(first.identity.legacyKey == L"astro:astro-test");
    assert(first.identity.instance == L"astro-test" && first.identity.container.empty());
    assert(first.percent == 99 && !first.charging);
    assert(first.name == L"ASTRO A50 X" && first.kind == DeviceKind::Headset);
    assert(first.via == L"USB base station" && first.connected && first.graceSec == 0);
    assert(ctx.IsClaimed(0x046D, 0x0B0B) && ctx.IsInstanceClaimed(L"astro-test"));
    int before = opens; PollAstro(ctx); assert(opens == before && ctx.observations.size() == 1);

    ctx = Poll({Reply(0, 1)});
    assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 0 && ctx.observations[0].charging);
    auto push = Reply(100); push[5] = 0;
    ctx = Poll({push}); assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 100);
    auto unrelated = Reply(50); unrelated[4] = 8;
    ctx = Poll({unrelated, Reply(60)}); assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 60);
    for (int field : {0, 1, 2, 3, 4, 5, 6}) {
        auto bad = Reply(50); bad[field] = 255;
        ctx = Poll({bad}); assert(ctx.observations.empty() && ctx.claimed.empty() && ctx.claimedInstances.empty());
    }
    ctx = Poll({{2, 12, 6, 0, 6, 12, 50}}); assert(ctx.observations.empty());
    ctx = Poll({}); assert(ctx.observations.empty());
    auto c = Collection(L"astro-gen5", 0x0B1C);
    ctx = Poll({Reply(75)}, c);
    assert(ctx.observations.size() == 1);
    assert(ctx.observations[0].name == L"ASTRO A50 Gen 5");
    assert(ctx.observations[0].identity.vid == 0x046D && ctx.observations[0].identity.pid == 0x0B1C);
    assert(ctx.observations[0].identity.instance == L"astro-gen5" &&
           ctx.observations[0].identity.legacyKey == L"astro:astro-gen5");
    for (int field = 0; field < 5; ++field) {
        c = Collection();
        if (field == 0) c.vid = 0x1234;
        if (field == 1) c.pid = 0x1234;
        if (field == 2) c.caps.UsagePage = 0xFF00;
        if (field == 3) c.caps.Usage = 1;
        if (field == 4) c.caps.OutputReportByteLength = 20;
        before = opens; ctx = Poll({Reply(50)}, c);
        assert(ctx.observations.empty() && opens == before);
    }
    openOk = false; ctx = Poll({Reply(50)}); assert(ctx.observations.empty());
    openOk = true; writeOk = false; ctx = Poll({Reply(50)}); assert(ctx.observations.empty());
    writeOk = true;

    // Two A50 X base stations (same product id, distinct collection paths) are separate instances,
    // each keeping its own path-based legacy key.
    {
        HidColl a = Collection(L"astro-a");
        HidColl b = Collection(L"astro-b");
        const int beforeMulti = opens;
        ctx = PollMany({a, b}, { { L"astro-a", { Reply(88) } }, { L"astro-b", { Reply(33, 1) } } });
        assert(ctx.observations.size() == 2 && opens == beforeMulti + 2);
        assert(ctx.observations[0].identity.instance == L"astro-a" && ctx.observations[0].percent == 88);
        assert(ctx.observations[1].identity.instance == L"astro-b" && ctx.observations[1].percent == 33 &&
               ctx.observations[1].charging);
        assert(ctx.observations[0].identity.legacyKey == L"astro:astro-a");
        assert(ctx.observations[1].identity.legacyKey == L"astro:astro-b");
        assert(ctx.observations[0].identity.vid == 0x046D && ctx.observations[0].identity.pid == 0x0B0B);
        assert(ctx.IsInstanceClaimed(L"astro-a") && ctx.IsInstanceClaimed(L"astro-b"));
        assert(ctx.IsClaimed(0x046D, 0x0B0B));
    }

    // A50 Gen 4 (9886:002C): single-instance model key with its grace period, docked state and cache path.
    {
        HidColl legacy = LegacyCollection();
        ctx = PollMany({legacy}, { { L"astro-legacy", { LegacyReply(0x03), LegacyReply(0x80 | 63) } } });
        assert(ctx.observations.size() == 1 && ctx.out.empty());
        const auto& o = ctx.observations[0];
        assert(o.identity.source == DeviceSource::Builtin && o.identity.vid == 0x9886 && o.identity.pid == 0x002C);
        assert(o.identity.legacyKey == L"astro:002C");
        assert(o.identity.instance.empty() && o.identity.container.empty());
        assert(o.name == L"ASTRO A50 Gen 4" && o.kind == DeviceKind::Headset);
        assert(o.via == L"USB base station" && o.detail == L"docked");
        assert(o.connected && o.percent == 63 && o.charging && o.graceSec == 1800);
        assert(ctx.IsClaimed(0x9886, 0x002C));
        assert(legacyWrites.size() == 2 && legacyWrites[0] == std::vector<BYTE>({ 0x02, 0x54 }) &&
               legacyWrites[1] == std::vector<BYTE>({ 0x02, 0x7C }));
    }

    puts("Astro driver tests passed");
}
