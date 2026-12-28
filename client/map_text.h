#pragma once

#include <cstdint>
#include <string_view>

namespace map_text {
// Script thread. nullptr means ready. Title lookups can run concurrently on other threads.
const char* init(uintptr_t image, uint32_t build) noexcept;

// A process-lifetime map label, or 0 on invalid input, unsupported build or a full registry.
uint32_t add(std::string_view text) noexcept;

// Whether the title asks this module for its texts (init took hold). put() changes nothing on screen before that.
bool ready() noexcept;

// The game's text for a label, given by a script (AddTextEntry): the title reads it wherever it uses that label, in place of
// its own text if it has one. Script thread only. False on text that is not UTF-8 or too long, or when there is no room left.
bool put(uint32_t label, std::string_view text) noexcept;

// The label has the game's own text again.
void drop(uint32_t label) noexcept;

// The text put() gave a label; nullptr for none.
const char* given(uint32_t label) noexcept;
}  // namespace map_text
