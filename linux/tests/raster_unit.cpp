// SPDX-License-Identifier: GPL-3.0-or-later
// core/raster: polygon coverage, masks, compositing, and the PNG encoder checked with a decoder written here.
#include "../core/raster.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>

using namespace vimp_linux::raster;

static int g_failed = 0;
static void check(bool ok, const char *what) {
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_failed;
}

static uint32_t be32(const uint8_t *p) { return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3]; }

static uint32_t crcOf(const uint8_t *p, size_t n) {
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; ++i) {
        c ^= p[i];
        for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
    }
    return ~c;
}

// Reads back a PNG made of stored deflate blocks, checking every length and checksum on the way.
static bool decodePng(const std::vector<uint8_t> &png, Image &out, const char **why) {
    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    if (png.size() < 8 || std::memcmp(png.data(), sig, 8) != 0) { *why = "signature"; return false; }
    size_t at = 8;
    int w = 0, h = 0;
    std::vector<uint8_t> z;
    bool end = false;
    while (at + 12 <= png.size() && !end) {
        const uint32_t len = be32(&png[at]);
        if (at + 12 + len > png.size()) { *why = "chunk length"; return false; }
        if (crcOf(&png[at + 4], len + 4) != be32(&png[at + 8 + len])) { *why = "chunk crc"; return false; }
        const char *type = reinterpret_cast<const char *>(&png[at + 4]);
        if (!std::memcmp(type, "IHDR", 4)) {
            w = int(be32(&png[at + 8]));
            h = int(be32(&png[at + 12]));
            if (png[at + 16] != 8 || png[at + 17] != 6) { *why = "format"; return false; }
        } else if (!std::memcmp(type, "IDAT", 4)) {
            z.insert(z.end(), png.begin() + at + 8, png.begin() + at + 8 + len);
        } else if (!std::memcmp(type, "IEND", 4)) {
            end = true;
        }
        at += 12 + len;
    }
    if (!end || z.size() < 6 || z[0] != 0x78) { *why = "structure"; return false; }
    std::vector<uint8_t> raw;
    size_t p = 2;
    for (;;) {
        if (p + 5 > z.size()) { *why = "block header"; return false; }
        const bool last = z[p] & 1;
        if ((z[p] >> 1 & 3) != 0) { *why = "not stored"; return false; }
        const uint32_t n = z[p + 1] | (uint32_t(z[p + 2]) << 8);
        if ((uint32_t(z[p + 3]) | (uint32_t(z[p + 4]) << 8)) != (~n & 0xFFFF)) { *why = "block nlen"; return false; }
        p += 5;
        if (p + n > z.size()) { *why = "block data"; return false; }
        raw.insert(raw.end(), z.begin() + p, z.begin() + p + n);
        p += n;
        if (last) break;
    }
    uint32_t s1 = 1, s2 = 0;
    for (uint8_t b : raw) { s1 = (s1 + b) % 65521; s2 = (s2 + s1) % 65521; }
    if (p + 4 != z.size() || be32(&z[p]) != ((s2 << 16) | s1)) { *why = "adler"; return false; }
    if (raw.size() != size_t(h) * (size_t(w) * 4 + 1)) { *why = "size"; return false; }
    out = Image(w, h);
    for (int y = 0; y < h; ++y) {
        if (raw[size_t(y) * (w * 4 + 1)] != 0) { *why = "filter"; return false; }
        std::memcpy(&out.rgba[size_t(y) * w * 4], &raw[size_t(y) * (w * 4 + 1) + 1], size_t(w) * 4);
    }
    return true;
}

int main(int argc, char **argv) {
    {
        Mask sq = fillPolygon(8, 8, {{2, 2}, {6, 2}, {6, 6}, {2, 6}});
        check(sq.at(3, 3) == 255 && sq.at(2, 2) == 255 && sq.at(5, 5) == 255, "square: inside is full");
        check(sq.at(1, 1) == 0 && sq.at(6, 6) == 0 && sq.at(7, 3) == 0, "square: outside is empty");
        int total = 0;
        for (uint8_t v : sq.a) total += v;
        check(total == 16 * 255, "square: exactly 16 pixels of area");
    }
    {
        Mask half = fillPolygon(4, 4, {{0.5f, 0}, {4, 0}, {4, 4}, {0.5f, 4}});
        check(half.at(0, 1) >= 126 && half.at(0, 1) <= 129 && half.at(1, 1) == 255, "edge on a half pixel: half coverage");
    }
    {
        // the brand's slanted shape: a parallelogram, 12 degrees (lean = h * 0.2126)
        const float h = 20, l = std::round(h * 0.2126f), w = 60;
        Mask p = fillPolygon(int(w), int(h), {{l, 0}, {w, 0}, {w - l, h}, {0, h}});
        check(p.at(int(w) - 1, 0) >= 220 && p.at(0, int(h) - 1) >= 220 && p.at(int(w) - 1, 0) < 255, "parallelogram: top right and bottom left corners, edge pixels slightly under full");
        check(p.at(0, 0) == 0 && p.at(int(w) - 1, int(h) - 1) == 0, "parallelogram: the other two corners are cut");
        int mid = 0;
        for (int x = 0; x < int(w); ++x) mid += p.at(x, 10) > 0;
        check(mid >= int(w - l) - 1 && mid <= int(w - l) + 1, "parallelogram: a row is as wide as w minus the lean");
    }
    {
        Mask tri = fillPolygon(10, 10, {{0, 0}, {10, 0}, {0, 10}});
        int total = 0;
        for (uint8_t v : tri.a) total += v;
        check(std::abs(total / 255.0 - 50.0) < 1.0, "triangle: area is half the square");
        check(fillPolygon(5, 5, {{1, 1}, {3, 3}}).at(2, 2) == 0, "fewer than 3 points draws nothing");
    }
    {
        Mask dot = fillPolygon(9, 9, {{4, 4}, {5, 4}, {5, 5}, {4, 5}});
        Mask big = dilate(dot, 2.0f);
        check(big.at(4, 4) == 255 && big.at(6, 4) == 255 && big.at(4, 6) == 255, "dilate: reaches the radius");
        check(big.at(7, 4) == 0 && big.at(0, 0) == 0, "dilate: and not beyond");
        Mask down = shifted(dot, 0, 2);
        check(down.at(4, 6) == 255 && down.at(4, 4) == 0, "shifted: moves down");
        check(shifted(dot, 0, 20).a == Mask(9, 9).a, "shifted: off the edge is lost");
    }
    {
        Image img(4, 1);
        Mask full(4, 1);
        std::fill(full.a.begin(), full.a.end(), 255);
        composite(img, full, 0xFF0000, 255);
        check(img.rgba[0] == 255 && img.rgba[1] == 0 && img.rgba[3] == 255, "composite: opaque red on nothing");
        composite(img, full, 0x0000FF, 128);
        check(img.rgba[3] == 255 && img.rgba[2] > 120 && img.rgba[2] < 135 && img.rgba[0] > 120 && img.rgba[0] < 135,
              "composite: half blue over red is purple and stays opaque");
        Image fresh(1, 1);
        Mask one(1, 1);
        one.a[0] = 255;
        composite(fresh, one, 0x00FF00, 128);
        check(fresh.rgba[1] == 255 && fresh.rgba[3] == 128, "composite: half green on nothing keeps its colour, half alpha");
    }
    {
        Image img(70000 / 4 + 3, 2);  // more than one 65535-byte block
        for (size_t i = 0; i < img.rgba.size(); ++i) img.rgba[i] = uint8_t(i * 31 + 7);
        Image back;
        const char *why = "";
        const bool ok = decodePng(encodePng(img), back, &why);
        check(ok && back.w == img.w && back.h == img.h && back.rgba == img.rgba, "png: a two-block image decodes to the same pixels");
        if (!ok) std::printf("      (%s)\n", why);
        Image tiny(1, 1);
        tiny.rgba = {1, 2, 3, 4};
        check(decodePng(encodePng(tiny), back, &why) && back.rgba == tiny.rgba, "png: 1x1");
        std::vector<uint8_t> bad = encodePng(tiny);
        bad[bad.size() - 20] ^= 1;
        check(!decodePng(bad, back, &why), "png: the decoder notices a flipped bit");
    }
    if (argc > 1) {  // a picture to look at: the plate with its slanted end, the stripe, and a shadowed shape
        Image img(260, 120);
        const float h = 40, l = std::round(h * 0.2126f);
        Mask plate = fillPolygon(260, 120, {{10, 10}, {200 - l, 10}, {200 - l, 10 + h}, {10, 10 + h}});
        Mask tip = fillPolygon(260, 120, {{200 - l, 10}, {200, 10}, {200 - l, 10 + h}});
        Mask band1 = fillPolygon(260, 120, {{10 + l, 70}, {120, 70}, {120 - l, 100}, {10, 100}});
        Mask band2 = fillPolygon(260, 120, {{126 + l, 70}, {180, 70}, {180 - l, 100}, {126, 100}});
        composite(img, plate, 0x1C1730, 200);
        composite(img, tip, 0x1C1730, 200);
        composite(img, band1, 0xFF4F8B, 255);
        composite(img, band2, 0x27D3C3, 255);
        composite(img, dilate(shifted(band2, 0, 3), 3.0f), 0x000000, 70);
        composite(img, band2, 0x27D3C3, 255);
        const auto png = encodePng(img);
        std::ofstream(argv[1], std::ios::binary).write(reinterpret_cast<const char *>(png.data()), std::streamsize(png.size()));
    }
    std::printf(g_failed ? "FAILED\n" : "raster unit OK\n");
    return g_failed ? 1 : 0;
}
