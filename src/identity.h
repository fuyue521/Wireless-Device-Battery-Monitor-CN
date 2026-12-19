#pragma once
// Device identity: the deterministic, cross-poll-stable name of a device.
//
// Drivers describe where an observation came from (source, VID/PID, container and instance
// hints). The identity module is the only place that turns those hints into a serialized key.
#include <string>

enum class DeviceSource {
    Unknown = 0,       // legacy path / no structured source information (lowest priority)
    Builtin,           // built-in vendor or platform driver
    HeadsetControl,    // external headsetcontrol.exe result
    Bluetooth,         // Windows Bluetooth battery level
    GenericHid,        // generic HID battery usage fallback
};

// Raw identity fields supplied with one observation.
struct ObservationIdentity {
    DeviceSource source = DeviceSource::Unknown;
    unsigned short vid = 0;
    unsigned short pid = 0;
    std::wstring container;   // physical device / container hint (e.g. a Windows container id)
    std::wstring instance;    // connection or collection/sub-device instance hint
    std::wstring legacyKey;   // transition-only compatibility hint; opaque, never parsed
};

struct DeviceIdentity {
    DeviceSource source = DeviceSource::Unknown;
    unsigned short vid = 0;
    unsigned short pid = 0;
    std::wstring container;
    std::wstring instance;
    std::wstring key;         // stable serialized key used by settings and UIs
    std::wstring legacyKey;   // old per-model key kept as a settings compatibility alias

    bool operator==(const DeviceIdentity& other) const;
    bool operator!=(const DeviceIdentity& other) const { return !(*this == other); }
};

const wchar_t* SourceToken(DeviceSource source);

// Deterministic identity for one observation. A non-empty legacy key is kept verbatim (opaque
// compatibility hint) and gains an instance suffix only when an instance hint is supplied;
// otherwise the key is source:VID:PID with a stable container/instance suffix.
DeviceIdentity MakeIdentity(const ObservationIdentity& hints);

// Persisted hidden/order settings match either the new serialized key or the old per-model alias.
bool IdentityMatchesKey(const DeviceIdentity& identity, const std::wstring& persistedKey);
