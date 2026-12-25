// SPDX-License-Identifier: GPL-3.0-or-later
// Stage 3 step 6 helper: a second player for the in-game run.
//   vimp-linux-ghost-probe <host:port> <seconds>
// It joins the server, waits to see the in-game player, then walks a 3 m circle round that player, wearing the same
// model, so the game's ghost ped for it can be seen next to the real one. Until it has seen the player it stands at
// the place the run's scene teleports to.
#include "ghost.hpp"
#include "spike_client.hpp"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s <host:port> <seconds>\n", argv[0]);
        return 2;
    }
    const std::string where = argv[1];
    const size_t colon = where.rfind(':');
    if (colon == std::string::npos) return 2;
    vimp_linux::SpikeSettings settings;
    settings.host = where.substr(0, colon);
    settings.port = static_cast<uint16_t>(std::atoi(where.c_str() + colon + 1));
    settings.name = "GhostProbe";
    vimp_linux::SpikeClient probe(settings, [](const std::string& l) { std::printf("probe: %s\n", l.c_str()); });
    std::string error;
    if (!probe.start(error)) {
        std::fprintf(stderr, "start: %s\n", error.c_str());
        return 1;
    }

    const auto t0 = std::chrono::steady_clock::now();
    const auto now = [&] {
        return static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count());
    };
    const uint64_t end_ms = static_cast<uint64_t>(std::atoi(argv[2])) * 1000;
    constexpr float kRadius = 3.0f, kSpeed = 1.5f;  // m, m/s
    float centre[3] = {-652.87f, -182.82f, 3.4f};
    uint64_t model = 0, last_log = 0;
    bool saw_player = false;
    double angle = 0;
    uint64_t last = now();
    while (now() < end_ms) {
        const uint64_t t = now();
        probe.step(t);
        if (probe.welcomed()) {
            const auto& ents = probe.session()->entities();
            for (const auto& [net, e] : ents) {
                if (net == probe.session()->id() || e.kind != vimp_linux::kPlayerKind || e.poses.empty()) continue;
                std::memcpy(centre, e.poses.back().second.pos, sizeof centre);
                if (const auto* n = e.node(wire::NODE_APPEARANCE); n && n->data.size() >= 8)
                    std::memcpy(&model, n->data.data(), 8);
                if (!saw_player) std::printf("probe: sees the in-game player (net %u) at %.1f %.1f %.1f, model 0x%016llX\n", net,
                                             centre[0], centre[1], centre[2], static_cast<unsigned long long>(model));
                saw_player = true;
            }
            angle += (kSpeed / kRadius) * static_cast<double>(t - last) / 1000.0;
            vimp_linux::LocalSample s;
            s.pos[0] = centre[0] + kRadius * static_cast<float>(std::cos(angle));
            s.pos[1] = centre[1] + kRadius * static_cast<float>(std::sin(angle));
            s.pos[2] = centre[2];
            s.heading = static_cast<float>(std::fmod(angle, 6.2831853));
            s.flags = 1;  // walking
            s.model = model;
            probe.sendLocal(t, s);
            if (t - last_log >= 3000) {
                last_log = t;
                std::printf("probe: %.0f s, %s, at %.1f %.1f\n", t / 1000.0, saw_player ? "following the player" : "waiting for the player",
                            s.pos[0], s.pos[1]);
            }
        }
        last = t;
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
    probe.stop(now());
    std::printf("probe done: saw the in-game player: %s\n", saw_player ? "yes" : "no");
    return saw_player ? 0 : 1;
}
