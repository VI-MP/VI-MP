// seat_test: a copy stays in its seat for as long as its player does (seatkeep.h, K1 and D14), and two players do not
// stay in one seat (seatclash.h, V2), no game.
#include <cstdio>
#include <initializer_list>
#include "seatclash.h"
#include "seatkeep.h"

static int g_checks = 0, g_failed = 0;
#define CHECK(c)                                               \
    do {                                                       \
        ++g_checks;                                            \
        if (!(c)) {                                            \
            ++g_failed;                                        \
            std::printf("FAILED line %d: %s\n", __LINE__, #c); \
        }                                                      \
    } while (0)

using namespace seatkeep;

// A rider whose copy comes off `holdMs` after it is put, `times` times, then holds; `ms` at 60 frames a second. How long it was off its
// seat in all. `quick`: with these rules; without them only the once a second there was before.
static uint64_t offFor(uint64_t holdMs, uint64_t ms, bool quick, int times, int* puts = nullptr) {
    const Params k;
    Keep keep;
    keep.at(7, -1);
    uint64_t tried = 1000, off = 0, putAt = 1000;
    bool in = true;
    for (uint64_t now = 1000; now < 1000 + ms; now += 16) {
        if (in && times > 0 && now - putAt >= holdMs) in = false, --times;
        if (in) {
            keep.sits(k, now, false);
            continue;
        }
        off += 16;
        const bool soon = keep.off(k, now, tried);
        if (now - tried > 1000 || (quick && soon)) {
            tried = putAt = now;
            in = true;
            if (puts) ++*puts;
        }
    }
    return off;
}

// What two players' games do with one seat, at 60 frames a second. `obeys`: which act gets us out of it (1 the move, 2 an order
// to get out, 3 being taken out). Returns how long we sat there, or `ms` if we never left it.
static uint64_t clashFor(seatclash::Now n, int obeys, uint64_t ms, int* acts, uint64_t jackedAgo = 0) {
    const seatclash::Params k;
    seatclash::Clash c;
    const uint64_t start = 100000;
    if (n.jackedAt) n.jackedAt = start - jackedAgo;
    for (uint64_t now = start; now < start + ms; now += 16) {
        const seatclash::Do d = c.step(k, n, now);
        if (d == seatclash::Do::NONE) continue;
        ++acts[static_cast<int>(d)];
        if (static_cast<int>(d) == obeys) return now - start;
    }
    return ms;
}

static void clash() {
    // The log of 26-12: at the wheel the server refused us, 25 s.
    seatclash::Now n;
    n.car = 137, n.seat = -1, n.holder = 126, n.me = 134, n.holderHere = true, n.refused = true;
    {
        int a[4] = {};
        n.freeSeat = true;
        const uint64_t t = clashFor(n, 1, 25000, a);
        CHECK(t >= 700 && t < 800 && a[1] == 1 && a[2] == 0);
    }
    {   // a car of one seat: out, and once the orders do not help, taken out
        int a[4] = {};
        n.freeSeat = false;
        CHECK(clashFor(n, 2, 25000, a) < 800);
        int b[4] = {};
        const uint64_t t = clashFor(n, 3, 25000, b);
        CHECK(b[1] == 0 && b[2] == 3 && b[3] == 1 && t < 5500);
    }
    {   // the move did not work: out, not moved for ever
        int a[4] = {};
        n.freeSeat = true;
        CHECK(clashFor(n, 2, 25000, a) < 2400 && a[1] == 1);
    }
    n.refused = false;
    {   // not refused: only once the other says they sit there too
        int a[4] = {};
        CHECK(clashFor(n, 1, 25000, a) == 25000);
        n.holderSits = true;
        const uint64_t t = clashFor(n, 1, 25000, a);
        CHECK(t >= 1500 && t < 1600);
    }
    {   // left alone: our seat, nobody's, a player who is not here, one we just asked for, one we are getting out of
        const auto quiet = [&](seatclash::Now q) {
            int a[4] = {};
            CHECK(clashFor(q, 1, 25000, a) == 25000 && a[1] + a[2] + a[3] == 0);
        };
        seatclash::Now q = n;
        q.refused = true;
        seatclash::Now own = q, free = q, gone = q, asks = q, leaves = q, foot = q, none = q;
        own.holder = own.me, free.holder = 0, gone.holderHere = false, asks.asking = true, leaves.gettingOut = true, foot.car = 0, none.seat = -3;
        for (const seatclash::Now& one : {own, free, gone, asks, leaves, foot, none}) quiet(one);
    }
    {   // pulled out of it (23:27 in the log: out 1.6 s later by itself): given its time, then out, never moved aside
        n.jackedAt = 1;
        int a[4] = {};
        CHECK(clashFor(n, 1, 1650, a, 0) == 1650 && a[2] == 0);
        const uint64_t t = clashFor(n, 2, 25000, a, 0);
        CHECK(t >= 4000 && t < 4100 && a[1] == 0);
    }
    {   // an answer in our favour ends it; a new clash begins anew
        const seatclash::Params k;
        seatclash::Clash c;
        seatclash::Now q = n;
        q.jackedAt = 0, q.refused = true;
        CHECK(c.step(k, q, 1000) == seatclash::Do::NONE);
        q.holder = q.me;
        CHECK(c.step(k, q, 1600) == seatclash::Do::NONE);
        q.holder = 126;
        CHECK(c.step(k, q, 1800) == seatclash::Do::NONE);
        CHECK(c.step(k, q, 2400) == seatclash::Do::NONE);
        CHECK(c.step(k, q, 2500) == seatclash::Do::MOVE);
    }
}

int main() {
    clash();
    const Params k;
    {  // Comes off a bike 300 ms after it is put, three times, then holds.
        Keep s;
        s.at(5, -1);
        CHECK(!s.sits(k, 10000, false));
        CHECK(s.off(k, 10300, 10000) && !s.hard());  // the first time as before, at once
        CHECK(!s.off(k, 10316, 10300));              // not each frame
        CHECK(s.off(k, 10500, 10300) && s.hard());   // it did not take: harder
        CHECK(!s.sits(k, 10516, false));
        CHECK(s.off(k, 10800, 10500) && s.cameOff == 2);
        for (uint64_t t = 10816; t < 15000; t += 16) CHECK(!s.sits(k, t, false));
        CHECK(s.off(k, 15000, 10800) && !s.hard());  // it held: the count began again
    }
    {  // One that never holds is not put back five times a second for good.
        int puts = 0;
        offFor(16, 20000, true, 1000, &puts);
        CHECK(puts >= 20 && puts <= 27);
    }
    {  // Knocked off, put back and off again twice: most of a second behind its bike each time before, a tenth now.
        const uint64_t before = offFor(100, 6000, false, 3), now = offFor(100, 6000, true, 3);
        CHECK(before > 2500 && now < 400);
        CHECK(offFor(100, 6000, true, 0) == 0);
    }
    {  // Never seen in that seat: only the old rule puts it there.
        Keep s;
        s.at(5, 0);
        CHECK(!s.off(k, 5000, 0));
        s.sits(k, 6000, false);
        CHECK(s.off(k, 6300, 6000));
        s.at(5, 1);  // its player moved over
        CHECK(!s.off(k, 6600, 6300) && !s.sat);
        s.at(6, 1);  // or to another car
        CHECK(!s.off(k, 6900, 6300) && s.cameOff == 0);
    }
    {  // Gets out of a burning car by itself: put back before it is out, and again if it starts again.
        Keep s;
        s.at(5, -1);
        CHECK(!s.sits(k, 1000, false));
        CHECK(!s.sits(k, 2000, true));
        CHECK(!s.sits(k, 2050, true));
        CHECK(s.sits(k, 2100, true));
        CHECK(!s.sits(k, 2116, true));   // the order takes a moment
        CHECK(!s.sits(k, 2700, true));
        CHECK(s.sits(k, 2800, true));    // it did not take it
        CHECK(!s.sits(k, 2816, false));
        CHECK(!s.sits(k, 3600, true) && s.sits(k, 3700, true));
    }
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
