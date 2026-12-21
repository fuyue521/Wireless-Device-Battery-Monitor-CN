// Runs every driver in order. Vendor drivers go first and claim the devices they handle; the
// generic fallbacks then only look at what is left.
#include "devices.h"

#include <algorithm>
#include <cstdio>
#include <cwchar>

#include "drivers/drivers.h"
#include "report.h"
#include "hid.h"

namespace {

// HKCU\Software\WirelessBattery\IgnoreDevices (REG_SZ): "VID:PID" pairs in hex, separated by spaces,
// commas or semicolons (e.g. "28BD:0947, 046D:C547"). No driver ever opens those devices (issue #232).
std::vector<std::pair<USHORT, USHORT>> IgnoredDevices() {
    std::vector<std::pair<USHORT, USHORT>> out;
    wchar_t buf[1024];
    DWORD size = sizeof(buf);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\WirelessBattery", L"IgnoreDevices", RRF_RT_REG_SZ, nullptr, buf, &size) !=
        ERROR_SUCCESS)
        return out;
    for (const wchar_t* p = buf; *p;) {
        unsigned vid = 0, pid = 0;
        int used = 0;
        if (swscanf(p, L" %x:%x%n", &vid, &pid, &used) == 2 && used > 0) {
            out.push_back({ (USHORT)vid, (USHORT)pid });
            p += used;
        } else {
            p++;
        }
        while (*p == L',' || *p == L';' || *p == L' ') p++;
    }
    return out;
}

PollContext StartPoll() {
    PollContext ctx;
    ctx.colls = EnumHid();
    auto ignored = IgnoredDevices();
    if (!ignored.empty())
        ctx.colls.erase(std::remove_if(ctx.colls.begin(), ctx.colls.end(), [&](const HidColl& c) {
                            return std::find(ignored.begin(), ignored.end(), std::make_pair(c.vid, c.pid)) != ignored.end();
                        }),
                        ctx.colls.end());
    return ctx;
}

void PollEveryDriver(PollContext& ctx) {
    PollGlorious(ctx);
    PollAula(ctx);       // before Kysona, which shares the 3554 vendor id and would probe it first
    PollIlovbee(ctx);    // iLovBee B98 on the 258A:01BB receiver (same 0x13 frame as PollAula)
    PollSinowealthReceiver(ctx);  // Sinowealth 258A:002F receiver, before generic fallbacks
    PollAulaMouse(ctx);  // AULA X9 Ultra on the shared 320F:22A0 receiver
    PollAulaHeadset(ctx);  // AULA A7Pro on 38A6:0001
    PollPmoWave75(ctx);  // 36B0:3002 PMOKEY WAVE 75 receiver, exact ids only
    PollDareu(ctx);
    PollDareu0037(ctx);  // 260D:0037 TG-protocol receiver (separate product from EM901X)
    PollDarmoshark(ctx);
    PollAtkSerial(ctx);  // before Kysona, which shares the ATK vendor id
    PollAtkKeyboard(ctx);
    PollPulsar(ctx);     // before Kysona, which also scans the 3710 vendor id
    PollAtkBitmouse(ctx);  // before Kysona, which would probe the NK dongle with the wrong protocol
    PollKysona(ctx);
    PollKeychron(ctx);
    PollCherry(ctx);
    PollCrociris(ctx);   // CROCIRIS X7 series on the 36F9:AA20 8K receiver
    PollXiberia(ctx);    // XIBERIA K03S Wireless 7.1 (36F9:C001)
    PollArbiter(ctx);    // before Lamzu, which shares the 373E vendor id
    PollLamzu(ctx);
    PollEndgame(ctx);
    PollEndgameWe(ctx);
    PollVaxee(ctx);
    PollWlmouse(ctx);
    PollFinalmouse(ctx);
    PollScyrox(ctx);     // Scyrox V12M on 395A:0006
    PollNinjutso(ctx);
    PollSprime(ctx);
    PollVgnV98Pro(ctx);
    PollVgn(ctx);        // VGN OMNISOUND (ZHOUTING) headset on its 372E:10BB 2.4 GHz receiver, exact ids only
    PollAkko(ctx);       // Akko V9 Dash Pro / Dash V9 Ultra receivers (before Rongyuan)
    PollRongyuan(ctx);
    PollVgnTurbo(ctx);   // VGN Dragonfly Turbo (391D kc2), before PollSonix / VGN ids
    PollAulaF99Max(ctx);  // before SONiX: the F99 MAX shares 05AC:024F but answers a different query
    PollSonix(ctx);
    PollSonixFefc(ctx);  // SONiX FEFC 0C45:FEFC keyboard receiver
    PollAjazzAj200p(ctx);  // AJAZZ AJ200 / AJ200P 2.4 GHz receivers (VID 363C)
    PollHecateG5(ctx);   // HECATE G5 Max headset (35BB:A00B / A211)
    PollSemico(ctx);
    PollAjazzAk992(ctx);  // AJAZZ AK992 on the Telink 2.4 GHz receiver
    PollSonyInzone(ctx);
    PollFractal(ctx);
    PollJabra(ctx);
    PollJbl(ctx);
    PollRog(ctx);
    PollZowie(ctx);
    PollRoyalKludge(ctx);
    PollMchoseGlw(ctx);  // 3837:3033 keyboards (GLW); before PollMchose, same vendor id
    PollMchose(ctx);
    PollMchoseA5(ctx);   // MCHOSE first-generation A5 mice (VID 2023)
    PollRapoo(ctx);
    PollAreson(ctx);
    PollRedragonEvision(ctx);  // exact 320F:226F FF1C:0092 receiver; before generic fallbacks
    PollMchoseG3(ctx);
    PollMsi(ctx);
    PollMachenike(ctx);  // before Ajazz in PollMiscMice, which shares the L7's 248A vendor id
    PollNiceboy(ctx);    // exact 248A:FA02 match, also before the Ajazz / Delux pollers
    PollMchoseModern(ctx);
    PollMchoseHeadset(ctx);
    PollMchoseV9Pro(ctx);  // MCHOSE first-generation V9 Pro headset dongle (291D:385D)
    PollMchoseV9Turbo(ctx);  // MCHOSE V9 Turbo family headset dongles (3837)
    PollMiscMice(ctx);
    PollFantech(ctx);
    PollRaigor(ctx);     // Fantech Raigor / 2.4G Mouse dongles (1EA7 / 32C2)
    PollDexp(ctx);       // DEXP GS Flare mouse (32C2:0027)
    PollSolakaka(ctx);   // Solakaka SM809 Pro wireless mouse (04F3:026E/026F)
    PollRazerHeadsets(ctx);  // before the generic Razer driver, which shares the vendor id
    PollBarracudaPro(ctx);   // before the generic Razer driver as well
    PollHyperX(ctx);
    PollLogitechG435(ctx);  // before the HID++ driver, which shares the vendor id
    PollAstro(ctx);
    PollLogitech(ctx);
    PollRazer(ctx);
    PollSteelSeriesElite(ctx);
    PollSteelSeries(ctx);
    PollAudeze(ctx);
    PollNzxt(ctx);
    PollPlantronics(ctx);
    PollCorsair(ctx);
    PollCoolerMaster(ctx);
    PollPlayStation(ctx);
    PollSwitchPro(ctx);
    PollSteamController(ctx);
    PollGameSir(ctx);
    PollFlydigi(ctx);
    PollFlydigiVader4(ctx);  // 04B4:2412, DInput mode only; XInput mode has no vendor collection
    PollGameSirCyclone(ctx);
    Poll8BitDo(ctx);
    PollBeitong(ctx);  // before the XInput fallback, which only sees the receiver as wired
    PollMojhon(ctx);   // MOJHON gamepads (E2B7:122C), before the XInput fallback
    PollAirPods(ctx);  // before the Bluetooth fallback, which has no level for AirPods
    PollPhoneLink(ctx);
    PollGalaxyBuds(ctx);  // before the Bluetooth fallback, which skips devices already listed by name
    PollMoondrop(ctx);
    PollDarkrim(ctx);    // DARKRIM SHADOW receiver (3654:6901)
    PollAlienware(ctx);
    PollMaono(ctx);  // MAONO PD200W receiver (352F:040E), experimental battery query
    PollPressPlayIcarus(ctx);  // Press Play ICARUS V2 / AJAZZ AJ159NL P NearLink
    PollMl903Nearlink(ctx);    // Thunderobot ML903 NearLink (369B:0024/0114/0134)
    PollIChipKeyboard(ctx);    // I-CHIP wireless keyboard receiver (056D:C077)
    PollHeadsetControl(ctx);
    PollBluetooth(ctx);   // before the generic HID check: Windows' own level wins for the same device
    PollGenericHid(ctx);
    PollXInput(ctx);
}

}  // namespace

static std::vector<DeviceObservation> CollectObservations() {
    PollContext ctx = StartPoll();
    PollEveryDriver(ctx);
    return ctx.observations;
}

std::vector<DeviceObservation> PollAllObservations() { return CollectObservations(); }

std::wstring DumpHidCollections() {
    std::wstring out = L"VID:PID    IF  UsagePg:Usage  In  Out Feat  Product\n";
    for (const auto& c : EnumHid()) {
        wchar_t line[160];
        swprintf(line, 160, L"%04X:%04X  %2d  %04X:%04X    %3u %3u %3u   ", c.vid, c.pid, c.iface, c.page(), c.usage(), c.inLen(), c.outLen(),
                 c.featLen());
        out += line + HidProduct(c) + L"\n";
    }
    out += report::DumpExtras();  // unopenable HID collections, non-HID USB devices, Bluetooth devices
    out += DumpXentaFrames();
    return out;
}
