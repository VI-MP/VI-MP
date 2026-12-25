// What a player carries and does with their hands, in the game: every weapon they carry, shown on their copy's body
// (loadout_sync), what they do with a gadget (gadget_sync) and pointing (point_sync, point_key). The decisions and the
// nodes are gear.h's (see there for what each does, where it comes from and the nodes' layouts); this is the game side.
// All three are on by default; each one turns off in vimp.ini (=0) or in the settings.
//
// - The loadout is read from our ped's own inventory with weaponsync.h's reads, so it needs a build whose functions
//   match the dump; it is given to a copy with the inventory's own add, one
//   weapon every 200 ms, none put in its hand (the hand is weaponsync.h's). body_weapons=1 (with loadout_sync) then
//   shows the body attach points.
// - Gadgets: binoculars at the eyes go as aiming (vimp.cpp asks binocularsUp() beside IS_PLAYER_FREE_AIMING), so the
//   copy raises them with aim_sync. The flashlight's light and the rod's item state go in the GADGET node.
// - Pointing works offline too (our own character points); the others see it while we are connected.
//
// Included by vimp.cpp inside its namespace, after carry.h. Log lines start "gear:".
#pragma once

#include "pointpose.h"

namespace gearsync {

// ---- guarded calls (no C++ objects in these frames: __try needs none) ----------------------------------------------
int callBoolPed(uint64_t h, Ped p) {  // 1 true, 0 false, -1 faulted
    __try {
        return gta::invoke<BOOL>(h, p) ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

bool weaponObject(Ped p, Entity& out, int point = 0) {
    out = Entity{};
    __try {
        out = gta::invoke<Entity>(gear::kWeaponEntity, p, point);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

int lightRead(Entity o) {
    __try {
        return gta::invoke<BOOL>(gear::kLightOn, o) ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

bool lightWrite(Entity o, bool on) {
    __try {
        gta::invoke<void>(gear::kSetLight, o, on ? TRUE : FALSE);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

uint32_t itemState(Ped p) {
    __try {
        return gta::invoke<uint32_t>(gear::kItemState, p);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

int itemRunning(Ped p) {
    __try {
        return gta::invoke<BOOL>(gear::kItemRunning, p, FALSE) ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

bool setItemState(Ped p, uint32_t state) {
    __try {
        gta::invoke<void>(gear::kSetItemState, p, static_cast<Hash>(state), gear::kItemBlend);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// GET_PED_WEAPON_GUID_AT_ATTACH_POINT (ped, out guid, point, which): read from the exe 2026-12-16, the handler takes an
// out pointer second (the native table types it int) and a bool last that picks one of the point's two slots. The
// mask of points that hold a weapon, for the log (gear: attach points ...): ours against a copy's.
bool guardedGuidAt(Ped p, int point, bool which, bool& has) {
    __try {
        alignas(16) uint8_t guid[32] = {};
        has = gta::invoke<BOOL>(0xA71ADD9A96D61DDEull, p, guid, point, which ? TRUE : FALSE) != 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool attachMask(Ped p, uint32_t& a, uint32_t& b) {
    a = b = 0;
    for (int i = 0; i < gear::kAttachPoints; ++i) {
        bool x = false, y = false;
        if (!guardedGuidAt(p, i, false, x) || !guardedGuidAt(p, i, true, y)) return false;
        if (x) a |= 1u << i;
        if (y) b |= 1u << i;
    }
    return true;
}
std::string maskText(uint32_t m) {
    std::string s;
    for (int i = 0; i < gear::kAttachPoints; ++i)
        if (m & (1u << i)) s += (s.empty() ? "" : ",") + std::to_string(i);
    return s.empty() ? "none" : s;
}

std::string bodyObjects(Ped p);

// Every 30 s, and when ours change: which attach points hold a weapon on us and on each player's copy, so a game shows
// whether a carried weapon is on the body here and missing on the copy (body_weapons).
void attachReport(Ped me, uint64_t now) {
    static uint64_t next = 0;
    static uint32_t lastA = ~0u, lastB = ~0u;
    static bool broken = false;
    static int lines = 0;
    if (broken || !g_cfg.bodyWeapons || lines >= 200) return;
    uint32_t a = 0, b = 0;
    static uint64_t readAt = 0;
    if (now - readAt < 1000) return;
    readAt = now;
    if (!attachMask(me, a, b)) {
        broken = true;
        logf("gear: GET_PED_WEAPON_GUID_AT_ATTACH_POINT failed (guarded): attach points not reported");
        return;
    }
    bool changed = a != lastA || b != lastB;
    if (!changed && now < next) return;
    next = now + 30000;
    lastA = a;
    lastB = b;
    ++lines;
    std::string theirs;
    for (auto& [id, rm] : g_remotes) {
        if (rm.kind != ENTITY_PLAYER || !rm.spawned || rm.stale || !ENTITY::DOES_ENTITY_EXIST(rm.ped)) continue;
        uint32_t ca = 0, cb = 0;
        if (!attachMask(rm.ped, ca, cb)) continue;
        theirs += "; " + rm.name + "'s copy " + maskText(ca) + " / " + maskText(cb) + " (objects: " + bodyObjects(rm.ped) + ")";
    }
    logf("gear: attach points holding a weapon (slot 0 / slot 1): ours %s / %s%s", maskText(a).c_str(), maskText(b).c_str(),
         theirs.c_str());
}

bool showAttachPoint(Ped p, int point) {
    __try {
        gta::invoke<void>(0xA3F368F3981DE533ull, p, point, TRUE);  // _SET_PED_WEAPON_ATTACH_POINT_VISIBILITY
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool requestDict(Hash dict) {
    __try {
        gta::invoke<void>(gear::kRequestDict, dict);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool dictLoaded(Hash dict) {
    __try {
        return gta::invoke<BOOL>(gear::kDictLoaded, dict) != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool playScripted(Ped p, uint8_t* block) {
    __try {
        gta::invoke<void>(gear::kPlayScripted, p, reinterpret_cast<Any>(block));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

int playingAnim(Ped p, Hash dict, Hash clip) {
    __try {
        return gta::invoke<BOOL>(gear::kPlayingAnim, p, dict, clip, 1) ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

bool stopAnim(Ped p, Hash dict, Hash clip) {
    __try {
        gta::invoke<void>(gear::kStopAnim, p, dict, clip, gear::kPointBlendOut);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

struct PointStats {
    uint64_t since = 0;
    unsigned sent = 0, received = 0, applied = 0, errors = 0;
    void report(uint64_t now) {
        if (!since) since = now;
        if (now - since < 60000) return;
        if (sent || received || applied || errors)
            logf("gear: pointing (60 s): sent %u, received %u, copy pose frames applied %u, errors %u",
                 sent, received, applied, errors);
        since = now;
        sent = received = applied = errors = 0;
    }
} g_pointStats;

// Only our own gesture uses the exclusive Lua preview. Bind each copy's
// actual skeleton and fall back to arm IK on unsupported rigs.
struct PointSpine {
    inline static const std::string name = ":vimp/pointing";
    std::unique_ptr<playerbones::CopyPose, playerbones::Unbind> copy;
    pointpose::Chain chain;
    pointpose::Arm arm;
    unsigned token = 0, observed = 0, gestureFrames = 0;
    uint64_t retryAt = 0;

    bool bound() const { return token || copy; }

    void clear() {
        if (token) playerbones::clear(name);
        copy.reset();
        token = observed = 0;
    }

    void begin(Ped ped, bool local, uint64_t now) {
        clear();
        retryAt = now + 2000;
        static bonepreview::Scan rig{};
        rig.tagCount = pointpose::capacity;
        for (int i = 0; i < rig.tagCount; ++i) rig.tags[i] = gear::joaat(pointpose::names[i]);
        if (local) token = playerbones::scan(name, rig);
        else if (playerbones::install()) {
            copy.reset(new playerbones::CopyPose{});
            if (!copy->bind(ped, rig)) copy.reset();
        }
        if (!bound() || !chain.bind(rig)) { clear(); return; }
        bindArm(ped, rig);
    }

    void bindArm(Ped ped, const bonepreview::Scan& rig) {
        // Right upper arm, forearm, hand and opposite upper arm, resolved
        // on this ped. The preview checks the chain before using the ids.
        __try {
            arm = {PED::GET_PED_BONE_INDEX(ped, 46065), PED::GET_PED_BONE_INDEX(ped, 54187),
                   PED::GET_PED_BONE_INDEX(ped, 22798), PED::GET_PED_BONE_INDEX(ped, 37873)};
            if (!arm.bound(rig)) arm = {};
            else arm.bindExtras(rig, PED::GET_PED_BONE_INDEX(ped, 54802), PED::GET_PED_BONE_INDEX(ped, 16747),
                                PED::GET_PED_BONE_INDEX(ped, 16748), PED::GET_PED_BONE_INDEX(ped, 16749),
                                PED::GET_PED_BONE_INDEX(ped, 16731), PED::GET_PED_BONE_INDEX(ped, 16732));
        } __except (EXCEPTION_EXECUTE_HANDLER) { arm = {}; }
    }

    void apply(Ped ped, const gear::Reach& reach) {
        if (!bound()) return;
        bonepreview::Batch edits{};
        chain.pose(reach.twist, edits);
        arm.pose(reach, edits);
        unsigned passes = 0;
        const char* error = nullptr;
        if (copy) error = copy->update(ped, edits, arm, passes);
        else if (!edits.count || !playerbones::previewPose(name, token, edits, passes, arm))
            error = "local preview unavailable";
        if (copy && passes > observed) {
            g_pointStats.applied += passes - observed;
            gestureFrames += passes - observed;
            observed = passes;
        }
        if (error) {
            logf("gear: pointing on %s fell back to arm IK (%s)", copy ? "a copy" : "our ped", error);
            ++g_pointStats.errors;
            clear();
        }
    }
};
PointSpine g_pointSpine;

// Only the arm target is local to this pose. The network still carries the camera's world target.
bool armAt(Ped p, gear::Pointing& point, PointSpine& spine, uint64_t now, bool local) {
    __try {
        Vector3 pos = ENTITY::GET_ENTITY_COORDS(p, FALSE);
        const float h = ENTITY::GET_ENTITY_HEADING(p);
        auto& reach = point.reach;
        reach.face(point.at[0] - pos.x, point.at[1] - pos.y, h, now, spine.bound());
        // Copies already follow the owner's pose. Never steer a walking player.
        if (local && reach.active) {
            const float turn = reach.turn(spine.bound());
            if (turn != 0 && ENTITY::GET_ENTITY_SPEED(p) < 0.1f && !ENTITY::IS_ENTITY_IN_AIR(p) &&
                !pedread::read(p, pedread::State::falling) && !pedread::read(p, pedread::State::climbing) &&
                !pedread::read(p, pedread::State::swimming) && !pedread::read(p, pedread::State::jumping))
                PED::SET_PED_DESIRED_HEADING(p, h + turn);
        }
        auto hand = reach.aim(point.at, pos.x, pos.y, pos.z, h, now, spine.bound(), spine.arm.clavicle != 0);
        spine.apply(p, reach);
        if (spine.bound()) {
            const float gaze = h + std::clamp(reach.facing - reach.twist, -1.28f, 1.28f);
            PED::SET_IK_TARGET(p, 1, Entity{}, -1, vec(pos.x - std::sin(gaze) * 5.f, pos.y + std::cos(gaze) * 5.f,
                               pos.z + .65f + std::sin(reach.pitch) * 4.f), 0, -1, -1);
        }
        // Target mode 2 aligned the extended index finger in the local pointing test.
        vh::invoke<void>(gear::kIkTarget, p, gear::kIkArmRight, Entity{}, -1, vec(hand.x, hand.y, hand.z), 2, 0, 120);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// ---- state --------------------------------------------------------------------------------------------------------
struct Theirs {
    gear::Stow stow;
    gear::Body body;
    gear::Copy gadget;
    bool haveGadget = false;
    gear::Pointing point;
    PointSpine spine;
    Ped pointPed{};
    bool pointWanted = false, pointGaveUp = false;
    float pointAt[3] = {};

    void release() {
        spine.clear();
        point = {};
        pointPed = Ped{};
        pointGaveUp = false;
    }
};
std::map<uint16_t, Theirs> g_theirs;

void forget(uint16_t id) { g_theirs.erase(id); }

void releasePed(Ped ped) {
    for (auto& [id, t] : g_theirs)
        if (t.pointPed == ped) t.release();  // keep POINT for a replacement ped
}

gear::Sender g_loadout;
gear::Use g_useSent;
bool g_useSentOnce = false;
uint64_t g_useReadAt = 0;
gear::PointSender g_pointSent;
gear::Pointing g_myPoint;
bool g_keyHeld = false;
int g_bodyOk = -1;            // _SET_PED_WEAPON_ATTACH_POINT_VISIBILITY: -1 not looked up, 0 not in this game, 1 there
int g_gives = 0, g_giveRefused = 0, g_pointReplays = 0, g_bodyPuts = 0;
bool g_loadoutOffSaid = false, g_driftSaid = false, g_itemSaid = false, g_armFaultSaid = false;

bool loadoutOn() { return true; }
bool gadgetOn() { return true; }
bool pointOn() { return g_cfg.pointKey; }

// ---- the loadout --------------------------------------------------------------------------------------------------
// Our weapons: every item of our inventory this game defines as a weapon (not fists). false: not readable.
bool readCarried(Ped me, std::vector<uint32_t>& out) {
    out.clear();
    if (!wsync::on()) return false;
    uint64_t inv = wsync::inventoryOf(pedId(me));
    if (!inv) return false;
    return wsync::eachItem(inv, [&](uint64_t, uint32_t h) {
        if (arm::normalize(h) && wsync::weaponExists(h)) out.push_back(h);
        return true;
    });
}

std::string hashes(const std::vector<uint32_t>& w) {
    std::string s;
    char b[16];
    for (uint32_t h : w) {
        std::snprintf(b, sizeof b, "%s0x%08X", s.empty() ? "" : " ", h);
        s += b;
    }
    return s.empty() ? "none" : s;
}

void loadoutOurs(Ped me, uint64_t now, bool connected) {
    if (!connected || !g_loadout.due(now)) return;
    std::vector<uint32_t> w;
    bool ok = readCarried(me, w);
    if (!ok && !g_loadoutOffSaid) {
        g_loadoutOffSaid = true;
        logf("gear: our weapons cannot be read (this build's inventory is not the dump's): no LOADOUT sent");
    }
    if (!g_loadout.read(now, ok ? &w : nullptr)) return;
    pushNode(static_cast<uint16_t>(g_myId), gear::NODE_LOADOUT, gear::writeLoadout(g_loadout.last));
    logf("gear: we carry %zu weapons: %s; sent", g_loadout.last.size(), hashes(g_loadout.last).c_str());
}

void loadoutTheirs(uint16_t id, Remote& rm, Theirs& t, uint64_t now) {
    if (!t.stow.gen || !wsync::on()) return;
    uint32_t pid = pedId(rm.ped);
    if (!pid) return;
    t.stow.copyIs(pid);
    uint64_t inv = wsync::inventoryOf(pid);
    if (!inv) return;
    size_t which = 0;
    auto has = [&](size_t i) { return wsync::findItem(inv, t.stow.want[i]) != 0; };
    switch (t.stow.step(now, has, &which)) {
    case gear::Stow::GIVE: {
        uint32_t h = t.stow.want[which];
        bool took = false;
        for (int k = 0; k < 3 && !took; ++k) took = wsync::addWeaponItem(inv, h, arm::kGiveAmmo[k]);
        ++g_gives;
        if (!took) ++g_giveRefused;
        if (csync::often(g_gives) || !took)
            logf("gear: player %u (%s): 0x%08X given to its copy to carry (%s; %d given, %d refused so far)", id, rm.name.c_str(), h,
                 took ? "the inventory took it" : "the inventory refused it", g_gives, g_giveRefused);
        break;
    }
    case gear::Stow::BODY: {
        if (!g_cfg.bodyWeapons) break;
        if (g_bodyOk < 0) {
            g_bodyOk = vimp::gamehost::has_native({0xA3F368F3981DE533ull}) ? 1 : 0;
            if (!g_bodyOk) logf("gear: _SET_PED_WEAPON_ATTACH_POINT_VISIBILITY is not in this game: carried weapons are not shown on the body");
        }
        if (!g_bodyOk) break;
        int made = 0, calls = 0;
        if (g_cfg.bodyPointsAll)
            for (int p = 0; p < gear::kAttachPoints; ++p, ++calls) made += showAttachPoint(rm.ped, p) ? 1 : 0;
        else
            for (int p : gear::kBodyPoints) made += (++calls, showAttachPoint(rm.ped, p) ? 1 : 0);
        uint32_t a = 0, b = 0;
        bool read = attachMask(rm.ped, a, b);
        logf("gear: player %u (%s): its copy's body attach points shown (%d of %d calls made); points holding a weapon: %s / %s", id,
             rm.name.c_str(), made, calls, read ? maskText(a).c_str() : "?", read ? maskText(b).c_str() : "?");
        break;
    }
    case gear::Stow::DONE: {
        int failed = t.stow.failed();
        logf("gear: player %u (%s): its copy carries its %zu weapons%s", id, rm.name.c_str(), t.stow.want.size(),
             failed ? (" but " + std::to_string(failed) + " (the game would not take them)").c_str() : "");
        break;
    }
    default:
        break;
    }
}

// Its carried weapons as objects on its body: one the game would carry at a free point, with no object there, is put
// there the way the game stows one (weaponsync.h). GET_PED_WEAPON_GUID_AT_ATTACH_POINT tells which weapon a point is
// meant for, also with no object on it, so the object itself is asked for.
void bodyTheirs(uint16_t id, Remote& rm, Theirs& t, uint64_t now) {
    if (!g_cfg.bodyWeapons || !wsync::on() || !wsync::bodyOn()) return;
    uint32_t pid = pedId(rm.ped);
    if (!pid) return;
    t.body.holds(pid, rm.arm.shown, now);
    if (t.body.drawnDue(now))
        for (int point : gear::kBackPoints) {
            Entity o;
            if (!weaponObject(rm.ped, o, point) || !o.valid() || ENTITY::IS_ENTITY_VISIBLE(o)) continue;
            static int lines = 0;
            if (wsync::drawStowed(resolveEntity(&o)) && lines < 30)
                logf("gear: player %u (%s): the weapon on its copy's back, point %d: %s%s", id, rm.name.c_str(), point,
                     ENTITY::IS_ENTITY_VISIBLE(o) ? "drawn" : "still hidden", ++lines == 30 ? " (last such line)" : "");
        }
    if (rm.arm.arming || !t.body.due(now)) return;
    uint64_t inv = wsync::inventoryOf(pid), ped = resolveEntity(&rm.ped);
    if (!inv || !ped) return;
    uint32_t taken = 0;
    for (uint32_t w : t.body.order(t.stow.want)) {
        uint64_t item = wsync::findItem(inv, w);
        int point = item ? wsync::bodyPointOf(ped, item) : -1;
        if (!gear::objectPoint(point) || (taken & (1u << point))) continue;
        taken |= 1u << point;
        Entity o;
        if (!weaponObject(rm.ped, o, point) || o.valid()) continue;
        if (!t.body.mayTry(w)) continue;
        bool ok = wsync::putOnBody(pid, item, point);
        if (csync::often(++g_bodyPuts) || !ok)
            logf("gear: player %u (%s): 0x%08X put on its copy's body, point %d: %s (%d so far)", id, rm.name.c_str(), w, point,
                 ok ? "taken" : "refused", g_bodyPuts);
        return;  // one a look
    }
}

// Which body points of a copy have a weapon object, and whether it is drawn ("9 shown, 2 hidden"), for the log.
std::string bodyObjects(Ped p) {
    std::string s;
    for (int point : gear::kObjectPoints) {
        Entity o;
        if (!weaponObject(p, o, point) || !o.valid()) continue;
        s += (s.empty() ? "" : ", ") + std::to_string(point) + (ENTITY::IS_ENTITY_VISIBLE(o) ? " shown" : " hidden");
    }
    return s.empty() ? "none" : s;
}

// ---- gadgets ------------------------------------------------------------------------------------------------------
// Binoculars at the eyes: sent as aiming (vimp.cpp's WEAPON node), so the copy raises them.
bool binocularsUp(Ped me, uint64_t weapon) {
    return gadgetOn() && static_cast<uint32_t>(weapon) == gear::kBinoculars && callBoolPed(gear::kAimRaised, me) == 1;
}

void gadgetOurs(Ped me, uint64_t weapon, uint64_t now, bool connected) {
    if (!connected || now - g_useReadAt < gear::kGadgetReadMs) return;
    g_useReadAt = now;
    gear::Use u;
    u.weapon = static_cast<uint32_t>(weapon);
    if (u.weapon == gear::kFlashlight) {
        Entity o;
        if (weaponObject(me, o) && o.valid()) u.light = lightRead(o) == 1;
    }
    if (u.weapon == gear::kRod) u.itemState = itemState(me);
    u = gear::sendable(u);
    if (g_useSentOnce && u == g_useSent) return;
    pushNode(static_cast<uint16_t>(g_myId), gear::NODE_GADGET, gear::writeGadget(u));
    if (u.weapon || g_useSentOnce)
        logf("gear: our %s: %s%s, item state 0x%08X; sent", gear::gadgetName(u.weapon), u.weapon == gear::kFlashlight ? (u.light ? "lit" : "dark") : "",
             u.weapon == gear::kFlashlight ? "," : "", u.itemState);
    g_useSent = u;
    g_useSentOnce = true;
}

void gadgetTheirs(uint16_t id, Remote& rm, Theirs& t, uint64_t now) {
    if (!t.haveGadget || !t.gadget.due(now)) return;
    t.gadget.checked = now;
    // Only while the copy holds what its player does (weaponsync.h drew it).
    if (arm::normalize(rm.weapon) != t.gadget.want.weapon) return;
    if (t.gadget.want.weapon == gear::kFlashlight) {
        Entity o;
        if (weaponObject(rm.ped, o) && o.valid()) {
            uint64_t key = static_cast<uint64_t>(resolveEntity(&o));
            int set = t.gadget.lightToSet(key);
            if (set < 0 && t.gadget.drifted(key, lightRead(o))) {
                set = t.gadget.want.light ? 1 : 0;
                if (!g_driftSaid) {
                    g_driftSaid = true;
                    logf("gear: the game turned a copy's flashlight back: set again (said once)");
                }
            }
            if (set >= 0 && lightWrite(o, set == 1)) {
                t.gadget.lightSet(key, set == 1);
                logf("gear: player %u (%s): its copy's flashlight %s", id, rm.name.c_str(), set ? "lit" : "put out");
            }
        }
    }
    if (t.gadget.itemPending(now) && itemRunning(rm.ped) == 1 && setItemState(rm.ped, t.gadget.want.itemState)) {
        t.gadget.itemApplied = t.gadget.want.itemState;
        logf("gear: player %u (%s): its copy's %s set to item state 0x%08X", id, rm.name.c_str(), gear::gadgetName(t.gadget.want.weapon),
             t.gadget.want.itemState);
    } else if (t.gadget.itemPending(now) && !g_itemSaid) {
        g_itemSaid = true;
        logf("gear: a copy holding the %s runs no item interaction: its stage (0x%08X) waits (no way is known to start one; said once)",
             gear::gadgetName(t.gadget.want.weapon), t.gadget.want.itemState);
    }
}

// ---- pointing -----------------------------------------------------------------------------------------------------
// One frame of a ped's gesture: asked for, played, kept playing, the arm turned to the spot; stopped when it ends.
// false: given up (its dictionary never loaded).
bool pointStep(Ped ped, gear::Pointing& p, PointSpine& spine, uint64_t model, uint64_t now, const char* who) {
    const bool local = &p == &g_myPoint;
    uint32_t pid = ped.valid() ? pedId(ped) : 0;
    bool loaded = p.dict && dictLoaded(p.dict);
    switch (p.step(now, pid ? pid : 1, loaded)) {
    case gear::Pointing::REQUEST: {
        spine.clear();
        gear::Clip c = gear::pointClip(model, callBoolPed(gear::kIsMale, ped) != 0);
        p.dict = gear::joaat(c.dict);
        p.clip = gear::joaat(c.clip);
        requestDict(p.dict);
        break;
    }
    case gear::Pointing::PLAY: {
        spine.gestureFrames = 0;
        spine.begin(ped, local, now);
        alignas(16) static uint8_t block[gear::kPointBlock];
        gear::pointParams(block, p.dict, p.clip);
        playScripted(ped, block);
        logf("gear: %s points (gesture 0x%08X/0x%08X, %s)", who, p.dict, p.clip,
             spine.bound() ? "joint pose" : "arm IK only");
        break;
    }
    case gear::Pointing::REPLAY_CHECK:
        if (!local && !spine.bound() && now >= spine.retryAt) spine.begin(ped, false, now);
        if (playingAnim(ped, p.dict, p.clip) == 0) {
            alignas(16) static uint8_t block[gear::kPointBlock];
            gear::pointParams(block, p.dict, p.clip);
            playScripted(ped, block);
            if (++g_pointReplays == 1) logf("gear: a pointing gesture stopped playing (a walk order, a weapon): played again (said once)");
        }
        break;
    case gear::Pointing::STOP:
        stopAnim(ped, p.dict, p.clip);
        if (local) logf("gear: we stop pointing");
        else logf("gear: %s stops pointing (%u copy pose frames)", who, spine.gestureFrames);
        break;
    case gear::Pointing::GIVE_UP:
        ++g_pointStats.errors;
        logf("gear: the pointing gesture 0x%08X did not load in 8 s for %s: not played", p.dict, who);
        return false;
    default:
        break;
    }
    if (!p.on) spine.clear();
    if (p.started && p.on && !armAt(ped, p, spine, now, local)) {
        ++g_pointStats.errors;
        spine.clear();
        if (!g_armFaultSaid) logf("gear: pointing pose update faulted (guarded)");
        g_armFaultSaid = true;
    }
    return true;
}

void pointOurs(Ped me, uint64_t now, bool connected) {
    if (!pointOn() && !g_myPoint.on && !g_myPoint.started && !g_pointSent.sentOn) return;
    bool key = pointOn() && gameInFront() && !ui::g_typing && !ui::g_menuOpen && (GetAsyncKeyState(g_cfg.pointKey) & 0x8000) != 0;
    // Pressed while nothing else had the keyboard, held since.
    g_keyHeld = key && (g_keyHeld || (!ui::g_typing && !ui::g_menuOpen));
    int player = gta::invoke<int>(0x26A8372BB81C7A4Full);  // GET_PLAYER_INDEX
    bool may = g_keyHeld && me.valid() && !ENTITY::IS_ENTITY_DEAD(me) && !pedread::read(me, pedread::State::in_any_vehicle) &&
               !pedread::read(me, pedread::State::ragdoll) && !gta::invoke<BOOL>(0xB41E31626C906982ull, player);  // IS_PLAYER_FREE_AIMING
    float at[3] = {};
    if (may) {
        aimPoint(at);
        may = std::isfinite(at[0]) && std::isfinite(at[1]) && std::isfinite(at[2]);
    }
    if (!g_myPoint.on && !may && !g_myPoint.started && !g_pointSent.sentOn) return;
    g_myPoint.on = may;
    std::memcpy(g_myPoint.at, at, 12);
    if (!pointStep(me, g_myPoint, g_pointSpine, modelOf(me), now, "our ped")) g_myPoint.on = false;
    if (connected && g_pointSent.due(g_myPoint.on, at, now)) {
        pushNode(static_cast<uint16_t>(g_myId), gear::NODE_POINT, gear::writePoint(g_myPoint.on, at));
        g_pointSent.sent(g_myPoint.on, at, now);
        ++g_pointStats.sent;
    }
}

void pointTheirs(uint16_t id, Remote& rm, Theirs& t, uint64_t now) {
    bool on = t.pointWanted && !t.pointGaveUp && !rm.vehNet && !rm.dead;
    if (!on && !t.point.asked) return;
    if (!pedOrdersOk(rm.ped) || !pedId(rm.ped)) {
        // A simplified ped may regain its components. Retain its clip and
        // id so step() can still stop the loop if the key was released.
        t.spine.clear();
        t.point.reach = {};
        return;
    }
    t.pointPed = rm.ped;
    t.point.on = on;
    std::memcpy(t.point.at, t.pointAt, 12);
    char who[48];
    std::snprintf(who, sizeof who, "player %u's copy", id);
    if (!pointStep(rm.ped, t.point, t.spine, rm.spawnedModel, now, who)) t.pointGaveUp = true;
}

// ---- nodes, steps -------------------------------------------------------------------------------------------------
// A LOADOUT, GADGET or POINT node from a player. false: not one of these.
bool onNode(uint16_t from, uint8_t node, const std::vector<uint8_t>& d) {
    if (node != gear::NODE_LOADOUT && node != gear::NODE_GADGET && node != gear::NODE_POINT) return false;
    Theirs& t = g_theirs[from];
    if (node == gear::NODE_LOADOUT) {
        std::vector<uint32_t> w;
        if (gear::readLoadout(d, w) && t.stow.set(w))
            logf("gear: player %u carries %zu weapons: %s%s", from, w.size(), hashes(w).c_str(), loadoutOn() ? "" : " (loadout_sync=0: not given)");
    } else if (node == gear::NODE_GADGET) {
        gear::Use u;
        if (gear::readGadget(d, u)) {
            if (!t.haveGadget || u != t.gadget.want)
                if (u.weapon) logf("gear: player %u's %s: %s item state 0x%08X", from, gear::gadgetName(u.weapon), u.light ? "lit," : "", u.itemState);
            t.gadget.set(u, nowMs());
            t.haveGadget = true;
        }
    } else {
        bool on = false;
        float at[3] = {};
        if (gear::readPoint(d, on, at)) {
            ++g_pointStats.received;
            if (on != t.pointWanted) t.pointGaveUp = false;
            t.pointWanted = on;
            if (on) std::memcpy(t.pointAt, at, 12);
        } else ++g_pointStats.errors;
    }
    return true;
}

// Each frame: ours read and sent, theirs shown. `weapon` is what our WEAPON node says we hold (its item hash).
void step(Ped me, uint64_t weapon, uint64_t now) {
    bool connected = g_myId >= 0;
    if (loadoutOn()) loadoutOurs(me, now, connected);
    if (gadgetOn()) gadgetOurs(me, weapon, now, connected);
    pointOurs(me, now, connected);
    g_pointStats.report(now);
    if (loadoutOn()) attachReport(me, now);
    for (auto it = g_theirs.begin(); it != g_theirs.end();) {
        auto r = g_remotes.find(it->first);
        if (r == g_remotes.end()) {  // the player left (or is out of range): what it sent comes again with it
            it = g_theirs.erase(it);
            continue;
        }
        Remote& rm = r->second;
        bool here = rm.kind == ENTITY_PLAYER && rm.spawned && !rm.stale && !rm.left && ENTITY::DOES_ENTITY_EXIST(rm.ped);
        if (here) {
            if (loadoutOn() && !rm.dead) loadoutTheirs(it->first, rm, it->second, now);
            if (loadoutOn() && !rm.dead && !rm.vehNet) bodyTheirs(it->first, rm, it->second, now);
            if (gadgetOn() && !rm.dead && !rm.vehNet) gadgetTheirs(it->first, rm, it->second, now);
            pointTheirs(it->first, rm, it->second, now);
        } else it->second.release();
        ++it;
    }
}

// After WELCOME: ours goes again to the new server, theirs comes again.
void hello() {
    g_loadout.reset();
    g_useSent = gear::Use{};
    g_useSentOnce = false;
    g_pointSent.reset();
    g_theirs.clear();
}

}  // namespace gearsync
