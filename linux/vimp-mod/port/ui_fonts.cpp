// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui_fonts.hpp"

#ifndef VIMP_FONT_DIR
#error "build.rs defines VIMP_FONT_DIR as the path of assets/fonts"
#endif

#define VIMP_EMBED(name, file)                                                         \
    __asm__(".section .rodata\n"                                                       \
            ".balign 16\n"                                                             \
            ".hidden vimp_font_" #name "\n"                                            \
            "vimp_font_" #name ":\n"                                                   \
            ".incbin \"" VIMP_FONT_DIR "/" file "\"\n"                                 \
            ".hidden vimp_font_" #name "_end\n"                                        \
            "vimp_font_" #name "_end:\n"                                               \
            ".previous\n");                                                            \
    extern "C" const uint8_t vimp_font_##name[] __attribute__((visibility("hidden"))); \
    extern "C" const uint8_t vimp_font_##name##_end[] __attribute__((visibility("hidden")))

VIMP_EMBED(semibold, "BarlowCondensed-SemiBold.ttf");
VIMP_EMBED(bold, "BarlowCondensed-Bold.ttf");
VIMP_EMBED(extrabold, "BarlowCondensed-ExtraBold.ttf");
VIMP_EMBED(blackitalic, "BarlowCondensed-BlackItalic.ttf");
VIMP_EMBED(selawik, "Selawik-Semibold.ttf");
VIMP_EMBED(opensans, "OpenSans-SemiBold.ttf");

const uint8_t *vimp_ui_font(int index, size_t *len) {
    const uint8_t *from[] = {vimp_font_semibold, vimp_font_bold, vimp_font_extrabold, vimp_font_blackitalic, vimp_font_selawik, vimp_font_opensans};
    const uint8_t *to[] = {vimp_font_semibold_end, vimp_font_bold_end, vimp_font_extrabold_end, vimp_font_blackitalic_end, vimp_font_selawik_end, vimp_font_opensans_end};
    if (index < 0 || index > 5) {
        if (len) *len = 0;
        return nullptr;
    }
    if (len) *len = static_cast<size_t>(to[index] - from[index]);
    return from[index];
}
