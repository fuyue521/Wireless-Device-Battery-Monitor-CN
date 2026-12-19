// Checks the instance-level polling output/claim API and the probe-only model claim without
// touching any HID device.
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

    ctx.Claim(a.vid, a.pid);
    Expect(ctx.IsClaimed(a.vid, a.pid), "model-level probe claim is still available for driver ordering");
    Expect(ctx.observations.size() == 1, "a model probe claim does not create an output observation");

    if (failures) {
        printf("poll_context_test: %d failure(s)\n", failures);
        return 1;
    }
    printf("poll_context_test: all checks passed\n");
    return 0;
}
