// A scripted second player for trying a real client against a local server: joins, shows chat, walks a circle and says
// one line.
//   vimp-linux-scripted-player <ini file> <seconds> <x> <y> <z> <model key hex>
//   vimp-linux-scripted-player <ini file> <seconds> follow <radius m> <model key hex>   circles the first other player
// Add `hostile` last and it sends a 10-damage hit on that player every 1.5 s once it has stood next to them for 20 s.
#include "spike_client.hpp"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <thread>

int main(int argc, char** argv) {
    bool hostile = false;
    for (int i = 3; i < argc; ++i) hostile = hostile || std::string(argv[i]) == "hostile";
    const bool follow = argc >= 6 && std::string(argv[3]) == "follow";
    if (argc < (follow ? 6 : 7)) {
        std::fprintf(stderr, "usage: %s <ini file> <seconds> (<x> <y> <z> | follow <radius>) <model key hex>\n", argv[0]);
        return 2;
    }
    std::ifstream in(argv[1]);
    std::stringstream text;
    text << in.rdbuf();
    vimp_linux::SpikeSettings settings;
    std::string error;
    if (!in || !vimp_linux::parseSpikeSettings(text.str(), settings, error)) {
        std::fprintf(stderr, "settings: %s\n", error.c_str());
        return 2;
    }
    const double seconds = std::atof(argv[2]);
    float cx = follow ? 0.0f : static_cast<float>(std::atof(argv[3])), cy = follow ? 0.0f : static_cast<float>(std::atof(argv[4])),
          cz = follow ? 0.0f : static_cast<float>(std::atof(argv[5]));
    const float radius = follow ? static_cast<float>(std::atof(argv[4])) : 4.0f;
    const uint64_t model = std::strtoull(argv[follow ? 5 : 6], nullptr, 16);
    bool haveCenter = !follow;
    vimp_linux::SpikeClient client(settings, [](const std::string& line) { std::printf("log: %s\n", line.c_str()); });
    if (!client.start(error)) {
        std::fprintf(stderr, "start: %s\n", error.c_str());
        return 1;
    }
    const auto t0 = std::chrono::steady_clock::now();
    const auto now = [&] {
        return static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count());
    };
    bool shownChat = false, said = false;
    uint16_t victim = 0;
    uint64_t nextHit = 0;
    int hitsSent = 0;
    uint64_t joinedAt = 0;
    while (now() < static_cast<uint64_t>(seconds * 1000)) {
        const uint64_t t = now();
        client.step(t);
        if (client.refused()) break;
        if (client.welcomed()) {
            if (!joinedAt) joinedAt = t;
            if (!shownChat) {
                client.session()->sendBlob(9, {});   // KIND_HELLO_CHAT
                client.session()->sendBlob(16, {});  // KIND_HELLO_COMBAT: the server hands hits only to players who say it
                shownChat = true;
            }
            if (follow) {
                for (const auto& [net, e] : client.session()->entities()) {
                    if (e.kind != 1 || e.poses.empty()) continue;
                    const wire::Pose& p = e.poses.back().second;
                    cx = p.pos[0];
                    cy = p.pos[1];
                    cz = p.pos[2];
                    haveCenter = true;
                    victim = e.owner;
                    break;
                }
            }
            if (!haveCenter) {
                std::this_thread::sleep_for(std::chrono::milliseconds(16));
                continue;
            }
            const double a = (t - joinedAt) / 1000.0 * 1.4 / radius;  // 1.4 m/s
            vimp_linux::LocalSample s;
            s.pos[0] = cx + radius * static_cast<float>(std::cos(a));
            s.pos[1] = cy + radius * static_cast<float>(std::sin(a));
            s.pos[2] = cz;
            s.heading = static_cast<float>(std::fmod(a * 180.0 / 3.14159265 + 90.0, 360.0));
            s.model = model;
            client.sendLocal(t, s);
            if (hostile && victim && haveCenter && t - joinedAt > 20000 && t >= nextHit) {
                std::vector<uint8_t> body(12, 0);
                const uint16_t damage = 10;
                std::memcpy(body.data(), &victim, 2);
                std::memcpy(body.data() + 2, &damage, 2);
                client.session()->sendBlob(17, body);  // KIND_HIT: u16 target, u16 damage, u64 weapon
                ++hitsSent;
                nextHit = t + 1500;
            }
            if (!said && t - joinedAt > 12000) {
                const std::string line = "hello from the scripted player";
                client.session()->sendBlob(8, std::vector<uint8_t>(line.begin(), line.end()));  // KIND_CHAT
                said = true;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
    client.stop(now());
    std::printf("scripted player done: welcomed %d, chat said %d, hits sent %d\n", client.welcomed(), said, hitsSent);
    return client.welcomed() ? 0 : 1;
}
