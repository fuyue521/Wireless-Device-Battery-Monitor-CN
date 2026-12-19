#pragma once
// Device observations -> one reconciled snapshot per device.
//
// The module owns all cross-poll presence state (last value, sleep, grace, misses, suspect
// rounds). It is pure in-memory C++: no HID/Win32/registry/real-clock access. The caller passes
// the current time in milliseconds.
#include <memory>
#include <string>
#include <vector>

#include "devices.h"
#include "identity.h"

struct DeviceObservation {
    ObservationIdentity identity;
    std::wstring name;
    std::wstring via;
    DeviceKind kind = DeviceKind::Other;
    int percent = -1;
    std::wstring detail;
    std::wstring levelText;
    bool charging = false;
    bool full = false;
    bool asleep = false;
    bool connected = true;
    int millivolts = 0;
    int graceSec = 0;
};

struct DeviceSnapshot {
    DeviceIdentity identity;
    DeviceStatus status;          // current display fields; status.key == identity.key
    int lastPercent = -1;         // last known valid percentage
    bool grace = false;           // kept only because the device's grace period is running
    int miss = 0;                 // consecutive rounds without an answer from the device
    unsigned long long lastSeenMs = 0;
};

enum class ReconcileChangeKind { Added, Updated, Removed };

struct ReconcileChange {
    ReconcileChangeKind kind = ReconcileChangeKind::Added;
    DeviceSnapshot snapshot;
};

class Reconciler {
public:
    struct Result {
        std::vector<DeviceSnapshot> snapshots;
        std::vector<ReconcileChange> changes;
        bool suspectRound = false;
    };

    Reconciler();
    ~Reconciler();
    Reconciler(const Reconciler&) = delete;
    Reconciler& operator=(const Reconciler&) = delete;

    // Applies one poll round (all observations collected by the polling thread) at nowMs.
    Result Reconcile(const std::vector<DeviceObservation>& observations, unsigned long long nowMs);
    const std::vector<DeviceSnapshot>& Snapshots() const;
    void Reset();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// One-shot reconciliation for diagnostic paths such as `--list` (no cross-poll state).
Reconciler::Result ReconcileOnce(const std::vector<DeviceObservation>& observations,
                                 unsigned long long nowMs = 0);
