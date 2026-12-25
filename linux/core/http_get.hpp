// SPDX-License-Identifier: GPL-3.0-or-later
// One HTTP/1.0 GET over TCP, as client/vimp.cpp's netHttpGet does it on Windows: 1.5 s to connect, send and read,
// the whole answer (headers included) up to 32 KB. Used by `vimp-linux-helper --http`, because the game on PengVIn
// has no network. The reply the helper prints is "C\n" and the answer when the connection was made, "N\n" when not.
#pragma once

#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <string>

namespace vimp_linux {

constexpr size_t kHttpMaxBody = 32768;

inline bool httpGet(const std::string& host, const std::string& port, const std::string& path, std::string* body,
                    int timeoutMs = 1500) {
    addrinfo hints{}, *res = nullptr;
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host.c_str(), port.c_str(), &hints, &res) != 0 || !res) return false;
    bool connected = false;
    const int fd = socket(res->ai_family, SOCK_STREAM, 0);
    if (fd >= 0) {
        timeval tv{timeoutMs / 1000, (timeoutMs % 1000) * 1000};
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
        // SO_SNDTIMEO bounds connect() on Linux.
        if (connect(fd, res->ai_addr, res->ai_addrlen) == 0) {
            connected = true;
            const std::string req = "GET " + path + " HTTP/1.0\r\nHost: vimp\r\nConnection: close\r\n\r\n";
            if (send(fd, req.data(), req.size(), MSG_NOSIGNAL) == static_cast<ssize_t>(req.size())) {
                char buf[2048];
                ssize_t n;
                while (body->size() < kHttpMaxBody && (n = recv(fd, buf, sizeof buf, 0)) > 0) body->append(buf, static_cast<size_t>(n));
                if (body->size() > kHttpMaxBody) body->resize(kHttpMaxBody);
            }
        }
        close(fd);
    }
    freeaddrinfo(res);
    return connected;
}

inline std::string encodeHttpReply(bool connected, const std::string& body) { return connected ? "C\n" + body : "N\n"; }

// false: no connection (or a reply that is not ours). body gets what followed "C\n".
inline bool decodeHttpReply(const std::string& out, std::string* body) {
    if (out.size() >= 2 && out[0] == 'C' && out[1] == '\n') {
        body->append(out, 2, std::string::npos);
        return true;
    }
    return false;
}

}  // namespace vimp_linux
