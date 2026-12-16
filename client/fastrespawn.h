#pragma once
#include <cstdint>
#include <string>
#include "respawntry.h"

namespace fastrespawn {
constexpr uint64_t kLiveMs = 2000, kDeadMs = 500, kSettleMs = 8000, kScreenMs = 4000, kWatchMs = 10000, kGapMs = 500,
                   kChatWaitMs = 500;

struct Sample {
    bool enabled = false, available = false, safe = false, chatOpen = false, eligible = false, settled = false, dead = false, live = false;
    uint64_t session = 0, pedA = 0, pedB = 0;
    uint32_t reasons = 0;
    bool permanent = false;
};

struct Environment { bool eligible, settled, permanent; };
inline Environment classifyEnvironment(bool vehicle, bool air, bool water, bool falling, bool ragdoll,
                                       float speed, float height) {
    bool permanent = vehicle || water || !std::isfinite(speed) || speed < 0.f || !std::isfinite(height);
    bool eligible = !permanent && !air && !falling && !ragdoll;
    return {eligible, eligible && respawntry::location(vehicle, air, speed, height), permanent};
}

enum class Phase { Locked, Ready, Screen, Watching, WaitingChat };
enum class Action { None, Resurrect, Stopped, Recovered };

enum class Policy { Off, Death, Invalid };
inline Policy policy(bool consent, const std::string& server) {
    if (!consent || server.empty() || server == "off" || server == "0") return Policy::Off;
    return server == "death" ? Policy::Death : Policy::Invalid;
}

struct Fade {
    static constexpr uint64_t kMaxMs = 4000, kHoldMs = 1000, kFadeMs = 1500;
    uint64_t started = 0, last = 0, liveAt = 0, session = 0, pedA = 0, pedB = 0;
    bool active = false, fading = false, recovered = false;
    void start(uint64_t now, const Sample& s) {
        started = last = now; liveAt = 0; session = s.session; pedA = s.pedA; pedB = s.pedB;
        active = true; fading = recovered = false;
    }
    void cancel() { active = fading = recovered = false; }
    float step(uint64_t now, bool valid, bool live) {
        if (!active) return 0.f;
        if (!valid || now < last || now - last > kGapMs || now - started >= kMaxMs) {
            cancel(); return 0.f;
        }
        last = now;
        if (live && !fading) { fading = true; liveAt = now; }
        if (fading) {
            if (!live || now - liveAt >= kHoldMs + kFadeMs) { cancel(); return 0.f; }
            if (now - liveAt <= kHoldMs) return 1.f;
            return 1.f - static_cast<float>(now - liveAt - kHoldMs) / static_cast<float>(kFadeMs);
        }
        return 1.f;
    }
};

struct Experiment {
    Phase phase = Phase::Locked;
    uint64_t last = 0, since = 0, settledAt = 0, shownAt = 0, lastShown = 0, session = 0, pedA = 0, pedB = 0;
    unsigned frames = 0;
    bool sampled = false, stable = false, confirmed = false, disqualified = false, hidden = false;

    void lock() { phase = Phase::Locked; stable = confirmed = disqualified = hidden = false; frames = 0; shownAt = 0; }
    bool same(const Sample& s) const { return session == s.session && pedA == s.pedA && pedB == s.pedB; }
    bool drawing() const { return phase == Phase::Screen || (phase == Phase::Watching && !hidden); }

    Action step(uint64_t now, const Sample& s) {
        bool gap = sampled && (now < last || now - last > kGapMs);
        sampled = true;
        last = now;
        if (!s.enabled || !s.available || gap || (phase != Phase::Locked && !same(s))) {
            bool stopped = phase == Phase::Screen || phase == Phase::Watching || phase == Phase::WaitingChat ||
                           (phase == Phase::Ready && s.dead);
            lock();
            return stopped ? Action::Stopped : Action::None;
        }
        if ((phase == Phase::Locked || phase == Phase::Ready) && s.live && !s.dead) {
            if (!s.eligible) { lock(); return Action::None; }
            if (phase == Phase::Ready) return Action::None;
            if (!stable || !same(s)) {
                session = s.session; pedA = s.pedA; pedB = s.pedB;
                since = now; stable = true;
            } else if (now - since >= kLiveMs) {
                phase = Phase::Ready; stable = false;
            }
            return Action::None;
        }
        if (!s.safe) {
            bool stopped = phase == Phase::Screen || phase == Phase::Watching || phase == Phase::WaitingChat ||
                           (phase == Phase::Ready && s.dead);
            lock();
            return stopped ? Action::Stopped : Action::None;
        }
        if (s.chatOpen) {
            if (phase == Phase::Ready && s.dead && !s.live) {
                phase = Phase::WaitingChat; since = now; disqualified = s.permanent;
                return Action::None;
            }
            if (phase == Phase::WaitingChat && s.dead && !s.live && now - since <= kChatWaitMs) {
                disqualified = disqualified || s.permanent;
                return Action::None;
            }
            bool stopped = phase == Phase::Screen || phase == Phase::Watching || phase == Phase::WaitingChat ||
                           (phase == Phase::Ready && s.dead);
            lock();
            return stopped ? Action::Stopped : Action::None;
        }
        if (phase == Phase::WaitingChat) {
            if (!s.dead || s.live || now - since > kChatWaitMs) {
                lock(); return Action::Stopped;
            }
            phase = Phase::Screen; since = now; stable = confirmed = false; frames = 0;
        }
        if (phase == Phase::Locked) {
            stable = false;
            return Action::None;
        }
        if (phase == Phase::Ready) {
            if (s.live && !s.dead) {
                if (!s.eligible) lock();
                return Action::None;
            }
            if (!s.dead || s.live) { lock(); return Action::None; }
            phase = Phase::Screen; since = now; stable = confirmed = false;
            disqualified = s.permanent; frames = 0;
        }
        if (phase == Phase::Screen) {
            if (!s.dead || s.live || (frames && (now < lastShown || now - lastShown > kGapMs))) {
                lock(); return Action::Stopped;
            }
            if (!frames && now - since >= 2000) { lock(); return Action::Stopped; }
            if (s.permanent) disqualified = true;
            if (!s.eligible || !s.settled) stable = confirmed = false;
            else if (!stable) { stable = true; settledAt = now; }
            else if (now - settledAt >= kDeadMs && now - since <= kSettleMs) confirmed = true;
            if ((!confirmed || disqualified) && now - since >= kSettleMs) { lock(); return Action::Stopped; }
            if (confirmed && frames >= 2 && !disqualified && now - shownAt >= kScreenMs &&
                now - settledAt >= kDeadMs + kScreenMs) {
                phase = Phase::Watching; since = now; stable = false;
                return Action::Resurrect;
            }
            if (now - since >= kSettleMs + kScreenMs + 2000) { lock(); return Action::Stopped; }
        } else if (phase == Phase::Watching) {
            if (!s.eligible || now - since >= kWatchMs || (!s.dead && !s.live) || (s.dead && s.live)) {
                lock(); return Action::Stopped;
            }
            if (s.live) {
                hidden = true;
                if (!stable) { stable = true; shownAt = now; }
                if (now - shownAt >= 1000) { lock(); return Action::Recovered; }
            } else stable = false;
        }
        return Action::None;
    }

    void submitted(uint64_t now) {
        if (phase != Phase::Screen) return;
        if (!frames) shownAt = now;
        lastShown = now;
        ++frames;
    }
};

inline bool fadeContext(const Fade& fade, const Experiment& experiment, Action action, const Sample& s) {
    bool watching = experiment.phase == Phase::Watching;
    bool afterRecovery = fade.recovered && (experiment.phase == Phase::Locked || experiment.phase == Phase::Ready) &&
                         s.live && !s.dead;
    return action != Action::Stopped && s.enabled && s.available && s.safe && !s.chatOpen && s.eligible &&
           s.session == fade.session && s.pedA == fade.pedA && s.pedB == fade.pedB && (watching || afterRecovery);
}

enum class Notice { Preparing, Countdown, Requested, Fallback };
struct Presentation { Notice notice = Notice::Preparing; unsigned seconds = 0; };
inline Presentation presentation(const Experiment& e, uint64_t now) {
    if (e.phase == Phase::Watching) return {Notice::Requested};
    if (e.disqualified) return {Notice::Fallback};
    if (!e.confirmed || !e.frames) return {};
    uint64_t screen = now >= e.shownAt && now - e.shownAt < kScreenMs ? kScreenMs - (now - e.shownAt) : 0;
    uint64_t ground = now >= e.settledAt && now - e.settledAt < kDeadMs + kScreenMs ?
                      kDeadMs + kScreenMs - (now - e.settledAt) : 0;
    uint64_t left = screen > ground ? screen : ground;
    return left ? Presentation{Notice::Countdown, static_cast<unsigned>((left + 999) / 1000)} :
                  Presentation{Notice::Requested};
}
}  // namespace fastrespawn
