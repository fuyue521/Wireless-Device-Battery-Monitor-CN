#pragma once
// Each driver looks at the enumerated HID collections, talks to the devices it recognises and
// appends structured observations. Model-level claims only stop drivers further down the chain
// from probing the same vendor/product id again; they are not device identity or final dedupe.
#include <set>
#include <utility>
#include <vector>

#include "../devices.h"
#include "../hid.h"
#include "../reconcile.h"

struct PollContext
{
    std::vector<HidColl> colls;
    std::set<std::pair<USHORT, USHORT>> claimed;
    // Instance-level output and claims.
    std::vector<DeviceObservation> observations;
    std::set<std::wstring> claimedInstances;

    // Probe-avoidance only: a claimed model is not probed by later drivers.
    bool IsClaimed(USHORT vid, USHORT pid) const { return claimed.count({vid, pid}) != 0; }
    void Claim(USHORT vid, USHORT pid) { claimed.insert({vid, pid}); }
    bool IsInstanceClaimed(const std::wstring &instance) const
    {
        return claimedInstances.count(instance) != 0;
    }
    void ClaimInstance(const std::wstring &instance)
    {
        if (!instance.empty()) claimedInstances.insert(instance);
    }
    bool IsInstanceClaimed(const HidColl &c) const { return IsInstanceClaimed(c.path); }
    void ClaimInstance(const HidColl &c) { ClaimInstance(c.path); }
    void Add(const DeviceObservation &o) { observations.push_back(o); }
    void Add(const DeviceObservation &o, const std::wstring &instance)
    {
        observations.push_back(o);
        ClaimInstance(instance);
    }
    // Distinct (vid, pid) pairs for a vendor that have not been probed yet.
    std::vector<std::pair<USHORT, USHORT>> Products(USHORT vid) const
    {
        std::set<std::pair<USHORT, USHORT>> s;
        for (const auto &c : colls)
            if (c.vid == vid && !IsClaimed(c.vid, c.pid))
                s.insert({c.vid, c.pid});
        return {s.begin(), s.end()};
    }
    // Collections of one product, optionally filtered.
    template <class Pred>
    std::vector<const HidColl *> Find(USHORT vid, USHORT pid, Pred pred) const
    {
        std::vector<const HidColl *> r;
        for (const auto &c : colls)
            if (c.vid == vid && c.pid == pid && pred(c))
                r.push_back(&c);
        return r;
    }
};

// G-Wolves model names (shared by the Glorious- and Kysona-protocol drivers).
const wchar_t *GWolvesModelName(USHORT pid);
bool GWolvesIsCable(USHORT pid);

// Vendor drivers (run in this order).
void PollGlorious(PollContext& ctx);  // also Hitscan
void PollAkko(PollContext& ctx);      // Akko V9 Dash Pro / Dash V9 Ultra 2.4 GHz receivers
void PollAjazzAk992(PollContext& ctx);  // AJAZZ AK992 on the Telink 2.4 GHz receiver
void PollAjazzAj200p(PollContext& ctx);  // AJAZZ AJ200 / AJ200P 2.4 GHz receivers (VID 363C)
void PollAula(PollContext& ctx);      // AULA F75 / F87 Pro / F99 / HERO 68 Air keyboards (before Kysona)
void PollIlovbee(PollContext& ctx);  // iLovBee B98 keyboard on the 258A:01BB 2.4 GHz receiver
void PollSinowealthReceiver(PollContext& ctx);  // Sinowealth 258A:002F receiver, read-only feature reports
void PollAulaHeadset(PollContext& ctx);  // AULA A7Pro 2.4 GHz headset
void PollAulaMouse(PollContext& ctx);    // AULA X9 Ultra mouse on the shared 320F:22A0 receiver
void PollPmoWave75(PollContext& ctx);  // PMOKEY WAVE 75 (WOBKEY) on the 36B0:3002 2.4 GHz receiver
void PollDareu(PollContext& ctx);     // DAREU EM901X receiver / cable (split feature/input collections)
void PollDareu0037(PollContext& ctx); // DAREU 260D:0037 2.4 GHz receiver, newer TG protocol (dr.dareu.com)
void PollDarmoshark(PollContext& ctx); // Darmoshark M3 over its 2.4 GHz receiver
void PollAtkSerial(PollContext& ctx); // ATK N9 Pro / N9 Ultra headsets (virtual COM port)
void PollKeychron(PollContext& ctx);  // Keychron mice, Nape Pro trackball (Link-KM receiver)
void PollMchoseGlw(PollContext& ctx); // MCHOSE keyboards on the 3837:3033 receiver (GLW 55/AA protocol)
void PollCherry(PollContext& ctx);    // CHERRY MX 3.0S Wireless on its 2.4 GHz dongle (046A:00EA) or USB cable (046A:00E3)
void PollArbiter(PollContext& ctx);   // Arbiter Studio Akitsu mice on 373E (before Lamzu, same vendor id)
void PollLamzu(PollContext& ctx);     // LAMZU mice on vendor ids 373E / 37B0
void PollEndgame(PollContext& ctx);   // Endgame Gear 4K mice (OP1w 4k, XM2w 4k) on the 4K dongle
void PollEndgameWe(PollContext& ctx);     // Endgame Gear XM2we on its original receiver (3367:1961)
void PollAtkKeyboard(PollContext& ctx);   // ATK V75X (320F:5088 receiver, 5055 cable), PD87M 2.4G / VGN V98pro V2 (320F:5088)
void PollBarracudaPro(PollContext& ctx);  // Razer Barracuda Pro (1532:053A), before the generic Razer driver
void PollSteelSeriesElite(PollContext& ctx);  // SteelSeries Arctis Nova Elite base station (1038:2244)
void PollAudeze(PollContext& ctx);        // Audeze Maxwell (VID 3329) dongle or cable
void PollNzxt(PollContext& ctx);          // NZXT Lift Elite Wireless (1E71:2101 / 2129)
void PollPlantronics(PollContext& ctx);   // Poly / Plantronics headsets behind the BT600 adapter (047F)
void PollVaxee(PollContext& ctx);     // VAXEE 4K receiver / NP-01S V2 cable, read-only battery commands
void PollWlmouse(PollContext& ctx);   // WLMouse Beast X family (VID 36A7)
void PollFinalmouse(PollContext& ctx);  // Finalmouse UltralightX / Starlight X dongles (VID 361D), read-only GETs
void PollNinjutso(PollContext& ctx);  // Sora V2 (1915:AE1C 1K receiver, AE11 cable) and Ten / Ten Air (093A:EB01 / 093A:E020)
void PollSprime(PollContext& ctx);    // Sprime PM1 (1915:AC1C / AD8C receivers, AC11-AC13 cable)
void PollVgnV98Pro(PollContext& ctx); // VGN V98Pro V4 keyboard (391D:2A03/2A04 receiver, 200B/200C cable)
void PollVgn(PollContext& ctx);        // VGN OMNISOUND (ZHOUTING) headset on its 372E:10BB 2.4 GHz receiver
void PollRongyuan(PollContext& ctx);  // Rongyuan receivers (Attack Shark, Ajazz keyboards, ...)
void PollSonyInzone(PollContext& ctx);  // Sony INZONE H9 II / H5 / Buds
void PollSonix(PollContext& ctx);     // SONiX keyboards on their 2.4 GHz dongle (AJAZZ AK820 MAX, AK980 V2, AULA F108 Pro)
void PollSonixFefc(PollContext& ctx);  // SONiX FEFC 0C45:FEFC keyboard receiver
void PollAulaF99Max(PollContext& ctx);  // AULA F99 MAX on the shared 05AC:024F dongle
void PollVgnTurbo(PollContext& ctx);   // VGN Dragonfly Turbo mice (391D receivers)
void PollSemico(PollContext& ctx);    // Semico 1A2C keyboards (Attack Shark X98, AJAZZ AK820 Max Plus) on 8FFF / A034 / A036
void PollFractal(PollContext& ctx);   // Fractal Design Scape headset (dongle or cable)
void PollJabra(PollContext& ctx);     // Jabra headsets behind a Link 380 / 390 dongle
void PollJbl(PollContext& ctx);       // JBL Quantum wireless headsets (HIDV1 and HIDV3)
void PollRog(PollContext& ctx);       // ASUS ROG keyboards, mice and the Pelta headset
void PollZowie(PollContext& ctx);     // BenQ ZOWIE EC-CW / DW / U2 mice
void PollRoyalKludge(PollContext& ctx);  // Royal Kludge MG6 Pro (VID 2E3C, QiWang protocol)
void PollMchoseG3(PollContext& ctx);  // MCHOSE G3 V2 wireless mouse (VID 3837)
void PollMchoseA5(PollContext& ctx);  // MCHOSE first-generation A5 mice (VID 2023)
void PollMsi(PollContext& ctx);       // MSI wireless mice: VERSA 300 ELITE, CLUTCH GM31 / GM41
void PollMchoseModern(PollContext& ctx);  // MCHOSE K7 V2 Ultra+ and other new-family mice (VID 3837 receiver)
void PollMchoseHeadset(PollContext& ctx);  // MCHOSE V9 Pro 2 headset (3837:6011, M HUB "MC" protocol)
void PollMchoseV9Pro(PollContext& ctx);  // MCHOSE first-generation V9 Pro headset dongle (291D:385D)
void PollMchoseV9Turbo(PollContext& ctx);  // MCHOSE V9 Turbo family headset dongles (3837)
void PollXiberia(PollContext& ctx);  // XIBERIA K03S Wireless 7.1 receiver (36F9:C001)
void PollCrociris(PollContext& ctx);  // CROCIRIS X7 series on the 36F9:AA20 8K receiver
void PollHecateG5(PollContext& ctx);  // HECATE G5 Max headset (35BB:A00B / A211)
void PollMojhon(PollContext& ctx);    // MOJHON gamepads (E2B7:122C)
void PollDexp(PollContext& ctx);      // DEXP GS Flare mouse (32C2:0027)
void PollRaigor(PollContext& ctx);     // Fantech Raigor / 2.4G Mouse dongles (1EA7 / 32C2)
void PollDarkrim(PollContext& ctx);    // DARKRIM SHADOW receiver (3654:6901)
void PollSolakaka(PollContext& ctx);   // Solakaka SM809 Pro wireless mouse (04F3:026E/026F)
void PollScyrox(PollContext& ctx);     // Scyrox V12M on 395A:0006
void PollMl903Nearlink(PollContext& ctx);  // Thunderobot ML903 NearLink (369B:0024/0114/0134)
void PollPressPlayIcarus(PollContext& ctx);  // Press Play ICARUS V2 / AJAZZ AJ159NL P NearLink
void PollRapoo(PollContext& ctx);     // Rapoo VT gaming mice incl. VT1 Pro Max (passive battery reports)
void PollAreson(PollContext& ctx);    // Areson 25A7 receivers (Redragon M913 / M915)
void PollRedragonEvision(PollContext& ctx);  // Redragon Evision receiver 320F:226F, FF1C:0092
void PollMchose(PollContext& ctx);    // MCHOSE mice (L7 / M7 / A7 / K7 families, VID 5253)
void PollMachenike(PollContext& ctx); // Machenike L7 Arctic / L7 Mix, receiver 248A:FF4C and cable FF4E
void PollNiceboy(PollContext& ctx);   // Niceboy MW400 on its 248A:FA02 receiver (before the other 248A pollers)
void PollMiscMice(PollContext& ctx);  // Motospeed X6, Delux M900 Pro / M800 Pro, Ajazz AJ179 and AJ159/AJ-series
void PollRazerHeadsets(PollContext& ctx);  // BlackShark V2 HyperSpeed / V2 Pro (2020/2023) / V3 variants, Barracuda X (2022)
void PollFantech(PollContext& ctx);   // Fantech Helios Go XD5 (wired 25A7:FA7B, dongle 25A7:FA7C)
std::wstring DumpXentaFrames();        // raw Xenta (1D57) status frames, for `--dump`
void PollPulsar(PollContext& ctx);    // Pulsar X2 V3 / X2 V3 eS on 3710 (before Kysona, same vendor id)
void PollAtkBitmouse(PollContext& ctx);  // ATK / VXE NK NANO dongle 373B:1216 (before Kysona, same vendor id)
void PollKysona(PollContext& ctx);    // also Pulsar, ATK / VXE, Hitscan Hyperlight
void PollHyperX(PollContext& ctx);
void PollLogitechG435(PollContext& ctx);  // G435 headset on the 046D:0ADF dongle (not HID++)
void PollAstro(PollContext& ctx);  // A50 X / Gen 5 vendor protocol (before generic Logitech)
void PollLogitech(PollContext& ctx);
void PollRazer(PollContext& ctx);
void PollSteelSeries(PollContext& ctx);
void PollCorsair(PollContext& ctx);
void PollCoolerMaster(PollContext& ctx);
void PollPlayStation(PollContext& ctx);
void PollSwitchPro(PollContext& ctx);  // Passive Switch Pro battery reports (057E:2009)
void PollSteamController(PollContext& ctx);
void PollGameSir(PollContext& ctx);    // Nova Lite / Nova 2 / Nova 2 Lite
void PollFlydigi(PollContext& ctx);    // Vader 5 Pro vendor battery channel
void PollFlydigiVader4(PollContext& ctx);  // Vader 4 Pro / Apex 4 / Vader 3 Pro in DInput mode (04B4:2412)
void PollGameSirCyclone(PollContext& ctx);  // Cyclone 2 (XInput mode)
void Poll8BitDo(PollContext& ctx);     // Ultimate 2 Wireless in D-input mode (2DC8:6012)
void PollBeitong(PollContext& ctx);    // BEITONG KP20 on its 2.4 GHz receiver (20BC:5128, XInput mode)
void PollAirPods(PollContext& ctx);   // Apple AirPods / Beats (BLE proximity broadcasts)
void PollPhoneLink(PollContext& ctx);  // phone linked with Microsoft Phone Link (reads its Start menu card)
void PollGalaxyBuds(PollContext& ctx); // Samsung Galaxy Buds (Bluetooth RFCOMM, not HID)
void PollMoondrop(PollContext& ctx);   // MOONDROP GM01 Pro headset (WalkPlay 2.4 GHz dongle)
void PollAlienware(PollContext& ctx);  // Alienware AW920H headset on its 2.4 GHz dongle (413C:A515)
void PollIChipKeyboard(PollContext& ctx);  // I-CHIP wireless keyboard receiver (056D:C077)
// Fallbacks.
void PollHeadsetControl(PollContext &ctx); // only if headsetcontrol.exe is installed
void PollGenericHid(PollContext &ctx);
void PollBluetooth(PollContext &ctx);
void PollXInput(PollContext &ctx);
void PollMaono(PollContext &ctx);
