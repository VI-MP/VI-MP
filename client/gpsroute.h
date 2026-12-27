// GetGpsNextTurn: the next turn of the route on the map, as the game's own panel of turns works it out. Only reads. The
// memory comes through `mem(address, to, size)`, false when it is not there, so gpsroute_test.exe needs no game.
// Addresses and layout: docs/ENGINE-ADDRESSES.md.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace gpsroute {
constexpr uint32_t kBuild = 1794606036u;  // game_scarlett_master.exe 1.0.2.1

// The game's own code that uses the layout below. Checked, never called.
struct Check {
    uint32_t rva;
    uint8_t size;
    uint8_t bytes[32];
};
constexpr Check kChecks[] = {
    {0x00936F40, 14, {0x48, 0x8B, 0x15, 0x41, 0x0F, 0x29, 0x07, 0x48, 0x89, 0xC8, 0x48, 0x89, 0x10, 0xC3}},  // loads kManager
    {0x05421400, 26, {0x48, 0x89, 0xC8, 0x48, 0x89, 0x11, 0x4C, 0x8D, 0x42, 0x10, 0x48, 0x81, 0xC2,
                      0x90, 0xF9, 0x02, 0x00, 0x4C, 0x89, 0x40, 0x08, 0x48, 0x89, 0x50, 0x10, 0xC3}},  // a slot's nodes and state
    {0x02A77830, 32, {0x44, 0x8B, 0x49, 0x74, 0x45, 0x31, 0xC0, 0x4D, 0x85, 0xC9, 0x74, 0x32, 0x48, 0x8B, 0x49, 0x78,
                      0xB0, 0x01, 0x83, 0x79, 0x08, 0x00, 0x75, 0x22, 0x48, 0x83, 0xC1, 0x18, 0x49, 0x8D, 0x41, 0xFF}},  // the next turn
    {0x02A777E0, 32, {0xC5, 0xF8, 0x57, 0xC0, 0x44, 0x39, 0x42, 0x74, 0x76, 0x34, 0x48, 0x8B, 0x42, 0x78, 0x48, 0x85,
                      0xC0, 0x74, 0x2B, 0x45, 0x89, 0xC0, 0x49, 0xC1, 0xE0, 0x04, 0x4C, 0x01, 0xC0, 0x83, 0x78, 0x04}},  // how far it is
    {0x02A7B6F0, 24, {0xFF, 0xC9, 0x83, 0xF9, 0x06, 0x77, 0x53, 0x48, 0x8D, 0x05, 0xD6, 0x69,
                      0xCD, 0x03, 0x48, 0x63, 0x0C, 0x88, 0x48, 0x01, 0xC1, 0xFF, 0xE1, 0x31}},  // which sign it gets
};

constexpr uint32_t kManager = 0x07BC7E88;  // global pointer
constexpr size_t kSlots = 0x30;            // in the manager: pointer to the routes
constexpr size_t kSlotSize = 0x2FB90;
constexpr int kSlotCount = 2;              // the ones the panel shows: the player's waypoint, then the game's or a script's
// In a slot:
constexpr size_t kNodes = 0x10, kPlace = kNodes + 0x90, kLeft = kNodes + 0xFAAC, kFlags = kNodes + 0x172B4;
constexpr size_t kTurns = kNodes + 0x74, kTurnList = kNodes + 0x78;
constexpr size_t kState = 0x2F990, kDrawn = 0x2F991, kVisible = 0x2FA48, kOnRoute = 0x2FA60, kDriving = 0x2FA63;
constexpr size_t kAway = 0x2FA70, kAhead = 0x2FA74, kFromNode = 0x2FA78;
constexpr uint32_t kMaxNodes = 0xA00;
constexpr uint8_t kQuiet = 0x10;           // a node whose turn the panel leaves out
constexpr float kPanelAway = 10.f, kPanelFar = 144.f, kPanelArrival = 30.f;  // metres
constexpr float kOnto = 15.f;              // how far past the turn `onto` is

// Turn4 and Turn5 are turns as well: the panel says the same and draws another arrow.
enum Kind : uint32_t { None, Straight, Turn, Keep, Turn4, Turn5, UTurn, Arrive };
enum Side : uint32_t { Neither, Right, Left };

// One entry of the game's list of turns.
struct Entry {
    uint32_t node, known, kind, side;
};
static_assert(sizeof(Entry) == 16);

// The game's label for what the panel says; 0: the panel says nothing for it. GetLabelText gives the text.
inline uint32_t label(uint32_t kind, uint32_t side) {
    if (kind == Straight) return 0x49E16970;
    if (kind == Arrive) return 0x4AFAF56B;
    if (side != Right && side != Left) return 0;
    switch (kind) {
        case Turn: case Turn4: case Turn5: return side == Right ? 0x50C188EC : 0xBAD80411;
        case Keep: return side == Right ? 0x5BDAA4D9 : 0x95F8A24C;
        case UTurn: return side == Right ? 0x68C67E21 : 0xD6094B61;
        default: return 0;
    }
}

inline const char* name(uint32_t kind) {
    switch (kind) {
        case Straight: return "straight";
        case Turn: case Turn4: case Turn5: return "turn";
        case Keep: return "keep";
        case UTurn: return "uturn";
        case Arrive: return "arrive";
        default: return "";
    }
}

struct Next {
    uint32_t kind = None, side = Neither, label = 0;
    float distance = 0;    // metres of road to it
    float length = 0;      // metres of road to the end of the route
    float at[3] = {};      // where it is
    float onto[3] = {};    // the road a little past it
    bool panel = false;    // the game's panel would show it now
};

template <typename Mem> bool supported(const Mem& mem, uintptr_t base) {
    for (const Check& c : kChecks) {
        uint8_t have[sizeof c.bytes];
        if (!mem(base + c.rva, have, c.size) || std::memcmp(have, c.bytes, c.size) != 0) return false;
    }
    return true;
}

// null: `out` is good.
template <typename Mem> const char* next(const Mem& mem, uintptr_t base, Next& out) {
    out = {};
    constexpr const char* kNone = "no route";
    const auto pointer = [](uintptr_t p) { return p >= 0x10000 && p < 0x800000000000ull && !(p & 7); };
    uintptr_t manager = 0, slots = 0;
    if (!mem(base + kManager, &manager, sizeof manager)) return "not available";
    if (!pointer(manager) || !mem(manager + kSlots, &slots, sizeof slots) || !pointer(slots)) return kNone;
    for (int i = 0; i < kSlotCount; ++i) {
        const uintptr_t slot = slots + static_cast<uintptr_t>(i) * kSlotSize;
        const auto get = [&](size_t at, auto& to) { return mem(slot + at, &to, sizeof to); };
        uint8_t state = 0, drawn = 0, visible = 0, onRoute = 0, driving = 0;
        if (!get(kState, state) || !get(kDrawn, drawn) || !get(kVisible, visible)) return "not available";
        if (!state || !drawn || !(visible & 1)) continue;
        uint32_t nodes = 0, turns = 0;
        uintptr_t list = 0;
        float away = 0, ahead = 0, fromNode = 0;
        if (!get(kNodes, nodes) || !get(kTurns, turns) || !get(kTurnList, list) || !get(kAway, away) || !get(kAhead, ahead) ||
            !get(kFromNode, fromNode) || !get(kOnRoute, onRoute) || !get(kDriving, driving))
            return "not available";
        if (nodes < 2 || nodes > kMaxNodes || !turns || turns > nodes || !pointer(list)) continue;
        const float length = away + ahead + fromNode;
        if (!std::isfinite(length) || length < 0) continue;
        // As the game does: the first entry that is a turn at all.
        Entry e{};
        for (uint32_t k = 0; k < turns; ++k) {
            if (!mem(list + k * sizeof e, &e, sizeof e)) return "not available";
            if (e.kind != None) break;
        }
        const uint32_t says = label(e.kind, e.side);
        if (!says || e.node >= nodes) continue;
        float left = 0;
        uint8_t flags = 0;
        if (!get(kLeft + e.node * sizeof(float), left) || !get(kPlace + e.node * 16, out.at) || !get(kFlags + e.node, flags))
            return "not available";
        if (!std::isfinite(left)) continue;
        uint32_t past = e.node;
        for (float l = left; past + 1 < nodes && left - l < kOnto;)
            if (!get(kLeft + ++past * sizeof(float), l)) return "not available";
        if (!get(kPlace + past * 16, out.onto)) return "not available";
        out.kind = e.kind;
        out.side = e.kind == Straight || e.kind == Arrive ? Neither : e.side;
        out.label = says;
        out.distance = e.known ? (std::max)(0.f, fromNode - left) : 0.f;
        out.length = length;
        out.panel = (onRoute & 1) && (driving & 1) && away < kPanelAway && !(flags & kQuiet) &&
                    out.distance < (e.kind == Arrive ? kPanelArrival : kPanelFar);
        return nullptr;
    }
    out = {};
    return kNone;
}
}  // namespace gpsroute
