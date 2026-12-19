// Exercise the HyperX Pulsefire Haste 2 driver with a simulated HID transport; no hardware access.
#include "../src/drivers/drivers.h"

#include <cassert>
#include <cstdio>
#include <map>

namespace {
using Reports = std::vector<std::vector<BYTE>>;

// Scripted dongle: the reports queued when a request (command byte, sub byte) is written.
std::map<std::pair<BYTE, BYTE>, Reports> script;
Reports pending;
std::vector<std::vector<BYTE>> writes;
int opens = 0;

HidColl Collection(USHORT pid, USHORT page, USHORT inLen = 64, USHORT outLen = 64) {
    HidColl c;
    c.path = L"hyperx";
    c.vid = 0x03F0;
    c.pid = pid;
    c.caps.UsagePage = page;
    c.caps.Usage = 0x0001;
    c.caps.InputReportByteLength = inLen;
    c.caps.OutputReportByteLength = outLen;
    return c;
}

// 64-byte input report as Read() hands it to the driver.
std::vector<BYTE> Report(BYTE id, BYTE sub, std::initializer_list<std::pair<int, BYTE>> bytes = {}) {
    std::vector<BYTE> r(64, 0);
    r[0] = id;
    r[1] = sub;
    for (auto [i, v] : bytes) r[i] = v;
    return r;
}
std::vector<BYTE> Link(BYTE linked) { return Report(0x53, 0x01, { { 2, linked } }); }
std::vector<BYTE> Battery(BYTE percent, BYTE charge = 0) { return Report(0x51, 0x02, { { 2, percent }, { 3, charge } }); }
// Reports the dongle sends on its own after a reconnect; the driver must skip them.
const std::vector<BYTE> kNoise1 = Report(0x44, 0x01), kNoise2 = Report(0x45, 0x02), kNoise3 = Report(0xFB, 0x01, { { 2, 1 } });

const std::vector<BYTE> kAskLink = { 0x52, 0x01 };
const std::vector<BYTE> kAskBattery = { 0x50, 0x02 };

PollContext PollMany(std::vector<HidColl> colls, std::map<std::pair<BYTE, BYTE>, Reports> replies) {
    script = std::move(replies);
    pending.clear();
    writes.clear();
    PollContext ctx;
    ctx.colls = std::move(colls);
    PollHyperX(ctx);
    return ctx;
}
PollContext Poll(const HidColl& c, std::map<std::pair<BYTE, BYTE>, Reports> replies) {
    return PollMany({ c }, std::move(replies));
}
std::map<std::pair<BYTE, BYTE>, Reports> Dongle(const std::vector<BYTE>& link, const std::vector<BYTE>& battery) {
    return { { { 0x52, 0x01 }, { kNoise1, kNoise2, link } }, { { 0x50, 0x02 }, { kNoise3, battery } } };
}

// Structured identity every Haste reading must carry: built-in source, HID ids, the old model key
// as compatibility hint, and the stable per-dongle instance hint.
void ExpectIdentity(const DeviceObservation& o, USHORT pid, const wchar_t* legacy, const std::wstring& instance) {
    assert(o.identity.source == DeviceSource::Builtin);
    assert(o.identity.vid == 0x03F0 && o.identity.pid == pid);
    assert(o.identity.legacyKey == legacy);
    assert(o.identity.instance == instance);
    assert(o.identity.container.empty());
}
}  // namespace

// Stand-ins for the Win32 HID transport. The production driver is linked unchanged.
bool HidDev::Open(const HidColl& c) {
    c_ = c;
    h_ = reinterpret_cast<HANDLE>(1);
    overlapped_ = true;
    ++opens;
    return true;
}
void HidDev::Close() { h_ = INVALID_HANDLE_VALUE; }
bool HidDev::Write(const std::vector<BYTE>& data, int) {
    assert(data.size() == 2);
    writes.push_back(data);
    auto it = script.find({ data[0], data[1] });
    if (it != script.end()) pending.insert(pending.end(), it->second.begin(), it->second.end());
    return true;
}
int HidDev::Read(std::vector<BYTE>& out, int timeoutMs) {
    assert(timeoutMs > 0 && timeoutMs <= 1000);
    if (pending.empty()) return -1;
    out = pending.front();
    pending.erase(pending.begin());
    return (int)out.size();
}
// The Stinger Core path of the same file; never reached by these tests.
bool HidDev::SetFeature(const std::vector<BYTE>&) { return false; }
bool HidDev::GetFeature(BYTE, std::vector<BYTE>&) { return false; }
std::wstring Hex4(USHORT v) {
    wchar_t text[8];
    swprintf(text, 8, L"%04X", v);
    return text;
}
int Clamp100(int v) { return v < 0 ? 0 : v > 100 ? 100 : v; }
int Interpolate(int, const int*, const int*, int) { return 0; }

int main() {
    const auto core = Collection(0x0AB5, 0xFF00);

    // Link up and a battery reply: level, name, kind and claim. Unrelated reports before the replies are skipped.
    auto ctx = Poll(core, Dongle(Link(1), Battery(70)));
    assert((writes == std::vector<std::vector<BYTE>>{ kAskLink, kAskBattery }));
    assert(ctx.out.empty() && ctx.observations.size() == 1);
    const auto& first = ctx.observations[0];
    ExpectIdentity(first, 0x0AB5, L"hyperx:0AB5", L"hyperx");
    assert(first.name == L"HyperX Pulsefire Haste 2 Core Wireless");
    assert(first.kind == DeviceKind::Mouse && first.via == L"2.4 GHz receiver");
    assert(first.connected && first.percent == 70 && !first.charging && !first.asleep);
    assert(first.millivolts == 0 && first.graceSec == 0 && first.detail.empty() && first.levelText.empty());
    assert(ctx.IsClaimed(0x03F0, 0x0AB5) && ctx.IsInstanceClaimed(L"hyperx"));

    // Charge status 1 (charging) and 2 (full, still on the charger) both count as charging; 0 and 3 do not.
    ctx = Poll(core, Dongle(Link(1), Battery(55, 1)));
    assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 55 && ctx.observations[0].charging);
    ctx = Poll(core, Dongle(Link(1), Battery(100, 2)));
    assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 100 && ctx.observations[0].charging);
    ctx = Poll(core, Dongle(Link(1), Battery(40, 3)));
    assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 40 && !ctx.observations[0].charging);

    // Voltage bytes 6/7 are read when the mouse sends them (little endian); the Core sends zero.
    ctx = Poll(core, Dongle(Link(1), Report(0x51, 0x02, { { 2, 80 }, { 6, 0xA4 }, { 7, 0x0F } })));
    assert(ctx.observations.size() == 1 && ctx.observations[0].millivolts == 0x0FA4);

    // After a reconnect the link reply can be missing: the battery reply decides.
    ctx = Poll(core, { { { 0x50, 0x02 }, { kNoise1, kNoise3, Battery(70) } } });
    assert((writes == std::vector<std::vector<BYTE>>{ kAskLink, kAskBattery }));
    assert(ctx.observations.size() == 1 && ctx.observations[0].connected && ctx.observations[0].percent == 70);

    // A battery level above 100 is not a level: the mouse is listed with an unknown level.
    ctx = Poll(core, Dongle(Link(1), Battery(101)));
    assert(ctx.observations.size() == 1 && ctx.observations[0].connected && ctx.observations[0].percent < 0);

    // The other Haste 2 Wireless dongles use the same protocol and their own name.
    ctx = Poll(Collection(0x0D97, 0xFF00), Dongle(Link(1), Battery(33)));
    assert(ctx.observations.size() == 1 && ctx.observations[0].name == L"HyperX Pulsefire Haste 2 Wireless" &&
           ctx.observations[0].percent == 33);
    ctx = Poll(Collection(0x0F98, 0xFF00), Dongle(Link(1), Battery(34)));
    assert(ctx.observations.size() == 1 && ctx.observations[0].identity.legacyKey == L"hyperx:0F98" &&
           ctx.observations[0].identity.pid == 0x0F98 && ctx.observations[0].percent == 34);
    // 0F98 exactly as reported from hardware in PR #312: MI_02, FF00:0001, 64-byte input/output/feature reports.
    auto haste2 = Collection(0x0F98, 0xFF00);
    haste2.iface = 2;
    haste2.caps.FeatureReportByteLength = 64;
    ctx = Poll(haste2, Dongle(Link(1), Battery(86, 1)));
    assert((writes == std::vector<std::vector<BYTE>>{ kAskLink, kAskBattery }));
    assert(ctx.observations.size() == 1 && ctx.observations[0].name == L"HyperX Pulsefire Haste 2 Wireless");
    assert(ctx.observations[0].kind == DeviceKind::Mouse && ctx.observations[0].percent == 86 && ctx.observations[0].charging);
    assert(ctx.IsClaimed(0x03F0, 0x0F98));

    // Two dongles of the same model are each polled and reported with their own instance hint; the
    // legacy model key stays the same on both.
    auto dongleA = Collection(0x0F98, 0xFF00);
    dongleA.path = L"hyperx-a";
    auto dongleB = Collection(0x0F98, 0xFF00);
    dongleB.path = L"hyperx-b";
    ctx = PollMany({ dongleA, dongleB }, Dongle(Link(1), Battery(70)));
    assert(ctx.observations.size() == 2);
    ExpectIdentity(ctx.observations[0], 0x0F98, L"hyperx:0F98", L"hyperx-a");
    ExpectIdentity(ctx.observations[1], 0x0F98, L"hyperx:0F98", L"hyperx-b");
    assert(ctx.observations[0].identity.instance != ctx.observations[1].identity.instance);
    assert(ctx.observations[0].name == L"HyperX Pulsefire Haste 2 Wireless" &&
           ctx.observations[1].name == L"HyperX Pulsefire Haste 2 Wireless");
    assert(ctx.observations[0].percent == 70 && ctx.observations[1].percent == 70);
    assert(ctx.observations[0].graceSec == 0 && ctx.observations[1].graceSec == 0);
    assert(ctx.IsInstanceClaimed(L"hyperx-a") && ctx.IsInstanceClaimed(L"hyperx-b"));
    assert(ctx.IsClaimed(0x03F0, 0x0F98));

    // No reply at all (dongle without a mouse): nothing listed, nothing claimed.
    ctx = Poll(core, {});
    assert(ctx.observations.empty() && ctx.claimed.empty());
    assert((writes == std::vector<std::vector<BYTE>>{ kAskLink, kAskBattery }));

    // Collections that are not vendor-page, or have short reports, are never opened.
    opens = 0;
    for (const auto& c : { Collection(0x0AB5, 0x0001), Collection(0x0AB5, 0xFF00, 4, 64), Collection(0x0AB5, 0xFF00, 64, 1) }) {
        ctx = Poll(c, Dongle(Link(1), Battery(70)));
        assert(ctx.observations.empty() && writes.empty());
    }
    assert(opens == 0);
    // A collection instance that was already handled is not probed again.
    PollContext instanceClaimed;
    instanceClaimed.colls = { core };
    instanceClaimed.ClaimInstance(core.path);
    script = Dongle(Link(1), Battery(70));
    pending.clear();
    PollHyperX(instanceClaimed);
    assert(instanceClaimed.observations.empty() && opens == 0);
    // A model-level legacy claim no longer hides an unclaimed collection instance.
    PollContext modelClaimed;
    modelClaimed.colls = { core };
    modelClaimed.Claim(0x03F0, 0x0AB5);
    script = Dongle(Link(1), Battery(70));
    pending.clear();
    PollHyperX(modelClaimed);
    assert(modelClaimed.observations.size() == 1 && opens == 1);
    assert(modelClaimed.observations[0].identity.instance == L"hyperx");

    // Link down: the mouse is listed as not connected with an unknown level, and no battery query is sent.
    ctx = Poll(core, Dongle(Link(0), Battery(70)));
    assert((writes == std::vector<std::vector<BYTE>>{ kAskLink }));
    assert(ctx.observations.size() == 1 && !ctx.observations[0].connected && ctx.observations[0].percent < 0);
    assert(ctx.IsClaimed(0x03F0, 0x0AB5));

    // Link up again right after: the mouse reports about 40% for a few seconds after power-on, so a reading
    // less than 6 s after the link came up stays unknown and the tray keeps the last value.
    ctx = Poll(core, Dongle(Link(1), Battery(40)));
    assert(ctx.observations.size() == 1 && ctx.observations[0].connected && ctx.observations[0].percent < 0);

    std::puts("HyperX Haste 2 driver tests passed (identity, level, charging, missing link reply, link down, power-on window, filtering).");
}
