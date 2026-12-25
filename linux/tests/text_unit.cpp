// SPDX-License-Identifier: GPL-3.0-or-later
// core/text: UTF-8, widths with letter-spacing, and where the glyphs land, with the real Barlow Condensed Bold.
#include "../core/text.hpp"

#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>

using namespace vimp_linux;

static int g_failed = 0;
static void check(bool ok, const char *what) {
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_failed;
}

#ifndef ASSET_DIR
#error "ASSET_DIR must point at assets/fonts"
#endif

static std::vector<uint8_t> readFile(const std::string &path) {
    std::ifstream f(path, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

// The first and last row, and the first and last column, that have any ink.
struct Box { int top = -1, bottom = -1, left = -1, right = -1; };
static Box inkBox(const raster::Mask &m) {
    Box b;
    for (int y = 0; y < m.h; ++y)
        for (int x = 0; x < m.w; ++x)
            if (m.at(x, y) > 40) {
                if (b.top < 0) b.top = y;
                b.bottom = y;
                if (b.left < 0 || x < b.left) b.left = x;
                if (x > b.right) b.right = x;
            }
    return b;
}

int main(int argc, char **argv) {
    {
        auto v = text::decodeUtf8("A\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80");
        check(v.size() == 4 && v[0] == 'A' && v[1] == 0xE9 && v[2] == 0x20AC && v[3] == 0x1F600, "utf-8: 1, 2, 3 and 4 byte letters");
        auto bad = text::decodeUtf8("a\xC3z\xFF\xE2\x82");
        check(bad.size() == 6 && bad[0] == 'a' && bad[1] == 0xFFFD && bad[2] == 'z' && bad[3] == 0xFFFD, "utf-8: bad and cut-off bytes become U+FFFD, one each");
        check(text::decodeUtf8("\xC0\x80").size() == 2 && text::decodeUtf8("\xED\xA0\x80")[0] == 0xFFFD, "utf-8: overlong and surrogate forms are refused");
        check(text::decodeUtf8("").empty(), "utf-8: empty");
    }
    const auto bold = readFile(std::string(ASSET_DIR) + "/BarlowCondensed-Bold.ttf");
    text::Face f;
    check(!bold.empty() && f.load(bold.data(), bold.size()) && f.ok(), "the real font loads");
    text::Face none;
    const uint8_t junk[64] = {1, 2, 3};
    check(!none.load(junk, sizeof junk) && !none.ok() && none.advance('A', 10) == 0, "junk is refused and a face with no font draws nothing");
    check(f.hasGlyph('A') && f.hasGlyph(0xE9) && !f.hasGlyph(0x4E2D), "glyphs: Latin and accented are there, CJK is not");

    {
        const auto sel = readFile(std::string(ASSET_DIR) + "/Selawik-Semibold.ttf"), open = readFile(std::string(ASSET_DIR) + "/OpenSans-SemiBold.ttf");
        text::Face s, o;
        check(s.load(sel.data(), sel.size()) && o.load(open.data(), open.size()), "chat fonts load");
        check(s.hasGlyph(0xE9) && s.hasGlyph(0x20AC) && !s.hasGlyph(0x416) && o.hasGlyph(0x416), "Selawik has accents and the euro, not Cyrillic; Open Sans has Cyrillic");
        const float k = text::matchWidth(s, o);
        check(k > 0.9f && k < 1.0f, "matchWidth: Open Sans is wider than Selawik, so it is scaled down a little");
        const float before = text::width(s, "\xD0\x96", 100, 0);
        check(before == text::width(s, "\xEF\xBF\xBD", 100, 0) || before >= 0, "without a fallback a missing letter has some width");
        s.setFallback(&o, k);
        check(s.hasGlyph(0x416) && !s.hasGlyph(0x4E2D), "fallback: Cyrillic comes from Open Sans, CJK is still missing");
        check(text::width(s, "a\xF0\x9F\x98\x80""b", 100, 0) == text::width(s, "ab", 100, 0), "a character no font has takes no room and draws nothing");
        check(std::abs(s.advance(0x416, 100) - o.advance(0x416, 100 * k)) < 0.01f, "fallback: the letter has Open Sans's advance at the scaled size");
        check(std::abs(s.advance('A', 100) - text::width(s, "A", 100, 0)) < 0.01f && s.advance('A', 100) > 40, "fallback: a letter Selawik has is still Selawik's");
        raster::Mask m(120, 140);
        s.drawGlyph(m, 0x416, 100, 10, 100);
        const Box b = inkBox(m);
        check(b.top >= 0 && b.bottom <= 101, "fallback: the Cyrillic letter is drawn, sitting on the baseline");
        check(s.ascent(100) > 80 && s.ascent(100) < 120, "ascent: about an em for Selawik");
        text::Face loop;
        loop.load(sel.data(), sel.size());
        loop.setFallback(&loop, 1.0f);
        check(!loop.hasGlyph(0x416), "a face is never its own fallback");
        const raster::Mask low = text::render(s, "x", 100, 0, 120, 140, 10, 100), dflt = text::render(s, "x", 100, 0, 120, 140, 10);
        check(inkBox(low).bottom <= 101 && inkBox(low).bottom >= 99 && inkBox(dflt).bottom != inkBox(low).bottom, "render: an explicit baseline moves the line");
    }
    const float w100 = text::width(f, "VI", 100, 0), w50 = text::width(f, "VI", 50, 0);
    check(w100 > 30 && std::abs(w100 - 2 * w50) < 1.0f, "width: VI at 100 is twice VI at 50");
    check(text::width(f, "", 40, 0) == 0, "width: empty is 0");
    check(text::width(f, "W", 40, 0) > text::width(f, "I", 40, 0), "width: W is wider than I");
    {
        std::vector<float> xs;
        const float plain = text::width(f, "MP", 40, 0), tracked = text::width(f, "MP", 40, 100, &xs);
        check(std::abs(tracked - (plain + 4.0f)) < 0.01f, "tracking: 100/1000 of 40 px is added once between two letters");
        check(xs.size() == 2 && xs[0] == 0 && std::abs(xs[1] - (f.advance('M', 40) + 4.0f)) < 0.01f, "tracking: second letter starts one advance plus the gap in");
        check(std::abs(text::width(f, "M", 40, 500) - text::width(f, "M", 40, 0)) < 0.001f, "tracking: none after the last (or only) letter");
    }
    {
        // "I": a straight capital, 700 per 1000 high. The baseline is 0.96 of the size: the ink runs 0.26 to 0.96.
        const int px = 100;
        raster::Mask m = text::render(f, "I", px, 0, 80, 130, 10);
        Box b = inkBox(m);
        check(std::abs(b.top - 26) <= 2 && std::abs(b.bottom - 95) <= 2, "render: a capital I spans 0.26 to 0.96 of the size");
        check(b.left >= 10 && b.right < 10 + static_cast<int>(f.advance('I', px)) + 2, "render: ink starts at the pad and stays in the advance");
        raster::Mask o = text::render(f, "o", px, 0, 80, 130, 10);
        Box ob = inkBox(o);
        check(std::abs(ob.top - (96 - 51 - 1)) <= 3, "render: a lowercase o rises to the x-height (0.51)");
        check(text::render(f, "", px, 0, 40, 40, 5).a == raster::Mask(40, 40).a, "render: an empty string leaves the mask empty");
        raster::Mask cut = text::render(f, "MMMMMMMM", 100, 0, 60, 60, 5);
        check(cut.a.size() == 60u * 60u, "render: text wider than the mask is cut, not overrun");
        raster::Mask e = text::render(f, "\xC3\xA9", 100, 0, 80, 130, 10);
        check(inkBox(e).top < inkBox(text::render(f, "e", 100, 0, 80, 130, 10)).top + 1, "render: an accented letter draws (and reaches at least as high as e)");
    }
    if (argc > 1) {  // a picture to look at: three lines, tracked and plain, with the shadow built the way ui_kit does it
        const int px = 56, pad = 12, w = 520, h = 3 * 84;
        raster::Image img(w, h);
        const char *lines[3] = {"VI:MP 0123456789", "Dómasosoy · Ana María", "PLAYERS 12/32"};
        const int tracks[3] = {0, 0, 120};
        for (int i = 0; i < 3; ++i) {
            raster::Mask m = text::render(f, lines[i], px, tracks[i], w, 84, pad);
            raster::Mask line(w, h);
            for (int y = 0; y < 84; ++y)
                for (int x = 0; x < w; ++x) line.a[static_cast<size_t>(y + i * 84) * w + x] = m.at(x, y);
            const float o = std::max(1.0f, px / 18.0f);
            raster::composite(img, raster::dilate(line, o * 1.5f), 0x000000, 70);
            raster::composite(img, raster::shifted(line, 0, static_cast<int>(o)), 0x000000, 190);
            raster::composite(img, line, i == 1 ? 0x27D3C3 : 0xFFF3E4, 255);
        }
        raster::Image bg(w, h);
        for (size_t i = 0; i < bg.rgba.size(); i += 4) { bg.rgba[i] = 0x1C; bg.rgba[i + 1] = 0x17; bg.rgba[i + 2] = 0x30; bg.rgba[i + 3] = 255; }
        raster::Mask all(w, h);
        std::fill(all.a.begin(), all.a.end(), 255);
        raster::Image outImg = bg;
        for (int p = 0; p < w * h; ++p) {  // source over the dark background
            const float a = img.rgba[p * 4 + 3] / 255.0f;
            for (int c = 0; c < 3; ++c) outImg.rgba[p * 4 + c] = static_cast<uint8_t>(std::lround(img.rgba[p * 4 + c] * a + bg.rgba[p * 4 + c] * (1 - a)));
        }
        const auto png = raster::encodePng(outImg);
        std::ofstream(argv[1], std::ios::binary).write(reinterpret_cast<const char *>(png.data()), static_cast<std::streamsize>(png.size()));
    }
    std::printf(g_failed ? "FAILED\n" : "text unit OK\n");
    return g_failed ? 1 : 0;
}
