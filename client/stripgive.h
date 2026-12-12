// A give right after RemoveAllPedWeapons (no game calls here: stripgive_test.cpp checks it).
//
// The game drops the stripped items a moment after RemoveAllPedWeapons, so for a short while the inventory still
// lists the weapon a resource gives next (a round's re-arm: strip, then give). Drawing that item leaves the ped
// unarmed once the strip lands. So, for settleMs after a strip, a give adds the weapon again and draws only an
// item other than the one that was listed.
#pragma once
#include <cstdint>

namespace stripgive {

constexpr uint64_t kSettleMs = 500;

struct State {
    uint64_t stripAt = 0;  // when RemoveAllPedWeapons last ran (0: never)
    uint64_t stale = 0;    // the item listed when a give came right after it
};

inline void stripped(State& s, uint64_t now) {
    s.stripAt = now;
    s.stale = 0;
}

inline bool settling(const State& s, uint64_t now) { return s.stripAt && now - s.stripAt < kSettleMs; }

// A give: the item the inventory lists for the weapon. Returns the item the ped already has (0: add it).
inline uint64_t onGive(State& s, uint64_t now, uint64_t listed) {
    bool justStripped = settling(s, now);
    s.stale = justStripped ? listed : 0;
    return justStripped ? 0 : listed;
}

// May the listed item be drawn now? Not the old one while the strip settles.
inline bool mayDraw(const State& s, uint64_t now, uint64_t item) {
    return item && !(item == s.stale && settling(s, now));
}

}  // namespace stripgive
