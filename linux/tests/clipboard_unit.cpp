// SPDX-License-Identifier: GPL-3.0-or-later
// core/clipboard with fake wl-copy and wl-paste scripts on a private PATH: the real clipboard is never touched.
#include "../core/clipboard.hpp"

#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>

using namespace vimp_linux;

static int g_failed = 0;
static void check(bool ok, const char *what) {
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_failed;
}

static void script(const std::string &path, const std::string &body) {
    std::ofstream(path) << "#!/bin/sh\n" << body << "\n";
    chmod(path.c_str(), 0755);
}

int main() {
    char tmpl[] = "/tmp/vimp-clip-XXXXXX";
    if (!mkdtemp(tmpl)) return 1;
    const std::string dir = tmpl, store = dir + "/clip", marker = dir + "/pwned";
    script(dir + "/wl-copy", "cat > '" + store + "'");
    script(dir + "/wl-paste", "cat '" + store + "'");
    const std::string oldPath = std::getenv("PATH") ? std::getenv("PATH") : "";
    setenv("PATH", (dir + ":/usr/bin:/bin").c_str(), 1);

    const std::string line = "\xC2\xBFqu\xC3\xA9 tal? \xE2\x82\xAC" "5 \xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82 $(touch " + marker + ") `touch " + marker + "` \"q\" 'z'";
    check(clip::write(line), "write: the text goes to the tool");
    check(clip::read() == line, "read: the same text comes back, shell characters and all");
    check(access(marker.c_str(), F_OK) != 0, "nothing in the text was run as a command");
    check(!clip::write(""), "write: nothing to put is refused");

    check(clip::write(std::string(6000, 'a')) && clip::read().size() == 4096, "read: capped at 4096 bytes");
    std::string euros;
    for (int i = 0; i < 2000; ++i) euros += "\xE2\x82\xAC";
    clip::write(euros);
    const std::string cut = clip::read();
    check(cut.size() == 4095 && cut.compare(cut.size() - 3, 3, "\xE2\x82\xAC") == 0, "read: a cut that falls inside a character drops all of it");
    clip::write("caf\xC3\xA9");
    check(clip::read() == "caf\xC3\xA9", "read: a text that ends on a whole character is kept");

    script(dir + "/wl-paste", "exit 1");
    script(dir + "/xclip", "if [ \"$3\" = -o ]; then printf fromxclip; else cat > '" + dir + "/x'; fi");
    check(clip::read() == "fromxclip", "read: xclip is used when wl-paste gives nothing");
    script(dir + "/wl-copy", "cat >/dev/null; exit 1");
    check(clip::write("hi") && std::ifstream(dir + "/x").good(), "write: xclip is used when wl-copy fails");

    setenv("PATH", "/nonexistent", 1);
    check(!clip::write("x") && clip::read().empty(), "no tool installed: write fails and read gives nothing");

    setenv("PATH", oldPath.c_str(), 1);
    std::string cmd = "rm -rf '" + dir + "'";
    if (std::system(cmd.c_str()) != 0) std::printf("note: could not remove %s\n", dir.c_str());
    std::printf(g_failed ? "FAILED\n" : "clipboard unit OK\n");
    return g_failed ? 1 : 0;
}
