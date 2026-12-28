#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>
#include "facecatalog.h"

namespace face {
constexpr int legacyFeatures = 17, features = 36;
enum RigControl {
    EarSize = features,
    EarWidth,
    EarHeight,
    EarDepth,
    EarLobe,
    EarTopHeight,
    EarTopWidth,
    IrisSize,
    PupilSize,
    TeethHeight,
    TeethDepth,
    TeethSize,
    Occiput,
    Throat,
    NeckWidth,
    totalFeatures
};
using Adjustments = std::array<float, totalFeatures>;
struct Shape : Adjustments {
    std::array<int, 3> geometry{};
    bool operator==(const Shape& other) const {
        return geometry == other.geometry && static_cast<const Adjustments&>(*this) == static_cast<const Adjustments&>(other);
    }
    bool operator!=(const Shape& other) const { return !(*this == other); }
};
struct Profile {
    int mother = 0, father = 0, similarity = 50;
    std::array<int, features> delta{};
    bool legacy = false;
    bool extended = false;
    std::array<int, totalFeatures - features> rig{};
    bool named = false;
    std::array<int, features> maternal{}, paternal{};
};
using Parent = std::array<int, features>;
constexpr Parent mothers[] = {
    {-60,-62,-25,-30, -40,-65,-15, 25, 55, 45, 50,-55,-65, 50,-30, 60,-25,
     -38, 35,-24,-48,-32, 55,-25, 38, 42,-55, 23, 20,-32, 22, 18, 42, 38, 30, 22},
    { 20, 45, 30, 15,  45, 30, 15,-30,-60, 65, 15, 35, 40,-50, 45,-30, 60,
      52,-32, 37, 35, 44,-20, 12,-25,-36, 25,-25, 35, 48, 38,-22,-18,-22,-36, 43},
    {-35,-45, 10, 55,  40,-45, 45,-25,-20,-35, 60,-35, 70, 25, 60, 30, 10,
     -42, 57, 20,-30,-55, 34, 40, 18, 30, 25, 48,-15, 21,-48, 36, 22,-24, 42,-30},
    { 45, 70,-40,-55, -30, 45,-45, 40, 65, 10,-35, 70,-30, 15,-55, 45, 50,
      54,-34,-35, 62, 44,-31,-16, 48, 18,-44,-27, 28,-40, 53,-15, 38, 33,-22, 35},
    {-25,-15,-40, 10, -50, 10,-45, 25, 20,-45,-30, 15,-15,-50, 15,-40,-50,
      15,-29, 32,-35, 21, 47,-50,-15, 26,-25,-46,-22, 30,-30,-44,-32, 36,-32,-48},
    { 35,-25, 40, 25,  55, 10, 60, 10,-45, 60, 55,-60, 15,-15,-30, 65, 35,
     -45, 42,-43, 27,-16,-35, 34, 55,-40, 30, 48,-31, 31, 38,-15, 28, 18, 48, 35},
    {-10, 55, 25,-15,  20, 55, 10,-40, 35, 50,-15, 45, 45, 45, 25,-50, 25,
      30, 22, 51, 54, 60, 22,-38,-25, 30,-35,-42, 15,-45,-31, 33,-24,-24,-30, 55},
    {-50,-30,-10, 30, -25,-40, 25, 30,-30, 20, 35, 15,-55, 65,-50, 25,-40,
     -58, 14,-26,-35,-38, 45, 20, 34, 52,-55, 30, 28,-15, 15, 32, 55, 35, 45,-29}
};
constexpr Parent fathers[] = {
    { 65, 70, 35, 25,  40, 60, 40,-15,-45, 20, 25, 55, 60,-40, 60,-40, 40,
      54,-15, 42, 50, 38,-36, 56,-23,-42, 62,-30,-32, 54,-24,-20,-22,-35,-38, 30},
    {-45,-55,-15, 55,  30,-30, 50,-45, 10, 45,-25,-35,-35, 30, 20, 55,-30,
     -32, 48, 36,-48,-22, 42,-31, 25, 36, 15, 42, 30,-36,-34, 32, 40, 32, 34,-27},
    { 30, 65,-40,-40, -20, 35,-35, 35, 65,-20,-40, 65,-60, 45,-35, 30, 45,
      62,-46,-18, 42, 48,-41, 18, 42,-26, 44, 23, 35, 24, 55,-39, 23,-26, 20, 45},
    { 10,-40, 60, 40,  60, 30, 65, 10,-60, 70, 65,-60, 65,-50, 65,-55,-25,
     -34, 54, 48,-24,-45, 54, 45,-45,-52, 63, 38,-35, 58,-34, 25,-20,-44, 50,-32},
    {-35, 25, 20,-30, -45,-55, 15, 40, 30, 10, 40, 30, 10,-20,-40, 60, 60,
      22, 18,-42, 40, 35, 23,-45, 21, 33,-26,-38, 45,-25, 40, 30, 45, 30,-44, 54},
    { 50, 20, 10, 50,  20, 55, 30,-30, 10,-35, 15, 15, 45, 20, 40, 15,-50,
      25, 52, 30,-24, 55, 42, 61,-22,-32, 53,-26, 32, 30, 25,-31, 19,-22,-25,-42},
    {-55,-60,-35,-20, -40,-30,-30, 20, 45, 40,-40,-50,-15, 60,-60,-20, 20,
     -55,-35,-40,-49,-42, 27,-30, 55, 50,-42, 30, 25,-46,-22, 36, 35, 44, 38, 30},
    { 25, 45, 50, 10,  40,-35,-20, 35,-20, 55, 35, 40,-35,-35, 20,-30,-40,
      42, 16, 42, 31, 16,-43, 44,-34, 40, 44,-31,-42, 36, 37,-17,-30, 35,-30,-25}
};
using Words = std::vector<uint64_t>;
struct FmHead {
    uint32_t n = 0;
    float base[3]{}, step[3]{};
    Words orig;
    std::vector<double> P;
};
enum {
    FM_JAW_S,
    FM_JAW_W,
    FM_JAW_F,
    FM_JAW_U,
    FM_CHIN_S,
    FM_CHIN_W,
    FM_CHIN_F,
    FM_CHIN_U,
    FM_CHEEK_S,
    FM_CHEEK_O,
    FM_CHEEK_U,
    FM_NOSE_W,
    FM_NOSE_L,
    FM_NOSE_U,
    FM_NOSE_B,
    FM_LIP_F,
    FM_MOUTH_W,
    SkullWidth,
    SkullHeight,
    SkullDepth,
    Temples,
    ForeheadWidth,
    ForeheadHeight,
    ForeheadSlope,
    ForeheadCurve,
    BrowHeight,
    BrowProjection,
    BrowTilt,
    BrowSpacing,
    SocketDepth,
    EyeSpacing,
    EyeHeight,
    EyeSize,
    EyeOpening,
    EyeTilt,
    EyeWidth
};
static_assert(SkullWidth == legacyFeatures && EyeWidth + 1 == features);
#include "faceparents.inc"

inline const Parent& defaultTraits(int id, bool father) {
    static constexpr Parent neutral{};
    if (!geometryParent(id, father, false)) return neutral;
    return geometryTraits[id - geometryFirst + (father ? geometryCount : 0)];
}

inline bool validParents(const Profile& p) {
    if (p.mother < 1 || p.father < 1 || p.similarity < 0 || p.similarity > 100) return false;
    if (!p.named && p.mother <= 8 && p.father <= 8) return true;
    return p.extended && !p.legacy && geometryParent(p.mother, false, p.named) &&
           geometryParent(p.father, true, p.named);
}

inline bool blend(const Profile& p, Shape& shape) {
    if (!validParents(p)) return false;
    shape.geometry = {};
    if (p.mother > 8) {
        const auto& a = p.named ? p.maternal : defaultTraits(p.mother, false);
        const auto& b = p.named ? p.paternal : defaultTraits(p.father, true);
        const float t = p.similarity / 100.f;
        const float gain = 1.44f * t * (1.f - t);
        for (int i = 0; i < totalFeatures; ++i) {
            const int v = i < features ? p.delta[i] : p.rig[i - features];
            if (v < -100 || v > 100) return false;
            if (i < features && (a[i] < -100 || a[i] > 100 || b[i] < -100 || b[i] > 100)) return false;
            const float base = i < features ? ((1.f - t) * a[i] + t * b[i]) * .01f : 0.f;
            const float inherited = base * (1.f + gain * (1.f - std::abs(base)));
            shape[i] = inherited + v * .01f * (v < 0 ? 1.f + inherited : 1.f - inherited);
        }
        shape.geometry = {p.mother, p.father, p.similarity};
        return true;
    }
    const float t = p.similarity / 100.f;
    const float middle = 4.f * t * (1.f - t);
    for (int i = 0; i < features; ++i) {
        if (p.delta[i] < -100 || p.delta[i] > 100) return false;
        if (p.legacy && i >= legacyFeatures) {
            shape[i] = 0;
            continue;
        }
        const int a = mothers[p.mother - 1][i], b = fathers[p.father - 1][i];
        const int base = a * (100 - p.similarity) + b * p.similarity;
        if (p.legacy || middle == 0.f) {
            shape[i] = std::clamp((base + 100 * p.delta[i]) / 10000.f, -1.f, 1.f);
            continue;
        }
        const bool paternal = i <= FM_JAW_U || (i >= FM_NOSE_W && i <= FM_NOSE_B) ||
                              (i >= SkullWidth && i <= Temples) || (i >= BrowHeight && i <= BrowSpacing);
        const float opposition = std::clamp(-a * b / (40.f * 40.f), 0.f, 1.f);
        const float mixed = base / 10000.f + (paternal ? .12f : -.12f) * middle * opposition * ((b - a) / 100.f);
        const float gain = middle * (i <= FM_CHEEK_U ? 1.45f : 2.1f);
        const float inherited = mixed * std::sqrt((1.f + gain) / (1.f + gain * mixed * mixed / (.76f * .76f)));
        shape[i] = std::clamp(inherited + p.delta[i] / 100.f, -1.f, 1.f);
    }
    for (int i = features; i < totalFeatures; ++i) {
        const int adjust = p.rig[i - features];
        if (adjust < -100 || adjust > 100) return false;
        constexpr int source[] = {SkullHeight, SkullWidth, EyeHeight,  SkullDepth, FM_CHIN_S, ForeheadHeight,
                                  Temples,     EyeSize,    EyeOpening, -1,         -1,        -1,
                                  SkullDepth,  FM_JAW_F,   FM_JAW_W};
        static_assert(sizeof(source) / sizeof(int) == totalFeatures - features);
        const int j = source[i - features];
        const float inherited =
            j < 0 ? 0.f : .0035f * ((1 - t) * mothers[p.mother - 1][j] + t * fathers[p.father - 1][j]);
        shape[i] = p.extended ? std::clamp(inherited + adjust * .01f, -1.f, 1.f) : 0.f;
    }
    return true;
}
inline void fm_dec(uint64_t q, uint32_t& a, uint32_t& b, uint32_t& c) {
    a = static_cast<uint32_t>((((q >> 16) & 0xffff) << 8) | (q & 0xff));
    b = static_cast<uint32_t>((((q >> 32) & 0xffff) << 8) | ((q >> 8) & 0xff));
    c = static_cast<uint32_t>(q >> 48);
}
inline uint64_t fm_enc(uint32_t a, uint32_t b, uint32_t c) {
    return (uint64_t(a >> 8) << 16) | uint64_t(a & 0xff) | (uint64_t((b >> 8) & 0xffff) << 32) |
           (uint64_t(b & 0xff) << 8) | (uint64_t(c & 0xffff) << 48);
}
inline void fm_decode_all(FmHead& h) {
    h.P.resize(size_t(h.n) * 3);
    for (uint32_t i = 0; i < h.n; ++i) {
        uint32_t a, b, c;
        fm_dec(h.orig[i], a, b, c);
        h.P[3 * i + 0] = double(h.base[2]) + double(h.step[2]) * c;
        h.P[3 * i + 1] = double(h.base[1]) + double(h.step[1]) * b;
        h.P[3 * i + 2] = double(h.base[0]) + double(h.step[0]) * a;
    }
}
inline uint64_t fm_encode(const FmHead& h, double x, double y, double z) {
    auto q = [](double v, double base, double step, double hi) {
        const double t = std::round((v - base) / step);
        return static_cast<uint32_t>(t < 0 ? 0 : t > hi ? hi : t);
    };
    return fm_enc(q(z, h.base[0], h.step[0], 16777215.0), q(y, h.base[1], h.step[1], 16777215.0),
                  q(x, h.base[2], h.step[2], 65535.0));
}
inline float fs_ss(float e0, float e1, float x)
{
    float t = (x - e0) / (e1 - e0);
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    return t * t * (3 - 2 * t);
}
struct FsLm {
    float jawRadius = 0, cheekRadius = 0;
    float eyeZ = 0, halfEyes = .0315f, noseRoom = 0;
    float tipY = 0, tipZ = 0, mZ = 0, mouthZ = 0, pogZ = 0, subZ = 0;
};
inline bool fs_landmarks(const FmHead& h, FsLm& m) {
    if (h.n < 1000 || h.P.size() != size_t(h.n) * 3) return false;
    uint32_t t = 0;
    for (uint32_t i = 1; i < h.n; ++i)
        if (h.P[3 * i + 1] < h.P[3 * t + 1]) t = i;
    m.tipY = static_cast<float>(h.P[3 * t + 1]), m.tipZ = static_cast<float>(h.P[3 * t + 2]);
    float mZ = 1e9f;
    for (uint32_t i = 0; i < h.n; ++i) {
        const float x = static_cast<float>(h.P[3 * i]), y = static_cast<float>(h.P[3 * i + 1]),
                    z = static_cast<float>(h.P[3 * i + 2]);
        if (std::fabs(x) < 0.006f && y < m.tipY + 0.035f && z < m.tipZ && z < mZ) mZ = z;
    }
    const float L = m.tipZ - mZ;
    if (!(L > 0.05f && L < 0.13f)) return false;
    m.mZ = mZ, m.mouthZ = m.tipZ - 0.43f * L, m.pogZ = m.tipZ - 0.80f * L, m.subZ = m.tipZ - 0.21f * L;
    return true;
}
inline float fs_jaw_weight(float side, float depth, float height, const FsLm& m) {
    const float front = 1 - fs_ss(0.050f, 0.100f, depth);
    const float center = 1 - fs_ss(0.024f, 0.070f, side);
    const float mouth = 1 - fs_ss(0.018f, m.mouthZ - m.mZ + 0.010f, std::fabs(height - m.mouthZ));
    return 1 - front * center * mouth;
}
inline float halfWidth(const FmHead& h, float y, float z, float span) {
    float radii[2][5]{};
    for (size_t j = 0; j < h.P.size(); j += 3) {
        const float dz = float(h.P[j + 2]) - z;
        if (std::abs(dz) >= span) continue;
        const float depth = float(h.P[j + 1]) - y, x = float(h.P[j]);
        if (depth < .029f || depth > .095f || std::abs(x) > .083f) continue;
        auto& r = radii[x < 0][std::min(4, int(2.5f * (1 + dz / span)))];
        r = std::max(r, std::abs(x));
    }
    for (auto& side : radii)
        std::sort(side, side + 5);
    float left = radii[1][2], right = radii[0][2];
    return std::abs(left - right) <= .008f ? .5f * (left + right) : 0;
}

inline float jawTravel(const Shape& s, const FsLm& m, bool fitParent) {
    const float size = .050f * s[FM_JAW_S], width = .0048f * s[FM_JAW_W];
    if (!fitParent || m.cheekRadius < .050f || m.jawRadius < .040f) return width;
    const float taper = m.jawRadius / m.cheekRadius;
    if (taper < .66f || taper > 1.10f) return width;
    const float target = m.cheekRadius * (.87f + size + .078f * s[FM_JAW_W] + .018f * s[FM_CHEEK_O]);
    return target - m.jawRadius - size * m.jawRadius;
}

inline void lower(const Shape& s, float width, const float* p, const FsLm& m, float* d) {
    const float x = p[0], side = std::abs(x), depth = p[1] - m.tipY, z = p[2];
    const float t = (z - m.mZ) / (m.tipZ - m.mZ);
    if (t <= -.42f || t >= 1.38f || depth >= .144f) return;
    const float sign = x < 0 ? -1.f : 1.f;
    const float jaw = fs_jaw_weight(side, depth, z, m) * fs_ss(-.42f, 0.f, t) * (1 - fs_ss(.100f, .144f, depth));
    const float midface = fs_ss(.58f, .85f, t) * (1 - fs_ss(.024f, .047f, side));
    const float angle = jaw * (1 - fs_ss(.36f, 1.02f, t)) * (1 - midface);
    const float length = jaw * (1 - fs_ss(.06f, .58f, t));
    const float chin =
        jaw * (1 - fs_ss(.16f, .56f, t)) * (1 - fs_ss(.014f, .046f, side)) * (1 - fs_ss(.052f, .085f, depth));
    const float scale = .050f * s[FM_JAW_S], point = .12f * s[FM_CHIN_S];
    const float pad = fs_ss(.18f, .68f, t) * (1 - fs_ss(.78f, 1.26f, t)) * fs_ss(.020f, .046f, side) *
                      (1 - fs_ss(.074f, .112f, depth));
    const float bone = fs_ss(.56f, 1.f, t) * (1 - fs_ss(1.02f, 1.38f, t)) * fs_ss(.029f, .058f, side) *
                       (1 - fs_ss(.080f, .115f, depth));
    float dx = angle * (scale * side + width * fs_ss(.015f, .051f, side));
    dx += chin * side * (point + .14f * s[FM_CHIN_W]);
    dx += pad * .0019f * s[FM_CHEEK_S] + bone * .0048f * s[FM_CHEEK_O];
    d[0] += sign * dx / std::sqrt(1.f + dx * dx / (.009f * .009f));
    d[1] += angle * (scale * (depth - .060f) - .005f * s[FM_JAW_F]) +
            chin * (point * (depth - .035f) - .0055f * s[FM_CHIN_F]) - .0038f * pad * s[FM_CHEEK_S];
    d[2] += angle * scale * (z - m.mouthZ) - .005f * length * s[FM_JAW_U] +
            chin * (point * (z - m.pogZ) + .0045f * s[FM_CHIN_U]) + .004f * bone * s[FM_CHEEK_U];
}

inline void fs_field(int f, float v, const float* p, const FsLm& m, float* d) {
    const float X = p[0], Y = p[1], Z = p[2];
    const float ax = std::fabs(X), ry = Y - m.tipY;
    auto tip = [&] {
        const float r = std::sqrt(X * X + (Z - m.tipZ) * (Z - m.tipZ));
        return (1 - fs_ss(0.006f, 0.026f, r)) * (1 - fs_ss(0.012f, 0.03f, ry));
    };
    switch (f) {
    case FM_NOSE_W:
        d[0] += X * v * fs_ss(m.subZ - 0.006f, m.subZ, Z) * (1 - fs_ss(m.tipZ + 0.004f, m.tipZ + 0.016f, Z)) *
                (1 - fs_ss(0.018f, 0.03f, ax)) * (1 - fs_ss(0.025f, 0.045f, ry));
        break;
    case FM_NOSE_L: {
        const float extension = std::min(v, m.noseRoom);
        const float weight = tip();
        d[1] -= extension * weight;
        const float side = 1 - fs_ss(.018f, .035f, ax);
        const float root = fs_ss(m.tipZ - .026f, m.tipZ - .009f, Z) * (1 - fs_ss(m.tipZ + .020f, m.tipZ + .041f, Z));
        d[1] += (v - extension) * .6f * (1 - weight) * side * root * (1 - fs_ss(.025f, .045f, ry));
        break;
    }
    case FM_NOSE_U:
        d[2] += v * tip();
        break;
    case FM_NOSE_B:
        d[1] += -v * fs_ss(m.tipZ + 0.006f, m.tipZ + 0.014f, Z) * (1 - fs_ss(m.tipZ + 0.026f, m.tipZ + 0.034f, Z)) *
                (1 - fs_ss(0.006f, 0.012f, ax)) * (1 - fs_ss(0.025f, 0.035f, ry));
        break;
    case FM_LIP_F: {
        const float w = fs_ss(m.mouthZ - 0.018f, m.mouthZ - 0.010f, Z) *
                        (1 - fs_ss(m.mouthZ + 0.008f, m.mouthZ + 0.016f, Z)) * (1 - fs_ss(0.018f, 0.028f, ax)) *
                        (1 - fs_ss(0.015f, 0.03f, ry));
        const float dz = Z - m.mouthZ;
        d[1] += -v * 0.012f * w;
        d[2] += (dz < 0   ? -1.f
                 : dz > 0 ? 1.f
                          : 0.f) *
                v * 0.008f * w * fs_ss(0.002f, 0.006f, std::fabs(dz));
        break;
    }
    case FM_MOUTH_W:
        d[0] += X * v * fs_ss(m.mouthZ - 0.02f, m.mouthZ - 0.01f, Z) *
                (1 - fs_ss(m.mouthZ + 0.01f, m.mouthZ + 0.02f, Z)) * (1 - fs_ss(0.032f, 0.045f, ax)) *
                (1 - fs_ss(0.03f, 0.05f, ry));
        break;
    }
}

inline float eyeLine(const FmHead& h, const FsLm& lm) {
    float front[25];
    std::fill_n(front, 25, .07f);
    for (size_t j = 0; j < h.P.size(); j += 3) {
        if (std::abs(h.P[j]) > .004) continue;
        float z = float(h.P[j + 2]) - lm.tipZ;
        if (z < .012f || z >= .062f) continue;
        int bin = std::min(24, int((z - .012f) * 500));
        front[bin] = std::min(front[bin], float(h.P[j + 1]) - lm.tipY);
    }
    float best = 0, offset = std::clamp((lm.tipZ - lm.mZ) * .42f, .028f, .039f);
    for (int i = 5; i <= 16; ++i) {
        if (front[i - 1] >= .06f || front[i] >= .06f || front[i + 1] >= .06f) continue;
        float y = (front[i - 1] + 2 * front[i] + front[i + 1]) * .25f;
        if (y > best && front[i - 3] < y && front[i + 3] < y) {
            offset = .013f + i * .002f;
            best = y;
        }
    }
    return lm.tipZ + offset;
}
struct EyeOffset {
    float outward, up, forward, scale;
};
inline EyeOffset eyeOffset(const Shape& s) {
    return {.0030f * s[EyeSpacing], .0026f * s[EyeHeight], -.0028f * s[SocketDepth], .075f * s[EyeSize]};
}
inline void upper(const Shape& s, const FsLm& lm, const float* p, float* d) {
    const float z = p[2] - lm.eyeZ;
    if (z <= -.030f) return;
    const float side = std::abs(p[0]), sign = p[0] < 0 ? -1.f : 1.f;
    const float depth = p[1] - lm.tipY;
    auto band = [](float v, float a, float b, float c, float e) { return fs_ss(a, b, v) * (1.f - fs_ss(c, e, v)); };
    float dx = 0, dy = 0, dz = 0;
    const float crown = fs_ss(.021f, .086f, z);
    dx += side * .055f * crown * s[SkullWidth];
    dz += .005f * fs_ss(.034f, .112f, z) * s[SkullHeight];
    dy += (depth - .077f) * .055f * crown * s[SkullDepth];
    const float front = 1.f - fs_ss(.065f, .100f, depth);
    dx += .005f * s[Temples] * fs_ss(.042f, .066f, side) * band(z, -.016f, .012f, .043f, .078f) * front;
    const float forehead = band(z, .015f, .041f, .076f, .111f) * front;
    dx += side * .089f * forehead * s[ForeheadWidth];
    dz += .006f * forehead * s[ForeheadHeight];
    dy += .008f * forehead * fs_ss(.020f, .089f, z) * s[ForeheadSlope];
    dy -= .006f * forehead * (1.f - fs_ss(.026f, .064f, side)) * s[ForeheadCurve];
    const float x = side - lm.halfEyes;
    const float brow = band(z, .005f, .016f, .025f, .042f) * front * band(side, .001f, .014f, .047f, .065f);
    dz += brow * (.0045f * s[BrowHeight] + .0037f * s[BrowTilt] * std::clamp(x / .020f, -1.f, 1.f));
    dy -= brow * .0055f * s[BrowProjection];
    dx += brow * .0038f * s[BrowSpacing] * (1.f - fs_ss(.016f, .042f, side));
    const float socket = band(side, .003f, .014f, .048f, .061f) * band(z, -.030f, -.012f, .010f, .023f) * front;
    const float rim = socket * (1.f - fs_ss(.013f, .024f, std::abs(x))) * (1.f - fs_ss(.006f, .014f, std::abs(z)));
    const auto eyes = eyeOffset(s);
    dx += socket * eyes.outward + rim * x * (eyes.scale + .105f * s[EyeWidth]);
    dy -= socket * eyes.forward + rim * .012f * eyes.scale;
    dz += socket * eyes.up + rim * (z * (eyes.scale + .205f * s[EyeOpening]) + .115f * x * s[EyeTilt]);
    d[0] += sign * std::clamp(dx, -.008f, .008f);
    d[1] += std::clamp(dy, -.008f, .008f);
    d[2] += std::clamp(dz, -.008f, .008f);
}

inline bool measure(const FmHead& h, FsLm& lm) {
    if (!fs_landmarks(h, lm)) return false;
    lm.noseRoom = std::max(0.f, lm.tipY - h.base[1] - 2 * h.step[1]);
    lm.eyeZ = eyeLine(h, lm);
    const float height = lm.tipZ - lm.mZ;
    lm.jawRadius = halfWidth(h, lm.tipY, lm.mZ + .37f * height, .13f * height);
    lm.cheekRadius = halfWidth(h, lm.tipY, lm.tipZ, .13f * height);
    return true;
}
using Points = std::vector<std::array<float, 3>>;
struct FitPoint {
    unsigned key;
    float weight;
    std::array<float, 3> neutral;
};
struct Surfaces {
    const std::vector<FitPoint>& fit;
    const Points& mother;
    const Points& father;
};
bool sculptProfile(const FmHead&, const Shape&, Words&, const FsLm&, bool fitParent);

inline bool sculpt(const FmHead& h, const Shape& s, Words& out, const FsLm* measured = nullptr,
                   bool fitParent = false, const Surfaces* surfaces = nullptr) {
    const auto [mother, father, percent] = s.geometry;
    if (mother) {
        if (!surfaces || !geometryParent(mother, false) || !geometryParent(father, true) || percent < 0 || percent > 100 ||
            surfaces->fit.size() != h.n || surfaces->mother.empty() || surfaces->mother.size() != surfaces->father.size())
            return false;
        fitParent = false;
    }
    const float mix = percent / 100.f;
    FsLm local;
    if (!measured && !measure(h, local)) return false;
    const auto& lm = measured ? *measured : local;
    bool full = std::any_of(s.begin() + legacyFeatures, s.end(), [](float v) { return v != 0; });
    const float width = jawTravel(s, lm, fitParent);
    const bool lowerActive =
        width != 0 || std::any_of(s.begin(), s.begin() + FM_NOSE_W, [](float v) { return v != 0; });
    constexpr std::array<float, legacyFeatures - FM_NOSE_W> limits = {.30f, .005f, .005f, .005f, .30f, .23f};
    out.resize(h.n);
    for (uint32_t j = 0; j < h.n; ++j) {
        auto src = h.P.data() + 3 * j;
        float p[3] = {float(src[0]), float(src[1]), float(src[2])}, d[3]{};
        if (lowerActive) lower(s, width, p, lm, d);
        for (int k = FM_NOSE_W; k < legacyFeatures; ++k)
            if (s[k]) fs_field(k, limits[k - FM_NOSE_W] * s[k], p, lm, d);
        if (full) upper(s, lm, p, d);
        if (mother) {
            const auto& fit = surfaces->fit[j];
            if (fit.key >= surfaces->mother.size()) return false;
            const auto& a = surfaces->mother[fit.key];
            const auto& b = surfaces->father[fit.key];
            for (int k = 0; k < 3; ++k)
                d[k] += fit.weight * (fit.neutral[k] + (1.f - mix) * a[k] + mix * b[k]);
        }
        if (d[1] < 0 && p[1] - lm.tipY < .030f)
            d[1] = std::max(d[1], -lm.noseRoom - .55f * std::max(0.f, p[1] - lm.tipY));
        for (int axis = 0; axis < 3; ++axis) {
            if (d[axis] == 0) continue;
            const int slot = 2 - axis;
            const double lower = h.base[slot],
                         upperBound = lower + double(h.step[slot]) * (slot == 2 ? 65535 : 16777215);
            const double space = std::max(0., d[axis] > 0 ? upperBound - src[axis] : src[axis] - lower);
            const double move = std::abs(d[axis]);
            if (move > .7 * space) {
                double tail = .3 * space;
                d[axis] = float(std::copysign(space - tail * tail / (move - .7 * space + tail), d[axis]));
            }
        }
        out[j] = fm_encode(h, src[0] + d[0], src[1] + d[1], src[2] + d[2]);
    }
    return true;
}
}
