// Exercise the AULA A7Pro headset and AULA X9 Ultra mouse drivers with a simulated HID transport.
#include "../src/drivers/drivers.h"

#include <cassert>
#include <cstdio>

namespace {
std::vector<std::vector<BYTE>> replies;
std::vector<std::vector<BYTE>> writes;
std::wstring product;
int opens = 0;
bool openOk = true;
bool writeOk = true;

HidColl HeadsetCollection() {
    HidColl c;
    c.vid = 0x38A6;
    c.pid = 0x0001;
    c.iface = 0;
    c.path = L"aula-a7pro";
    c.caps.UsagePage = 0xFF90;
    c.caps.Usage = 0x0001;
    c.caps.InputReportByteLength = 64;
    c.caps.OutputReportByteLength = 64;
    return c;
}

std::vector<BYTE> HeadsetBattery(BYTE percent, BYTE powerState = 0x02) {
    std::vector<BYTE> r = { 0x55, 0x65, percent, powerState };
    r.resize(64, 0);
    return r;
}

void Reset() {
    replies.clear();
    writes.clear();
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
    assert(timeoutMs > 0 && timeoutMs <= 200);
    writes.push_back(data);
    return writeOk;
}
int HidDev::Read(std::vector<BYTE>& out, int timeoutMs) {
    assert(timeoutMs > 0 && timeoutMs <= 750);
    if (replies.empty()) return -1;
    out = replies.front();
    replies.erase(replies.begin());
    return (int)out.size();
}
std::wstring HidProduct(const HidColl&) { return product; }

int main() {
    openOk = writeOk = true;

    // AULA A7Pro (38A6:0001): only the exact product string on the FF90:0001 64-byte collection is used.
    {
        product = L"AULA-A700";
        Reset();
        PollContext ctx;
        ctx.colls = { HeadsetCollection() };
        PollAulaHeadset(ctx);
        assert(opens == 0 && writes.empty() && ctx.observations.empty() && ctx.claimed.empty());

        product = L"AULA-A7Pro";
        Reset();
        replies = { HeadsetBattery(44, 0x02) };
        PollContext ok;
        ok.colls = { HeadsetCollection() };
        PollAulaHeadset(ok);
        assert(opens == 1 && writes.size() == 1);
        assert(writes[0] == (std::vector<BYTE>{ 0x55, 0x65, 0x01 }));
        assert(ok.observations.size() == 1 && ok.IsClaimed(0x38A6, 0x0001));
        const auto& o = ok.observations[0];
        assert(o.identity.source == DeviceSource::Builtin);
        assert(o.identity.vid == 0x38A6 && o.identity.pid == 0x0001);
        assert(o.identity.legacyKey == L"aula:a7pro" && o.identity.instance.empty());
        assert(o.name == L"AULA A7Pro" && o.kind == DeviceKind::Headset);
        assert(o.via == L"2.4 GHz receiver" && o.percent == 44);
        assert(!o.charging && !o.full && o.connected && !o.asleep);
    }

    // Power state 0x00 means external power: charging below 100 %, full at 100 %.
    struct Scenario {
        BYTE percent;
        BYTE powerState;
        bool charging;
        bool full;
    };
    for (const Scenario s : { Scenario{ 0, 0x02, false, false }, Scenario{ 37, 0x02, false, false },
                              Scenario{ 100, 0x02, false, false }, Scenario{ 0, 0x00, true, false },
                              Scenario{ 37, 0x00, true, false }, Scenario{ 90, 0x00, true, false },
                              Scenario{ 100, 0x00, false, true } }) {
        product = L"AULA-A7Pro";
        Reset();
        replies = { HeadsetBattery(0xFF), HeadsetBattery(s.percent, s.powerState) };
        PollContext ctx;
        ctx.colls = { HeadsetCollection() };
        PollAulaHeadset(ctx);
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == s.percent);
        assert(ctx.observations[0].charging == s.charging && ctx.observations[0].full == s.full);
        assert(ctx.IsClaimed(0x38A6, 0x0001));
    }

    // Malformed replies are skipped until a valid one arrives; an unknown power state rejects the frame.
    {
        product = L"AULA-A7Pro";
        Reset();
        auto unrelated = HeadsetBattery(42);
        unrelated[1] = 0x64;
        replies = { { 0x55, 0x65, 50 }, unrelated, HeadsetBattery(0xFF), HeadsetBattery(58, 0x02) };
        PollContext ctx;
        ctx.colls = { HeadsetCollection() };
        PollAulaHeadset(ctx);
        assert(opens == 1 && ctx.observations.size() == 1 && ctx.observations[0].percent == 58);

        Reset();
        replies = { HeadsetBattery(90, 0x01) };
        PollContext bad;
        bad.colls = { HeadsetCollection() };
        PollAulaHeadset(bad);
        assert(bad.observations.empty() && bad.claimed.empty());

        Reset();
        PollContext silent;
        silent.colls = { HeadsetCollection() };
        PollAulaHeadset(silent);
        assert(silent.observations.empty() && silent.claimed.empty());
    }

    // Layout gates, already-claimed model and failed open.
    product = L"AULA-A7Pro";
    for (int fault = 0; fault < 6; ++fault) {
        auto c = HeadsetCollection();
        if (fault == 0) c.vid = 0x38A7;
        if (fault == 1) c.pid = 0x0002;
        if (fault == 2) c.iface = 1;
        if (fault == 3) c.caps.UsagePage = 0xFF82;
        if (fault == 4) c.caps.Usage = 2;
        if (fault == 5) c.caps.FeatureReportByteLength = 1;
        Reset();
        PollContext ctx;
        ctx.colls = { c };
        PollAulaHeadset(ctx);
        assert(opens == 0 && writes.empty() && ctx.observations.empty());
    }
    {
        Reset();
        PollContext ctx;
        ctx.colls = { HeadsetCollection() };
        ctx.Claim(0x38A6, 0x0001);
        PollAulaHeadset(ctx);
        assert(opens == 0 && writes.empty() && ctx.observations.empty());

        openOk = false;
        Reset();
        PollContext closed;
        closed.colls = { HeadsetCollection() };
        PollAulaHeadset(closed);
        assert(opens == 1 && writes.empty() && closed.observations.empty());
        openOk = true;

        writeOk = false;
        Reset();
        PollContext noWrite;
        noWrite.colls = { HeadsetCollection() };
        PollAulaHeadset(noWrite);
        assert(writes.size() == 1 && noWrite.observations.empty());
        writeOk = true;
    }

    // AULA X9 Ultra mouse on the shared 320F:22A0 "AULA-8K Dongle" receiver.
    auto mouseCollection = [] {
        HidColl c;
        c.vid = 0x320F;
        c.pid = 0x22A0;
        c.iface = 1;
        c.path = L"aula-8k-dongle";
        c.caps.UsagePage = 0xFF1C;
        c.caps.Usage = 0x0092;
        c.caps.InputReportByteLength = 64;
        c.caps.OutputReportByteLength = 64;
        return c;
    };
    auto ack = [](BYTE cmd) {
        return std::vector<BYTE>{ 0x04, 0x00, 0x00, cmd, 0x00, 0x00, 0x00, 0x00 };
    };
    auto mouseBattery = [](BYTE level, BYTE chargeState) {
        std::vector<BYTE> r = { 0x04, 0x00, 0x00, 0x1A, 0x00, 0x00, 0x00, 0x00, level, chargeState };
        return r;
    };
    auto runMouse = [&](std::vector<std::vector<BYTE>> input, HidColl c = HidColl{}) {
        if (c.vid == 0) c = mouseCollection();
        Reset();
        replies = std::move(input);
        PollContext ctx;
        ctx.colls = { c };
        PollAulaMouse(ctx);
        return ctx;
    };

    // Normal reading: START, battery, STOP; level 86 %, charging byte 0.
    {
        product = L"AULA-8K Dongle";
        auto ctx = runMouse({ ack(1), mouseBattery(86, 0), ack(2) });
        assert(opens == 1 && writes.size() == 3);
        assert(writes[0][3] == 1 && writes[1][3] == 0x1A && writes[2][3] == 2);
        for (const auto& w : writes) assert(w.size() == 64 && w[0] == 4);
        assert(ctx.observations.size() == 1 && ctx.IsClaimed(0x320F, 0x22A0));
        const auto& o = ctx.observations[0];
        assert(o.identity.source == DeviceSource::Builtin);
        assert(o.identity.vid == 0x320F && o.identity.pid == 0x22A0);
        assert(o.identity.legacyKey == L"aula_mouse:320F:22A0" && o.identity.instance.empty());
        assert(o.name == L"AULA wireless mouse (X9 / V9)" && o.kind == DeviceKind::Mouse);
        assert(o.via == L"2.4 GHz receiver" && o.percent == 86);
        assert(!o.charging && !o.asleep && o.connected && o.graceSec == 1800);
    }

    // Charging states 1 and 2; short frames before the complete battery frame are ignored.
    for (BYTE state : { BYTE(1), BYTE(2) }) {
        product = L"AULA-8K Dongle";
        Reset();
        replies = { ack(1), { 4, 0, 0, 0x1A }, { 4, 0, 0, 0x1A, 0, 0, 0, 0 },
                    mouseBattery(90, state), ack(2) };
        PollContext ctx;
        ctx.colls = { mouseCollection() };
        PollAulaMouse(ctx);
        assert(ctx.observations.size() == 1 && ctx.observations[0].percent == 90 && ctx.observations[0].charging);
    }

    // Invalid levels, invalid charge state, and a link-down heartbeat all keep the last value asleep.
    for (BYTE level : { BYTE(0), BYTE(101), BYTE(255) }) {
        product = L"AULA-8K Dongle";
        auto ctx = runMouse({ ack(1), mouseBattery(level, 0), ack(2), ack(2) });
        assert(ctx.observations.size() == 1 && ctx.observations[0].asleep && ctx.observations[0].percent == -1);
    }
    {
        product = L"AULA-8K Dongle";
        auto ctx = runMouse({ ack(1), mouseBattery(86, 3), ack(2), ack(2) });
        assert(ctx.observations.size() == 1 && ctx.observations[0].asleep);
    }
    {
        std::vector<BYTE> down = { 4, 0xAA, 0, 0xAA, 0, 0, 0, 0, 0 };
        product = L"AULA-8K Dongle";
        auto ctx = runMouse({ ack(1), down, mouseBattery(86, 0), ack(2) });
        assert(ctx.observations.size() == 1 && ctx.observations[0].asleep &&
               ctx.observations[0].percent == -1);
    }

    // Product string and layout gates, failed open, and no reply at all.
    {
        product = L"AULA-700";
        auto ctx = runMouse({ ack(1), mouseBattery(86, 0), ack(2) });
        assert(opens == 0 && writes.empty() && ctx.observations.empty());
        product = L"AULA-8K Dongle";
        for (int fault = 0; fault < 6; ++fault) {
            auto c = mouseCollection();
            if (fault == 0) c.vid = 0x320E;
            if (fault == 1) c.pid = 0x22A1;
            if (fault == 2) c.iface = 2;
            if (fault == 3) c.caps.UsagePage = 0xFF1B;
            if (fault == 4) c.caps.Usage = 0x0091;
            if (fault == 5) c.caps.OutputReportByteLength = 32;
            ctx = runMouse({ ack(1), mouseBattery(86, 0), ack(2) }, c);
            assert(opens == 0 && writes.empty() && ctx.observations.empty());
        }
        openOk = false;
        ctx = runMouse({ ack(1), mouseBattery(86, 0), ack(2) });
        assert(opens == 1 && writes.empty() && ctx.observations.size() == 1 && ctx.observations[0].asleep &&
               ctx.IsClaimed(0x320F, 0x22A0));
        openOk = true;

        ULONGLONG started = GetTickCount64();
        ctx = runMouse({});
        assert(GetTickCount64() - started < 1200 && ctx.observations.size() == 1 && ctx.observations[0].asleep);
        assert(writes.size() == 2 && writes.back()[3] == 2);
    }

    std::puts("aula driver tests passed");
    return 0;
}
