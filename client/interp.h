// Where a remote is drawn between two of its poses (always, since the interp=linear choice went): a cubic Hermite curve through
// both positions with the sender's own velocities as its tangents, timed by the sender's clock (the shared-clock
// time each pose was taken at, as poseAt already uses). A walk or a drive that turns between two poses follows the
// turn instead of cutting the corner on a straight line, and the speed changes smoothly at each pose instead of
// jumping. No game here: interp_test.exe checks it against a recorded walk.
//
// A velocity that does not fit the way the poses went (a sender's spike, a pose from before a teleport) would bend
// the curve away from both poses, so each tangent is checked against the straight way between them first and the
// straight way is used where it is off (`tangent`); a span too long to trust (lost poses, a pause) or a jump too far
// (a teleport) is drawn straight (`hermiteOk`).
//
// No code taken from another project: the Hermite basis is the textbook one. (elaaabozak's VI-MP, plugin/vimp_sync.cpp,
// `Sample`, draws the same kind of buffer on a straight line, as VI:MP did before 0.2.7.)
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>

namespace interp {

// A span longer than this (s) is drawn straight: poses were lost or the sender paused, the velocities are stale.
constexpr float kMaxSpanS = 0.4f;
// A step farther than this (m) between two poses is a teleport: straight (and drive() places the ped anyway).
constexpr float kMaxStepM = 8.0f;
// A sent velocity farther off the straight way than this (m/s) plus the straight way's own speed is not trusted (a
// right-angle turn within one span still fits; a spike does not).
constexpr float kTangentSlackMs = 3.0f;

// The tangent to use at one end: the sender's velocity, or the straight way when that velocity does not fit.
inline void tangent(const float vel[3], const float secant[3], float out[3]) {
    float d2 = 0, s2 = 0;
    for (int k = 0; k < 3; ++k) {
        float d = vel[k] - secant[k];
        d2 += d * d;
        s2 += secant[k] * secant[k];
    }
    float slack = kTangentSlackMs + std::sqrt(s2);
    bool ok = std::isfinite(d2) && d2 <= slack * slack;
    for (int k = 0; k < 3; ++k) out[k] = ok ? vel[k] : secant[k];
}

// Whether a span from p0 to p1 lasting `spanS` seconds may be drawn as a curve.
inline bool hermiteOk(const float p0[3], const float p1[3], float spanS) {
    if (!(spanS > 0.0f) || spanS > kMaxSpanS) return false;
    float d2 = 0;
    for (int k = 0; k < 3; ++k) d2 += (p1[k] - p0[k]) * (p1[k] - p0[k]);
    return d2 <= kMaxStepM * kMaxStepM;
}

// The point and velocity at fraction f (0..1) of a span of `spanS` seconds from (p0, v0) to (p1, v1). false: the span
// is not drawn as a curve (hermiteOk), out untouched.
inline bool hermite(const float p0[3], const float v0[3], const float p1[3], const float v1[3], float spanS, float f,
                    float pos[3], float vel[3]) {
    if (!hermiteOk(p0, p1, spanS)) return false;
    if (f < 0) f = 0;
    if (f > 1) f = 1;
    float secant[3], m0[3], m1[3];
    for (int k = 0; k < 3; ++k) secant[k] = (p1[k] - p0[k]) / spanS;
    tangent(v0, secant, m0);
    tangent(v1, secant, m1);
    float f2 = f * f, f3 = f2 * f;
    float h00 = 2 * f3 - 3 * f2 + 1, h10 = f3 - 2 * f2 + f, h01 = -2 * f3 + 3 * f2, h11 = f3 - f2;
    // Their derivatives over f; over time they are divided by the span.
    float d00 = 6 * f2 - 6 * f, d10 = 3 * f2 - 4 * f + 1, d01 = -6 * f2 + 6 * f, d11 = 3 * f2 - 2 * f;
    for (int k = 0; k < 3; ++k) {
        pos[k] = h00 * p0[k] + h10 * spanS * m0[k] + h01 * p1[k] + h11 * spanS * m1[k];
        vel[k] = (d00 * p0[k] + d10 * spanS * m0[k] + d01 * p1[k] + d11 * spanS * m1[k]) / spanS;
    }
    return true;
}

// Keep the original run-on during the first half, then brake to zero by
// the existing horizon. Position integrates the same velocity used by the task
// controller, so a stale pose cannot keep asking a ped to run at a frozen point.
inline void pedCarry(const float from[3], const float v[3], float dt, float horizon, float pos[3], float vel[3]) {
    float d = 0, speed = 0;
    if (horizon > 0.0f && dt >= 0.0f) {
        const float half = horizon * 0.5f;
        const float ease = dt < half ? 0.0f : (dt >= horizon ? 1.0f : (dt - half) / half);
        d = (dt < half ? dt : half) + half * ease * (1.0f - 0.5f * ease);
        speed = 1.0f - ease;
    }
    for (int k = 0; k < 3; ++k) {
        const float axis = std::isfinite(v[k]) ? v[k] : 0.0f;
        pos[k] = from[k] + d * axis;
        vel[k] = speed * axis;
    }
}

// Wrap-safe: t is at or after b within the short pose history window.
inline uint8_t playerFlags(uint8_t a, uint8_t b, float fraction, uint32_t t, uint32_t bAt) {
    constexpr uint8_t gait = 3;
    const uint8_t discrete = (t - bAt < 0x80000000u) ? b : a;
    return static_cast<uint8_t>((discrete & ~gait) | ((fraction < 0.5f ? a : b) & gait));
}

// ---- angles (a vehicle's pitch, roll and heading, radians) with its spin (their rates, rad/s, Pose::spin) ----
// Between two poses an angle was drawn on a straight line: a car through a bend turned at a steady rate from one pose
// to the next and changed rate with a jerk at each, and past its newest pose (carryOn) it held its heading while
// its velocity carried it on: it slid out of the bend, then snapped round when the next pose came. With the sender's
// spin the angle follows the same Hermite curve as the position, and runs on at its rate past the newest pose.

constexpr float kTwoPi = 6.2831853f;
// A sent rate farther off the straight way's than this (rad/s) plus the straight way's own is not trusted.
constexpr float kSpinSlackRs = 1.5f;
// An angle that moved more than this (rad) between two poses was put there (a reset, a car flipped back): straight.
constexpr float kMaxAngleStep = 1.5f;

// The angle and its rate at fraction f (0..1) of a span of `spanS` seconds from (a0, r0) to (a1, r1), the short way
// round. A span hermiteOk would not draw as a curve, or a step over kMaxAngleStep: the straight way (as angleLerp).
inline float hermiteAngle(float a0, float r0, float a1, float r1, float spanS, float f, float* rate) {
    if (f < 0) f = 0;
    if (f > 1) f = 1;
    float d = std::remainder(a1 - a0, kTwoPi);
    bool curve = spanS > 0.0f && spanS <= kMaxSpanS && std::fabs(d) <= kMaxAngleStep;
    float sec = spanS > 0.0f ? d / spanS : 0.0f;
    if (!curve) {
        if (rate) *rate = sec;
        return a0 + d * f;
    }
    auto fit = [&](float r) { return std::isfinite(r) && std::fabs(r - sec) <= kSpinSlackRs + std::fabs(sec) ? r : sec; };
    float m0 = fit(r0), m1 = fit(r1);
    float f2 = f * f, f3 = f2 * f;
    float h10 = f3 - 2 * f2 + f, h01 = -2 * f3 + 3 * f2, h11 = f3 - f2;
    float d10 = 3 * f2 - 4 * f + 1, d01 = -6 * f2 + 6 * f, d11 = 3 * f2 - 2 * f;
    // From a0 (h00 + h01 = 1, so a0 drops out of the rest): a0 + h01 * d + the tangents' parts.
    if (rate) *rate = (d01 * d + d10 * spanS * m0 + d11 * spanS * m1) / spanS;
    return a0 + h01 * d + h10 * spanS * m0 + h11 * spanS * m1;
}

// The heading `dtS` seconds past a pose that turns at `rate` (rad/s), within the short way round.
inline float runOn(float heading, float rate, float dtS) {
    if (!std::isfinite(rate) || !(dtS > 0.0f)) return heading;
    return heading + std::remainder(rate * dtS, kTwoPi);
}

// ---- a car past its newest pose (drawn in the present: vimp.cpp carTime) ----
// A remote car is drawn where its driver is now, not where it was: past its newest pose by up to car_predict_ms (the
// pose's age), carried on by its velocity. Carried straight, a car in a bend leaves it outward (at 30 m/s and 0.5 rad/s,
// 0.3 m in 200 ms, 1.1 m in 400): its velocity is turned at its heading rate as it goes (a steady turn, an arc). Past
// that horizon its driver has gone quiet (poses lost, a pause): it brakes to a stop in kCarBrakeS instead of running on
// at speed. No code taken from another project: the steady-turn arc is the textbook one.
constexpr float kMinTurnRate = 0.05f; // rad/s: ignore small fluctuations on a straight when correcting a copy
constexpr float kMaxTurnRate = 3.0f;  // rad/s: a sent heading rate past this is not trusted (a spin-out, a reset)
constexpr float kMaxTurn = 1.5f;      // rad: the most a car is turned past its newest pose
constexpr float kCarBrakeS = 0.5f;    // s: past the horizon, from its speed to a stop

// GET_ENTITY_HEADING is the angle of (cos(z) cos(pitch),
// sin(z) cos(roll) + cos(z) sin(pitch) sin(roll)) on recorded vehicles.
// Invert it for the Z angle of SET_ENTITY_ROTATION (order 2). Keep the
// nearest turn and fade back to heading before either cosine vanishes.
inline float bikeYaw(float heading, float pitch, float roll) {
    if (!(std::fabs(pitch) < 1.25f && std::fabs(roll) < 1.25f)) return heading;
    const float tilt = std::max(std::fabs(pitch), std::fabs(roll));
    if (tilt == 0.0f) return heading;
    const float h = std::cos(heading);
    const float x = h * std::cos(roll);
    const float y = std::sin(heading) * std::cos(pitch) - h * std::sin(pitch) * std::sin(roll);
    const float weight = std::min(1.0f, (1.25f - tilt) * 4.0f);
    return heading + weight * std::remainder(std::atan2(y, x) - heading, kTwoPi);
}

// Give fresh poses the full assist. Fade it over the second half of the
// prediction window. On the wheels, allow one more correction width for
// the suspension to settle instead of switching on a small change in gap.
inline float bikeAssist(int ageMs, int predictMs, float gap, bool wheels) {
    const int end = std::min(predictMs, 300);
    if (ageMs < 0 || ageMs >= end) return 0.f;
    const float age = std::min(1.f, 2.f * (end - ageMs) / end);
    if (gap < 1.2f) return age;
    return wheels ? std::min(age, std::max(0.f, 2.f - gap / 1.2f)) : 0.f;
}

inline float bikeBlend(float local, float target, float weight) {
    if (weight >= 1.f) return target;
    return local + weight * (target - local);
}

// Leave room for the rider to balance the bike. The suspension on a banked
// copy can settle several degrees short of the driver's lean. Close only the
// excess and limit the change from the previous frame, even on a reversal.
inline float bikeLean(float roll, float previous, float target, uint64_t frameMs, float assist = 1.f,
                      float maxRate = 0.0035f) {
    if (!frameMs || frameMs > 100 || !(std::fabs(previous) < 1.05f)) return roll;
    const float slack = 0.06f + 0.08f * std::fabs(target);
    const float gap = target - roll;
    if (std::fabs(gap) <= slack) return roll;
    const float aim = target - std::copysign(slack, gap);
    // Fade the step from the previous bank. Scaling the correction from
    // the current reading instead can undo that bank on every rebound.
    const float step = std::min(frameMs * maxRate, 0.16f) * assist;
    const float next = previous + std::clamp(aim - previous, -step, step);
    // Never undo progress the bike made on its own.
    return std::clamp(next, std::min(roll, aim), std::max(roll, aim));
}

inline float bikeTiltRate(float rate) {
    return 0.0016f + 0.0007f * std::min(2.0f, std::fabs(rate));
}

inline bool bikeCompressed(float dz, float rollError, float yawError) {
    return dz > 0.035f && std::fabs(rollError) < 0.26f && std::fabs(std::remainder(yawError, kTwoPi)) < 0.07f;
}

// The bank for this frame. With its suspension compressed a bike is not leaned further, but the bank it has is held:
// let go, it fell 4 degrees towards upright in one frame, was leaned again in the next, and shook 20 to 35 times a second.
inline float bikeBank(float roll, float previous, float target, uint64_t frameMs, float assist, float maxRate,
                      bool compressed) {
    return bikeLean(roll, previous, target, frameMs, compressed ? 0.f : assist, maxRate);
}

// Predict up to 50 ms, then ease the extra tilt back to zero by 100 ms.
// Fade after clamping so even a fast lean loses no more than 0.002 rad per ms.
inline float bikeTilt(float angle, float rate, int ageMs) {
    if (ageMs <= 0 || ageMs >= 100 || !(std::fabs(rate) < 4.0f)) return angle;
    const float extra = std::clamp(rate * std::min(ageMs, 50) * 0.001f, -0.10f, 0.10f);
    return angle + extra * std::min(1.0f, (100 - ageMs) / 50.0f);
}

// Close only the error beyond the suspension's two degrees of travel.
// Follow a lifting front wheel faster than ordinary pitching over a bump.
inline float bikePitch(float pitch, float target, float rate, uint64_t frameMs) {
    const float gap = target - pitch;
    constexpr float slack = 0.035f;
    if (!frameMs || frameMs > 100 || std::fabs(gap) <= slack) return pitch;
    const float step = frameMs * bikeTiltRate(rate);
    return pitch + std::clamp(gap - std::copysign(slack, gap), -step, step);
}

// A kerb can launch only the copy even while the rider is climbing.
// Allow the same spare speed above a climb as above a level road.
inline bool bikeExtraRise(float vz, float targetVz) {
    return vz > std::max(targetVz, 0.f) + 1.5f;
}

inline float bikeRise(float vz, float pitch, float dz, float targetVz) {
    if (pitch <= 0.07f || dz <= 0.025f || targetVz <= 0.5f) return vz;
    return std::max(vz, std::min(2.5f, targetVz + 2.0f * dz));
}

// Project onto the rider's direction. Ignore sideways movement and
// small differences while the bike is being advanced by hand.
inline bool bikeOverspeed(float dot, float speed) {
    return dot > speed * std::max(speed + 5.0f, speed * 1.5f);
}

// A bike can report no wheel contact yet stop descending. Its vertical
// speed then accumulates another gravity step each frame. Retain the fall
// actually observed. Leave 1 m/s for suspension travel and uneven frames
// (about one 100 ms step of gravity). Never add downward speed.
inline float bikeFall(float vz, float dz, float dt) {
    if (!(dt > 0.0f && dt <= 0.1f)) return vz;
    return std::max(vz, std::min(dz / dt, 0.0f) - 1.0f);
}

// Compare angles in radians along the short arc, with two degrees of slack.
inline bool carAngleOff(float actual, float target) {
    return std::fabs(std::remainder(actual - target, kTwoPi)) > 2.0f / 57.29578f;
}

inline bool inBend(float rate) {
    return std::fabs(rate) >= kMinTurnRate && std::fabs(rate) <= kMaxTurnRate;
}

// On bends and under braking close small horizontal gaps in 1/8 s. The 1.6 m/s
// cap meets the normal pull at 80 cm. Fade the extra pull as the pose ages.
// `horizonMs`: how far past its newest pose a car is carried (car_predict_ms). It was 150 ms here, so on a line where
// two players are 200 ms apart the help was never on.
inline float bendPull(float base, float gap, float rate, uint64_t frameMs, int ageMs, bool braking = false,
                      int horizonMs = 300) {
    if (!frameMs || frameMs > 50 || ageMs < 0 || ageMs >= horizonMs) return base;
    if (!(gap >= 0.0f && gap < 0.8f && std::fabs(rate) <= kMaxTurnRate)) return base;
    if (!braking && std::fabs(rate) < kMinTurnRate) return base;
    const float gain = 1.6f / std::max(gap, 0.2f);
    const float weight = std::min(1.0f, (horizonMs - ageMs) / 50.0f);
    return base + weight * std::max(0.0f, gain - base);
}

// Whether a copy that does not move by itself may be carried: over 20 m from us, height counted. Seen from 60 m above, a car
// 4 m aside was taken for one next to us: it stood for 2 s while its driver drove off, then jumped 15 m (2026-12-24).
inline bool farToCarry(float dx, float dy, float dz) { return dx * dx + dy * dy + dz * dz > 20.0f * 20.0f; }

// A distant copy can also travel its last placement step when physics wakes up.
// Limit the extra distance to avoid a second jump when it starts moving again.
inline float wakeFraction(float gap, float speed, uint64_t frameMs, bool bike = false) {
    if (!(gap > 0.0f) || !frameMs || frameMs > 100) return 1.0f;
    const float dt = static_cast<float>(frameMs) * 0.001f;
    const float travel = speed * dt;
    // A fast bike can miss several metres while its physics sleeps.
    // Close the remaining gap over a tenth of a second, up to 6 m/s.
    if (bike) {
        const float extra = std::clamp(10.0f * (gap - travel), 0.35f, 6.0f);
        return std::min(1.0f, (travel + extra * dt) / gap);
    }
    if (gap >= travel + 1.0f) return 1.0f;
    return std::min(1.0f, (travel + std::min(0.35f * dt, 0.01f)) / gap);
}

// Estimate the copy's yaw rate from successive readbacks, excluding rotation writes.
// Zero means it already follows the bend. No value leaves the usual correction in charge.
inline std::optional<float> turnImpulse(float yaw, float previous, float heading, float rate,
                                        uint64_t frameMs, float& filtered, bool bike = false) {
    if (!frameMs || frameMs > 80) {
        filtered = 0.0f;
        return std::nullopt;
    }
    const float dt = static_cast<float>(frameMs) * 0.001f;
    const float actual = std::remainder(yaw - previous, kTwoPi) / dt;
    if (!(std::fabs(actual) < 4.0f)) {
        filtered = 0.0f;
        return std::nullopt;
    }
    filtered += (actual - filtered) * (dt / (dt + 0.022f));
    if (frameMs > (bike ? 70u : 55u) || !inBend(rate)) return std::nullopt;

    // Follow the driver's rate and ease out a small heading error in radians.
    const float error = std::remainder(heading - yaw, kTwoPi);
    // Allow a bike to finish a tighter turn before resorting to a direct write.
    if (!(std::fabs(error) < (bike ? 8.0f : 4.0f) / 57.29578f)) return std::nullopt;
    const float change = 0.55f * (rate - filtered) + 5.6f * error;
    const float impulse = std::clamp(std::min(45.0f * dt, 1.3f) * change, -0.17f, 0.17f);
    return std::fabs(impulse) < 0.0025f ? 0.0f : impulse;
}

// How hard its driver speeds up or brakes (m/s^2, along its way), from two poses `dtS` seconds apart. A car carried at
// a steady speed for 200 ms while its driver brakes at 8 m/s^2 is told to go 1.6 m/s too fast the whole way: its copy
// runs on past its driver, and falls behind while they pull away. 0 for a span too short or too long to tell, and for
// the small changes of a steady drive. Never more than a car can do: a crash stops it in one pose, which is no braking.
constexpr float kMaxSpeedUp = 8.0f, kMaxBraking = 10.0f, kMinAccel = 1.0f;
inline float forwardAccel(const float older[3], const float newer[3], float dtS) {
    if (!(dtS >= 0.06f && dtS <= 0.3f)) return 0.0f;
    const float a = (std::hypot(newer[0], newer[1]) - std::hypot(older[0], older[1])) / dtS;
    if (!std::isfinite(a) || std::fabs(a) < kMinAccel) return 0.0f;
    return std::clamp(a, -kMaxBraking, kMaxSpeedUp);
}

// The part of its speed (out: kv) and of its way (returned) a car keeps after `dtS` seconds at `accel` from `speed`: the
// acceleration fades to nothing over kAccelFadeS (its driver may let go at any moment) and never turns the car back.
constexpr float kAccelFadeS = 0.4f;
inline float accelWay(float speed, float accel, float dtS, float& kv) {
    kv = 1.0f;
    if (!(speed > 0.5f) || !(dtS > 0.0f) || accel == 0.0f) return 1.0f;
    float t = std::min(dtS, kAccelFadeS);
    float gained = accel * (t - t * t / (2.0f * kAccelFadeS));
    if (speed + gained <= 0.0f) {
        // It stops on the way: carried to the moment it does, no further.
        t = kAccelFadeS * (1.0f - std::sqrt(std::max(0.0f, 1.0f + 2.0f * speed / (accel * kAccelFadeS))));
        gained = -speed;
    }
    kv = (speed + gained) / speed;
    const float way = accel * (t * t / 2.0f - t * t * t / (6.0f * kAccelFadeS)) + gained * (dtS - t);
    return std::max(0.0f, 1.0f + way / (speed * dtS));
}

// The point and velocity `dtS` seconds on from (pos, vel), its velocity turning at `rate` rad/s about up
// (counter-clockwise, as heading). A rate that is not a number or past kMaxTurnRate: straight.
inline void turnOn(const float pos[3], const float vel[3], float rate, float dtS, float outPos[3], float outVel[3]) {
    float t = dtS > 0.0f ? dtS : 0.0f;
    if (!std::isfinite(rate) || std::fabs(rate) > kMaxTurnRate) rate = 0.0f;
    if (std::fabs(rate * t) > kMaxTurn) rate = (rate > 0.0f ? kMaxTurn : -kMaxTurn) / t;
    float a = rate * t;
    float s, c1;  // the integrals of cos and sin of the turn over t: sin(a)/rate and (1 - cos(a))/rate
    if (std::fabs(a) < 1e-4f) {
        s = t;
        c1 = 0.5f * rate * t * t;
    } else {
        s = std::sin(a) / rate;
        c1 = (1.0f - std::cos(a)) / rate;
    }
    float vx = vel[0], vy = vel[1];
    outPos[0] = pos[0] + vx * s - vy * c1;
    outPos[1] = pos[1] + vx * c1 + vy * s;
    outPos[2] = pos[2] + vel[2] * t;
    float ca = std::cos(a), sa = std::sin(a);
    outVel[0] = vx * ca - vy * sa;
    outVel[1] = vx * sa + vy * ca;
    outVel[2] = vel[2];
}

// A car `dtS` seconds past its newest pose: turning on (turnOn) up to `horizonS`, then braking to a stop in kCarBrakeS
// on the way it was going. Returns how far into its braking it is (0: not braking, 1: stopped).
// accel: its driver's (forwardAccel).
inline float carryOn(const float pos[3], const float vel[3], float rate, float dtS, float horizonS, float outPos[3],
                     float outVel[3], float accel = 0.0f) {
    float h = horizonS > 0.0f ? horizonS : 0.0f;
    float t = dtS > 0.0f ? dtS : 0.0f;
    turnOn(pos, vel, rate, t < h ? t : h, outPos, outVel);
    float kv;
    const float way = accelWay(std::hypot(vel[0], vel[1]), accel, t < h ? t : h, kv);
    for (int i = 0; i < 2; ++i) {
        outPos[i] = pos[i] + (outPos[i] - pos[i]) * way;
        outVel[i] *= kv;
    }
    if (t <= h) return 0.0f;
    float b = t - h;
    if (b > kCarBrakeS) b = kCarBrakeS;
    float along = b - b * b / (2.0f * kCarBrakeS);  // the distance a steady stop covers in b, per m/s
    float k = 1.0f - b / kCarBrakeS;
    for (int i = 0; i < 3; ++i) {
        outPos[i] += outVel[i] * along;
        outVel[i] *= k;
    }
    return b / kCarBrakeS;
}

// The angular velocity (rad/s) to give a copy so it turns at pitch, roll and heading rates `rates`, plus `pull` times
// how far its own angles are off its pose's (`off`, radians: pose minus copy), each pull term within ±maxPull.
// world: pitch turns about the car's right, roll about its forward, heading about up, for a car of heading `heading`
// (radians, 0 north, counter-clockwise: right = (cos, sin, 0), forward = (-sin, cos, 0)); near enough for a car that is
// not far off level. local: the rates as they are (the car's own x, y, z), for a game that takes it in its own axes.
inline void angularVelocity(float heading, const float rates[3], const float off[3], float pull, float maxPull, bool world,
                            float out[3]) {
    float w[3];
    for (int k = 0; k < 3; ++k) {
        float o = std::isfinite(off[k]) ? off[k] * pull : 0.0f;
        o = o < -maxPull ? -maxPull : o > maxPull ? maxPull : o;
        w[k] = (std::isfinite(rates[k]) ? rates[k] : 0.0f) + o;
    }
    if (!world) {
        for (int k = 0; k < 3; ++k) out[k] = w[k];
        return;
    }
    float c = std::cos(heading), s = std::sin(heading);
    out[0] = w[0] * c - w[1] * s;
    out[1] = w[0] * s + w[1] * c;
    out[2] = w[2];
}

}  // namespace interp
