// Focused regression tests for the headless Stage 2 Session edge cases.
#include "session.hpp"

#include <arpa/inet.h>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {

using vimp_linux::Session;
using vimp_linux::SessionConfig;

[[noreturn]] void fail(const char* what) {
    std::fprintf(stderr, "FAIL: %s\n", what);
    std::exit(1);
}

void check(bool ok, const char* what) {
    if (!ok) fail(what);
}

class FakeServer {
public:
    FakeServer() {
        fd_ = ::socket(AF_INET, SOCK_DGRAM, 0);
        check(fd_ >= 0, "server socket");
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0;
        check(::bind(fd_, reinterpret_cast<const sockaddr*>(&addr), sizeof addr) == 0, "server bind");
        socklen_t len = sizeof addr;
        check(::getsockname(fd_, reinterpret_cast<sockaddr*>(&addr), &len) == 0, "server getsockname");
        port = ntohs(addr.sin_port);
    }

    ~FakeServer() {
        if (fd_ >= 0) ::close(fd_);
    }

    FakeServer(const FakeServer&) = delete;
    FakeServer& operator=(const FakeServer&) = delete;

    bool recv(std::vector<uint8_t>& out, int timeout_ms = 1000) {
        pollfd p{fd_, POLLIN, 0};
        int rc = 0;
        do {
            rc = ::poll(&p, 1, timeout_ms);
        } while (rc < 0 && errno == EINTR);
        if (rc <= 0) return false;
        uint8_t buf[4096];
        sockaddr_storage from{};
        socklen_t from_len = sizeof from;
        ssize_t n = 0;
        do {
            n = ::recvfrom(fd_, buf, sizeof buf, 0, reinterpret_cast<sockaddr*>(&from), &from_len);
        } while (n < 0 && errno == EINTR);
        if (n < 0) return false;
        out.assign(buf, buf + n);
        peer_ = from;
        peer_len_ = from_len;
        return true;
    }

    void send(const std::vector<uint8_t>& data) {
        check(peer_len_ != 0, "server has client address");
        ssize_t n = 0;
        do {
            n = ::sendto(fd_, data.data(), data.size(), 0, reinterpret_cast<const sockaddr*>(&peer_), peer_len_);
        } while (n < 0 && errno == EINTR);
        check(n == static_cast<ssize_t>(data.size()), "server sendto");
    }

    uint16_t port = 0;

private:
    int fd_ = -1;
    sockaddr_storage peer_{};
    socklen_t peer_len_ = 0;
};

SessionConfig configFor(const FakeServer& server, uint8_t net_want = 0, uint64_t session = 0) {
    SessionConfig cfg;
    cfg.host = "127.0.0.1";
    cfg.port = server.port;
    cfg.name = "UnitProbe";
    cfg.net_want = net_want;
    cfg.session = session;
    return cfg;
}

uint64_t parseHelloSession(const std::vector<uint8_t>& dgram) {
    check(dgram.size() >= 3 && dgram[2] == wire::HELLO, "server received HELLO");
    wire::Reader r{dgram.data() + 3, dgram.size() - 3};
    (void)r.get<uint16_t>();
    (void)r.str();
    (void)r.str();
    (void)r.str();
    const uint64_t session = r.get<uint64_t>();
    check(r.ok, "HELLO parsed");
    return session;
}

void sendWelcome(FakeServer& server, uint64_t echo, uint16_t id) {
    wire::Writer w(wire::WELCOME);
    w.put<uint16_t>(id);
    w.put<uint16_t>(20);
    w.put<uint64_t>(1000);
    w.put<uint64_t>(echo);
    server.send(w.b);
}

void handshake(Session& session, FakeServer& server, uint16_t id = 11) {
    session.tick(1000);
    std::vector<uint8_t> hello;
    check(server.recv(hello), "server got HELLO");
    const uint64_t client_session = parseHelloSession(hello);
    sendWelcome(server, client_session, id);
    session.receive(1000);
    check(session.welcomed(), "session welcomed");
    check(session.sessionEchoed(), "session echo accepted");
    check(session.id() == id, "session id assigned");
}

void sendRel(FakeServer& server, uint32_t seq, const wire::Item& item) {
    wire::Writer w(wire::REL);
    w.put<uint32_t>(seq);
    w.item(item);
    server.send(w.b);
}

bool parseRel(const std::vector<uint8_t>& dgram, uint32_t& seq, wire::Item& item) {
    if (dgram.size() < 3 || dgram[2] != wire::REL) return false;
    wire::Reader r{dgram.data() + 3, dgram.size() - 3};
    seq = r.get<uint32_t>();
    item = r.item();
    return r.ok && r.n == 0;
}

std::vector<uint8_t> snapshotPlain(uint32_t tick, const std::vector<wire::QuantEntry>& entries) {
    wire::Writer w(wire::SNAPSHOT);
    w.put<uint32_t>(tick);
    w.put<uint8_t>(static_cast<uint8_t>(entries.size()));
    for (const wire::QuantEntry& e : entries) {
        w.put<uint16_t>(e.net);
        w.put<uint32_t>(e.t);
        w.pose(e.pose);
    }
    return w.b;
}

std::vector<uint8_t> snapshotQuant(uint32_t tick) {
    wire::Writer w(wire::SNAPSHOT_QUANT);
    w.put<uint32_t>(tick);
    w.put<uint8_t>(0);
    w.put<uint8_t>(0);
    return w.b;
}

std::vector<uint8_t> unwrapOutgoing(const std::vector<uint8_t>& dgram, uint32_t expected_token) {
    check(dgram.size() >= 3 && dgram[2] == wire::TOKEN_WRAP, "outgoing token wrap");
    uint32_t token = 0;
    std::vector<uint8_t> inner;
    check(wire::unwrapToken(dgram.data(), dgram.size(), token, inner), "token unwrap");
    check(token == expected_token, "token value");
    return inner;
}

void testSessionEchoAndReopen() {
    FakeServer server;
    Session session(configFor(server));
    std::string error;
    check(session.open(error), "open session");
    session.tick(1000);
    std::vector<uint8_t> hello;
    check(server.recv(hello), "HELLO received");
    const uint64_t client_session = parseHelloSession(hello);
    check(client_session != 0, "auto session nonzero");

    sendWelcome(server, client_session ^ 1ull, 7);
    session.receive(1000);
    check(!session.welcomed(), "mismatched auto session echo rejected");
    check(!session.sessionEchoed(), "mismatched echo not recorded");
    check(session.stats().malformed == 0, "mismatched echo not malformed");

    sendWelcome(server, client_session, 7);
    session.receive(1000);
    check(session.welcomed() && session.sessionEchoed() && session.id() == 7, "correct echo accepted");

    session.close();
    check(session.open(error), "reopen session");
    check(!session.welcomed() && !session.sessionEchoed() && session.id() == 0, "reopen reset state");
    session.tick(2000);
    check(server.recv(hello), "reopened HELLO received");
    check(parseHelloSession(hello) == client_session, "reopen reuses session number");
}

void testEntityLifecycleAndNodes() {
    FakeServer server;
    Session session(configFor(server));
    std::string error;
    check(session.open(error), "open session");
    handshake(session, server, 11);

    uint32_t seq = 1;
    const auto deliver = [&](const wire::Item& item) {
        sendRel(server, seq++, item);
        session.receive(1000);
    };

    wire::Item entity;
    entity.kind = wire::ITEM_ENTITY;
    entity.net = 7;
    entity.owner = 9;
    entity.entityKind = wire::ENTITY_PLAYER;
    deliver(entity);
    check(session.entities().count(7) == 1, "entity created");

    wire::Item node_v2;
    node_v2.kind = wire::ITEM_NODE;
    node_v2.net = 7;
    node_v2.node = wire::NODE_APPEARANCE;
    node_v2.version = 2;
    node_v2.data = {2};
    deliver(node_v2);
    wire::Item node_v1 = node_v2;
    node_v1.version = 1;
    node_v1.data = {1};
    deliver(node_v1);
    const auto* node = session.entities().at(7).node(wire::NODE_APPEARANCE);
    check(node != nullptr && node->version == 2 && node->data == std::vector<uint8_t>{2},
          "newer16 keeps newer node");

    wire::Pose pose{};
    pose.pos[0] = 1.5f;
    pose.pos[1] = 2.0f;
    pose.pos[2] = 0.0f;
    pose.heading = 45.0f;
    server.send(snapshotPlain(100, {{7, 100, pose}}));
    session.receive(1000);
    check(session.entities().at(7).poses.size() == 1, "snapshot adds pose");

    wire::Item gone;
    gone.kind = wire::ITEM_GONE;
    gone.net = 7;
    deliver(gone);
    check(session.gone().count(7) == 1 && session.entities().count(7) == 0, "GONE removes entity");

    wire::Item node_after_gone;
    node_after_gone.kind = wire::ITEM_NODE;
    node_after_gone.net = 7;
    node_after_gone.node = wire::NODE_WEAPON;
    node_after_gone.version = 1;
    node_after_gone.data = {9};
    deliver(node_after_gone);
    check(session.entities().count(7) == 0 && session.gone().count(7) == 1, "node does not revive gone");

    server.send(snapshotPlain(200, {{7, 200, pose}}));
    session.receive(1000);
    check(session.entities().count(7) == 0, "snapshot does not revive gone");

    deliver(entity);
    check(session.gone().count(7) == 0 && session.entities().count(7) == 1, "ENTITY clears gone");
    check(session.entities().at(7).poses.empty(), "skipped pose not resurrected");
    deliver(node_after_gone);
    check(session.entities().at(7).node(wire::NODE_WEAPON) != nullptr, "node accepted after revive");
}

void testInvalidSpin() {
    FakeServer server;
    Session session(configFor(server));
    std::string error;
    check(session.open(error), "open session");
    handshake(session, server, 11);

    wire::Item entity;
    entity.kind = wire::ITEM_ENTITY;
    entity.net = 7;
    entity.owner = 9;
    entity.entityKind = wire::ENTITY_PLAYER;
    sendRel(server, 1, entity);
    session.receive(1000);

    wire::Pose pose{};
    auto packet = [&](uint32_t tick, uint8_t spin_at, const float spins[3]) {
        wire::Writer w(wire::SNAPSHOT);
        w.put<uint32_t>(tick);
        w.put<uint8_t>(1);
        w.put<uint16_t>(7);
        w.put<uint32_t>(tick);
        w.pose(pose);
        w.put<uint8_t>(wire::SNAP_SPIN);
        w.put<uint8_t>(1);
        w.put<uint8_t>(spin_at);
        w.spin(spins);
        return w.b;
    };

    const float bad_spins[3] = {1.0f, 2.0f, 3.0f};
    server.send(packet(100, 5, bad_spins));
    session.receive(1000);
    check(session.stats().malformed == 1, "invalid spin rejected");
    check(session.stats().snapshots_plain == 0, "invalid spin snapshot not applied");
    check(session.entities().at(7).poses.empty(), "invalid spin adds no pose");

    const float good_spins[3] = {1.5f, -2.0f, 0.25f};
    server.send(packet(200, 0, good_spins));
    session.receive(1000);
    check(session.stats().malformed == 1 && session.stats().snapshots_plain == 1, "valid spin accepted");
    const auto& poses = session.entities().at(7).poses;
    check(poses.size() == 1 && poses.front().second.hasSpin, "valid spin stored");
    check(std::fabs(poses.front().second.spin[0] - 1.5f) < 0.01f &&
              std::fabs(poses.front().second.spin[1] + 2.0f) < 0.01f &&
              std::fabs(poses.front().second.spin[2] - 0.25f) < 0.01f,
          "spin values");
}

void testBlobSplitRetentionAndOversize() {
    {
        FakeServer server;
        Session session(configFor(server));
        std::string error;
        check(session.open(error), "open blob session");
        handshake(session, server, 11);

        std::vector<uint8_t> data(450);
        for (size_t i = 0; i < data.size(); ++i) data[i] = static_cast<uint8_t>(i % 251);
        session.sendBlob(42, data, false);
        check(session.txPending() == 3, "sendBlob splits into 3 items");
        session.tick(2000);

        bool got_ping = false;
        std::vector<std::vector<uint8_t>> pieces;
        std::vector<uint8_t> more;
        std::vector<uint8_t> rebuilt;
        for (int i = 0; i < 4; ++i) {
            std::vector<uint8_t> dgram;
            check(server.recv(dgram), "outbound datagram");
            if (dgram.size() >= 3 && dgram[2] == wire::PING) {
                got_ping = true;
                continue;
            }
            uint32_t seq = 0;
            wire::Item item;
            check(parseRel(dgram, seq, item), "outbound REL");
            check(item.kind == wire::ITEM_BLOB && item.blobKind == 42, "blob kind");
            check(item.data.size() <= wire::kMaxData, "blob piece <= 200");
            pieces.push_back(item.data);
            more.push_back(item.more);
            rebuilt.insert(rebuilt.end(), item.data.begin(), item.data.end());
        }
        check(got_ping && pieces.size() == 3, "PING and 3 blob pieces");
        check(pieces[0].size() == 200 && pieces[1].size() == 200 && pieces[2].size() == 50,
              "blob piece lengths");
        check(more[0] == 1 && more[1] == 1 && more[2] == 0, "blob more flags");
        check(rebuilt == data, "blob reassembles");

        for (uint32_t seq = 1; seq <= 257; ++seq) {
            wire::Item item;
            item.kind = wire::ITEM_BLOB;
            item.blobKind = 50;
            item.more = 0;
            item.data = {static_cast<uint8_t>(seq & 0xff), static_cast<uint8_t>(seq >> 8)};
            sendRel(server, seq, item);
            if ((seq % 64) == 0) session.receive(2000);
        }
        session.receive(2000);
        check(session.blobs().size() == 256 && session.stats().blobs_evicted == 1, "blob retention bounded");
        check(session.blobs().front().second == (std::vector<uint8_t>{2, 0}), "oldest blob evicted");
        const auto taken = session.takeBlobs();
        check(taken.size() == 256 && session.blobs().empty(), "takeBlobs drains");
    }

    {
        FakeServer server;
        Session session(configFor(server));
        std::string error;
        check(session.open(error), "open oversize session");
        handshake(session, server, 11);

        constexpr uint32_t kFullPieces = 20971;  // 4,194,200 bytes, just under 4 MiB
        std::vector<uint8_t> chunk(200, 0x5a);
        for (uint32_t seq = 1; seq <= kFullPieces; ++seq) {
            wire::Item item;
            item.kind = wire::ITEM_BLOB;
            item.blobKind = 77;
            item.more = 1;
            item.data = chunk;
            sendRel(server, seq, item);
            if ((seq % 64) == 0) session.receive(1000);
        }
        session.receive(1000);

        wire::Item overflow;
        overflow.kind = wire::ITEM_BLOB;
        overflow.blobKind = 77;
        overflow.more = 1;
        overflow.data.assign(105, 0x5a);
        sendRel(server, kFullPieces + 1, overflow);
        session.receive(1000);

        wire::Item finish;
        finish.kind = wire::ITEM_BLOB;
        finish.blobKind = 77;
        finish.more = 0;
        finish.data = {7};
        sendRel(server, kFullPieces + 2, finish);
        session.receive(1000);
        check(session.blobs().empty(), "oversized blob skipped through final piece");
        check(session.stats().blobs_evicted == 0 && session.stats().malformed == 0,
              "oversized blob cleanly skipped");

        wire::Item normal;
        normal.kind = wire::ITEM_BLOB;
        normal.blobKind = 78;
        normal.more = 0;
        normal.data = {'o', 'k'};
        sendRel(server, kFullPieces + 3, normal);
        session.receive(1000);
        check(session.blobs().size() == 1 && session.blobs().front().first == 78 &&
                  session.blobs().front().second == (std::vector<uint8_t>{'o', 'k'}),
              "reassembly recovers after skipped blob");
    }

    {
        FakeServer server;
        Session session(configFor(server));
        std::string error;
        check(session.open(error), "open byte-cap session");
        handshake(session, server, 11);

        constexpr uint32_t kPieces = 20971;  // 4,194,200 bytes per blob; three exceed the 8 MiB cap
        std::vector<uint8_t> chunk(200, 0x33);
        uint32_t seq = 1;
        for (uint8_t kind = 60; kind <= 62; ++kind) {
            for (uint32_t i = 0; i < kPieces; ++i) {
                wire::Item item;
                item.kind = wire::ITEM_BLOB;
                item.blobKind = kind;
                item.more = (i + 1 < kPieces) ? 1 : 0;
                item.data = chunk;
                sendRel(server, seq++, item);
                if ((seq % 64) == 0) session.receive(1000);
            }
            session.receive(1000);
        }
        check(session.blobs().size() == 2 && session.stats().blobs_evicted == 1,
              "byte cap evicts oldest blob");
        check(session.blobs().front().first == 61 && session.blobs().back().first == 62,
              "byte cap keeps newest two blobs");
    }
}

void testNetDeltaSnapTick() {
    FakeServer server;
    Session session(configFor(server, wire::NET_BATCH | wire::NET_QUANT | wire::NET_DELTA | wire::NET_TOKEN));
    std::string error;
    check(session.open(error), "open net session");
    handshake(session, server, 11);

    // ACK the queued HELLO_NET item so the reliable queue is empty.
    {
        wire::Writer ack(wire::ACK);
        ack.put<uint32_t>(1);
        ack.put<uint32_t>(0);
        server.send(ack.b);
        session.receive(1000);
        check(session.txPending() == 0, "HELLO_NET acked");
    }

    wire::Item caps;
    caps.kind = wire::ITEM_BLOB;
    caps.blobKind = 41;
    caps.more = 0;
    caps.data = {15, 0x78, 0x56, 0x34, 0x12};  // token 0x12345678
    sendRel(server, 1, caps);
    session.receive(2000);
    check(session.netCaps() == 15 && session.sessionToken() == 0x12345678u, "caps and token set");

    server.send(snapshotQuant(4242));
    session.receive(2000);
    check(session.stats().snapshots_quant == 1, "quant snapshot decoded");

    // rx_.ackDue is true here: ACK with snapshot tick, then clear both due flags.
    session.tick(2000);
    bool got_ping = false, got_ack = false;
    for (int i = 0; i < 2; ++i) {
        std::vector<uint8_t> dgram;
        check(server.recv(dgram), "net tick datagram");
        const std::vector<uint8_t> inner = unwrapOutgoing(dgram, 0x12345678u);
        if (inner[2] == wire::PING) {
            got_ping = true;
        } else if (inner[2] == wire::ACK) {
            wire::Reader r{inner.data() + 3, inner.size() - 3};
            const uint32_t upto = r.get<uint32_t>();
            const uint32_t mask = r.get<uint32_t>();
            const uint32_t snap_tick = r.get<uint32_t>();
            check(r.ok && r.n == 0 && upto == 1 && mask == 0 && snap_tick == 4242, "ACK with snap tick");
            got_ack = true;
        } else {
            fail("unexpected net tick datagram");
        }
    }
    check(got_ping && got_ack && session.stats().acks_sent == 1, "snapshot tick ACKed once");

    std::vector<uint8_t> extra;
    check(!server.recv(extra, 50), "no extra datagram after tick");

    // No inbound REL now: rx_.ackDue false, hasSnapTick drives standalone ACK-with-snap.
    server.send(snapshotQuant(5252));
    session.receive(2000);
    session.tick(2000);
    {
        std::vector<uint8_t> dgram;
        check(server.recv(dgram), "second snap tick datagram");
        const std::vector<uint8_t> inner = unwrapOutgoing(dgram, 0x12345678u);
        check(inner.size() >= 3 && inner[2] == wire::ACK, "standalone ACK type");
        wire::Reader r{inner.data() + 3, inner.size() - 3};
        (void)r.get<uint32_t>();
        (void)r.get<uint32_t>();
        const uint32_t snap_tick = r.get<uint32_t>();
        check(r.ok && r.n == 0 && snap_tick == 5252, "standalone ACK snap tick");
        check(session.stats().acks_sent == 2, "second snapshot tick ACKed");
    }
    check(!server.recv(extra, 50), "snapshot tick consumed once");
}

}  // namespace

int main() {
    testSessionEchoAndReopen();
    testEntityLifecycleAndNodes();
    testInvalidSpin();
    testBlobSplitRetentionAndOversize();
    testNetDeltaSnapTick();
    std::printf("session unit tests OK\n");
    return 0;
}
