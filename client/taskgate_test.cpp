// taskgate_test: which copies are given no new order (taskgate.h), no game.
#include <cstdio>

#include "taskgate.h"

namespace {
int fails = 0;
void check(bool ok, const char* what) {
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok) ++fails;
}
}  // namespace

int main() {
    using namespace taskgate;
    check(block([](Cond) { return kNo; }) == nullptr, "a healthy standing ped is given orders");
    for (int c = 0; c < kConds; ++c) {
        bool only = block([c](Cond q) { return q == c ? kYes : kNo; }) != nullptr;
        check(only, "each condition blocks on its own");
        int calls = 0;
        block([&](Cond q) { ++calls; return q == c ? kYes : kNo; });
        check(calls == c + 1, "the checks stop at the first that blocks");
    }
    check(block([](Cond) { return kUnreadable; }) != nullptr, "an unreadable answer blocks");
    check(block([](Cond q) { return q == FALLING ? kYes : kNo; }, true) == nullptr, "fall_ok: a fall does not block");
    check(block([](Cond q) { return q == RAGDOLL ? kYes : kNo; }, true) != nullptr, "fall_ok: a ragdoll still does");
    {
        auto cutAfter = [](bool upright, float mps, unsigned long long blowAt) {  // ms, 0: never in 4 s
            UpCut u;
            for (unsigned long long t = 16; t < 4000; t += 16)
                if (u.due(upright, mps, blowAt && t >= blowAt, 1000 + t)) return t;
            return 0ull;
        };
        check(cutAfter(true, 4.2f, 0) >= 300 && cutAfter(true, 4.2f, 0) < 400, "a get-up with its player running off is cut");
        check(cutAfter(true, 0, 1400) >= 1400 && cutAfter(true, 0, 1400) < 1450, "and one that a blow would be lost to");
        check(!cutAfter(true, 0, 0), "one with nothing to do is left to end");
        check(!cutAfter(false, 4.2f, 100), "one whose player went down is not cut");
        UpCut u;
        check(!u.due(true, 4, false, 1000) && !u.due(true, 4, false, 1500), "two short ones are not one long one");
        check(u.due(true, 4, false, 1590) == false && u.due(true, 4, false, 1680) == false && u.due(true, 4, false, 1770) == false && u.due(true, 4, false, 1860), "each is timed from its start");
        check(!u.due(true, 4, false, 1876), "and it is cut once a second at most");
    }
    printf(fails ? "\n%d FAILED\n" : "\nall passed\n", fails);
    return fails ? 1 : 0;
}
