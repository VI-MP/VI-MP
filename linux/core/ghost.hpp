// SPDX-License-Identifier: GPL-3.0-or-later
// Stage 3 step 5: which ghost peds should exist for the players the server shows us, and where each is drawn.
// Game-free: a GhostSpawner does the game work (the mod's port/ghost_spawner.cpp), tests use a fake one.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <deque>
#include <map>
#include <utility>
#include <vector>

#include "interp.h"
#include "session.hpp"

namespace vimp_linux {

struct GhostPlace {
    float pos[3] = {0, 0, 0};
    float heading = 0;  // radians, [0, 2 pi): as GET_ENTITY_HEADING gives them and SET_ENTITY_HEADING takes them (this build)
};

constexpr uint8_t kPlayerKind = 1;      // ENTITY kind: 1 player, 2 vehicle, 3 ped (docs/PROTOCOL.md)
constexpr uint32_t kGhostDelayMs = 100;  // drawn this far behind the newest pose, so there is a pose on both sides
constexpr uint32_t kGhostLeadMs = 250;   // past the newest pose, run on at its velocity for at most this long

constexpr float kTwoPi = 6.2831853f;

// `from` moved the short way round towards `to` by the fraction f. Angles are radians.
inline float shortArc(float from, float to, float f) {
    float d = std::fmod(to - from, kTwoPi);
    if (d > kTwoPi / 2) d -= kTwoPi;
    if (d < -kTwoPi / 2) d += kTwoPi;
    return from + d * f;
}

// A heading in [0, 2 pi), which is what the game is handed: interpolating across the wrap gives 6.3, and a lap of a
// circle crosses it once. (Headings are radians in this build, whatever docs/PROTOCOL.md says of degrees.)
inline float wrapTurn(float h) {
    h = std::fmod(h, kTwoPi);
    if (h < 0) h += kTwoPi;
    return h >= kTwoPi ? 0.0f : h;
}

// Where a remote player is at `renderT` (the sender's shared clock, ms). Between two poses: the Hermite curve of
// client/interp.h (a straight line when it will not draw a curve); before the oldest: the oldest; past the newest:
// its velocity for up to kGhostLeadMs, then held. false when there is no pose.
inline bool sampleGhost(const std::deque<std::pair<uint32_t, wire::Pose>>& poses, uint32_t renderT, GhostPlace* out) {
    if (poses.empty()) return false;
    const auto& oldest = poses.front();
    const auto& newest = poses.back();
    if (wire::tdiff(renderT, oldest.first) <= 0) {
        std::memcpy(out->pos, oldest.second.pos, sizeof out->pos);
        out->heading = wrapTurn(oldest.second.heading);
        return true;
    }
    if (wire::tdiff(renderT, newest.first) >= 0) {
        const float lead = static_cast<float>(std::min<int32_t>(wire::tdiff(renderT, newest.first), kGhostLeadMs)) / 1000.0f;
        for (int k = 0; k < 3; ++k) out->pos[k] = newest.second.pos[k] + newest.second.vel[k] * lead;
        out->heading = wrapTurn(newest.second.heading);
        return true;
    }
    for (size_t i = 1; i < poses.size(); ++i) {
        if (wire::tdiff(renderT, poses[i].first) > 0) continue;
        const auto& a = poses[i - 1];
        const auto& b = poses[i];
        const float span = static_cast<float>(wire::tdiff(b.first, a.first)) / 1000.0f;
        const float f = span > 0 ? static_cast<float>(wire::tdiff(renderT, a.first)) / 1000.0f / span : 1.0f;
        float vel[3];
        if (!interp::hermite(a.second.pos, a.second.vel, b.second.pos, b.second.vel, span, f, out->pos, vel))
            for (int k = 0; k < 3; ++k) out->pos[k] = a.second.pos[k] + (b.second.pos[k] - a.second.pos[k]) * f;
        out->heading = wrapTurn(shortArc(a.second.heading, b.second.heading, f));
        return true;
    }
    return false;
}

class GhostSpawner {
public:
    virtual ~GhostSpawner() = default;
    virtual bool spawn(uint16_t net, uint64_t model, const GhostPlace& at) = 0;
    virtual void place(uint16_t net, const GhostPlace& at) = 0;
    virtual void remove(uint16_t net) = 0;
};

struct GhostStats {
    uint64_t spawned = 0, removed = 0, failed = 0, gave_up = 0;
};

// The model key a player's appearance node carries (8 bytes, then 8 zero bytes); 0 when it has none yet.
inline uint64_t ghostModelOf(const RemoteEntity& e) {
    const NodeState* n = e.node(wire::NODE_APPEARANCE);
    uint64_t key = 0;
    if (n && n->data.size() >= 8) std::memcpy(&key, n->data.data(), 8);
    return key;
}

// One ghost that should exist: who, in which model, and where it is drawn this frame.
struct GhostWant {
    uint16_t net = 0;
    uint64_t model = 0;
    GhostPlace at;
};

// The ghosts the players in `entities` call for: every other player (kind 1) with a model and a pose, drawn at `renderT`
// (the shared clock minus kGhostDelayMs).
inline std::vector<GhostWant> wantsFrom(const std::map<uint16_t, RemoteEntity>& entities, uint16_t my_id,
                                        uint32_t renderT) {
    std::vector<GhostWant> out;
    for (const auto& [net, e] : entities) {
        if (net == my_id || e.kind != kPlayerKind) continue;
        GhostWant w;
        w.net = net;
        w.model = ghostModelOf(e);
        if (w.model && sampleGhost(e.poses, renderT, &w.at)) out.push_back(w);
    }
    return out;
}

class GhostSet {
public:
    // Call once a frame with what should exist. A ghost not in `wants`, or in another model, is removed; one that
    // is there is moved; a new one is made, and a failed make is tried again every 2 s, five times, then left.
    void update(const std::vector<GhostWant>& wants, uint64_t now_ms, GhostSpawner& game) {
        std::map<uint16_t, const GhostWant*> by_net;
        for (const auto& w : wants) by_net[w.net] = &w;
        for (auto it = ghosts_.begin(); it != ghosts_.end();) {
            const auto w = by_net.find(it->first);
            if (w == by_net.end() || w->second->model != it->second.model) {
                game.remove(it->first);
                ++stats_.removed;
                it = ghosts_.erase(it);
            } else {
                ++it;
            }
        }
        for (const auto& w : wants) {
            if (ghosts_.count(w.net)) {
                game.place(w.net, w.at);
                continue;
            }
            Attempt& tried = attempts_[w.net];
            if (tried.gave_up || now_ms < tried.next_ms) continue;
            if (game.spawn(w.net, w.model, w.at)) {
                ghosts_[w.net].model = w.model;
                attempts_.erase(w.net);
                ++stats_.spawned;
            } else {
                ++stats_.failed;
                tried.next_ms = now_ms + kRetryMs;
                if (++tried.count >= kMaxTries) {
                    tried.gave_up = true;
                    ++stats_.gave_up;
                }
            }
        }
        for (auto it = attempts_.begin(); it != attempts_.end();)
            it = by_net.count(it->first) ? std::next(it) : attempts_.erase(it);
    }

    // The same, straight from the session's entities. `renderT` is Session::serverNow(now) - kGhostDelayMs.
    void update(const std::map<uint16_t, RemoteEntity>& entities, uint16_t my_id, uint32_t renderT, uint64_t now_ms,
                GhostSpawner& game) {
        update(wantsFrom(entities, my_id, renderT), now_ms, game);
    }

    void clear(GhostSpawner& game) {
        for (const auto& g : ghosts_) {
            game.remove(g.first);
            ++stats_.removed;
        }
        ghosts_.clear();
        attempts_.clear();
    }

    size_t size() const { return ghosts_.size(); }
    const GhostStats& stats() const { return stats_; }

private:
    static constexpr uint64_t kRetryMs = 2000;
    static constexpr int kMaxTries = 5;
    struct Ghost {
        uint64_t model = 0;
    };
    struct Attempt {
        int count = 0;
        uint64_t next_ms = 0;
        bool gave_up = false;
    };

    std::map<uint16_t, Ghost> ghosts_;
    std::map<uint16_t, Attempt> attempts_;
    GhostStats stats_;
};

}  // namespace vimp_linux
