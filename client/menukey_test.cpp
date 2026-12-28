#include <cstdio>

#include "menukey.h"

static int g_fail = 0;

static void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++g_fail;
    }
}

int main() {
    using menukey::Binding;
    using menukey::inForce;
    using menukey::opens;
    constexpr int F2 = 0x71, F7 = 0x76, F12 = 0x7B;
    check(inForce(F2, 0, false) == Binding{F2, true}, "no server key: F2");
    check(inForce(0, 0, false) == Binding{F2, true}, "a menu_key that is not a key: F2");
    check(inForce(F2, F7, false) == Binding{F7, true}, "the server's key; the default written down does not hide it");
    check(inForce(F12, F7, false) == Binding{F12, true}, "the player's own key wins over the server's");
    check(inForce(F12, 0, true) == Binding{F12, true}, "and over a server that has none");
    check(inForce(F2, 0, true) == Binding{F2, false}, "a server with none: F2 by itself is free");

    const Binding usual{F2, true}, none{F2, false};
    check(opens(usual, false, false) && opens(usual, true, false), "the key, with Shift or without");
    check(!opens(none, false, false), "none: the key by itself is the resources'");
    check(opens(none, true, false), "none: Shift still opens the menu");
    check(opens(none, false, true), "none: the key still answers a page that asks");

    if (!g_fail) std::printf("menukey: ok\n");
    return g_fail ? 1 : 0;
}
