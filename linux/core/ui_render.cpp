// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui_render.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace vimp_linux::uirender {

Picture text(const text::Face &f, const std::string &s, int px, int track, uint32_t rgb, bool shadow) {
    Picture p;
    p.adv = std::ceil(text::width(f, s, px, track));
    p.pad = px / 4 + 2;
    const int w = static_cast<int>(p.adv) + 2 * p.pad;
    const int h = static_cast<int>(std::ceil(px * 1.2f)) + p.pad;
    p.img = raster::Image(w, h);
    const raster::Mask ink = text::render(f, s, px, track, w, h, p.pad);
    if (shadow) {
        const float o = std::max(1.0f, px / 18.0f);
        raster::composite(p.img, raster::dilate(ink, o * 1.5f), 0x000000, 70);
        raster::composite(p.img, raster::shifted(ink, 0, static_cast<int>(std::lround(o))), 0x000000, 190);
    }
    raster::composite(p.img, ink, rgb, 255);
    return p;
}

Picture plain(const text::Face &f, const std::string &s, int px, uint32_t rgb) {
    Picture p;
    p.adv = std::ceil(text::width(f, s, px, 0));
    p.pad = 2;
    const int w = static_cast<int>(p.adv) + 2 * p.pad + 1;
    const int h = static_cast<int>(std::ceil(px * 1.3f)) + 2;
    p.img = raster::Image(w, h);
    const raster::Mask ink = text::render(f, s, px, 0, w, h, p.pad, std::round(f.ascent(static_cast<float>(px))));
    raster::composite(p.img, raster::shifted(ink, 1, 1), 0x000000, 191);
    raster::composite(p.img, ink, rgb, 255);
    return p;
}

raster::Image shape(int kind, int w, int h, uint32_t rgb) {
    raster::Image img(std::max(w, 0), std::max(h, 0));
    if (w <= 0 || h <= 0) return img;
    const float l = lean(static_cast<float>(h)), fw = static_cast<float>(w), fh = static_cast<float>(h);
    const std::vector<raster::Point> poly = kind == 0
        ? std::vector<raster::Point>{{l, 0}, {fw, 0}, {fw - l, fh}, {0, fh}}
        : std::vector<raster::Point>{{0, 0}, {fw, 0}, {0, fh}};
    raster::composite(img, raster::fillPolygon(w, h, poly), rgb, 255);
    return img;
}

float logoAdvance(const text::Face &f, int px) {
    const float vi = text::width(f, "VI", px, 0), mp = text::width(f, "MP", px, 0);
    const float d = std::round(px * 0.17f), gapL = px * 0.07f, gapR = px * 0.09f, sk = lean(d);
    return std::ceil(vi + gapL + d + sk + gapR + mp);
}

Picture logo(const text::Face &f, int px, uint32_t rgb, uint32_t top, uint32_t low) {
    Picture p;
    const float vi = text::width(f, "VI", px, 0);
    const float d = std::round(px * 0.17f), gapL = px * 0.07f, gapR = px * 0.09f, sk = lean(d);
    p.pad = px / 4 + 2;
    p.adv = logoAdvance(f, px);
    const int w = static_cast<int>(p.adv) + 2 * p.pad;
    const int h = static_cast<int>(std::ceil(px * 1.2f)) + 2;
    p.img = raster::Image(w, h);
    const float ox = static_cast<float>(p.pad), dx = ox + vi + gapL;
    const float baseline = std::round(text::kBaseline * static_cast<float>(px));
    raster::Mask letters(w, h);
    auto word = [&](const char *s, float x) {
        for (char32_t cp : text::decodeUtf8(s)) {
            f.drawGlyph(letters, cp, static_cast<float>(px), x, baseline);
            x += f.advance(cp, static_cast<float>(px));
        }
    };
    word("VI", ox);
    word("MP", dx + d + sk + gapR);
    raster::composite(p.img, letters, rgb, 255);
    const float mid = px * 0.61f, gap = px * 0.15f;
    const float y1 = std::round(mid - gap / 2 - d), y2 = std::round(mid + gap / 2);
    const std::vector<raster::Point> a1 = {{dx + sk + sk * 0.6f, y1}, {dx + sk + sk * 0.6f + d, y1}, {dx + sk * 0.6f + d, y1 + d}, {dx + sk * 0.6f, y1 + d}};
    const std::vector<raster::Point> a2 = {{dx + sk, y2}, {dx + sk + d, y2}, {dx + d, y2 + d}, {dx, y2 + d}};
    raster::composite(p.img, raster::fillPolygon(w, h, a1), top, 255);
    raster::composite(p.img, raster::fillPolygon(w, h, a2), low, 255);
    return p;
}

}  // namespace vimp_linux::uirender
