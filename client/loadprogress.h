// How far the loading is, from the game's window to the player in the world, for the server's loading screen: FiveM's
// `loadProgress` message with its `loadFraction`, and which stage it is in.
//
// The stages are what really happens (vimp.cpp says when each one begins). Inside a stage:
// - the shaders are counted: larp and VODKA write how many are left in their log every 5 s (ShaderLog), and the
//   launcher says where that log is (VIMP_PLAY_LOG);
// - the resources' files are counted when many have to come in the game (kManyBytes): the launcher brings them before,
//   but not all of its ways in do;
// - nothing counts the rest, so their time is set against what they took in the last three starts on this PC (Usual,
//   kept in vimp-load.txt in the client's data folder).
// The fraction is the time passed over the time passed and still expected: half way is half of the wait. It never goes
// back, and only finish() gives 1. No game and no Windows in here (loadprogress_test.cpp).
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <string>

namespace loadprogress {

enum Stage { kShaders, kGame, kJoin, kWorld, kStages };
constexpr const char* kNames[kStages] = {"shaders", "game", "join", "world"};
constexpr uint32_t kFirstMs[kStages] = {9000, 20000, 4000, 4000};  // before this PC has starts of its own

// What each stage takes here: the middle of its last three times, so one odd start (every shader made again) counts little.
class Usual {
public:
    Usual() {
        for (int s = 0; s < kStages; ++s) last_[s].fill(kFirstMs[s]);
    }
    uint32_t ms(int stage) const {
        auto v = last_[stage];
        std::sort(v.begin(), v.end());
        return v[1];
    }
    void add(int stage, uint64_t took) {
        auto& v = last_[stage];
        v = {v[1], v[2], static_cast<uint32_t>(std::clamp<uint64_t>(took, 100, 3600000))};
    }
    std::string text() const {
        std::ostringstream o;
        for (int s = 0; s < kStages; ++s) o << kNames[s] << ' ' << last_[s][0] << ' ' << last_[s][1] << ' ' << last_[s][2] << '\n';
        return o.str();
    }
    void load(const std::string& text) {
        std::istringstream in(text);
        for (std::string line; std::getline(in, line);) {
            std::istringstream one(line);
            std::string name;
            uint64_t a = 0, b = 0, c = 0;
            if (!(one >> name >> a >> b >> c)) continue;
            for (int s = 0; s < kStages; ++s)
                if (name == kNames[s])
                    for (uint64_t took : {a, b, c}) add(s, took);
        }
    }

private:
    std::array<std::array<uint32_t, 3>, kStages> last_{};
};

constexpr uint64_t kManyBytes = 4u << 20;  // fewer come at once: the join's usual time says more

// The shaders in larp's and VODKA's log: how many the start is about, how many are left, and that none is.
class ShaderLog {
public:
    void feed(const char* text, size_t n) {
        for (const char* p = text; p < text + n; ++p) {
            if (*p != '\n') {
                if (line_.size() < 4096) line_ += *p;
                continue;
            }
            read();
            line_.clear();
        }
    }
    bool told() const { return total_ || counted_; }
    bool drained() const { return drained_; }
    uint64_t total() const { return total_; }
    uint64_t done() const { return drained_ ? total_ : counted_ && total_ > left_ ? total_ - left_ : 0; }
    // 0 to 1, negative while nothing was counted.
    double fraction() const { return !total_ || !(counted_ || drained_) ? -1.0 : static_cast<double>(done()) / static_cast<double>(total_); }

private:
    bool after(const char* what, uint64_t& n) const {
        const size_t at = line_.find(what);
        if (at == std::string::npos) return false;
        const char* from = line_.c_str() + at + std::char_traits<char>::length(what);
        char* end = nullptr;
        n = std::strtoull(from, &end, 10);
        return end != from;
    }
    void read() {
        if (line_.find("pipeline") == std::string::npos) return;
        uint64_t n = 0;
        if (line_.find("pipeline warm manifest: loaded") != std::string::npos && after("entries=", n)) total_ = std::max(total_, n);
        // The whole list, a second later: also there with a new cache, which has no manifest.
        else if (uint64_t twins = 0; line_.find("creations in earlier runs are queued") != std::string::npos && after("listed=", n) && after("quad_mask_variants=", twins))
            total_ = std::max(total_, n + twins);
        else if (line_.find("pipelines: startup queue drained") != std::string::npos) drained_ = true;
        else if (line_.find(" being made)") != std::string::npos && after("without a host pipeline (", n)) left_ = n, counted_ = true, total_ = std::max(total_, n);
    }

    std::string line_;
    uint64_t total_ = 0, left_ = 0;
    bool counted_ = false, drained_ = false;
};

class Meter {
public:
    Usual usual;

    bool running() const { return stage_ >= 0 && stage_ < kStages; }
    int stage() const { return stage_; }
    void start(uint64_t now) {
        if (stage_ < 0) stage_ = kShaders, startAt_ = stageAt_ = now;
    }
    // The stage begins. Stages only go forward; one that was passed over is not learned from.
    void enter(int stage, uint64_t now) {
        if (!running() || stage <= stage_) return;
        if (stage == stage_ + 1) usual.add(stage_, now - stageAt_);
        stage_ = stage;
        stageAt_ = now;
        known_ = -1;
    }
    // The player is in: true once, when the times are to be kept.
    bool finish(uint64_t now) {
        if (!running()) return false;
        if (stage_ == kWorld) usual.add(kWorld, now - stageAt_);
        stage_ = kStages;
        shown_ = 1;
        return true;
    }
    // What was counted of this stage, 0 to 1 (negative: nothing).
    void counted(double f, uint64_t now) {
        if (f == known_) return;
        known_ = f;
        knownAt_ = now;
    }
    double fraction(uint64_t now) {
        if (!running()) return shown_;
        double left = stageLeft(now);
        for (int s = stage_ + 1; s < kStages; ++s) left += usual.ms(s);
        const double passed = static_cast<double>(now - startAt_);
        return shown_ = std::max(shown_, std::min(0.99, passed / (passed + left)));
    }

private:
    double stageLeft(uint64_t now) const {
        const double passed = static_cast<double>(now - stageAt_);
        if (known_ >= 0 && knownAt_ > stageAt_) {
            // At least 2 %: none done yet is a long way to go, not one without an end.
            const double whole = static_cast<double>(knownAt_ - stageAt_) / std::max(known_, 0.02);
            return std::max(whole - passed, whole * (1 - known_) * 0.1);
        }
        // Slower and slower past its usual time: it is late, and nobody knows by how much.
        const double usually = usual.ms(stage_), most = 0.8 * usually;
        return passed < most ? usually - passed : 0.2 * usually * std::exp((most - passed) / (0.5 * usually));
    }

    int stage_ = -1;
    uint64_t startAt_ = 0, stageAt_ = 0, knownAt_ = 0;
    double known_ = -1, shown_ = 0;
};

// {"type":"loadProgress","eventName":"loadProgress","loadFraction":0.42,"stage":"shaders","done":1200,"total":100154}
// (`done` and `total` only while something is counted: the shaders, and the bytes of the join's files).
inline std::string message(double fraction, int stage, uint64_t done, uint64_t total) {
    char b[224];
    int n = std::snprintf(b, sizeof b, "{\"type\":\"loadProgress\",\"eventName\":\"loadProgress\",\"loadFraction\":%.3f,\"stage\":\"%s\"",
                          fraction, stage >= 0 && stage < kStages ? kNames[stage] : "done");
    if (total)
        std::snprintf(b + n, sizeof b - static_cast<size_t>(n), ",\"done\":%llu,\"total\":%llu",
                      static_cast<unsigned long long>(done), static_cast<unsigned long long>(total));
    return std::string(b) + "}";
}

}  // namespace loadprogress
