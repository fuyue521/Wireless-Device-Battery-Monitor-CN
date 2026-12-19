// Darmoshark M3 over its Telink receiver. Protocol reference:
// https://github.com/Barba2k2/darmoshark-m3-configurator/blob/main/PROTOCOL.md
// Each receiver is a separate HID device, so two receivers of this model are polled and reported on
// their own; the old per-collection key already identified the receiver.
#include "drivers.h"

#include <algorithm>
#include <cwctype>

namespace {
constexpr USHORT kVid = 0x248A;
constexpr USHORT kReceiver = 0xFF30;
constexpr USHORT kMouse = 0xFF12;
constexpr BYTE kFeature = 0x51;
constexpr BYTE kBond = 0x03;
constexpr BYTE kIdentify = 0x06;
constexpr ULONGLONG kReceiverTimeoutMs = 1000;
constexpr ULONGLONG kFirstAttemptMs = 300;
constexpr ULONGLONG kQueryTimeoutMs = 500;

USHORT ReadId(const std::vector<BYTE>& reply, size_t offset) {
    return static_cast<USHORT>(reply[offset] | (reply[offset + 1] << 8));
}

// Identifies the receiver a HID collection belongs to. A Windows path looks like
//   \\?\hid#vid_248a&pid_ff30&mi_01&col01#7&2a2b3c4d&0&0000#{guid}
// and the collections of one interface differ only in "&colNN" and the last "&NNNN" of the
// instance part. Paths of another shape (e.g. /dev/hidrawN on Linux) already name one device.
std::wstring DeviceKey(const std::wstring& path) {
    std::wstring p = path;
    for (auto& ch : p) ch = (wchar_t)towlower(ch);
    size_t a = p.find(L'#');
    size_t b = a == std::wstring::npos ? a : p.find(L'#', a + 1);
    size_t e = b == std::wstring::npos ? b : p.find(L'#', b + 1);
    if (e == std::wstring::npos) return p;
    std::wstring hw = p.substr(a + 1, b - a - 1), inst = p.substr(b + 1, e - b - 1);
    size_t col = hw.find(L"&col");
    if (col != std::wstring::npos) hw.erase(col, 6);
    size_t amp = inst.rfind(L'&');
    if (amp != std::wstring::npos) inst.erase(amp);
    return hw + L"#" + inst;
}

std::vector<std::vector<const HidColl*>> GroupByDevice(const std::vector<const HidColl*>& colls,
                                                       std::vector<std::wstring>& order) {
    std::vector<std::vector<const HidColl*>> groups;
    for (const HidColl* c : colls) {
        const std::wstring key = DeviceKey(c->path);
        size_t i = 0;
        while (i < order.size() && order[i] != key) i++;
        if (i == order.size()) {
            order.push_back(key);
            groups.push_back({});
        }
        groups[i].push_back(c);
    }
    return groups;
}

bool Query(HidDev& device, BYTE opcode, std::vector<BYTE>& reply, ULONGLONG receiverDeadline) {
    const auto start = GetTickCount64();
    if (start >= receiverDeadline) return false;
    const auto deadline = (std::min)(receiverDeadline, start + kQueryTimeoutMs);

    device.Flush();
    if (GetTickCount64() >= deadline || !device.SetFeature({kFeature, opcode})) return false;

    std::vector<BYTE> input;
    for (auto now = GetTickCount64(); now < deadline; now = GetTickCount64()) {
        const auto waitMs = static_cast<int>((std::min)(20ULL, deadline - now));
        if (device.Read(input, waitMs) >= 3 &&
            input[0] == 0x54 && input[1] == 0xE4 && input[2] == 2) return false;
        if (GetTickCount64() >= deadline) return false;
        if (device.GetFeature(kFeature, reply) && reply.size() >= 12 &&
            reply[0] == kFeature && reply[1] == opcode) return GetTickCount64() < deadline;
    }
    return false;
}

int ReadBattery(HidDev& device, ULONGLONG deadline) {
    // The bond query replaces any previous battery reply in the receiver's
    // feature buffer before we request another one.
    std::vector<BYTE> reply;
    if (!Query(device, kBond, reply, deadline) ||
        ReadId(reply, 3) != kVid || ReadId(reply, 5) != kMouse || !reply[7]) return -1;
    if (!Query(device, kIdentify, reply, deadline) || reply[2] != 1 ||
        ReadId(reply, 4) != kVid || ReadId(reply, 6) != kMouse || reply[11] > 100) return -1;
    return reply[11];
}
}  // namespace

void PollDarmoshark(PollContext& ctx) {
    auto colls = ctx.Find(kVid, kReceiver, [](const HidColl& c) {
        return c.iface == 1 && c.page() == 0x008C && c.usage() == 1 &&
               c.inLen() == 33 && c.outLen() == 33 && c.featLen() == 1001;
    });
    std::vector<std::wstring> order;
    auto groups = GroupByDevice(colls, order);
    bool emitted = false;
    for (size_t g = 0; g < groups.size(); g++) {
        const std::wstring& instance = order[g];
        if (!instance.empty() && ctx.IsInstanceClaimed(instance)) continue;
        const auto deadline = GetTickCount64() + kReceiverTimeoutMs;
        const HidColl* used = nullptr;
        int percent = -1;
        for (const HidColl* coll : groups[g]) {
            HidDev device;
            if (!device.Open(*coll)) continue;
            // Leave time to reread the bond and retry if the first battery request goes unanswered.
            const auto firstDeadline = (std::min)(deadline, GetTickCount64() + kFirstAttemptMs);
            int level = ReadBattery(device, firstDeadline);
            if (level < 0 && GetTickCount64() < deadline) level = ReadBattery(device, deadline);
            if (level < 0) continue;
            percent = level;
            used = coll;
            break;
        }
        if (percent < 0) continue;

        DeviceObservation o;
        o.identity.source = DeviceSource::Builtin;
        o.identity.vid = kVid;
        o.identity.pid = kReceiver;
        o.identity.instance = instance;
        o.identity.legacyKey = L"darmoshark:" + used->path;
        o.name = L"Darmoshark M3";
        o.kind = DeviceKind::Mouse;
        o.via = L"2.4 GHz receiver";
        o.percent = percent;
        ctx.Add(o, instance);
        emitted = true;
    }
    if (emitted) ctx.Claim(kVid, kReceiver);  // keep the 248A fallbacks from probing the receiver again
}
