// SPDX-License-Identifier: GPL-3.0-or-later
#include "raster.hpp"

#include <algorithm>
#include <cmath>

namespace vimp_linux::raster {

namespace {
constexpr int kSub = 4;  // sub-rows per pixel

uint32_t crc32(const uint8_t *p, size_t n, uint32_t crc = 0) {
    static uint32_t table[256];
    static bool made = false;
    if (!made) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        made = true;
    }
    crc = ~crc;
    for (size_t i = 0; i < n; ++i) crc = table[(crc ^ p[i]) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

void put32(std::vector<uint8_t> &out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v >> 24));
    out.push_back(static_cast<uint8_t>(v >> 16));
    out.push_back(static_cast<uint8_t>(v >> 8));
    out.push_back(static_cast<uint8_t>(v));
}

void chunk(std::vector<uint8_t> &out, const char type[4], const std::vector<uint8_t> &data) {
    put32(out, static_cast<uint32_t>(data.size()));
    const size_t start = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), data.begin(), data.end());
    put32(out, crc32(out.data() + start, out.size() - start));
}
}  // namespace

Mask fillPolygon(int w, int h, const std::vector<Point> &pts) {
    Mask m(std::max(w, 0), std::max(h, 0));
    if (m.w == 0 || m.h == 0 || pts.size() < 3) return m;
    std::vector<float> acc(static_cast<size_t>(m.w) * m.h, 0.0f);
    std::vector<float> xs;
    const size_t n = pts.size();
    for (int y = 0; y < m.h; ++y) {
        for (int s = 0; s < kSub; ++s) {
            const float sy = static_cast<float>(y) + (static_cast<float>(s) + 0.5f) / kSub;
            xs.clear();
            for (size_t i = 0; i < n; ++i) {
                const Point a = pts[i], b = pts[(i + 1) % n];
                if ((a.y <= sy && b.y > sy) || (b.y <= sy && a.y > sy))
                    xs.push_back(a.x + (sy - a.y) * (b.x - a.x) / (b.y - a.y));
            }
            std::sort(xs.begin(), xs.end());
            for (size_t i = 0; i + 1 < xs.size(); i += 2) {
                const float x0 = std::max(xs[i], 0.0f), x1 = std::min(xs[i + 1], static_cast<float>(m.w));
                if (x1 <= x0) continue;
                const int p0 = static_cast<int>(x0), p1 = std::min(static_cast<int>(x1), m.w - 1);
                for (int px = p0; px <= p1; ++px) {
                    const float l = std::max(x0, static_cast<float>(px)), r = std::min(x1, static_cast<float>(px + 1));
                    if (r > l) acc[static_cast<size_t>(y) * m.w + px] += (r - l) / kSub;
                }
            }
        }
    }
    for (size_t i = 0; i < acc.size(); ++i)
        m.a[i] = static_cast<uint8_t>(std::lround(std::min(acc[i], 1.0f) * 255.0f));
    return m;
}

Mask dilate(const Mask &m, float radius) {
    Mask out(m.w, m.h);
    if (radius <= 0) return m;
    const int r = static_cast<int>(std::ceil(radius));
    for (int y = 0; y < m.h; ++y)
        for (int x = 0; x < m.w; ++x) {
            int best = 0;
            for (int dy = -r; dy <= r && best < 255; ++dy)
                for (int dx = -r; dx <= r; ++dx) {
                    const float d = std::sqrt(static_cast<float>(dx * dx + dy * dy));
                    if (d > radius + 0.5f) continue;
                    // a pixel half out of reach counts for half
                    const float reach = d <= radius ? 1.0f : radius + 0.5f - d;
                    best = std::max(best, static_cast<int>(m.at(x + dx, y + dy) * reach));
                }
            out.a[static_cast<size_t>(y) * m.w + x] = static_cast<uint8_t>(best);
        }
    return out;
}

Mask shifted(const Mask &m, int dx, int dy) {
    Mask out(m.w, m.h);
    for (int y = 0; y < m.h; ++y)
        for (int x = 0; x < m.w; ++x) out.a[static_cast<size_t>(y) * m.w + x] = m.at(x - dx, y - dy);
    return out;
}

void composite(Image &img, const Mask &m, uint32_t rgb, uint8_t alpha) {
    const int w = std::min(img.w, m.w), h = std::min(img.h, m.h);
    const uint8_t sr = (rgb >> 16) & 0xFF, sg = (rgb >> 8) & 0xFF, sb = rgb & 0xFF;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float sa = m.a[static_cast<size_t>(y) * m.w + x] / 255.0f * alpha / 255.0f;
            if (sa <= 0) continue;
            uint8_t *p = &img.rgba[(static_cast<size_t>(y) * img.w + x) * 4];
            const float da = p[3] / 255.0f;
            const float oa = sa + da * (1 - sa);
            const auto mix = [&](uint8_t s, uint8_t d) {
                return static_cast<uint8_t>(std::lround((s * sa + d * da * (1 - sa)) / oa));
            };
            p[0] = mix(sr, p[0]);
            p[1] = mix(sg, p[1]);
            p[2] = mix(sb, p[2]);
            p[3] = static_cast<uint8_t>(std::lround(oa * 255.0f));
        }
}

std::vector<uint8_t> encodePng(const Image &img) {
    std::vector<uint8_t> out = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    std::vector<uint8_t> ihdr;
    put32(ihdr, static_cast<uint32_t>(img.w));
    put32(ihdr, static_cast<uint32_t>(img.h));
    ihdr.insert(ihdr.end(), {8, 6, 0, 0, 0});
    chunk(out, "IHDR", ihdr);

    std::vector<uint8_t> raw;
    raw.reserve(static_cast<size_t>(img.h) * (static_cast<size_t>(img.w) * 4 + 1));
    for (int y = 0; y < img.h; ++y) {
        raw.push_back(0);
        raw.insert(raw.end(), img.rgba.begin() + static_cast<size_t>(y) * img.w * 4,
                   img.rgba.begin() + static_cast<size_t>(y + 1) * img.w * 4);
    }
    std::vector<uint8_t> z = {0x78, 0x01};
    size_t at = 0;
    do {
        const size_t n = std::min<size_t>(65535, raw.size() - at);
        const bool last = at + n >= raw.size();
        z.push_back(last ? 1 : 0);
        z.push_back(static_cast<uint8_t>(n & 0xFF));
        z.push_back(static_cast<uint8_t>(n >> 8));
        z.push_back(static_cast<uint8_t>(~n & 0xFF));
        z.push_back(static_cast<uint8_t>((~n >> 8) & 0xFF));
        z.insert(z.end(), raw.begin() + at, raw.begin() + at + n);
        at += n;
    } while (at < raw.size());
    uint32_t s1 = 1, s2 = 0;
    for (uint8_t b : raw) {
        s1 = (s1 + b) % 65521;
        s2 = (s2 + s1) % 65521;
    }
    put32(z, (s2 << 16) | s1);
    chunk(out, "IDAT", z);
    chunk(out, "IEND", {});
    return out;
}

}  // namespace vimp_linux::raster
