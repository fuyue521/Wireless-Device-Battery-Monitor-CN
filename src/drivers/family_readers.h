#pragma once
// Battery readers of protocol families shared by several drivers. New probes can reuse these
// readers; the table grows as upstream drivers are ported.
#include "drivers.h"

// BLK headset dongles, FF90:0001 report 55 command 65 (mchose_v9pro.cpp; AULA A7Pro speaks it too).
struct BlkReading {
    bool answered = false;  // the dongle sent a battery frame
    bool off = false;       // the headset is off or asleep behind the dongle
    int percent = -1;
    bool charging = false;
    bool full = false;
};
BlkReading BlkQuery(const HidColl& collection);

// Raigor FFB5 status page (raigor.cpp): true with the level from chunk 94 or a wake announcement.
bool RaigorQueryBattery(HidDev& device, int& percent);

// Press Play ICARUS V2 on FFB2:0001, 64-byte reports: SetOutputAndRead 06 05, reply 06 05 26 with the
// level at byte 13 (pressplay_icarus.cpp; the AJAZZ NearLink devices share the layout).
bool IcarusQueryBattery(const HidColl& collection, int& percent);
