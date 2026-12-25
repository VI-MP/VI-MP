// The Stage 3 client brain: one Session pumped once per frame from the game's script (or from a headless
// harness), with its settings read from an ini text. No game calls here, so it runs against a real server in tests.
#pragma once

#include "local_pose.hpp"
#include "session.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace vimp_linux {

struct SpikeSettings {
    std::string host = "127.0.0.1";
    uint16_t port = 7788;
    std::string name = "LinuxSpike";
    std::string password;
};

// key=value lines; '#' and ';' start a comment. Keys: server (host or host:port), name, password.
// False, with error set, for a bad server or port.
bool parseSpikeSettings(const std::string& text, SpikeSettings& out, std::string& error);

class SpikeClient {
public:
    using Log = std::function<void(const std::string&)>;

    SpikeClient(SpikeSettings settings, Log log);

    // Opens the socket. False, with error set, when it cannot.
    bool start(std::string& error);
    // Once per frame: receives, sends what is due, and logs each change of state once.
    void step(uint64_t now_ms);
    // Once a frame with what our ped is doing: says our pose (about 20 Hz) and our model (when it changes), as
    // client/vimp.cpp does. Says nothing until the server has welcomed us.
    void sendLocal(uint64_t now_ms, const LocalSample& sample);
    // Says BYE. Call once when the script stops.
    void stop(uint64_t now_ms);

    bool welcomed() const { return session_ && session_->welcomed(); }
    bool refused() const { return session_ && session_->refused(); }
    bool clockSynced() const { return session_ && session_->clock().have; }
    const Session* session() const { return session_.get(); }
    Session* session() { return session_.get(); }

private:
    SpikeSettings settings_;
    Log log_;
    std::unique_ptr<Session> session_;
    LocalPose pose_;
    uint64_t last_summary_ = 0;
    bool logged_welcome_ = false, logged_clock_ = false, logged_refuse_ = false;
};

}  // namespace vimp_linux
