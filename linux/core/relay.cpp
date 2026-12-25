// SPDX-License-Identifier: GPL-3.0-or-later
#include "relay.hpp"

#include "relay_protocol.hpp"
#include "udp_socket.hpp"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

namespace vimp_linux {

namespace {
void nonblocking(int fd) { fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK); }
// The most datagrams kept for a game that does not read: past this, new ones are dropped, as a full socket would.
constexpr size_t kMaxQueuedBytes = 256 * 1024;
}  // namespace

int runRelay(const SpikeSettings& settings) {
    signal(SIGPIPE, SIG_IGN);
    nonblocking(STDIN_FILENO);
    nonblocking(STDOUT_FILENO);

    UdpSocket udp;
    std::string error;
    if (!udp.open(settings.host, settings.port, error)) {
        std::fprintf(stderr, "relay: %s\n", error.c_str());
        return 1;
    }
    std::fprintf(stderr, "relay: socket ready for %s:%u\n", settings.host.c_str(), static_cast<unsigned>(settings.port));

    RelayReader reader;
    std::string out;  // frames for the game, not yet written
    uint64_t sent = 0, received = 0, dropped = 0, send_errors = 0;
    auto last_log = std::chrono::steady_clock::now();
    bool game_gone = false;

    while (!game_gone) {
        pollfd fds[3];
        fds[0] = {STDIN_FILENO, POLLIN, 0};
        fds[1] = {udp.fd(), POLLIN, 0};
        fds[2] = {STDOUT_FILENO, static_cast<short>(out.empty() ? 0 : POLLOUT), 0};
        poll(fds, 3, 250);

        if (fds[0].revents & (POLLIN | POLLHUP)) {
            for (;;) {
                char buf[4096];
                const ssize_t n = read(STDIN_FILENO, buf, sizeof buf);
                if (n == 0) {
                    game_gone = true;
                    break;
                }
                if (n < 0) {
                    if (errno == EINTR) continue;
                    if (errno != EAGAIN) game_gone = true;
                    break;
                }
                std::vector<std::vector<uint8_t>> frames;
                reader.feed(buf, static_cast<size_t>(n), &frames);
                for (const auto& d : frames) {
                    std::string e;
                    if (udp.send(d.data(), d.size(), e)) ++sent;
                    else ++send_errors;
                }
                if (reader.broken()) {
                    std::fprintf(stderr, "relay: a broken frame from the game: stopping\n");
                    return 1;
                }
            }
        }

        if (fds[1].revents & POLLIN) {
            for (int i = 0; i < 256; ++i) {
                uint8_t buf[kRelayMaxDatagram + 1];
                std::string e;
                const ssize_t n = udp.recvNow(buf, sizeof buf, e);
                if (n <= 0) break;
                ++received;
                if (out.size() >= kMaxQueuedBytes || !encodeRelayFrame(buf, static_cast<size_t>(n), &out)) ++dropped;
            }
        }

        while (!out.empty()) {
            const ssize_t n = write(STDOUT_FILENO, out.data(), out.size());
            if (n > 0) {
                out.erase(0, static_cast<size_t>(n));
            } else if (n < 0 && errno == EINTR) {
                continue;
            } else {
                if (n < 0 && errno != EAGAIN) game_gone = true;
                break;
            }
        }

        const auto now = std::chrono::steady_clock::now();
        if (now - last_log >= std::chrono::seconds(60)) {
            last_log = now;
            std::fprintf(stderr, "relay: to server %llu, from server %llu, dropped %llu, send errors %llu\n",
                         static_cast<unsigned long long>(sent), static_cast<unsigned long long>(received),
                         static_cast<unsigned long long>(dropped), static_cast<unsigned long long>(send_errors));
        }
    }
    std::fprintf(stderr, "relay: stopped (to server %llu, from server %llu, dropped %llu, send errors %llu)\n",
                 static_cast<unsigned long long>(sent), static_cast<unsigned long long>(received),
                 static_cast<unsigned long long>(dropped), static_cast<unsigned long long>(send_errors));
    return 0;
}

}  // namespace vimp_linux
