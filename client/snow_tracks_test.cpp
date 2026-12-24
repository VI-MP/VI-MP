// The pictures of the tracks in the snow (snow_tracks.h), the insides of vehicles (snow_cabin.h) and the snow on them (snow_coats.h): no game, no Windows.
#include "snow_coats.h"
#include "snow_tracks.h"

#include <cstdio>
#include <memory>

using namespace snow_tracks;
static int g_bad = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); ++g_bad; } } while (0)

// What a card reads of a block's point (red, 0 to 31).
static int red(uint64_t b, int i) {
    const int a = static_cast<int>(b >> 11 & 31), c = static_cast<int>(b >> 27 & 31);
    switch (b >> (32 + i * 2) & 3) {
        case 0: return a;
        case 1: return c;
        case 2: return (a * 2 + c + 1) / 3;
        default: return (a + c * 2 + 1) / 3;
    }
}
static int seen(const Sheet& s, float x, float y) {
    const int i = static_cast<int>((x - s.x) / kStep), j = static_cast<int>((y - s.y) / kStep);
    return red(s.packed()[size_t(kBlocks - 1 - j / 4) * kBlocks + i / 4], (3 - j % 4) * 4 + i % 4);  // its first row is the north edge
}

struct Point { int red, green, blue; };
static Point point(const Near& s, float x, float y, int by = 0) {  // `by` points farther east
    const int i = static_cast<int>((x - s.x) / kStep) + by, j = static_cast<int>((s.y + kSpan - y) / kStep);
    const uint16_t c = s.points()[size_t(j) * kSide + i];
    return {c >> 11, c >> 5 & 63, c & 31};
}

static void pressed() {
    auto own = std::make_unique<Near>();
    Near& s = *own;
    s.line(0, 0, 1, 1, 0.13f, 3.f);
    CHECK(s.empty() && !s.dirty);
    s.around(-2850.f, -6338.f);
    CHECK(s.dirty && s.points().size() == size_t{kSide} * kSide);
    for (uint16_t c : s.points()) if (c != kAllSnow) { CHECK(false); break; }
    // A foot to the north of the middle: a dent there and none to the south, with the ground's height about it.
    s.dirty = false;
    s.line(-2850, -6330, -2849.8f, -6330, 0.06f, 3.f);
    CHECK(s.dirty && point(s, -2849.9f, -6330).red < 20 && point(s, -2849.9f, -6346).red == 31 && point(s, -2849.9f, -6329).red == 31);
    CHECK(point(s, -2849.9f, -6330).blue == 15 && point(s, -2849.9f, -6330).green == static_cast<int>(3 / 0.375f + 6300.5f) % 63);
    // A wheel rolls to the north-east: its points say so, and which side of the tyre they are on.
    const float d = std::sqrt(0.5f);
    Rolls way;
    for (int k = 0; k < 100; ++k) {
        const float ax = -2860 + k * 0.1f * d, ay = -6345 + k * 0.1f * d, bx = ax + 0.1f * d, by = ay + 0.1f * d;
        way.turn(ax, ay, bx, by);
        const Near::Tyre tyre{way.at(ax, ay), way.at(bx, by), 0};
        CHECK(std::fabs(tyre.to - tyre.from - 0.1) < 1e-2);
        s.line(ax, ay, bx, by, 0.13f, 3.f, &tyre);
    }
    int ways = 0, sides = 0;
    for (int j = 0; j < kSide; ++j)
        for (int i = 0; i < kSide; ++i) {
            const uint16_t c = s.points()[size_t(j) * kSide + i];
            const float px = s.x + (i + 0.5f) * kStep, py = s.y + kSpan - (j + 0.5f) * kStep;
            const float on = (px + 2860) * d + (py + 6345) * d, left = (py + 6345) * d - (px + 2860) * d;
            if (on < 1 || on > 9 || std::fabs(left) > 0.27f) continue;
            const bool there = std::fabs(left) < 0.2f;
            if (there) CHECK((c >> 11) < 31);
            if (c >> 11 == 31 || (i % 4 == 0 && j % 4 == 0)) continue;  // the block's first point keeps its height
            const int blue = c & 31;
            CHECK(blue >= 16);
            const int says = (blue - 16) << 6 | (c >> 5 & 63);
            if ((i + j) % 2 == 0) {
                ++ways;
                CHECK(says / 12 == 10);  // an eighth of a turn, of 80
            } else {
                ++sides;
                CHECK(std::fabs((says / 5 / 191.f * 2 - 1) * 0.28f - left) < 0.004f && says % 5 == 2);
            }
        }
    CHECK(ways > 100 && sides > 100);
    // The camera moves on: all stays in its place, and the chessboard too.
    const Point was[2] = {point(s, -2857, -6342), point(s, -2857, -6342, 1)};
    for (float to : {-2830.f, -2870.f, -2850.f}) {
        s.around(to, to - 3488.f);
        const Point is[2] = {point(s, -2857, -6342), point(s, -2857, -6342, 1)};
        for (int k = 0; k < 2; ++k) CHECK(is[k].red == was[k].red && is[k].green == was[k].green && is[k].blue == was[k].blue);
        CHECK(point(s, -2849.9f, -6330).red < 20 && std::fabs(s.x + kSpan / 2 - to) < kNearLoose);
    }
    // Back over it: the pattern goes the other way, along the same line.
    const double before = way.ux;
    way.turn(-2850, -6335, -2850.1, -6335.1);
    CHECK(std::fabs(way.ux - before) < 0.01 && way.at(-2850.1, -6335.1) < way.at(-2850, -6335));
    // Snow fills it up, and nothing is left, not even the heights.
    int calls = 0;
    for (; calls < 20000 && s.dirty; ++calls) { if (calls % 320 == 0) s.dirty = false; s.fill(1); }
    for (int i = 0; i < 64; ++i) s.fill(255);
    for (uint16_t c : s.points()) if (c != kAllSnow) { CHECK(false); break; }
    s.line(NAN, 0, 1, 1, 0.1f, 0);
    s.line(1e30f, 0, 1, 1, 0.1f, 0);
    s.line(-2850, -6338, -2850, -6337, 0.1f, INFINITY);
    s.line(-2850, -6338, -2850, -6338, 0.1f, 0);  // on the spot
    s.around(5000.f, 5000.f);
    for (uint16_t c : s.points()) if (c != kAllSnow) { CHECK(false); break; }
}

// A vehicle 4.6 m long from its back to its front, as high as this at each part of a metre.
static const snow_cabin::Box kCar{{-0.9f, -2.3f, -0.6f}, {0.9f, 2.3f, 0.9f}};
template <class High> static bool cabin(High high, snow_cabin::Cabin& c) {
    float top[snow_cabin::kProbes];
    for (int i = 0; i < snow_cabin::kProbes; ++i) top[i] = high(snow_cabin::along(kCar, i));
    return snow_cabin::cabinOf(kCar, top, c);
}

static void cabins() {
    using namespace snow_cabin;
    Cabin c;
    const auto in = [&](float x, float y, float z) {
        bool is = x > c.lo && x < c.hi;
        for (const auto& p : c.plane) is &= p.along * y + p.up * z + p.off <= 0;
        return is;
    };
    const auto ramp = [](float y, float a, float b, float from, float to) { return from + (to - from) * std::clamp((y - a) / (b - a), 0.f, 1.f); };
    // A saloon: trunk to -1.5, rear window to -0.9, roof to 0.3, windscreen to 1.0, a hood that falls to the front.
    const auto saloon = [&](float y) { return y < 0 ? ramp(y, -1.5f, -0.9f, 0.35f, 0.8f) : y < 1 ? ramp(y, 0.3f, 1.f, 0.8f, 0.4f) : ramp(y, 1.f, 2.3f, 0.4f, 0.25f); };
    const auto outside = [&](auto high) {  // nothing of what the sky sees is inside
        for (int i = 0; i < 200; ++i) {
            const float y = -2.29f + i * 0.023f;
            if (in(0, y, high(y) - 0.01f)) return false;
        }
        return true;
    };
    CHECK(cabin(saloon, c) && outside(saloon));
    CHECK(in(0, 0.75f, 0.33f) && in(0.4f, 0, 0) && in(-0.4f, -0.8f, 0.1f) && in(0, -1.2f, 0.3f) && in(0, 0.5f, -0.4f));  // dash, seats, shelf, floor
    CHECK(!in(0, 1.2f, 0.3f) && !in(0, 2.2f, 0.f) && !in(0, -1.9f, 0.3f) && !in(0.89f, 0, 0));
    // The same with a hole in the roof, and with a rack on it: still closed, and the same.
    const auto open = [&](float y) { return y > -0.5f && y < 0.2f ? 0.05f : saloon(y); };
    CHECK(cabin(open, c) && in(0, 0.75f, 0.33f) && in(0.4f, 0, 0) && in(0, -1.2f, 0.25f) && outside(saloon));
    const auto rack = [&](float y) { return std::fabs(y + 0.6f) < 0.06f || std::fabs(y - 0.1f) < 0.06f ? 0.95f : saloon(y); };
    CHECK(cabin(rack, c) && in(0, 0.75f, 0.33f) && outside(saloon));
    // Glass the probes go through: the dash and the shelf are seen, and still inside.
    const auto glass = [&](float y) { return y > 0.3f && y < 1.f ? 0.3f : y < -0.9f && y > -1.5f ? 0.25f : saloon(y); };
    CHECK(cabin(glass, c) && in(0, 0.7f, 0.29f) && in(0, -1.05f, 0.24f) && !in(0, 1.3f, 0.35f) && !in(0, -1.8f, 0.34f));
    // A van, up to its ends; a pickup: the bed behind the cab is outside.
    CHECK(cabin([](float) { return 0.85f; }, c) && in(0, 2.0f, 0.2f) && in(0, -2.0f, 0.5f) && !in(0, 0, 0.84f));
    CHECK(cabin([&](float y) { return y < -0.6f ? -0.1f : saloon(y); }, c) && in(0, -0.4f, 0) && !in(0, -1.f, -0.11f) && in(0, 0.75f, 0.33f));
    // As most are, by the box: seats and dash inside, hood and trunk not.
    c = usual(kCar);
    CHECK(in(0, 0, 0.2f) && in(0, 0.7f, 0.3f) && !in(0, 1.6f, 0.3f) && !in(0, -2.f, 0.3f) && !in(0, 0, 0.85f));
    // No roof to be seen: only the frame of the windscreen is up there; nothing was hit; a bike.
    CHECK(!cabin([](float y) { return y > 0.5f && y < 0.9f ? 0.7f : y > 0.9f ? 0.3f : 0.1f; }, c));
    CHECK(!cabin([](float) { return kNothing; }, c));
    float top[kProbes];
    std::fill(top, top + kProbes, 0.8f);
    CHECK(!cabinOf(Box{{-0.4f, -1.f, -0.5f}, {0.4f, 1.f, 0.9f}}, top, c));
    // What the pass is told, for one that stands turned and leans far from the middle of the map, says the same.
    CHECK(cabin(saloon, c));
    const float a = 0.7f, l = 0.2f, ca = std::cos(a), sa = std::sin(a), cl = std::cos(l), sl = std::sin(l);
    const float right[3] = {ca, sa, 0}, ahead[3] = {-sa * cl, ca * cl, sl}, up[3] = {sa * sl, -ca * sl, cl}, at[3] = {-2850, -6338, 3};
    float r[16];
    rows(c, right, ahead, up, at, r);
    int inside = 0;
    for (int i = 0; i < 4000; ++i) {
        const float x = (i % 20 - 9.5f) * 0.11f, y = (i / 20 % 20 - 9.5f) * 0.24f, z = (i / 400 - 4.5f) * 0.18f;
        float v[4];
        for (int n = 0; n < 4; ++n) {
            v[n] = r[n * 4 + 3];
            for (int k = 0; k < 3; ++k) v[n] += r[n * 4 + k] * (at[k] + right[k] * x + ahead[k] * y + up[k] * z);
        }
        const float most = std::max({std::fabs(v[0]), v[1], v[2], v[3]});
        if (std::fabs(most - 1) < 0.01f) continue;
        CHECK((most <= 1) == in(x, y, z));
        inside += most <= 1;
    }
    CHECK(inside > 500);
}

static float unword(uint16_t w, float lo, float hi) { return lo + w * (hi - lo) / 65535.f; }

static void coats() {
    using namespace snow_coats;
    Coats all;
    const float camera[3] = {0, 0, 5};
    uint64_t now = 1000;
    const auto go = [&](float speed, float seconds, bool snowing) {
        for (int i = 0; i < seconds * 50; ++i) {
            now += 20;
            for (Coat& c : all.all) {
                Pose p = c.is;
                if (c.begun) p.y += speed * 0.02f;
                c.look(p, now);
            }
            all.step(0.02f, snowing, camera, now);
        }
    };
    all.all.emplace_back();
    Coat* c = &all.all.back();
    c->entity = 7, c->id = 0x123, c->box = kCar;
    c->is = Pose{0, 0, kPi / 2, 0, 0, 1};
    // One that stands has all of its snow and no record; one that drives loses it, at 50 km/h in about a minute.
    go(0, 5, true);
    CHECK(!c->own() && all.shown.empty() && c->left == 1);
    go(4, 5, true);
    CHECK(c->own() && all.shown.size() == 1 && c->left == 1 && c->keeps == 1);
    go(14, 20, true);
    CHECK(c->left > 0.5f && c->left < 0.7f);
    go(14, 40, true);
    CHECK(c->left < 0.01f && c->fresh == 0);
    // It gathers again where it stands, all of it in four minutes, and then it is as all others.
    go(0, 120, true);
    CHECK(c->left > 0.45f && c->left < 0.55f && c->own());
    go(0, 130, false);
    CHECK(c->left < 0.55f);
    go(0, 400, true);
    CHECK(c->left == 1 && c->gone == 0);
    // Seen on its way the first time: less.
    now += 5000;
    all.all.clear();
    all.all.emplace_back();
    c = &all.all.back();
    c->entity = 8, c->id = 0x456, c->box = kCar;
    c->is = Pose{10, -20, kPi / 2, 0.1f, -0.05f, 1};
    go(12, 0.5f, true);
    CHECK(c->left < 0.3f && c->ground == 0);
    // The picture: its number under it, and its record in the first rows, in one that has a wheel's track there.
    auto own = std::make_unique<Near>();
    own->around(0, 0);
    own->line(10, c->is.y - 6, 10, c->is.y + 6, 0.13f, 0);
    std::vector<uint16_t> points = own->points();
    all.put(points, own->x, own->y);
    const auto at = [&](float x, float y) { return points[size_t((own->y + kSpan - y) / kStep) * kSide + size_t((x - own->x) / kStep)]; };
    CHECK((at(10.6f, c->is.y) & 31) == 0 && (at(9.3f, c->is.y + 2) & 31) == 0 && at(10.6f, c->is.y + 12) == kAllSnow && at(13.f, c->is.y) == kAllSnow);
    int first = 0;
    for (int v = 4; v < kSide; v += 4)
        for (int u = 0; u < kSide; u += 4) first += (points[size_t(v) * kSide + u] >> 11) < 31 && (points[size_t(v) * kSide + u] & 31) == 16;
    CHECK(first > 10);  // pressed snow under it: its number and 16 more
    const auto word = [&](int n) { return points[n / 2 * 4 + n % 2]; };
    CHECK(std::fabs(own->x + unword(word(7), 0, kSpan) - 10) < 0.01f && std::fabs(own->y + kSpan - unword(word(8), 0, kSpan) - c->is.y) < 0.01f);
    CHECK(std::fabs(unword(word(2), 0, 1) - c->gone) < 1e-3f && std::fabs(unword(word(3), -1, 1)) < 1e-3f && std::fabs(unword(word(4), -1, 1) - 1) < 1e-3f);
    CHECK(std::fabs(unword(word(5), -1, 1) - 0.1f) < 1e-3f && std::fabs(unword(word(10), -80, 80) - 12) < 0.3f && std::fabs(unword(word(15), -200, 1100) - 1) < 0.02f);
    // How it stands, there and back: what the frame is told turns a place on it to where that place was.
    const float right[3] = {0.96f, 0.28f, 0}, ahead[3] = {-0.28f, 0.96f, 0}, where[3] = {5, 6, 7};
    const Pose p = poseOf(kCar, right, ahead, where);
    const Axes a = axesOf(p);
    for (int i = 0; i < 3; ++i) CHECK(std::fabs(a.right[i] - right[i]) < 1e-4f && std::fabs(a.ahead[i] - ahead[i]) < 1e-4f);
    float s[16];
    Pose laid{100, 200, kPi / 2, 0, 0, 3};
    says(p, laid, 0.5f, s);
    const float on[3] = {ahead[0] * 2 + right[0], ahead[1] * 2 + right[1], 0};  // 2 m ahead of its middle, 1 m to the right
    CHECK(std::fabs(s[0] * on[0] + s[1] * on[1] + s[2] * on[2] + s[3] - 101) < 1e-3f && std::fabs(s[4] * on[0] + s[5] * on[1] + s[6] * on[2] + s[7] - 202) < 1e-3f);
    CHECK(s[8] == p.x && s[9] == p.y && s[10] == p.z && s[11] == 0.5f && s[13] != 0);
}

int main() {
    auto own = std::make_unique<Sheet>();
    Sheet& s = *own;
    s.line(0, 0, 1, 1, 0.13f, kRolled);  // before there is a picture: nothing
    CHECK(s.empty() && !s.dirty);
    s.around(-2850.f, -6338.f);
    CHECK(s.dirty && s.packed().size() == size_t{kBlocks} * kBlocks);
    CHECK(s.x < -2850 - kSpan / 2 + 3 && s.x > -2850 - kSpan / 2 - 3);
    for (uint64_t b : s.packed()) if (b != kWhite) { CHECK(false); break; }
    // A wheel: bare in its line, all the snow beside it, no more blue or green gone.
    s.dirty = false;
    s.line(-2860, -6340, -2840, -6335, 0.13f, kRolled);
    CHECK(s.dirty && s.at(-2850, -6337.5f) == kRolled && s.at(-2850, -6336.9f) == 255 && s.at(-2850, -6338.1f) == 255);
    CHECK(seen(s, -2850, -6337.5f) <= 17 && seen(s, -2850, -6336.5f) == 31);
    for (uint64_t b : s.packed()) if ((b & 0x7FF) != 0x7FF || (b >> 16 & 0x7FF) != 0x7FF) { CHECK(false); break; }
    // However many roll there, the snow stays.
    for (int i = 0; i < 40; ++i) s.line(-2860, -6340, -2840, -6335, 0.13f, kRolled);
    CHECK(s.at(-2850, -6337.5f) == kRolled);
    // The camera moves on: the track stays where it is, a little to all sides, and a new one far off.
    for (float to : {-2830.f, -2870.f, -2850.f}) {
        s.around(to, to - 3488.f);
        CHECK(std::fabs(s.x + kSpan / 2 - to) < kLoose && s.at(-2850, -6337.5f) == kRolled && s.at(-2850, -6336.5f) == 255);
        CHECK(seen(s, -2850, -6337.5f) <= 17);
    }
    s.line(s.x, s.y + 60, s.x + 0.5f, s.y + 60, 0.2f, kRolled);
    CHECK(seen(s, s.x + 0.2f, s.y + 60) == 31);  // ends at the edge, or the game would draw it on for ever
    // Snow fills it up.
    int calls = 0;
    while (s.at(-2850, -6337.5f) < 255 && calls < 100000) s.fill(1), ++calls;
    CHECK(calls >= 126 * 32 && calls <= 129 * 32);
    for (int i = 0; i < 32; ++i) s.fill(255);
    for (uint64_t b : s.packed()) if (b != kWhite) { CHECK(false); break; }
    s.dirty = false;
    for (int i = 0; i < 32; ++i) s.fill(5);
    CHECK(!s.dirty);
    s.around(5000.f, 5000.f);
    CHECK(s.at(5000, 5000) == 255);
    s.line(NAN, 0, 1, 1, 0.1f, 0);
    s.line(1e30f, 0, 1, 1, 0.1f, 0);
    pressed();
    cabins();
    coats();
    // Somebody walks: prints in turns to the left and the right, and none when he stands, is put elsewhere or rides.
    Walker w;
    float p[4];
    int prints = 0;
    float sides = 0;
    for (int i = 0; i < 300; ++i)
        if (w.step(100 + i * 0.05f, 50, 0.033f, p)) {
            ++prints;
            sides += p[1] - 50;
            CHECK(p[2] > p[0] && std::fabs(std::fabs(p[1] - 50) - 0.1f) < 1e-3f);
        }
    CHECK(prints >= 18 && prints <= 24 && std::fabs(sides) < 0.11f);
    w.step(115, 50, 0.033f, p);
    for (int i = 0; i < 100; ++i) CHECK(!w.step(115, 50, 0.033f, p));
    CHECK(!w.step(300, 50, 0.033f, p));
    for (int i = 0; i < 50; ++i) CHECK(!w.step(300 + i * 0.6f, 50, 0.033f, p));
    if (g_bad) std::printf("snow_tracks_test: %d FAILED\n", g_bad);
    else std::printf("snow_tracks_test: ok\n");
    return g_bad ? 1 : 0;
}
