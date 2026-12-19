#pragma once
// Transition adapter: wraps legacy DeviceStatus driver output as observations.
// The legacy key is passed through as an opaque compatibility hint, never parsed.
#include <vector>

#include "devices.h"
#include "reconcile.h"

DeviceObservation ObservationFromLegacy(const DeviceStatus& status);
std::vector<DeviceObservation> ObservationsFromLegacy(const std::vector<DeviceStatus>& statuses);
