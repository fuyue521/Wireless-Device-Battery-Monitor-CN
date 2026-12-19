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
