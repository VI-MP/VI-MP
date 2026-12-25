// SPDX-License-Identifier: GPL-3.0-or-later
// A small CPU rasteriser for the in-game interface on Linux: what GDI+ does for client/ui_kit.h on Windows. Shapes
// and text are drawn once into a coverage mask, coloured into an RGBA image, and saved as a PNG that the overlay loads
// as a texture. libc and the standard library only.
#pragma once

#include <cstdint>
#include <utility>
#include <vector>

namespace vimp_linux::raster {

struct Point {
    float x, y;
};

// One byte of coverage per pixel, 0 to 255, top row first.
struct Mask {
    int w = 0, h = 0;
    std::vector<uint8_t> a;
    Mask() = default;
    Mask(int width, int height) : w(width), h(height), a(static_cast<size_t>(width) * static_cast<size_t>(height), 0) {}
    uint8_t at(int x, int y) const { return x < 0 || y < 0 || x >= w || y >= h ? 0 : a[static_cast<size_t>(y) * w + x]; }
};

// Straight (not premultiplied) RGBA8, top row first.
struct Image {
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
    Image() = default;
    Image(int width, int height) : w(width), h(height), rgba(static_cast<size_t>(width) * height * 4, 0) {}
};

// The area a polygon covers, anti-aliased (4 sub-rows per pixel, exact horizontal coverage). Pixel (0, 0) spans
// x and y from 0 to 1. Even-odd fill.
Mask fillPolygon(int w, int h, const std::vector<Point> &points);

// Every pixel within `radius` pixels of covered pixels also covered (a soft halo is this at a lower alpha).
Mask dilate(const Mask &m, float radius);

// The mask moved by whole pixels; what moves off the edge is lost.
Mask shifted(const Mask &m, int dx, int dy);

// Draws `m` in 0xRRGGBB at `alpha` (0 to 255) over `img`, which is the same size (source over, straight alpha).
void composite(Image &img, const Mask &m, uint32_t rgb, uint8_t alpha);

// The image as a PNG file (8-bit RGBA, no compression: the files are small and the overlay decodes them once).
std::vector<uint8_t> encodePng(const Image &img);

}  // namespace vimp_linux::raster
