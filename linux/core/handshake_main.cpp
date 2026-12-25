// vimp-linux-handshake: Stage 1 proof. A headless Linux client sends the VI:MP protocol 2
// HELLO to a local server, receives WELCOME, and confirms the shared clock with PING/PONG.
#include "handshake.hpp"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>

namespace {

void usage(const char* argv0) {
    std::fprintf(stderr,
                 "usage: %s [host[:port]] [options]\n"
                 "  --name NAME            player name (default linux-core)\n"
                 "  --password PASS        server password\n"
                 "  --install-key KEY      install key (64 hex chars in the game)\n"
                 "  --server-key KEY       per-server key\n"
                 "  --session N            nonzero session number (default random)\n"
                 "  --client-version VER   version sent in HELLO (default from cli/Cargo.toml)\n"
                 "  --timeout-ms N         whole handshake timeout (default 5000)\n"
                 "  --hello-ms N           HELLO repeat interval (default 1000)\n"
                 "  --ping-ms N            fast PING interval (default 250)\n"
                 "  --help\n",
                 argv0);
}

bool parse_u64(const std::string& text, uint64_t& out) {
    if (text.empty() || text[0] == '-') return false;
    errno = 0;
    char* end = nullptr;
    const unsigned long long v = std::strtoull(text.c_str(), &end, 0);
    if (errno != 0 || end == text.c_str() || *end != '\0') return false;
    out = static_cast<uint64_t>(v);
    return true;
}

bool parse_address(const std::string& text, std::string& host, uint16_t& port) {
    host.clear();
    port = 7788;
    if (text.empty()) return false;
    if (text.front() == '[') {
        const size_t close = text.find(']');
        if (close == std::string::npos) return false;
        host = text.substr(1, close - 1);
        if (close + 1 < text.size()) {
            if (text[close + 1] != ':') return false;
            uint64_t p = 0;
            if (!parse_u64(text.substr(close + 2), p) || p == 0 || p > 65535) return false;
            port = static_cast<uint16_t>(p);
        }
        return !host.empty();
    }
    const size_t colon = text.rfind(':');
    if (colon != std::string::npos && text.find(':') == colon) {
        host = text.substr(0, colon);
        uint64_t p = 0;
        if (!parse_u64(text.substr(colon + 1), p) || p == 0 || p > 65535) return false;
        port = static_cast<uint16_t>(p);
    } else {
        host = text;  // host only, or a bare IPv6 literal (default port)
    }
    return !host.empty();
}

}  // namespace

int main(int argc, char** argv) {
    vimp_linux::HandshakeConfig cfg;
    std::string address = "127.0.0.1:7788";
    bool have_address = false;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        const auto need = [&](const char* what) -> const char* {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "%s needs %s\n", arg.c_str(), what);
                std::exit(2);
            }
            return argv[++i];
        };
        if (arg == "--help" || arg == "-h") {
            usage(argv[0]);
            return 0;
        } else if (arg == "--name") {
            cfg.name = need("NAME");
        } else if (arg == "--password") {
            cfg.password = need("PASS");
        } else if (arg == "--install-key") {
            cfg.install_key = need("KEY");
        } else if (arg == "--server-key") {
            cfg.server_key = need("KEY");
        } else if (arg == "--client-version") {
            cfg.client_version = need("VER");
        } else if (arg == "--session") {
            uint64_t v = 0;
            if (!parse_u64(need("N"), v) || v == 0) {
                std::fprintf(stderr, "--session needs a nonzero integer\n");
                return 2;
            }
            cfg.session = v;
        } else if (arg == "--timeout-ms") {
            uint64_t v = 0;
            if (!parse_u64(need("N"), v) || v == 0 || v > std::numeric_limits<int>::max()) {
                std::fprintf(stderr, "--timeout-ms needs a positive integer\n");
                return 2;
            }
            cfg.timeout_ms = v;
        } else if (arg == "--hello-ms") {
            uint64_t v = 0;
            if (!parse_u64(need("N"), v) || v == 0) {
                std::fprintf(stderr, "--hello-ms needs a positive integer\n");
                return 2;
            }
            cfg.hello_interval_ms = v;
        } else if (arg == "--ping-ms") {
            uint64_t v = 0;
            if (!parse_u64(need("N"), v) || v == 0) {
                std::fprintf(stderr, "--ping-ms needs a positive integer\n");
                return 2;
            }
            cfg.ping_interval_ms = v;
            cfg.ping_interval_after_ms = v;
        } else if (!arg.empty() && arg[0] == '-') {
            std::fprintf(stderr, "unknown option: %s\n", arg.c_str());
            usage(argv[0]);
            return 2;
        } else if (!have_address) {
            address = arg;
            have_address = true;
        } else {
            std::fprintf(stderr, "unexpected argument: %s\n", arg.c_str());
            usage(argv[0]);
            return 2;
        }
    }

    if (!parse_address(address, cfg.host, cfg.port)) {
        std::fprintf(stderr, "bad address: %s\n", address.c_str());
        return 2;
    }

    vimp_linux::HandshakeClient client(cfg);
    const vimp_linux::HandshakeResult result = client.run();
    if (result.status == vimp_linux::HandshakeStatus::Welcomed) {
        std::printf(
            "handshake OK: id=%u tick_hz=%u session=%llu session_echo=%u server_ms=%llu rtt_ms=%d offset_ms=%lld "
            "hellos=%llu pings=%llu pongs=%llu bytes_out=%llu bytes_in=%llu datagrams_in=%llu\n",
            static_cast<unsigned>(result.id), static_cast<unsigned>(result.tick_hz),
            static_cast<unsigned long long>(result.session), result.session_echoed ? 1u : 0u,
            static_cast<unsigned long long>(result.welcome_server_ms), result.rtt_ms,
            static_cast<long long>(result.clock_offset_ms), static_cast<unsigned long long>(result.hellos),
            static_cast<unsigned long long>(result.pings), static_cast<unsigned long long>(result.pongs),
            static_cast<unsigned long long>(result.bytes_sent), static_cast<unsigned long long>(result.bytes_received),
            static_cast<unsigned long long>(result.datagrams_received));
        return 0;
    }
    if (result.status == vimp_linux::HandshakeStatus::Refused) {
        std::fprintf(stderr, "refused: %s\n", result.refuse_reason.c_str());
        if (!result.refuse_text.empty() && result.refuse_text != result.refuse_reason)
            std::fprintf(stderr, "refused detail: %s\n", result.refuse_text.c_str());
        return 2;
    }
    if (result.status == vimp_linux::HandshakeStatus::Timeout) {
        std::fprintf(stderr, "timeout: %s\n", result.error.c_str());
        return 3;
    }
    std::fprintf(stderr, "error: %s\n", result.error.c_str());
    return 1;
}
