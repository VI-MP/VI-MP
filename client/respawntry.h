#pragma once
#include <cmath>
#include <cstdint>

namespace respawntry {
struct State {
    bool available = false, dead = false, playerDead = false, playing = false, visible = false, camera = false;
    int health = -1;
};

inline bool dead(const State& s) { return s.available && s.dead && s.playerDead && !s.playing && s.health == 0; }
inline bool live(const State& s) { return s.available && !s.dead && !s.playerDead && s.playing && s.health > 0; }
inline bool location(bool vehicle, bool airborne, float speed, float height) {
    return !vehicle && !airborne && std::isfinite(speed) && speed >= 0.f && speed <= 0.5f &&
           std::isfinite(height) && height >= -0.25f && height <= 1.f;
}

}  // namespace respawntry
