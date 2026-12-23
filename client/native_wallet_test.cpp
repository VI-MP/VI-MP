// How much a pocket takes, and when a second payment may be made (native_wallet.h). Needs no game.
#include "native_wallet.h"

#include <cstdio>

using namespace native_wallet;

int g_failed = 0;
void check(bool ok, const char* what) {
    if (ok) return;
    std::printf("FAILED: %s\n", what);
    ++g_failed;
}

int main() {
    check(fits(0, 50) == 50, "an empty pocket takes it all");
    check(fits(kPocketLimit - 10, 50) == 10, "only what fits");
    check(fits(kPocketLimit, 1) == 0 && fits(kPocketLimit + 5, 1) == 0, "a full pocket takes nothing");
    check(fits(0, INT64_MAX) == kPocketLimit, "the largest amount does not overflow");
    check(fits(10, 0) == 0 && fits(10, -5) == 0 && fits(-1, 5) == 0, "nothing for a bad amount");

    check(!booking(0, 0, 100, 0), "no payment yet");
    check(booking(1000, 5, 1200, 5), "asked for, not booked yet");
    check(!booking(1000, 5, 1200, 55), "booked");
    check(!booking(1000, 5, 1000 + kBookingMs, 5), "never booked: another may be made");
    if (!g_failed) std::printf("native_wallet_test: ok\n");
    return g_failed ? 1 : 0;
}
