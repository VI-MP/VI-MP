// early_test: early.h (the start screen's button, pressed for the player). No game.
#include "early.h"

#include <cstdio>

static int g_fail = 0;
static void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++g_fail;
    }
}

int main() {
    using namespace early;
    const uint64_t t0 = 1000000;
    Presses p;
    check(keyNow(p, t0, t0) == 0 && keyNow(p, t0, t0 + kFirstMs - 1) == 0, "nothing while the game sets up");
    check(keyNow(p, t0, t0 + kFirstMs) == kKeys[0], "then the first key");
    check(keyNow(p, t0, t0 + kFirstMs + kEveryMs - 1) == 0, "one press at a time");
    check(keyNow(p, t0, t0 + kFirstMs + kEveryMs) == kKeys[1], "the next key");
    check(keyNow(p, t0, t0 + kFirstMs + 2 * kEveryMs) == kKeys[2], "the last key");
    check(keyNow(p, t0, t0 + kFirstMs + 3 * kEveryMs) == kKeys[0], "and around again");
    check(!gaveUp(t0, t0 + kGiveUpMs - 1) && gaveUp(t0, t0 + kGiveUpMs), "it gives up");
    check(keyNow(p, t0, t0 + kGiveUpMs) == 0, "and presses nothing after that");
    check(mayShow(true, t0, t0) && !mayShow(false, t0, t0) && !mayShow(false, t0, t0 + kNoDirect3dMs - 1), "the page waits for Direct3D");
    check(mayShow(false, t0, t0 + kNoDirect3dMs), "but not for ever");
    std::printf(g_fail ? "early_test: %d failed\n" : "early_test: all checks passed\n", g_fail);
    return g_fail != 0;
}
