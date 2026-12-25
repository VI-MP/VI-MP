// Linux core slice: UDP handshake with a VI:MP server (protocol 2), no game.
#pragma once

#include <cstdint>
#include <string>

namespace vimp_linux {

struct HandshakeConfig {
    std::string host = "127.0.0.1";
    uint16_t port = 7788;
    std::string name = "linux-core";
    std::string password;
    std::string install_key;
    std::string server_key;
    // Empty: the version from cli/Cargo.toml, as the Windows client sends it.
    std::string client_version;
    // 0: a fresh nonzero session number for this run.
    uint64_t session = 0;
    uint64_t timeout_ms = 5000;
    uint64_t hello_interval_ms = 1000;
    uint64_t ping_interval_ms = 250;
    uint64_t ping_interval_after_ms = 1000;
};

enum class HandshakeStatus { Welcomed, Refused, Timeout, Error };

struct HandshakeResult {
    HandshakeStatus status = HandshakeStatus::Error;
    std::string error;
    uint16_t id = 0;
    uint16_t tick_hz = 0;
    uint64_t session = 0;
    bool session_echoed = false;
    uint64_t welcome_server_ms = 0;
    int64_t clock_offset_ms = 0;
    int rtt_ms = -1;
    std::string refuse_reason;
    std::string refuse_text;
    std::string connecting;
    uint64_t hellos = 0;
    uint64_t pings = 0;
    uint64_t pongs = 0;
    uint64_t bytes_sent = 0;
    uint64_t bytes_received = 0;
    uint64_t datagrams_received = 0;
};

class HandshakeClient {
public:
    explicit HandshakeClient(HandshakeConfig config);

    // Sends HELLO (again every hello_interval_ms), waits for WELCOME, then PING/PONG. Returns
    // Welcomed only after both WELCOME and one answered PING. Sends BYE before closing.
    HandshakeResult run();

private:
    HandshakeConfig config_;
    uint64_t session_;
};

}  // namespace vimp_linux
