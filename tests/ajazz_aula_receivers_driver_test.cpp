// Exercise the AJAZZ AJ200P, SONiX FEFC, AULA F99 MAX and VGN Dragonfly Turbo receiver drivers
// with a simulated HID transport; no hardware access.
#include "../src/drivers/drivers.h"

#include <cassert>
#include <cstdio>

namespace {
std::vector<std::vector<BYTE>> replies;
std::vector<std::vector<BYTE>> writes;
std::vector<std::vector<std::vector<BYTE>>> writeReplies;
std::wstring product;
int opens = 0;
bool openOk = true;
bool writeOk = true;

HidColl Collection(USHORT vid, USHORT pid, USHORT page, USHORT usage, USHORT len, int iface = 1,
                   USHORT feat = 0) {
    HidColl c;
    c.vid = vid;
    c.pid = pid;
    c.iface = iface;
    c.path = L"receiver";
    c.caps.UsagePage = page;
    c.caps.Usage = usage;
    c.caps.InputReportByteLength = len;
    c.caps.OutputReportByteLength = len;
    c.caps.FeatureReportByteLength = feat;
    return c;
}

PollContext Poll(std::vector<std::vector<BYTE>> input, std::vector<HidColl> colls) {
    replies = std::move(input);
    writes.clear();
    writeReplies.clear();
    opens = 0;
    PollContext ctx;
    ctx.colls = std::move(colls);
    return ctx;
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
    assert(timeoutMs > 0 && timeoutMs <= 750);
    writes.push_back(data);
    if (writeOk && writes.size() <= writeReplies.size()) {
        for (const auto& reply : writeReplies[writes.size() - 1]) replies.push_back(reply);
    }
    return writeOk;
}
int HidDev::Read(std::vector<BYTE>& out, int timeoutMs) {
    assert(timeoutMs > 0 && timeoutMs <= 750);
    if (replies.empty()) return -1;
    out = replies.front();
    replies.erase(replies.begin());
    if (out.empty()) return -1;
    return (int)out.size();
}
std::wstring HidProduct(const HidColl&) { return product; }
std::wstring Hex4(USHORT v) {
    wchar_t text[8];
    swprintf(text, 8, L"%04X", v);
    return text;
}

int main() {
    openOk = writeOk = true;

    // AJAZZ AJ200P receiver (363C:ED0A): one read-only identity/battery query.
    {
        product = L"AJAZZ AJ200P";
        auto ctx = Poll({}, { Collection(0x363C, 0xED0A, 0xFFA0, 0x0002, 128) });
        PollAjazzAj200p(ctx);
        assert(opens == 1 && writes.size() == 1);
        assert(writes[0] == (std::vector<BYTE>{ 0x0B, 0x13, 0x00 }));
        assert(ctx.observations.size() == 1 && ctx.IsClaimed(0x363C, 0xED0A));
        const auto& o = ctx.observations[0];
        assert(o.identity.source == DeviceSource::Builtin);
        assert(o.identity.vid == 0x363C && o.identity.pid == 0xED0A);
        assert(o.identity.legacyKey == L"aj200p:ED0A" && o.identity.instance.empty());
        assert(o.name == L"AJAZZ AJ200P" && o.kind == DeviceKind::Mouse);
        assert(o.via == L"2.4 GHz receiver" && o.percent == -1 && !o.connected);
        assert(o.graceSec == 1800);
    }

    // Connected reply: level at byte 18, charging unless byte 20 is 1, wireless flag at 17.
    {
        auto make = [](BYTE percent, BYTE charging, BYTE header = 0x0A) {
            std::vector<BYTE> r(128, 0);
            r[0] = header;
            r[1] = 0x13;
            r[2] = 18;
            r[3] = 0;
            r[17] = 1;
            r[18] = percent;
            r[20] = charging;
            return r;
        };
        auto ctx = Poll({ make(65, 0) }, { Collection(0x363C, 0xED0A, 0xFFA0, 0x0002, 128) });
        PollAjazzAj200p(ctx);
        assert(ctx.observations.size() == 1);
        const auto& o = ctx.observations[0];
        assert(o.connected && o.percent == 65 && o.charging);
        ctx = Poll({ make(100, 1, 0x0B) }, { Collection(0x363C, 0xED0A, 0xFFA0, 0x0002, 128) });
        PollAjazzAj200p(ctx);
        assert(ctx.observations.size() == 1 && ctx.observations[0].connected &&
               ctx.observations[0].percent == 100 && !ctx.observations[0].charging);
    }

    // Faulty replies are skipped until a valid one arrives.
    {
        auto good = [](BYTE percent) {
            std::vector<BYTE> r(128, 0);
            r[0] = 0x0A; r[1] = 0x13; r[2] = 18; r[3] = 0; r[17] = 1; r[18] = percent; r[20] = 1;
            return r;
        };
        auto wrongHeader = good(50); wrongHeader[0] = 0x0C;
        auto shortPayload = good(50); shortPayload[2] = 17;
        auto badStatus = good(50); badStatus[3] = 1;
        auto zeroLevel = good(0);
        auto highLevel = good(101);
        auto tooShort = good(50); tooShort.resize(20);
        auto ctx = Poll({ wrongHeader, shortPayload, badStatus, zeroLevel, highLevel, tooShort, good(44) },
                        { Collection(0x363C, 0xED0A, 0xFFA0, 0x0002, 128) });
        PollAjazzAj200p(ctx);
        assert(ctx.observations.size() == 1 && ctx.observations[0].connected &&
               ctx.observations[0].percent == 44 && !ctx.observations[0].charging);
        assert(writes.size() == 1);
    }

    // All listed receiver PIDs are recognised and each keeps its own key; two receivers both report.
    {
        const USHORT pids[] = { 0xED00, 0xED05, 0xED08, 0xED0A, 0xED0C, 0xED1C, 0xED1E, 0xED26,
                                0xFC08, 0xFC0A, 0xFC0C, 0xFC1C, 0xFC1E, 0xFC26 };
        product = L"AJAZZ AJ200 mouse";
        std::vector<HidColl> colls;
        for (USHORT pid : pids) colls.push_back(Collection(0x363C, pid, 0xFFA0, 0x0002, 128));
        auto ctx = Poll({}, colls);
        PollAjazzAj200p(ctx);
        assert(ctx.observations.size() == sizeof(pids) / sizeof(pids[0]));
        for (size_t i = 0; i < ctx.observations.size(); ++i) {
            assert(ctx.observations[i].identity.pid == pids[i]);
            assert(ctx.observations[i].identity.legacyKey == std::wstring(L"aj200p:") + Hex4(pids[i]));
            assert(ctx.observations[i].name == L"AJAZZ AJ200 mouse");
            assert(ctx.IsClaimed(0x363C, pids[i]));
        }
        assert(writes.size() == ctx.observations.size());
    }

    // Product string fallback when the receiver reports none.
    {
        product.clear();
        auto ctx = Poll({}, { Collection(0x363C, 0xED0A, 0xFFA0, 0x0002, 128) });
        PollAjazzAj200p(ctx);
        assert(ctx.observations.size() == 1 && ctx.observations[0].name == L"AJAZZ AJ200 mouse");
    }

    // Layout gates and already-claimed models are never opened.
    for (int fault = 0; fault < 5; ++fault) {
        auto c = Collection(0x363C, 0xED0A, 0xFFA0, 0x0002, 128);
        if (fault == 0) c.vid = 0x363D;
        if (fault == 1) c.pid = 0xED0B;
        if (fault == 2) c.caps.UsagePage = 0xFF9F;
        if (fault == 3) c.caps.Usage = 0x0001;
        if (fault == 4) c.caps.InputReportByteLength = 127;
        product = L"AJAZZ AJ200P";
        auto ctx = Poll({}, { c });
        PollAjazzAj200p(ctx);
        assert(opens == 0 && writes.empty() && ctx.observations.empty() && ctx.claimed.empty());
    }
    {
        PollContext ctx;
        ctx.colls = { Collection(0x363C, 0xED0A, 0xFFA0, 0x0002, 128) };
        ctx.Claim(0x363C, 0xED0A);
        PollAjazzAj200p(ctx);
        assert(opens == 0 && writes.empty() && ctx.observations.empty());
    }

    // Open and write failures never produce a connected reading.
    {
        openOk = false;
        auto ctx = Poll({}, { Collection(0x363C, 0xED0A, 0xFFA0, 0x0002, 128) });
        PollAjazzAj200p(ctx);
        assert(ctx.observations.size() == 1 && !ctx.observations[0].connected && writes.empty());
        openOk = true;
        writeOk = false;
        ctx = Poll({}, { Collection(0x363C, 0xED0A, 0xFFA0, 0x0002, 128) });
        PollAjazzAj200p(ctx);
        assert(ctx.observations.size() == 1 && !ctx.observations[0].connected);
        writeOk = true;
    }

    // SONiX FEFC (0C45:FEFC): one read-only AA 10 query, level at byte 25, no charging flag.
    {
        auto reply = [](BYTE level) {
            std::vector<BYTE> r(33, 0);
            r[0] = 0x55;
            r[1] = 0x10;
            r[25] = level;
            return r;
        };
        product = L"AULA F87 Pro V2C";
        auto ctx = Poll({}, { Collection(0x0C45, 0xFEFC, 0xFF80, 0x0001, 33) });
        writeReplies = { { reply(73) } };
        PollSonixFefc(ctx);
        assert(opens == 1 && writes.size() == 1);
        assert(writes[0] == (std::vector<BYTE>{ 0x00, 0xAA, 0x10 }));
        assert(ctx.observations.size() == 1 && ctx.IsClaimed(0x0C45, 0xFEFC));
        const auto& o = ctx.observations[0];
        assert(o.identity.source == DeviceSource::Builtin);
        assert(o.identity.vid == 0x0C45 && o.identity.pid == 0xFEFC);
        assert(o.identity.legacyKey == L"aula-hub:fefc" && o.identity.instance.empty());
        assert(o.name == L"AULA F87 Pro V2C" && o.kind == DeviceKind::Keyboard);
        assert(o.via == L"2.4 GHz receiver" && o.percent == 73 && !o.charging && o.graceSec == 1800);

        // Generic product strings fall back to the neutral keyboard name.
        for (const wchar_t* name : { L"", L"2.4G Dongle", L"Wireless Receiver", L"USB Dongle" }) {
            product = name;
            ctx = Poll({}, { Collection(0x0C45, 0xFEFC, 0xFF80, 0x0001, 33) });
            writeReplies = { { reply(52) } };
            PollSonixFefc(ctx);
            assert(ctx.observations.size() == 1 && ctx.observations[0].name == L"Wireless keyboard");
        }
        product = L"AULA F87 Pro V2C";

        // Unrelated and out-of-range replies are skipped until a matching one arrives.
        auto wrongMagic = reply(50); wrongMagic[0] = 0x54;
        auto wrongCommand = reply(50); wrongCommand[1] = 0x11;
        auto zero = reply(0);
        auto high = reply(101);
        auto shortReply = std::vector<BYTE>(20, 0);
        ctx = Poll({}, { Collection(0x0C45, 0xFEFC, 0xFF80, 0x0001, 33) });
        writeReplies = { { wrongMagic, wrongCommand, zero, high, shortReply, reply(44) } };
        PollSonixFefc(ctx);
        assert(writes.size() == 1 && ctx.observations.size() == 1 && ctx.observations[0].percent == 44);

        // The first exchange gets no valid reply: the driver retries once on a second write.
        ctx = Poll({}, { Collection(0x0C45, 0xFEFC, 0xFF80, 0x0001, 33) });
        writeReplies = { { wrongMagic }, { reply(67) } };
        PollSonixFefc(ctx);
        assert(writes.size() == 2 && ctx.observations.size() == 1 && ctx.observations[0].percent == 67);

        // Both attempts unanswered: nothing reported, model unclaimed.
        ctx = Poll({}, { Collection(0x0C45, 0xFEFC, 0xFF80, 0x0001, 33) });
        PollSonixFefc(ctx);
        assert(writes.size() == 2 && ctx.observations.empty() && !ctx.IsClaimed(0x0C45, 0xFEFC));

        // Layout gates and already-claimed model.
        for (int fault = 0; fault < 5; ++fault) {
            auto c = Collection(0x0C45, 0xFEFC, 0xFF80, 0x0001, 33);
            if (fault == 0) c.vid = 0x0C46;
            if (fault == 1) c.pid = 0xFEFD;
            if (fault == 2) c.caps.UsagePage = 0xFF81;
            if (fault == 3) c.caps.Usage = 0x0002;
            if (fault == 4) c.caps.OutputReportByteLength = 32;
            ctx = Poll({}, { c });
            PollSonixFefc(ctx);
            assert(opens == 0 && writes.empty() && ctx.observations.empty());
        }
        {
            PollContext claimed;
            claimed.colls = { Collection(0x0C45, 0xFEFC, 0xFF80, 0x0001, 33) };
            claimed.Claim(0x0C45, 0xFEFC);
            PollSonixFefc(claimed);
            assert(opens == 0 && writes.empty() && claimed.observations.empty());
        }
    }

    // AULA F99 MAX on the shared 05AC:024F dongle: two read-only AULA HUB frames, exact product string.
    {
        std::vector<BYTE> firstRequest(33, 0);
        firstRequest[0] = 0x00; firstRequest[1] = 0xAA; firstRequest[2] = 0x10; firstRequest[3] = 0x18;
        std::vector<BYTE> secondRequest = firstRequest;
        secondRequest[4] = 0x18; secondRequest[7] = 0x01;
        auto battery = [](BYTE level, BYTE charging) {
            std::vector<BYTE> r(32, 0);
            r[0] = 0x55; r[1] = 0x10; r[2] = 0x18; r[3] = 0x00;
            r[12] = 0x45; r[13] = 0x0C; r[14] = 0x0A; r[15] = 0x80;
            r[25] = level; r[26] = charging;
            return r;
        };
        auto confirm = [] {
            std::vector<BYTE> r(32, 0);
            r[0] = 0x55; r[1] = 0x10; r[2] = 0x18; r[3] = 0x18;
            r[4] = 0x00; r[5] = 0x00; r[6] = 0x01;
            return r;
        };
        auto f99Collection = [] {
            return Collection(0x05AC, 0x024F, 0xFF60, 0x0061, 33, 3);
        };
        product = L"F99 MAX Dongle";
        for (auto [level, charging] : { std::pair<BYTE, BYTE>{ 61, 0 }, std::pair<BYTE, BYTE>{ 1, 0 },
                                        std::pair<BYTE, BYTE>{ 100, 0 }, std::pair<BYTE, BYTE>{ 61, 1 } }) {
            auto ctx = Poll({}, { f99Collection() });
            writeReplies = { { battery(level, charging) }, { confirm() } };
            PollAulaF99Max(ctx);
            assert(opens == 1 && writes.size() == 2);
            assert(writes[0] == firstRequest && writes[1] == secondRequest);
            assert(ctx.observations.size() == 1 && ctx.IsClaimed(0x05AC, 0x024F));
            const auto& o = ctx.observations[0];
            assert(o.identity.source == DeviceSource::Builtin);
            assert(o.identity.vid == 0x05AC && o.identity.pid == 0x024F);
            assert(o.identity.legacyKey == L"aula-f99max:05AC:024F" && o.identity.instance.empty());
            assert(o.name == L"AULA F99 MAX" && o.kind == DeviceKind::Keyboard);
            assert(o.via == L"2.4 GHz receiver" && o.percent == level);
            assert(o.charging == (charging == 1) && o.connected && o.graceSec == 1800);
        }

        // Noise on the input stream is skipped while waiting for the two replies.
        auto ctx = Poll({}, { f99Collection() });
        writeReplies = { { std::vector<BYTE>(32, 0x13), battery(42, 0) }, { std::vector<BYTE>(32, 0x13), confirm() } };
        PollAulaF99Max(ctx);
        assert(writes.size() == 2 && ctx.observations.size() == 1 && ctx.observations[0].percent == 42);

        // The whole exchange is retried once when the first battery frame goes unanswered.
        ctx = Poll({}, { f99Collection() });
        writeReplies = { {}, { battery(73, 0) }, { confirm() } };
        PollAulaF99Max(ctx);
        assert(writes.size() == 3 && ctx.observations.size() == 1 && ctx.observations[0].percent == 73);

        // A SONiX reply on the same receiver is not accepted as this keyboard's answer.
        ctx = Poll({}, { f99Collection() });
        writeReplies = { { std::vector<BYTE>{ 0x20, 0x01, 0x00, 73 } }, { std::vector<BYTE>{ 0x20, 0x01, 0x00, 73 } } };
        PollAulaF99Max(ctx);
        assert(writes.size() == 2 && ctx.observations.empty() && ctx.claimed.empty());

        // Malformed battery frames are rejected.
        for (int fault = 0; fault < 6; ++fault) {
            auto bad = battery(61, 0);
            if (fault == 0) bad[0] = 0x54;
            if (fault == 1) bad[13] = 0x46;
            if (fault == 2) bad[25] = 0;
            if (fault == 3) bad[25] = 101;
            if (fault == 4) bad[26] = 2;
            if (fault == 5) bad.resize(31);
            ctx = Poll({}, { f99Collection() });
            writeReplies = { { bad }, { bad } };
            PollAulaF99Max(ctx);
            assert(ctx.observations.empty() && ctx.claimed.empty());
        }
        {
            auto badConfirm = confirm();
            badConfirm[6] = 0x00;
            ctx = Poll({}, { f99Collection() });
            writeReplies = { { battery(61, 0) }, { badConfirm }, { battery(61, 0) }, { badConfirm } };
            PollAulaF99Max(ctx);
            assert(writes.size() == 4 && ctx.observations.empty() && ctx.claimed.empty());
        }

        // Only the exact F99 MAX product string is handled; other dongles on 05AC:024F stay with SONiX.
        for (const wchar_t* name : { L"", L"2.4G Dongle", L"AJAZZ AK820 MAX 2.4G", L"AULA F108 Pro Dongle",
                                     L"EPOMAKER EA75", L"F99 MAX" }) {
            product = name;
            ctx = Poll({}, { f99Collection() });
            writeReplies = { { battery(61, 0) }, { confirm() } };
            PollAulaF99Max(ctx);
            assert(opens == 0 && writes.empty() && ctx.observations.empty());
        }
        product = L"F99 MAX Dongle";

        // Layout gates, open/write failures and already-claimed model.
        for (int fault = 0; fault < 5; ++fault) {
            auto c = f99Collection();
            if (fault == 0) c.iface = 1;
            if (fault == 1) c.caps.UsagePage = 0xFF59;
            if (fault == 2) c.caps.Usage = 0x0001;
            if (fault == 3) --c.caps.InputReportByteLength;
            if (fault == 4) --c.caps.OutputReportByteLength;
            ctx = Poll({}, { c });
            PollAulaF99Max(ctx);
            assert(opens == 0 && writes.empty() && ctx.observations.empty());
        }
        openOk = false;
        ctx = Poll({}, { f99Collection() });
        PollAulaF99Max(ctx);
        assert(ctx.observations.empty() && writes.empty());
        openOk = true;
        writeOk = false;
        ctx = Poll({}, { f99Collection() });
        PollAulaF99Max(ctx);
        assert(ctx.observations.empty() && writes.size() == 2);
        writeOk = true;
        {
            writes.clear();
            opens = 0;
            PollContext claimed;
            claimed.colls = { f99Collection() };
            claimed.Claim(0x05AC, 0x024F);
            PollAulaF99Max(claimed);
            assert(opens == 0 && writes.empty() && claimed.observations.empty());
        }
    }

    // VGN Dragonfly Turbo mice on 391D receivers: FFC1:0001, read-only B3 06 query, level at byte 20.
    {
        auto turboReply = [](BYTE level, BYTE header = 0xB4) {
            std::vector<BYTE> r(64, 0);
            r[0] = header;
            r[1] = 0x06;
            r[20] = level;
            return r;
        };
        struct Model { USHORT pid; const wchar_t* name; };
        const Model models[] = {
            { 0x1A20, L"VGN Dragonfly 3 Turbo" },         { 0x1A21, L"VGN Dragonfly 3 Turbo+" },
            { 0x1A22, L"VGN Dragonfly F1 V5 Turbo" },     { 0x1A23, L"VGN Dragonfly F1 V5 Turbo+" },
            { 0x1A35, L"VGN Dragonfly 3 MINI Turbo" },    { 0x1A36, L"VGN Dragonfly 3 MINI Turbo+" },
            { 0x1A3B, L"VGN Dragonfly F1 V5 Air Turbo" }, { 0x1A3C, L"VGN Dragonfly F1 V5 Air Turbo+" },
            { 0x1A3E, L"VGN Dragonfly 3 RT+" },
        };
        for (const Model& m : models) {
            auto ctx = Poll({}, { Collection(0x391D, m.pid, 0xFFC1, 0x0001, 64) });
            writeReplies = { { turboReply(73) } };
            PollVgnTurbo(ctx);
            assert(opens == 1 && writes.size() == 1);
            assert(writes[0] == (std::vector<BYTE>{ 0xB3, 0x06 }));
            assert(ctx.observations.size() == 1 && ctx.IsClaimed(0x391D, m.pid));
            const auto& o = ctx.observations[0];
            assert(o.identity.source == DeviceSource::Builtin);
            assert(o.identity.vid == 0x391D && o.identity.pid == m.pid);
            assert(o.identity.legacyKey == std::wstring(L"vgn:") + Hex4(m.pid) && o.identity.instance.empty());
            assert(o.name == m.name && o.kind == DeviceKind::Mouse);
            assert(o.via == L"2.4 GHz receiver" && o.percent == 73);
            assert(o.connected && !o.charging && o.graceSec == 1800);
        }

        // Bit 7 is masked off the level; sleeping or invalid levels leave the receiver offline.
        {
            auto ctx = Poll({}, { Collection(0x391D, 0x1A22, 0xFFC1, 0x0001, 64) });
            writeReplies = { { turboReply(0x80 | 55) } };
            PollVgnTurbo(ctx);
            assert(ctx.observations.size() == 1 && ctx.observations[0].connected && ctx.observations[0].percent == 55);
        }
        for (BYTE level : { BYTE(0), BYTE(101), BYTE(255) }) {
            auto ctx = Poll({}, { Collection(0x391D, 0x1A22, 0xFFC1, 0x0001, 64) });
            writeReplies = { { turboReply(level) } };
            PollVgnTurbo(ctx);
            assert(ctx.observations.size() == 1 && !ctx.observations[0].connected &&
                   ctx.observations[0].percent == -1 && ctx.IsClaimed(0x391D, 0x1A22));
        }
        {
            auto ctx = Poll({}, { Collection(0x391D, 0x1A22, 0xFFC1, 0x0001, 64) });
            writeReplies = { { turboReply(50, 0xB3) } };
            PollVgnTurbo(ctx);
            assert(ctx.observations.size() == 1 && !ctx.observations[0].connected);
        }

        // Two different receivers both report, and each keeps its own key.
        {
            auto ctx = Poll({}, { Collection(0x391D, 0x1A20, 0xFFC1, 0x0001, 64),
                                  Collection(0x391D, 0x1A3E, 0xFFC1, 0x0001, 64) });
            writeReplies = { { turboReply(30) }, { turboReply(70) } };
            PollVgnTurbo(ctx);
            assert(ctx.observations.size() == 2);
            assert(ctx.observations[0].percent == 30 && ctx.observations[1].percent == 70);
            assert(ctx.IsClaimed(0x391D, 0x1A20) && ctx.IsClaimed(0x391D, 0x1A3E));
        }

        // Layout gates, open failure and already-claimed model.
        for (int fault = 0; fault < 5; ++fault) {
            auto c = Collection(0x391D, 0x1A22, 0xFFC1, 0x0001, 64);
            if (fault == 0) c.vid = 0x391E;
            if (fault == 1) c.pid = 0x1A24;
            if (fault == 2) c.caps.UsagePage = 0xFFC0;
            if (fault == 3) c.caps.Usage = 0x0002;
            if (fault == 4) c.caps.InputReportByteLength = 32;
            auto ctx = Poll({}, { c });
            PollVgnTurbo(ctx);
            assert(opens == 0 && writes.empty() && ctx.observations.empty());
        }
        {
            openOk = false;
            auto ctx = Poll({}, { Collection(0x391D, 0x1A22, 0xFFC1, 0x0001, 64) });
            PollVgnTurbo(ctx);
            assert(ctx.observations.empty() && !ctx.IsClaimed(0x391D, 0x1A22) && writes.empty());
            openOk = true;
            writes.clear();
            opens = 0;
            PollContext claimed;
            claimed.colls = { Collection(0x391D, 0x1A22, 0xFFC1, 0x0001, 64) };
            claimed.Claim(0x391D, 0x1A22);
            PollVgnTurbo(claimed);
            assert(opens == 0 && writes.empty() && claimed.observations.empty());
        }
    }

    std::puts("ajazz_aula_receivers driver tests passed");
    return 0;
}
