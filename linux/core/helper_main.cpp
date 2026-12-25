// SPDX-License-Identifier: GPL-3.0-or-later
// vimp-linux-helper [--relay] <settings.ini>, or --http <host> <port> <path> (one GET, core/http_get.hpp): the network half of the VI:MP client on PengVIn.
//
// PengVIn cuts the game off from the network, so the mod starts this program (ABI v1.4 programs API, with the network
// its mod.toml asks for) and talks to it over its stdin and stdout (core/helper_protocol.hpp). The helper holds the
// session with the server; the mod keeps what only the game can do: read the player, make and move ghost peds.
// stdout is protocol only; everything meant for a person goes to stderr, which the mod writes to its log.
#include "helper_protocol.hpp"
#include "http_get.hpp"
#include "relay.hpp"
#include "spike_client.hpp"
#include "stream_fetch.hpp"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <unistd.h>

#include <cerrno>
#include <netdb.h>
#include <sys/socket.h>

#include <chrono>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

#include "udp_socket.hpp"

using namespace vimp_linux;

static void nonblocking(int fd) { fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK); }

int main(int argc, char** argv) {
    if (argc == 6 && std::string(argv[1]) == "--stream-fetch") {
        std::string password;
        std::getline(std::cin, password);
        const std::string line = sf::fetch(argv[2], argv[3], argv[4], password, argv[5]);
        std::printf("%s\n", line.c_str());
        return 0;
    }
    if (argc == 4 && std::string(argv[1]) == "--resolve") {
        UdpSocket probe;
        std::string error;
        if (!probe.open(argv[2], static_cast<uint16_t>(std::atoi(argv[3])), error)) return 1;
        sockaddr_storage peer{};
        socklen_t length = sizeof peer;
        if (getpeername(probe.fd(), reinterpret_cast<sockaddr*>(&peer), &length) != 0) return 1;
        char host[NI_MAXHOST]{}, service[NI_MAXSERV]{};
        if (getnameinfo(reinterpret_cast<const sockaddr*>(&peer), length, host, sizeof host, service, sizeof service,
                        NI_NUMERICHOST | NI_NUMERICSERV) != 0)
            return 1;
        std::printf(peer.ss_family == AF_INET6 ? "[%s]:%s\n" : "%s:%s\n", host, service);
        return 0;
    }
    if (argc == 5 && std::string(argv[1]) == "--http") {
        std::string body;
        const bool connected = httpGet(argv[2], argv[3], argv[4], &body);
        const std::string reply = encodeHttpReply(connected, body);
        fwrite(reply.data(), 1, reply.size(), stdout);
        return 0;
    }
    const bool relay = argc >= 2 && std::string(argv[1]) == "--relay";
    if (argc < (relay ? 3 : 2)) {
        std::fprintf(stderr, "usage: %s [--relay] <settings.ini>\n", argv[0]);
        return 2;
    }
    const char* ini = argv[relay ? 2 : 1];
    std::ifstream in(ini);
    if (!in) {
        std::fprintf(stderr, "helper: cannot read %s\n", ini);
        return 2;
    }
    std::stringstream text;
    text << in.rdbuf();
    SpikeSettings settings;
    std::string error;
    if (!parseSpikeSettings(text.str(), settings, error)) {
        std::fprintf(stderr, "helper: settings: %s\n", error.c_str());
        return 2;
    }
    if (relay) return runRelay(settings);
    signal(SIGPIPE, SIG_IGN);
    nonblocking(STDIN_FILENO);
    nonblocking(STDOUT_FILENO);

    SpikeClient client(settings, [](const std::string& l) {
        std::fprintf(stderr, "helper: %s\n", l.c_str());
        std::fflush(stderr);
    });
    if (!client.start(error)) {
        std::fprintf(stderr, "helper: %s\n", error.c_str());
        return 1;
    }

    const auto t0 = std::chrono::steady_clock::now();
    const auto now = [&] {
        return static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count());
    };
    LineReader lines;
    LocalSample local;
    bool have_local = false, quit = false;
    std::string out;  // at most one frame waiting: a newer one is not made until it has gone
    uint64_t last_empty = 0;
    int code = 0;

    while (!quit) {
        pollfd p{STDIN_FILENO, POLLIN, 0};
        poll(&p, 1, 8);
        for (;;) {
            char buf[2048];
            const ssize_t n = read(STDIN_FILENO, buf, sizeof buf);
            if (n == 0) {
                quit = true;  // the mod is gone
                break;
            }
            if (n < 0) {
                if (errno != EINTR && errno != EAGAIN) quit = true;
                if (errno != EINTR) break;
                continue;
            }
            std::vector<std::string> got;
            lines.feed(buf, static_cast<size_t>(n), &got);
            for (const auto& l : got) {
                if (l == "Q") quit = true;
                else if (decodeLocal(l, &local)) have_local = true;
            }
        }

        const uint64_t t = now();
        client.step(t);
        if (client.refused()) {
            std::fprintf(stderr, "helper: the server refused this client\n");
            code = 3;
            break;
        }
        if (client.welcomed()) {
            if (have_local) client.sendLocal(t, local);
            if (out.empty()) {
                const Session& s = *client.session();
                out = encodeFrame(wantsFrom(s.entities(), s.id(), static_cast<uint32_t>(s.serverNow(t)) - kGhostDelayMs));
            }
        } else if (out.empty() && t - last_empty >= 500) {
            last_empty = t;
            out = "E\n";  // no session: no ghosts
        }
        while (!out.empty()) {
            const ssize_t n = write(STDOUT_FILENO, out.data(), out.size());
            if (n > 0) {
                out.erase(0, static_cast<size_t>(n));
            } else if (n < 0 && errno == EINTR) {
                continue;
            } else {
                if (n < 0 && errno != EAGAIN) quit = true;  // the mod closed its end
                break;
            }
        }
    }
    client.stop(now());
    return code;
}
