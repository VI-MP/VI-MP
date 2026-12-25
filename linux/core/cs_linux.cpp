// SPDX-License-Identifier: GPL-3.0-or-later
// The game side of client/cs.h on Linux. A server's C# runs in vimp-linux-cs inside a bwrap box (linux/cs/cs_box.hpp),
// never in the game; where the box cannot be made, it does not run. client/cs.cpp is the Windows side.
#include "../../client/cs.h"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <set>
#include <vector>

#include "../cs/cs_box.hpp"
#include "../nui/nui_core.hpp"
#include "cs_spawn.hpp"

namespace cs {
namespace {

constexpr int kBootMs = 30000, kRunMs = 10000, kDepth = 32;

struct Box {
    Spawned child;
    vimp_nui::FrameReader reader;
    std::string errorLine;
    ~Box() {
        // --die-with-parent and the box's own process ids: ending bwrap ends all of it.
        if (child.pid > 0) kill(child.pid, SIGKILL);
        for (int fd : {child.in, child.out, child.err})
            if (fd >= 0) close(fd);
    }
};

Env g_env;
std::string g_dir, g_version;
bool g_ready = false;
Box *g_box = nullptr;
uint64_t g_boxes = 0;
int g_depth = 0;
std::set<std::string> g_running;

std::string slashes(std::string s) {
    for (char &c : s)
        if (c == '\\') c = '/';
    while (s.size() > 1 && s.back() == '/') s.pop_back();
    return s;
}

std::filesystem::path findHostfxr(std::filesystem::path &root) {
    std::vector<std::filesystem::path> roots;
    if (!g_env.dotnet.empty()) roots.emplace_back(slashes(g_env.dotnet));
    for (const char *var : {"DOTNET_ROOT_X64", "DOTNET_ROOT"})
        if (const char *v = std::getenv(var); v && *v) roots.emplace_back(v);
    for (const char *fixed : {"/usr/share/dotnet", "/usr/lib/dotnet", "/usr/lib64/dotnet", "/opt/dotnet"}) roots.emplace_back(fixed);
    auto number = [](const std::string &v) {
        std::vector<long> p;
        for (size_t at = 0; at < v.size() && p.size() < 3;) {
            p.push_back(std::strtol(v.c_str() + at, nullptr, 10));
            const size_t dot = v.find('.', at);
            if (dot == std::string::npos) break;
            at = dot + 1;
        }
        p.resize(3);
        p.push_back(v.find('-') == std::string::npos ? 1 : 0);
        return p;
    };
    for (const auto &r : roots) {
        std::error_code ec;
        std::filesystem::path best;
        std::vector<long> bestVersion;
        for (const auto &d : std::filesystem::directory_iterator(r / "host" / "fxr", ec)) {
            const auto v = number(d.path().filename().string());
            if (std::filesystem::exists(d.path() / "libhostfxr.so", ec) && (best.empty() || v > bestVersion)) {
                best = d.path() / "libhostfxr.so";
                bestVersion = v;
            }
        }
        if (!best.empty()) {
            root = r;
            return best;
        }
    }
    return {};
}

// What the box says on its stderr, one log line each, so that it never fills and blocks it.
void drainErrors() {
    if (!g_box || g_box->child.err < 0) return;
    char buf[1024];
    for (ssize_t n; (n = read(g_box->child.err, buf, sizeof buf)) > 0;) {
        for (ssize_t i = 0; i < n; ++i) {
            if (buf[i] == '\n') {
                if (g_env.log && !g_box->errorLine.empty()) g_env.log("scripts: C# box: " + g_box->errorLine);
                g_box->errorLine.clear();
            } else if (g_box->errorLine.size() < 400) {
                g_box->errorLine.push_back(buf[i]);
            }
        }
    }
}

// The C# is over, for every resource: it hung, crashed or spoke nonsense. A resource that starts later gets a new box.
void drop(const std::string &why) {
    drainErrors();
    delete g_box;
    g_box = nullptr;
    const std::set<std::string> were = std::move(g_running);
    g_running.clear();
    for (const std::string &res : were)
        if (g_env.error) g_env.error(res, "its C# stopped: " + why);
}

using Clock = std::chrono::steady_clock;

// Waits for `fd` to take or give bytes, reading the box's stderr meanwhile. False: `end` passed.
bool waitFor(int fd, short what, Clock::time_point end) {
    int err = g_box->child.err;
    while (true) {
        const auto left = std::chrono::ceil<std::chrono::milliseconds>(end - Clock::now()).count();
        if (left <= 0) return false;
        pollfd p[2] = {{fd, what, 0}, {err, POLLIN, 0}};
        if (poll(p, 2, static_cast<int>(left)) < 0 && errno != EINTR) return false;
        if (p[1].revents & POLLIN) drainErrors();
        else if (p[1].revents) err = -1;
        if (p[0].revents) return true;
    }
}

bool send(uint8_t kind, const std::vector<std::string> &fields, Clock::time_point end) {
    const std::string frame = vimp_nui::encode(kind, {fields.begin(), fields.end()});
    if (frame.size() > vimp_nui::kMaxFrameBytes) return false;
    for (size_t at = 0; at < frame.size();) {
        const ssize_t n = write(g_box->child.in, frame.data() + at, frame.size() - at);
        if (n > 0) at += static_cast<size_t>(n);
        else if (errno == EAGAIN) {
            if (!waitFor(g_box->child.in, POLLOUT, end)) return false;
        } else if (errno != EINTR) return false;
    }
    return true;
}

bool take(vimp_nui::Frame &f, Clock::time_point end) {
    char buf[65536];
    while (!g_box->reader.take(&f)) {
        if (g_box->reader.bad() || !waitFor(g_box->child.out, POLLIN, end)) return false;
        const ssize_t n = read(g_box->child.out, buf, sizeof buf);
        if (n > 0) g_box->reader.feed(buf, static_cast<size_t>(n));
        else if (n == 0 || (errno != EAGAIN && errno != EINTR)) return false;
    }
    return true;
}

// What the box asks of the game.
bool serve(const vimp_nui::Frame &m, std::string &out) {
    auto field = [&](size_t i) { return i < m.fields.size() ? m.fields[i] : std::string(); };
    const std::string res = field(0), op = field(1), a = field(2), b = field(3);
    if (op == "print") {
        if (g_env.print) g_env.print(res, a);
    } else if (op == "error") {
        if (g_env.error) g_env.error(res, a);
    } else if (op == "file") {
        if (!g_env.file || !g_env.file(res, a, out)) out.clear();
    } else {
        return g_env.lua && g_env.lua(res, op, a, b, field(4), out);
    }
    return true;
}

// Asks the C# side for something, and does what it asks for meanwhile. False: `out` says why.
bool ask(const std::vector<std::string> &fields, std::string &out, int limitMs) {
    if (!g_box) {
        out = "C# is not running";
        return false;
    }
    if (g_depth >= kDepth) {
        out = "too many calls inside each other";
        return false;
    }
    const uint64_t mine = g_boxes;
    struct Deeper {
        Deeper() { ++g_depth; }
        ~Deeper() { --g_depth; }
    } deeper;
    const auto end = Clock::now() + std::chrono::milliseconds(limitMs);
    const auto lost = [&](const char *what) {
        const std::string why = Clock::now() >= end ? "it ran for more than " + std::to_string(limitMs / 1000) + " seconds" : what;
        drop(why);
        out = "C# stopped: " + why;
        return false;
    };
    if (!send(cs_box::kCall, fields, end)) return lost("a message did not get through");
    while (true) {
        vimp_nui::Frame m;
        if (!take(m, end) || Clock::now() >= end) return lost("its process ended");
        if (m.kind != cs_box::kCall) {
            out = m.fields.empty() ? std::string() : m.fields[0];
            return m.kind == cs_box::kReply;
        }
        std::string answer;
        const bool ok = serve(m, answer);
        if (!g_box || g_boxes != mine) {  // a call inside this one ended it
            out = "C# stopped";
            return false;
        }
        if (!send(ok ? cs_box::kReply : cs_box::kFail, {std::move(answer)}, end)) return lost("an answer did not get through");
    }
}

std::string boot() {
    std::filesystem::path root;
    const std::filesystem::path fxr = findHostfxr(root);
    if (fxr.empty()) return ".NET not found: install the .NET runtime (the dotnet-runtime package) or set DOTNET_ROOT";
    const std::filesystem::path api = g_dir, helper = api / "vimp-linux-cs";
    for (const auto &f : {helper, api / "CitizenFX.Core.Client.dll"})
        if (!std::filesystem::exists(f)) return "the C# API is not there (" + f.string() + ")";
    auto box = new Box;
    std::string why;
    // The game's own program is not in the box: the helper seeing it means there is no box.
    std::error_code ec;
    const std::filesystem::path game = std::filesystem::read_symlink("/proc/self/exe", ec);
    if (ec) {
        delete box;
        return "cannot name the game's program to check the box with";
    }
    if (!spawn(cs_box::command(root.string(), fxr.string(), api.string(), game.string()),
               box->child, why)) {
        delete box;
        return "a server's C# runs only in a box made with bwrap: " + why;
    }
    for (int fd : {box->child.in, box->child.out, box->child.err}) fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    signal(SIGPIPE, SIG_IGN);
    g_box = box;
    ++g_boxes;
    std::string answer;
    if (!ask({"hello"}, answer, kBootMs)) {
        delete g_box;
        g_box = nullptr;
        return answer;
    }
    g_version = answer;
    return {};
}

// A call into the C# of a resource that has some running.
bool toHost(const std::vector<std::string> &fields, std::string &out) {
    if (!g_running.count(fields[1])) {
        out = "its C# is not running";
        return false;
    }
    return ask(fields, out, kRunMs);
}

}  // namespace

bool init(const std::string &dir, const Env &env, std::string &why) {
    if (g_ready) return true;
    g_env = env;
    g_dir = slashes(dir);
    why = boot();
    g_ready = why.empty();
    return g_ready;
}

bool ready() { return g_ready; }

std::string version() { return g_version; }

std::string start(const std::string &res) {
    if (!g_ready) return "C# is not running here";
    if (!g_box) {
        const std::string why = boot();
        if (!why.empty()) return why;
    }
    std::string out;
    if (!ask({"start", res}, out, kRunMs)) return out;
    g_running.insert(res);
    return {};
}

std::string load(const std::string &res, const std::string &file, const std::string &bytes) {
    std::string out;
    return toHost({"load", res, file, "", bytes}, out) ? std::string() : out;
}

void stop(const std::string &res) {
    std::string out;
    if (!g_running.count(res)) return;
    if (!toHost({"stop", res}, out) && g_env.print) g_env.print(res, "stop: " + out);
    g_running.erase(res);
}

bool ref(const std::string &res, const std::string &id, const std::string &src, const std::string &payload, std::string &out) {
    return toHost({"ref", res, id, src, payload}, out);
}

void tick(const std::string &res) {
    std::string out;
    drainErrors();
    if (!g_running.count(res)) return;
    if (!toHost({"tick", res}, out) && g_running.count(res) && g_env.error) g_env.error(res, "tick: " + out);
}

}  // namespace cs
