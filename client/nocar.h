// What a player's copy does while the car its player sits in is not here yet. No game in here (ride_test.exe checks it).
//
// It was hidden each time: 128 times in the logs of real players (0.4.0-beta.2 and beta.3), 138 s in all, 79 of them of
// players who stood on foot and took a car from a menu. In their own game they stand there and then sit in the car, so
// their copy stands there too until its car is made. One that drives off, sits somewhere else, or was in a car until now
// is still hidden: it would stand on the road, or in the air at seat height.
#pragma once
#include <cstdint>

namespace nocar {

constexpr float kSlow = 2.5f;           // its player's car goes no faster (m/s): its last steps on foot are still being drawn
constexpr float kNearM = 6.0f;          // and is no further from where the copy stands
constexpr uint64_t kSatMs = 1500;       // the copy sat in a car this long ago or less: it was not on foot

enum How : uint8_t { NONE, STANDS, HIDDEN };

struct Wait {
    How how = NONE;
    uint16_t car = 0;

    // Once a frame while its car is not here. `satAt`: when the copy last sat in a car (0: never).
    How step(uint16_t itsCar, uint64_t satAt, float speed, float awayM, uint64_t now) {
        const bool still = speed <= kSlow && awayM <= kNearM;
        if (how == NONE) how = still && (!satAt || now - satAt > kSatMs) ? STANDS : HIDDEN;
        else if (!still) how = HIDDEN;  // and stays so: it does not blink
        car = itsCar;
        return how;
    }
    void over() { *this = {}; }
};

}  // namespace nocar
