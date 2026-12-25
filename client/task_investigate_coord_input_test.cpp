#include "task_investigate_coord_input.h"
namespace investigation = task_investigate_coord_input;
constexpr bool verifyInvestigation() {
    constexpr investigation::Record r(-4.f, 0.f, 2.f);
    for (auto word : r.target) if (word) return false;
    for (auto word : r.optionalRefs) if (word) return false;
    for (auto word : r.options) if (word) return false;
    return r.coords[0] == -4.f && r.coords[1] == 0.f && r.coords[2] == 2.f && r.coords[3] == 0.f;
}
static_assert(verifyInvestigation());
static_assert(investigation::valid(0, 0, -1));
static_assert(!investigation::valid(-0., 0, 0));
static_assert(!investigation::valid(1e-100, 0, 0));
static_assert(!investigation::valid(1, 1e100, 0));
static_assert(!investigation::valid(1, 0, std::numeric_limits<double>::infinity()));
static_assert(!investigation::valid(std::numeric_limits<double>::quiet_NaN(), 2, 3));

// The assertions above run at compile time; link as a portable test executable.
int main() { return 0; }
