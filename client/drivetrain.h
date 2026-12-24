// GetVehicleDrivetrain: what a vehicle's engine and gearbox are doing, checked and in script units. No game here
// (drivetrain_test.exe); drivetrainread.h fills Raw from the game.
#pragma once
#include <cmath>
#include <vector>

namespace drivetrain {
constexpr int kMaxGears = 16, kMaxEngines = 16;
constexpr float kRpm = 9.549296586f;  // rad/s to rpm

// As the game keeps it: gears are indexes into `ratios`, engine speeds are in rad/s.
struct Raw {
    int slots = 0, first = 0, reverse = -1, gear = 0, next = 0;
    float ratios[kMaxGears] = {};
    float finalDrive = 0, clutch = 0;
    float speed = 0, idle = 0, limit = 0;
    int engines = 0;
    float load = 0, heat = 0;  // of all the engines together
    bool combustion = false;
    float turbo = -1;          // the level of the turbo's sound; -1: no such sound now
};

struct Readings {
    int gear = 0, next = 0;    // 1 is first, -1 reverse
    bool hasReverse = false;
    std::vector<float> ratios; // forward gears
    float finalDrive = 0, clutch = 0, rpm = 0, idleRpm = 0, maxRpm = 0, load = 0, temperature = 0;
    bool electric = false;
    float turbo = -1;
};

inline bool within(float v, float low, float high) { return std::isfinite(v) && v >= low && v <= high; }

// null: `out` is good. Anything outside what a vehicle can have means the memory is not what we take it for.
inline const char* read(const Raw& raw, Readings& out) {
    out = {};
    if (raw.slots < 1 || raw.slots > kMaxGears || raw.first < 0 || raw.first >= raw.slots || raw.reverse < -1 ||
        raw.reverse >= raw.first || raw.gear < 0 || raw.gear >= raw.slots)
        return "unsupported gearbox";
    if (!within(raw.finalDrive, 0.0001f, 200.f) || !within(raw.clutch, 0.f, 1.f)) return "unsupported gearbox";
    if (!within(raw.speed * kRpm, 0.f, 40000.f) || !within(raw.limit * kRpm, 1000.f, 25000.f) ||
        !within(raw.idle * kRpm, 0.f, raw.limit * kRpm))
        return "unsupported engine";
    if (raw.engines < 1 || raw.engines > kMaxEngines || !within(raw.load, -100.f, 100.f) ||
        !within(raw.heat / raw.engines, -90.f, 350.f))
        return "unsupported engine";
    const auto gear = [&](int slot) { return slot == raw.reverse ? -1 : slot - raw.first + 1; };
    for (int i = raw.first; i < raw.slots; ++i) {
        if (!within(raw.ratios[i], 0.0001f, 100.f)) return "unsupported gearbox";
        out.ratios.push_back(raw.ratios[i]);
    }
    out.gear = gear(raw.gear);
    out.next = raw.next >= 0 && raw.next < raw.slots ? gear(raw.next) : out.gear;
    out.hasReverse = raw.reverse >= 0;
    out.finalDrive = raw.finalDrive;
    out.clutch = raw.clutch;
    out.rpm = raw.speed * kRpm;
    out.idleRpm = raw.idle * kRpm;
    out.maxRpm = raw.limit * kRpm;
    out.load = raw.load;
    out.temperature = raw.heat / raw.engines;
    out.electric = !raw.combustion;
    out.turbo = within(raw.turbo, 0.f, 4.f) ? raw.turbo : -1;
    return nullptr;
}
}  // namespace drivetrain
