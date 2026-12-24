// Tracks in the snow: two square pictures of the snow around the camera, where wheels roll and feet step, filled up again
// with time. The game's snow pass takes them (native_snow.cpp): Near for the ground up to 50 m, where the snow is pressed
// down and still there, and Sheet as its ground texture farther off, where a track is a little less snow. Only the pictures
// are here: no game, no Windows (snow_tracks_test.cpp runs anywhere).
//
// What the snow pass, as snow_shader.h rebuilds it, reads in the two pictures is ported from Dynamic Weather & Seasons,
// src/snow/tracks.rs, commit de89393, https://github.com/kGierek/dynamic-weather-seasons, by lagman-kgierek,
// GPL-3.0-or-later. Changed: C++, points filled up with time in place of lines kept and drawn anew, and rolling wheels only
// press the snow.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace snow_tracks {

constexpr int kSide = 1024, kBlocks = kSide / 4;   // points and 4 x 4 blocks on a side
constexpr float kStep = 0.1171875f;               // m a point: 120 m on a side
constexpr float kSpan = kSide * kStep;
constexpr int kMoveBy = 8;                         // blocks: the picture moves on by whole pieces of them
constexpr float kLoose = 12.f;                     // m the camera may be from its middle
constexpr int kEdge = 12;                          // blocks at the edge over which tracks end
constexpr uint64_t kWhite = 0xFFFFFFFFull;         // a block with all the snow (BC1)
// Under a cover of 0.3 there is no snow, from 0.5 on all of it: with just that the pass draws it as pressed.
constexpr uint8_t kRolled = 128;
constexpr float kSoft = 0.2f;                      // m over which a track's side rises

class Sheet {
public:
    // South-west corner (m).
    float x = 0, y = 0;
    bool dirty = false;

    // Around the camera. What is still inside keeps its tracks.
    void around(float cx, float cy) {
        const float grid = kMoveBy * 4 * kStep;
        if (!cover_.empty() && std::fabs(cx - x - kSpan / 2) < kLoose && std::fabs(cy - y - kSpan / 2) < kLoose) return;
        const float nx = std::floor((cx - kSpan / 2) / grid + 0.5f) * grid, ny = std::floor((cy - kSpan / 2) / grid + 0.5f) * grid;
        if (cover_.empty()) {
            cover_.assign(size_t{kSide} * kSide, 255);
            packed_.assign(size_t{kBlocks} * kBlocks, kWhite);
        } else {
            const int dx = static_cast<int>(std::lround((nx - x) / kStep)), dy = static_cast<int>(std::lround((ny - y) / kStep));
            shift(dx, dy);
        }
        x = nx;
        y = ny;
        for (int by = 0; by < kBlocks; ++by)
            for (int bx = 0; bx < kBlocks; ++bx) pack(bx, by);
        dirty = true;
    }

    // From a to b (m), `half` as wide: down to `to`.
    void line(float ax, float ay, float bx, float by, float half, uint8_t to) {
        if (cover_.empty()) return;
        ax = (ax - x) / kStep, ay = (ay - y) / kStep, bx = (bx - x) / kStep, by = (by - y) / kStep;
        const float h = half / kStep, soft = kSoft / kStep, out = h + soft;
        if (!(std::fabs(ax) < 1e5f && std::fabs(ay) < 1e5f && std::fabs(bx) < 1e5f && std::fabs(by) < 1e5f)) return;
        const int x0 = std::max(0, static_cast<int>(std::min(ax, bx) - out)), x1 = std::min(kSide - 1, static_cast<int>(std::max(ax, bx) + out));
        const int y0 = std::max(0, static_cast<int>(std::min(ay, by) - out)), y1 = std::min(kSide - 1, static_cast<int>(std::max(ay, by) + out));
        if (x0 > x1 || y0 > y1) return;
        const float dx = bx - ax, dy = by - ay, long2 = dx * dx + dy * dy;
        for (int py = y0; py <= y1; ++py)
            for (int px = x0; px <= x1; ++px) {
                const float qx = px + 0.5f - ax, qy = py + 0.5f - ay;
                const float t = long2 > 0 ? std::clamp((qx * dx + qy * dy) / long2, 0.f, 1.f) : 0.f;
                const float d = std::hypot(qx - t * dx, qy - t * dy);
                const float in = std::clamp((out - d) / soft, 0.f, 1.f);
                if (in <= 0.f) continue;
                uint8_t& c = cover_[size_t(py) * kSide + px];
                const uint8_t low = static_cast<uint8_t>(255 - (255 - to) * in);
                if (c > low) c = low;
            }
        for (int by2 = y0 / 4; by2 <= y1 / 4; ++by2)
            for (int bx2 = x0 / 4; bx2 <= x1 / 4; ++bx2) pack(bx2, by2);
        dirty = true;
    }

    // Snow comes back: a 32nd of the picture at a call, `by` at each point.
    void fill(int by) {
        if (cover_.empty()) return;
        const int rows = kBlocks / 32;
        for (int by2 = row_; by2 < row_ + rows; ++by2)
            for (int bx = 0; bx < kBlocks; ++bx) {
                bool any = false;
                for (int k = 0; k < 4; ++k) {
                    uint8_t* p = &cover_[size_t(by2 * 4 + k) * kSide + bx * 4];
                    uint32_t v;
                    std::memcpy(&v, p, 4);
                    if (v == 0xFFFFFFFFu) continue;
                    for (int i = 0; i < 4; ++i) p[i] = static_cast<uint8_t>(std::min(255, p[i] + by));
                    any = true;
                }
                if (!any) continue;
                const uint64_t was = block(bx, by2);
                pack(bx, by2);
                dirty |= block(bx, by2) != was;
            }
        row_ = (row_ + rows) % kBlocks;
    }

    void clear() {
        cover_.clear();
        packed_.clear();
        dirty = false;
    }
    bool empty() const { return cover_.empty(); }
    const std::vector<uint64_t>& packed() const { return packed_; }
    uint8_t at(float px, float py) const {  // for the test
        const int i = static_cast<int>((px - x) / kStep), j = static_cast<int>((py - y) / kStep);
        return i < 0 || j < 0 || i >= kSide || j >= kSide || cover_.empty() ? 255 : cover_[size_t(j) * kSide + i];
    }

private:
    // Points are kept from the south up; the picture's first row is its north edge.
    uint64_t& block(int bx, int by) { return packed_[size_t(kBlocks - 1 - by) * kBlocks + bx]; }
    void shift(int dx, int dy) {
        if (std::abs(dx) >= kSide || std::abs(dy) >= kSide) {
            std::fill(cover_.begin(), cover_.end(), uint8_t{255});
            return;
        }
        for (int n = 0; n < kSide; ++n) {
            const int to = dy >= 0 ? n : kSide - 1 - n, from = to + dy;  // from the side it comes from
            uint8_t* row = &cover_[size_t(to) * kSide];
            if (from < 0 || from >= kSide) {
                std::memset(row, 255, kSide);
                continue;
            }
            const uint8_t* old = &cover_[size_t(from) * kSide];
            const int keep = kSide - std::abs(dx);
            std::memmove(row + std::max(0, -dx), old + std::max(0, dx), keep);
            std::memset(dx >= 0 ? row + keep : row, 255, kSide - keep);
        }
    }
    // Two reds and the two between them; all the green and all the blue: snow on what is not ground stays.
    void pack(int bx, int by) {
        uint8_t p[16], most = 0, least = 255;
        const int edge = std::min({bx, by, kBlocks - 1 - bx, kBlocks - 1 - by});
        const int thin = edge < kEdge ? 255 * (kEdge - edge) / kEdge : 0;
        for (int j = 0; j < 4; ++j)
            for (int i = 0; i < 4; ++i) {
                const int c = cover_[size_t(by * 4 + j) * kSide + bx * 4 + i];
                const uint8_t v = static_cast<uint8_t>(std::max(c, thin));
                p[(3 - j) * 4 + i] = v;
                most = std::max(most, v);
                least = std::min(least, v);
            }
        const auto colour = [](uint8_t v) { return static_cast<uint64_t>((v * 31 + 127) / 255) << 11 | 0x7FF; };
        const uint64_t a = colour(most), b = colour(least);
        uint64_t out = a | b << 16;
        if (a != b) {
            const int wide = most - least;
            for (int i = 0; i < 16; ++i) {
                const int v = (p[i] - least) * 3 + wide / 2, step = (v >= wide) + (v >= wide * 2) + (v >= wide * 3);
                static const uint64_t which[4] = {1, 3, 2, 0};
                out |= which[step] << (32 + i * 2);
            }
        }
        block(bx, by) = out;
    }

    std::vector<uint8_t> cover_;     // 255: all the snow
    std::vector<uint64_t> packed_;
    int row_ = 0;
};

// The picture for near the camera, with a colour for each point (5 bits of red, 6 of green, 5 of blue), its first row the
// north edge. Where the snow is pressed the red says how far in from the edge a point is, and in a wheel's dent the green
// and the blue say how its tyre lay, in turns as on a chessboard: the pass draws the dent and the tyre's pattern from that.
constexpr float kPress = 0.25f;                     // m over which a dent goes from none (0.125 outside its edge) to all of it
constexpr float kLeastPress = 0.055f;               // m: half the width of the least that is seen
constexpr float kPattern = 0.07f;                   // m after which a tyre's pattern repeats
constexpr float kNearLoose = 6.f;                   // m the camera may be from its middle
constexpr float kNearFull = 35.f, kNearEnd = 50.f;  // m from the camera: used in full up to there, and not at all from there
constexpr uint16_t kAllSnow = 0xFFFF;

class Near {
public:
    // South-west corner (m).
    float x = 0, y = 0;
    bool dirty = false;

    void around(float cx, float cy) {
        if (!fine_.empty() && std::fabs(cx - x - kSpan / 2) < kNearLoose && std::fabs(cy - y - kSpan / 2) < kNearLoose) return;
        // By whole blocks: the first point of each has the height, and the chessboard stays.
        const float grid = 4 * kStep;
        const float nx = std::floor((cx - kSpan / 2) / grid + 0.5f) * grid, ny = std::floor((cy - kSpan / 2) / grid + 0.5f) * grid;
        const int dx = static_cast<int>(std::lround((nx - x) / kStep)), dy = static_cast<int>(std::lround((y - ny) / kStep));
        if (fine_.empty() || std::abs(dx) >= kSide || std::abs(dy) >= kSide) {
            fine_.assign(size_t{kSide} * kSide, kAllSnow);
            press_.assign(size_t{kSide} * kSide, 255);
            tread_.assign(size_t{kSide} * kSide, kSmooth);
            high_.assign(size_t{kBlocks} * kBlocks, kNoHeight);
        } else {
            shift(fine_, kSide, dx, dy, kAllSnow);
            shift(press_, kSide, dx, dy, uint8_t{255});
            shift(tread_, kSide, dx, dy, kSmooth);
            shift(high_, kBlocks, dx / 4, dy / 4, kNoHeight);
        }
        x = nx;
        y = ny;
        dirty = true;
    }

    // How a tyre lies along a line: how far its pattern has come at both ends (m, on and on), and how many of its vehicle's
    // wheels went there before it.
    struct Tyre { double from, to; int behind; };

    // Snow pressed down from a to b (m), `half` as wide, at the height z.
    void line(float ax, float ay, float bx, float by, float half, float z, const Tyre* tyre = nullptr) {
        if (fine_.empty() || !(half > 0.f && half < 2.f) || !std::isfinite(z) || !(std::fabs(z) < 2000.f)) return;
        const float north = y + kSpan;
        const float px = (ax - x) / kStep - 0.5f, py = (north - ay) / kStep - 0.5f, qx = (bx - x) / kStep - 0.5f, qy = (north - by) / kStep - 0.5f;
        if (!(std::fabs(px) < 1e5f && std::fabs(py) < 1e5f && std::fabs(qx) < 1e5f && std::fabs(qy) < 1e5f)) return;
        half = std::max(half, kLeastPress);
        const float reach = (half + kPress / 2) / kStep, away = reach + 3.7f;  // the pass looks a point and a half farther, at whole blocks
        const int x0 = std::max(0, static_cast<int>(std::floor(std::min(px, qx) - away))) / 4, x1 = std::min(kSide - 1, static_cast<int>(std::max(px, qx) + away)) / 4;
        const int y0 = std::max(0, static_cast<int>(std::floor(std::min(py, qy) - away))) / 4, y1 = std::min(kSide - 1, static_cast<int>(std::max(py, qy) + away)) / 4;
        const float dx = qx - px, dy = qy - py, long2 = dx * dx + dy * dy;
        const auto off = [&](float u, float v) {
            const float t = long2 > 0 ? std::clamp(((u - px) * dx + (v - py) * dy) / long2, 0.f, 1.f) : 0.f;
            return std::hypot(u - px - t * dx, v - py - t * dy);
        };
        // The tyre goes by the ground alone, so its points say the same wherever the picture is.
        const double ex = double(bx) - ax, ey = double(by) - ay, lng = std::hypot(ex, ey);
        const bool lies = tyre && lng > 1e-4 && tyre->to != tyre->from;
        const double pace = lies ? (tyre->to - tyre->from) / lng : 0, sign = pace < 0 ? -1 : 1;
        const double ux = lies ? ex / lng * sign : 0, uy = lies ? ey / lng * sign : 0;
        const int turn = (static_cast<int>(std::lround(std::atan2(uy, ux) / 6.283185307179586 * 80)) + 80) % 80;
        const int wide = std::clamp(static_cast<int>(std::lround((half - 0.08f) / 0.03f)), 0, 4);
        const uint8_t high = static_cast<uint8_t>(static_cast<int>(z / 0.375f + 6300.5f) % 63);
        for (int bv = y0; bv <= y1; ++bv)
            for (int bu = x0; bu <= x1; ++bu) {
                if (off(bu * 4 + 1.5f, bv * 4 + 1.5f) >= away) continue;
                uint8_t& had = high_[size_t(bv) * kBlocks + bu];
                bool other = had != high;
                had = high;
                for (int v = bv * 4; v < bv * 4 + 4; ++v)
                    for (int u = bu * 4; u < bu * 4 + 4; ++u) {
                        const float d = off(float(u), float(v));
                        if (d >= reach) continue;
                        const size_t i = size_t(v) * kSide + u;
                        const uint8_t deep = static_cast<uint8_t>(255 - std::clamp(0.5f - (d * kStep - half) / kPress, 0.f, 1.f) * 255.f);
                        if (deep == 255) continue;
                        if (press_[i] > deep) press_[i] = deep, other = true;
                        if (!lies) continue;
                        const double gx = x + (u + 0.5) * kStep - ax, gy = north - (v + 0.5) * kStep - ay;
                        int says;
                        if ((u + v) % 2 == 0) {
                            const double come = (tyre->from + (gx * ux + gy * uy) * std::fabs(pace)) / kPattern;
                            says = turn * 12 + static_cast<int>(std::lround((come - std::floor(come)) * 12)) % 12;
                        } else {
                            const double left = (gy * ux - gx * uy) / 0.28;
                            says = std::clamp(static_cast<int>(std::lround((left + 1) * 0.5 * 191)), 0, 191) * 5 + wide;
                        }
                        // Of two wheels side by side the first has all of its print.
                        const uint32_t to = uint32_t(std::clamp(tyre->behind, 0, 15)) << 24 | uint32_t{deep} << 16 | uint32_t(says & 63) << 5 | uint32_t(kEven + 1 + (says >> 6));
                        if (tread_[i] > to) tread_[i] = to, other = true;
                    }
                if (other) dirty |= colour(bu, bv);
            }
    }

    // Snow comes back: a 32nd of the picture at a call, `by` at each point.
    void fill(int by) {
        if (fine_.empty()) return;
        const int rows = kBlocks / 32;
        for (int bv = row_; bv < row_ + rows; ++bv)
            for (int bu = 0; bu < kBlocks; ++bu) {
                if (high_[size_t(bv) * kBlocks + bu] == kNoHeight) continue;  // nothing was ever here
                bool any = false;
                for (int k = 0; k < 16; ++k) {
                    const size_t i = size_t(bv * 4 + k / 4) * kSide + bu * 4 + k % 4;
                    if (press_[i] == 255) continue;
                    press_[i] = static_cast<uint8_t>(std::min(255, press_[i] + by));
                    if (press_[i] == 255) tread_[i] = kSmooth;
                    any = true;
                }
                if (!any && clear(bu, bv)) high_[size_t(bv) * kBlocks + bu] = kNoHeight, any = true;
                if (any) dirty |= colour(bu, bv);
            }
        row_ = (row_ + rows) % kBlocks;
    }

    void clear() {
        fine_.clear();
        dirty = false;
    }
    bool empty() const { return fine_.empty(); }
    const std::vector<uint16_t>& points() const { return fine_; }

private:
    static constexpr uint32_t kSmooth = UINT32_MAX;
    static constexpr uint8_t kNoHeight = 63;
    static constexpr int kEven = 15;  // the blue of a pressed point where no tyre was

    // No track in a block or beside it: its height is not needed any more.
    bool clear(int bu, int bv) const {
        for (int v = std::max(0, bv * 4 - 4); v < std::min(kSide, bv * 4 + 8); ++v)
            for (int u = std::max(0, bu * 4 - 4); u < std::min(kSide, bu * 4 + 8); ++u)
                if (press_[size_t(v) * kSide + u] != 255) return false;
        return true;
    }
    // A block's points as the pass reads them. Whether any is another now.
    bool colour(int bu, int bv) {
        const uint16_t high = static_cast<uint16_t>(high_[size_t(bv) * kBlocks + bu] << 5);
        bool any = false;
        for (int k = 0; k < 16; ++k) {
            const size_t i = size_t(bv * 4 + k / 4) * kSide + bu * 4 + k % 4;
            const uint16_t red = static_cast<uint16_t>((press_[i] * 31 + 127) / 255 << 11);
            const uint16_t to = red == 31 << 11 ? static_cast<uint16_t>(red | high | 31)
                              : k == 0 || tread_[i] == kSmooth ? static_cast<uint16_t>(red | high | kEven)
                              : static_cast<uint16_t>(red | (tread_[i] & 0x7FF));
            any |= fine_[i] != to;
            fine_[i] = to;
        }
        return any;
    }
    // What was at (x + dx, y + dy) is at (x, y).
    template <class T> static void shift(std::vector<T>& all, int side, int dx, int dy, T none) {
        const int keep = side - std::abs(dx);
        for (int n = 0; n < side; ++n) {
            const int to = dy >= 0 ? n : side - 1 - n, from = to + dy;  // from the side it comes from
            T* row = &all[size_t(to) * side];
            if (from < 0 || from >= side) {
                std::fill(row, row + side, none);
                continue;
            }
            std::memmove(row + std::max(0, -dx), &all[size_t(from) * side] + std::max(0, dx), keep * sizeof(T));
            if (dx >= 0) std::fill(row + keep, row + side, none);
            else std::fill(row, row - dx, none);
        }
    }

    std::vector<uint16_t> fine_;
    std::vector<uint8_t> press_;   // 255: as it fell
    std::vector<uint32_t> tread_;  // which wheel, how deep, and what the point says of it: the lowest counts
    std::vector<uint8_t> high_;    // each block's height, in steps of 0.375 m that begin again after 63
    int row_ = 0;
};

// How far a vehicle's tyres' pattern has come, the same for all of its wheels: they leave one print on a straight road.
struct Rolls {
    double ux = 0, uy = 0, from = 0;
    // Its wheels went from a to b on average.
    void turn(double ax, double ay, double bx, double by) {
        const double dx = bx - ax, dy = by - ay, lng = std::hypot(dx, dy);
        if (lng < 0.01) return;
        const bool begins = ux == 0 && uy == 0;
        const double back = dx * ux + dy * uy < 0 ? -1 : 1, part = begins ? 1 : std::min(1.0, lng);
        double nx = ux + (dx / lng * back - ux) * part, ny = uy + (dy / lng * back - uy) * part;
        const double n = std::hypot(nx, ny);
        if (n < 1e-6) return;
        nx /= n, ny /= n;
        if (!begins) from -= (ax + bx) / 2 * (nx - ux) + (ay + by) / 2 * (ny - uy);  // it turns about its middle
        ux = nx, uy = ny;
    }
    double at(double x, double y) const { return x * ux + y * uy + from; }
};

// One who walks: a print to one side and the other of the way, as far apart as he is fast.
struct Walker {
    float x = 0, y = 0, way = 0;
    bool known = false, left = false;
    // He is at (nx, ny) after `passed` s. True when a foot came down: from (ax, ay) to (bx, by).
    bool step(float nx, float ny, float passed, float (&print)[4]) {
        const float dx = nx - x, dy = ny - y, d = std::hypot(dx, dy), speed = passed > 0 ? d / passed : 0;
        const bool goes = known && d < 2.f && speed < 9.f;
        x = nx;
        y = ny;
        known = true;
        if (!goes) {
            way = 0;
            return false;
        }
        if (d < 1e-4f) return false;
        way += d;
        const float stride = std::clamp(0.45f + speed * 0.17f, 0.55f, 1.4f);
        if (way < stride) return false;
        way = 0;
        left = !left;
        const float ux = dx / d, uy = dy / d, aside = left ? 0.1f : -0.1f;
        const float cx = nx - uy * aside, cy = ny + ux * aside;
        print[0] = cx - ux * 0.09f, print[1] = cy - uy * 0.09f, print[2] = cx + ux * 0.09f, print[3] = cy + uy * 0.09f;
        return true;
    }
};

}  // namespace snow_tracks
