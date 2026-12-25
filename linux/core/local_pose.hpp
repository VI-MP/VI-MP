// What our own ped says about itself, the way client/vimp.cpp says it (the "our pose" block): a MOVE about 20 times a
// second on average, velocity taken from the poses we sent (not asked of the game), and our model as an appearance
// node when it changes. No game calls: the script reads the ped and passes a LocalSample.
#pragma once

#include "wire_include.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <deque>
#include <vector>

namespace vimp_linux {

struct LocalSample {
    float pos[3] = {0, 0, 0};
    float heading = 0;
    uint8_t flags = 0;   // the gait in the low two bits, then the F_* bits of client/vimp.cpp; 0 for now
    uint64_t model = 0;  // the ped's 64-bit model key; 0: not known yet, nothing is said
};

class LocalPose {
public:
    // The average gap between poses, ms. 50 is 20 Hz, the rate docs/PROTOCOL.md gives for MOVE.
    explicit LocalPose(double every_ms = 50.0) : every_(every_ms) {}

    // True, with the pose filled in, when one is due at `now` (ms). Call it once a frame.
    bool due(uint64_t now, const LocalSample& s, wire::Pose& out) {
        if (static_cast<double>(now) < next_) return false;
        // 20 Hz on average, not one a frame at 45 fps (44 then 66 ms): the next is due one gap after the last due
        // time, but never earlier than half a gap from now.
        next_ = std::max(next_ + every_, static_cast<double>(now) + every_ / 2);
        out = wire::Pose{};
        for (int k = 0; k < 3; ++k) out.pos[k] = s.pos[k];
        out.heading = s.heading;
        out.flags = s.flags;
        // From the newest pose sent at least kVelSpanMs ago, else the oldest one; none after a pause.
        const Sent* from = nullptr;
        for (size_t i = sent_.size(); i-- > 0;) {
            if (sent_[i].t >= now) continue;
            from = &sent_[i];
            if (now - sent_[i].t >= kVelSpanMs) break;
        }
        if (from && now - from->t > 1000) from = nullptr;
        if (from) {
            const float dt = static_cast<float>(now - from->t) / 1000.0f;
            for (int k = 0; k < 3; ++k) out.vel[k] = (out.pos[k] - from->pos[k]) / dt;
            if (out.vel[0] * out.vel[0] + out.vel[1] * out.vel[1] > 100.0f * 100.0f)
                out.vel[0] = out.vel[1] = out.vel[2] = 0;  // a teleport, not a speed
        }
        if (sent_.size() == kKeep) sent_.pop_front();
        Sent at;
        at.t = now;
        for (int k = 0; k < 3; ++k) at.pos[k] = out.pos[k];
        sent_.push_back(at);
        return true;
    }

    // True, with the node's version and 16 bytes (the key, then eight zero bytes), when our model is new.
    bool modelNode(uint64_t model, uint16_t& version, std::vector<uint8_t>& data) {
        if (model == 0 || model == sent_model_) return false;
        sent_model_ = model;
        version = ++node_version_;
        data.assign(16, 0);
        std::memcpy(data.data(), &model, 8);
        return true;
    }

    // A new session (the server forgot our node): say the model again.
    void forgetModel() { sent_model_ = 0; }

private:
    static constexpr uint64_t kVelSpanMs = 30;  // VEL_SPAN_MS in client/vimp.cpp
    static constexpr size_t kKeep = 16;
    struct Sent {
        uint64_t t = 0;
        float pos[3] = {0, 0, 0};
    };
    double every_;
    double next_ = 0;
    std::deque<Sent> sent_;
    uint64_t sent_model_ = 0;
    uint16_t node_version_ = 0;
};

}  // namespace vimp_linux
