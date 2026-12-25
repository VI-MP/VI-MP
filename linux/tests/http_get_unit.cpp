// SPDX-License-Identifier: GPL-3.0-or-later
// core/http_get.hpp against a one-connection server on loopback: the request, the answer, a refused port, a silent
// server and the 32 KB cap.
#include "http_get.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>

#include <chrono>
#include <cstdio>
#include <thread>

using namespace vimp_linux;

static int g_failed = 0;
static void check(bool ok, const char* what) {
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_failed;
}

struct Server {
    int listener = -1;
    std::string port, request;
    std::thread worker;
    Server(const std::string& answer, bool silent = false) {
        listener = socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        bind(listener, reinterpret_cast<sockaddr*>(&a), sizeof a);
        listen(listener, 1);
        socklen_t len = sizeof a;
        getsockname(listener, reinterpret_cast<sockaddr*>(&a), &len);
        port = std::to_string(ntohs(a.sin_port));
        worker = std::thread([this, answer, silent] {
            const int c = accept(listener, nullptr, nullptr);
            char buf[1024];
            const ssize_t n = recv(c, buf, sizeof buf, 0);
            if (n > 0) request.assign(buf, static_cast<size_t>(n));
            if (silent) std::this_thread::sleep_for(std::chrono::milliseconds(2500));
            else send(c, answer.data(), answer.size(), MSG_NOSIGNAL);
            close(c);
        });
    }
    ~Server() {
        worker.join();
        close(listener);
    }
};

int main() {
    {
        Server s("HTTP/1.0 200 OK\r\n\r\n{\"server\":\"VI:MP 0.3.5\"}");
        std::string body;
        check(httpGet("127.0.0.1", s.port, "/info.json", &body), "connects and reads the answer");
        s.worker.join();
        s.worker = std::thread([] {});
        check(body.find("{\"server\":\"VI:MP 0.3.5\"}") != std::string::npos && body.find("\r\n\r\n") != std::string::npos,
              "the answer keeps its headers and body");
        check(s.request.rfind("GET /info.json HTTP/1.0\r\n", 0) == 0, "the request is an HTTP/1.0 GET of the path");
    }
    {
        int l = socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        bind(l, reinterpret_cast<sockaddr*>(&a), sizeof a);
        socklen_t len = sizeof a;
        getsockname(l, reinterpret_cast<sockaddr*>(&a), &len);
        const std::string port = std::to_string(ntohs(a.sin_port));
        close(l);
        std::string body;
        check(!httpGet("127.0.0.1", port, "/info.json", &body) && body.empty(), "a closed port is not connected");
    }
    {
        Server s("", true);
        std::string body;
        const auto t0 = std::chrono::steady_clock::now();
        const bool ok = httpGet("127.0.0.1", s.port, "/x", &body, 500);
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        check(ok && body.empty() && ms < 1500, "a silent server: connected, empty answer, gives up on time");
    }
    {
        Server s(std::string(100000, 'x'));
        std::string body;
        httpGet("127.0.0.1", s.port, "/big", &body);
        check(body.size() == kHttpMaxBody, "the answer is cut at 32 KB");
    }
    {
        std::string body;
        check(decodeHttpReply(encodeHttpReply(true, "abc"), &body) && body == "abc", "the helper's reply round-trips");
        std::string none;
        check(!decodeHttpReply(encodeHttpReply(false, "abc"), &none) && none.empty(), "no connection says N");
        check(!decodeHttpReply("", &none) && !decodeHttpReply("X\nabc", &none), "anything else is no connection");
    }
    std::printf("%s\n", g_failed ? "FAILED" : "all ok");
    return g_failed ? 1 : 0;
}
