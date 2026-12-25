#include "handshake.hpp"

#include "udp_socket.hpp"
#include "wire_include.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

#ifndef VIMP_VERSION_STR
#define VIMP_VERSION_STR "0.3.4"
#endif

namespace vimp_linux {
namespace {

using Clock = std::chrono::steady_clock;

uint64_t nowMs() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count());
}

uint64_t newSession() {
    std::random_device rd;
    uint64_t v = (static_cast<uint64_t>(rd()) << 32) ^ static_cast<uint64_t>(rd());
    v ^= nowMs() * 0x9E3779B97F4A7C15ull;
    v ^= static_cast<uint64_t>(::getpid());
    return v ? v : 1;
}

void putBytes(wire::Writer& w, const std::string& s, size_t limit) {
    const size_t n = std::min(s.size(), limit);
    w.put<uint8_t>(static_cast<uint8_t>(n));
    for (size_t i = 0; i < n; ++i) w.put<uint8_t>(static_cast<uint8_t>(s[i]));
}

}  // namespace

HandshakeClient::HandshakeClient(HandshakeConfig config)
    : config_(std::move(config)), session_(0) {
    if (config_.client_version.empty()) config_.client_version = VIMP_VERSION_STR;
    if (config_.hello_interval_ms == 0) config_.hello_interval_ms = 1;
    if (config_.ping_interval_ms == 0) config_.ping_interval_ms = 1;
    if (config_.ping_interval_after_ms == 0) config_.ping_interval_after_ms = 1;
    if (config_.timeout_ms == 0) config_.timeout_ms = 1;
    session_ = config_.session ? config_.session : newSession();
}

HandshakeResult HandshakeClient::run() {
    HandshakeResult result;
    result.session = session_;

    UdpSocket socket;
    std::string socket_error;
    if (!socket.open(config_.host, config_.port, socket_error)) {
        result.status = HandshakeStatus::Error;
        result.error = socket_error;
        return result;
    }

    wire::ClockSync clock;
    uint64_t last_hello = 0;
    uint64_t last_ping = 0;
    bool welcomed = false;
    bool refused = false;
    std::vector<uint64_t> pending_pings;

    const auto set_error = [&](const std::string& why) {
        result.status = HandshakeStatus::Error;
        result.error = why;
    };

    const auto send_writer = [&](const wire::Writer& w) -> bool {
        std::string error;
        if (!socket.send(w.b.data(), w.b.size(), error)) {
            set_error(error);
            return false;
        }
        result.bytes_sent += w.b.size();
        return true;
    };

    const auto send_hello = [&]() -> bool {
        wire::Writer w(wire::HELLO);
        w.put<uint16_t>(wire::kVersion);
        w.str(config_.name);
        putBytes(w, config_.install_key, 64);
        putBytes(w, config_.password, 64);
        w.put<uint64_t>(session_);
        putBytes(w, config_.client_version, 32);
        if (!config_.server_key.empty()) putBytes(w, config_.server_key, 64);
        if (!send_writer(w)) return false;
        ++result.hellos;
        last_hello = nowMs();
        return true;
    };

    const auto send_ping = [&](uint64_t now) -> bool {
        wire::Writer w(wire::PING);
        w.put<uint64_t>(now);
        if (!send_writer(w)) return false;
        ++result.pings;
        pending_pings.push_back(now);
        last_ping = now;
        return true;
    };

    const auto handle_datagram = [&](const uint8_t* buf, size_t n, uint64_t now) {
        ++result.datagrams_received;
        result.bytes_received += n;
        if (n < 3 || buf[0] != 'V' || buf[1] != 'M') return;
        const uint8_t type = buf[2];
        const uint8_t* body = buf + 3;
        const size_t body_size = n - 3;
        if (type == wire::WELCOME) {
            wire::Reader r{body, body_size};
            const uint16_t id = r.get<uint16_t>();
            const uint16_t tick_hz = r.get<uint16_t>();
            const uint64_t server_ms = r.get<uint64_t>();
            bool has_session = false;
            uint64_t got_session = 0;
            if (r.ok && r.n >= 8) {
                got_session = r.get<uint64_t>();
                has_session = true;
            }
            if (!r.ok) return;
            // A WELCOME repeating another start's session is not ours.
            if (has_session && got_session != session_) return;
            if (!welcomed) {
                welcomed = true;
                result.id = id;
                result.tick_hz = tick_hz;
                result.welcome_server_ms = server_ms;
                result.session_echoed = has_session && got_session == session_;
                if (!clock.have) {
                    clock.offset = static_cast<int64_t>(server_ms) - static_cast<int64_t>(now);
                    clock.have = true;
                }
            }
            return;
        }
        if (type == wire::REFUSE) {
            wire::Reader r{body, body_size};
            const std::string reason = r.str();
            if (!r.ok) return;  // short reason is mandatory; a malformed REFUSE is ignored
            std::string full;
            if (r.n >= 2) {
                const uint16_t len = r.get<uint16_t>();
                if (r.ok) {
                    const size_t take = std::min<size_t>({len, r.n, 512});
                    full.assign(reinterpret_cast<const char*>(r.p), take);
                }
            }
            result.refuse_reason = reason;
            result.refuse_text = full;
            refused = true;
            return;
        }
        if (type == wire::CONNECTING) {
            wire::Reader r{body, body_size};
            const uint64_t session = r.get<uint64_t>();
            const uint16_t len = r.get<uint16_t>();
            if (!r.ok) return;
            if (session != session_) return;
            if (!welcomed) {
                const size_t take = std::min<size_t>({len, r.n, 512});
                result.connecting.assign(reinterpret_cast<const char*>(r.p), take);
            }
            return;
        }
        if (type == wire::PONG) {
            wire::Reader r{body, body_size};
            const uint64_t t = r.get<uint64_t>();
            const uint64_t server_ms = r.get<uint64_t>();
            if (!r.ok) return;
            const auto it = std::find(pending_pings.begin(), pending_pings.end(), t);
            if (it == pending_pings.end()) return;
            pending_pings.erase(it);
            clock.onPong(t, server_ms, now);
            ++result.pongs;
            result.clock_offset_ms = clock.offset;
            result.rtt_ms = clock.rttMs;
            return;
        }
        // Other message types are not part of the Stage 1 handshake proof.
    };

    uint64_t now = nowMs();
    const uint64_t deadline = now + config_.timeout_ms;
    if (!send_hello()) {
        socket.close();
        return result;
    }

    for (;;) {
        now = nowMs();
        if (refused) {
            result.status = HandshakeStatus::Refused;
            break;
        }
        if (welcomed && result.pongs > 0) {
            result.status = HandshakeStatus::Welcomed;
            break;
        }
        if (now >= deadline) {
            result.status = HandshakeStatus::Timeout;
            result.error = welcomed
                               ? "timed out waiting for PONG (hellos=" + std::to_string(result.hellos) +
                                     " pings=" + std::to_string(result.pings) + ")"
                               : "timed out waiting for WELCOME (hellos=" + std::to_string(result.hellos) +
                                     (result.connecting.empty() ? "" : " connecting=\"" + result.connecting + "\"") + ")";
            break;
        }
        if (!welcomed && now - last_hello >= config_.hello_interval_ms) {
            if (!send_hello()) break;
        }
        if (welcomed) {
            const uint64_t every = result.pings < 4 ? config_.ping_interval_ms : config_.ping_interval_after_ms;
            if (last_ping == 0 || now - last_ping >= every) {
                if (!send_ping(now)) break;
            }
        }
        uint64_t wake = deadline;
        if (!welcomed) wake = std::min(wake, last_hello + config_.hello_interval_ms);
        if (welcomed) {
            const uint64_t every = result.pings < 4 ? config_.ping_interval_ms : config_.ping_interval_after_ms;
            wake = std::min(wake, (last_ping ? last_ping : now) + every);
        }
        now = nowMs();
        const uint64_t wait = wake > now ? wake - now : 0;
        const int wait_ms = static_cast<int>(std::min<uint64_t>(wait, 60000));
        uint8_t buf[2048];
        std::string recv_error;
        const ssize_t got = socket.recvDatagram(buf, sizeof buf, wait_ms, recv_error);
        if (got < 0) {
            set_error(recv_error);
            break;
        }
        if (got > 0) handle_datagram(buf, static_cast<size_t>(got), nowMs());
    }

    if (result.status == HandshakeStatus::Welcomed) {
        wire::Writer bye(wire::BYE);
        std::string ignored;
        if (socket.send(bye.b.data(), bye.b.size(), ignored)) result.bytes_sent += bye.b.size();
    }
    socket.close();
    return result;
}

}  // namespace vimp_linux
