// Stage 3 step 4 proof: our client's local pose, as another player sees it through the real vimp-server.
//   vimp-linux-pose-check <host:port>
// Client A walks a 5 m circle at 3 m/s through SpikeClient::sendLocal; client B is a plain Session that watches.
#include "ghost.hpp"
#include "spike_client.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

namespace {
int g_failed = 0;
void check(bool ok, const char* what) {
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_failed;
}
}  // namespace

// What the ghost layer asks of the game, written down.
struct Recorder : vimp_linux::GhostSpawner {
    int spawns = 0, removes = 0, places = 0;
    uint64_t model = 0;
    float worst = 0;  // furthest a placed ghost was from the circle (m)
    bool spawn(uint16_t, uint64_t m, const vimp_linux::GhostPlace&) override {
        ++spawns;
        model = m;
        return true;
    }
    void place(uint16_t, const vimp_linux::GhostPlace& at) override {
        ++places;
        worst = std::max(worst, std::fabs(std::hypot(at.pos[0] - 100.0f, at.pos[1] - 200.0f) - 5.0f));
    }
    void remove(uint16_t) override { ++removes; }
};

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s <host:port>\n", argv[0]);
        return 2;
    }
    const std::string where = argv[1];
    const size_t colon = where.rfind(':');
    if (colon == std::string::npos) return 2;
    const std::string host = where.substr(0, colon);
    const uint16_t port = static_cast<uint16_t>(std::atoi(where.c_str() + colon + 1));

    constexpr uint64_t kModel = 0x32EDCFD0174003E8ull;
    constexpr float kCx = 100.0f, kCy = 200.0f, kCz = 30.0f, kRadius = 5.0f, kSpeed = 3.0f;
    constexpr double kPi = 3.14159265358979323846;

    vimp_linux::SpikeSettings settings;
    settings.host = host;
    settings.port = port;
    settings.name = "PoseWalker";
    vimp_linux::SpikeClient a(settings, [](const std::string& l) { std::printf("A: %s\n", l.c_str()); });
    vimp_linux::SessionConfig cfg_b;
    cfg_b.host = host;
    cfg_b.port = port;
    cfg_b.name = "PoseWatcher";
    vimp_linux::Session b(cfg_b);
    std::string error;
    if (!a.start(error) || !b.open(error)) {
        std::fprintf(stderr, "start: %s\n", error.c_str());
        return 1;
    }

    const auto t0 = std::chrono::steady_clock::now();
    const auto now = [&] {
        return static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count());
    };
    Recorder ghost_game;
    vimp_linux::GhostSet ghosts;
    uint64_t walk_from = 0, last_b_move = 0;
    uint64_t moves_at_start = 0;
    while (now() < 9000) {
        const uint64_t t = now();
        a.step(t);
        b.pump(t);
        if (a.welcomed() && b.welcomed()) {
            if (!walk_from) {
                walk_from = t;
                moves_at_start = a.session()->stats().moves_sent;
            }
            const double ang = (kSpeed / kRadius) * static_cast<double>(t - walk_from) / 1000.0;
            vimp_linux::LocalSample s;
            s.pos[0] = kCx + kRadius * static_cast<float>(std::cos(ang));
            s.pos[1] = kCy + kRadius * static_cast<float>(std::sin(ang));
            s.pos[2] = kCz;
            s.heading = static_cast<float>(std::fmod(ang, 2 * kPi));
            s.flags = 2;  // running
            s.model = kModel;
            a.sendLocal(t, s);
            if (t - last_b_move >= 50) {  // B stands close by, so the server shows it A
                last_b_move = t;
                wire::Pose pb;
                pb.pos[0] = kCx + 2.0f;
                pb.pos[1] = kCy;
                pb.pos[2] = kCz;
                b.sendMove(b.id(), pb, t);
            }
            ghosts.update(b.entities(), b.id(), static_cast<uint32_t>(b.serverNow(t)) - vimp_linux::kGhostDelayMs, t,
                          ghost_game);
            if (t - walk_from >= 6000) break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }

    check(a.welcomed() && b.welcomed(), "both clients welcomed");
    const uint64_t sent = a.session()->stats().moves_sent - moves_at_start;
    std::printf("A sent %llu moves in 6 s\n", static_cast<unsigned long long>(sent));
    check(sent >= 100 && sent <= 135, "about 20 MOVEs a second (100 to 135 in 6 s)");

    const auto it = b.entities().find(a.session()->id());
    check(it != b.entities().end(), "B sees A as an entity");
    if (it != b.entities().end()) {
        const auto& e = it->second;
        std::printf("B holds %zu poses of A; entity kind %u, owner %u\n", e.poses.size(), e.kind, e.owner);
        check(e.poses.size() >= 20, "B has at least 20 poses of A");
        float worst = 0;
        std::vector<float> speeds;
        int running = 0;
        for (const auto& [tick, pose] : e.poses) {
            const float d = std::hypot(pose.pos[0] - kCx, pose.pos[1] - kCy);
            worst = std::max(worst, std::fabs(d - kRadius));
            if ((pose.flags & 3) == 2) ++running;
            speeds.push_back(std::hypot(pose.vel[0], pose.vel[1]));
        }
        std::printf("largest distance from the 5 m circle: %.3f m\n", worst);
        check(worst < 0.3f, "every pose B holds is on A's circle");
        check(running == static_cast<int>(e.poses.size()), "the running gait reaches B on every pose");
        std::sort(speeds.begin(), speeds.end());
        const float median = speeds.empty() ? 0 : speeds[speeds.size() / 2];
        std::printf("median speed B reads: %.2f m/s\n", median);
        check(median > 2.3f && median < 3.7f, "median speed is about 3 m/s");
        const auto* node = e.node(wire::NODE_APPEARANCE);
        check(node != nullptr && node->version == 1 && node->data.size() == 16, "appearance node: version 1, 16 bytes");
        uint64_t key = 0;
        if (node && node->data.size() >= 8) std::memcpy(&key, node->data.data(), 8);
        check(key == kModel, "appearance node holds A's model key");
    }
    check(ghost_game.spawns == 1 && ghost_game.model == kModel, "one ghost, made with A's model");
    std::printf("ghost placed %d times, furthest %.3f m from the circle\n", ghost_game.places, ghost_game.worst);
    check(ghost_game.places > 200 && ghost_game.worst < 0.6f, "the ghost follows A round the circle");
    a.stop(now());
    for (const uint64_t until = now() + 4000; now() < until && ghosts.size();) {  // A is gone: so is its ghost
        const uint64_t t = now();
        b.pump(t);
        ghosts.update(b.entities(), b.id(), static_cast<uint32_t>(b.serverNow(t)) - vimp_linux::kGhostDelayMs, t, ghost_game);
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
    check(ghost_game.removes == 1 && ghosts.size() == 0, "the ghost is removed when A leaves");
    b.sendBye(now());
    std::printf(g_failed ? "pose check FAILED\n" : "pose check OK\n");
    return g_failed ? 1 : 0;
}
