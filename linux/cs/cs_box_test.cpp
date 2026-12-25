// SPDX-License-Identifier: GPL-3.0-or-later
// The real game side (linux/core/cs_linux.cpp) against the real helper in the real box, with no game.
//   vimp-cs-box-test <folder with a file mod.toml holding "secret" and cs/ with the API and vimp-linux-cs> <LinuxBoxTest.net.dll>
#include <fcntl.h>
#include <spawn.h>
#include <unistd.h>

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "../../client/cs.h"
#include "../core/cs_spawn.hpp"

extern char **environ;

bool cs::spawn(const std::vector<std::string> &argv, cs::Spawned &child, std::string &why) {
    int in[2], out[2], err[2];
    if (pipe2(in, O_CLOEXEC) || pipe2(out, O_CLOEXEC) || pipe2(err, O_CLOEXEC)) return why = "pipe", false;
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, in[0], 0);
    posix_spawn_file_actions_adddup2(&actions, out[1], 1);
    posix_spawn_file_actions_adddup2(&actions, err[1], 2);
    std::vector<char *> v;
    for (const auto &a : argv) v.push_back(const_cast<char *>(a.c_str()));
    v.push_back(nullptr);
    pid_t pid = 0;
    const int rc = posix_spawnp(&pid, v[0], &actions, nullptr, v.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    close(in[0]);
    close(out[1]);
    close(err[1]);
    if (rc != 0) return why = std::strerror(rc), false;
    child = {in[1], out[0], err[0], pid};
    return true;
}

namespace {
std::vector<std::string> g_lines;
int g_failed = 0;

void check(bool ok, const std::string &what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) ++g_failed;
}

bool said(const std::string &part) {
    for (const auto &l : g_lines)
        if (l.find(part) != std::string::npos) return true;
    return false;
}
}  // namespace

int main(int argc, char **argv) {
    if (argc != 3) return 2;
    const std::string mod = argv[1];
    std::ifstream file(argv[2], std::ios::binary);
    const std::string dll((std::istreambuf_iterator<char>(file)), {});
    if (dll.empty()) return 2;

    cs::Env env;
    // A game native the resource calls: answered with a refusal, whose text has to arrive back in its C#.
    env.lua = [](const std::string &, const std::string &, const std::string &a, const std::string &, const std::string &,
                 std::string &out) {
        out = "asked for " + std::string(a);
        return false;
    };
    env.print = [](const std::string &res, const std::string &line) {
        g_lines.push_back(line);
        std::printf("     [%s] %s\n", res.c_str(), line.c_str());
    };
    env.error = [](const std::string &res, const std::string &e) {
        g_lines.push_back("error: " + e);
        std::printf("     [%s] error: %s\n", res.c_str(), e.c_str());
    };
    env.log = [](const std::string &line) { std::printf("     %s\n", line.c_str()); };

    std::string why;
    const bool ready = cs::init(mod + "/cs", env, why);
    check(ready, "C# starts in the box" + (ready ? " (.NET " + cs::version() + ")" : ": " + why));
    if (!ready) return 1;

    // The resource's name is a real file of this user: mod.toml, which the box does not have.
    const std::string secret = mod + "/mod.toml";
    std::string e = cs::start(secret);
    check(e.empty(), "a resource starts" + (e.empty() ? std::string() : ": " + e));
    e = cs::load(secret, "LinuxBoxTest.net.dll", dll);
    check(e.empty(), "its assembly loads" + (e.empty() ? std::string() : ": " + e));
    cs::tick(secret);
    check(!said("OPEN:"), "nothing got through");
    check(said("blocked: start a program"), "the resource ran to the end of its attempts");
    check(said("blocked: use a thread") && !said("use a thread: "), "threads still work");
    check(said("the game said: asked for LoadResourceFile"), "a call from the box reaches the game and its answer comes back");
    std::ifstream after(secret);
    check(std::string((std::istreambuf_iterator<char>(after)), {}) == "secret\n" && !std::ifstream(mod + "/cs/x.txt"),
          "no file of the player changed");

    e = cs::start("hang");
    if (e.empty()) e = cs::load("hang", "LinuxBoxTest.net.dll", dll);
    check(e.find("more than 10 seconds") != std::string::npos, "C# that hangs is ended: " + e);
    e = cs::start("fine");
    check(e.empty(), "a new box starts afterwards" + (e.empty() ? std::string() : ": " + e));
    e = cs::start("crash");
    if (e.empty()) e = cs::load("crash", "LinuxBoxTest.net.dll", dll);
    check(!e.empty(), "C# that crashes is reported: " + e);
    std::printf("%d failed\n", g_failed);
    return g_failed ? 1 : 0;
}
