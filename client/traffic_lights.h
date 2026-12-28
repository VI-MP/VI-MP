#pragma once

#include <cstdint>

// The same traffic lights for everyone. The game works out each junction's lights from its own timer, which starts with
// each player's game and stands still in their pause, so two players saw different lights at one junction. The place in
// a junction's cycle is asked in one function; here it is answered from the server's clock instead.
namespace traffic_lights {
// Script thread, once. nullptr means ready; until the first setClock the game's own answer stays.
const char* init(uintptr_t image, uint32_t build) noexcept;

// Script thread, every frame: the clock everyone shares (ms).
void setClock(uint32_t sharedMs) noexcept;

// Where a junction is in its cycle (ms), at `now`: the game's own sum.
constexpr uint32_t place(uint32_t now, uint32_t offset, uint32_t cycle) { return cycle ? (now + offset) % cycle : 0; }
}  // namespace traffic_lights
