// Smaller mouse brands, each with a community-documented battery protocol:
//  * Motospeed X6 (Realtek VID 0BDA, receivers FFE0 / FFF2, interface 4): output report B5 [06],
//    reply report B4, byte 20 = level (+128 while charging). The cable (FFF1) reports no battery.
//    From github.com/Jacobz888/LGSTrayBattery-MotospeedX6.
//  * Xenta receivers (Delux M900 Pro, Attack Shark X6 / R1 / X11 / X3 Max / V3 Pro / V6; VID 1D57): the receiver
//    broadcasts input report 03 on usage page 000A every ~2 s: [03][model][40][state][percent],
//    state 2 = full, 3 = charging (percent frozen). From github.com/AeonArcHQ/omarchy-delux-m900.
//    The Attack Shark V6 (model 24) sends 41 instead of 40 in byte 2 ("03 24 41 01 64" on battery at
//    100%, read from a 1D57:FA60 receiver), so both values are accepted.
//    The collection is push-only (no output or feature report), so it is opened read-only, as BatteryTray
//    and attackshark-battery-windows do: a read/write open fails while a vendor app holds it without
//    sharing write access. `--dump` also prints the raw frames it sends, to add models such as the
//    Moxanic Lumi G1 whose receiver (1D57:FA60) was not read yet.
//    GM3323D (1D57:FA60, product "GM3323D") broadcasts the same 5-byte shape with event 40
//    and its level in tens (0-10), not 0-100: "03 00 40 01 09" is 90% on battery, and
//    "03 01 40 01 0A" is 100% with the USB cable attached (byte 1 = 01 on USB power).
//    Verified on hardware against the GM3323D official app.
//  * Ajazz AJ179 family (VID 249A receiver, 248A cable, interface 2): unnumbered 32-byte report,
//    command 10 (device info, answered by the receiver): reply [10][00 = ok]..., [4..7] model id,
//    [12] charging, [13] percent, [14] mouse connected (receiver), [31] = sum([4..30]).
//    From github.com/Rockeyxx/aj179-linux (docs/PROTOCOL.md).
//  * AJAZZ AJ-series mice on the SONiX vendor id 3151 (AJ159 PRO / APEX and siblings). The dongle
//    exposes a 65-byte feature collection on usage page FFFF / usage 02. A SET_FEATURE status poll
//    (report 0x00, opcode 0xF7, zero payload) brings the 2.4 GHz telemetry link up; ~30 ms later
//    GET_FEATURE report 0x05 carries the charge in byte 3 (0..100). A frame with a non-zero byte 1
//    or 2 is transient reconnect garbage and is rejected.
//    From github.com/Aiacos/ajazz-control-center (docs/protocols/mouse/aj_series.md).
//  * AJAZZ AJ139 V2 MC and siblings on PID 2255 (VID A8A5 = 2.4 GHz dongle, A8A4 = USB cable; the PID is
//    shared with the K-snake X11 and NJ07/NJ08 V2, so the mouse gets a generic name). Vendor collection
//    FF01:0010, unnumbered 64-byte output/input reports: request [55][30][A5][chk][2E][00 ...], reply
//    [AA][30]..., byte 8 = percent, byte 9 = non-zero on USB power. Unrelated AA FA / AA ED reports are
//    skipped. The two sources disagree on request byte 3: werquess sends the low byte of sum(bytes 4..63)
//    (2E) and nico2525nn sends 0B with 01 01 in bytes 5..6, so both variants are tried.
//    From github.com/werquess/ajazz-aj139-macos (PROTOCOL.md) and github.com/nico2525nn/AjazzAJ139V2.
//  * Incott G23 V2 / G24 on the PixArt vendor id 093A (522C = 2.4 GHz dongle, 622C = USB cable), vendor
//    collection FF05:0001. Read-only status query: SET_FEATURE report 09 [09][89][00 x7], then
//    GET_FEATURE report 09 until [09][89][battery][dpi/rate]...; battery bit 7 = charging, low 7 bits =
//    percent. The same layout is pushed as input report 09, but only now and then (when the mouse
//    idles or a setting changes), too rarely for a one-shot poll. A reply with bytes 2 and 3 both 0 is
//    stale and skipped. On the cable the first FF05 collection rejects SET_FEATURE, so the collections
//    are tried last to first. From github.com/OmarK6/Incott-Manager (device.go),
//    github.com/HeHaoren/incott-mouse-app (docs/protocol.md) and github.com/FelixNg21/MouseBattery
//    (battery byte layout, verified on a G23 V2 with the 522C dongle).
//  * Delux M800 Pro (VID 248A, receiver 5B2F, cable 5B2E): 33-byte feature report 0x0C on usage page
//    FF00 / usage 01. A SET_FEATURE status query [0C][01][20][00][seq...] is answered via
//    GET_FEATURE 0x0C: bytes [8..11] ASCII model ("M802"), [15] sensor, [18] percent, [19] state
//    (0 = discharging, 1 = charging, 2 = full). The dongle requires incrementing sequence numbers in byte 4.
//  * Wraith W1 (Standard / Freestyle) on the same PixArt ids 093A:522C / 622C and collection FF05, but its
//    firmware uses a different command map: on the W1, 89 reads profile settings, not the status. All
//    commands are 8-byte feature reports with report id 09. Model check first: SET_FEATURE [09][8F]
//    (read device info), then GET_FEATURE 09 until it echoes 8F; byte 3 is the model, 18 = W1 Standard,
//    20 = W1 Freestyle. The Incott models use other codes (1, 2, 3, 6, 8, 9, 14), so a W1 is never read
//    with the Incott query and vice versa. Status: 86 is a per-button read (SET_FEATURE [09][86][button],
//    the feature reply holds that button's mapping). The mouse pushes its status input report 09
//    [09][battery][rate | slot << 4]... in answer to these reads. Each read is done like the web driver's
//    query helper _i(): SET_FEATURE, wait 150 ms (8 ms for other commands), GET_FEATURE 09, and once more
//    20 ms later if the reply is still empty; firing the 86s back to back without reading the replies got
//    no push on the reporter's mouse, not even on the cable. After 8F the sweep over buttons 0, 1, 2, 4, 3
//    (its Ri()) runs once, then the web driver's 700 ms keep-alive Bi() (one 86 for button 0, read back)
//    repeats while the status report is awaited. Battery bit 7 = charging, low 7 bits = percent. From the
//    Wraith web driver at https://www.w1.software/ (assets/index-*.js: READ_INIT 0x8F, READ_STATUS 0x86,
//    _i() timing, Ri() sweep, Bi() on a 700 ms interval, status input report 09 parsed by its Qr()) and
//    the W1 Service v0.1.7 binary (8F, 200 ms, 86 sweep, then report-09 reads on the first FF05 collection).
#include "drivers.h"
#include "xenta_protocol.h"
#include "ardor_fury_v2_protocol.h"

#include <algorithm>
#include <cstdio>
#include <cwctype>
#include <map>
#include <memory>
#include <set>
#include <string>

namespace {

template <class Match>
bool ReadUntil(HidDev& d, std::vector<BYTE>& r, int timeoutMs, Match match) {
    ULONGLONG end = GetTickCount64() + timeoutMs;
    while ((LONGLONG)end - (LONGLONG)GetTickCount64() > 0) {
        int left = (int)((LONGLONG)end - (LONGLONG)GetTickCount64());
        if (d.Read(r, left) < 0) return false;
        if (match(r)) return true;
    }
    return false;
}

// Stable key of the physical device a collection belongs to: strips interface/collection numbers
// from a standard HID path so several collections of one device group together while two
// identical devices stay apart. Paths of another shape are used verbatim.
std::wstring PhysicalDeviceKey(const HidColl& c) {
    std::wstring p = c.path;
    for (auto& ch : p) ch = (wchar_t)towlower(ch);
    size_t a = p.find(L'#');
    size_t b = a == std::wstring::npos ? a : p.find(L'#', a + 1);
    size_t e = b == std::wstring::npos ? b : p.find(L'#', b + 1);
    if (e == std::wstring::npos) return p;
    std::wstring hw = p.substr(a + 1, b - a - 1), inst = p.substr(b + 1, e - b - 1);
    size_t cut = hw.find(L"&mi_");
    size_t col = hw.find(L"&col");
    if (col != std::wstring::npos && (cut == std::wstring::npos || col < cut)) cut = col;
    if (cut != std::wstring::npos) hw.erase(cut);
    size_t amp = inst.rfind(L'&');
    if (amp != std::wstring::npos) inst.erase(amp);
    return hw + L"#" + inst;
}

struct DeviceGroup {
    std::wstring key;
    std::vector<const HidColl*> colls;
};

std::vector<DeviceGroup> GroupCollections(const std::vector<const HidColl*>& colls) {
    std::vector<DeviceGroup> groups;
    for (const HidColl* c : colls) {
        std::wstring key = PhysicalDeviceKey(*c);
        auto it = std::find_if(groups.begin(), groups.end(), [&](const DeviceGroup& g) { return g.key == key; });
        if (it == groups.end()) groups.push_back({ key, { c } });
        else it->colls.push_back(c);
    }
    return groups;
}

DeviceObservation MakeObservation(USHORT vid, USHORT pid, const std::wstring& legacyKey,
                                  const std::wstring& instance) {
    DeviceObservation o;
    o.identity.source = DeviceSource::Builtin;
    o.identity.vid = vid;
    o.identity.pid = pid;
    o.identity.instance = instance;
    o.identity.legacyKey = legacyKey;
    return o;
}

void PollMotospeed(PollContext& ctx) {
    for (USHORT pid : { (USHORT)0xFFE0, (USHORT)0xFFF2, (USHORT)0xFFF1 }) {
        if (ctx.IsClaimed(0x0BDA, pid)) continue;
        bool any = false;
        // Each receiver exposes its own interface-4 collection: report every instance.
        for (const DeviceGroup& group : GroupCollections(ctx.Find(0x0BDA, pid, [](const HidColl& c) {
                 return c.iface == 4 && c.outLen() >= 21;
             }))) {
            std::wstring instance = Hex4(0x0BDA) + L":" + Hex4(pid) + L":" + group.key;
            if (ctx.IsInstanceClaimed(instance)) continue;
            if (pid == 0xFFF1) {  // plugged in: charging, no battery reading over the cable
                DeviceObservation o = MakeObservation(0x0BDA, pid, L"motospeed:" + Hex4(pid), instance);
                o.name = L"Motospeed X6";
                o.kind = DeviceKind::Mouse;
                o.via = L"USB cable";
                o.charging = true;
                ctx.Add(o, instance);
                any = true;
                continue;
            }
            for (const HidColl* c : group.colls) {
                HidDev d;
                if (!d.Open(*c)) continue;
                d.Flush();
                if (!d.Write({ 0xB5, 0x06 })) continue;
                std::vector<BYTE> r;
                if (!ReadUntil(d, r, 1500, [](const std::vector<BYTE>& r) { return r.size() > 20 && r[0] == 0xB4; })) continue;
                int raw = r[20];
                DeviceObservation o = MakeObservation(0x0BDA, pid, L"motospeed:" + Hex4(pid), instance);
                o.name = L"Motospeed X6";
                o.kind = DeviceKind::Mouse;
                o.via = L"2.4 GHz receiver";
                o.charging = raw >= 128;
                o.percent = Clamp100(o.charging ? raw - 128 : raw);
                ctx.Add(o, instance);
                any = true;
                break;
            }
        }
        if (any) ctx.Claim(0x0BDA, pid);
    }
}

// Xenta receiver (1D57:FA60, also FA65; cable FA55 / 2155), used by Delux and Attack Shark mice.
// M900 Pro reports model 30/event 40 (documented) and model 50/event 41 (captured from hardware).
// Receivers broadcast [03][model][event][state][level] every ~2 s; nothing is sent to them. The handle
// stays open between polls so these frames queue up. A reading counts once two frames agree, because
// every link-up starts with a false 100% (github.com/qu1ncky/BatteryTray, XentaReceiverProvider).
struct XentaModel { BYTE code; const wchar_t* name; bool tens; };
const XentaModel kXentaModels[] = {
    { 0x3D, L"Delux M900 Pro", false },
    { 0x30, L"Delux M900 Pro", false },
    { 0x50, L"Delux M900 Pro", false },
    { 0x55, L"Attack Shark X11", false },
    { 0x4E, L"Attack Shark X3 Max", false },
    { 0xE5, L"Attack Shark V3 Pro", false },
    { 0x24, L"Attack Shark V6", false },
    { 0x10, L"Attack Shark X6 / R1", true },  // level reported in tens (0-10)
};

struct XentaListener {
    std::unique_ptr<HidDev> dev;
    std::vector<BYTE> last, prev;  // the two most recent battery frames
    ULONGLONG lastFrameAt = 0;
    // ARDOR Fury V2: keep the last CONFIRMED tier even when one new frame
    // arrives or a polling interval contains no frames.
    int ardorConfirmed = -1;
    int ardorCandidate = -1;
    int ardorCandidateCount = 0;
    ULONGLONG ardorConfirmedAt = 0;
    bool gm3323dCandidate = false;  // USB product string == "GM3323D"
    bool gm3323d = false;           // product string AND the observed GM3323D frame shape
};
std::map<std::wstring, XentaListener> g_xenta;  // by collection path

void PollXenta(PollContext& ctx) {
    const USHORT pids[] = { 0xFA60, 0xFA65, 0xFA55, 0x2155 };
    std::set<std::wstring> present;
    for (USHORT pid : pids) {
        if (ctx.IsClaimed(0x1D57, pid)) continue;
        bool any = false;
        for (const HidColl* c : ctx.Find(0x1D57, pid, [](const HidColl& c) { return c.page() == 0x000A && c.inLen() >= 5; })) {
            present.insert(c->path);
            // The collection path is the receiver's stable instance: two identical receivers keep
            // separate listeners and both report.
            std::wstring instance = Hex4(0x1D57) + L":" + Hex4(pid) + L":" + c->path;
            if (ctx.IsInstanceClaimed(instance)) continue;
            XentaListener& l = g_xenta[c->path];
            bool fresh = !l.dev;
            if (fresh) {
                l.dev = std::make_unique<HidDev>();
                if (!l.dev->OpenReadOnly(*c)) { g_xenta.erase(c->path); continue; }
                l.gm3323dCandidate = pid == 0xFA60 && HidProduct(*c) == L"GM3323D";
            }
            // Take everything queued since the last poll; a new listener waits for two frames.
            ULONGLONG until = GetTickCount64() + (fresh ? 5000 : 0);
            std::vector<BYTE> r;
            int got = 0;
            while (true) {
                int wait = fresh && got < 2 ? (int)std::max<LONGLONG>(1, (LONGLONG)until - (LONGLONG)GetTickCount64()) : 30;
                if (fresh && got < 2 && (LONGLONG)until - (LONGLONG)GetTickCount64() <= 0) break;
                if (l.dev->Read(r, wait) < 5) break;
                xenta_protocol::BatteryReport frame;
                if (!xenta_protocol::ParseBatteryReport(r, frame)) continue;
                l.prev = l.last;
                l.last.assign(r.begin(), r.begin() + 5);
                l.lastFrameAt = GetTickCount64();
                // Only ARDOR's known frame shape on FA60 uses this tier decoder.
                // Compare decoded percent, NOT the full five bytes: the fifth
                // byte can change when the charge tier changes.
                if (pid == 0xFA60 && r[1] == 0x00) {
                    int pct = ArdorFuryV2Percent(r.data(), r.size());
                    if (pct >= 0) {
                        if (pct == l.ardorCandidate) {
                            if (l.ardorCandidateCount < 2) ++l.ardorCandidateCount;
                        } else {
                            l.ardorCandidate = pct;
                            l.ardorCandidateCount = 1;
                        }
                        if (l.ardorCandidateCount >= 2) {
                            l.ardorConfirmed = pct;
                            l.ardorConfirmedAt = l.lastFrameAt;
                        }
                    }
                }
                got++;
            }
            // For ARDOR, an established battery reading remains usable between
            // polls. If the dongle stops sending reports for 45 s, mark asleep
            // rather than pretending its last known percent is current.
            bool ardorActive = pid == 0xFA60 && l.ardorConfirmed >= 0 &&
                GetTickCount64() - l.ardorConfirmedAt <= 45000;
            if (l.last.empty()) continue;
            if (!ardorActive && GetTickCount64() - l.lastFrameAt > 15000) continue;  // other Xenta / stale
            bool cable = pid == 0xFA55 || pid == 0x2155;
            xenta_protocol::BatteryReport frame;
            if (!xenta_protocol::ParseBatteryReport(l.last, frame)) continue;
            BYTE code = frame.model, st = frame.state, level = frame.level;
            // Require both the USB product name and the observed frame shape before
            // treating a receiver as GM3323D; a shared FA60 receiver with a different
            // device/payload keeps its original name and decoding.
            l.gm3323d = l.gm3323dCandidate && frame.event == 0x40 &&
                (code == 0x00 || code == 0x01) && st == 0x01 &&
                level >= 1 && level <= 10;
            const XentaModel* model = nullptr;
            for (const auto& m : kXentaModels)
                if (m.code == code) model = &m;
            DeviceObservation o = MakeObservation(0x1D57, pid, L"xenta:" + Hex4(pid), instance);
            o.name = l.gm3323d ? L"GM3323D" : (model ? model->name : L"Wireless mouse");
            o.kind = DeviceKind::Mouse;
            o.via = cable ? L"USB cable" : L"2.4 GHz receiver";
            bool agreed = l.prev == l.last;
            // ARDOR Fury V2 shares the FA60 receiver with other Xenta devices, but
            // broadcasts 03 00 40 33 07 for 50% and 03 00 40 73 08 for
            // 75%. The fifth byte is not fixed. Do not apply to other PIDs.
            int ardorPct = (pid == 0xFA60 && !cable)
                ? ArdorFuryV2Percent(l.last.data(), l.last.size()) : -1;
            const bool delux = pid == 0xFA65 && (code == 0x30 || code == 0x50);
            if (delux) {
                if (st == 0x02) o.percent = 100;
                else if (st == 0x03) {
                    o.charging = true;
                    if (level <= 100) o.percent = level;
                } else if (agreed && st == 0x01 && level >= 1 && level <= 100) {
                    o.percent = level;
                }
            } else if (ardorPct >= 0) {
                o.name = L"ARDOR GAMING Fury V2";
                if (ardorActive) o.percent = l.ardorConfirmed;
                // While a tier changes, show the last confirmed value instead
                // of flashing `asleep`. New tier is committed after 2 reports.
            } else if (cable || st == 0x02 || st == 0x03) {
                o.charging = true;  // the level is frozen on external power
                if (st == 0x02 && !cable) o.percent = 100;
            } else if (agreed) {
                if (model && model->tens) {
                    if (level >= 1 && level <= 10) o.percent = level * 10;
                } else if (l.gm3323d) {
                    o.percent = level * 10;
                    o.charging = code == 0x01;
                } else if (st == 0x01 && level >= 1 && level <= 100) {
                    o.percent = level;
                }
            }
            if (o.percent < 0 && !o.charging) o.asleep = true;  // shown with the last known value
            ctx.Add(o, instance);
            any = true;
        }
        if (any) ctx.Claim(0x1D57, pid);
    }
    for (auto it = g_xenta.begin(); it != g_xenta.end();)  // forget receivers that were unplugged
        it = present.count(it->first) ? std::next(it) : g_xenta.erase(it);
}

void PollAjazz(PollContext& ctx) {
    for (USHORT vendor : { (USHORT)0x249A, (USHORT)0x248A }) {
        for (auto [vid, pid] : ctx.Products(vendor)) {
            bool any = false;
            // Each receiver/cable exposes its own interface-2 collection: report every instance.
            for (const DeviceGroup& group : GroupCollections(ctx.Find(vid, pid, [](const HidColl& c) {
                     return c.iface == 2 && c.outLen() == 33 && c.inLen() == 33;
                 }))) {
                std::wstring instance = Hex4(vid) + L":" + Hex4(pid) + L":" + group.key;
                if (ctx.IsInstanceClaimed(instance)) continue;
                for (const HidColl* c : group.colls) {
                    HidDev d;
                    if (!d.Open(*c)) continue;
                    d.Flush();
                    if (!d.Write({ 0x00, 0x10 })) continue;  // report id 0, command 10, zero payload (checksum 0)
                    std::vector<BYTE> r;
                    bool ok = ReadUntil(d, r, 1500, [](const std::vector<BYTE>& r) {
                        if (r.size() < 32 || r[0] != 0x10 || r[1] != 0x00) return false;
                        unsigned sum = 0;
                        for (int i = 4; i <= 30; i++) sum += r[i];
                        return (BYTE)sum == r[31];
                    });
                    if (!ok || r[13] > 100) continue;
                    std::string model;
                    for (int i = 4; i < 8 && r[i] >= 0x20 && r[i] < 0x7F; i++) model += (char)r[i];
                    std::wstring name = model.size() == 4 && model[0] == 'M' ? L"Ajazz AJ" + std::wstring(model.begin() + 1, model.end()) : L"Ajazz mouse";
                    // Other brands ship the same Telink-style receiver and answer this protocol with an
                    // Mxxx model field: a MEETION mouse on 249A:5C2F reports "MeetionWireless" yet used to
                    // show up as "Ajazz AJ620" (issue 2). Prefer the product string when it names another
                    // brand, keeping the model number from the reply.
                    std::wstring product = HidProduct(*c);
                    std::wstring lowered = product;
                    for (wchar_t& ch : lowered) ch = (wchar_t)towlower(ch);
                    if (lowered.find(L"meetion") != std::wstring::npos)
                        name = model.size() == 4 && model[0] == 'M' ? L"Meetion " + std::wstring(model.begin() + 1, model.end()) : L"Meetion mouse";
                    DeviceObservation o = MakeObservation(vid, pid, L"ajazz:" + Hex4(vid) + L":" + Hex4(pid), instance);
                    o.name = name;
                    o.kind = DeviceKind::Mouse;
                    bool receiver = vid == 0x249A;
                    o.via = receiver ? L"2.4 GHz receiver" : L"USB cable";
                    o.connected = !receiver || r[14] != 0;
                    o.charging = r[12] != 0;
                    if (o.connected) o.percent = r[13];
                    ctx.Add(o, instance);
                    any = true;
                    break;
                }
            }
            if (any) ctx.Claim(vid, pid);
        }
    }
}

void PollAjazzAjSeries(PollContext& ctx) {
    for (auto [vid, pid] : ctx.Products(0x3151)) {
        bool any = false;
        // One FFFF:0002 feature collection per mouse: report every physical instance.
        for (const DeviceGroup& group : GroupCollections(ctx.Find(vid, pid, [](const HidColl& c) {
                 return c.page() == 0xFFFF && c.usage() == 0x02 && c.featLen() >= 65;
             }))) {
            std::wstring instance = Hex4(vid) + L":" + Hex4(pid) + L":" + group.key;
            if (ctx.IsInstanceClaimed(instance)) continue;
            for (const HidColl* c : group.colls) {
                HidDev d;
                if (!d.OpenFeatureOnly(*c)) continue;
                std::vector<BYTE> req(c->featLen(), 0);
                req[0] = 0x00;  // unnumbered report
                req[1] = 0xF7;  // status poll: brings the 2.4 GHz telemetry link up
                if (!d.SetFeature(req)) continue;
                Sleep(30);
                std::vector<BYTE> r;
                if (!d.GetFeature(0x05, r) || r.size() < 4) continue;
                if (r[0] != 0x05 || r[1] != 0 || r[2] != 0) continue;  // malformed / reconnect frame
                int pct = r[3];
                if (pct > 100) continue;
                DeviceObservation o = MakeObservation(vid, pid, L"ajazzaj:" + Hex4(vid) + L":" + Hex4(pid), instance);
                o.name = HidProduct(*c);
                if (o.name.empty()) o.name = L"AJAZZ mouse";
                o.kind = DeviceKind::Mouse;
                o.via = L"2.4 GHz receiver";
                o.connected = pct > 0;  // 0 means the link is up but the mouse is off
                if (o.connected) o.percent = pct;
                ctx.Add(o, instance);
                any = true;
                break;
            }
        }
        if (any) ctx.Claim(vid, pid);
    }
}

void PollAjazzAj139(PollContext& ctx) {
    for (USHORT vendor : { (USHORT)0xA8A5, (USHORT)0xA8A4 }) {
        const USHORT pid = 0x2255;
        if (ctx.IsClaimed(vendor, pid)) continue;
        bool any = false;
        // One FF01:0010 collection per device: report every physical instance.
        for (const DeviceGroup& group : GroupCollections(ctx.Find(vendor, pid, [](const HidColl& c) {
                 return c.page() == 0xFF01 && c.usage() == 0x0010 && c.outLen() >= 65 && c.inLen() >= 65;
             }))) {
            std::wstring instance = Hex4(vendor) + L":" + Hex4(pid) + L":" + group.key;
            if (ctx.IsInstanceClaimed(instance)) continue;
            for (const HidColl* c : group.colls) {
                HidDev d;
                if (!d.Open(*c)) continue;
                auto isBattery = [](const std::vector<BYTE>& r) { return r.size() > 9 && r[0] == 0xAA && r[1] == 0x30; };
                std::vector<BYTE> r;
                d.Flush();
                bool ok = d.Write({ 0x00, 0x55, 0x30, 0xA5, 0x2E, 0x2E }) && ReadUntil(d, r, 700, isBattery);
                if (!ok) ok = d.Write({ 0x00, 0x55, 0x30, 0xA5, 0x0B, 0x2E, 0x01, 0x01 }) && ReadUntil(d, r, 800, isBattery);
                if (!ok || r[8] > 100) continue;
                bool cable = vendor == 0xA8A4;
                DeviceObservation o = MakeObservation(vendor, pid, L"ajazz139:" + Hex4(vendor) + L":" + Hex4(pid), instance);
                o.name = L"AJAZZ wireless mouse";
                o.kind = DeviceKind::Mouse;
                o.via = cable ? L"USB cable" : L"2.4 GHz receiver";
                o.charging = r[9] != 0;
                o.connected = cable || r[8] > 0;  // 0 from the dongle: the mouse is off or out of range
                if (o.connected) o.percent = r[8];
                ctx.Add(o, instance);
                any = true;
                break;
            }
        }
        if (any) ctx.Claim(vendor, pid);
    }
}

// Wraith W1: see the header. Once a dongle has answered as a W1, it stays one for the rest of the run, so
// a W1 that is asleep (no device-info reply) is not handed to the Incott driver.
void PollWraithW1(PollContext& ctx) {
    static int knownModel[2] = { 0, 0 };  // 522C, 622C: last W1 model code seen (0 = not a W1 yet)
    for (USHORT pid : { (USHORT)0x522C, (USHORT)0x622C }) {
        if (ctx.IsClaimed(0x093A, pid)) continue;
        int& model = knownModel[pid == 0x622C];
        auto colls = ctx.Find(0x093A, pid, [](const HidColl& c) { return c.page() == 0xFF05 && c.featLen() >= 9; });
        if (colls.empty()) continue;
        std::reverse(colls.begin(), colls.end());  // on the cable the first FF05 collection rejects SET_FEATURE
        HidDev d;
        int replied = 0;  // model code from the device-info read, -1 = answered but not a W1
        for (const HidColl* c : colls) {
            if (!d.OpenFeatureOnly(*c)) continue;
            if (!d.SetFeature({ 0x09, 0x8F })) { d.Close(); continue; }
            std::vector<BYTE> r;
            for (int i = 0; i < 10 && !replied; i++) {
                Sleep(50);
                if (!d.GetFeature(0x09, r)) break;
                if (r.size() >= 4 && r[0] == 0x09 && r[1] == 0x8F) replied = (r[3] == 18 || r[3] == 20) ? r[3] : -1;
            }
            if (replied) break;
            d.Close();
        }
        if (replied < 0) { model = 0; continue; }  // another PixArt mouse (Incott): leave it to PollIncott
        if (replied) model = replied;
        if (!model) continue;  // no answer and never seen as a W1

        bool cable = pid == 0x622C;
        // The shared 093A:522C / 622C PIDs and broadcast status push cannot tell two W1 mice apart
        // from one mouse on cable and receiver, so this stays single-instance.
        DeviceObservation o = MakeObservation(0x093A, pid, L"wraithw1:" + Hex4(pid), L"");
        o.name = model == 20 ? L"Wraith W1 Freestyle" : L"Wraith W1";
        o.kind = DeviceKind::Mouse;
        o.via = cable ? L"USB cable" : L"2.4 GHz receiver";
        if (!cable) o.graceSec = 1800;  // keep the last value if a sleeping mouse stops answering
        o.connected = false;
        if (d.ok()) {
            // Listen on every FF05 collection with an input report: the status push may arrive on any of them.
            std::vector<std::unique_ptr<HidDev>> ins;
            for (const HidColl* c : ctx.Find(0x093A, pid, [](const HidColl& c) { return c.page() == 0xFF05 && c.inLen() >= 2; })) {
                auto in = std::make_unique<HidDev>();
                if (!in->OpenReadOnly(*c)) continue;
                in->Flush();
                ins.push_back(std::move(in));
            }
            std::vector<BYTE> r;
            bool got = false;
            // One 86 (per-button read) the way the web driver's _i() does it: SET_FEATURE, 150 ms, GET_FEATURE,
            // and a second GET 20 ms later if the reply is still empty. Input reports that arrive meanwhile
            // stay queued by Windows and are read afterwards.
            auto readButton = [&d](BYTE button) {
                if (!d.SetFeature({ 0x09, 0x86, button })) return false;
                std::vector<BYTE> f;
                for (int t = 0; t < 2; t++) {
                    Sleep(t == 0 ? 150 : 20);
                    if (!d.GetFeature(0x09, f)) return true;
                    if (f.size() >= 4 && f[1] == 0x86) break;
                }
                return true;
            };
            auto listen = [&](int ms) {
                ULONGLONG end = GetTickCount64() + ms;
                while (!got && (LONGLONG)end - (LONGLONG)GetTickCount64() > 0) {
                    for (auto& in : ins) {
                        if (in->Read(r, 50) >= 2 && r[0] == 0x09 && (r[1] & 0x7F) <= 100) { got = true; break; }
                    }
                }
            };
            if (!ins.empty()) {
                Sleep(200);  // the W1 Service waits 200 ms after 8F before its next request
                // Read-only sweep of 86 over buttons 0, 1, 2, 4, 3 (the web driver's Ri()), then its 700 ms
                // keep-alive Bi() (86 for button 0, read back) while waiting for the status input report.
                bool sent = false;
                for (BYTE b : { (BYTE)0, (BYTE)1, (BYTE)2, (BYTE)4, (BYTE)3 }) {
                    if (readButton(b)) sent = true;
                }
                if (sent) {
                    listen(400);
                    for (int beat = 0; beat < 4 && !got; beat++) {
                        if (!readButton(0)) break;
                        listen(550);  // ~700 ms per beat including the 150 ms read
                    }
                }
            }
            if (got) {
                int pct = r[1] & 0x7F;
                o.charging = (r[1] & 0x80) != 0;
                o.connected = cable || pct > 0 || o.charging;  // 0 from the dongle: the mouse is off
                if (o.connected) o.percent = pct;
            }
        }
        ctx.Add(o);
        ctx.Claim(0x093A, pid);  // claimed even when asleep, so PollIncott never queries a W1
    }
}

void PollIncott(PollContext& ctx) {
    for (USHORT pid : { (USHORT)0x522C, (USHORT)0x622C }) {
        if (ctx.IsClaimed(0x093A, pid)) continue;
        auto colls = ctx.Find(0x093A, pid, [](const HidColl& c) { return c.page() == 0xFF05 && c.featLen() >= 9; });
        std::reverse(colls.begin(), colls.end());
        for (const HidColl* c : colls) {
            HidDev d;
            if (!d.OpenFeatureOnly(*c)) continue;
            if (!d.SetFeature({ 0x09, 0x89 })) continue;
            std::vector<BYTE> r;
            bool ok = false;
            for (int i = 0; i < 10 && !ok; i++) {
                Sleep(50);
                if (!d.GetFeature(0x09, r)) break;
                ok = r.size() >= 4 && r[0] == 0x09 && r[1] == 0x89 && (r[2] | r[3]) != 0;
            }
            if (!ok) continue;
            int pct = r[2] & 0x7F;
            if (pct > 100) continue;
            bool cable = pid == 0x622C;
            // Shared PID with the Wraith W1 and no per-device id: keep the existing single-instance
            // behavior (PollWraithW1 claims the PID first when the dongle is a W1).
            DeviceObservation o = MakeObservation(0x093A, pid, L"incott:" + Hex4(pid), L"");
            o.name = L"Incott mouse";  // the ids are shared by the G23 V2 and the G24
            o.kind = DeviceKind::Mouse;
            o.via = cable ? L"USB cable" : L"2.4 GHz receiver";
            o.charging = (r[2] & 0x80) != 0;
            o.connected = cable || pct > 0;  // 0 from the dongle: the mouse is off or out of range
            if (o.connected) o.percent = pct;
            if (!cable) o.graceSec = 1800;  // keep the last value if a sleeping mouse stops answering
            ctx.Add(o);
            ctx.Claim(0x093A, pid);
            break;
        }
    }
}

void PollDeluxM800(PollContext& ctx) {
    static BYTE s_deluxSeq = 0;
    for (USHORT pid : { (USHORT)0x5B2E, (USHORT)0x5B2F }) {
        if (ctx.IsClaimed(0x248A, pid)) continue;
        for (const HidColl* c : ctx.Find(0x248A, pid, [](const HidColl& c) {
                 return c.page() == 0xFF00 && c.usage() == 0x0001 && c.featLen() >= 33;
             })) {
            HidDev d;
            if (!d.OpenFeatureOnly(*c)) continue;
            bool receiver = pid == 0x5B2F;
            std::vector<BYTE> req(c->featLen(), 0);
            req[0] = 0x0C;
            req[1] = 0x01;
            req[2] = 0x20;
            req[4] = ++s_deluxSeq;
            if (!d.SetFeature(req)) continue;
            Sleep(20);
            std::vector<BYTE> r;
            if (!d.GetFeature(0x0C, r) || r.size() < 20) continue;
            if (r[0] != 0x0C || r[2] != 0x20) continue;

            if (receiver && r[6] == 0) {
                req[4] = ++s_deluxSeq;
                if (d.SetFeature(req)) {
                    Sleep(20);
                    std::vector<BYTE> r2;
                    if (d.GetFeature(0x0C, r2) && r2.size() >= 20 && r2[0] == 0x0C && r2[2] == 0x20) {
                        r = std::move(r2);
                    }
                }
            }

            int pct = r[18];
            if (pct > 100) continue;
            BYTE st = r[19];
            // The cable and receiver links of one mouse share the old "delux:m800" key and the
            // cable hides the receiver PID, so this stays single-instance.
            DeviceObservation o = MakeObservation(0x248A, pid, L"delux:m800", L"");
            o.name = L"Delux M800 Pro";
            o.kind = DeviceKind::Mouse;
            o.via = receiver ? L"2.4 GHz receiver" : L"USB cable";
            o.connected = (r[6] != 0 || pct > 0);
            if (st == 2) {
                o.percent = 100;
                o.charging = true;
            } else if (st == 1) {
                o.charging = true;
                if (o.connected && pct > 0) o.percent = Clamp100(pct);
            } else if (o.connected && pct > 0) {
                o.percent = Clamp100(pct);
            }
            if (!receiver && o.connected) {
                ctx.Claim(0x248A, 0x5B2F);
            }
            ctx.Add(o);
            ctx.Claim(0x248A, pid);
            break;
        }
    }
}

}  // namespace

// For `--dump`: the raw input reports each Xenta status collection sends during ~6 s (three frames at the
// usual 2 s cadence), so a model whose frames are not understood yet can be added from a user's output.
std::wstring DumpXentaFrames() {
    std::wstring out;
    for (const HidColl& c : EnumHid()) {
        if (c.vid != 0x1D57 || c.page() != 0x000A || c.inLen() < 5) continue;
        wchar_t head[64];
        swprintf(head, 64, L"\nXenta %04X:%04X status frames (6 s):\n", c.vid, c.pid);
        out += head;
        HidDev d;
        if (!d.OpenReadOnly(c)) {
            out += L"  cannot open (error " + std::to_wstring(GetLastError()) + L")\n";
            continue;
        }
        std::vector<BYTE> r;
        int frames = 0;
        ULONGLONG end = GetTickCount64() + 6000;
        while ((LONGLONG)end - (LONGLONG)GetTickCount64() > 0 && frames < 16) {
            if (d.Read(r, (int)std::max<LONGLONG>(1, (LONGLONG)end - (LONGLONG)GetTickCount64())) < 0) break;
            out += L" ";
            for (BYTE b : r) {
                wchar_t hx[4];
                swprintf(hx, 4, L" %02X", b);
                out += hx;
            }
            out += L"\n";
            frames++;
        }
        if (!frames) out += L"  none (mouse off, asleep or on Bluetooth?)\n";
    }
    return out;
}

void PollMiscMice(PollContext& ctx) {
    PollMotospeed(ctx);
    PollXenta(ctx);
    PollDeluxM800(ctx);
    PollAjazz(ctx);
    PollAjazzAjSeries(ctx);
    PollAjazzAj139(ctx);
    PollWraithW1(ctx);  // before PollIncott: same ids, different commands
    PollIncott(ctx);
}
