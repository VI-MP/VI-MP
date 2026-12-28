#include "spawn.h"
#include "../host/host.h"

namespace vimp::gamehost {

SpawnResult spawn_entity(const SpawnRequest& request, EntityRef initial) {
    const auto& p = request.position;
    const Vector3 pos{p.x, p.y, p.z, p.w};
    Entity made{initial.first, initial.second};
    BOOL status = FALSE;
    switch (request.kind) {
    case SpawnKind::object:  status = host::spawnObject(request.model, pos, &made); break;
    case SpawnKind::ped:     status = host::spawnPed(request.model, pos, request.heading, &made); break;
    case SpawnKind::vehicle: status = host::spawnVehicle(request.model, pos, request.heading, &made); break;
    case SpawnKind::train:
        status = host::spawnMissionTrain(static_cast<std::uint32_t>(request.model), pos, request.heading,
                                         request.speed, request.flags, &made);
        break;
    }
    return {status, {made.a, made.b}};
}

std::vector<TrainConfigInfo> list_train_configs() {
    host::TrainConfigInfo raw[64]{};
    const std::size_t n = host::listTrainConfigs(raw, 64);
    std::vector<TrainConfigInfo> out;
    out.reserve(n);
    for (std::size_t i = 0; i < n; ++i) out.push_back({raw[i].hash, raw[i].cars, raw[i].leadModel, raw[i].speed});
    return out;
}

} // namespace vimp::gamehost
