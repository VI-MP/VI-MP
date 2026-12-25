// SPDX-License-Identifier: GPL-3.0-or-later
#include "clipboard.hpp"

#include <cstdio>

namespace vimp_linux::clip {

static std::string run(const char *cmd) {
    std::string out;
    if (FILE *p = popen(cmd, "r")) {
        char b[512];
        size_t n;
        while (out.size() < 4096 && (n = fread(b, 1, sizeof b, p)) > 0) out.append(b, n);
        pclose(p);
    }
    if (out.size() > 4096) out.resize(4096);
    size_t at = out.size();
    while (at > 0 && (static_cast<unsigned char>(out[at - 1]) & 0xC0) == 0x80) --at;
    if (at > 0) {
        const unsigned char lead = static_cast<unsigned char>(out[at - 1]);
        const size_t need = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
        if (out.size() - (at - 1) < need) out.resize(at - 1);
    }
    return out;
}

static bool feed(const char *cmd, const std::string &text) {
    FILE *p = popen(cmd, "w");
    if (!p) return false;
    const bool wrote = fwrite(text.data(), 1, text.size(), p) == text.size();
    return pclose(p) == 0 && wrote;
}

std::string read() {
    std::string t = run("timeout 1 wl-paste --no-newline 2>/dev/null");
    return t.empty() ? run("timeout 1 xclip -selection clipboard -o 2>/dev/null") : t;
}

bool write(const std::string &text) {
    if (text.empty()) return false;
    return feed("wl-copy 2>/dev/null", text) || feed("xclip -selection clipboard -i 2>/dev/null", text);
}

}  // namespace vimp_linux::clip
