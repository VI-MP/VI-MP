// sharedspot_test: a player's car made where another one stands (sharedspot.h), no game.
#include "sharedspot.h"

#include <cstdio>
#include <map>

static int g_checks = 0, g_failed = 0;
static void check(bool ok, const char* what) {
    ++g_checks;
    if (!ok) ++g_failed, std::printf("FAIL: %s\n", what);
}

int main() {
    using namespace sharedspot;
    Wait w;
    check(!w.over(true, 1000) && !w.over(true, 1250) && w.over(true, 1500), "one with a player in it waits for half a second");
    check(!w.over(false, 1750) && !w.over(true, 9000), "one nobody sits in waits on, and its time starts again");
    check(!w.over(false, 1000000), "for as long as it takes");

    std::map<int, float> off{{1, 0.5f}, {2, 5.0f}, {3, 9.0f}, {4, 1.0f}};
    Passing<int> p;
    p.add(1, off[1], kPedM);
    p.add(2, off[2], kCarM);
    p.add(3, off[3], kCarM);
    p.add(4, off[4], kCarM);
    check(p.n == 3, "one 9 m off does not count");
    std::map<int, int> passed;
    auto frame = [&] {
        passed.clear();
        return p.step([&](int r) { return off[r]; }, [&](int r) { ++passed[r]; });
    };
    check(!frame() && passed.size() == 3 && passed[1] == 1 && passed[2] == 1 && passed[4] == 1, "none of the three touches it");
    off[1] = 3.6f;
    check(!frame() && passed.size() == 2 && !passed.count(1), "who walked out of it");
    off[1] = 1.0f;
    check(!frame() && passed.size() == 2 && !passed.count(1), "is stopped by it from then on");
    off[2] = -1.0f;  // that car is gone
    check(!frame() && passed.size() == 1 && passed[4] == 1, "one that is gone is forgotten");
    off[4] = 7.5f;
    check(frame() && passed.empty() && p.n == 0, "said once, when the last one is apart");
    check(!frame(), "and never again");

    Passing<int> many;
    for (int i = 0; i < 20; ++i) many.add(i, 1.0f, kCarM);
    check(many.n == 8, "8 at most (the game keeps 20 for one thing)");

    std::printf("sharedspot_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
