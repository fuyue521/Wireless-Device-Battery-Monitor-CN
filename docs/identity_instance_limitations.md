# Device identity: protocols without instance distinction

The structured identity contract lets a driver return one observation per physical instance when
its protocol exposes a stable instance hint (HID collection/device path, container id, receiver
pair key, etc.). The following drivers intentionally keep a single-instance model/connection
identity because the protocol cannot safely tell two devices from two links of one device.
They are recorded here as the exceptions required by the identity migration.

| Batch | Driver / protocol | Why two instances stay one identity |
| --- | --- | --- |
| A–C | `arbiter.cpp` | Reply has no per-unit id; cable and receiver of one model are one logical mouse and cable wins. |
| A–C | `barracuda_pro.cpp` | One `1532:053A` model; several FF00 collections can alias the same headset. |
| A–C | `cherry.cpp` | Dongle and cable are two links of the same keyboard (`cherry:mx30s`); reply has no unit id. |
| A–C | `coolermaster.cpp` | Cable and dongle report the same model and have no per-unit id. |
| A–C | `audeze.cpp` | Dongle and cable PIDs all describe the same Maxwell headset (`audeze:maxwell`). |
| A–C | `astro.cpp` Gen 3/4/A20 | Older PIDs have no unit id; A50 X / Gen 5 collections are per-instance. |
| A–C | `atk_keyboard.cpp` ATK V75X | Cable and dongle share one logical keyboard; only PD87M receivers are per-instance. |
| D–H | `eightbitdo.cpp` | Ultimate 2 dongle/cable PIDs share `8bitdo:ultimate2` and a sleep cache; other models keep per-PID keys. |
| D–H | `fractal.cpp` | Dongle and cable are deliberately one Scape entry (`fractal:scape`). |
| D–H | `flydigi_vader4.cpp` | Service pipe reports only the first gamepad and has no instance id. |
| I–P | `machenike.cpp` | Cable and receiver share `machenike:l7`; cable wins and no per-device serial exists. |
| I–P | `mchose_g3.cpp` | Wired/wireless links share `mchose:g3v2`; no serial. |
| I–P | `moondrop.cpp` | Dongle and cable share `moondrop:0133`; no serial. |
| I–P | `nzxt.cpp` | Cable `2129` and receiver `2101` merge into one `nzxt:2101` row. |
| I–P | `pmo_wave75.cpp` | Cable and receiver share `pmo:3002`; cable wins. |
| I–P | `kysona.cpp` | Protocol exposes only model/display name, so cable+dongle links are deduplicated by name. |
| I–P | `phonelink.cpp` | One Windows Phone Link companion card; no HID ids or paths. |
| I–P | `misc_mice.cpp` W1 / Incott / Delux | Shared `093A:522C/622C` attribution and Delux cable/receiver `delux:m800` share model identity. |
| Q–Z | `rapoo.cpp` | Passive frame carries only model mouse PID; identical mice are indistinguishable. |
| Q–Z | `razer.cpp` | Multiple feature collections can belong to one device; no per-device serial queried. |
| Q–Z | `razer_headset.cpp` | PID-level keys; models may expose alternative collections and cached PID rows. |
| Q–Z | `rog.cpp` | Multiple vendor collections per device; identical Omni receivers cannot be separated. |
| Q–Z | `semico.cpp` | Dongle and cable are one keyboard (`semico:1A2C`); reply has no per-device id. |
| Q–Z | `steelseries.cpp` | Alternative collections and Rival 650 cable/receiver merge; no per-device id. |
| Q–Z | `steelseries_elite.cpp` | One base station; interface collections are parts of the same device. |
| Q–Z | `sony_inzone.cpp` | Multiple matching FF04 collections per model; no per-device id. |
| Q–Z | `vgn_v98pro.cpp` | Cable and 2.4 GHz dongle links merge; no per-device id. |
| Q–Z | `wlmouse.cpp` | A receiver can expose several usage variants; driver takes the first answer; no per-device id. |
| Q–Z | `zowie.cpp` | DW/U2 split command and reply over two collections; no per-device id. |
| upstream batch 1 | `akko.cpp` | Dongle reply has no per-unit id; identical Akko receivers share one model key. |
| upstream batch 1 | `ajazz_ak992.cpp` | EVision reply has no per-device id; only the receiver VID/PID identifies the keyboard. |
| upstream batch 1 | `ajazz_aula_receivers.cpp` | AJ200/AJ200P, SONiX FEFC, AULA F99 MAX and VGN Turbo replies carry no per-unit id; model keys stay single-instance. |
| upstream batch 1 | `aula_headset.cpp` | AULA A7Pro receiver reply has no per-device id. |
| upstream batch 1 | `aula_mouse.cpp` | AULA 8K receiver caches one mouse level and has no per-device id. |
| upstream batch 1 | `mchose_a5.cpp` | First-generation A5 receiver IDs are shared by Pro/Pro Max and expose no per-unit id. |
| upstream batch 1 | `mchose_v9pro.cpp` | 291D:385D BLK dongle reply has no per-unit id; one headset per model key. |
| upstream batch 1 | `mchose_v9turbo.cpp` | V9 Turbo family PIDs identify the model only; reply carries no per-unit id. |
| upstream batch 1 | `sinowealth_receiver.cpp` | One receiver paired with one mouse gets only the model-level single-instance identity; same-model multiple mice/receivers or receiver plus cable are not separately identified. There is no per-unit id, and display name or path does not participate in identity. |
| upstream batch 1 | `xiberia.cpp` | K03S reply has no per-unit id; product string and receiver PID select the model. |
| upstream batch 2 | `crociris.cpp` | GetDeviceStatus reply carries no per-unit id; the 8K receiver identifies the mouse. |
| upstream batch 2 | `hecate_mojhon.cpp` | HECATE cable and receiver links are one headset; MOJHON reply has no per-unit id. |
| upstream batch 2 | `dexp.cpp` | Status reply has no per-device id; only receiver VID/PID and link flag are available. |
| upstream batch 2 | `raigor.cpp` | Status page and wake frame carry no per-unit id; model key is VID:PID. |
| upstream batch 2 | `darkrim.cpp` | GET response carries no device instance id. |
| upstream batch 2 | `solakaka.cpp` | Receiver and cable links of one mouse share the model key; no serial reported. |
| upstream batch 2 | `scyrox.cpp` | Active-profile frame carries no serial or unit id. |
| upstream batch 2 | `ml903_nearlink.cpp` | Reply carries no per-unit id; PIDs select the receiver model. |
| upstream batch 2 | `pressplay_icarus.cpp` | ICARUS and AJAZZ NearLink replies carry no per-unit id; each PID family keeps its own model key. |
| upstream batch 2 | `vgn.cpp` | One `372E:10BB` receiver is promised to describe one headset only; the reply carries no per-unit id, so a second receiver/headset or receiver plus cable is not told apart. Display name, connection path and product string do not feed identity. |
| upstream batch 2 | `redragon_evision.cpp` | Only a model-level single-instance identity for one `320F:226F` receiver paired with one mouse: same-model multiple mice/receivers or receiver plus cable are not identified separately. The 16-bit request sequence is not identity; display name and path do not participate in identity. |
| fallback | `headsetcontrol.cpp` | JSON result identifies a model by VID/PID only, not a physical unit. |
| fallback | `generic.cpp` HID | Standard HID battery usage exposes no model-level instance id; the old model key is kept. |
| fallback | `xinput.cpp` | XInput slots are distinct; a model with the same PID in another backend can only be distinguished by slot. |
| P1 | `ichip_keyboard.cpp` | 只承诺单个键盘的型号级单实例身份（内置来源 + `056D:C077`）；同型号第二个键盘/接收器或接收器加线缆不分别识别；显示名、产品字符串和 HID 路径不是身份，不改身份归并核心（未实机验证）。 |
