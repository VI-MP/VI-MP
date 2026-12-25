// SPDX-License-Identifier: GPL-3.0-or-later
// client/mouseblock.h on Linux, the real header: the mouse is kept from the game through the host's capture, for the
// same reasons Windows has, and handed back with a log line. pv_capture_mouse is a fake that records its calls.
#include <windows.h>

#include <cstdio>
#include <string>
#include <vector>

#include "../../client/mouseblock.h"

static std::vector<int> g_calls;
extern "C" void pv_capture_mouse(int on) { g_calls.push_back(on); }

static std::vector<std::string> g_log;
static void log(const char *line) { g_log.push_back(line); }

static int g_failed = 0;
static void check(bool ok, const std::string &what) {
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) ++g_failed;
}

int main() {
    using namespace mouseblock;
    check(!filteringMouse(), "starts as the game's");
    init(log);

    step(false, "", 1000);
    check(!filteringMouse() && g_calls.empty() && g_log.empty(), "nothing holds the mouse: nothing is called or logged");

    step(true, "", 2000);
    check(filteringMouse() && g_calls == std::vector<int>{1}, "a page with the cursor: captured");
    check(g_log.size() == 1 && g_log[0] == "mouse: kept from the game (a page holds the cursor)", "the log says why");
    step(true, "", 2016);
    step(true, "", 2032);
    check(g_calls == std::vector<int>{1, 1, 1} && g_log.size() == 1, "every frame asks again (the host captures only with the focus), one log line");

    step(false, "", 3500);
    check(!filteringMouse() && g_calls.back() == 0 && g_calls.size() == 4, "back to the game: released once");
    check(g_log.size() == 2 && g_log[1] == "mouse: back to the game after 1.5 s (a page holds the cursor)", "the log says how long and why it was kept");
    step(false, "", 3516);
    check(g_calls.size() == 4 && g_log.size() == 2, "staying the game's calls nothing more");

    step(false, "voice", 4000);
    check(filteringMouse() && g_log.back() == "mouse: kept from the game (SetGameMouseBlocked by voice)", "a resource's SetGameMouseBlocked blocks it too");
    step(true, "voice", 4100);
    check(g_log.size() == 3, "a page and a resource together are one stretch, not two");

    const size_t before = g_calls.size();
    restore();
    check(!filteringMouse() && g_calls.size() == before + 1 && g_calls.back() == 0, "restore: the mouse goes back to the game");
    restore();
    check(g_calls.size() == before + 1, "restore twice: nothing more");

    check(!hideButton(VK_LBUTTON, static_cast<SHORT>(0x8000), nullptr), "the game's own polls are the host's to block: hideButton hides nothing");
    check(isMouseButtonVk(VK_LBUTTON) && isMouseButtonVk(VK_RBUTTON) && isMouseButtonVk(VK_MBUTTON) && isMouseButtonVk(VK_XBUTTON1) &&
              isMouseButtonVk(VK_XBUTTON2) && !isMouseButtonVk('A') && !isMouseButtonVk(VK_SHIFT),
          "isMouseButtonVk: the five buttons and nothing else");
    check(reason(true, "x") == "a page holds the cursor" && reason(false, "x") == "SetGameMouseBlocked by x" && reason(false, "").empty(), "reason: a page first, then a resource, else the game's");

    std::printf(g_failed ? "FAILED\n" : "mouseblock linux unit OK\n");
    return g_failed ? 1 : 0;
}
