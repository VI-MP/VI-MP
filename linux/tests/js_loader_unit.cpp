// SPDX-License-Identifier: GPL-3.0-or-later
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "js_abi.h"

static int g_fail = 0;
static void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_fail;
}

static std::vector<std::string> g_lines;
static void onPrint(const std::string&, const std::string& line) { g_lines.push_back(line); }

int main() {
    std::string why;
    js::Env env;
    env.print = onPrint;
    check(!js::init("/nonexistent/v8/", env, why) && why.find("libvimp_js.so is not in /nonexistent/v8/") != std::string::npos,
          "no pack: init fails and names the folder");
    check(!js::ready() && js::version().empty(), "no pack: not ready");
    check(js::start("r").find("not loaded") != std::string::npos, "no pack: start says it is not loaded");

    const char* pack = std::getenv("VIMP_JS_PACK");
    if (!pack) {
        std::printf("skip: VIMP_JS_PACK not set\n");
        return g_fail ? 1 : 0;
    }
    why.clear();
    check(js::init(std::string(pack) + "\\", env, why), "pack: init works (backslash folder as the client passes it)");
    if (!js::ready()) {
        std::printf("why: %s\n", why.c_str());
        return 1;
    }
    check(js::version() == "13.0.245.25", "pack: V8 13.0.245.25");
    check(js::start("demo").empty(), "pack: a resource starts");
    check(js::run("demo", "a.js", "console.log('hi ' + [1,2,3].map(x => x * 2) + ' ' + new Date(0).toLocaleDateString('de-DE') + ' ' + 'ss'.toUpperCase())").empty(),
          "pack: a script runs");
    check(!g_lines.empty() && g_lines.back().find("hi 2,4,6 1.1.1970 SS") != std::string::npos, "pack: console.log reaches the host, ICU works");
    check(!js::run("demo", "b.js", "throw new Error('boom')").empty(), "pack: a thrown error comes back as text");
    js::tick("demo");
    js::stop("demo");
    return g_fail ? 1 : 0;
}
