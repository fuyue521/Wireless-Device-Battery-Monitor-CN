#include "legacy_observations.h"

DeviceObservation ObservationFromLegacy(const DeviceStatus& status) {
    DeviceObservation o;
    o.identity.source = DeviceSource::Unknown;
    o.identity.vid = status.vid;
    o.identity.pid = status.pid;
    o.identity.legacyKey = status.key;
    o.name = status.name;
    o.via = status.via;
    o.kind = status.kind;
    o.percent = status.percent;
    o.detail = status.detail;
    o.levelText = status.levelText;
    o.charging = status.charging;
    o.asleep = status.asleep;
    o.connected = status.connected;
    o.millivolts = status.millivolts;
    o.graceSec = status.graceSec;
    return o;
}

std::vector<DeviceObservation> ObservationsFromLegacy(const std::vector<DeviceStatus>& statuses) {
    std::vector<DeviceObservation> out;
    out.reserve(statuses.size());
    for (const auto& status : statuses) out.push_back(ObservationFromLegacy(status));
    return out;
}
