// Two players in one seat (V2). On a server (0.4.0-beta.2, 26-12) one pulled the other out of a car, who went straight for
// the wheel again while the copy of who had it now was still on its way in: the seat looked free, the server refused it,
// the order to stop getting in did not hold the game back, and they sat at a wheel that was not theirs for 25 s, with its
// driver's copy standing beside the car. Pure: no game.
#pragma once
#include <cstdint>

namespace seatclash {

struct Params {
    uint64_t refusedMs = 700;   // sat this long in a seat the server refused us: we go
    uint64_t otherMs = 1500;    // ...or in one another player says they sit in
    uint64_t againMs = 1500;    // what we did did not help: again after this long
    uint64_t jackedMs = 4000;   // pulled out of it: we are getting out already, and are given this long
    int orders = 3;             // orders to get out before we are taken out at once
};

enum class Do { NONE, MOVE, LEAVE, EJECT };

// What is so this frame.
struct Now {
    uint16_t car = 0;       // the network vehicle we sit in; 0: none
    int seat = -3;          // the seat we sit in in our game
    uint16_t holder = 0;    // the player the server says has it
    uint16_t me = 0;
    bool holderHere = false;   // that player is in our game
    bool holderSits = false;   // and says they sit there
    bool refused = false;      // the server refused us this seat, the last time we asked for it
    bool asking = false;       // our own request for it, or our jack, is not answered yet
    bool gettingOut = false;
    uint64_t jackedAt = 0;     // the holder took it from us then; 0: did not
    bool freeSeat = false;     // the car has another seat for us
};

struct Clash {
    uint16_t car = 0;
    int seat = -3;
    uint64_t since = 0, actedAt = 0;
    int moves = 0, orders = 0;

    Do step(const Params& k, const Now& n, uint64_t now) {
        const bool theirs = n.car && n.seat >= -1 && n.holder && n.holder != n.me && n.holderHere && (n.refused || n.holderSits || n.jackedAt);
        if (!theirs || n.car != car || n.seat != seat) {
            *this = Clash{};
            if (!theirs) return Do::NONE;
            car = n.car, seat = n.seat;
        }
        // Being on the way out, or waiting for an answer, is no sitting there.
        if (n.asking || n.gettingOut) {
            since = 0;
            return Do::NONE;
        }
        if (!since) since = now;
        if (now - since < (n.refused ? k.refusedMs : k.otherMs)) return Do::NONE;
        if (n.jackedAt && now - n.jackedAt < k.jackedMs) return Do::NONE;
        if (actedAt && now - actedAt < k.againMs) return Do::NONE;
        actedAt = now;
        // Whoever was pulled out does not ride along with who did it.
        if (n.freeSeat && !n.jackedAt && !moves) {
            ++moves;
            return Do::MOVE;
        }
        return ++orders <= k.orders ? Do::LEAVE : Do::EJECT;
    }
};

}  // namespace seatclash
