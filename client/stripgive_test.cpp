// stripgive_test: a give right after RemoveAllPedWeapons (stripgive.h), no game.
#include "stripgive.h"

#include <cstdio>

static int g_failed = 0, g_checks = 0;
static void check(bool ok, const char* what) {
    ++g_checks;
    if (!ok) {
        ++g_failed;
        std::printf("FAILED: %s\n", what);
    }
}

int main() {
    using namespace stripgive;
    const uint64_t oldItem = 0xA000, newItem = 0xB000;
    {
        State s;
        check(onGive(s, 1000, oldItem) == oldItem, "no strip yet: a weapon the ped has is not given again");
        check(mayDraw(s, 1000, oldItem), "no strip yet: that item is drawn");
        check(onGive(s, 1000, 0) == 0, "no strip yet: a weapon the ped lacks is added");
    }
    {
        State s;
        stripped(s, 5000);
        check(onGive(s, 5000, oldItem) == 0, "same pass as the strip: added again though still listed");
        check(!mayDraw(s, 5000, oldItem), "same pass: the old item is not drawn");
        check(!mayDraw(s, 5100, oldItem), "the old item is still not drawn 100 ms later");
        check(mayDraw(s, 5050, newItem), "the item the game added is drawn");
        check(mayDraw(s, 5000 + kSettleMs, oldItem), "after the settle time the listed item is trusted again");
        check(!mayDraw(s, 5050, 0), "no item: nothing to draw");
    }
    {
        State s;
        stripped(s, 5000);
        check(onGive(s, 5000 + kSettleMs, oldItem) == oldItem, "a give well after the strip trusts the inventory");
        check(mayDraw(s, 5000 + kSettleMs, oldItem), "and draws what is there");
    }
    {
        State s;
        stripped(s, 5000);
        onGive(s, 5000, oldItem);
        stripped(s, 5200);
        check(mayDraw(s, 5300, oldItem) == true, "a new strip forgets the stale item until the next give");
        check(onGive(s, 5300, oldItem) == 0, "and a give after it adds again");
    }
    std::printf("stripgive_test: %d of %d checks passed\n", g_checks - g_failed, g_checks);
    return g_failed ? 1 : 0;
}
