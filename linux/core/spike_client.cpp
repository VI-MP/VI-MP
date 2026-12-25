#include "spike_client.hpp"

#include <cstdio>
#include <cstdlib>

namespace vimp_linux {

namespace {
std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r')) --b;
    return s.substr(a, b - a);
}
}  // namespace

bool parseSpikeSettings(const std::string& text, SpikeSettings& out, std::string& error) {
    size_t at = 0;
    while (at <= text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        const std::string line = trim(text.substr(at, end - at));
        at = end + 1;
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = trim(line.substr(0, eq)), value = trim(line.substr(eq + 1));
        if (key == "server") {
            const size_t colon = value.rfind(':');
            if (colon == std::string::npos) {
                out.host = value;
            } else {
                out.host = value.substr(0, colon);
                char* stop = nullptr;
                const long port = std::strtol(value.c_str() + colon + 1, &stop, 10);
                if (*stop != '\0' || port < 1 || port > 65535) {
                    error = "bad port in server=" + value;
                    return false;
                }
                out.port = static_cast<uint16_t>(port);
            }
            if (out.host.empty()) {
                error = "empty host in server=" + value;
                return false;
            }
        } else if (key == "name") {
            out.name = value;
        } else if (key == "password") {
            out.password = value;
        }
    }
    return true;
}

SpikeClient::SpikeClient(SpikeSettings settings, Log log) : settings_(std::move(settings)), log_(std::move(log)) {}

bool SpikeClient::start(std::string& error) {
    SessionConfig cfg;
    cfg.host = settings_.host;
    cfg.port = settings_.port;
    cfg.name = settings_.name;
    cfg.password = settings_.password;
    session_ = std::make_unique<Session>(cfg);
    if (!session_->open(error)) {
        session_.reset();
        return false;
    }
    log_("connecting to " + settings_.host + ":" + std::to_string(settings_.port) + " as " + settings_.name);
    return true;
}

void SpikeClient::step(uint64_t now_ms) {
    if (!session_) return;
    session_->pump(now_ms);
    char line[200];
    if (session_->refused() && !logged_refuse_) {
        logged_refuse_ = true;
        log_("refused: " + session_->refuseReason() + (session_->refuseText().empty() ? "" : " (" + session_->refuseText() + ")"));
    }
    if (session_->welcomed() && !logged_welcome_) {
        logged_welcome_ = true;
        pose_.forgetModel();
        std::snprintf(line, sizeof line, "welcomed: id %u, session echoed %d", session_->id(), session_->sessionEchoed() ? 1 : 0);
        log_(line);
    }
    if (session_->clock().have && !logged_clock_) {
        logged_clock_ = true;
        std::snprintf(line, sizeof line, "clock synced: rtt %lld ms, offset %lld ms",
                      static_cast<long long>(session_->clock().rttMs), static_cast<long long>(session_->clock().offset));
        log_(line);
    }
    // One summary line a minute with the counters, as every sync subsystem of client/vimp.cpp does (vimp-client-cpp rules).
    if (session_->welcomed() && now_ms - last_summary_ >= 60000) {
        last_summary_ = now_ms;
        const SessionStats& st = session_->stats();
        std::snprintf(line, sizeof line,
                      "net: moves sent %llu, snapshots %llu (%llu entries), rel in %llu, acks sent %llu, malformed %llu, send errors %llu",
                      static_cast<unsigned long long>(st.moves_sent),
                      static_cast<unsigned long long>(st.snapshots_plain + st.snapshots_quant),
                      static_cast<unsigned long long>(st.snapshot_entries),
                      static_cast<unsigned long long>(st.rel_items_received),
                      static_cast<unsigned long long>(st.acks_sent), static_cast<unsigned long long>(st.malformed),
                      static_cast<unsigned long long>(st.send_errors));
        log_(line);
    }
}

void SpikeClient::sendLocal(uint64_t now_ms, const LocalSample& sample) {
    if (!session_ || !session_->welcomed()) return;
    wire::Pose pose;
    if (pose_.due(now_ms, sample, pose)) session_->sendMove(session_->id(), pose, now_ms);
    uint16_t version = 0;
    std::vector<uint8_t> data;
    if (pose_.modelNode(sample.model, version, data))
        session_->sendNode(session_->id(), wire::NODE_APPEARANCE, version, std::move(data));
}

void SpikeClient::stop(uint64_t now_ms) {
    if (!session_) return;
    if (session_->welcomed()) session_->sendBye(now_ms);
    session_->close();
    log_("stopped");
}

}  // namespace vimp_linux
