// Included after the client UI and game-script helpers.
#pragma once
#include "fastrespawn.h"

namespace fastrespawn_client {
fastrespawn::Experiment g_experiment;
fastrespawn::Fade g_fade;

struct DeathSignals {
    bool loading = false, ped = false, dead = false, dying = false, fatal = false, ragdoll = false;
    bool playerDead = false, playing = false, camera = false;
    bool fadedIn = false, fadingOut = false, fadingIn = false, fadedOut = false;
    int health = -1;
};

bool nativesAvailable() {
    __try {
        const uint64_t ids[] = {
            0x6F9A64F38E2B40A7ull, 0xD1F0E9882BD42914ull, 0x18AFB44582A4E077ull,
            0x158C3F087DC97878ull, 0x7736AFC7CCE82124ull, 0xA912A57F27C6BAF8ull,
            0x98670C68D163C034ull, 0x93551A734004CA67ull, 0xB7CB1BED799F158Eull,
            0x0430B50DC8065BD9ull, 0x184772FFFD0C6410ull, 0x005D10DBF313339Cull,
            0x20D007B80AB8D37Full, 0xA7E3A4AAB81B1688ull, 0x26A8372BB81C7A4Full,
            0x74639FCA8E43717Cull, 0x6471F11FF69D8A77ull, 0xE2DA35F466854298ull,
            0xB68DFF497791C813ull, 0x5ACC207E04945AEFull, 0x5F709C16F2C4A451ull,
            0x53BB98DC221A3EDAull, 0x0E3B205C046D5EFDull
        };
        for (auto id : ids) if (!nativeExists(id)) return false;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool readDeathSignals(Ped& me, DeathSignals& s) {
    __try {
        me = PLAYER::PLAYER_PED_ID();
        s.loading = DLC::GET_IS_LOADING_SCREEN_ACTIVE() != 0;
        if (s.loading) return true;
        int player = PLAYER::GET_PLAYER_INDEX();
        if (player < 0) return false;
        s.playerDead = PLAYER::IS_PLAYER_DEAD(player) != 0;
        s.playing = PLAYER::IS_PLAYER_PLAYING(player) != 0;
        s.camera = CAM::IS_GAMEPLAY_CAM_RENDERING() != 0;
        s.fadedIn = CAM::IS_SCREEN_FADED_IN() != 0;
        s.fadingOut = CAM::IS_SCREEN_FADING_OUT() != 0;
        s.fadingIn = CAM::IS_SCREEN_FADING_IN() != 0;
        s.fadedOut = CAM::IS_SCREEN_FADED_OUT() != 0;
        s.ped = me.valid() && ENTITY::DOES_ENTITY_EXIST(me);
        if (!s.ped) return true;
        s.dead = ENTITY::IS_ENTITY_DEAD(me) != 0;
        s.dying = PED::IS_PED_DEAD_OR_DYING(me, TRUE) != 0;
        s.fatal = PED::IS_PED_FATALLY_INJURED(me) != 0;
        s.ragdoll = PED::IS_PED_RAGDOLL(me) != 0;
        s.health = ENTITY::GET_ENTITY_HEALTH(me);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool resurrect(Ped me) {
    __try { PED::RESURRECT_PED(me); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

enum Reason : uint32_t {
    Connection = 1u << 0, Conflict = 1u << 1, NativeMissing = 1u << 2, PedMissing = 1u << 3,
    SignalFailed = 1u << 4, Loading = 1u << 5, Window = 1u << 6, Camera = 1u << 7,
    Fade = 1u << 8, Pause = 1u << 9, Menu = 1u << 10, Chat = 1u << 11, Console = 1u << 12,
    NuiFocus = 1u << 13, NuiPage = 1u << 14, PersonalPage = 1u << 15, Vehicle = 1u << 16,
    Air = 1u << 17, Water = 1u << 18, Falling = 1u << 19, Ground = 1u << 20, EnvironmentFailed = 1u << 21,
    StartupCover = 1u << 22, Ragdoll = 1u << 23, PolicyOff = 1u << 24
};

bool environment(Ped me, bool ragdoll, bool& settled, uint32_t& reasons) {
    __try {
        bool vehicle = PED::IS_PED_IN_ANY_VEHICLE(me, FALSE, FALSE, FALSE) != 0;
        bool air = ENTITY::IS_ENTITY_IN_AIR(me) != 0;
        float speed = ENTITY::GET_ENTITY_SPEED(me);
        float height = ENTITY::GET_ENTITY_HEIGHT_ABOVE_GROUND(me, FALSE);
        bool water = ENTITY::IS_ENTITY_IN_WATER(me) != 0;
        bool falling = PED::IS_PED_FALLING(me) != 0;
        auto state = fastrespawn::classifyEnvironment(vehicle, air, water, falling, ragdoll, speed, height);
        settled = state.settled;
        if (vehicle) reasons |= Vehicle;
        if (air) reasons |= Air;
        if (water) reasons |= Water;
        if (falling) reasons |= Falling;
        if (ragdoll) reasons |= Ragdoll;
        if (state.permanent && !vehicle && !water) reasons |= EnvironmentFailed;
        if (!settled) reasons |= Ground;
        return state.eligible;
    } __except (EXCEPTION_EXECUTE_HANDLER) { reasons |= EnvironmentFailed; return false; }
}

fastrespawn::Sample sample(bool enabled, Ped& me, uint64_t now) {
    fastrespawn::Sample s;
    s.enabled = enabled;
    if (!enabled) return s;
    if (g_myId < 0 || !g_lastFromServer || now < g_lastFromServer || now - g_lastFromServer > 3000 ||
        g_lost.lostSince || g_lost.dropped) { s.reasons |= Connection; return s; }
    if (!nativesAvailable()) {
        s.reasons |= NativeMissing; return s;
    }
    DeathSignals d;
    if (!readDeathSignals(me, d)) { s.reasons |= SignalFailed; return s; }
    s.available = d.ped && !d.loading;
    if (d.loading) { s.reasons |= Loading; return s; }
    if (!d.ped) { s.reasons |= PedMissing; return s; }
    s.session = g_session; s.pedA = me.a; s.pedB = me.b;
    respawntry::State life{d.ped && !d.loading, d.dead, d.playerDead, d.playing,
                           d.fadedIn && !d.fadingIn && !d.fadingOut && !d.fadedOut, d.camera, d.health};
    s.dead = respawntry::dead(life) && d.dying && d.fatal;
    s.live = respawntry::live(life) && !d.dying && !d.fatal;
    RECT rect{};
    const bool window = ui::g_game && GetForegroundWindow() == ui::g_game && !IsIconic(ui::g_game) &&
                        GetClientRect(ui::g_game, &rect) && rect.right > 100 && rect.bottom > 100;
    if (!window) s.reasons |= Window;
    if (!life.camera) s.reasons |= Camera;
    if (!life.visible) s.reasons |= Fade;
    if (pausekeep::menuUp()) s.reasons |= Pause;
    if (ui::g_menuOpen) s.reasons |= Menu;
    s.chatOpen = ui::g_typing;
    if (s.chatOpen) s.reasons |= Chat;
    if (console::g_open) s.reasons |= Console;
    if (nui::focused()) s.reasons |= NuiFocus;
    if (nui::hasAnyPage()) s.reasons |= NuiPage;
    if (nui::hasPersonal()) s.reasons |= PersonalPage;
    if (!ui::g_joinScreenDone || !g_refused.empty()) s.reasons |= StartupCover;
    constexpr uint32_t displayReasons = Window | Camera | Fade | Pause | Menu | Console | NuiFocus | NuiPage | PersonalPage | StartupCover;
    s.safe = !(s.reasons & displayReasons);
    s.eligible = environment(me, d.ragdoll, s.settled, s.reasons);
    s.permanent = (s.reasons & (Vehicle | Water | EnvironmentFailed)) != 0;
    return s;
}

void draw(uint64_t now) {
    auto state = fastrespawn::presentation(g_experiment, now);
    kit::RecoveryView view;
    switch (state.notice) {
    case fastrespawn::Notice::Countdown:
        view.detail = "Respawn in " + std::to_string(state.seconds) + " s";
        break;
    case fastrespawn::Notice::Requested:
        view.title = "RESPAWNING"; view.detail = "Returning to the world";
        break;
    case fastrespawn::Notice::Fallback:
        view.detail = "Leaving recovery to the game";
        view.fallback = true;
        break;
    default: break;
    }
    kit::recovery(view);
}

void frame() {
    const bool consent = g_cfg.fastRespawn;
    const auto policy = fastrespawn::policy(consent, scripts::serverConvar("vimp_fast_respawn"));
    static auto previousPolicy = fastrespawn::Policy::Off;
    if (policy != previousPolicy) {
        logf("fast respawn: %s", policy == fastrespawn::Policy::Death ? "server enabled experimental recovery at death location" :
             policy == fastrespawn::Policy::Invalid ? "invalid vimp_fast_respawn: expected off or death; no automatic recovery" :
             "server disabled automatic recovery");
        previousPolicy = policy;
    }
    const bool enabled = policy == fastrespawn::Policy::Death;
    uint64_t now = nowMs();
    Ped me;
    auto s = sample(enabled, me, now);
    if (!enabled) s.reasons |= PolicyOff;
    static bool first = true, wasAvailable = false;
    if (enabled && (first || wasAvailable != s.available)) {
        logf("fast respawn: %s", s.available ? "player and required natives available" :
             "not ready: player, connection, native or conflicting experiment unavailable");
    }
    first = !enabled;
    wasAvailable = s.available;
    auto action = g_experiment.step(now, s);
    if (action == fastrespawn::Action::Stopped)
        logf("fast respawn: stopped; no further native calls for this death");
    else if (action == fastrespawn::Action::Recovered)
        logf("fast respawn: live signals stable; actual control not verified");
    if (g_experiment.drawing()) {
        draw(now);
        g_experiment.submitted(now);
    }
    if (action == fastrespawn::Action::Resurrect) {
        Ped current;
        const uint64_t before = nowMs();
        const auto check = sample(fastrespawn::policy(consent, scripts::serverConvar("vimp_fast_respawn")) ==
                                  fastrespawn::Policy::Death, current, before);
        if (before < now || before - now > fastrespawn::kGapMs || !check.available || !check.safe || check.chatOpen ||
            !check.eligible || !check.settled || !check.dead || check.live || !g_experiment.same(check)) {
            g_experiment.lock();
            g_fade.cancel();
            logf("fast respawn: final guard failed; no native call");
            return;
        }
        logf("fast respawn: one RESURRECT_PED call after screen submissions; control not verified");
        if (!resurrect(current)) {
            g_experiment.lock();
            g_fade.cancel();
            logf("fast respawn: native raised a guarded exception; no retry");
        } else {
            g_fade.start(now, check);
        }
    }
    if (action == fastrespawn::Action::Recovered && g_fade.active) g_fade.recovered = true;
    const bool fadeValid = fastrespawn::fadeContext(g_fade, g_experiment, action, s);
    float alpha = g_fade.step(now, fadeValid, s.live && !s.dead);
    if (alpha > 0.f) kit::rect(0, 0, static_cast<float>(kit::W), static_cast<float>(kit::H), 0x000000, alpha);
}
}  // namespace fastrespawn_client
