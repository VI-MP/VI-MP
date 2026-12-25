// SPDX-License-Identifier: GPL-3.0-or-later
// The helper as the mod will use it: a child process with stdin, stdout and stderr pipes, against the real vimp-server.
//   vimp-linux-helper-check <helper> <host:port>
// This program plays the mod: it feeds the helper a player walking a 5 m circle (as "L" lines), and reads the ghost
// frames back. A second real client, B, is the other player; the helper must report B as the one ghost, in B's model,
// following B's circle, and report none once B has left. Closing its stdin must end the helper cleanly.
#include "helper_protocol.hpp"
#include "spike_client.hpp"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

using namespace vimp_linux;

namespace {
int g_failed = 0;
void check(bool ok, const char* what) {
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_failed;
}
void nonblocking(int fd) { fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK); }
}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s <helper> <host:port>\n", argv[0]);
        return 2;
    }
    const std::string helper = argv[1], where = argv[2];
    const size_t colon = where.rfind(':');
    if (colon == std::string::npos) return 2;
    constexpr uint64_t kModelA = 0x32EDCFD0174003E8ull, kModelB = 0x00000000DEADBEEFull;
    constexpr float kCx = 100.0f, kCy = 200.0f, kCz = 30.0f;

    char dir[] = "/tmp/vimp-helper-check.XXXXXX";
    if (!mkdtemp(dir)) return 2;
    const std::string ini = std::string(dir) + "/helper.ini";
    if (FILE* f = std::fopen(ini.c_str(), "w")) {
        std::fprintf(f, "server = %s\nname = HelperA\n", where.c_str());
        std::fclose(f);
    }

    int in[2], out[2], err[2];
    if (pipe(in) || pipe(out) || pipe(err)) return 2;
    signal(SIGPIPE, SIG_IGN);
    const pid_t pid = fork();
    if (pid == 0) {
        dup2(in[0], 0);
        dup2(out[1], 1);
        dup2(err[1], 2);
        for (int fd : {in[0], in[1], out[0], out[1], err[0], err[1]}) close(fd);
        execl(helper.c_str(), helper.c_str(), ini.c_str(), static_cast<char*>(nullptr));
        _exit(127);
    }
    close(in[0]);
    close(out[1]);
    close(err[1]);
    nonblocking(out[0]);
    nonblocking(err[0]);
    nonblocking(in[1]);

    SpikeSettings sb;
    sb.host = where.substr(0, colon);
    sb.port = static_cast<uint16_t>(std::atoi(where.c_str() + colon + 1));
    sb.name = "HelperB";
    SpikeClient b(sb, [](const std::string& l) { std::printf("B: %s\n", l.c_str()); });
    std::string error;
    if (!b.start(error)) {
        std::fprintf(stderr, "B: %s\n", error.c_str());
        return 1;
    }

    const auto t0 = std::chrono::steady_clock::now();
    const auto now = [&] {
        return static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count());
    };
    FrameReader frames;
    std::string helper_log;
    std::vector<GhostWant> last;
    uint64_t frame_count = 0, walk_from = 0, b_gone_at = 0, ghost_free_at = 0;
    float ghost_worst = 0;
    bool had_ghost = false;
    constexpr uint64_t kWalkMs = 7000;

    const auto drain = [&] {
        char buf[4096];
        for (ssize_t n; (n = read(out[0], buf, sizeof buf)) > 0;) frames.feed(buf, static_cast<size_t>(n));
        for (ssize_t n; (n = read(err[0], buf, sizeof buf)) > 0;) helper_log.append(buf, static_cast<size_t>(n));
        std::vector<GhostWant> w;
        while (frames.take(&w)) {
            ++frame_count;
            last = w;
        }
    };

    while (now() < kWalkMs + 9000) {
        const uint64_t t = now();
        b.step(t);
        drain();
        const bool both = b.welcomed() && helper_log.find("welcomed") != std::string::npos;
        if (both && !walk_from) walk_from = t;
        if (walk_from && !b_gone_at) {
            const double ta = static_cast<double>(t - walk_from) / 1000.0;
            // A (inside the helper): a 5 m circle at 3 m/s.
            LocalSample a;
            a.pos[0] = kCx + 5.0f * static_cast<float>(std::cos(ta * 0.6));
            a.pos[1] = kCy + 5.0f * static_cast<float>(std::sin(ta * 0.6));
            a.pos[2] = kCz;
            a.heading = static_cast<float>(std::fmod(ta * 0.6, 6.2831853));
            a.flags = 2;
            a.model = kModelA;
            const std::string line = encodeLocal(a);
            if (write(in[1], line.data(), line.size()) < 0 && errno != EAGAIN) check(false, "writing to the helper");
            // B: a 4 m circle round A's, so the server shows them to each other.
            LocalSample s;
            s.pos[0] = kCx + 4.0f * static_cast<float>(std::cos(ta * 0.5));
            s.pos[1] = kCy + 4.0f * static_cast<float>(std::sin(ta * 0.5));
            s.pos[2] = kCz;
            s.flags = 1;
            s.model = kModelB;
            b.sendLocal(t, s);
            if (t - walk_from > 2500 && last.size() == 1) {
                const float d = std::hypot(last[0].at.pos[0] - kCx, last[0].at.pos[1] - kCy);
                ghost_worst = std::max(ghost_worst, std::fabs(d - 4.0f));
                had_ghost = true;
            }
            if (t - walk_from >= kWalkMs) {
                b.stop(t);
                b_gone_at = t;
            }
        }
        if (b_gone_at && last.empty() && !ghost_free_at) ghost_free_at = t;
        if (ghost_free_at) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    std::printf("helper sent %llu frames; last frame holds %zu ghost(s)\n", static_cast<unsigned long long>(frame_count), last.size());
    check(helper_log.find("welcomed") != std::string::npos, "the helper was welcomed by the server");
    check(frame_count > 150, "frames come steadily (over 150 in the run)");
    check(had_ghost, "one ghost was reported while B walked");
    std::printf("ghost furthest from B's circle: %.3f m\n", ghost_worst);
    check(had_ghost && ghost_worst < 1.0f, "the ghost follows B's circle");
    check(ghost_free_at != 0, "no ghost once B has left");

    {  // the helper's own player, as B saw it: on A's 5 m circle, in A's model
        size_t poses = 0;
        float worst = 0;
        uint64_t model = 0;
        for (const auto& [net, e] : b.session()->entities()) {
            if (net == b.session()->id() || e.kind != kPlayerKind) continue;
            poses = e.poses.size();
            for (const auto& [tick, p] : e.poses) worst = std::max(worst, std::fabs(std::hypot(p.pos[0] - kCx, p.pos[1] - kCy) - 5.0f));
            model = ghostModelOf(e);
        }
        std::printf("B holds %zu poses of the helper's player, furthest %.3f m from its circle\n", poses, worst);
        check(poses >= 20 && worst < 0.3f, "B sees the helper's player on its circle");
        check(model == kModelA, "B sees the helper's player in the model the mod sent");
    }

    close(in[1]);  // the mod is gone: the helper must end
    int status = 0;
    pid_t ended = 0;
    for (int i = 0; i < 300 && !ended; ++i) {
        ended = waitpid(pid, &status, WNOHANG);
        if (!ended) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    check(ended == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0, "the helper exits 0 when its stdin closes");
    if (ended != pid) kill(pid, SIGTERM);
    std::printf("--- helper log\n%s---\n", helper_log.c_str());
    unlink(ini.c_str());
    rmdir(dir);
    std::printf(g_failed ? "helper check FAILED\n" : "helper check OK\n");
    return g_failed ? 1 : 0;
}
