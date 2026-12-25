// SPDX-License-Identifier: GPL-3.0-or-later
// Text for the Linux in-game interface: what client/ui_kit.h gets from GDI+ on Windows (font glyph outlines, widths with
// letter-spacing), on top of stb_truetype. It only ever reads fonts that ship inside the mod: stb_truetype does no
// range checking, so it must not be given a font from anywhere else (THIRD_PARTY.md).
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "raster.hpp"

namespace vimp_linux::text {

// Where the baseline sits, as a fraction of the font size from the top of a line box. ui_kit.h says the capitals of
// Barlow Condensed (700 per 1000 high) sit between about 0.26 and 0.96 of the size on Windows, which puts the baseline
// at 0.96. The font's own metrics say 1.00; this is the number the Windows rendering shows.
constexpr float kBaseline = 0.96f;

// UTF-8 to code points. A byte that is not valid UTF-8 becomes U+FFFD.
std::vector<char32_t> decodeUtf8(const std::string &s);

class Face {
public:
    Face();
    ~Face();
    Face(const Face &) = delete;
    Face &operator=(const Face &) = delete;

    // `data` must stay alive as long as the face does. False if it is not a TrueType font.
    bool load(const uint8_t *data, size_t len);
    bool ok() const;

    // A face to take a letter from when this one lacks it, drawn `scale` times the size so its widths fit this one's.
    // Only the fallback's own letters count, never its fallback's. Not owned: it must outlive this face.
    void setFallback(const Face *fallback, float scale);

    // True if this face, or its fallback, has the letter.
    bool hasGlyph(char32_t cp) const;
    // The font's own ascent for an em of `px` pixels: where its baseline sits below the top of a line.
    float ascent(float px) const;
    // How far the pen moves after `cp`, in pixels, for an em of `px` pixels. No kerning.
    float advance(char32_t cp, float px) const;
    // Adds the glyph's coverage to `m`, with the pen at x (pixels, fractions kept) on the line `baseline`.
    void drawGlyph(raster::Mask &m, char32_t cp, float px, float x, float baseline) const;

private:
    float advanceOwn(char32_t cp, float px) const;
    void drawOwn(raster::Mask &m, char32_t cp, float px, float x, float baseline) const;
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// The width of `s`, with `track` thousandths of the size added after each letter but the last (as ui_kit.h's layout).
// If `xs` is given it receives the x of each letter.
float width(const Face &f, const std::string &s, int px, int track, std::vector<float> *xs = nullptr);

// The outline of `s` as coverage in a w x h mask: the pen starts `pad` pixels in and the baseline is kBaseline * px down.
// `baseline` is the y of the baseline in pixels; below 0 it is kBaseline of the size.
raster::Mask render(const Face &f, const std::string &s, int px, int track, int w, int h, int pad, float baseline = -1);

// How wide `other` has to be drawn, as a fraction of its size, for the sentence "The quick brown fox jumps over the
// lazy dog" to be as wide as it is in `base`: the scale for setFallback.
float matchWidth(const Face &base, const Face &other);

}  // namespace vimp_linux::text
