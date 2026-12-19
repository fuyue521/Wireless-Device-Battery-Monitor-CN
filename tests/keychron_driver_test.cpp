// Exercise the Keychron mouse driver with a simulated HID transport; no hardware access.
#include "../src/drivers/drivers.h"

#include <cassert>
#include <cstdio>
#include <map>

namespace {
// Scripted device: a reply per request (command byte, sub byte), queued when the request is written.
std::map<std::pair<BYTE, BYTE>, std::vector<BYTE>> script;
std::vector<std::vector<BYTE>> pending;
std::vector<std::vector<BYTE>> writes;
int opens = 0;

HidColl Collection(USHORT pid, USHORT page, USHORT usage) {
    HidColl c;
    c.path = L"keychron";
    c.vid = 0x3434;
    c.pid = pid;
    c.caps.UsagePage = page;
    c.caps.Usage = usage;
    c.caps.InputReportByteLength = 65;
    c.caps.OutputReportByteLength = 65;
    return c;
}

// 64-byte input report as Read() hands it to the driver (report id 0 already dropped).
std::vector<BYTE> Reply(BYTE cmd, BYTE sub, std::initializer_list<std::pair<int, BYTE>> bytes) {
    std::vector<BYTE> r(64, 0);
    r[0] = cmd;
    r[2] = 0x81;
    r[3] = sub;
    for (auto [i, v] : bytes) r[i] = v;
    return r;
}

// The exact output report the driver must send: report id 0, [cmd][00][81][sub], zeros, checksum.
std::vector<BYTE> Request(BYTE cmd, BYTE sub, BYTE checksum) {
    std::vector<BYTE> w(65, 0);
    w[1] = cmd;
    w[3] = 0x81;
    w[4] = sub;
    w[64] = checksum;
    return w;
}
const std::vector<BYTE> kAsk01 = Request(0x01, 0x01, 0x1E);  // 0xA1 - (01 + 81 + 01)
const std::vector<BYTE> kAsk41 = Request(0x41, 0x01, 0xDE);  // 0xA1 - (41 + 81 + 01)
const std::vector<BYTE> kAsk40 = Request(0x40, 0x00, 0xE0);  // 0xA1 - (40 + 81 + 00)

PollContext PollColls(std::vector<HidColl> colls, std::map<std::pair<BYTE, BYTE>, std::vector<BYTE>> replies) {
    script = std::move(replies);
    pending.clear();
    writes.clear();
    PollContext ctx;
    ctx.colls = std::move(colls);
    PollKeychron(ctx);
    return ctx;
}

PollContext Poll(const HidColl& c, std::map<std::pair<BYTE, BYTE>, std::vector<BYTE>> replies) {
    return PollColls({ c }, std::move(replies));
}

// Two receivers of the same model have distinct HID collection paths.
HidColl Receiver(const std::wstring& instance, USHORT pid, USHORT page, USHORT usage) {
    HidColl c = Collection(pid, page, usage);
    c.path = L"\\\\?\\hid#vid_3434&pid_" + Hex4(pid) + L"&mi_01&col01#" + instance + L"&0&0000#{guid}";
    return c;
}

// 1K receiver (D030/D031): feature report 0x51 on the vendor collection of usage page 0x8C.
std::vector<BYTE> featureReply;               // what GetFeature returns after a matching SetFeature
std::vector<std::vector<BYTE>> featureWrites;
bool featureQueued = false;

HidColl LegacyCollection(USHORT pid) {
    HidColl c;
    c.path = L"keychron-1k";
    c.vid = 0x3434;
    c.pid = pid;
    c.caps.UsagePage = 0x8C;
    c.caps.Usage = 0x01;
    c.caps.FeatureReportByteLength = 1001;
    return c;
}

HidColl LegacyReceiver(const std::wstring& instance, USHORT pid) {
    HidColl c = LegacyCollection(pid);
    c.path = L"\\\\?\\hid#vid_3434&pid_" + Hex4(pid) + L"&mi_01&col01#" + instance + L"&0&0000#{guid}";
    return c;
}

// Status reply [51][06][ok][00][vid lo][vid hi][pid lo][pid hi][..][..][..][battery %][charging].
std::vector<BYTE> Status(BYTE ok, USHORT vid, USHORT pid, BYTE battery, BYTE charging) {
    return { 0x51, 0x06, ok, 0x00, (BYTE)vid, (BYTE)(vid >> 8), (BYTE)pid, (BYTE)(pid >> 8), 0, 0, 0, battery, charging };
}

PollContext PollReceiver1k(const HidColl& c, std::vector<BYTE> reply) {
    featureReply = std::move(reply);
    featureWrites.clear();
    featureQueued = false;
    return Poll(c, {});
}

PollContext PollReceiver1kMulti(std::vector<HidColl> colls, std::vector<BYTE> reply) {
    featureReply = std::move(reply);
    featureWrites.clear();
    featureQueued = false;
    return PollColls(std::move(colls), {});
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
void HidDev::Flush() { pending.clear(); }
bool HidDev::Write(const std::vector<BYTE>& data, int) {
    assert(data.size() == 65 && data[0] == 0);
    writes.push_back(data);
    auto it = script.find({ data[1], data[4] });
    if (it != script.end()) pending.push_back(it->second);
    return true;
}
int HidDev::Read(std::vector<BYTE>& out, int timeoutMs) {
    assert(timeoutMs > 0 && timeoutMs <= 600);
    if (pending.empty()) return -1;
    out = pending.front();
    pending.erase(pending.begin());
    return (int)out.size();
}
bool HidDev::OpenFeatureOnly(const HidColl& c) { return Open(c); }
bool HidDev::SetFeature(const std::vector<BYTE>& data) {
    featureWrites.push_back(data);
    featureQueued = data.size() >= 2 && data[0] == 0x51 && data[1] == 0x06 && !featureReply.empty();
    return true;
}
bool HidDev::GetFeature(BYTE reportId, std::vector<BYTE>& out) {
    assert(reportId == 0x51);
    out.assign(c_.featLen(), 0);
    out[0] = reportId;
    if (!featureQueued) return true;  // nothing queued yet: the report reads back empty
    std::copy(featureReply.begin(), featureReply.end(), out.begin());
    return true;
}
std::wstring HidProduct(const HidColl&) { return L"Keychron 4K Link"; }
std::wstring Hex4(USHORT v) {
    wchar_t text[8];
    swprintf(text, 8, L"%04X", v);
    return text;
}

int main() {
    const auto link4k = Collection(0xD038, 0xFF0A, 0x01);

    // 4K Link: 01 reply without 34 34 / 2D 36 at bytes 6/7 selects the "4k" layout. Battery at byte 6,
    // state at byte 5 (non-zero = charging), paired mouse's product id at bytes 4/5 of the 40 reply.
    auto ctx = Poll(link4k, { { { 0x01, 0x01 }, Reply(0x01, 0x01, { { 6, 0x12 }, { 7, 0x05 } }) },
                              { { 0x41, 0x01 }, Reply(0x41, 0x01, { { 5, 1 }, { 6, 73 }, { 7, 2 }, { 10, 0 }, { 11, 0 } }) },
                              { { 0x40, 0x00 }, Reply(0x40, 0x00, { { 4, 0x21 }, { 5, 0x06 } }) } });
    assert((writes == std::vector<std::vector<BYTE>>{ kAsk01, kAsk41, kAsk40 }));
    assert(ctx.observations.size() == 1);
    assert(ctx.IsClaimed(0x3434, 0xD038));
    {
        const auto& o = ctx.observations[0];
        assert(o.identity.source == DeviceSource::Builtin);
        assert(o.identity.vid == 0x3434 && o.identity.pid == 0xD038);
        assert(o.identity.legacyKey == L"keychron:D038" && o.identity.container.empty());
        assert(!o.identity.instance.empty() && ctx.IsInstanceClaimed(o.identity.instance));
        assert(o.name == L"Keychron M4 4K");
        assert(o.percent == 73 && o.charging);
        assert(o.kind == DeviceKind::Mouse && o.via == L"2.4 GHz receiver");
        assert(o.graceSec == 0);
    }

    // State 0 = not charging; any other state counts as charging. The last case gets no 40 reply.
    ctx = Poll(link4k, { { { 0x01, 0x01 }, Reply(0x01, 0x01, {}) },
                         { { 0x41, 0x01 }, Reply(0x41, 0x01, { { 5, 0 }, { 6, 100 } }) },
                         { { 0x40, 0x00 }, Reply(0x40, 0x00, { { 4, 0xA0 }, { 5, 0x07 } }) } });
    assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 100 && !ctx.observations[0].charging);
    assert(ctx.observations[0].name == L"Keychron M3 4K");
    ctx = Poll(link4k, { { { 0x01, 0x01 }, Reply(0x01, 0x01, {}) },
                         { { 0x41, 0x01 }, Reply(0x41, 0x01, { { 5, 2 }, { 6, 40 } }) } });
    assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 40 && ctx.observations[0].charging);

    // Without a 40 reply, or with an unknown product id, the receiver name is not used and no model
    // is invented.
    assert((writes == std::vector<std::vector<BYTE>>{ kAsk01, kAsk41, kAsk40 }));
    assert(ctx.observations.size() == 1 && ctx.observations[0].name == L"Keychron mouse");
    ctx = Poll(link4k, { { { 0x01, 0x01 }, Reply(0x01, 0x01, {}) },
                         { { 0x41, 0x01 }, Reply(0x41, 0x01, { { 6, 55 } }) },
                         { { 0x40, 0x00 }, Reply(0x40, 0x00, { { 4, 0x99 }, { 5, 0x09 } }) } });
    assert(ctx.observations.size() == 1 && ctx.observations[0].name == L"Keychron mouse" &&
           ctx.observations[0].percent == 55);

    // Battery 0 or out of range on the 4K path: nothing listed, nothing claimed, no 40 query.
    for (BYTE bad : { (BYTE)0, (BYTE)101, (BYTE)0xFF }) {
        ctx = Poll(link4k, { { { 0x01, 0x01 }, Reply(0x01, 0x01, {}) },
                             { { 0x41, 0x01 }, Reply(0x41, 0x01, { { 5, 1 }, { 6, bad }, { 10, 1 }, { 11, 50 } }) } });
        assert(ctx.observations.empty() && ctx.claimed.empty() && ctx.claimedInstances.empty());
        assert((writes == std::vector<std::vector<BYTE>>{ kAsk01, kAsk41 }));
    }

    // No reply at all (mouse asleep / unpaired): nothing listed or claimed.
    ctx = Poll(link4k, {});
    assert(ctx.observations.empty() && ctx.claimed.empty() && ctx.claimedInstances.empty());
    assert((writes == std::vector<std::vector<BYTE>>{ kAsk01, kAsk41 }));
    // 01 answered but 41 not: still nothing.
    ctx = Poll(link4k, { { { 0x01, 0x01 }, Reply(0x01, 0x01, {}) } });
    assert(ctx.observations.empty() && ctx.claimed.empty() && ctx.claimedInstances.empty());
    assert((writes == std::vector<std::vector<BYTE>>{ kAsk01, kAsk41 }));

    // 8K Nordic tag 34 34 at bytes 6/7 on the same collection: unchanged classic path, battery at
    // byte 11, charging at byte 10, only the 01 query is sent.
    const auto receiver8k = Collection(0xD028, 0xFF0A, 0x01);
    ctx = Poll(receiver8k, { { { 0x01, 0x01 }, Reply(0x01, 0x01, { { 5, 0 }, { 6, 0x34 }, { 7, 0x34 }, { 10, 1 }, { 11, 64 } }) },
                             { { 0x41, 0x01 }, Reply(0x41, 0x01, { { 6, 99 } }) } });
    assert((writes == std::vector<std::vector<BYTE>>{ kAsk01 }));
    assert(ctx.observations.size() == 1);
    {
        const auto& o = ctx.observations[0];
        assert(o.identity.source == DeviceSource::Builtin);
        assert(o.identity.vid == 0x3434 && o.identity.pid == 0xD028);
        assert(o.identity.legacyKey == L"keychron:D028" && !o.identity.instance.empty());
        assert(o.percent == 64 && o.charging);
        assert(o.name == L"Keychron mouse" && o.via == L"2.4 GHz receiver");
    }

    // 8K Nordic tag 2D 36: the 8K receiver layout of the 41 reply (state byte 10, battery byte 11),
    // not the 4K one (byte 6 is ignored).
    ctx = Poll(receiver8k, { { { 0x01, 0x01 }, Reply(0x01, 0x01, { { 6, 0x2D }, { 7, 0x36 } }) },
                             { { 0x41, 0x01 }, Reply(0x41, 0x01, { { 5, 1 }, { 6, 99 }, { 10, 3 }, { 11, 81 } }) },
                             { { 0x40, 0x00 }, Reply(0x40, 0x00, { { 4, 0x21 }, { 5, 0x06 } }) } });
    assert((writes == std::vector<std::vector<BYTE>>{ kAsk01, kAsk41 }));
    assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 81 && !ctx.observations[0].charging);
    assert(ctx.observations[0].name == L"Keychron mouse");
    assert(ctx.observations[0].identity.legacyKey == L"keychron:D028" &&
           ctx.observations[0].identity.pid == 0xD028);

    // Collections that are not 65/65 vendor-page ones are never opened.
    opens = 0;
    auto shortReport = link4k;
    shortReport.caps.InputReportByteLength = 33;
    auto mousePage = link4k;
    mousePage.caps.UsagePage = 0x01;
    for (const auto& c : { shortReport, mousePage }) {
        ctx = Poll(c, { { { 0x01, 0x01 }, Reply(0x01, 0x01, {}) } });
        assert(ctx.observations.empty() && writes.empty() && ctx.claimedInstances.empty());
    }
    assert(opens == 0);

    // 1K receiver (D030): M3 (D033) at 87 %, not charging. Only the status command is sent, the
    // receiver is claimed and the 65-byte protocol is not tried on it.
    const auto legacyA = LegacyCollection(0xD030);
    ctx = PollReceiver1k(legacyA, Status(0x01, 0x3434, 0xD033, 87, 0x00));
    assert((featureWrites == std::vector<std::vector<BYTE>>{ { 0x51, 0x06 } }));
    assert(writes.empty());
    assert(ctx.observations.size() == 1);
    assert(ctx.IsClaimed(0x3434, 0xD030));
    {
        const auto& o = ctx.observations[0];
        assert(o.identity.source == DeviceSource::Builtin);
        assert(o.identity.vid == 0x3434 && o.identity.pid == 0xD030);
        assert(o.identity.legacyKey == L"keychron:D033" && !o.identity.instance.empty());
        assert(o.name == L"Keychron M3");
        assert(o.percent == 87 && !o.charging);
        assert(o.kind == DeviceKind::Mouse && o.via == L"2.4 GHz receiver");
    }

    // Type-C receiver (D031), charging; an unknown mouse pid gets the generic name.
    ctx = PollReceiver1k(LegacyCollection(0xD031), Status(0x01, 0x3434, 0xD0FF, 100, 0x01));
    assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 100 && ctx.observations[0].charging);
    assert(ctx.observations[0].name == L"Keychron mouse" && ctx.IsClaimed(0x3434, 0xD031));
    assert(ctx.observations[0].identity.legacyKey == L"keychron:D0FF" && ctx.observations[0].identity.pid == 0xD031);

    // Error status, foreign vendor id, battery out of range, or no reply: nothing listed or claimed.
    for (const auto& bad : { Status(0x00, 0x3434, 0xD033, 50, 0), Status(0x01, 0x1234, 0xD033, 50, 0),
                             Status(0x01, 0x3434, 0xD033, 101, 0), std::vector<BYTE>{} }) {
        ctx = PollReceiver1k(legacyA, bad);
        assert(ctx.observations.empty() && ctx.claimed.empty() && ctx.claimedInstances.empty());
    }

    // The same usage page without a feature report, or another receiver pid: never opened.
    opens = 0;
    auto noFeature = legacyA;
    noFeature.caps.FeatureReportByteLength = 0;
    auto otherPid = LegacyCollection(0xD038);
    for (const auto& c : { noFeature, otherPid }) {
        ctx = PollReceiver1k(c, Status(0x01, 0x3434, 0xD033, 87, 0));
        assert(ctx.observations.empty() && featureWrites.empty() && ctx.claimedInstances.empty());
    }
    assert(opens == 0);

    // Two identical 4K receivers: both are reported with their own stable instance hint while the
    // old model key stays shared (the reconciler owns the end-to-end key).
    {
        const auto receiverA = Receiver(L"7&11111111", 0xD038, 0xFF0A, 0x01);
        const auto receiverB = Receiver(L"7&22222222", 0xD038, 0xFF0A, 0x01);
        ctx = PollColls({ receiverA, receiverB },
                        { { { 0x01, 0x01 }, Reply(0x01, 0x01, {}) },
                          { { 0x41, 0x01 }, Reply(0x41, 0x01, { { 5, 1 }, { 6, 73 }, { 7, 2 }, { 10, 0 }, { 11, 0 } }) },
                          { { 0x40, 0x00 }, Reply(0x40, 0x00, { { 4, 0x21 }, { 5, 0x06 } }) } });
        assert(ctx.observations.size() == 2);
        assert(ctx.IsClaimed(0x3434, 0xD038));
        for (const auto& o : ctx.observations) {
            assert(o.identity.source == DeviceSource::Builtin);
            assert(o.identity.vid == 0x3434 && o.identity.pid == 0xD038);
            assert(o.identity.legacyKey == L"keychron:D038" && !o.identity.instance.empty());
            assert(o.name == L"Keychron M4 4K" && o.percent == 73 && o.charging);
            assert(ctx.IsInstanceClaimed(o.identity.instance));
        }
        assert(ctx.observations[0].identity.instance != ctx.observations[1].identity.instance);
    }

    // Two identical 1K receivers: each receiver's mouse is its own observation; the same mouse
    // model keeps the shared legacy key and gets a per-receiver instance hint.
    {
        ctx = PollReceiver1kMulti({ LegacyReceiver(L"7&33333333", 0xD030), LegacyReceiver(L"7&44444444", 0xD030) },
                                  Status(0x01, 0x3434, 0xD033, 87, 0x00));
        assert(ctx.observations.size() == 2);
        assert((featureWrites == std::vector<std::vector<BYTE>>{ { 0x51, 0x06 }, { 0x51, 0x06 } }));
        assert(ctx.IsClaimed(0x3434, 0xD030));
        for (const auto& o : ctx.observations) {
            assert(o.identity.source == DeviceSource::Builtin);
            assert(o.identity.vid == 0x3434 && o.identity.pid == 0xD030);
            assert(o.identity.legacyKey == L"keychron:D033" && !o.identity.instance.empty());
            assert(o.name == L"Keychron M3" && o.percent == 87 && !o.charging);
            assert(ctx.IsInstanceClaimed(o.identity.instance));
        }
        assert(ctx.observations[0].identity.instance != ctx.observations[1].identity.instance);
    }

    std::puts("Keychron driver tests passed (4K Link, 8K Nordic, 1K receiver, multi-instance, no battery, filtering).");
}
