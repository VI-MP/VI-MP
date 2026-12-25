// SPDX-License-Identifier: GPL-3.0-or-later
// GhostSet and sampleGhost: when a ghost is made, moved and removed, and where it is drawn.
#include "ghost.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace vimp_linux;

static void check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        std::exit(1);
    }
}

struct Fake : GhostSpawner {
    std::vector<std::string> calls;
    int spawn_ok = 1;  // 0: every spawn fails
    uint64_t last_model = 0;
    GhostPlace last_place;
    bool spawn(uint16_t net, uint64_t model, const GhostPlace& at) override {
        calls.push_back("spawn" + std::to_string(net));
        last_model = model;
        last_place = at;
        return spawn_ok != 0;
    }
    void place(uint16_t net, const GhostPlace& at) override {
        calls.push_back("place" + std::to_string(net));
        last_place = at;
    }
    void remove(uint16_t net) override { calls.push_back("remove" + std::to_string(net)); }
    int count(const std::string& c) const {
        int n = 0;
        for (const auto& s : calls) n += s == c;
        return n;
    }
};

static wire::Pose poseAt(float x, float vx = 0, float heading = 0) {
    wire::Pose p;
    p.pos[0] = x;
    p.vel[0] = vx;
    p.heading = heading;
    return p;
}

static RemoteEntity player(uint16_t net, uint64_t model, std::initializer_list<std::pair<uint32_t, wire::Pose>> poses) {
    RemoteEntity e;
    e.net = net;
    e.owner = net;
    e.kind = kPlayerKind;
    for (const auto& p : poses) e.poses.push_back(p);
    if (model) {
        NodeState n;
        n.version = 1;
        n.data.resize(16, 0);
        std::memcpy(n.data.data(), &model, 8);
        e.nodes[wire::NODE_APPEARANCE] = n;
    }
    return e;
}

int main() {
    constexpr uint64_t kA = 0x32EDCFD0174003E8ull, kB = 0x1234ull;
    {  // sampling
        std::deque<std::pair<uint32_t, wire::Pose>> q = {{1000, poseAt(0, 3, 6.1f)}, {1050, poseAt(0.15f, 3, 0.2f)}};
        GhostPlace g;
        check(sampleGhost(q, 1025, &g), "a pose between two");
        check(std::fabs(g.pos[0] - 0.075f) < 0.01f, "halfway along the straight line");
        check(std::min(g.heading, kTwoPi - g.heading) < 0.05f, "heading turns the short way, 6.1 to 0.2 rad passes 0");
        check(sampleGhost(q, 900, &g) && g.pos[0] == 0, "before the oldest: the oldest");
        check(sampleGhost(q, 1050 + 100, &g) && std::fabs(g.pos[0] - (0.15f + 0.3f)) < 0.01f, "past the newest: runs on");
        check(sampleGhost(q, 1050 + 5000, &g) && std::fabs(g.pos[0] - (0.15f + 3 * 0.25f)) < 0.01f,
              "past the newest: capped at 250 ms");
        {  // a lap of a circle crosses the wrap: the heading handed to the game stays in [0, 2 pi) and turns the short way
            std::deque<std::pair<uint32_t, wire::Pose>> w = {{1000, poseAt(0, 0, 6.2f)}, {1100, poseAt(0, 0, 0.1f)}};
            float prev = -1;
            for (uint32_t t = 1000; t <= 1100; t += 5) {
                check(sampleGhost(w, t, &g) && g.heading >= 0.0f && g.heading < kTwoPi, "heading in [0, 2 pi) across the wrap");
                if (prev >= 0) {
                    float step = std::fabs(g.heading - prev);
                    check(std::min(step, kTwoPi - step) < 0.03f, "no jump across the wrap");
                }
                prev = g.heading;
            }
            std::deque<std::pair<uint32_t, wire::Pose>> n = {{1000, poseAt(0, 0, -0.5f)}, {1100, poseAt(0, 0, 13.0f)}};
            check(sampleGhost(n, 1000, &g) && std::fabs(g.heading - (kTwoPi - 0.5f)) < 1e-4f, "a negative heading is wrapped");
            check(sampleGhost(n, 1200, &g) && std::fabs(g.heading - (13.0f - 2 * kTwoPi)) < 1e-4f, "a heading over a turn is wrapped");
        }
        std::deque<std::pair<uint32_t, wire::Pose>> none;
        check(!sampleGhost(none, 1000, &g), "no poses, no place");
    }
    {  // a ghost needs a model, a pose, and not to be ourselves
        Fake f;
        GhostSet set;
        std::map<uint16_t, RemoteEntity> ents;
        ents[2] = player(2, 0, {{1000, poseAt(1)}});
        ents[5] = player(5, kA, {{1000, poseAt(1)}});
        ents[7] = player(7, kA, {});
        ents[9] = player(9, kA, {{1000, poseAt(1)}});
        ents[9].kind = 2;
        set.update(ents, 5, 1000, 0, f);
        check(f.calls.empty(), "no ghost: no model, ourselves, no pose, a vehicle");
        ents[2] = player(2, kA, {{1000, poseAt(1)}});
        set.update(ents, 5, 1000, 16, f);
        check(f.calls == std::vector<std::string>{"spawn2"} && f.last_model == kA && set.size() == 1,
              "one ghost once the model is there");
        set.update(ents, 5, 1000, 32, f);
        check(f.count("spawn2") == 1 && f.count("place2") == 1, "next frame: moved, not made again");
    }
    {  // gone and model change
        Fake f;
        GhostSet set;
        std::map<uint16_t, RemoteEntity> ents;
        ents[2] = player(2, kA, {{1000, poseAt(1)}});
        set.update(ents, 1, 1000, 0, f);
        ents[2] = player(2, kB, {{1000, poseAt(1)}});
        set.update(ents, 1, 1000, 16, f);
        check(f.count("remove2") == 1 && f.count("spawn2") == 2 && f.last_model == kB, "a new model: removed and made again");
        ents.clear();
        set.update(ents, 1, 1000, 32, f);
        check(f.count("remove2") == 2 && set.size() == 0, "the player left: the ghost is removed");
        check(set.stats().spawned == 2 && set.stats().removed == 2, "counters");
    }
    {  // a spawn that fails is retried every 2 s, five times, then left
        Fake f;
        f.spawn_ok = 0;
        GhostSet set;
        std::map<uint16_t, RemoteEntity> ents;
        ents[2] = player(2, kA, {{1000, poseAt(1)}});
        for (uint64_t t = 0; t < 30000; t += 16) set.update(ents, 1, 1000, t, f);
        check(f.count("spawn2") == 5, "five tries in all");
        check(set.stats().failed == 5 && set.stats().gave_up == 1 && set.size() == 0, "then given up, no ghost");
        ents.clear();
        set.update(ents, 1, 1000, 40000, f);
        f.spawn_ok = 1;
        ents[2] = player(2, kA, {{1000, poseAt(1)}});
        set.update(ents, 1, 1000, 40016, f);
        check(set.size() == 1, "a player who comes back later is tried afresh");
    }
    {  // clear removes everything
        Fake f;
        GhostSet set;
        std::map<uint16_t, RemoteEntity> ents;
        ents[2] = player(2, kA, {{1000, poseAt(1)}});
        ents[3] = player(3, kA, {{1000, poseAt(1)}});
        set.update(ents, 1, 1000, 0, f);
        set.clear(f);
        check(f.count("remove2") == 1 && f.count("remove3") == 1 && set.size() == 0, "clear removes every ghost");
    }
    std::printf("ghost unit tests OK\n");
    return 0;
}
