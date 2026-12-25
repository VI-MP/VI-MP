// vimp-linux-probe: Stage 2 headless proof. Two Linux protocol clients connect to one real
// vimp-server, exchange REL/ACK items, snaps, nodes, events and shared-clock PING/PONG, and verify
// what each knows before one leaves and the other is told GONE. No game process is involved.
#include "session.hpp"

#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;

uint64_t nowMs() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count());
}

void usage(const char* argv0) {
    std::fprintf(stderr,
                 "usage: %s [host[:port]] [options]\n"
                 "  --net                  negotiate NET_BATCH | NET_QUANT | NET_DELTA | NET_TOKEN\n"
                 "  --timeout-ms N         probe timeout (default 8000)\n"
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

std::vector<uint8_t> appearance(uint64_t model) {
    std::vector<uint8_t> data(16, 0);
    std::memcpy(data.data(), &model, sizeof model);
    return data;
}

uint64_t model_of(const std::vector<uint8_t>& data) {
    if (data.size() < 8) return 0;
    uint64_t model = 0;
    std::memcpy(&model, data.data(), sizeof model);
    return model;
}

const vimp_linux::RemoteEntity* entity_of(const vimp_linux::Session& session, uint16_t net) {
    const auto& entities = session.entities();
    const auto it = entities.find(net);
    return it == entities.end() ? nullptr : &it->second;
}

std::string node_text(const vimp_linux::RemoteEntity& entity, uint8_t node) {
    const vimp_linux::NodeState* state = entity.node(node);
    if (state == nullptr) return {};
    return std::string(state->data.begin(), state->data.end());
}

}  // namespace

int main(int argc, char** argv) {
    vimp_linux::SessionConfig base;
    std::string address = "127.0.0.1:7788";
    bool have_address = false;
    bool net_mode = false;
    uint64_t timeout_ms = 8000;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--help" || arg == "-h") {
            usage(argv[0]);
            return 0;
        } else if (arg == "--net") {
            net_mode = true;
        } else if (arg == "--timeout-ms") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "--timeout-ms needs N\n");
                return 2;
            }
            if (!parse_u64(argv[++i], timeout_ms) || timeout_ms == 0) {
                std::fprintf(stderr, "--timeout-ms needs a positive integer\n");
                return 2;
            }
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

    if (!parse_address(address, base.host, base.port)) {
        std::fprintf(stderr, "bad address: %s\n", address.c_str());
        return 2;
    }

    const uint8_t net_want = wire::NET_BATCH | wire::NET_QUANT | wire::NET_DELTA | wire::NET_TOKEN;
    const uint8_t net_supported = wire::NET_BATCH | wire::NET_QUANT | wire::NET_TOKEN;
    vimp_linux::SessionConfig cfg_a = base;
    vimp_linux::SessionConfig cfg_b = base;
    cfg_a.name = "LinuxProbeA";
    cfg_b.name = "LinuxProbeB";
    if (net_mode) {
        cfg_a.net_want = net_want;
        cfg_b.net_want = net_want;
    }

    constexpr uint64_t kModelAOld = 0x1111111111111111ull;
    constexpr uint64_t kModelANew = 0x0123456789ABCDEFull;
    constexpr uint64_t kModelB = 0x2222222222222222ull;
    constexpr uint64_t kModelCar = 0x3333333333333333ull;
    constexpr uint8_t kNodeIdentity = wire::NODE_IDENTITY;
    constexpr uint8_t kNodeAppearance = wire::NODE_APPEARANCE;

    vimp_linux::Session a(cfg_a);
    vimp_linux::Session b(cfg_b);
    std::string error;
    if (!a.open(error)) {
        std::fprintf(stderr, "A open: %s\n", error.c_str());
        return 1;
    }
    if (!b.open(error)) {
        std::fprintf(stderr, "B open: %s\n", error.c_str());
        return 1;
    }

    const uint64_t start = nowMs();
    const uint64_t deadline = start + timeout_ms;
    bool a_setup = false, b_setup = false, a_v2_sent = false, a_stale_sent = false;
    bool car_node_sent = false, b_left = false, done = false;
    uint64_t a_setup_at = 0, a_v2_at = 0, a_stale_at = 0, last_move = 0, last_jump = 0, b_left_at = 0;
    int jumps_sent = 0;
    std::vector<uint32_t> jump_times;
    std::vector<std::string> failures;
    int last_lag_a = 0, last_lag_b = 0;

    auto evaluate = [&](uint64_t now, std::vector<std::string>& fails) -> bool {
        fails.clear();
        const auto fail = [&](const std::string& what) { fails.push_back(what); };
        if (!a.welcomed()) fail("A not welcomed");
        if (!b.welcomed()) fail("B not welcomed");
        if (!a.sessionEchoed()) fail("A session not echoed");
        if (!b.sessionEchoed()) fail("B session not echoed");
        if (!a_stale_sent || now < a_stale_at + 60) fail("waiting for stale appearance node");
        if (!a.clock().have || a.stats().pongs == 0) fail("A clock not synced");
        if (!b.clock().have || b.stats().pongs == 0) fail("B clock not synced");
        if (a.clock().rttMs < 0 || a.clock().rttMs > 500) fail("A rtt out of range");
        if (b.clock().rttMs < 0 || b.clock().rttMs > 500) fail("B rtt out of range");
        const long long clock_delta = static_cast<long long>(a.clock().offset) - static_cast<long long>(b.clock().offset);
        if (clock_delta < -50 || clock_delta > 50) fail("client clock offsets disagree");
        if (a.stats().malformed != 0 || b.stats().malformed != 0) fail("malformed datagram seen");
        if (a.stats().send_errors != 0 || a.stats().receive_errors != 0 || b.stats().send_errors != 0 ||
            b.stats().receive_errors != 0)
            fail("socket error seen");
        if (net_mode) {
            if (a.netCaps() != net_supported || b.netCaps() != net_supported) fail("NET caps not negotiated");
            if (a.sessionToken() == 0 || b.sessionToken() == 0) fail("session token missing");
            if (a.stats().snapshots_quant == 0 || b.stats().snapshots_quant == 0) fail("quantized snapshot missing");
            if (a.stats().token_datagrams == 0 || b.stats().token_datagrams == 0) fail("token datagram missing");
            if (a.stats().token_rejected != 0 || b.stats().token_rejected != 0) fail("token datagram rejected");
            if (a.stats().rel_batches_received == 0 || b.stats().rel_batches_received == 0)
                fail("REL_BATCH missing");
            if (a.stats().acks_piggybacked + b.stats().acks_piggybacked == 0)
                fail("piggybacked ACK missing");
        } else {
            if (a.netCaps() != 0 || b.netCaps() != 0 || a.sessionToken() != 0 || b.sessionToken() != 0)
                fail("unexpected NET negotiation");
            if (a.stats().snapshots_plain == 0 || b.stats().snapshots_plain == 0) fail("plain snapshot missing");
            if (a.stats().snapshots_quant != 0 || b.stats().snapshots_quant != 0) fail("unexpected quant snapshot");
            if (a.stats().rel_batches_received != 0 || b.stats().rel_batches_received != 0)
                fail("unexpected REL_BATCH");
            if (a.stats().acks_piggybacked != 0 || b.stats().acks_piggybacked != 0)
                fail("unexpected piggybacked ACK");
        }
        if (a.stats().rel_items_received == 0 || b.stats().rel_items_received == 0) fail("REL item missing");
        if (a.stats().acks_sent + a.stats().acks_piggybacked == 0 ||
            b.stats().acks_sent + b.stats().acks_piggybacked == 0)
            fail("ACK not sent");
        if (a.stats().acks_received == 0 || b.stats().acks_received == 0) fail("ACK not received");
        if (a.stats().snapshot_entries == 0 || b.stats().snapshot_entries == 0) fail("snapshot pose missing");
        if (a.txPending() != 0 || b.txPending() != 0) fail("reliable item still pending");

        const auto* b_on_a = entity_of(a, b.id());
        if (b_on_a == nullptr) {
            fail("A has no entity for B");
        } else {
            if (b_on_a->owner != b.id() || b_on_a->kind != wire::ENTITY_PLAYER) fail("A has wrong B entity fields");
            if (node_text(*b_on_a, kNodeIdentity) != "LinuxProbeB") fail("A has wrong B identity");
            const auto* app = b_on_a->node(kNodeAppearance);
            if (app == nullptr || model_of(app->data) != kModelB) fail("A has wrong B appearance");
            if (b_on_a->poses.empty()) {
                fail("A has no B pose");
            } else {
                last_lag_a = wire::tdiff(static_cast<uint32_t>(a.clock().serverNow(now)), b_on_a->poses.back().first);
                if (last_lag_a < -100 || last_lag_a > 500) fail("A pose outside shared clock window");
            }
        }

        const auto* a_on_b = entity_of(b, a.id());
        if (a_on_b == nullptr) {
            fail("B has no entity for A");
        } else {
            if (a_on_b->owner != a.id() || a_on_b->kind != wire::ENTITY_PLAYER) fail("B has wrong A entity fields");
            if (node_text(*a_on_b, kNodeIdentity) != "LinuxProbeA") fail("B has wrong A identity");
            const auto* app = a_on_b->node(kNodeAppearance);
            if (app == nullptr || app->version != 2 || model_of(app->data) != kModelANew)
                fail("B has wrong A appearance version/model");
            if (a_on_b->poses.empty()) {
                fail("B has no A pose");
            } else {
                last_lag_b = wire::tdiff(static_cast<uint32_t>(b.clock().serverNow(now)), a_on_b->poses.back().first);
                if (last_lag_b < -100 || last_lag_b > 500) fail("B pose outside shared clock window");
            }
        }

        const auto car_it = a.mine().find(1);
        if (car_it == a.mine().end() || car_it->second == 0) {
            fail("A did not get its claimed car");
        } else {
            const auto* car = entity_of(b, car_it->second);
            if (car == nullptr) {
                fail("B has no entity for A's car");
            } else {
                if (car->owner != a.id() || car->kind != wire::ENTITY_VEHICLE) fail("B has wrong car entity fields");
                const auto* app = car->node(kNodeAppearance);
                if (app == nullptr || model_of(app->data) != kModelCar) fail("B has wrong car appearance");
                if (car->poses.empty()) fail("B has no car pose");
            }
        }

        std::vector<const vimp_linux::EntityEvent*> jumps;
        for (const auto& ev : b.events()) {
            if (ev.net == a.id() && ev.event == wire::EVENT_JUMP) jumps.push_back(&ev);
        }
        if (jumps.size() != 3) {
            fail("B did not get 3 jumps");
        } else {
            for (size_t i = 0; i < jumps.size(); ++i) {
                const auto& ev = *jumps[i];
                if (ev.data.size() != 1 || ev.data[0] != static_cast<uint8_t>(i + 1)) fail("B jump out of order");
                if (i >= jump_times.size() || ev.t != jump_times[i]) fail("B jump time changed");
            }
        }
        return fails.empty();
    };

    while (nowMs() < deadline) {
        const uint64_t now = nowMs();
        a.pump(now);
        if (!b_left) b.pump(now);
        if (a.refused() || b.refused()) {
            const vimp_linux::Session& who = a.refused() ? a : b;
            std::fprintf(stderr, "refused: %s\n", who.refuseReason().c_str());
            if (!who.refuseText().empty()) std::fprintf(stderr, "refused detail: %s\n", who.refuseText().c_str());
            return 2;
        }

        if (a.welcomed() && !a_setup) {
            a.sendNode(a.id(), kNodeAppearance, 1, appearance(kModelAOld));
            wire::Item claim;
            claim.kind = wire::ITEM_CLAIM;
            claim.local = 1;
            claim.entityKind = wire::ENTITY_VEHICLE;
            a.sendItem(claim);
            a_setup = true;
            a_setup_at = now;
        }
        if (b.welcomed() && !b_setup) {
            b.sendNode(b.id(), kNodeAppearance, 1, appearance(kModelB));
            b_setup = true;
        }
        if (a_setup && !a_v2_sent && now - a_setup_at >= 80) {
            a.sendNode(a.id(), kNodeAppearance, 2, appearance(kModelANew));
            a_v2_sent = true;
            a_v2_at = now;
        }
        if (a_v2_sent && !a_stale_sent && now - a_v2_at >= 100) {
            a.sendNode(a.id(), kNodeAppearance, 1, appearance(kModelAOld));
            a_stale_sent = true;
            a_stale_at = now;
        }

        const bool both_ready = a.welcomed() && b.welcomed() && a.clock().have && b.clock().have && a_setup && b_setup;
        if (both_ready && (last_move == 0 || now - last_move >= 50)) {
            const float t = static_cast<float>(now - start) / 1000.0f;
            wire::Pose pa;
            pa.pos[0] = -100.0f + t;
            pa.pos[1] = 50.0f + t * 0.5f;
            pa.pos[2] = 1.0f;
            pa.heading = 90.0f;
            pa.vel[0] = 1.0f;
            pa.vel[1] = 0.5f;
            pa.flags = 1;
            a.sendMove(a.id(), pa, now);

            wire::Pose pb;
            pb.pos[0] = -96.0f + t;
            pb.pos[1] = 50.0f + t * 0.5f;
            pb.pos[2] = 1.0f;
            pb.heading = 270.0f;
            pb.flags = 0;
            b.sendMove(b.id(), pb, now);

            const auto car_it = a.mine().find(1);
            if (car_it != a.mine().end()) {
                wire::Pose pc = pa;
                pc.pos[0] += 2.0f;
                pc.pos[2] = 1.2f;
                pc.rot[0] = 2.5f;
                pc.rot[1] = -1.25f;
                a.sendMove(car_it->second, pc, now);
                if (!car_node_sent) {
                    a.sendNode(car_it->second, kNodeAppearance, 1, appearance(kModelCar));
                    car_node_sent = true;
                }
            }
            last_move = now;
        }

        const auto* b_on_a = entity_of(a, b.id());
        const auto* a_on_b = entity_of(b, a.id());
        const bool mutual = b_on_a != nullptr && a_on_b != nullptr && !b_on_a->poses.empty() && !a_on_b->poses.empty();
        if (!b_left && mutual && jumps_sent < 3 && (last_jump == 0 || now - last_jump >= 140)) {
            wire::Item event;
            event.kind = wire::ITEM_EVENT;
            event.net = a.id();
            event.t = static_cast<uint32_t>(a.serverNow(now));
            event.event = wire::EVENT_JUMP;
            event.data = {static_cast<uint8_t>(jumps_sent + 1)};
            a.sendItem(event);
            jump_times.push_back(event.t);
            ++jumps_sent;
            last_jump = now;
        }

        if (!b_left) {
            if (evaluate(now, failures)) {
                const uint64_t leave_at = nowMs();
                b.sendBye(leave_at);
                b.close();
                b_left = true;
                b_left_at = leave_at;
            }
        } else {
            if (a.gone().count(b.id()) != 0 && a.entities().count(b.id()) == 0) {
                done = true;
                break;
            }
            if (now - b_left_at > 2000) {
                failures.push_back("A was not told B left (GONE)");
                break;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }

    if (!done) {
        if (failures.empty()) failures.push_back("timeout");
        std::fprintf(stderr, "probe FAILED (%s):\n", net_mode ? "net" : "plain");
        for (const auto& why : failures) std::fprintf(stderr, "  - %s\n", why.c_str());
        std::fprintf(stderr,
                     "  ids=%u,%u welcomed=%d/%d refused=%d/%d pongs=%llu/%llu pending=%zu/%zu "
                     "rel_rx=%llu/%llu snap_plain=%llu/%llu snap_quant=%llu/%llu malformed=%llu/%llu\n",
                     static_cast<unsigned>(a.id()), static_cast<unsigned>(b.id()), a.welcomed() ? 1 : 0,
                     b.welcomed() ? 1 : 0, a.refused() ? 1 : 0, b.refused() ? 1 : 0,
                     static_cast<unsigned long long>(a.stats().pongs),
                     static_cast<unsigned long long>(b.stats().pongs), a.txPending(), b.txPending(),
                     static_cast<unsigned long long>(a.stats().rel_items_received),
                     static_cast<unsigned long long>(b.stats().rel_items_received),
                     static_cast<unsigned long long>(a.stats().snapshots_plain),
                     static_cast<unsigned long long>(b.stats().snapshots_plain),
                     static_cast<unsigned long long>(a.stats().snapshots_quant),
                     static_cast<unsigned long long>(b.stats().snapshots_quant),
                     static_cast<unsigned long long>(a.stats().malformed),
                     static_cast<unsigned long long>(b.stats().malformed));
        return 1;
    }

    const uint64_t now = nowMs();
    a.sendBye(now);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));

    const auto& as = a.stats();
    const auto& bs = b.stats();
    const bool gone_ok = a.gone().count(b.id()) != 0 && a.entities().count(b.id()) == 0;
    std::printf(
        "probe OK: mode=%s net_want=%u net_caps=%u token_set=%u ids=%u,%u gone=%d\n",
        net_mode ? "net" : "plain", net_mode ? static_cast<unsigned>(net_want) : 0u,
        static_cast<unsigned>(a.netCaps()), a.sessionToken() != 0 ? 1u : 0u, static_cast<unsigned>(a.id()),
        static_cast<unsigned>(b.id()), gone_ok ? 1 : 0);
    std::printf("clock: a_rtt_ms=%d a_offset_ms=%lld b_rtt_ms=%d b_offset_ms=%lld pose_lag_a_ms=%d pose_lag_b_ms=%d\n",
                a.clock().rttMs, static_cast<long long>(a.clock().offset), b.clock().rttMs,
                static_cast<long long>(b.clock().offset), last_lag_a, last_lag_b);
    std::printf(
        "traffic: a(hellos=%llu pongs=%llu rel_rx=%llu rel_batches_rx=%llu plain=%llu quant=%llu entries=%llu "
        "acks_tx=%llu acks_piggy=%llu acks_rx=%llu tokens=%llu) "
        "b(hellos=%llu pongs=%llu rel_rx=%llu rel_batches_rx=%llu plain=%llu quant=%llu entries=%llu "
        "acks_tx=%llu acks_piggy=%llu acks_rx=%llu tokens=%llu)\n",
        static_cast<unsigned long long>(as.hellos), static_cast<unsigned long long>(as.pongs),
        static_cast<unsigned long long>(as.rel_items_received), static_cast<unsigned long long>(as.rel_batches_received),
        static_cast<unsigned long long>(as.snapshots_plain), static_cast<unsigned long long>(as.snapshots_quant),
        static_cast<unsigned long long>(as.snapshot_entries), static_cast<unsigned long long>(as.acks_sent),
        static_cast<unsigned long long>(as.acks_piggybacked), static_cast<unsigned long long>(as.acks_received),
        static_cast<unsigned long long>(as.token_datagrams), static_cast<unsigned long long>(bs.hellos),
        static_cast<unsigned long long>(bs.pongs), static_cast<unsigned long long>(bs.rel_items_received),
        static_cast<unsigned long long>(bs.rel_batches_received), static_cast<unsigned long long>(bs.snapshots_plain),
        static_cast<unsigned long long>(bs.snapshots_quant), static_cast<unsigned long long>(bs.snapshot_entries),
        static_cast<unsigned long long>(bs.acks_sent), static_cast<unsigned long long>(bs.acks_piggybacked),
        static_cast<unsigned long long>(bs.acks_received), static_cast<unsigned long long>(bs.token_datagrams));
    return 0;
}
