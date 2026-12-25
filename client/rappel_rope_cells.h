#pragma once
#include <array>
#include <cstdint>
namespace rappel_rope_cells {
// Exact 1.0.2.1 wrapper reads the first two and final two cells only.
constexpr std::array<uint64_t,9> make(uint64_t pa,uint64_t pb,uint64_t ra,uint64_t rb) {
    return {pa,pb,0,0,0,0,0,ra,rb};
}
}
