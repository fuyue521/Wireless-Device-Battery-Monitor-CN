// Redragon Evision 2.4 GHz receiver (320F:226F) battery and charging state.
// K1NG M999 and other Evision models sharing this receiver PID are representative only.
//
// Protocol precedents (not CN hardware verification):
//  * Upstream 2c90c5c: src/drivers/redragon_evision.cpp and
//    tests/redragon_evision_driver_test.cpp.
//  * The same Evision protocol in CN's existing ATK V75X driver
//    (src/drivers/atk_keyboard.cpp, from HaloBattery / ATK HUB).
//  * Vendor-software USB capture of a K1NG M999 on a 320F:226F receiver:
//    request 04 seqLE 1A 02, reply 97% with state 0. States 1/2 mean charging.
// The captured read-only battery query is the only request sent; no lighting, mode, configuration
// or firmware write is issued. full=false is never a full-charge claim.
// The upstream/capture hardware records are protocol evidence only. This CN driver is 未实机验证.
#include "drivers.h"

void PollRedragonEvision(PollContext& ctx) {
    (void)ctx;  // minimal linkable skeleton: the behavior test is expected to fail RED
}
