// SPDX-License-Identifier: GPL-3.0-or-later
// The pictures client/ui_kit.h draws with GDI+ on Windows, drawn here on the CPU: a string with its shadow, the slanted
// shapes and the wordmark. Same numbers as ui_kit.h (the 12 degree lean, the shadow's halo and hard edge, the squares of
// the colon), so the two platforms look alike.
#pragma once

#include <cmath>
#include <cstdint>
#include <string>

#include "raster.hpp"
#include "text.hpp"

namespace vimp_linux::uirender {

// kit::lean: every slanted edge leans 12 degrees.
inline float lean(float h) { return std::round(h * 0.2126f); }

struct Picture {
    raster::Image img;
    int pad = 0;
    float adv = 0;
};

// `s` in `rgb` (0xRRGGBB). `adv` is the width of the text; the picture is `adv + 2 * pad` wide.
Picture text(const text::Face &f, const std::string &s, int px, int track, uint32_t rgb, bool shadow);

// Chat text, as kit::plain draws it on Windows: the colour with a dark copy one pixel right and down (alpha 0.75). The
// picture starts at the top of the line box, the baseline is the font's own ascent below it, and the text begins `pad`
// pixels in.
Picture plain(const text::Face &f, const std::string &s, int px, uint32_t rgb);

// kind 0: a parallelogram w x h. kind 1: the slanted right end of a plate, a triangle lean(h) wide.
raster::Image shape(int kind, int w, int h, uint32_t rgb);

// "VI", the two squares of the colon, "MP", in black italic. `top` and `low` are the squares' colours.
Picture logo(const text::Face &blackItalic, int px, uint32_t rgb, uint32_t top, uint32_t low);

// What logo() is wide, without drawing it.
float logoAdvance(const text::Face &blackItalic, int px);

}  // namespace vimp_linux::uirender
