#include "gpsroute.h"

#include <cstdio>
#include <map>
#include <vector>

static int g_fail = 0;
static void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_fail;
}

using namespace gpsroute;

// The game's memory: blocks by address. What is in none of them cannot be read.
struct Game {
    static constexpr uintptr_t kBase = 0x7FF700000000, kMgr = 0x10000000, kSlotsAt = 0x20000000, kListAt = 0x30000000;
    std::map<uintptr_t, std::vector<uint8_t>> blocks;

    Game() {
        blocks[kBase + kManager].resize(8);
        blocks[kMgr].resize(0x40);
        blocks[kSlotsAt].resize(kSlotSize * 2);
        blocks[kListAt].resize(64 * sizeof(Entry));
        put(kBase + kManager, kMgr);
        put(kMgr + kSlots, kSlotsAt);
    }
    uint8_t* find(uintptr_t at, size_t n) {
        auto b = blocks.upper_bound(at);
        if (b == blocks.begin()) return nullptr;
        --b;
        return at + n <= b->first + b->second.size() ? b->second.data() + (at - b->first) : nullptr;
    }
    template <typename T> void put(uintptr_t at, const T& v) { std::memcpy(find(at, sizeof v), &v, sizeof v); }
    // A road along x, 10 m between its nodes, the player `on` metres past the first one.
    void route(int slot, uint32_t nodes, const std::vector<Entry>& turns, float on = 0) {
        const uintptr_t s = kSlotsAt + slot * kSlotSize, list = kListAt + slot * 32 * sizeof(Entry);
        put(s + kState, uint8_t{4});
        put(s + kDrawn, uint8_t{1});
        put(s + kVisible, uint8_t{1});
        put(s + kOnRoute, uint8_t{1});
        put(s + kDriving, uint8_t{1});
        put(s + kNodes, nodes);
        put(s + kTurns, static_cast<uint32_t>(turns.size()));
        put(s + kTurnList, list);
        const float all = static_cast<float>(nodes - 1) * 10.f;
        put(s + kAway, 2.f);
        put(s + kAhead, 0.f);
        put(s + kFromNode, all - on);
        for (uint32_t i = 0; i < nodes; ++i) {
            const float at[3] = {static_cast<float>(i) * 10.f, 5.f, 1.f};
            put(s + kPlace + i * 16, at);
            put(s + kLeft + i * 4, all - at[0]);
        }
        for (size_t i = 0; i < turns.size(); ++i) put(list + i * sizeof(Entry), turns[i]);
    }
    const char* read(Next& n) {
        return next([this](uintptr_t at, void* to, size_t size) {
            const uint8_t* from = find(at, size);
            if (from) std::memcpy(to, from, size);
            return from != nullptr;
        }, kBase, n);
    }
};

int main() {
    Next n;
    {
        Game g;
        check(g.read(n) && !std::strcmp(g.read(n), "no route"), "no route set");
        g.put(Game::kBase + kManager, uintptr_t{0});
        check(g.read(n) && !std::strcmp(g.read(n), "no route"), "no manager yet");
        g.blocks.clear();
        check(g.read(n) && !std::strcmp(g.read(n), "not available"), "memory that is not there");
    }
    {
        Game g;
        g.route(0, 30, {{2, 2, None, 0}, {8, 2, Turn, Right}, {20, 2, Keep, Left}}, 35.f);
        check(!g.read(n), "a route");
        check(n.kind == Turn && n.side == Right && n.label == 0x50C188EC, "the first entry that is a turn");
        check(n.distance == 45.f && n.length == 257.f, "metres to it and to the end");
        check(n.at[0] == 80.f && n.at[1] == 5.f && n.at[2] == 1.f && n.onto[0] == 100.f, "where it is, and the road past it");
        check(n.panel, "near enough for the panel");
        g.put(Game::kSlotsAt + kFlags + 8, kQuiet);
        check(!g.read(n) && !n.panel, "a turn the panel leaves out is still told");
    }
    {
        Game g;
        g.route(0, 60, {{40, 2, UTurn, Left}});
        check(!g.read(n) && n.distance == 400.f && !n.panel, "too far for the panel, told all the same");
        g.put(Game::kSlotsAt + kOnRoute, uint8_t{0});
        g.route(1, 10, {{9, 2, Arrive, 0}}, 65.f);
        check(!g.read(n) && n.kind == UTurn, "the waypoint before the other route");
        g.put(Game::kSlotsAt + kDrawn, uint8_t{0});
        check(!g.read(n) && n.kind == Arrive && n.side == Neither && n.distance == 25.f && n.panel, "the other route");
        check(n.at[0] == 90.f && n.onto[0] == 90.f, "nothing past the end");
        g.put(Game::kSlotsAt + kSlotSize + kFromNode, 35.f);
        check(!g.read(n) && !n.panel, "the panel says it has arrived only close by");
        g.put(Game::kSlotsAt + kSlotSize + kFromNode, -5.f);
        check(!g.read(n) || n.distance >= 0, "never less than 0 metres");
    }
    {
        Game g;
        g.route(0, 10, {{4, 0, Turn, Left}});
        check(!g.read(n) && n.distance == 0.f, "a turn whose distance the game does not know");
        g.route(0, 10, {{4, 2, 9, Left}});
        check(g.read(n) && n.kind == None && n.label == 0, "no kind of turn the game has");
        g.route(0, 10, {{4, 2, Turn, 3}});
        check(g.read(n) != nullptr, "no side the game has");
        g.route(0, 10, {{40, 2, Turn, Left}});
        check(g.read(n) != nullptr, "a node outside the route");
        g.route(0, 10, {{4, 2, Turn, Left}});
        g.put(Game::kSlotsAt + kNodes, uint32_t{0x7FFFFFFF});
        check(g.read(n) != nullptr, "more nodes than a route can have");
        g.put(Game::kSlotsAt + kNodes, uint32_t{10});
        g.put(Game::kSlotsAt + kTurnList, uintptr_t{0x1234});
        check(g.read(n) != nullptr, "a list that is no address");
        g.put(Game::kSlotsAt + kTurnList, uintptr_t{0x40000000});
        check(g.read(n) != nullptr, "a list that is gone");
    }
    std::printf(g_fail ? "gpsroute_test: %d failed\n" : "gpsroute_test: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
