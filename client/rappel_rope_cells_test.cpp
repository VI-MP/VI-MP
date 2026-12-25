#include "rappel_rope_cells.h"
constexpr auto cells = rappel_rope_cells::make(0x100000000ull, 2, 0xffffffffffffffffull, 4);
static_assert(cells.size() == 9);
static_assert(cells[0] == 0x100000000ull && cells[1] == 2);
static_assert(!cells[2] && !cells[3] && !cells[4] && !cells[5] && !cells[6]);
static_assert(cells[7] == 0xffffffffffffffffull && cells[8] == 4);

// The assertions above run at compile time; link as a portable test executable.
int main() { return 0; }
