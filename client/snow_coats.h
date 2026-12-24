// The snow on vehicles that drive: the wind of the drive takes it, first from the front, and it gathers again where one
// stands while snow falls. The snow pass lays its pattern by places of the ground, which would run over a car that drives:
// so each has a record in the near picture's first rows and its number in the blocks it stands on, and the pattern goes
// along with it. The nearest four are told for each frame, to the millimetre.
//
// Ported from Dynamic Weather & Seasons, src/snow/coats.rs, commit de89393, https://github.com/kGierek/dynamic-weather-seasons,
// by lagman-kgierek, GPL-3.0-or-later. Changed: C++, no prints, helicopters or wind on it, and a vehicle first seen on its
// way has some snow left. No game, no Windows (snow_tracks_test.cpp).
#pragma once

#include "snow_cabin.h"
#include "snow_tracks.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace snow_coats {

using snow_tracks::kStep, snow_tracks::kSpan, snow_tracks::kSide, snow_tracks::kBlocks;
constexpr int kCars = 15, kSent = 4, kNobody = 31;
constexpr float kFrom = 5.f, kTakes = 0.0001f, kMost = 0.05f;  // from so many m/s on so much of it a second for each (m/s)2
constexpr float kStands = 1.f, kGathers = 240.f;
constexpr float kOff = 0.006f, kOver = 5.f, kBack = 60.f, kNearer = 6.f, kComes = 0.7f, kAbout = 0.35f;
constexpr float kPi = 3.14159265f;

inline float turned(float v) { return std::remainder(v, 2 * kPi); }
inline float rises(float side) { return std::fabs(side) > 1.f ? std::copysign(2.f, side) - side : side; }
inline float takes(float speed) { return speed > kFrom ? std::min(kTakes * speed * speed, kMost) : 0.f; }

// The middle of a vehicle's box (east, north), the way it faces, how its front and its right side rise (over 1: it is
// upside down), and its height.
struct Pose { float x = 0, y = 0, turn = 0, front = 0, side = 0, z = 0; };

inline Pose poseOf(const snow_cabin::Box& b, const float (&right)[3], const float (&ahead)[3], const float (&at)[3]) {
    const float x = (b.lo[0] + b.hi[0]) / 2, y = (b.lo[1] + b.hi[1]) / 2;
    const bool over = right[0] * ahead[1] < right[1] * ahead[0];
    return {at[0] + right[0] * x + ahead[0] * y, at[1] + right[1] * x + ahead[1] * y, std::atan2(ahead[1], ahead[0]), ahead[2],
            over ? std::copysign(2.f, right[2]) - right[2] : right[2], at[2] + right[2] * x + ahead[2] * y};
}

struct Axes { float right[3], ahead[3], up[3]; };
inline Axes axesOf(const Pose& p) {
    const float s = std::sin(p.turn), c = std::cos(p.turn), front = std::clamp(p.front, -0.99f, 0.99f), flat = std::sqrt(1 - front * front);
    const float level[3] = {s, -c, 0}, up[3] = {-c * front, -s * front, flat};
    const float tip = std::clamp(rises(p.side) / flat, -0.99f, 0.99f), even = std::copysign(std::sqrt(1 - tip * tip), 1 - std::fabs(p.side));
    Axes a{{}, {c * flat, s * flat, front}, {}};
    for (int i = 0; i < 3; ++i) a.right[i] = level[i] * even + up[i] * tip, a.up[i] = up[i] * even - level[i] * tip;
    return a;
}

struct Coat {
    uintptr_t entity = 0;
    uint32_t id = 0;
    snow_cabin::Box box{};
    // How much of the snow it had is gone, how much new there is, and how much of the pattern still is the ground's.
    float gone = 0, fresh = 0, ground = 1, keeps = 0, left = 1;
    bool begun = false, known = false, off = false;
    Pose is, then;                 // now, and where the ground's pattern was right
    float speed[2]{};
    float wasX = 0, wasY = 0;      // for its speed
    uint64_t wasAt = 0, seen = 0;

    bool own() const { return gone > 0 || ground < 1 || off; }
    float fast() const { return std::hypot(speed[0], speed[1]); }

    // It is so at `now` (ms).
    void look(const Pose& p, uint64_t now) {
        const bool away = begun && (now - seen > 1500 || std::hypot(p.x - is.x, p.y - is.y) > 15.f);
        is = p;
        seen = now;
        if (!begun || away) {
            wasX = p.x, wasY = p.y, wasAt = now;
            speed[0] = speed[1] = 0;
            then = begun ? Pose{p.x, p.y, p.turn, then.front, then.side, p.z} : p;
            begun = true;
        }
        if (ground <= 0 && keeps <= 0) {  // no pattern of the ground is on it: any place will do
            then = Pose{p.x, p.y, p.turn, then.front, then.side, p.z};
            off = false;
        }
        off |= std::hypot(then.x - p.x, then.y - p.y) + std::fabs(turned(then.turn - p.turn)) * 2 > kOff;
        if (!own()) then.front = p.front, then.side = p.side;
        if (now - wasAt < 90) return;
        const float passed = (now - wasAt) / 1000.f, vx = (p.x - wasX) / passed, vy = (p.y - wasY) / passed;
        wasX = p.x, wasY = p.y, wasAt = now;
        if (std::hypot(vx, vy) > 120.f) return;
        speed[0] = vx, speed[1] = vy;
        if (known) return;
        known = true;
        if (fast() > kFrom) gone = 0.75f, ground = 0, then.front = then.side = 0;  // it came driving
    }

    void after(float passed, bool snowing) {
        const float v = fast(), t = takes(v);
        gone = std::min(gone + t * passed, 1.f);
        const bool gathers = v < kStands && snowing;
        fresh = std::clamp(fresh + (gathers ? 1 / kGathers : -2 * t) * passed, 0.f, 1.f);
        if (fresh >= 1 && gathers) gone = fresh = 0;  // as all others
        if (off && v > 0.3f) ground = std::max(ground - v * passed / kOver, 0.f);
        else if (v <= 0.3f && gone == 0 && keeps <= 0 && (ground > 0 || !off)) ground = std::min(ground + passed / kBack, 1.f);
        // It leans so much that its snow falls off.
        const Axes a = axesOf(is);
        const float over = std::clamp((0.55f - a.up[2]) / 0.55f, 0.f, 1.f) * passed / 0.7f;
        if (over > 0) gone = std::min(gone + over, 1.f), fresh = std::max(fresh - over, 0.f);
        left = std::max(1 - gone, fresh);
    }
};

// One of the nearest, as the pass is told of it for each frame: 16 numbers. The two rows that turn what is off its middle
// back to how that stood, each with where that was; its middle now and how much of that pattern it has; which way its front
// points, and how its right side rises.
struct Rider { uintptr_t entity = 0; uint32_t id = 0; snow_cabin::Box box{}; Pose laid; float keeps = 0; };
inline void says(const Pose& p, const Pose& laid, float keeps, float* to) {
    const Axes now = axesOf(p), then = axesOf(laid);
    const auto row = [&](int i, float* r) {
        for (int j = 0; j < 3; ++j) r[j] = then.right[i] * now.right[j] + then.ahead[i] * now.ahead[j] + then.up[i] * now.up[j];
    };
    row(0, to), row(1, to + 4);
    to[3] = laid.x, to[7] = laid.y;
    to[8] = p.x, to[9] = p.y, to[10] = p.z, to[11] = keeps;
    // The way north is never quite 0: that is how one that is told is known.
    to[12] = now.ahead[0], to[13] = std::fabs(now.ahead[1]) < 1e-6f ? 1e-6f : now.ahead[1], to[14] = now.ahead[2], to[15] = rises(p.side);
}

inline uint16_t word(float v, float lo, float hi) { return static_cast<uint16_t>(std::clamp(std::round((v - lo) / (hi - lo) * 65535.f), 0.f, 65535.f)); }

// All of them, and what the near picture says of them.
struct Coats {
    std::vector<Coat> all;
    std::vector<const Coat*> shown;  // with a record, the nearest four first

    Coat* find(uintptr_t entity, uint32_t id) {
        for (Coat& c : all) if (c.entity == entity && c.id == id) return &c;
        return nullptr;
    }

    // After each one's look: `passed` s later, seen from there.
    void step(float passed, bool snowing, const float (&camera)[3], uint64_t now) {
        all.erase(std::remove_if(all.begin(), all.end(), [&](const Coat& c) { return now - c.seen > 2000; }), all.end());
        shown.clear();
        for (Coat& c : all) {
            if (c.known) c.after(passed, snowing);
            if (c.own()) shown.push_back(&c);
        }
        const auto far_ = [&](const Coat* c) { return std::hypot(std::hypot(c->is.x - camera[0], c->is.y - camera[1]), c->is.z - camera[2]); };
        std::sort(shown.begin(), shown.end(), [&](const Coat* a, const Coat* b) { return far_(a) < far_(b); });
        const float next = shown.size() > kSent ? far_(shown[kSent]) : 1e9f;
        for (Coat& c : all) {
            const auto at = std::find(shown.begin(), shown.end(), &c) - shown.begin();
            const float to = at < kSent && at < static_cast<ptrdiff_t>(shown.size()) ? std::clamp((next - far_(&c)) / kNearer, 0.f, 1.f) : 0.f;
            c.keeps += std::clamp(to - c.keeps, -passed / kComes, passed / kComes);
            if (to > 0 && c.ground >= 1) c.keeps = std::max(c.keeps, to);  // it only just set off
        }
    }

    // Puts numbers and records into a near picture (snow_tracks::Near's points) from this south-west corner. It is seen a
    // moment later: each vehicle has the ground it may be on by then.
    void put(std::vector<uint16_t>& points, float x, float y) const {
        static thread_local std::vector<uint8_t> whose;
        whose.assign(size_t{kBlocks} * kBlocks, kNobody);
        const size_t n = std::min<size_t>(shown.size(), kCars);
        const float times[3][3] = {{0, 0, -kAbout}, {-0.02f, 0.06f, 0}, {-0.05f, 0.2f, 0}};
        for (const auto& t : times)
            for (size_t i = 0; i < n; ++i) blocks(*shown[i], x, y, t[0], t[1], t[2], [&](size_t block) {
                if (whose[block] == kNobody) whose[block] = static_cast<uint8_t>(i);
            });
        for (int bv = 0; bv < kBlocks; ++bv)
            for (int bu = 0; bu < kBlocks; ++bu) {
                const uint8_t who = whose[size_t(bv) * kBlocks + bu];
                if (who == kNobody) continue;
                for (int k = 0; k < 16; ++k) {
                    uint16_t& c = points[size_t(bv * 4 + k / 4) * kSide + bu * 4 + k % 4];
                    if (c >> 11 == 31) c = static_cast<uint16_t>((c & ~31) | who);
                    else if (k == 0) c = static_cast<uint16_t>((c & ~31) | ((who + 16) & 31));
                }
            }
        for (size_t i = 0; i < n; ++i) {
            uint16_t w[16];
            words(*shown[i], x, y, w);
            for (int k = 0; k < 32; ++k)
                for (int v = 0; v < 4; ++v) points[size_t(v) * kSide + i * 32 + k] = w[k / 4 * 2 + (v == 0 && k % 4 == 1)];
        }
    }

    // The blocks under one from `from` to `to` s on, so much wider (m).
    template <class F> static void blocks(const Coat& c, float x, float y, float from, float to, float wider, F&& on) {
        const float size = kStep * 4, ax = std::cos(c.is.turn), ay = std::sin(c.is.turn), t = (from + to) / 2, v = c.fast();
        const float mx = c.is.x + c.speed[0] * t, my = c.is.y + c.speed[1] * t;
        const float hl = (c.box.hi[1] - c.box.lo[1]) / 2 + v * (to - from) / 2 + kAbout, hw = (c.box.hi[0] - c.box.lo[0]) / 2 + kAbout + wider;
        const float ex = std::fabs(ax) * hl + std::fabs(ay) * hw, ey = std::fabs(ay) * hl + std::fabs(ax) * hw, north = y + kSpan;
        const auto at = [&](float m) { return static_cast<int>(std::floor(std::clamp(m / size, -1.f, float(kBlocks)))); };
        for (int bv = std::max(1, at(north - my - ey)); bv <= std::min(kBlocks - 1, at(north - my + ey)); ++bv)
            for (int bu = std::max(0, at(mx - x - ex)); bu <= std::min(kBlocks - 1, at(mx - x + ex)); ++bu) {
                const float px = x + (bu + 0.5f) * size - mx, py = north - (bv + 0.5f) * size - my;
                if (std::fabs(px * ax + py * ay) <= hl && std::fabs(px * ay - py * ax) <= hw) on(size_t(bv) * kBlocks + bu);
            }
    }

    static void words(const Coat& c, float x, float y, uint16_t (&w)[16]) {
        const Pose& p = c.is;
        const uint16_t u = word(p.x - x, 0, kSpan), v = word(y + kSpan - p.y, 0, kSpan);
        const float mx = x + u * kSpan / 65535.f, my = y + kSpan - v * kSpan / 65535.f, turn = turned(c.then.turn - p.turn);
        const auto one = [](float a) { return word(a, -1, 1); };
        const auto part = [](float a) { return static_cast<uint16_t>(std::lround(std::clamp(a, 0.f, 1.f) * 63)); };
        w[0] = static_cast<uint16_t>((c.id & 31) << 11 | part(c.ground) << 5 | (c.id >> 5 & 31));
        w[1] = static_cast<uint16_t>(part(c.fresh) << 5 | 6);
        w[2] = word(c.gone, 0, 1);
        w[3] = one(std::cos(p.turn)), w[4] = one(std::sin(p.turn));
        w[5] = one(p.front), w[6] = one(rises(p.side));
        w[7] = u, w[8] = v;
        w[9] = word(c.speed[0], -80, 80), w[10] = word(c.speed[1], -80, 80);
        w[11] = one(std::cos(turn)), w[12] = one(std::sin(turn));
        w[13] = word(c.then.x - mx, -16, 16), w[14] = word(c.then.y - my, -16, 16);
        w[15] = word(p.z, -200, 1100);
    }
};

}  // namespace snow_coats
