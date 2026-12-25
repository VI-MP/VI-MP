// SPDX-License-Identifier: GPL-3.0-or-later
// port/ui_fonts: the six embedded fonts are the files in assets/fonts, byte for byte, and each one loads.
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "../core/text.hpp"
#include "../vimp-mod/port/ui_fonts.hpp"

static int g_failed = 0;
static void check(bool ok, const std::string &what) {
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) ++g_failed;
}

int main() {
    const char *names[6] = {"BarlowCondensed-SemiBold.ttf", "BarlowCondensed-Bold.ttf", "BarlowCondensed-ExtraBold.ttf", "BarlowCondensed-BlackItalic.ttf",
                            "Selawik-Semibold.ttf", "OpenSans-SemiBold.ttf"};
    for (int i = 0; i < 6; ++i) {
        size_t len = 0;
        const uint8_t *p = vimp_ui_font(i, &len);
        std::ifstream f(std::string(VIMP_FONT_DIR) + "/" + names[i], std::ios::binary);
        const std::vector<char> file((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        check(p && len == file.size() && len > 40000 && std::equal(file.begin(), file.end(), reinterpret_cast<const char *>(p)),
              std::string("font ") + std::to_string(i) + " is " + names[i] + " byte for byte");
        vimp_linux::text::Face face;
        check(p && face.load(p, len) && face.hasGlyph('A'), std::string("font ") + std::to_string(i) + " loads and has an A");
    }
    size_t len = 7;
    check(vimp_ui_font(6, &len) == nullptr && len == 0 && vimp_ui_font(-1, nullptr) == nullptr, "an index out of range gives nothing");
    std::printf(g_failed ? "FAILED\n" : "ui_fonts unit OK\n");
    return g_failed ? 1 : 0;
}
