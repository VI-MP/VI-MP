#include "session.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <random>
#include <string>
#include <utility>

#ifndef VIMP_VERSION_STR
#define VIMP_VERSION_STR "0.3.4"
#endif

namespace vimp_linux {
namespace {

using Clock = std::chrono::steady_clock;

constexpr uint8_t KIND_HELLO_NET = 41;
constexpr size_t kMaxBlobBytes = 4u * 1024u * 1024u;
constexpr size_t kMaxBlobBufferBytes = 8u * 1024u * 1024u;
constexpr size_t kMaxBlobCount = 256;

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

bool newer16(uint16_t a, uint16_t b) {
    return static_cast<int16_t>(a - b) > 0;
}

}  // namespace

Session::Session(SessionConfig config) : config_(std::move(config)) {
    if (config_.client_version.empty()) config_.client_version = VIMP_VERSION_STR;
    if (config_.hello_interval_ms == 0) config_.hello_interval_ms = 1;
    if (config_.ping_interval_ms == 0) config_.ping_interval_ms = 1;
    session_ = config_.session ? config_.session : newSession();
}

Session::~Session() = default;

void Session::resetProtocolState() {
    id_ = 0;
    tick_hz_ = 0;
    welcomed_ = false;
    refused_ = false;
    session_echoed_ = false;
    bye_sent_ = false;
    hello_sent_ = false;
    ping_sent_ = false;
    net_hello_sent_ = false;
    net_caps_ = 0;
    session_token_ = 0;
    last_hello_ = 0;
    last_ping_ = 0;
    move_seq_ = 0;
    tx_ = wire::RelSend{};
    rx_ = wire::RelRecv{};
    clock_ = wire::ClockSync{};
    quant_dec_.reset();
    mine_.clear();
    entities_.clear();
    gone_.clear();
    events_.clear();
    blobs_.clear();
    blob_bytes_total_ = 0;
    blob_buf_.clear();
    blob_kind_ = 0;
    blob_active_ = false;
    blob_skip_ = false;
    welcome_server_ms_ = 0;
    refuse_reason_.clear();
    refuse_text_.clear();
    connecting_.clear();
    last_error_.clear();
    stats_ = SessionStats{};
}

bool Session::open(std::string& error) {
    if (!socket_.open(config_.host, config_.port, error)) {
        last_error_ = error;
        return false;
    }
    resetProtocolState();
    return true;
}

void Session::close() {
    socket_.close();
}

void Session::noteError(const std::string& error) {
    last_error_ = error;
}

bool Session::sendDatagram(const wire::Writer& writer) {
    if (!socket_.isOpen()) return false;
    const uint8_t type = writer.b.size() >= 3 ? writer.b[2] : 0;
    std::vector<uint8_t> wrapped;
    const uint8_t* data = writer.b.data();
    size_t size = writer.b.size();
    if (session_token_ != 0 && size >= 3 && type != wire::HELLO && type != 6 /* INFO */) {
        wrapped = wire::wrapToken(session_token_, writer.b);
        data = wrapped.data();
        size = wrapped.size();
    }
    std::string error;
    if (!socket_.send(data, size, error)) {
        ++stats_.send_errors;
        noteError(error);
        return false;
    }
    ++stats_.datagrams_sent;
    stats_.bytes_sent += size;
    if (type == wire::REL || type == wire::REL_BATCH) ++stats_.rel_datagrams_sent;
    return true;
}

bool Session::sendHello() {
    wire::Writer w(wire::HELLO);
    w.put<uint16_t>(wire::kVersion);
    w.str(config_.name);
    putBytes(w, config_.install_key, 64);
    putBytes(w, config_.password, 64);
    w.put<uint64_t>(session_);
    putBytes(w, config_.client_version, 32);
    if (!config_.server_key.empty()) putBytes(w, config_.server_key, 64);
    if (!sendDatagram(w)) return false;
    ++stats_.hellos;
    return true;
}

bool Session::sendPing(uint64_t now) {
    wire::Writer w(wire::PING);
    w.put<uint64_t>(now);
    if (!sendDatagram(w)) return false;
    ++stats_.pings;
    last_ping_ = now;
    return true;
}

void Session::tick(uint64_t now) {
    if (refused_ || bye_sent_) return;
    if (!welcomed_) {
        if (!hello_sent_ || now - last_hello_ >= config_.hello_interval_ms) {
            if (sendHello()) {
                hello_sent_ = true;
                last_hello_ = now;
            }
        }
    }
    if (welcomed_ && (!ping_sent_ || now - last_ping_ >= config_.ping_interval_ms)) {
        if (sendPing(now)) ping_sent_ = true;
    }
    if (welcomed_) sendReliableDue(now);
}

void Session::sendReliableDue(uint64_t now) {
    const bool delta_tick = (net_caps_ & wire::NET_DELTA) && quant_dec_.hasSnapTick;
    if (tx_.pending.empty() && !rx_.ackDue && !delta_tick) return;
    if (net_caps_ & wire::NET_BATCH) {
        uint32_t ack_upto = 0, ack_mask = 0;
        rx_.ackPair(ack_upto, ack_mask);
        size_t sent = 0;
        if (!tx_.pending.empty()) {
            tx_.dueBatches(now, 32, 1200, ack_upto, ack_mask,
                           [this, &sent](const wire::Writer& w) {
                               if (sendDatagram(w)) ++sent;
                           });
        }
        if (sent > 0 && rx_.ackDue) {
            rx_.ackDue = false;
            ++stats_.acks_piggybacked;
        }
    } else {
        tx_.due(now, 32, [this](const wire::Writer& w) { sendDatagram(w); });
    }
    if (rx_.ackDue) {
        const bool snap = (net_caps_ & wire::NET_DELTA) && quant_dec_.hasSnapTick;
        wire::Writer ack = snap ? rx_.ackWithSnap(quant_dec_.lastSnapTick) : rx_.ack();
        if (sendDatagram(ack)) {
            rx_.ackDue = false;
            if (snap) quant_dec_.hasSnapTick = false;
            ++stats_.acks_sent;
        }
    } else if ((net_caps_ & wire::NET_DELTA) && quant_dec_.hasSnapTick) {
        wire::Writer ack = rx_.ackWithSnap(quant_dec_.lastSnapTick);
        if (sendDatagram(ack)) {
            quant_dec_.hasSnapTick = false;
            ++stats_.acks_sent;
        }
    }
}

void Session::sendItem(const wire::Item& item) {
    tx_.push(item);
}

std::vector<std::pair<uint8_t, std::vector<uint8_t>>> Session::takeBlobs() {
    std::vector<std::pair<uint8_t, std::vector<uint8_t>>> out;
    out.swap(blobs_);
    blob_bytes_total_ = 0;
    return out;
}

void Session::sendNode(uint16_t net, uint8_t node, uint16_t version, std::vector<uint8_t> data) {
    wire::Item item;
    item.kind = wire::ITEM_NODE;
    item.net = net;
    item.node = node;
    item.version = version;
    item.data = std::move(data);
    tx_.push(item);
}

void Session::sendBlob(uint8_t kind, const std::vector<uint8_t>& data, bool more) {
    size_t offset = 0;
    do {
        const size_t chunk = std::min(wire::kMaxData, data.size() - offset);
        wire::Item item;
        item.kind = wire::ITEM_BLOB;
        item.blobKind = kind;
        const bool last = offset + chunk >= data.size();
        item.more = (!last || more) ? 1 : 0;
        item.data.assign(data.begin() + static_cast<std::ptrdiff_t>(offset),
                         data.begin() + static_cast<std::ptrdiff_t>(offset + chunk));
        tx_.push(item);
        offset += chunk;
    } while (offset < data.size());
}

void Session::sendMove(uint16_t net, const wire::Pose& pose, uint64_t now) {
    if (!welcomed_) return;
    wire::Writer w(wire::MOVE);
    w.put<uint16_t>(net);
    w.put<uint32_t>(++move_seq_);
    w.put<uint32_t>(static_cast<uint32_t>(clock_.serverNow(now)));
    w.pose(pose);
    if (sendDatagram(w)) ++stats_.moves_sent;
}

void Session::sendBye(uint64_t now) {
    (void)now;
    if (bye_sent_) return;
    wire::Writer w(wire::BYE);
    if (sendDatagram(w)) bye_sent_ = true;
}

void Session::receive(uint64_t now) {
    if (!socket_.isOpen()) return;
    uint8_t buf[2048];
    std::string error;
    for (int i = 0; i < 256; ++i) {
        const ssize_t n = socket_.recvNow(buf, sizeof buf, error);
        if (n < 0) {
            ++stats_.receive_errors;
            noteError(error);
            break;
        }
        if (n == 0) break;
        handleDatagram(buf, static_cast<size_t>(n), now);
    }
}

void Session::deliverRel(uint32_t seq, wire::Item item, uint64_t now) {
    ++stats_.rel_items_received;
    const std::vector<wire::Item> ready = rx_.onRel(seq, std::move(item), now);
    for (const wire::Item& got : ready) handleItem(got);
}

void Session::applySnapshotEntries(const std::vector<wire::QuantEntry>& entries) {
    stats_.snapshot_entries += entries.size();
    for (const wire::QuantEntry& e : entries) {
        const auto found = entities_.find(e.net);
        if (found == entities_.end()) continue;
        auto& poses = found->second.poses;
        auto pos = poses.begin();
        while (pos != poses.end() && wire::tdiff(pos->first, e.t) < 0) ++pos;
        if (pos != poses.end() && pos->first == e.t) continue;
        poses.insert(pos, {e.t, e.pose});
        if (poses.size() > 128) poses.pop_front();
    }
}

void Session::handleBlob(uint8_t kind, const std::vector<uint8_t>& body) {
    if (kind == KIND_HELLO_NET && !body.empty()) {
        net_caps_ = static_cast<uint8_t>(body[0] & config_.net_want);
        if ((net_caps_ & wire::NET_TOKEN) && body.size() >= 5) {
            uint32_t token = 0;
            std::memcpy(&token, body.data() + 1, 4);
            if (token != 0) session_token_ = token;
        }
    }
}

void Session::handleItem(const wire::Item& item) {
    switch (item.kind) {
    case wire::ITEM_ENTITY:
        gone_.erase(item.net);
        if (item.owner == id_ && item.local != 0) {
            mine_[item.local] = item.net;
            return;
        }
        {
            RemoteEntity& entity = entities_[item.net];
            entity.net = item.net;
            entity.owner = item.owner;
            entity.kind = item.entityKind;
        }
        return;
    case wire::ITEM_GONE:
        for (auto it = mine_.begin(); it != mine_.end();) {
            if (it->second == item.net) {
                it = mine_.erase(it);
            } else {
                ++it;
            }
        }
        entities_.erase(item.net);
        gone_.insert(item.net);
        return;
    case wire::ITEM_NODE: {
        if (gone_.count(item.net) != 0) return;
        RemoteEntity& entity = entities_[item.net];
        entity.net = item.net;
        const auto it = entity.nodes.find(item.node);
        if (it == entity.nodes.end() || newer16(item.version, it->second.version)) {
            entity.nodes[item.node] = NodeState{item.version, item.data};
        }
        return;
    }
    case wire::ITEM_EVENT:
        events_.push_back(EntityEvent{item.net, item.t, item.event, item.data});
        if (events_.size() > 4096) events_.erase(events_.begin());
        return;
    case wire::ITEM_BLOB: {
        if (!blob_active_ || blob_kind_ != item.blobKind) {
            if (blob_active_) ++stats_.malformed;
            blob_active_ = true;
            blob_kind_ = item.blobKind;
            blob_skip_ = false;
            blob_buf_.clear();
        }
        if (!blob_skip_) {
            if (blob_buf_.size() + item.data.size() > kMaxBlobBytes) {
                blob_buf_.clear();
                blob_skip_ = true;
            } else {
                blob_buf_.insert(blob_buf_.end(), item.data.begin(), item.data.end());
            }
        }
        if (item.more == 0) {
            const uint8_t kind = blob_kind_;
            const bool skipped = blob_skip_;
            std::vector<uint8_t> body = std::move(blob_buf_);
            blob_buf_.clear();
            blob_active_ = false;
            blob_skip_ = false;
            blob_kind_ = 0;
            if (!skipped) {
                handleBlob(kind, body);
                blob_bytes_total_ += body.size();
                blobs_.push_back({kind, std::move(body)});
                while (blobs_.size() > kMaxBlobCount ||
                       (blob_bytes_total_ > kMaxBlobBufferBytes && blobs_.size() > 1)) {
                    blob_bytes_total_ -= blobs_.front().second.size();
                    blobs_.erase(blobs_.begin());
                    ++stats_.blobs_evicted;
                }
            }
        }
        return;
    }
    case wire::ITEM_CLAIM:
        return;
    default:
        return;
    }
}

void Session::handleDatagram(const uint8_t* data, size_t size, uint64_t now) {
    ++stats_.datagrams_received;
    stats_.bytes_received += size;

    std::vector<uint8_t> inner;
    if (size >= 3 && data[0] == 'V' && data[1] == 'M' && data[2] == wire::TOKEN_WRAP) {
        uint32_t token = 0;
        if (!wire::unwrapToken(data, size, token, inner)) {
            ++stats_.malformed;
            return;
        }
        if (session_token_ != 0 && token != session_token_) {
            ++stats_.token_rejected;
            return;
        }
        ++stats_.token_datagrams;
        data = inner.data();
        size = inner.size();
    }
    if (size < 3 || data[0] != 'V' || data[1] != 'M') {
        ++stats_.malformed;
        return;
    }
    const uint8_t type = data[2];
    wire::Reader r{data + 3, size - 3};

    switch (type) {
    case wire::WELCOME: {
        const uint16_t id = r.get<uint16_t>();
        const uint16_t tick_hz = r.get<uint16_t>();
        const uint64_t server_ms = r.get<uint64_t>();
        bool has_session = false;
        uint64_t echoed = 0;
        if (r.ok && r.n >= 8) {
            echoed = r.get<uint64_t>();
            has_session = true;
        }
        if (!r.ok) {
            ++stats_.malformed;
            return;
        }
        if (has_session && echoed != session_) return;  // another start's WELCOME
        if (welcomed_) return;
        id_ = id;
        tick_hz_ = tick_hz;
        welcome_server_ms_ = server_ms;
        session_echoed_ = has_session && echoed == session_;
        welcomed_ = true;
        if (!clock_.have) {
            clock_.offset = static_cast<int64_t>(server_ms) - static_cast<int64_t>(now);
            clock_.have = true;
        }
        if (config_.net_want != 0 && !net_hello_sent_) {
            net_hello_sent_ = true;
            wire::Item blob;
            blob.kind = wire::ITEM_BLOB;
            blob.blobKind = KIND_HELLO_NET;
            blob.more = 0;
            blob.data = {config_.net_want};
            tx_.push(blob);
        }
        return;
    }
    case wire::REFUSE: {
        const std::string reason = r.str();
        if (!r.ok) {
            ++stats_.malformed;
            return;
        }
        std::string full;
        if (r.n >= 2) {
            const uint16_t len = r.get<uint16_t>();
            if (r.ok) {
                const size_t take = std::min<size_t>({len, r.n, 512});
                full.assign(reinterpret_cast<const char*>(r.p), take);
            }
        }
        refuse_reason_ = reason;
        refuse_text_ = full;
        refused_ = true;
        welcomed_ = false;
        return;
    }
    case wire::CONNECTING: {
        const uint64_t session = r.get<uint64_t>();
        const uint16_t len = r.get<uint16_t>();
        if (!r.ok || len > r.n || len > 512) {
            ++stats_.malformed;
            return;
        }
        if (session == session_ && !welcomed_ && !refused_) {
            connecting_.assign(reinterpret_cast<const char*>(r.p), len);
        }
        return;
    }
    case wire::PONG: {
        const uint64_t sent = r.get<uint64_t>();
        const uint64_t server_ms = r.get<uint64_t>();
        if (!r.ok) {
            ++stats_.malformed;
            return;
        }
        clock_.onPong(sent, server_ms, now);
        ++stats_.pongs;
        return;
    }
    case wire::SNAPSHOT: {
        const uint32_t tick = r.get<uint32_t>();
        const uint8_t count = r.get<uint8_t>();
        if (!r.ok) {
            ++stats_.malformed;
            return;
        }
        std::vector<wire::QuantEntry> entries;
        entries.reserve(count);
        for (uint8_t i = 0; i < count; ++i) {
            wire::QuantEntry e;
            e.net = r.get<uint16_t>();
            e.t = r.get<uint32_t>();
            e.pose = r.pose();
            if (!r.ok) {
                ++stats_.malformed;
                return;
            }
            entries.push_back(e);
        }
        if (r.n >= 2 && r.p[0] == wire::SNAP_SPIN) {
            r.get<uint8_t>();
            const uint8_t spins = r.get<uint8_t>();
            for (uint8_t i = 0; i < spins; ++i) {
                const uint8_t at = r.get<uint8_t>();
                float spin[3] = {0, 0, 0};
                r.spin(spin);
                if (!r.ok) {
                    ++stats_.malformed;
                    return;
                }
                if (at >= entries.size()) {
                    ++stats_.malformed;
                    return;
                }
                entries[at].pose.hasSpin = true;
                std::memcpy(entries[at].pose.spin, spin, sizeof spin);
            }
        }
        if (r.n >= 9 && r.p[0] == wire::SNAP_ACK) {
            r.get<uint8_t>();
            const uint32_t upto = r.get<uint32_t>();
            const uint32_t mask = r.get<uint32_t>();
            if (!r.ok) {
                ++stats_.malformed;
                return;
            }
            tx_.onAck(upto, mask, now);
            ++stats_.acks_received;
        }
        (void)tick;
        ++stats_.snapshots_plain;
        applySnapshotEntries(entries);
        return;
    }
    case wire::SNAPSHOT_QUANT: {
        uint32_t tick = 0, ack_upto = 0, ack_mask = 0;
        bool has_ack = false;
        std::vector<wire::QuantEntry> entries;
        if (!quant_dec_.decode(data, size, tick, has_ack, ack_upto, ack_mask, entries)) {
            ++stats_.malformed;
            return;
        }
        if (has_ack) {
            tx_.onAck(ack_upto, ack_mask, now);
            ++stats_.acks_received;
        }
        (void)tick;
        ++stats_.snapshots_quant;
        applySnapshotEntries(entries);
        return;
    }
    case wire::REL: {
        const uint32_t seq = r.get<uint32_t>();
        wire::Item item = r.item();
        if (!r.ok) {
            ++stats_.malformed;
            return;
        }
        deliverRel(seq, std::move(item), now);
        return;
    }
    case wire::REL_BATCH: {
        const uint32_t ack_upto = r.get<uint32_t>();
        const uint32_t ack_mask = r.get<uint32_t>();
        const uint8_t count = r.get<uint8_t>();
        if (!r.ok) {
            ++stats_.malformed;
            return;
        }
        ++stats_.rel_batches_received;
        tx_.onAck(ack_upto, ack_mask, now);
        ++stats_.acks_received;
        for (uint8_t i = 0; i < count; ++i) {
            const uint32_t seq = r.get<uint32_t>();
            wire::Item item = r.item();
            if (!r.ok) {
                ++stats_.malformed;
                return;
            }
            deliverRel(seq, std::move(item), now);
        }
        return;
    }
    case wire::ACK: {
        const uint32_t upto = r.get<uint32_t>();
        const uint32_t mask = r.get<uint32_t>();
        if (!r.ok) {
            ++stats_.malformed;
            return;
        }
        tx_.onAck(upto, mask, now);
        ++stats_.acks_received;
        return;
    }
    default:
        return;
    }
}

}  // namespace vimp_linux
