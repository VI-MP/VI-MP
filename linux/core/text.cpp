// SPDX-License-Identifier: GPL-3.0-or-later
#include "text.hpp"

#include <algorithm>
#include <cmath>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"
#pragma GCC diagnostic pop

namespace vimp_linux::text {

struct Face::Impl {
    stbtt_fontinfo info{};
    bool ok = false;
    const Face *fallback = nullptr;
    float fallbackScale = 1.0f;
};

Face::Face() : impl_(new Impl) {}
Face::~Face() = default;

bool Face::load(const uint8_t *data, size_t len) {
    impl_->ok = false;
    if (!data || len < 12) return false;
    const int offset = stbtt_GetFontOffsetForIndex(data, 0);
    if (offset < 0) return false;
    impl_->ok = stbtt_InitFont(&impl_->info, data, offset) != 0;
    return impl_->ok;
}

bool Face::ok() const { return impl_->ok; }

void Face::setFallback(const Face *fallback, float scale) {
    impl_->fallback = fallback == this ? nullptr : fallback;
    impl_->fallbackScale = scale > 0 ? scale : 1.0f;
}

static bool own(const stbtt_fontinfo &info, bool ok, char32_t cp) { return ok && stbtt_FindGlyphIndex(&info, static_cast<int>(cp)) != 0; }

bool Face::hasGlyph(char32_t cp) const {
    return own(impl_->info, impl_->ok, cp) || (impl_->fallback && own(impl_->fallback->impl_->info, impl_->fallback->impl_->ok, cp));
}

float Face::ascent(float px) const {
    if (!impl_->ok) return 0;
    int asc = 0, desc = 0, gap = 0;
    stbtt_GetFontVMetrics(&impl_->info, &asc, &desc, &gap);
    return static_cast<float>(asc) * stbtt_ScaleForMappingEmToPixels(&impl_->info, px);
}

float Face::advance(char32_t cp, float px) const {
    if (!impl_->ok || (cp >= 0x80 && !hasGlyph(cp))) return 0;
    if (!own(impl_->info, true, cp) && impl_->fallback && own(impl_->fallback->impl_->info, impl_->fallback->impl_->ok, cp))
        return impl_->fallback->advanceOwn(cp, px * impl_->fallbackScale);
    return advanceOwn(cp, px);
}

float Face::advanceOwn(char32_t cp, float px) const {
    if (!impl_->ok) return 0;
    int adv = 0, lsb = 0;
    stbtt_GetCodepointHMetrics(&impl_->info, static_cast<int>(cp), &adv, &lsb);
    return static_cast<float>(adv) * stbtt_ScaleForMappingEmToPixels(&impl_->info, px);
}

void Face::drawGlyph(raster::Mask &m, char32_t cp, float px, float x, float baseline) const {
    if (!impl_->ok || cp < 0x20 || (cp >= 0x80 && !hasGlyph(cp))) return;
    if (!own(impl_->info, true, cp) && impl_->fallback && own(impl_->fallback->impl_->info, impl_->fallback->impl_->ok, cp)) {
        impl_->fallback->drawOwn(m, cp, px * impl_->fallbackScale, x, baseline);
        return;
    }
    drawOwn(m, cp, px, x, baseline);
}

void Face::drawOwn(raster::Mask &m, char32_t cp, float px, float x, float baseline) const {
    if (!impl_->ok || cp < 0x20) return;
    const float scale = stbtt_ScaleForMappingEmToPixels(&impl_->info, px);
    const float fx = std::floor(x), fy = std::floor(baseline);
    int w = 0, h = 0, xo = 0, yo = 0;
    unsigned char *bmp = stbtt_GetCodepointBitmapSubpixel(&impl_->info, scale, scale, x - fx, baseline - fy,
                                                          static_cast<int>(cp), &w, &h, &xo, &yo);
    if (!bmp) return;
    for (int row = 0; row < h; ++row) {
        const int py = static_cast<int>(fy) + yo + row;
        if (py < 0 || py >= m.h) continue;
        for (int col = 0; col < w; ++col) {
            const int pxl = static_cast<int>(fx) + xo + col;
            if (pxl < 0 || pxl >= m.w) continue;
            uint8_t &dst = m.a[static_cast<size_t>(py) * m.w + pxl];
            dst = static_cast<uint8_t>(std::min(255, dst + bmp[row * w + col]));
        }
    }
    stbtt_FreeBitmap(bmp, nullptr);
}

std::vector<char32_t> decodeUtf8(const std::string &s) {
    std::vector<char32_t> out;
    size_t i = 0;
    while (i < s.size()) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        int more = 0;
        char32_t cp = c;
        if (c < 0x80) more = 0;
        else if (c >= 0xC2 && c < 0xE0) { more = 1; cp = c & 0x1F; }
        else if (c >= 0xE0 && c < 0xF0) { more = 2; cp = c & 0x0F; }
        else if (c >= 0xF0 && c < 0xF5) { more = 3; cp = c & 0x07; }
        else { out.push_back(0xFFFD); ++i; continue; }
        bool good = more == 0 || i + more < s.size();
        for (int k = 1; good && k <= more; ++k) {
            const unsigned char d = static_cast<unsigned char>(s[i + k]);
            if ((d & 0xC0) != 0x80) good = false;
            else cp = (cp << 6) | (d & 0x3F);
        }
        if (!good || (more == 2 && cp < 0x800) || (more == 3 && (cp < 0x10000 || cp > 0x10FFFF)) || (cp >= 0xD800 && cp <= 0xDFFF)) {
            out.push_back(0xFFFD);
            ++i;
            continue;
        }
        out.push_back(cp);
        i += static_cast<size_t>(more) + 1;
    }
    return out;
}

float width(const Face &f, const std::string &s, int px, int track, std::vector<float> *xs) {
    const std::vector<char32_t> cps = decodeUtf8(s);
    if (cps.empty()) return 0;
    const float extra = static_cast<float>(px) * static_cast<float>(track) / 1000.0f;
    float x = 0;
    for (char32_t cp : cps) {
        if (xs) xs->push_back(x);
        x += f.advance(cp, static_cast<float>(px)) + extra;
    }
    return x - extra;
}

raster::Mask render(const Face &f, const std::string &s, int px, int track, int w, int h, int pad, float baselineAt) {
    raster::Mask m(std::max(w, 0), std::max(h, 0));
    std::vector<float> xs;
    width(f, s, px, track, &xs);
    const std::vector<char32_t> cps = decodeUtf8(s);
    const float baseline = baselineAt >= 0 ? baselineAt : std::round(kBaseline * static_cast<float>(px));
    for (size_t i = 0; i < cps.size(); ++i)
        f.drawGlyph(m, cps[i], static_cast<float>(px), static_cast<float>(pad) + xs[i], baseline);
    return m;
}

float matchWidth(const Face &base, const Face &other) {
    const std::string sample = "The quick brown fox jumps over the lazy dog";
    const float a = width(base, sample, 1000, 0), b = width(other, sample, 1000, 0);
    return a > 0 && b > 0 ? a / b : 1.0f;
}

}  // namespace vimp_linux::text
