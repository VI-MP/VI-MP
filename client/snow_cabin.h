// Which part of a vehicle is inside: snow lies on all of a vehicle that looks up, but not on the seats under a roof.
// Seen from the side a cabin is what lies below its windscreen, its roof and its rear window: three planes a little under
// them, so that the hood, the trunk and the roof itself stay outside. They come from how high the vehicle is along its
// length (probes from above, snow_cars.h). Only the arithmetic is here: no game, no Windows (snow_tracks_test.cpp).
#pragma once

#include <algorithm>
#include <cmath>

namespace snow_cabin {

constexpr int kProbes = 41;       // along the vehicle, from its back to its front
constexpr float kNothing = -1e9f; // a probe that hit nothing
constexpr float kUnder = 0.09f;   // m: how far under the glass and the roof the inside begins

struct Box { float lo[3], hi[3]; };  // to the right, ahead, up (m)
// Inside: between the sides, and where along * y + z * 1 + off is not over 0 for any plane.
struct Cabin { float lo = 0, hi = 0; struct { float along, up, off; } plane[3]{}; };

inline float along(const Box& b, int i) { return b.lo[1] + (b.hi[1] - b.lo[1]) * (i + 0.5f) / kProbes; }

inline Cabin cabin(const Box& b, float roof, float backTop, float back, float backHigh, float frontTop, float front, float frontHigh) {
    Cabin c;
    c.lo = b.lo[0] + 0.03f, c.hi = b.hi[0] - 0.03f;
    // Through where the glass ends below, as steep as it is; a very flat one a little steeper: only glass is over that.
    const auto lean = [&](float y0, float y1, float high) { return std::clamp((roof - high) / std::max(0.05f, y1 - y0), 0.5f, 8.f); };
    const float f = lean(frontTop, front, frontHigh), r = lean(back, backTop, backHigh);
    c.plane[0] = {f, 1.f, -(f * front + frontHigh) + kUnder * std::sqrt(1 + f * f)};
    c.plane[1] = {0.f, 1.f, -roof + kUnder + 0.05f};
    c.plane[2] = {-r, 1.f, r * back - backHigh + kUnder * std::sqrt(1 + r * r)};
    return c;
}

// As most cars are, by the box alone.
inline Cabin usual(const Box& b) {
    const float l = b.hi[1] - b.lo[1], h = b.hi[2] - b.lo[2], at = b.lo[1], low = b.lo[2];
    return cabin(b, low + h * 0.97f, at + l * 0.32f, at + l * 0.17f, low + h * 0.68f, at + l * 0.58f, at + l * 0.74f, low + h * 0.68f);
}

// The cabin of a vehicle that is so high at each probe. False: there is no roof to be seen in that.
inline bool cabinOf(const Box& b, const float (&top)[kProbes], Cabin& c) {
    const float step = (b.hi[1] - b.lo[1]) / kProbes, low = b.lo[2], high = b.hi[2] - low;
    if (b.hi[0] - b.lo[0] < 1.1f || high < 0.9f) return false;  // a bike
    // How high its roof is: not the few highest places, a rack or an aerial.
    float mid[kProbes];
    int n = 0;
    for (int i = kProbes / 5; i < kProbes - kProbes / 5; ++i) if (top[i] > kNothing) mid[n++] = top[i];
    if (n < 6) return false;
    std::sort(mid, mid + n);
    const float roof = mid[n * 4 / 5];
    if (roof < low + 0.9f || roof < low + high * 0.62f) return false;
    // All that is about as high, over holes no wider than a glass roof or an open hatch.
    const auto is = [&](int i) { return top[i] >= roof - 0.1f; };
    const int hole = static_cast<int>(1.0f / step) + 1;
    int from = -1, to = -1, best = 0;
    for (int i = 0, begin = -1, last = -1, count = 0; i <= kProbes; ++i) {
        const bool on = i < kProbes && is(i);
        if (begin >= 0 && (i == kProbes || (on && i - last > hole))) {
            if (count > best) best = count, from = begin, to = last;
            begin = -1;
        }
        if (!on) continue;
        if (begin < 0) begin = i, count = 0;
        last = i, ++count;
    }
    if (from < 0 || (to - from + 1) * step < 0.55f || best * step < 0.3f) return false;  // the frame of a windscreen
    // Down the glass from there to the hood or the trunk: where it is no longer steep.
    struct End { float top, y, high; };
    const auto end = [&](int at, int by) -> End {
        const int last = by > 0 ? kProbes - 1 : 0;
        const float edge = by > 0 ? b.hi[1] : b.lo[1], y0 = along(b, at);
        const float nose = std::max(top[last - by], top[last - by * 2]);
        if (nose >= roof - 0.35f) return {edge - by * 0.15f, edge - by * 0.1f, roof - 0.4f};  // a van's front, a hatchback's back
        int i = at + by;
        while (i != last && (top[i] > roof - 0.2f || top[i] - top[i + by] > 0.28f * step)) i += by;
        float y = along(b, i) - by * step / 2, h = top[i];
        // The probes went through the glass and saw what is under it.
        const float least = by > 0 ? 0.6f : 0.45f, past = std::fabs(y - y0);
        if (past < least && (by > 0 || h > low + high * 0.5f)) {
            y = std::clamp(y0 + by * (by > 0 ? 0.75f : 0.5f), b.lo[1] + 0.1f, b.hi[1] - 0.1f);
            const int k = std::clamp(static_cast<int>((y - b.lo[1]) / step), 0, kProbes - 1);
            h = std::max(top[k], low + high * 0.55f);
        }
        if (h < low + high * 0.5f) return {y0, y0 + by * 0.12f, low + high * 0.5f};  // a pickup's bed: straight down
        return {y0, y, h};
    };
    const End back = end(from, -1), front = end(to, 1);
    c = cabin(b, roof, back.top, back.y, back.high, front.top, front.y, front.high);
    return true;
}

// What the snow pass is told of it: four rows for a place (east, north, up, 1). Inside, the first gives -1 to 1 and none of
// the others more than 1. `right`, `ahead`, `up` and `at`: how the vehicle stands.
inline void rows(const Cabin& c, const float (&right)[3], const float (&ahead)[3], const float (&up)[3], const float (&at)[3], float* to) {
    const auto row = [&](int n, const double (&by)[3], double off) {
        for (int k = 0; k < 3; ++k) {
            to[n * 4 + k] = static_cast<float>(by[k]);
            off -= by[k] * at[k];
        }
        to[n * 4 + 3] = static_cast<float>(off);
    };
    const double half = std::max(0.01, (double(c.hi) - c.lo) / 2);
    row(0, {right[0] / half, right[1] / half, right[2] / half}, -(double(c.hi) + c.lo) / 2 / half);
    for (int i = 0; i < 3; ++i) {
        const auto& p = c.plane[i];
        row(i + 1, {double(ahead[0]) * p.along + double(up[0]) * p.up, double(ahead[1]) * p.along + double(up[1]) * p.up, double(ahead[2]) * p.along + double(up[2]) * p.up},
            1.0 + p.off);
    }
}

}  // namespace snow_cabin
