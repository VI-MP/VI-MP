// Headless harness for SpikeClient: runs the per-frame loop against a server, as the game's script does.
//   vimp-linux-client <ini file> [seconds]   exit 0 once welcomed and the clock synced
#include "spike_client.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <thread>

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s <ini file> [seconds]\n", argv[0]);
        return 2;
    }
    std::ifstream in(argv[1]);
    if (!in) {
        std::fprintf(stderr, "cannot read %s\n", argv[1]);
        return 2;
    }
    std::stringstream text;
    text << in.rdbuf();
    vimp_linux::SpikeSettings settings;
    std::string error;
    if (!vimp_linux::parseSpikeSettings(text.str(), settings, error)) {
        std::fprintf(stderr, "settings: %s\n", error.c_str());
        return 2;
    }
    const double seconds = argc > 2 ? std::atof(argv[2]) : 5.0;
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
    bool ok = false;
    while (now() < static_cast<uint64_t>(seconds * 1000)) {
        client.step(now());
        if (client.refused()) break;
        if (client.welcomed() && client.clockSynced()) {
            ok = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(16));  // one frame
    }
    client.stop(now());
    std::printf(ok ? "spike client OK\n" : "spike client FAILED\n");
    return ok ? 0 : 1;
}
