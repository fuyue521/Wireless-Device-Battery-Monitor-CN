// Drives the device reconciliation module with synthetic observations and a fake clock.
// No HID, Win32 or real clock is involved.
#include <cstdio>
#include <string>
#include <vector>

#include "../src/devices.h"
#include "../src/identity.h"
#include "../src/reconcile.h"

static int failures = 0;

static void Expect(bool ok, const char* what) {
    if (!ok) {
        failures++;
        printf("FAIL %s\n", what);
    }
}

static DeviceObservation Legacy(const std::wstring& key, const std::wstring& name, int percent) {
    DeviceObservation o;
    o.identity.legacyKey = key;
    o.name = name;
    o.kind = DeviceKind::Headset;
    o.via = L"2.4 GHz receiver";
    o.percent = percent;
    return o;
}

static DeviceObservation Structured(DeviceSource source, unsigned short vid, unsigned short pid,
                                    const std::wstring& container, const std::wstring& instance,
                                    const std::wstring& name, int percent, bool connected = true) {
    DeviceObservation o;
    o.identity.source = source;
    o.identity.vid = vid;
    o.identity.pid = pid;
    o.identity.container = container;
    o.identity.instance = instance;
    o.name = name;
    o.kind = DeviceKind::Mouse;
    o.via = L"2.4 GHz receiver";
    o.percent = percent;
    o.connected = connected;
    return o;
}

int main() {
    // One legacy driver result keeps its existing key and display fields.
    {
        Reconciler rec;
        auto result = rec.Reconcile({ Legacy(L"steelseries:225D", L"Nova Pro", 80) }, 1000);
        Expect(result.snapshots.size() == 1, "legacy observation produces one snapshot");
        if (result.snapshots.size() == 1) {
            const auto& s = result.snapshots[0];
            Expect(s.identity.key == L"steelseries:225D", "legacy key hint is kept as the stable key");
            Expect(s.status.key == L"steelseries:225D", "snapshot status carries the stable key");
            Expect(s.status.name == L"Nova Pro", "snapshot keeps the display name");
            Expect(s.status.via == L"2.4 GHz receiver", "snapshot keeps the connection text");
            Expect(s.status.kind == DeviceKind::Headset, "snapshot keeps the device kind");
            Expect(s.status.percent == 80, "snapshot keeps the current percentage");
            Expect(s.lastPercent == 80, "snapshot records the last known percentage");
        }
        Expect(result.changes.size() == 1 && result.changes[0].kind == ReconcileChangeKind::Added,
               "first sighting is reported as Added");
    }

    // Duplicate observations with the same legacy key collapse to one row, like the tray map;
    // the first occurrence keeps its place and the later observation wins.
    {
        Reconciler rec;
        auto result = rec.Reconcile({ Legacy(L"a:1", L"First", 10), Legacy(L"b:2", L"Other", 20),
                                      Legacy(L"a:1", L"Second", 55) },
                                    1000);
        Expect(result.snapshots.size() == 2, "duplicate legacy key collapses to one snapshot");
        if (result.snapshots.size() == 2) {
            Expect(result.snapshots[0].identity.key == L"a:1", "first-seen order is kept for the collapsed key");
            Expect(result.snapshots[0].status.name == L"Second", "the later duplicate supplies the row content");
            Expect(result.snapshots[0].status.percent == 55, "the later duplicate supplies the percentage");
            Expect(result.snapshots[1].identity.key == L"b:2", "other keys keep their order");
        }
        auto offline = Legacy(L"a:1", L"Late", -1);
        offline.connected = false;
        Reconciler late;
        auto lateResult = late.Reconcile({ Legacy(L"a:1", L"Early", 90), offline }, 1000);
        Expect(lateResult.snapshots.size() == 1 && lateResult.snapshots[0].status.name == L"Late" &&
                   !lateResult.snapshots[0].status.connected,
               "duplicate legacy keys follow the tray's last-wins behavior even across connection states");
    }

    // Structured identities are deterministic, readable and instance-level; a repeat round keeps
    // the same keys and does not look like a fresh arrival.
    {
        const auto a = Structured(DeviceSource::Builtin, 0x046D, 0xC547, L"container-1", L"A", L"Mouse A", 80);
        const auto b = Structured(DeviceSource::Builtin, 0x046D, 0xC547, L"container-1", L"B", L"Mouse B", 40);
        Reconciler rec;
        auto first = rec.Reconcile({ a, b }, 1000);
        Expect(first.snapshots.size() == 2, "two instances of one model stay separate");
        if (first.snapshots.size() == 2) {
            Expect(first.snapshots[0].identity.key != first.snapshots[1].identity.key,
                   "instances get different deterministic keys");
            Expect(first.snapshots[0].identity.key.rfind(L"builtin:046D:C547:", 0) == 0,
                   "structured key starts with source:VID:PID");
            Expect(first.snapshots[0].identity.key.find(L":A") != std::wstring::npos,
                   "structured key carries the instance suffix");
            Expect(first.snapshots[0].lastPercent == 80 && first.snapshots[1].lastPercent == 40,
                   "each instance keeps its own percentage");
        }
        auto second = rec.Reconcile({ a, b }, 61000);
        Expect(second.snapshots.size() == 2, "repeat round keeps both instances");
        if (second.snapshots.size() == 2 && first.snapshots.size() == 2) {
            Expect(second.snapshots[0].identity.key == first.snapshots[0].identity.key &&
                       second.snapshots[1].identity.key == first.snapshots[1].identity.key,
                   "keys stay stable across polls");
        }
        bool added = false, updated = false;
        for (const auto& c : second.changes) {
            added |= c.kind == ReconcileChangeKind::Added;
            updated |= c.kind == ReconcileChangeKind::Updated;
        }
        Expect(!added && !updated, "an unchanged repeat round reports no changes");

        Reconciler single;
        auto one = single.Reconcile({ Structured(DeviceSource::Builtin, 0x046D, 0xC547, L"", L"", L"Mouse", 70),
                                      Structured(DeviceSource::Builtin, 0x046D, 0xC547, L"", L"", L"Mouse", 60) },
                                    1000);
        Expect(one.snapshots.size() == 1 && one.snapshots[0].identity.key == L"builtin:046D:C547",
               "without instance hints the protocol keeps its single-instance identity");

        Reconciler noHint;
        auto names = noHint.Reconcile({ Structured(DeviceSource::Builtin, 0x046D, 0xC547, L"", L"", L"Mouse A", 70),
                                        Structured(DeviceSource::Builtin, 0x046D, 0xC547, L"", L"", L"Mouse B", 60) },
                                      1000);
        Expect(names.snapshots.size() == 1 && names.snapshots[0].identity.key == L"builtin:046D:C547",
               "one structured identity without instance hints never produces duplicate keys");
    }

    // Two sources reporting the same link merge into one row: an online observation wins over a
    // disconnected one, then the built-in driver wins over HeadsetControl/Bluetooth/generic HID.
    {
        const auto hsc = Structured(DeviceSource::HeadsetControl, 0x1038, 0x225D, L"container-9", L"",
                                    L"Nova Pro", 50);
        const auto builtin = Structured(DeviceSource::Builtin, 0x1038, 0x225D, L"container-9", L"",
                                        L"Nova Pro", 80);
        Reconciler rec;
        auto result = rec.Reconcile({ hsc, builtin }, 1000);
        Expect(result.snapshots.size() == 1, "same connection from two sources merges to one row");
        if (result.snapshots.size() == 1) {
            Expect(result.snapshots[0].identity.source == DeviceSource::Builtin,
                   "built-in driver wins over HeadsetControl");
            Expect(result.snapshots[0].identity.key.rfind(L"builtin:", 0) == 0,
                   "merged row carries the winner's identity");
            Expect(result.snapshots[0].status.percent == 80, "merged row uses the winner's reading");
        }
        Reconciler reverse;
        auto reversed = reverse.Reconcile({ builtin, hsc }, 1000);
        Expect(reversed.snapshots.size() == 1 &&
                   reversed.snapshots[0].identity.source == DeviceSource::Builtin,
               "source priority does not depend on observation order");

        const auto offlineBuiltin = Structured(DeviceSource::Builtin, 0x1038, 0x225D, L"container-9", L"",
                                               L"Nova Pro", -1, false);
        const auto onlineBt = Structured(DeviceSource::Bluetooth, 0x1038, 0x225D, L"container-9", L"",
                                         L"Nova Pro", 60);
        Reconciler online;
        auto r = online.Reconcile({ offlineBuiltin, onlineBt }, 1000);
        Expect(r.snapshots.size() == 1 && r.snapshots[0].identity.source == DeviceSource::Bluetooth,
               "an online observation beats an offline observation regardless of source priority");
    }

    // Two live links of one physical device stay visible; same name with different containers
    // stays separate; an offline link is dropped when another link of the same device is online.
    {
        const auto bt = Structured(DeviceSource::Bluetooth, 0x046D, 0x0001, L"container-1", L"bt", L"Lift", 80);
        const auto dongle = Structured(DeviceSource::Builtin, 0x046D, 0x0001, L"container-1", L"dongle",
                                       L"Lift", 70);
        Reconciler links;
        auto r = links.Reconcile({ bt, dongle }, 1000);
        Expect(r.snapshots.size() == 2, "two live links of one physical device both stay visible");
        if (r.snapshots.size() == 2)
            Expect(r.snapshots[0].identity.key != r.snapshots[1].identity.key,
                   "the two links have distinct instance-level keys");

        const auto twinA = Structured(DeviceSource::Bluetooth, 0x046D, 0x0001, L"container-a", L"", L"Lift", 80);
        const auto twinB = Structured(DeviceSource::Bluetooth, 0x046D, 0x0001, L"container-b", L"", L"Lift", 60);
        Reconciler twins;
        auto t = twins.Reconcile({ twinA, twinB }, 1000);
        Expect(t.snapshots.size() == 2, "similar names in different containers stay separate");

        const auto offline = Structured(DeviceSource::HeadsetControl, 0x046D, 0x0001, L"container-1", L"dongle",
                                        L"Lift", -1, false);
        const auto online = Structured(DeviceSource::Bluetooth, 0x046D, 0x0001, L"container-1", L"bt", L"Lift", 80);
        Reconciler residual;
        auto stale = residual.Reconcile({ offline, online }, 1000);
        Expect(stale.snapshots.size() == 1 && stale.snapshots[0].identity.source == DeviceSource::Bluetooth,
               "offline residual is dropped when another link of the same physical device is online");
        Reconciler residualReverse;
        auto staleReverse = residualReverse.Reconcile({ online, offline }, 1000);
        Expect(staleReverse.snapshots.size() == 1 &&
                   staleReverse.snapshots[0].identity.source == DeviceSource::Bluetooth,
               "offline residual removal does not depend on observation order");
    }

    // An offline structured observation that has never produced a reading must not create a ghost
    // row. Legacy output keeps its row so `--list` stays compatible with the existing drivers.
    {
        Reconciler ghost;
        auto g = ghost.Reconcile({ Structured(DeviceSource::HeadsetControl, 0x1038, 0x225D, L"c", L"",
                                              L"Off headset", -1, false) },
                                 1000);
        Expect(g.snapshots.empty() && g.changes.empty(), "offline observation without a reading creates no ghost row");

        auto legacyOffline = Legacy(L"barracuda:053A", L"Razer Barracuda Pro", -1);
        legacyOffline.connected = false;
        legacyOffline.graceSec = 0;
        Reconciler legacy;
        auto l = legacy.Reconcile({ legacyOffline }, 1000);
        Expect(l.snapshots.size() == 1 && !l.snapshots[0].status.connected,
               "legacy offline row is still listed for compatibility");
    }

    // Sleep keeps the last known percentage; the next live reading clears sleep and updates it.
    {
        auto live = Legacy(L"mouse:1", L"Mouse", 80);
        auto sleep = live;
        sleep.percent = -1;
        sleep.asleep = true;
        auto recover = live;
        recover.percent = 60;
        Reconciler rec;
        rec.Reconcile({ live }, 1000);
        auto r = rec.Reconcile({ sleep }, 2000);
        Expect(r.snapshots.size() == 1, "sleeping device keeps its row");
        if (r.snapshots.size() == 1) {
            const auto& s = r.snapshots[0];
            Expect(s.status.asleep && s.status.connected, "sleeping device is still connected and marked asleep");
            Expect(s.status.percent == -1, "sleeping observation has no current percentage");
            Expect(s.lastPercent == 80, "sleeping device retains the last known percentage");
        }
        auto back = rec.Reconcile({ recover }, 3000);
        Expect(back.snapshots.size() == 1 && !back.snapshots[0].status.asleep &&
                   back.snapshots[0].status.percent == 60 && back.snapshots[0].lastPercent == 60,
               "a live reading clears sleep and becomes the current and last percentage");
    }

    // Grace: the row stays dimmed with the last value until the device's grace window ends;
    // after that the second missing round removes it. With no grace, two missing rounds remove it.
    {
        auto live = Legacy(L"kbd:1", L"Keyboard", 80);
        live.graceSec = 10;
        Reconciler rec;
        rec.Reconcile({ live }, 1000);
        auto inGrace = rec.Reconcile({}, 6000);
        Expect(inGrace.snapshots.size() == 1, "device within grace keeps its row");
        if (inGrace.snapshots.size() == 1) {
            const auto& s = inGrace.snapshots[0];
            Expect(s.grace && s.status.asleep && s.status.connected, "grace state marks the row asleep and connected");
            Expect(s.status.percent == -1 && s.lastPercent == 80, "grace keeps the last known percentage");
            Expect(s.miss == 1, "first missing round increments the miss count");
        }
        auto gone = rec.Reconcile({}, 11000);
        Expect(gone.snapshots.empty(), "device is removed after its grace window and two misses");
        bool removed = false;
        for (const auto& c : gone.changes) removed |= c.kind == ReconcileChangeKind::Removed;
        Expect(removed, "removal is reported in the change set");

        auto plain = Legacy(L"mouse:2", L"Mouse", 70);
        plain.graceSec = 0;
        Reconciler noGrace;
        noGrace.Reconcile({ plain }, 1000);
        auto oneMiss = noGrace.Reconcile({}, 2000);
        Expect(oneMiss.snapshots.size() == 1 && oneMiss.snapshots[0].miss == 1,
               "one missing round does not remove the device");
        auto twoMisses = noGrace.Reconcile({}, 3000);
        Expect(twoMisses.snapshots.empty(), "two consecutive missing rounds remove it without grace");
    }

    // A pass that loses several devices at once is suspect: it increments misses but suppresses
    // removal until a trusted pass confirms the absence.
    {
        std::vector<DeviceObservation> five;
        for (int i = 0; i < 5; i++) five.push_back(Legacy(L"dev:" + std::to_wstring(i), L"Device", 50 + i));
        Reconciler rec;
        rec.Reconcile(five, 1000);
        auto dropTwo = rec.Reconcile({ five[0], five[1], five[2] }, 2000);
        Expect(dropTwo.suspectRound, "losing more than one device at once is a suspect round");
        Expect(dropTwo.snapshots.size() == 5, "no device is removed on the first suspect round");
        auto dropMore = rec.Reconcile({ five[0] }, 3000);
        Expect(dropMore.suspectRound, "a short round after a short round is also suspect");
        Expect(dropMore.snapshots.size() == 5, "suspect round suppresses removal even after two misses");
        auto trusted = rec.Reconcile({}, 4000);
        Expect(!trusted.suspectRound, "an empty round after one device is not suspect");
        Expect(trusted.snapshots.size() == 1 && trusted.snapshots[0].identity.key == L"dev:0",
               "the trusted pass removes devices that reached two misses");
    }

    // One-shot reconciliation is the `--list` path: it keeps every display field, preserves
    // order and compatibility keys, and collapses duplicate observations with the same key.
    {
        DeviceObservation legacy;
        legacy.identity.source = DeviceSource::Builtin;
        legacy.identity.vid = 0x1234;
        legacy.identity.pid = 0x5678;
        legacy.identity.legacyKey = L"vendor:0001";
        legacy.name = L"Legacy Device";
        legacy.via = L"USB cable";
        legacy.kind = DeviceKind::Keyboard;
        legacy.percent = 42;
        legacy.detail = L"L 40%, R 44%";
        legacy.levelText = L"Medium";
        legacy.charging = true;
        legacy.asleep = true;
        legacy.connected = true;
        legacy.millivolts = 3900;
        legacy.graceSec = 600;
        Expect(IdentityMatchesKey(MakeIdentity(legacy.identity), L"vendor:0001"),
               "legacy key becomes an opaque compatibility hint");

        auto second = legacy;
        second.identity.legacyKey = L"vendor:0002";
        second.identity.pid = 0x5679;
        second.name = L"Other Device";
        auto dup = legacy;
        dup.percent = 55;
        auto result = ReconcileOnce({ legacy, second, dup }, 1000);
        Expect(result.snapshots.size() == 2, "`--list` path collapses duplicate legacy keys");
        if (result.snapshots.size() == 2) {
            Expect(result.snapshots[0].identity.key == L"vendor:0001", "`--list` keeps the first row's key and place");
            Expect(result.snapshots[1].identity.key == L"vendor:0002", "`--list` preserves existing row order");
            Expect(result.snapshots[0].status.name == L"Legacy Device" &&
                       result.snapshots[0].status.percent == 55,
                   "later duplicate wins the collapsed row, as in the tray");
        }
    }

    // Cross-source rules: HeadsetControl and built-in drivers reporting one HID device merge,
    // a legacy built-in driver outranks HeadsetControl/Bluetooth/generic HID, and Bluetooth keeps
    // its own live link next to another live link.
    {
        auto hsc = Structured(DeviceSource::HeadsetControl, 0x1038, 0x225D, L"", L"", L"Nova Pro Wireless", 50);
        hsc.identity.legacyKey = L"hsc:1038:225D";
        auto vendor = Legacy(L"steelseries:225D", L"Nova Pro Wireless", 80);
        vendor.identity.vid = 0x1038;
        vendor.identity.pid = 0x225D;
        Reconciler sameLink;
        auto r = sameLink.Reconcile({ hsc, vendor }, 1000);
        Expect(r.snapshots.size() == 1, "legacy built-in driver and HeadsetControl merge to one row");
        if (r.snapshots.size() == 1) {
            Expect(r.snapshots[0].identity.key == L"steelseries:225D",
                   "the built-in driver keeps the merged row identity");
            Expect(r.snapshots[0].status.percent == 80,
                   "a legacy built-in driver outranks HeadsetControl");
        }

        auto legacyOff = Legacy(L"steelseries:225D", L"Nova Pro Wireless", -1);
        legacyOff.identity.vid = 0x1038;
        legacyOff.identity.pid = 0x225D;
        legacyOff.connected = false;
        auto bt = Structured(DeviceSource::Bluetooth, 0x1038, 0x225D, L"container-bt", L"", L"Nova Pro Wireless", 60);
        bt.identity.legacyKey = L"bt:container-bt";
        Reconciler residual;
        auto stale = residual.Reconcile({ legacyOff, bt }, 1000);
        Expect(stale.snapshots.size() == 1 && stale.snapshots[0].identity.source == DeviceSource::Bluetooth,
               "a legacy offline residual is removed when the same headset is online over Bluetooth");

        auto legacyLive = Legacy(L"steelseries:225D", L"Nova Pro Wireless", 80);
        legacyLive.identity.vid = 0x1038;
        legacyLive.identity.pid = 0x225D;
        Reconciler liveLinks;
        auto both = liveLinks.Reconcile({ legacyLive, bt }, 1000);
        Expect(both.snapshots.size() == 2,
               "a legacy live link and a live Bluetooth link both stay visible");

        auto generic = Structured(DeviceSource::GenericHid, 0x1234, 0x5678, L"container-g", L"", L"Generic Headset", 70);
        generic.identity.legacyKey = L"hid:1234:5678";
        auto btSame = Structured(DeviceSource::Bluetooth, 0x1234, 0x5678, L"container-g", L"", L"Generic Headset", 65);
        btSame.identity.legacyKey = L"bt:container-g";
        Reconciler genericBt;
        auto g = genericBt.Reconcile({ generic, btSame }, 1000);
        Expect(g.snapshots.size() == 1 && g.snapshots[0].identity.source == DeviceSource::Bluetooth,
               "Bluetooth and generic HID on one container merge with Bluetooth winning");

        auto vendorSameLink = Structured(DeviceSource::Builtin, 0x1234, 0x5678, L"container-g", L"", L"Generic Headset", 80);
        Reconciler suppressed;
        auto s = suppressed.Reconcile({ btSame, vendorSameLink }, 1000);
        Expect(s.snapshots.size() == 1 && s.snapshots[0].identity.source == DeviceSource::Builtin,
               "a built-in driver suppresses the Bluetooth row on the same container");

        auto vendorGeneric = Legacy(L"vendor:generic", L"Generic Headset", 80);
        vendorGeneric.identity.vid = 0x1234;
        vendorGeneric.identity.pid = 0x5678;
        Reconciler covered;
        auto v = covered.Reconcile({ vendorGeneric, generic }, 1000);
        Expect(v.snapshots.size() == 1 && v.snapshots[0].identity.key == L"vendor:generic",
               "a built-in driver covers the generic HID row for the same device");

        auto namedHsc = Structured(DeviceSource::HeadsetControl, 0x3837, 0x1234, L"", L"", L"MCHOSE V9 PRO", 50);
        auto namedBt = Structured(DeviceSource::Bluetooth, 0x3837, 0x1234, L"container-bt", L"",
                                  L"MCHOSE V9 Pro Wireless", 70);
        Reconciler liveLinksNamed;
        auto twoLive = liveLinksNamed.Reconcile({ namedHsc, namedBt }, 1000);
        Expect(twoLive.snapshots.size() == 2,
               "two live links with a product-name qualifier both stay visible");

        auto offlineHsc = namedHsc;
        offlineHsc.connected = false;
        offlineHsc.percent = -1;
        Reconciler staleNamed;
        staleNamed.Reconcile({ namedHsc }, 1000);
        auto staleOne = staleNamed.Reconcile({ offlineHsc, namedBt }, 2000);
        Expect(staleOne.snapshots.size() == 1 && staleOne.snapshots[0].identity.source == DeviceSource::Bluetooth,
               "stale HeadsetControl residual is removed when Bluetooth reports the same headset online");
    }

    // Persistent identity: a stable instance suffix separates two devices of one model, while a
    // single-instance device keeps its existing key. The old per-model key stays a settings alias.
    {
        auto a = Structured(DeviceSource::Builtin, 0x1234, 0x5678, L"", L"instance-a", L"Mouse", 50);
        a.identity.legacyKey = L"vendor:mouse";
        auto b = Structured(DeviceSource::Builtin, 0x1234, 0x5678, L"", L"instance-b", L"Mouse", 60);
        b.identity.legacyKey = L"vendor:mouse";
        Reconciler rec;
        auto r = rec.Reconcile({ a, b }, 1000);
        Expect(r.snapshots.size() == 2, "two instances with one legacy hint stay two devices");
        if (r.snapshots.size() == 2) {
            Expect(r.snapshots[0].identity.key != r.snapshots[1].identity.key,
                   "instances get distinct persistent keys");
            Expect(r.snapshots[0].identity.key.rfind(L"vendor:mouse:", 0) == 0 &&
                       r.snapshots[1].identity.key.rfind(L"vendor:mouse:", 0) == 0,
                   "instance keys keep the old key as a readable prefix");
            Expect(r.snapshots[0].identity.legacyKey == L"vendor:mouse" &&
                       r.snapshots[1].identity.legacyKey == L"vendor:mouse",
                   "the old model key is carried as an alias");
            Expect(IdentityMatchesKey(r.snapshots[0].identity, L"vendor:mouse") &&
                       IdentityMatchesKey(r.snapshots[1].identity, L"vendor:mouse"),
                   "old per-model settings key matches every instance");
            Expect(IdentityMatchesKey(r.snapshots[0].identity, r.snapshots[0].identity.key) &&
                       !IdentityMatchesKey(r.snapshots[0].identity, r.snapshots[1].identity.key),
                   "a new per-instance key matches only its own device");
        }

        auto single = Structured(DeviceSource::Builtin, 0x1234, 0x5678, L"", L"", L"Mouse", 50);
        single.identity.legacyKey = L"vendor:single";
        auto one = ReconcileOnce({ single }, 1000);
        Expect(one.snapshots.size() == 1 && one.snapshots[0].identity.key == L"vendor:single",
               "a single-instance device keeps its existing serialized key");
        Expect(one.snapshots.size() == 1 && IdentityMatchesKey(one.snapshots[0].identity, L"vendor:single"),
               "single-instance old settings key still matches");
    }

    // New headset drivers report "fully charged" separately from charging; the snapshot keeps it.
    {
        auto full = Structured(DeviceSource::Builtin, 0x3837, 0x600A, L"", L"", L"MCHOSE V9 Turbo+", 100);
        full.kind = DeviceKind::Headset;
        full.full = true;
        auto result = ReconcileOnce({ full }, 1000);
        Expect(result.snapshots.size() == 1 && result.snapshots[0].status.full,
               "fully charged state survives reconciliation");
        Expect(result.snapshots.size() == 1 && !result.snapshots[0].status.charging,
               "a full battery is not also reported as charging");
    }

    // Newly ported drivers keep their model keys as stable persisted identities and settings aliases.
    {
        struct KeyCase {
            const wchar_t* key;
            unsigned short vid;
            unsigned short pid;
        };
        const KeyCase cases[] = {
            { L"akko:38ee:000c", 0x38EE, 0x000C },
            { L"akko:38ee:000f", 0x38EE, 0x000F },
            { L"ajazz-ak992:320F:50C3", 0x320F, 0x50C3 },
            { L"aj200p:ED0A", 0x363C, 0xED0A },
            { L"aula-hub:fefc", 0x0C45, 0xFEFC },
            { L"aula-f99max:05AC:024F", 0x05AC, 0x024F },
            { L"vgn:1A22", 0x391D, 0x1A22 },
            { L"aula:a7pro", 0x38A6, 0x0001 },
            { L"aula_mouse:320F:22A0", 0x320F, 0x22A0 },
            { L"mchose-a5:F013", 0x2023, 0xF013 },
            { L"mchose:v9pro1", 0x291D, 0x385D },
            { L"mchose:600A", 0x3837, 0x600A },
            { L"xiberia:k03s:c001", 0x36F9, 0xC001 },
            { L"crociris:x7", 0x36F9, 0xAA20 },
            { L"hecate:g5max", 0x35BB, 0xA00B },
            { L"mojhon:122c", 0xE2B7, 0x122C },
            { L"dexp:0027", 0x32C2, 0x0027 },
            { L"raigor:1EA7:0066", 0x1EA7, 0x0066 },
            { L"darkrim:SHADOW", 0x3654, 0x6901 },
            { L"solakaka:sm809pro", 0x04F3, 0x026F },
            { L"scyrox:0006", 0x395A, 0x0006 },
            { L"thunderobot:ml903:nearlink", 0x369B, 0x0024 },
            { L"pressplay:icarus-v2", 0x7768, 0x6434 },
            { L"ajazz:aj159nlp-nearlink", 0x7768, 0x6425 },
        };
        for (const KeyCase& c : cases) {
            auto o = Legacy(c.key, L"Device", 50);
            o.identity.source = DeviceSource::Builtin;
            o.identity.vid = c.vid;
            o.identity.pid = c.pid;
            auto one = ReconcileOnce({ o }, 1000);
            Expect(one.snapshots.size() == 1 && one.snapshots[0].identity.key == c.key,
                   "new driver model key stays the serialized identity");
            Expect(one.snapshots.size() == 1 && IdentityMatchesKey(one.snapshots[0].identity, c.key),
                   "new driver model key matches persisted settings");
            auto two = ReconcileOnce({ o }, 2000);
            Expect(two.snapshots.size() == 1 && one.snapshots.size() == 1 &&
                       two.snapshots[0].identity.key == one.snapshots[0].identity.key,
                   "new driver identity is stable across polls");
        }
        auto instance = Legacy(L"mchose-glw:300D", L"MCHOSE Mix 87-III", 83);
        instance.identity.source = DeviceSource::Builtin;
        instance.identity.vid = 0x3837;
        instance.identity.pid = 0x300D;
        instance.identity.instance = L"receiver-a";
        auto withInstance = ReconcileOnce({ instance }, 1000);
        Expect(withInstance.snapshots.size() == 1 &&
                   withInstance.snapshots[0].identity.key == L"mchose-glw:300D:receiver-a",
               "instance-specific MCHOSE keyboard keeps its persistent suffix");
        Expect(withInstance.snapshots.size() == 1 &&
                   IdentityMatchesKey(withInstance.snapshots[0].identity, L"mchose-glw:300D"),
               "the model-level MCHOSE keyboard key still matches the instance setting");
    }

    if (failures) {
        printf("reconcile_test: %d failure(s)\n", failures);
        return 1;
    }
    printf("reconcile_test: all checks passed\n");
    return 0;
}
