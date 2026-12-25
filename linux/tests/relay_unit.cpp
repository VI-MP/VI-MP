// SPDX-License-Identifier: GPL-3.0-or-later
// The relay's framing and the game's end of it (core/relay_protocol.hpp, core/relay_endpoint.hpp), no server needed.
#include "relay_endpoint.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <cstdio>
#include <cstring>

using namespace vimp_linux;

static int g_failed = 0;
static void check(bool ok, const char* what) {
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_failed;
}

int main() {
    uint8_t d1[5] = {'V', 'M', 9, 1, 2};
    uint8_t d2[1500];
    for (size_t i = 0; i < sizeof d2; ++i) d2[i] = static_cast<uint8_t>(i * 7);

    std::string wire;
    check(encodeRelayFrame(d1, sizeof d1, &wire) && wire.size() == 7, "a frame is two length bytes and the datagram");
    check(encodeRelayFrame(d2, sizeof d2, &wire), "a 1500 byte datagram is carried");
    std::string none;
    check(!encodeRelayFrame(d1, 0, &none) && none.empty(), "an empty datagram is refused");
    check(!encodeRelayFrame(d2, 1501, &none) && none.empty(), "a datagram over 1500 is refused");

    {
        RelayReader r;
        std::vector<std::vector<uint8_t>> got;
        r.feed(wire.data(), wire.size(), &got);
        check(got.size() == 2 && got[0].size() == 5 && std::memcmp(got[0].data(), d1, 5) == 0 &&
                  got[1].size() == 1500 && std::memcmp(got[1].data(), d2, 1500) == 0 && !r.broken(),
              "two frames in one read come out whole and in order");
    }
    {
        RelayReader r;
        std::vector<std::vector<uint8_t>> got;
        for (char c : wire) r.feed(&c, 1, &got);
        check(got.size() == 2 && got[1].size() == 1500 && !r.broken(), "one byte at a time gives the same frames");
    }
    {
        RelayReader r;
        std::vector<std::vector<uint8_t>> got;
        const char zero[2] = {0, 0};
        r.feed(zero, 2, &got);
        check(r.broken() && got.empty(), "a zero length means a broken stream");
        RelayReader r2;
        const char big[2] = {static_cast<char>(0xDD), 0x05};  // 1501
        r2.feed(big, 2, &got);
        check(r2.broken(), "a length over 1500 means a broken stream");
    }

    int to_helper[2], from_helper[2];
    if (pipe(to_helper) || pipe(from_helper)) return 2;
    for (int fd : {to_helper[1], from_helper[0]}) fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    RelayEndpoint e(to_helper[1], from_helper[0]);

    check(e.send(d1, sizeof d1), "send puts a frame in the pipe");
    char back[16];
    check(read(to_helper[0], back, sizeof back) == 7 && back[0] == 5 && back[1] == 0, "the helper end sees that frame");
    check(!e.send(d1, 0), "send of an empty datagram is refused");

    uint8_t buf[64];
    check(e.recv(buf, sizeof buf) == 0, "recv with nothing sent returns 0");
    check(write(from_helper[1], wire.data(), 7) == 7, "(the helper sends a frame)");
    check(e.recv(buf, sizeof buf) == 5 && std::memcmp(buf, d1, 5) == 0, "recv gives the datagram");
    check(e.recv(buf, sizeof buf) == 0, "then none");
    check(write(from_helper[1], wire.data(), wire.size()) == static_cast<ssize_t>(wire.size()), "(two frames at once)");
    uint8_t small[8];
    check(e.recv(small, sizeof small) == 5 && e.recv(small, sizeof small) == 8, "a datagram longer than the buffer is cut to it, as recv does");
    close(from_helper[1]);
    check(e.recv(buf, sizeof buf) == -1, "recv says -1 once the helper has gone");

    int full[2];
    if (pipe(full)) return 2;
    fcntl(full[1], F_SETFL, fcntl(full[1], F_GETFL) | O_NONBLOCK);
    RelayEndpoint f(full[1], from_helper[0]);
    int sent = 0;
    while (f.send(d2, sizeof d2) && sent < 1000) ++sent;
    check(sent > 0 && sent < 1000, "a full pipe refuses a send, it does not block");

    std::printf(g_failed ? "FAILED\n" : "relay unit OK\n");
    return g_failed ? 1 : 0;
}
