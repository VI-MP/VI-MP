// SPDX-License-Identifier: GPL-3.0-or-later
// The fonts the interface uses, inside the mod. 0 to 3 are Barlow Condensed (client/ui_fonts.rc on Windows), in the
// order ui_kit.h's Font enum has them: SemiBold, Bold, ExtraBold, BlackItalic. 4 and 5 are for chat text, which Windows
// draws in Segoe UI Semibold: Selawik Semibold (the same widths, Latin only) and Open Sans SemiBold for the rest.
#pragma once

#include <cstddef>
#include <cstdint>

const uint8_t *vimp_ui_font(int index, size_t *len);
