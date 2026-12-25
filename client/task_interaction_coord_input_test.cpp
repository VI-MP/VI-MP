#include "task_interaction_coord_input.h"
namespace input = task_interaction_coord_input;
constexpr bool verifyCoordinates() {
    constexpr input::Record r(-2.5f, 3.f, 7.f);
    for (auto x : r.prefix) if (x) return false;
    for (auto x : r.tail) if (x) return false;
    return r.coords[0] == -2.5f && r.coords[1] == 3.f && r.coords[2] == 7.f &&
           r.coords[3] == 0.f && r.reserved == 0 && r.mode == 1;
}
static_assert(verifyCoordinates());
static_assert(input::finite(-1, 2, 0));
static_assert(!input::finite(1e100, 2, 3));
static_assert(!input::finite(0, std::numeric_limits<double>::infinity(), 0));
static_assert(!input::finite(0, 0, std::numeric_limits<double>::quiet_NaN()));
constexpr bool verifySelector(uint32_t key) {
    constexpr input::Record defaults(1.f, -2.f, 3.f);
    input::Record selected(key, 1.f, -2.f, 3.f);
    for (unsigned i = 0; i < 8; ++i) {
        if (selected.prefix[i] != (i == 1 ? 2u : i == 3 ? key : 0u)) return false;
    }
    for (unsigned i = 0; i < 4; ++i)
        if (selected.coords[i] != defaults.coords[i]) return false;
    for (auto word : selected.tail) if (word) return false;
    return selected.reserved == 0 && selected.mode == 1;
}
static_assert(verifySelector(1) && verifySelector(0xAAF21138u) && verifySelector(0xffffffffu));
static_assert(input::validSelector(1) && input::validSelector(0xffffffffLL));
static_assert(!input::validSelector(0) && !input::validSelector(-1));
static_assert(!input::validSelector(0x100000000LL));

// The assertions above run at compile time; link as a portable test executable.
int main() { return 0; }
