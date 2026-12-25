#include "drop_carried_input.h"
using namespace drop_carried_input;
constexpr bool verifyRecord() {
    constexpr Record r(0x0807060504030201ull, 0x100F0E0D0C0B0A09ull);
    for (unsigned i = 0; i < 128; ++i)
        if (r.bytes[i] != (i >= 4 && i < 20 ? i - 3 : 0)) return false;
    return true;
}
static_assert(verifyRecord());
static_assert(matches(1,2,1,2));
static_assert(!matches(0,0,0,0));
static_assert(!matches(1,2,1,3));
static_assert(!matches(1,2,3,2));

// The assertions above run at compile time; link as a portable test executable.
int main() { return 0; }
