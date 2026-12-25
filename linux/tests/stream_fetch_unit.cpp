// SPDX-License-Identifier: GPL-3.0-or-later
// core/stream_fetch.hpp against a fake server on loopback: what is taken, what is refused, the cache and its layout.
#include "stream_fetch.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>

#include <atomic>
#include <functional>
#include <map>

using namespace vimp_linux;
namespace fs = std::filesystem;

static int g_failed = 0;
static void check(bool ok, const char* what) {
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_failed;
}

struct Fake {
    int listener = -1;
    std::string port;
    std::atomic<bool> stop{false};
    std::atomic<int> blobAsks{0};
    std::string lastPassword;
    std::function<std::pair<int, std::string>(const std::string&)> answer;
    std::thread worker;
    Fake() {
        listener = socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        bind(listener, reinterpret_cast<sockaddr*>(&a), sizeof a);
        listen(listener, 8);
        socklen_t len = sizeof a;
        getsockname(listener, reinterpret_cast<sockaddr*>(&a), &len);
        port = std::to_string(ntohs(a.sin_port));
        timeval tv{0, 100000};
        setsockopt(listener, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        worker = std::thread([this] {
            while (!stop) {
                pollfd p{listener, POLLIN, 0};
                if (poll(&p, 1, 50) <= 0) continue;
                const int c = accept(listener, nullptr, nullptr);
                char buf[2048];
                const ssize_t n = recv(c, buf, sizeof buf, 0);
                const std::string req(buf, n > 0 ? static_cast<size_t>(n) : 0);
                const size_t sp = req.find(' '), sp2 = req.find(' ', sp + 1);
                const std::string path = req.substr(sp + 1, sp2 - sp - 1);
                const size_t pw = req.find("X-VIMP-Password: ");
                lastPassword = pw == std::string::npos ? "" : req.substr(pw + 17, req.find("\r\n", pw) - pw - 17);
                if (path.rfind("/vimp/stream/", 0) == 0) ++blobAsks;
                const auto a2 = answer(path);
                const std::string head = "HTTP/1.0 " + std::to_string(a2.first) + " X\r\nContent-Length: " + std::to_string(a2.second.size()) + "\r\n\r\n";
                send(c, head.data(), head.size(), MSG_NOSIGNAL);
                send(c, a2.second.data(), a2.second.size(), MSG_NOSIGNAL);
                close(c);
            }
        });
    }
    ~Fake() {
        stop = true;
        worker.join();
        close(listener);
    }
};

static std::string listOf(const std::vector<std::pair<std::string, std::string>>& files, const std::string& rev) {
    std::string j = "{\"revision\":\"" + rev + "\",\"files\":[";
    for (size_t i = 0; i < files.size(); ++i) {
        j += std::string(i ? "," : "") + "{\"resource\":\"r\",\"path\":\"" + files[i].first + "\",\"sha256\":\"" +
             filecache::hex(filecache::sha256(files[i].second)) + "\",\"size\":" + std::to_string(files[i].second.size()) + "}";
    }
    return j + "]}";
}

static fs::path tmp(const char* n) {
    const fs::path p = fs::temp_directory_path() / (std::string("vimp-sf-") + n + "-" + std::to_string(getpid()));
    fs::remove_all(p);
    return p;
}

int main() {
    const std::string rev(64, 'a');
    const std::string zdr = std::string(5000, 'z') + "bench", ztyp = "typ";
    const auto files = std::vector<std::pair<std::string, std::string>>{{"props/Bench.zdr", zdr}, {"props/bench.ztyp", ztyp}};
    auto serve = [&](const std::string& list) {
        return [=](const std::string& path) -> std::pair<int, std::string> {
            if (path == "/vimp/stream.json") return {200, list};
            for (const auto& f : files)
                if (path == "/vimp/stream/" + filecache::hex(filecache::sha256(f.second))) return {200, f.second};
            return {404, ""};
        };
    };
    {
        Fake s;
        s.answer = serve(listOf(files, rev));
        const fs::path base = tmp("a");
        const std::string line = sf::fetch("127.0.0.1", s.port, "127.0.0.1:7788", "pw", base);
        check(line.rfind("ready\t", 0) == 0 && line.find(rev) != std::string::npos, "a list and its files: ready, with the revision");
        const fs::path dir = line.substr(6, line.find('\t', 6) - 6);
        std::string got;
        check(sf::readAll(dir / "bench.zdr", &got) && got == zdr, "a file is laid out flat under its lower case name");
        check(sf::readAll(dir / ".revision", &got) && got == rev, ".revision is there");
        check(s.lastPassword == "pw", "the password goes in X-VIMP-Password");
        const int asked = s.blobAsks;
        check(sf::fetch("127.0.0.1", s.port, "127.0.0.1:7788", "pw", base) == line && s.blobAsks == asked, "the second time nothing is downloaded");
        fs::remove_all(dir);
        check(sf::fetch("127.0.0.1", s.port, "127.0.0.1:7788", "pw", base) == line && s.blobAsks == asked, "a lost folder is laid out again from the blobs");
    }
    {
        Fake s;
        s.answer = [&](const std::string& p) -> std::pair<int, std::string> {
            if (p == "/vimp/stream.json") return {200, listOf(files, rev)};
            return {200, "evil"};
        };
        const std::string line = sf::fetch("127.0.0.1", s.port, "x", "", tmp("b"));
        check(line.rfind("error\t", 0) == 0 && line.find("other bytes") != std::string::npos, "wrong bytes stop it (the hash is checked)");
        check(s.blobAsks == 4, "and it tries 4 times");
    }
    {
        Fake s;
        s.answer = [](const std::string&) -> std::pair<int, std::string> { return {404, ""}; };
        check(sf::fetch("127.0.0.1", s.port, "x", "", tmp("c")) == "none", "404: the server streams nothing");
        s.answer = [](const std::string&) -> std::pair<int, std::string> { return {401, ""}; };
        check(sf::fetch("127.0.0.1", s.port, "x", "", tmp("c")).find("password") != std::string::npos, "401: the password is not right");
        s.answer = [&](const std::string&) -> std::pair<int, std::string> { return {200, listOf({{"../evil.zdr", "x"}}, rev)}; };
        check(sf::fetch("127.0.0.1", s.port, "x", "", tmp("c")).find("does not take") != std::string::npos, "a path with .. is refused");
        s.answer = [&](const std::string&) -> std::pair<int, std::string> { return {200, listOf({{"a/x.zdr", "1"}, {"b/X.zdr", "2"}}, rev)}; };
        check(sf::fetch("127.0.0.1", s.port, "x", "", tmp("c")).find("two files named") != std::string::npos, "two files with one name are refused");
        s.answer = [&](const std::string&) -> std::pair<int, std::string> { return {200, "not json"}; };
        check(sf::fetch("127.0.0.1", s.port, "x", "", tmp("c")).find("not readable") != std::string::npos, "a list that is not JSON is refused");
    }
    check(sf::pathAllowed("props/plaza_bench-01.ZTYP") && sf::pathAllowed("anim@heists.zcd") && !sf::pathAllowed("nul.zdr") &&
              !sf::pathAllowed("aux/bench.zdr") && !sf::pathAllowed("bench.exe") && !sf::pathAllowed("a//b.zdr") && !sf::pathAllowed("a/.zdr"),
          "the path rules match proto/src/streamfile.rs");
    check(sf::serverKey(" 127.0.0.1:7788 ") == sf::serverKey("127.0.0.1:7788") && sf::serverKey("A") == sf::serverKey("a"), "the server key ignores case and spaces");
    check(sf::fetch("127.0.0.1", "1", "x", "", tmp("d")).find("did not answer") != std::string::npos, "no server: it says so");
    std::printf("%s\n", g_failed ? "FAILED" : "all ok");
    return g_failed ? 1 : 0;
}
