// SPDX-License-Identifier: GPL-3.0-or-later
// The relay as the game will use it: vimp-linux-helper --relay as a child process on pipes, against the real
// vimp-server.   vimp-linux-relay-check <helper> <host:port>
// This program plays the game's own network code: it builds its own HELLO and PING datagrams, hands them to the
// relay, and reads the server's answers back. Nothing in the helper knows what they are.
#include "relay_endpoint.hpp"
#include "wire_include.hpp"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <random>
#include <string>

using namespace vimp_linux;

static int g_failed = 0;
static void check(bool ok, const char* what) {
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_failed;
}
static uint64_t nowMs() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                     std::chrono::steady_clock::now().time_since_epoch()).count());
}

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s <helper> <host:port>\n", argv[0]);
        return 2;
    }
    const std::string helper = argv[1], where = argv[2];
    char ini[] = "/tmp/vimp-relay-check.XXXXXX";
    const int ifd = mkstemp(ini);
    if (ifd < 0) return 2;
    close(ifd);
    std::ofstream(ini) << "server = " << where << "\n";

    int to_h[2], from_h[2];
    if (pipe(to_h) || pipe(from_h)) return 2;
    const pid_t pid = fork();
    if (pid == 0) {
        dup2(to_h[0], STDIN_FILENO);
        dup2(from_h[1], STDOUT_FILENO);
        close(to_h[0]); close(to_h[1]); close(from_h[0]); close(from_h[1]);
        execl(helper.c_str(), helper.c_str(), "--relay", ini, static_cast<char*>(nullptr));
        _exit(127);
    }
    close(to_h[0]);
    close(from_h[1]);
    for (int fd : {to_h[1], from_h[0]}) fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    RelayEndpoint relay(to_h[1], from_h[0]);

    std::random_device rd;
    const uint64_t session = (static_cast<uint64_t>(rd()) << 32) ^ rd() ^ 1;
    const auto hello = [&] {
        wire::Writer w(wire::HELLO);
        w.put<uint16_t>(wire::kVersion);
        w.str("RelayCheck");
        w.put<uint8_t>(0);  // install key
        w.put<uint8_t>(0);  // password
        w.put<uint64_t>(session);
        const std::string v = VIMP_VERSION_STR;
        w.put<uint8_t>(static_cast<uint8_t>(v.size()));
        for (char c : v) w.put<uint8_t>(static_cast<uint8_t>(c));
        relay.send(w.b.data(), w.b.size());
    };

    bool welcomed = false;
    uint16_t id = 0;
    uint64_t last_hello = 0;
    int datagrams = 0;
    const uint64_t t0 = nowMs();
    while (!welcomed && nowMs() - t0 < 5000) {
        if (nowMs() - last_hello >= 300) {
            hello();
            last_hello = nowMs();
        }
        uint8_t buf[1500];
        int n;
        while ((n = relay.recv(buf, sizeof buf)) > 0) {
            ++datagrams;
            if (n >= 3 && buf[0] == 'V' && buf[1] == 'M' && buf[2] == wire::WELCOME) {
                wire::Reader r{buf + 3, static_cast<size_t>(n) - 3};
                id = r.get<uint16_t>();
                welcomed = r.ok;
            }
        }
        poll(nullptr, 0, 10);
    }
    check(welcomed, "HELLO went out through the relay and WELCOME came back");
    std::printf("      player id %u after %llu ms, %d datagram(s)\n", id, static_cast<unsigned long long>(nowMs() - t0), datagrams);

    bool ponged = false, echoed = false;
    const uint64_t stamp = nowMs();
    {
        wire::Writer w(wire::PING);
        w.put<uint64_t>(stamp);
        check(relay.send(w.b.data(), w.b.size()), "PING handed to the relay");
    }
    const uint64_t t1 = nowMs();
    while (!ponged && nowMs() - t1 < 3000) {
        uint8_t buf[1500];
        int n;
        while ((n = relay.recv(buf, sizeof buf)) > 0) {
            if (n >= 3 && buf[2] == wire::PONG) {
                wire::Reader r{buf + 3, static_cast<size_t>(n) - 3};
                const uint64_t t = r.get<uint64_t>();
                ponged = r.ok;
                echoed = r.ok && t == stamp;
            }
        }
        poll(nullptr, 0, 5);
    }
    check(ponged, "PONG came back");
    check(echoed, "the PONG carries our PING's number, so the datagram arrived whole");

    {
        wire::Writer w(wire::BYE);
        relay.send(w.b.data(), w.b.size());
    }
    poll(nullptr, 0, 200);
    close(to_h[1]);  // the game is gone
    int status = 0;
    bool exited = false;
    for (int i = 0; i < 100 && !exited; ++i) {
        if (waitpid(pid, &status, WNOHANG) == pid) exited = true;
        else poll(nullptr, 0, 50);
    }
    check(exited && WIFEXITED(status) && WEXITSTATUS(status) == 0, "closing the game's end ends the helper with exit 0");
    if (!exited) kill(pid, SIGKILL);
    unlink(ini);
    std::printf(g_failed ? "FAILED\n" : "relay check OK\n");
    return g_failed ? 1 : 0;
}
