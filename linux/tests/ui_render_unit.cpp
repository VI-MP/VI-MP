// SPDX-License-Identifier: GPL-3.0-or-later
// core/ui_render: the pictures ui_kit.h needs, with the real Barlow Condensed fonts.
#include "../core/ui_render.hpp"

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

static std::vector<uint8_t> readFile(const std::string &name) {
    std::ifstream f(std::string(ASSET_DIR) + "/" + name, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

struct Px { int r, g, b, a; };
static Px at(const raster::Image &i, int x, int y) {
    const size_t o = (static_cast<size_t>(y) * i.w + x) * 4;
    return {i.rgba[o], i.rgba[o + 1], i.rgba[o + 2], i.rgba[o + 3]};
}
static bool inkAt(const raster::Image &i, int x, int y, int min = 200) { return at(i, x, y).a >= min; }

static void save(const raster::Image &on, const char *path) {
    const auto png = raster::encodePng(on);
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char *>(png.data()), static_cast<std::streamsize>(png.size()));
}

int main(int argc, char **argv) {
    const auto semi = readFile("BarlowCondensed-SemiBold.ttf"), black = readFile("BarlowCondensed-BlackItalic.ttf");
    text::Face fs, fb;
    check(fs.load(semi.data(), semi.size()) && fb.load(black.data(), black.size()), "both fonts load");

    {
        const auto sel = readFile("Selawik-Semibold.ttf"), open = readFile("OpenSans-SemiBold.ttf");
        text::Face s, o;
        check(s.load(sel.data(), sel.size()) && o.load(open.data(), open.size()), "chat fonts load");
        s.setFallback(&o, text::matchWidth(s, o));
        const auto p = uirender::plain(s, "Hola \xC2\xBFqu\xC3\xA9? \xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82", 20, 0xFFF3E4);
        check(p.pad == 2 && p.adv == std::ceil(text::width(s, "Hola \xC2\xBFqu\xC3\xA9? \xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82", 20, 0)),
              "plain: pad 2, adv is the ceiling of the width");
        check(p.img.w == static_cast<int>(p.adv) + 5 && p.img.h == 28, "plain: picture is adv+2*pad+1 by ceil(1.3*px)+2");
        int ink = 0, dark = 0, clear = 0;
        for (int y = 0; y < p.img.h; ++y)
            for (int x = 0; x < p.img.w; ++x) {
                const uint8_t* q = &p.img.rgba[(static_cast<size_t>(y) * p.img.w + x) * 4];
                if (q[3] > 200 && q[0] > 200) ++ink;
                if (q[3] > 100 && q[0] < 40) ++dark;
                if (q[3] == 0) ++clear;
            }
        check(ink > 60 && dark > 20 && clear > p.img.w * p.img.h / 4, "plain: light ink, a dark edge beside it, the rest clear");
        const auto e = uirender::plain(s, "", 20, 0xFFFFFF);
        check(e.adv == 0 && e.img.w == 5, "plain: empty text is an empty picture");
    }
    check(uirender::lean(100) == 21 && uirender::lean(54) == 11 && uirender::lean(0) == 0, "lean: 12 degrees, rounded as kit::lean");

    {
        const auto p = uirender::text(fs, "Hello", 40, 0, 0xFF4F8B, false);
        check(p.pad == 12 && p.adv == std::ceil(text::width(fs, "Hello", 40, 0)), "text: pad is px/4+2 and adv is the ceiling of the width");
        check(p.img.w == static_cast<int>(p.adv) + 24 && p.img.h == 48 + 12, "text: picture is adv+2*pad by ceil(1.2*px)+pad");
        int ink = 0, wrong = 0;
        for (int y = 0; y < p.img.h; ++y)
            for (int x = 0; x < p.img.w; ++x) {
                const Px q = at(p.img, x, y);
                if (q.a == 255) { ++ink; if (q.r != 0xFF || q.g != 0x4F || q.b != 0x8B) ++wrong; }
            }
        check(ink > 100 && wrong == 0, "text: solid pixels are exactly the colour asked for, with no shadow");
        check(!inkAt(p.img, 0, 0, 1) && !inkAt(p.img, p.img.w - 1, p.img.h - 1, 1), "text: corners stay clear");
    }
    {
        const auto plain = uirender::text(fs, "I", 100, 0, 0xFFFFFF, false);
        const auto shad = uirender::text(fs, "I", 100, 0, 0xFFFFFF, true);
        int below = 0;
        for (int y = 0; y < shad.img.h; ++y)
            for (int x = 0; x < shad.img.w; ++x)
                if (at(plain.img, x, y).a == 0 && at(shad.img, x, y).a > 150) ++below;
        int halo = 0;
        for (int y = 0; y < shad.img.h; ++y)
            for (int x = 0; x < shad.img.w; ++x)
                if (at(plain.img, x, y).a == 0 && at(shad.img, x, y).a > 0) ++halo;
        check(below > 20, "shadow: a hard dark edge shows one step below the letter");
        check(halo > below, "shadow: a soft halo reaches further than the hard edge");
        bool solid = true;
        for (int y = 0; y < plain.img.h; ++y)
            for (int x = 0; x < plain.img.w; ++x)
                if (at(plain.img, x, y).a == 255 && (at(shad.img, x, y).a != 255 || at(shad.img, x, y).r != 255)) solid = false;
        check(solid, "shadow: the letter itself is drawn on top, unchanged");
        const Px far = at(shad.img, shad.img.w - 1, 0);
        check(far.a == 0, "shadow: nothing far from the letter");
    }
    {
        const auto a = uirender::text(fs, "MP", 40, 0, 0xFFFFFF, false), b = uirender::text(fs, "MP", 40, 150, 0xFFFFFF, false);
        check(b.adv > a.adv + 5.0f, "tracking: the same letters are wider with letter-spacing");
    }
    {
        const auto e = uirender::text(fs, "", 40, 0, 0xFFFFFF, true);
        check(e.adv == 0 && e.img.w == 2 * e.pad && e.img.h > 0, "text: an empty string is a blank picture, not a crash");
    }
    {
        const auto p = uirender::shape(0, 100, 50, 0x27D3C3);
        const int l = static_cast<int>(uirender::lean(50));
        check(p.w == 100 && p.h == 50 && l == 11, "shape: parallelogram size and lean");
        check(!inkAt(p, 2, 1) && inkAt(p, l + 6, 1), "shape: the top edge starts one lean in");
        check(inkAt(p, 3, 48) && !inkAt(p, 100 - 3, 48), "shape: the bottom edge is shifted the other way");
        const Px c = at(p, 50, 25);
        check(c.a == 255 && c.r == 0x27 && c.g == 0xD3 && c.b == 0xC3, "shape: filled with the colour");
        const auto t = uirender::shape(1, 11, 50, 0xFF4F8B);
        check(inkAt(t, 0, 0) && inkAt(t, 9, 0) && !inkAt(t, 10, 49) && inkAt(t, 0, 40) && !inkAt(t, 9, 40), "shape: the plate end is a right triangle, tall on the left");
        check(uirender::shape(0, 0, 5, 0).w == 0 && uirender::shape(1, 4, -3, 0).rgba.empty(), "shape: no size, no picture");
    }
    {
        const int px = 60;
        const auto L = uirender::logo(fb, px, 0xFFF3E4, 0xFF4F8B, 0x27D3C3);
        check(L.adv == uirender::logoAdvance(fb, px) && L.adv > px, "logo: the advance matches logoAdvance");
        bool flam = false, aqua = false, sand = false;
        for (int y = 0; y < L.img.h; ++y)
            for (int x = 0; x < L.img.w; ++x) {
                const Px q = at(L.img, x, y);
                if (q.a != 255) continue;
                if (q.r == 0xFF && q.g == 0x4F && q.b == 0x8B) flam = true;
                if (q.r == 0x27 && q.g == 0xD3 && q.b == 0xC3) aqua = true;
                if (q.r == 0xFF && q.g == 0xF3 && q.b == 0xE4) sand = true;
            }
        check(flam && aqua && sand, "logo: letters in the first colour, the two squares in the other two");
        int top = 0, low = 0;
        for (int y = 0; y < L.img.h; ++y)
            for (int x = 0; x < L.img.w; ++x) {
                const Px q = at(L.img, x, y);
                if (q.a == 255 && q.r == 0xFF && q.g == 0x4F && q.b == 0x8B) top += y;
                if (q.a == 255 && q.r == 0x27 && q.g == 0xD3 && q.b == 0xC3) low += y;
            }
        check(top < low, "logo: the flamingo square sits above the aqua one");
        const auto mono = uirender::logo(fb, px, 0xFFF3E4, 0xFFF3E4, 0xFFF3E4);
        bool other = false;
        for (int i = 0; i < mono.img.w * mono.img.h; ++i) {
            const Px q = at(mono.img, i % mono.img.w, i / mono.img.w);
            if (q.a == 255 && (q.r != 0xFF || q.g != 0xF3 || q.b != 0xE4)) other = true;
        }
        check(!other, "logo: one colour for all three when the caller asks for it");
    }
    if (argc > 1) {
        raster::Image sheet(560, 330);
        for (size_t i = 0; i < sheet.rgba.size(); i += 4) { sheet.rgba[i] = 0x1C; sheet.rgba[i + 1] = 0x17; sheet.rgba[i + 2] = 0x30; sheet.rgba[i + 3] = 255; }
        auto put = [&](const raster::Image &s, int ox, int oy) {
            for (int y = 0; y < s.h; ++y)
                for (int x = 0; x < s.w; ++x) {
                    if (ox + x >= sheet.w || oy + y >= sheet.h) continue;
                    const size_t o = (static_cast<size_t>(y) * s.w + x) * 4, d = (static_cast<size_t>(oy + y) * sheet.w + ox + x) * 4;
                    const float a = s.rgba[o + 3] / 255.0f;
                    for (int c = 0; c < 3; ++c) sheet.rgba[d + c] = static_cast<uint8_t>(std::lround(s.rgba[o + c] * a + sheet.rgba[d + c] * (1 - a)));
                }
        };
        put(uirender::logo(fb, 90, 0xFFF3E4, 0xFF4F8B, 0x27D3C3).img, 10, 5);
        put(uirender::text(fs, "Ana María  ·  Dómasosoy", 34, 0, 0xFFF3E4, true).img, 10, 130);
        put(uirender::text(fs, "PLAYERS 12/32", 22, 140, 0xA99FC2, false).img, 10, 190);
        put(uirender::shape(0, 150, 36, 0xFF4F8B), 10, 250);
        put(uirender::shape(0, 80, 36, 0xFF9A4D), 170, 250);
        put(uirender::shape(0, 40, 36, 0x27D3C3), 260, 250);
        put(uirender::shape(1, 8, 36, 0x0B0914), 320, 250);
        save(sheet, argv[1]);
    }
    std::printf(g_failed ? "FAILED\n" : "ui_render unit OK\n");
    return g_failed ? 1 : 0;
}
