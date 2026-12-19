// Checks the additive instance-level polling API without touching any HID device.
#include <cstdio>
#include <string>

#include "../src/drivers/drivers.h"

static int failures = 0;

static void Expect(bool ok, const char* what) {
    if (!ok) {
        failures++;
        printf("FAIL %s\n", what);
    }
}

int main() {
    PollContext ctx;
    HidColl a;
    a.path = L"\\\\?\\hid#a";
    a.vid = 0x1234;
    a.pid = 0x5678;
    HidColl b = a;
    b.path = L"\\\\?\\hid#b";

    DeviceObservation o;
    o.identity.source = DeviceSource::Builtin;
    o.identity.vid = a.vid;
    o.identity.pid = a.pid;
    o.identity.container = L"container";
    o.identity.instance = a.path;
    o.name = L"Device";
    o.percent = 50;

    ctx.Add(o, a.path);
    Expect(ctx.observations.size() == 1, "new output API appends an observation");
    if (ctx.observations.size() == 1) {
        Expect(ctx.observations[0].identity.container == L"container" &&
                   ctx.observations[0].identity.instance == a.path,
               "instance identity fields survive output");
        Expect(ctx.observations[0].percent == 50, "observation reading survives output");
    }
    Expect(ctx.IsInstanceClaimed(a) && !ctx.IsInstanceClaimed(b),
           "claiming one collection instance does not claim an identical model");
    Expect(!ctx.IsClaimed(a.vid, a.pid), "instance claim stays separate from legacy model claim");
    ctx.ClaimInstance(b);
    Expect(ctx.IsInstanceClaimed(b), "second instance can be claimed independently");
    Expect(!ctx.IsInstanceClaimed(std::wstring()), "an empty instance id is never stored as a claim");

    DeviceStatus s;
    s.key = L"legacy:1";
    s.name = L"Legacy";
    ctx.Add(s, a.vid, a.pid);
    Expect(ctx.out.size() == 1 && ctx.out[0].vid == a.vid && ctx.out[0].pid == a.pid && ctx.IsClaimed(a.vid, a.pid),
           "legacy output API keeps setting vid/pid and claiming the model");
    Expect(ctx.observations.size() == 1, "legacy output does not smuggle entries into the new observation list");

    if (failures) {
        printf("poll_context_test: %d failure(s)\n", failures);
        return 1;
    }
    printf("poll_context_test: all checks passed\n");
    return 0;
}
