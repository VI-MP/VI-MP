#pragma once

#include "natives.h"

#include <cstdint>
#include <vector>

namespace vimp::gamehost {

// First-party script-fiber service. Exactly one call to the backend; creation
// may yield. The caller retains responsibility for cancellation, network
// ownership, validation, and teardown, exactly as it does for the legacy SDK.
enum class SpawnKind { object, ped, vehicle, train };
struct SpawnPosition { float x, y, z, w; };
struct SpawnRequest {
    SpawnKind kind;
    std::uint64_t model;
    SpawnPosition position;
    float heading; // radians, ignored for objects
    float speed = 0.0f; // m/s for trains (< 0 uses config default)
    std::uint8_t flags = 0; // bit 0: direction, bit 1: passengers/conductor
};
struct SpawnResult {
    std::int32_t status;
    EntityRef entity;
};
struct TrainConfigInfo {
    std::uint32_t hash = 0;
    std::uint16_t cars = 0;
    std::uint64_t leadModel = 0;
    float speed = 0.0f;
};

// Preserve initial output and return what the backend wrote even on failure.
// A nonzero status does not by itself guarantee a valid/live entity.
SpawnResult spawn_entity(const SpawnRequest& request, EntityRef initial = {});
std::vector<TrainConfigInfo> list_train_configs();

} // namespace vimp::gamehost
