// SPDX-License-Identifier: GPL-3.0-or-later
// The game side of the ghost peds (core/ghost.hpp): make a ped, move it, delete it.
//
// The create sequence is Kerosene's vspawn::ped (upstream/src/spawn.cpp, MIT, ACDevkit; the sequence is ViceHook's),
// cut down to the ped, the vehicle and the object and moved onto this repo's logging. Why it is not ViceHook's spawnPed: the game creates entities
// through async natives that need a token of the calling script program's create-task type, and the program is
// found through PengVIn's pv_script_program. Addresses are for game build 1.0.2.1 (PE timestamp 1794606036).
// NOT RUN IN THE GAME YET: Stage 3 step 6 (the ped); the vehicle and the object are ported from Kerosene the same way
// and have not been run here either.
#include <windows.h>
#include <main.h>
#include <natives.h>
#include <vhshim.h>

#include "ghost.hpp"
#include "ghost_spawner.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>

namespace {
constexpr uint32_t kBuild = 1794606036u;
constexpr uint64_t kPinRva = 0x381A110, kUnpinRva = 0x205D410;
constexpr uint64_t kPedTask = 0x50C400F33D4A0D55ull, kCreatePed = 0x84FAC91ED5FE7B56ull;
constexpr uint64_t kVehicleTask = 0xB160382E3F59FF92ull, kCreateVehicle = 0xE964952958DEF7B3ull;
constexpr uint64_t kObjectTask = 0x5A67CA801EB43EC7ull, kCreateObject = 0xB5D931480F975EE7ull;
constexpr int kMaxFrames = 300;

uint64_t g_imgLo = 0, g_imgHi = 0;

bool readable(uint64_t p, size_t n) {
    if (p < 0x10000 || p + n < p) return false;
    MEMORY_BASIC_INFORMATION mi;
    for (uint64_t q = p & ~0xFFFull; q < p + n; q += 0x1000) {
        if (!VirtualQuery(reinterpret_cast<void*>(q), &mi, sizeof(mi)) || mi.State != MEM_COMMIT ||
            (mi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) || !(mi.Protect & 0xEE))
            return false;
    }
    return true;
}
uint64_t rd64(uint64_t p) { return readable(p, 8) ? *reinterpret_cast<uint64_t*>(p) : 0; }
uint32_t rd32(uint64_t p) { return readable(p, 4) ? *reinterpret_cast<uint32_t*>(p) : 0; }

bool imageRange() {
    if (g_imgHi) return true;
    uint64_t base = reinterpret_cast<uint64_t>(getGameBase());
    if (!readable(base, 0x400)) return false;
    uint32_t pe = rd32(base + 0x3C);
    uint32_t size = rd32(base + pe + 0x18 + 0x38);  // OptionalHeader.SizeOfImage
    if (!size) return false;
    g_imgLo = base;
    g_imgHi = base + size;
    return true;
}

// The create-task token of a script program: the record whose type hash matches, in the program's type ranges.
uint32_t tokenFor(uint64_t prog, uint64_t typeHash) {
    static uint64_t cProg = 0, cHash = 0;
    static uint32_t cTok = 0;
    if (prog == cProg && typeHash == cHash) return cTok;
    uint64_t tab = rd64(prog + 0x148);
    uint32_t count = rd32(prog + 0x144);
    for (uint32_t i = 0; i < count && i < 64; ++i) {
        uint64_t e = tab + i * 24ull;
        if (!readable(e, 24)) break;
        uint64_t recs = rd64(rd64(e) + 0x30);
        uint32_t base = rd32(e + 0x10), end = rd32(e + 0x14);
        if (!recs || end <= base || end - base > 200000) continue;
        for (uint32_t first = base; first < end; first += 1024) {
            uint32_t n = std::min<uint32_t>(1024, end - first);
            uint64_t blk = recs + uint64_t(first - base) * 136;
            if (!readable(blk, size_t(n) * 136)) break;
            for (uint32_t t = 0; t < n; ++t)
                if (*reinterpret_cast<uint64_t*>(blk + uint64_t(t) * 136 + 0x10) == typeHash) {
                    cProg = prog, cHash = typeHash, cTok = first + t;
                    return cTok;
                }
        }
    }
    return 0;
}

// Where a strong handle's object is now (the GC moves objects): heap context [block + 0x1470], slots at +0x1610,
// stride at +0x161C, each slot `object | 1 << 56`.
uint64_t resolveStrong(uint32_t handle) {
    uint64_t blk = pv_tls_block();
    uint64_t heap = blk ? rd64(blk + 0x1470) : 0;
    if (!heap) return 0;
    uint64_t slots = rd64(heap + 0x1610);
    uint32_t stride = rd32(heap + 0x161C);
    if (!slots || !stride) return 0;
    return rd64(slots + uint64_t((handle >> 4) & 0xFFFFFF) * stride) & 0x00FFFFFFFFFFFFFFull;
}

// Waits (a frame at a time) for the create task to finish and takes the entity out of it.
template <class Entity>
bool finish(uint64_t task, Entity* out, const char* what, std::string* why) {
    *out = Entity{};
    if (!readable(task, 0x40)) { *why = "the create native returned no task"; return false; }
    uint64_t holder[4] = {};
    reinterpret_cast<void (__fastcall*)(void*, void*)>(g_imgLo + kPinRva)(holder, reinterpret_cast<void*>(task));
    uint32_t handle = uint32_t(holder[0]);
    if (!handle) { *why = "could not hold the task (pin gave no handle)"; return false; }
    for (int frame = 0; frame < kMaxFrames; ++frame) {
        uint64_t at = resolveStrong(handle);
        if (at && readable(at, 0x40)) {
            const uint64_t* q = reinterpret_cast<const uint64_t*>(at);
            if (((q[2] >> 16) & 0xFF) == 5) {
                uint64_t err = q[4], a = q[5], b = q[6];
                reinterpret_cast<void (__fastcall*)(void*, void*)>(g_imgLo + kUnpinRva)(holder, nullptr);  // only once done
                if (err) { *why = "the game refused it"; return false; }
                out->a = a;
                out->b = b;
                if (!out->valid()) { *why = "the task finished with no entity"; return false; }
                return true;
            }
        }
        WAIT(0);
    }
    // A running task must not be released (that corrupted the heap in ViceHook's tests): leave it pinned.
    char line[96];
    std::snprintf(line, sizeof line, "spawn: %s still running after %d frames (left pinned)", what, kMaxFrames);
    logLine(line);
    *why = "not done in time";
    return false;
}

// Our fiber resumes in the same script program every time, and not every program has the create task types. Then the
// create is made in another program's turn, and watched from there: its handle only resolves in that program.
struct Elsewhere {
    enum State { Free, ToCall, Running, Done } state = Free;
    uint64_t type = 0, native = 0, program = 0;
    uint64_t cells[14] = {};
    int count = 0;
    uint64_t holder[4] = {};
    uint64_t a = 0, b = 0;
    const char* error = nullptr;
} g_else;

uint64_t callCreate(uint64_t native, const uint64_t* cells, int count) {
    nativeInit(native);
    for (int i = 0; i < count; ++i) nativePush64(cells[i]);
    return nativeCall()[0];
}

uint32_t ownToken(uint64_t type) {
    const uint64_t program = pv_script_program();
    return program ? tokenFor(program, type) : 0;
}

// The type token is the last cell of every create call.
template <class Entity>
bool create(uint64_t type, uint64_t native, uint64_t* cells, int count, Entity* out, const char* what, std::string* why) {
    *out = Entity{};
    if ((cells[count - 1] = ownToken(type))) return finish(callCreate(native, cells, count), out, what, why);
    for (int frame = 0; frame < kMaxFrames && g_else.state != Elsewhere::Free; ++frame) WAIT(0);
    if (g_else.state != Elsewhere::Free) { *why = "another create is still waiting for a script's turn"; return false; }
    g_else = {};
    g_else.type = type, g_else.native = native, g_else.count = count;
    std::memcpy(g_else.cells, cells, count * sizeof *cells);
    g_else.state = Elsewhere::ToCall;
    for (int frame = 0; frame < kMaxFrames && g_else.state != Elsewhere::Done; ++frame) WAIT(0);
    const Elsewhere r = g_else;
    g_else.state = Elsewhere::Free;  // a task still running stays pinned
    if (r.state == Elsewhere::ToCall) { *why = "no script's turn could make it"; return false; }
    if (r.state == Elsewhere::Running) { *why = "made in another script's turn, not done in time"; return false; }
    if (r.error) { *why = r.error; return false; }
    out->a = r.a;
    out->b = r.b;
    if (!out->valid()) { *why = "the task finished with no entity"; return false; }
    return true;
}

bool createPed(uint64_t key, Vector3 pos, float heading, Ped* out, std::string* why) {
    if (getGameVersion() != kBuild) { *why = "only build 1.0.2.1 is known"; return false; }
    if (!imageRange()) { *why = "game image not found"; return false; }
    // The game's own call: model, position, heading, true, false, true, (unread), per-call u64 (0 works),
    // -15793149, true, two cells {0, managed object} (0, 0 work), type token.
    uint64_t cells[14] = {key, 0, 0, 0, 1, 0, 1, 0, 0, static_cast<uint32_t>(-15793149), 1, 0, 0};
    std::memcpy(&cells[1], &pos, 16);
    std::memcpy(&cells[3], &heading, 4);
    return create(kPedTask, kCreatePed, cells, 14, out, "ped", why);
}

bool createVehicle(uint64_t key, Vector3 pos, float heading, Vehicle* out, std::string* why) {
    if (getGameVersion() != kBuild) { *why = "only build 1.0.2.1 is known"; return false; }
    if (!imageRange()) { *why = "game image not found"; return false; }
    // Kerosene's vspawn::vehicle: model +0x00, -1 at +0x1C, position +0x20, heading +0x30, flags 0x10100 +0x38, -1.0f at
    // +0x54, then the cancel token (0) and the type token.
    uint64_t cells[14] = {key, 0, 0, 0xFFFFFFFF00000000ull};
    std::memcpy(&cells[4], &pos, 12);
    std::memcpy(&cells[6], &heading, 4);
    cells[7] = 0x10100;
    cells[10] = 0xBF80000000000000ull;
    return create(kVehicleTask, kCreateVehicle, cells, 14, out, "vehicle", why);
}

bool createObject(uint64_t key, Vector3 pos, Object* out, std::string* why) {
    if (getGameVersion() != kBuild) { *why = "only build 1.0.2.1 is known"; return false; }
    if (!imageRange()) { *why = "game image not found"; return false; }
    // Kerosene's vspawn::object: model, position, false, true, (unread), false, false, 0, the cancel token, the type token.
    uint64_t cells[11] = {key, 0, 0, 0, 1};
    std::memcpy(&cells[1], &pos, 16);
    return create(kObjectTask, kCreateObject, cells, 11, out, "object", why);
}

Vector3 vec(const vimp_linux::GhostPlace& at) {
    Vector3 v;
    v.x = at.pos[0];
    v.y = at.pos[1];
    v.z = at.pos[2];
    return v;
}

class GameGhosts : public vimp_linux::GhostSpawner {
public:
    bool spawn(uint16_t net, uint64_t model, const vimp_linux::GhostPlace& at) override {
        Ped ped;
        std::string why;
        char line[200];
        if (!createPed(model, vec(at), at.heading, &ped, &why)) {
            std::snprintf(line, sizeof line, "ghost %u: could not make ped 0x%016llX: %s", net,
                          static_cast<unsigned long long>(model), why.c_str());
            logLine(line);
            return false;
        }
        // A new ped is invisible until a script shows it. A ghost only stands where its player is: it is a mission
        // entity (the game keeps it), frozen, calm, unhurtable, and nothing to bump into.
        ENTITY::SET_ENTITY_VISIBLE(ped, TRUE);
        ENTITY::SET_ENTITY_AS_MISSION_ENTITY(ped, TRUE, TRUE);
        ENTITY::FREEZE_ENTITY_POSITION(ped, TRUE);
        ENTITY::SET_ENTITY_INVINCIBLE(ped, TRUE);
        ENTITY::SET_ENTITY_COLLISION(ped, FALSE, FALSE, FALSE);
        PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(ped, TRUE);
        PED::SET_PED_CAN_RAGDOLL(ped, FALSE);
        peds_[net] = ped;
        std::snprintf(line, sizeof line, "ghost %u: made ped for model 0x%016llX at %.1f %.1f %.1f", net,
                      static_cast<unsigned long long>(model), at.pos[0], at.pos[1], at.pos[2]);
        logLine(line);
        return true;
    }

    void place(uint16_t net, const vimp_linux::GhostPlace& at) override {
        const auto it = peds_.find(net);
        if (it == peds_.end()) return;
        ENTITY::SET_ENTITY_COORDS_NO_OFFSET(it->second, vec(at), FALSE, FALSE, FALSE, -1.0f);
        ENTITY::SET_ENTITY_HEADING(it->second, at.heading);
        // Every 10 s: read the ghost back from the game, to see it is there and where it was put.
        const uint64_t now = GetTickCount64();
        uint64_t &last = logged_[net];
        if (now - last >= 10000) {
            last = now;
            const Vector3 c = ENTITY::GET_ENTITY_COORDS(it->second, FALSE);
            char line[200];
            std::snprintf(line, sizeof line, "ghost %u: %s, game has it at %.1f %.1f %.1f heading %.0f, asked %.1f %.1f %.1f heading %.0f",
                          net, ENTITY::DOES_ENTITY_EXIST(it->second) ? "exists" : "GONE", c.x, c.y, c.z,
                          ENTITY::GET_ENTITY_HEADING(it->second), at.pos[0], at.pos[1], at.pos[2], at.heading);
            logLine(line);
        }
    }

    void remove(uint16_t net) override {
        const auto it = peds_.find(net);
        if (it == peds_.end()) return;
        Ped ped = it->second;
        peds_.erase(it);
        logged_.erase(net);
        char line[96];
        if (ped == PLAYER::PLAYER_PED_ID()) return;  // never the player, whatever the bookkeeping says
        if (ENTITY::DOES_ENTITY_EXIST(ped)) {
            ENTITY::SET_ENTITY_AS_MISSION_ENTITY(ped, TRUE, TRUE);
            Ped ref = ped;  // the DELETE_* natives take the address of a reference and clear it
            PED::DELETE_PED(reinterpret_cast<Any>(&ref));
            if (ENTITY::DOES_ENTITY_EXIST(ped)) {
                ref = ped;
                ENTITY::DELETE_ENTITY(reinterpret_cast<Any>(&ref));
            }
        }
        std::snprintf(line, sizeof line, "ghost %u: %s", net, ENTITY::DOES_ENTITY_EXIST(ped) ? "ped kept by the game" : "ped deleted");
        logLine(line);
    }

private:
    std::map<uint16_t, Ped> peds_;
    std::map<uint16_t, uint64_t> logged_;
};
}  // namespace

vimp_linux::GhostSpawner& gameGhosts() {
    static GameGhosts g;
    return g;
}

// ViceHook's spawnPed, spawnVehicle and spawnObject for client/vimp.cpp: the same create sequences, on the script fiber
// that calls them.
extern "C" BOOL spawnPed(uint64_t modelKey, Vector3 pos, float heading, Ped* out) {
    std::string why;
    if (createPed(modelKey, pos, heading, out, &why)) return TRUE;
    char line[200];
    std::snprintf(line, sizeof line, "spawnPed 0x%016llX: %s", static_cast<unsigned long long>(modelKey), why.c_str());
    logLine(line);
    return FALSE;
}

extern "C" BOOL spawnVehicle(uint64_t modelKey, Vector3 pos, float heading, Vehicle* out) {
    std::string why;
    if (createVehicle(modelKey, pos, heading, out, &why)) return TRUE;
    char line[200];
    std::snprintf(line, sizeof line, "spawnVehicle 0x%016llX: %s", static_cast<unsigned long long>(modelKey), why.c_str());
    logLine(line);
    return FALSE;
}

extern "C" BOOL spawnObject(uint64_t modelKey, Vector3 pos, Object* out) {
    std::string why;
    if (createObject(modelKey, pos, out, &why)) return TRUE;
    char line[200];
    std::snprintf(line, sizeof line, "spawnObject 0x%016llX: %s", static_cast<unsigned long long>(modelKey), why.c_str());
    logLine(line);
    return FALSE;
}

extern "C" int vimp_thread_id() {
    __try {
        return vh::invoke<int>(0x9410969FAAADA3CBull);  // GET_ID_OF_THIS_THREAD
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

// Called in every script program's turn (src/host.rs).
extern "C" void vimp_script_turn() {
    if (g_else.state != Elsewhere::ToCall && g_else.state != Elsewhere::Running) return;
    __try {
        const uint64_t program = pv_script_program();
        if (g_else.state == Elsewhere::ToCall) {
            const uint32_t token = program ? tokenFor(program, g_else.type) : 0;
            if (!token) return;
            g_else.state = Elsewhere::Done;  // so a call that faults is not tried again
            g_else.cells[g_else.count - 1] = token;
            const uint64_t task = callCreate(g_else.native, g_else.cells, g_else.count);
            if (readable(task, 0x40))
                reinterpret_cast<void (__fastcall*)(void*, void*)>(g_imgLo + kPinRva)(g_else.holder, reinterpret_cast<void*>(task));
            if (!uint32_t(g_else.holder[0])) { g_else.error = "the game refused it"; return; }
            g_else.program = program;
            g_else.state = Elsewhere::Running;
            return;
        }
        if (program != g_else.program) return;
        const uint64_t at = resolveStrong(uint32_t(g_else.holder[0]));
        if (!at || !readable(at, 0x40)) return;
        const uint64_t* q = reinterpret_cast<const uint64_t*>(at);
        if (((q[2] >> 16) & 0xFF) != 5) return;
        if (q[4]) g_else.error = "the create task failed";
        g_else.a = q[5], g_else.b = q[6];
        reinterpret_cast<void (__fastcall*)(void*, void*)>(g_imgLo + kUnpinRva)(g_else.holder, nullptr);
        g_else.state = Elsewhere::Done;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_else.error = "the create faulted";
        g_else.state = Elsewhere::Done;
    }
}
