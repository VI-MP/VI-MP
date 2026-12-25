// SPDX-License-Identifier: GPL-3.0-or-later
// The lines the game's mod and its network helper send each other over two pipes (the helper is a separate program
// because PengVIn cuts the game off from the network).
//   mod -> helper  "L <model> <x> <y> <z> <heading> <flags>\n"   our player this frame      "Q\n"  stop
//   helper -> mod  "G <net> <model> <x> <y> <z> <heading>\n" ... "E\n"   the ghosts that should exist, one frame
// Text, one line each, so a stray byte costs a line and not the stream.
#pragma once

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "ghost.hpp"
#include "local_pose.hpp"

namespace vimp_linux {

constexpr size_t kMaxLine = 256;
constexpr size_t kMaxGhosts = 256;

inline std::string encodeLocal(const LocalSample& s) {
    char b[160];
    std::snprintf(b, sizeof b, "L %016llx %.3f %.3f %.3f %.2f %u\n", static_cast<unsigned long long>(s.model),
                  s.pos[0], s.pos[1], s.pos[2], s.heading, static_cast<unsigned>(s.flags));
    return b;
}

inline bool finite3(const float* v) { return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]); }

inline bool decodeLocal(const std::string& line, LocalSample* out) {
    unsigned long long model = 0;
    unsigned flags = 0;
    LocalSample s;
    if (std::sscanf(line.c_str(), "L %llx %f %f %f %f %u", &model, &s.pos[0], &s.pos[1], &s.pos[2], &s.heading,
                    &flags) != 6 || !finite3(s.pos) || !std::isfinite(s.heading) || flags > 255)
        return false;
    s.model = model;
    s.flags = static_cast<uint8_t>(flags);
    *out = s;
    return true;
}

inline std::string encodeFrame(const std::vector<GhostWant>& wants) {
    std::string out;
    char b[160];
    for (const auto& w : wants) {
        std::snprintf(b, sizeof b, "G %u %016llx %.3f %.3f %.3f %.2f\n", static_cast<unsigned>(w.net),
                      static_cast<unsigned long long>(w.model), w.at.pos[0], w.at.pos[1], w.at.pos[2], w.at.heading);
        out += b;
    }
    out += "E\n";
    return out;
}

// Cuts a byte stream into lines. A line longer than kMaxLine is dropped whole, not cut in two.
class LineReader {
public:
    void feed(const char* data, size_t n, std::vector<std::string>* lines) {
        for (size_t i = 0; i < n; ++i) {
            const char c = data[i];
            if (c == '\n') {
                if (!skipping_) lines->push_back(cur_);
                cur_.clear();
                skipping_ = false;
            } else if (!skipping_) {
                if (cur_.size() >= kMaxLine) {
                    cur_.clear();
                    skipping_ = true;
                } else {
                    cur_.push_back(c);
                }
            }
        }
    }

private:
    std::string cur_;
    bool skipping_ = false;
};

// The mod's side of helper -> mod: keeps the newest complete frame.
class FrameReader {
public:
    void feed(const char* data, size_t n) {
        std::vector<std::string> lines;
        lines_.feed(data, n, &lines);
        for (const auto& l : lines) {
            if (l == "E") {
                latest_ = std::move(building_);
                building_.clear();
                ready_ = true;
                continue;
            }
            GhostWant w;
            unsigned net = 0;
            unsigned long long model = 0;
            if (std::sscanf(l.c_str(), "G %u %llx %f %f %f %f", &net, &model, &w.at.pos[0], &w.at.pos[1], &w.at.pos[2],
                            &w.at.heading) == 6 && net <= 0xFFFF && model && finite3(w.at.pos) && std::isfinite(w.at.heading) &&
                building_.size() < kMaxGhosts) {
                w.net = static_cast<uint16_t>(net);
                w.model = model;
                building_.push_back(w);
            }
        }
    }
    // The newest frame finished since the last call; false when there is none.
    bool take(std::vector<GhostWant>* out) {
        if (!ready_) return false;
        *out = std::move(latest_);
        latest_.clear();
        ready_ = false;
        return true;
    }

private:
    LineReader lines_;
    std::vector<GhostWant> building_, latest_;
    bool ready_ = false;
};

}  // namespace vimp_linux
