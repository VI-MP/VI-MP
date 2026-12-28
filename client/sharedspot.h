// A player's car where another one stands already. No game in here (sharedspot_test.exe checks it); vimp.cpp does the rest.
//
// The game's create waits for a taken spot and never ends, so a car that came where another car or our own ped was, was not
// made until they left, and its player was hidden meanwhile: 35 times for over 1 s and up to 14.5 s in the logs of real
// players (0.4.0-beta.2 and beta.3), mostly where a server hands out cars. In its player's game it does stand there.
// So one that somebody sits in waits only for a moment (a car taken from a menu replaces one that goes away just then). Then
// it is made above and put in its place, as with a player's copy at the spot, and it does not touch what was there first
// until the two are apart: two cars in one place throw each other off.
// One nobody sits in still waits: it may be our own car, held by the server under its old id.
#pragma once
#include <cstddef>
#include <cstdint>

namespace sharedspot {

constexpr uint64_t kWaitMs = 500, kLookMs = 250;
constexpr float kCarM = 7.0f, kPedM = 3.5f;  // from the car's middle: further off than this they do not touch

struct Wait {
    uint64_t since = 0;
    // Its spot is taken, looked at every kLookMs. True: make it all the same.
    bool over(bool satIn, uint64_t now) {
        if (!satIn) return since = 0, false;
        if (!since) since = now;
        return now - since >= kWaitMs;
    }
};

// Those that were there first. Each until it is apart once: from then on it is solid, for one who walks up to the car too.
template <class Ref, size_t kMost = 8>
struct Passing {
    struct One {
        Ref ref{};
        float apartM = 0;
    } of[kMost];
    size_t n = 0;
    uint64_t from = 0;

    void add(const Ref& r, float offM, float apartM) {
        if (offM < apartM && n < kMost) of[n].ref = r, of[n].apartM = apartM, ++n;
    }
    // Once a frame. offM(ref): how far it is, under 0 when it is gone. noTouch(ref): the two do not touch this frame.
    // True on the frame the last one is apart.
    template <class Off, class NoTouch>
    bool step(Off offM, NoTouch noTouch) {
        if (!n) return false;
        for (size_t i = 0; i < n;) {
            const float d = offM(of[i].ref);
            if (d >= 0 && d < of[i].apartM) noTouch(of[i++].ref);
            else of[i] = of[--n];
        }
        return !n;
    }
};

}  // namespace sharedspot
