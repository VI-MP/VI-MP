// Linux headless protocol session for VI:MP protocol 2 (no game hooks or rendering).
#pragma once

#include "udp_socket.hpp"
#include "wire_include.hpp"

#include <cstdint>
#include <deque>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace vimp_linux {

struct SessionConfig {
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
    // Optional wire::NET_* capability bits to negotiate with HELLO_NET (0: plain protocol).
    uint8_t net_want = 0;
    uint64_t hello_interval_ms = 1000;
    uint64_t ping_interval_ms = 250;
};

struct NodeState {
    uint16_t version = 0;
    std::vector<uint8_t> data;
};

struct EntityEvent {
    uint16_t net = 0;
    uint32_t t = 0;
    uint8_t event = 0;
    std::vector<uint8_t> data;
};

struct RemoteEntity {
    uint16_t net = 0;
    uint16_t owner = 0;
    uint8_t kind = 0;
    std::map<uint8_t, NodeState> nodes;
    std::deque<std::pair<uint32_t, wire::Pose>> poses;

    const NodeState* node(uint8_t kind) const {
        const auto it = nodes.find(kind);
        return it == nodes.end() ? nullptr : &it->second;
    }
};

struct SessionStats {
    uint64_t hellos = 0;
    uint64_t pings = 0;
    uint64_t pongs = 0;
    uint64_t datagrams_sent = 0;
    uint64_t datagrams_received = 0;
    uint64_t bytes_sent = 0;
    uint64_t bytes_received = 0;
    uint64_t moves_sent = 0;
    uint64_t rel_items_received = 0;
    uint64_t rel_datagrams_sent = 0;
    uint64_t rel_batches_received = 0;
    uint64_t acks_sent = 0;
    uint64_t acks_piggybacked = 0;
    uint64_t acks_received = 0;
    uint64_t snapshots_plain = 0;
    uint64_t snapshots_quant = 0;
    uint64_t snapshot_entries = 0;
    uint64_t token_datagrams = 0;
    uint64_t token_rejected = 0;
    uint64_t blobs_evicted = 0;
    uint64_t malformed = 0;
    uint64_t send_errors = 0;
    uint64_t receive_errors = 0;
};

class Session {
public:
    explicit Session(SessionConfig config);
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    // Opens one connection. Also resets protocol state, so a closed Session can be reopened.
    bool open(std::string& error);
    void close();

    // Drains all available datagrams.
    void receive(uint64_t now);
    // Sends due HELLO/PING and reliable traffic/ACKs.
    void tick(uint64_t now);
    void pump(uint64_t now) {
        receive(now);
        tick(now);
    }

    void sendItem(const wire::Item& item);
    void sendNode(uint16_t net, uint8_t node, uint16_t version, std::vector<uint8_t> data);
    void sendBlob(uint8_t kind, const std::vector<uint8_t>& data, bool more = false);
    void sendMove(uint16_t net, const wire::Pose& pose, uint64_t now);
    void sendBye(uint64_t now);

    uint64_t sessionNumber() const { return session_; }
    uint16_t id() const { return id_; }
    bool welcomed() const { return welcomed_; }
    bool refused() const { return refused_; }
    bool sessionEchoed() const { return session_echoed_; }
    bool byeSent() const { return bye_sent_; }
    uint8_t netCaps() const { return net_caps_; }
    uint32_t sessionToken() const { return session_token_; }
    size_t txPending() const { return tx_.pending.size(); }
    uint64_t serverNow(uint64_t now) const { return clock_.serverNow(now); }

    const wire::ClockSync& clock() const { return clock_; }
    const std::map<uint16_t, uint16_t>& mine() const { return mine_; }
    const std::map<uint16_t, RemoteEntity>& entities() const { return entities_; }
    const std::set<uint16_t>& gone() const { return gone_; }
    const std::vector<EntityEvent>& events() const { return events_; }
    const std::vector<std::pair<uint8_t, std::vector<uint8_t>>>& blobs() const { return blobs_; }
    // Moves retained blobs out and resets retained-byte accounting.
    std::vector<std::pair<uint8_t, std::vector<uint8_t>>> takeBlobs();
    const SessionStats& stats() const { return stats_; }
    const std::string& lastError() const { return last_error_; }
    const std::string& refuseReason() const { return refuse_reason_; }
    const std::string& refuseText() const { return refuse_text_; }

private:
    bool sendDatagram(const wire::Writer& writer);
    bool sendHello();
    bool sendPing(uint64_t now);
    void sendReliableDue(uint64_t now);
    void handleDatagram(const uint8_t* data, size_t size, uint64_t now);
    void handleItem(const wire::Item& item);
    void deliverRel(uint32_t seq, wire::Item item, uint64_t now);
    void applySnapshotEntries(const std::vector<wire::QuantEntry>& entries);
    void handleBlob(uint8_t kind, const std::vector<uint8_t>& body);
    void resetProtocolState();
    void noteError(const std::string& error);

    SessionConfig config_;
    UdpSocket socket_;
    uint64_t session_ = 0;
    uint16_t id_ = 0;
    uint16_t tick_hz_ = 0;
    bool welcomed_ = false;
    bool refused_ = false;
    bool session_echoed_ = false;
    bool bye_sent_ = false;
    bool hello_sent_ = false;
    bool ping_sent_ = false;
    bool net_hello_sent_ = false;
    uint8_t net_caps_ = 0;
    uint32_t session_token_ = 0;
    uint64_t last_hello_ = 0;
    uint64_t last_ping_ = 0;
    uint32_t move_seq_ = 0;

    wire::RelSend tx_;
    wire::RelRecv rx_;
    wire::ClockSync clock_;
    wire::QuantDecoder quant_dec_;
    std::map<uint16_t, uint16_t> mine_;
    std::map<uint16_t, RemoteEntity> entities_;
    std::set<uint16_t> gone_;
    std::vector<EntityEvent> events_;
    std::vector<std::pair<uint8_t, std::vector<uint8_t>>> blobs_;
    size_t blob_bytes_total_ = 0;
    std::vector<uint8_t> blob_buf_;
    uint8_t blob_kind_ = 0;
    bool blob_active_ = false;
    bool blob_skip_ = false;
    uint64_t welcome_server_ms_ = 0;
    std::string refuse_reason_;
    std::string refuse_text_;
    std::string connecting_;
    std::string last_error_;
    SessionStats stats_;
};

}  // namespace vimp_linux
