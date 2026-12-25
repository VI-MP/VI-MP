// SPDX-License-Identifier: GPL-3.0-or-later
// client/ui_kit.h on Linux, the real header: init, text, shapes and the wordmark come out as PNG textures in the data
// folder. The ViceHook calls it makes (drawRect, drawText, createTexture, drawImage) are fakes that record them.
#include <windows.h>
#include <main.h>

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

struct Image { int id; float x, y, w, h, a; };
static std::vector<Image> g_images;
static std::vector<std::string> g_paths;
static int g_rects = 0, g_texts = 0;
static std::string g_data;
static uint64_t g_tick = 0;
static std::map<int, uint64_t> g_madeAt, g_drawnAt;
static std::set<int> g_released;

extern "C" {
void drawRect(float, float, float, float, uint32_t) { ++g_rects; }
void drawText(const char *, float, float, float, uint32_t, int) { ++g_texts; }
int createTexture(const char *path) { g_paths.push_back(path); const int id = static_cast<int>(g_paths.size()) - 1; g_madeAt[id] = g_tick; return id; }
void drawImage(int id, float x, float y, float w, float h, float a) { g_images.push_back({id, x, y, w, h, a}); g_drawnAt[id] = g_tick; }
int pv_release_texture(int id) {
    if (!g_madeAt.count(id)) return 0;
    g_madeAt.erase(id);
    g_drawnAt.erase(id);
    g_released.insert(id);
    return 1;
}
int64_t pv_texture_idle(int id) {
    auto m = g_madeAt.find(id);
    if (m == g_madeAt.end()) return -1;
    auto d = g_drawnAt.find(id);
    return static_cast<int64_t>(g_tick - std::max(m->second, d == g_drawnAt.end() ? uint64_t(0) : d->second));
}
const char *vhshim_data_dir() { return g_data.c_str(); }
}

#include "../../client/gamehost/renderer.h"
namespace vimp::gamehost {
void GameRenderer::rect(float x, float y, float w, float h, std::uint32_t c) { ::drawRect(x, y, w, h, c); }
void GameRenderer::text(const char *s, float x, float y, float size, std::uint32_t c, int align) { ::drawText(s, x, y, size, c, align); }
int GameRenderer::loadTexture(const char *path) { return ::createTexture(path); }
void GameRenderer::image(int id, float x, float y, float w, float h, float a) { ::drawImage(id, x, y, w, h, a); }
}
uint64_t GetTickCount64() { return 123456; }
int pv_uppercase(const char *, const char *in, char *out, size_t cap) {
    std::string s = in;
    for (char &c : s) if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 32);
    if (s.size() >= cap) return 0;
    std::copy(s.begin(), s.end(), out);
    out[s.size()] = 0;
    return static_cast<int>(s.size());
}

#include "../../client/ui_kit.h"

static int g_failed = 0;
static void check(bool ok, const std::string &what) {
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) ++g_failed;
}
static bool exists(const std::string &p) { struct stat st; return stat(p.c_str(), &st) == 0; }
static std::vector<uint8_t> slurp(const std::string &p) {
    std::ifstream f(p, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}
static uint32_t be32(const std::vector<uint8_t> &b, size_t o) { return (uint32_t(b[o]) << 24) | (uint32_t(b[o + 1]) << 16) | (uint32_t(b[o + 2]) << 8) | b[o + 3]; }
static bool isPng(const std::string &p, int w, int h) {
    const auto b = slurp(p);
    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    return b.size() > 40 && std::equal(sig, sig + 8, b.begin()) && be32(b, 16) == static_cast<uint32_t>(w) && be32(b, 20) == static_cast<uint32_t>(h);
}
static void frame() { ++g_tick; g_images.clear(); g_rects = g_texts = 0; kit::begin(1920, 1080, 1.0f, 1000); }

int main() {
    char tmpl[] = "/tmp/vimp-ui-kit-XXXXXX";
    g_data = mkdtemp(tmpl);
    const std::string root = g_data + "/vimp-ui";
    mkdir(root.c_str(), 0700);
    const std::string stale = root + "/999999-1", mine = root + "/" + std::to_string(getppid()) + "-5";
    mkdir(stale.c_str(), 0700);
    mkdir(mine.c_str(), 0700);
    std::ofstream(stale + "/0.png") << "x";
    std::ofstream(mine + "/0.png") << "x";

    check(!kit::g_ready && kit::init() && kit::g_ready, "init: the fonts load and the interface is ready");
    check(exists(kit::g_tmp) && kit::g_tmp.find(root + "/" + std::to_string(getpid()) + "-") == 0, "init: a folder of its own for this load");
    check(!exists(stale) && exists(mine + "/0.png"), "init: the folder of a dead game goes away, one of a running process stays");
    check(kit::init(), "init: a second call is a no-op");

    check(kit::wide("Ana Mar\xC3\xAD" "a \xE2\x82\xAC").size() == 11 && kit::narrow(kit::wide("Ana Mar\xC3\xAD" "a \xE2\x82\xAC \xF0\x9F\x98\x80")) == "Ana Mar\xC3\xAD" "a \xE2\x82\xAC \xF0\x9F\x98\x80", "wide and narrow: letters count once and round-trip, with 4-byte ones");
    check(kit::upper("vimp 12") == "VIMP 12" && kit::upper("").empty(), "upper: goes through the host");

    frame();
    const float adv = kit::text("Hello", 100, 50, 40, kit::SEMI, 0xFFF3E4);
    const float want = std::ceil(vimp_linux::text::width(kit::g_face[kit::SEMI], "Hello", 40, 0));
    check(adv == want && adv == kit::measure("Hello", 40, kit::SEMI), "text: returns the measured width");
    check(g_images.size() == 1 && g_texts == 0, "text: drawn as one picture, not with ViceHook's own text");
    const kit::Tex &t = kit::g_tex.begin()->second;
    check(g_images[0].id == t.id && g_paths.size() == 1 && isPng(g_paths[0], t.w, t.h), "text: its texture is a PNG of the size ui_kit recorded");
    check(g_paths[0].find(kit::g_tmp + "/") == 0, "text: the PNG is inside this load's folder");
    check(std::abs(g_images[0].x - (100 - t.pad) / 1920.0f) < 1e-6f && std::abs(g_images[0].w - t.w / 1920.0f) < 1e-6f, "text: placed with its padding outside the left edge");
    frame();
    kit::text("Hello", 100, 50, 40, kit::SEMI, 0xFFF3E4);
    check(g_paths.size() == 1 && g_images.size() == 1, "text: the same string again reuses its texture");
    frame();
    kit::text("Hello", 100, 50, 40, kit::SEMI, 0xFF4F8B);
    check(g_paths.size() == 2, "text: another colour is another texture");

    frame();
    const size_t before = g_paths.size();
    for (int i = 0; i < 40; ++i) kit::text("line " + std::to_string(i), 10, 10, 30, kit::BOLD, 0xFFFFFF);
    check(g_paths.size() - before == static_cast<size_t>(kit::kPerFrame) && g_texts == 40 - kit::kPerFrame && g_images.size() == static_cast<size_t>(kit::kPerFrame),
          "text: at most 24 new pictures a frame, the rest in ViceHook's own text until next frame");

    frame();
    kit::slant(10, 10, 100, 40, kit::kFlamingo);
    check(g_images.size() == 1 && isPng(g_paths.back(), 100, 40), "slant: one picture, the size asked for");
    kit::plate(10, 60, 200, 40, kit::kNight2, 0.78f);
    const int l = static_cast<int>(kit::lean(40));
    check(g_rects == 1 && g_images.size() == 2 && isPng(g_paths.back(), l, 40), "plate: a rectangle and the slanted end as a picture");
    kit::dot(50, 50, 10, kit::kAqua);
    kit::stripe(10, 120, 160, 8);
    check(g_images.size() == 6, "dot and stripe: one picture, then three");

    frame();
    const float lw = kit::logo(20, 20, 60, kit::kSand, false);
    check(lw == vimp_linux::uirender::logoAdvance(kit::g_face[kit::BLACK_IT], 60) && g_images.size() == 1 && isPng(g_paths.back(), g_images[0].w * 1920 + 0.5f, g_images[0].h * 1080 + 0.5f), "logo: one picture, advance as the renderer says");
    check(kit::logoWidth(60) > 60, "logoWidth: wider than its size");
    frame();
    kit::logo(20, 20, 60, kit::kSand, false);
    kit::logo(20, 20, 60, kit::kSand, true);
    check(g_images.size() == 2 && g_paths.size() > 0, "logo: drawn again from its texture, the mono one on its own");

    {
        kit::begin(1920, 1080, 1.0f, 0);
        const size_t before = g_paths.size();
        const int texts = g_texts;
        g_images.clear();
        const std::string line = "\xC2\xBFQu\xC3\xA9 tal? \xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82 \xE2\x82\xAC";
        const float w = kit::plain(line, 100, 200, 21, 0xFFF3E4, 1.0f);
        check(g_paths.size() == before + 1 && g_images.size() == 1 && g_texts == texts, "plain: one picture, drawn, and no ViceHook text");
        check(w == kit::plainMeasure(line, 21) && w > 100 && w != 0.5f * 21 * 17, "plain: the width is the font's, not half an em a letter");
        kit::plain(line, 100, 200, 21, 0xFFF3E4, 0.5f);
        check(g_paths.size() == before + 1 && g_images.size() == 2 && g_images[1].a == 0.5f, "plain: the same line again reuses the picture, at its own alpha");
        kit::plain(line, 100, 200, 21, 0x27D3C3, 1.0f);
        check(g_paths.size() == before + 2, "plain: a different colour is a different picture");
        check(kit::plainMeasure("", 20) == 0 && kit::plainMeasure("abc", 20) > 15 && kit::plainMeasure("abc", 20) < 40, "plainMeasure: the real width of abc at 20");
        for (int i = 0; i < 400; ++i) { g_tick++; kit::begin(1920, 1080, 1.0f, g_tick); kit::plain("line " + std::to_string(i), 10, 10, 21, 0xFFFFFF, 1.0f); }
        check(kit::g_alive <= kit::kAliveMax, "plain: 400 different lines stay under the host's limit");
    }
    {
        for (int i = 0; i < 4; ++i) frame();
        const size_t pathsBefore = g_paths.size();
        std::vector<std::vector<int>> drawn;
        size_t maxAlive = 0;
        bool recentSafe = true, filesRight = true;
        std::vector<std::string> firstOnes;
        for (int f = 0; f < 14; ++f) {
            frame();
            maxAlive = std::max<size_t>(maxAlive, static_cast<size_t>(kit::g_alive));
            for (size_t back = 1; back <= 2 && back <= drawn.size(); ++back)
                for (int id : drawn[drawn.size() - back]) if (g_released.count(id)) recentSafe = false;
            drawn.emplace_back();
            for (int i = 0; i < 24; ++i) {
                const std::string str = "evict " + std::to_string(f) + "." + std::to_string(i);
                if (f == 0 && i < 3) firstOnes.push_back(str);
                kit::text(str, 10, 10, 20, kit::SEMI, 0xFFFFFF);
            }
            for (const Image &im : g_images) drawn.back().push_back(im.id);
            maxAlive = std::max<size_t>(maxAlive, static_cast<size_t>(kit::g_alive));
        }
        frame();
        check(g_released.size() > 40, "evict: with far more than 176 pictures made, the idle ones are released (" + std::to_string(g_released.size()) + ")");
        check(maxAlive <= static_cast<size_t>(kit::kAliveMax), "evict: never more than kAliveMax pictures alive (" + std::to_string(maxAlive) + ")");
        check(recentSafe, "evict: nothing drawn in the last two frames is ever released");
        for (int id : g_released) if (exists(g_paths[id])) filesRight = false;
        for (const auto &e : g_madeAt) if (!exists(g_paths[e.first])) filesRight = false;
        check(filesRight, "evict: a released picture's file is deleted, every live picture's file stays");
        size_t cached = 0;
        for (const auto &e : kit::g_tex) if (e.second.id >= 0) ++cached;
        check(static_cast<size_t>(kit::g_alive) == g_madeAt.size() && cached == g_madeAt.size(), "evict: the counter, the cache and the host agree on what is alive (" + std::to_string(g_madeAt.size()) + ")");
        check(kit::g_path.size() == g_madeAt.size(), "evict: the path of every live picture is known, none of a released one");
        const size_t before = g_paths.size();
        frame();
        kit::text(firstOnes[0], 10, 10, 20, kit::SEMI, 0xFFFFFF);
        check(g_paths.size() == before + 1 && g_images.size() == 1 && g_madeAt.count(g_images[0].id), "evict: a released string drawn again gets a new picture");
        check(g_paths.size() > pathsBefore, "evict: new pictures were made along the way");
    }
    {
        std::vector<std::string> all;
        for (int f = 0; f < 40 && kit::g_alive < kit::kAliveMax; ++f) {
            frame();
            for (const std::string &str : all) kit::text(str, 10, 10, 20, kit::SEMI, 0xFFFFFF);
            for (int i = 0; i < 24; ++i) {
                all.push_back("keep " + std::to_string(f) + "." + std::to_string(i));
                kit::text(all.back(), 10, 10, 20, kit::SEMI, 0xFFFFFF);
            }
        }
        const std::set<int> held = [] { std::set<int> r; for (const auto &e : g_madeAt) r.insert(e.first); return r; }();
        frame();
        for (const std::string &str : all) kit::text(str, 10, 10, 20, kit::SEMI, 0xFFFFFF);
        check(kit::g_alive == kit::kAliveMax, "ceiling: pictures that are all in use fill the budget exactly (" + std::to_string(kit::g_alive) + ")");
        const size_t paths = g_paths.size();
        kit::text("one more than fits", 10, 10, 20, kit::SEMI, 0xFFFFFF);
        check(g_paths.size() == paths && g_texts >= 1, "ceiling: past it a new string is drawn with ViceHook's own text, nothing is made");
        bool keptAll = true;
        for (int id : held) if (!g_madeAt.count(id)) keptAll = false;
        check(keptAll && kit::g_alive == kit::kAliveMax, "ceiling: nothing in use was released to make room");
    }


    std::string cmd = "rm -rf '" + g_data + "'";
    if (std::system(cmd.c_str()) != 0) std::printf("note: could not remove %s\n", g_data.c_str());
    std::printf(g_failed ? "FAILED\n" : "ui_kit linux unit OK\n");
    return g_failed ? 1 : 0;
}
