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

HidColl Collection(const wchar_t* path = L"PD87M 2.4G", USHORT pid = 0x5088) {
    HidColl c;
    c.path = path;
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

PollContext Poll(std::vector<std::vector<BYTE>> response, HidColl c = Collection(), bool claimed = false) {
    replies = { { c.path, std::move(response) } };
    writes.clear();
    opens = 0;
    PollContext ctx;
    ctx.colls = { c };
    if (claimed) ctx.Claim(c.vid, c.pid);
    PollAtkKeyboard(ctx);
    return ctx;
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
std::wstring HidProduct(const HidColl& c) { return c.path; }

int main() {
    // User's unplugged and charging captures differ at byte 9 only, with byte 8 fixed at 0x35.
    auto ctx = Poll({ Reply() });
    assert(writes.size() == 1 && writes[0] == Request());
    assert(ctx.out.size() == 1 && ctx.out[0].percent == 53 && !ctx.out[0].charging);
    assert(ctx.out[0].key == L"pd87m:5088" && ctx.out[0].name == L"PD87M");
    assert(ctx.out[0].kind == DeviceKind::Keyboard && ctx.out[0].via == L"2.4 GHz receiver");
    assert(ctx.out[0].vid == 0x320F && ctx.out[0].graceSec == 1800 && !ctx.out[0].asleep);
    assert(ctx.IsClaimed(0x320F, 0x5088));
    ctx = Poll({ Reply(53, 1) });
    assert(writes.size() == 1 && ctx.out.size() == 1 && ctx.out[0].charging && ctx.out[0].percent == 53);
    ctx = Poll({ Reply(0) });
    assert(ctx.out[0].percent == 0 && !ctx.out[0].asleep);
    ctx = Poll({ Reply(100, 1) });
    assert(ctx.out[0].percent == 100 && ctx.out[0].charging);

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
    assert(ctx.out.size() == 1 && ctx.out[0].percent == 52);

    ctx = Poll({ Reply(101) });
    assert(ctx.out[0].asleep && ctx.out[0].percent == -1);
    ctx = Poll({ Reply(53, 2) });
    assert(ctx.out[0].asleep && !ctx.out[0].charging);
    ULONGLONG start = GetTickCount64();
    ctx = Poll({});
    assert(GetTickCount64() - start < 1500);
    assert(ctx.out.size() == 1 && ctx.out[0].asleep && ctx.out[0].percent == -1);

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
        assert(opens == 0 && writes.empty() && ctx.out.empty());
    }
    ctx = Poll({ Reply() }, Collection(), true);
    assert(opens == 0 && writes.empty() && ctx.out.empty());
    openOk = false;
    ctx = Poll({});
    assert(writes.empty() && ctx.out[0].asleep);
    openOk = true;
    writeOk = false;
    ctx = Poll({ Reply() });
    assert(ctx.out[0].asleep && ctx.out[0].percent == -1);
    writeOk = true;

    // Preserve ATK receiver throttling and cache while PD87M updates on each application poll.
    ctx = Poll({ Reply(72) }, Collection(L"ATK V75X 2.4G Dongle"));
    assert(ctx.out.size() == 1 && ctx.out[0].name == L"ATK V75X" && ctx.out[0].percent == 72);
    assert(ctx.out[0].key == L"atk_keyboard:5088" && writes.size() == 1);
    ctx = Poll({ Reply(51, 1) });
    assert(writes.size() == 1 && ctx.out[0].percent == 51 && ctx.out[0].charging);
    ctx = Poll({}, Collection(L"ATK V75X 2.4G Dongle"));
    assert(writes.empty() && ctx.out[0].percent == 72 && !ctx.out[0].charging);
    ctx = Poll({ Reply(90, 2) }, Collection(L"ATK V75X", 0x5055));
    assert(writes.size() == 1 && ctx.out[0].percent == 90 && ctx.out[0].charging);
    assert(ctx.out[0].via == L"USB cable" && ctx.IsClaimed(0x320F, 0x5088));

    std::puts("atk keyboard / PD87M driver test passed");
}
