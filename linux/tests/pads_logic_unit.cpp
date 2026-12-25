// SPDX-License-Identifier: GPL-3.0-or-later
// The half of client/pads.h that is the same on Linux: the pad= setting and which slot a game is shown. (The other
// half, the import patching, is Windows only and tested by client/pads_test.cpp there.)
#include <windows.h>

#include <cstdio>
#include <cstring>

#include "pads.h"

static int g_failed = 0;
#define CHECK(x)                                          \
    do {                                                  \
        const bool ok = (x);                              \
        std::printf("%s  %s\n", ok ? "ok  " : "FAIL", #x); \
        if (!ok) ++g_failed;                              \
    } while (0)

int main() {
    int c = 123;
    CHECK(pads::parse("", c) && c == pads::kAll);
    CHECK(pads::parse(" All ", c) && c == pads::kAll);
    CHECK(pads::parse("none", c) && c == pads::kNone);
    CHECK(pads::parse("keyboard", c) && c == pads::kNone);
    CHECK(pads::parse("2", c) && c == 1);
    CHECK(pads::parse("4", c) && c == 3);
    CHECK(!pads::parse("5", c) && !pads::parse("pad", c));
    CHECK(pads::route(pads::kAll, 2) == 2);
    CHECK(pads::route(pads::kNone, 0) == -1);
    CHECK(pads::route(1, 0) == 1);
    CHECK(pads::route(1, 1) == -1);
    // Without the host the choice is never silently dropped: the log says it is off and why.
    const std::string said = pads::install(1, nullptr);
    CHECK(said.rfind("off: ", 0) == 0 && said.find("no host") != std::string::npos);
    CHECK(pads::install(pads::kAll, nullptr).find("nothing changed") != std::string::npos);
    pads::restore();
    CHECK(pads::g_choice.load() == pads::kAll && pads::calls() == 0);
    std::printf(g_failed ? "FAILED\n" : "pads logic unit OK\n");
    return g_failed ? 1 : 0;
}
