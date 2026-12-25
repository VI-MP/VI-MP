// Local pose preview and pointing. VI Emotes / VISE skeleton research, see docs/ENGINE-ADDRESSES.md.
// Only the script thread resolves handles and talks to Lua.
#pragma once
#include "pointpose.h"
namespace playerbones {
using namespace bonepreview;
uintptr_t base = 0;
using Eval = uintptr_t (*)(void*, float*, uint8_t*, uintptr_t);
Eval original = nullptr;
constexpr uintptr_t evalRva = 0x04DA5740;
SRWLOCK gate = SRWLOCK_INIT;
std::atomic<void*> active{nullptr};
void* skeleton = nullptr;
void* owner = nullptr;
std::string resource;
unsigned generation = 0, frames = 0;
ULONGLONG lease = 0, expiry = 0;
struct Pose {
    Scan rig{};
    Batch batch{};
    pointpose::Arm arm{};
};
Pose local{};
bool failed = false;

int parent(void* state, int id) {
    return reinterpret_cast<int (*)(void*, int)>(base + 0x04DA5A50)(state, id);
}
bool resolve(Entity e, void*& ped, void*& state) {
    __try {
        if (!e.valid() || !PED::IS_PED_HUMAN(e)) return false;
        ped = reinterpret_cast<void* (*)(const void*)>(base + 0x0526E340)(&e);
        if (!ped) return false;
        state = reinterpret_cast<void* (*)(void*)>(base + 0x04E258A0)(ped);
        return state != nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool sample(void* state, void* ped, Scan* out, const Pose& pose) {
    __try {
        auto raw = static_cast<uint8_t*>(state);
        auto data = *reinterpret_cast<float**>(raw);
        int n = *reinterpret_cast<int*>(raw + 0x1d8), count = *reinterpret_cast<int*>(raw + 0x1d4);
        if (!data || n < 1 || n > maxSlots || count < 1 || count > maxBones) return false;
        auto map = reinterpret_cast<int16_t*>(data + 12*(2*n+1));
        if (out) {
            out->count = count;
            out->slots = n;
            for (int i = 0; i < count; ++i) {
                auto& b = out->bones[i];
                b.slot = -1;
                if (map[i] < 0 || map[i] >= n) continue;
                const float* q = data + 12*(n+1+map[i]);
                if (!unit(q) || !std::isfinite(q[4]+q[5]+q[6])) continue;
                b.slot = map[i];
                b.parent = parent(state, i);
                memcpy(b.rotation, q, sizeof b.rotation);
                memcpy(b.position, q+4, sizeof b.position);
            }
            for (int j = 0; j < out->tagCount; ++j) {
                int id = reinterpret_cast<int (*)(void*, uint32_t)>(base + 0x04BEA240)(ped, out->tags[j]);
                out->indices[j] = id >= 0 && id < count && out->bones[id].slot >= 0 ? id : -1;
            }
            return true;
        }
        const auto& rig = pose.rig;
        const auto& batch = pose.batch;
        if (count != rig.count || n != rig.slots) return false;
        // The elbow's bend plane changes as the game solves arm IK. Use the
        // current object transforms here, before staging any local edits.
        Edit extra[3]{};
        int total = batch.count;
        const auto& a = pose.arm;
        if ((a.strength > 0 || a.clearance > 0 || a.base) && total + 3 <= maxEdits && a.bound(rig) &&
            map[a.shoulder] == rig.bones[a.shoulder].slot && map[a.wrist] == rig.bones[a.wrist].slot &&
            map[a.elbow] == rig.bones[a.elbow].slot && map[a.other] == rig.bones[a.other].slot) {
            const float* object = data + 12 * (n + 1);
            auto position = [&](int id) -> const float* {
                if (id <= 0 || id >= count || map[id] <= 0 || map[id] >= n || map[id] != rig.bones[id].slot)
                    return nullptr;
                return object + 12*map[id];
            };
            if (a.solve(object + 12*map[a.shoulder], object + 12*map[a.elbow],
                        object + 12*map[a.wrist], object + 12*map[a.other], extra,
                        position(a.base), position(a.tip), position(a.knuckle), position(a.indexJoint)))
                total += extra[2].bone ? 3 : 2;
        }
        Change changes[maxEdits];
        for (int i = 0; i < total; ++i) {
            const auto& e = i < batch.count ? batch.rows[i] : extra[i - batch.count];
            const auto& b = rig.bones[e.bone];
            if (i >= batch.count) {
                for (int j = 0; j < i; ++j) if (changes[j].dest == data + 12*b.slot) return false;
            }
            if (map[e.bone] != b.slot || parent(state, e.bone) != b.parent ||
                map[b.parent] != rig.bones[b.parent].slot || !stage(changes[i], data+12*b.slot, e)) return false;
        }
        __try {
            write(changes, total, false);
            reinterpret_cast<void (*)(void*)>(base + 0x04DA4DB0)(state);
        } __finally {
            write(changes, total, true);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// A copy never borrows the player's Lua preview. Only pointing copies have a
// scan. Readers hold the index lock until the pose has been applied, so a
// stream-out cannot free the scan underneath an animation worker.
struct CopyPose;
std::shared_mutex indexLock;
std::map<void*, CopyPose*> copies;
std::atomic<bool> haveCopies{false};
struct CopyPose {
    Pose pose;
    void *ped = nullptr, *state = nullptr;
    SRWLOCK lock = SRWLOCK_INIT;
    unsigned passes = 0;
    ULONGLONG until = 0;
    bool fault = false;

    bool bind(Ped p, Scan& out) {
        void* s;
        if (p == PLAYER::PLAYER_PED_ID() || !resolve(p, ped, s) || s == skeleton ||
            !sample(s, ped, &out, pose)) return false;
        pose.rig = out;
        std::unique_lock guard(indexLock);
        if (!copies.emplace(s, this).second) return false;
        state = s;
        haveCopies.store(true);
        return true;
    }

    // Return a diagnostic to the script thread. Workers never write to the log.
    const char* update(Ped p, const Batch& next, const pointpose::Arm& arm, unsigned& applied) {
        void *ptr, *s;
        if (!resolve(p, ptr, s)) return "ped unavailable";
        if (ptr != ped || s != state) return "skeleton replaced";
        if (!valid(pose.rig, next)) return "invalid joint batch";
        AcquireSRWLockExclusive(&lock);
        pose.batch = next;
        pose.arm = arm;
        applied = passes;
        until = GetTickCount64() + 350;
        const bool ok = !fault;
        ReleaseSRWLockExclusive(&lock);
        return ok ? nullptr : "pose evaluation failed";
    }

    void apply() {
        if (!TryAcquireSRWLockExclusive(&lock)) return;
        if (!fault && GetTickCount64() < until) {
            if (sample(state, nullptr, nullptr, pose)) ++passes;
            else fault = true;
        }
        ReleaseSRWLockExclusive(&lock);
    }
};

// Drain readers before the object's lifetime ends, including on map erase.
struct Unbind {
    void operator()(CopyPose* copy) const {
        if (copy->state) {
            std::unique_lock guard(indexLock);
            copies.erase(copy->state);
            haveCopies.store(!copies.empty());
        }
        delete copy;
    }
};

uintptr_t evaluate(void* state, float* frame, uint8_t* records, uintptr_t defaults) {
    auto result = original(state, frame, records, defaults);
    if (state && active.load() == state && TryAcquireSRWLockExclusive(&gate)) {
        if (active.load() == state) {
            if (GetTickCount64() >= expiry) active.store(nullptr);
            else if (sample(state, nullptr, nullptr, local)) ++frames;
            else { failed = true; active.store(nullptr); }
        }
        ReleaseSRWLockExclusive(&gate);
    } else if (state && haveCopies.load()) {
        std::shared_lock guard(indexLock, std::try_to_lock);
        if (guard) {
            const auto it = copies.find(state);
            if (it != copies.end()) it->second->apply();
        }
    }
    return result;
}
bool install() {
    if (original) return true;
    base = reinterpret_cast<uintptr_t>(vimp::host::gameBase());
    if (!base || ::vimp::gamehost::runtime_info().game_build_stamp() != 1794606036u) return false;
    struct Check { uintptr_t offset; uint8_t bytes[10]; };
    static constexpr Check checks[] = {
        {0x0526E340u, {0x56, 0x48, 0x83, 0xEC, 0x20, 0xE8, 0x86, 0x8F, 0x1C, 0xFB}},
        {0x04E258A0u, {0x56, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x89, 0xCE, 0xE8, 0x43}},
        {0x04BEA240u, {0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x48, 0x85, 0xC9, 0x74}},
        {0x04DA5A50u, {0x4C, 0x8B, 0x41, 0x18, 0x8B, 0x81, 0xD0, 0x01, 0x00, 0x00}},
        {0x04DA4DB0, {0x56,0x57,0x48,0x83,0xec,0x28,0x8b,0x81,0xd4,0x01}},
        {evalRva, {0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x56,0x57}}
    };
    for (auto& c : checks) {
        uint8_t bytes[10];
        if (!readBytes(base+c.offset, bytes, sizeof bytes) || memcmp(bytes,c.bytes,sizeof bytes)) return false;
    }
    auto status = MH_Initialize();
    if (status != MH_OK && status != MH_ERROR_ALREADY_INITIALIZED) return false;
    auto target = reinterpret_cast<void*>(base+evalRva);
    if (MH_CreateHook(target, reinterpret_cast<void*>(&evaluate), reinterpret_cast<void**>(&original)) != MH_OK) return false;
    if (MH_EnableHook(target) == MH_OK) return true;
    MH_RemoveHook(target);
    original = nullptr;
    return false;
}
void clear(const std::string& name) {
    if (resource != name) return;
    AcquireSRWLockExclusive(&gate);
    active.store(nullptr);
    skeleton = owner = nullptr;
    ReleaseSRWLockExclusive(&gate);
    resource.clear();
}
void tick() {
    if (!skeleton) return;
    void *p, *s;
    if (GetTickCount64() >= lease || !resolve(PLAYER::PLAYER_PED_ID(),p,s) || p != owner || s != skeleton) clear(resource);
}
unsigned scan(const std::string& name, Scan& out) {
    tick();
    if ((skeleton && name != resource) || !install()) return 0;
    clear(name);
    void *p, *s;
    if (!resolve(PLAYER::PLAYER_PED_ID(),p,s) || !sample(s,p,&out,local)) return 0;
    resource = name;
    local.rig = out;
    skeleton = s;
    owner = p;
    frames = 0;
    failed = false;
    lease = GetTickCount64()+60000;
    if (++generation == 0) ++generation;
    return generation;
}
bool previewPose(const std::string& name, unsigned token, const Batch& next, unsigned& passes,
                 const pointpose::Arm& arm) {
    tick();
    if (!skeleton || name != resource || token != generation || (next.count && !valid(local.rig,next))) return false;
    AcquireSRWLockExclusive(&gate);
    local.batch = next;
    local.arm = arm;
    passes = frames;
    lease = GetTickCount64()+60000;
    expiry = GetTickCount64()+3500;
    bool ok = !failed;
    active.store(ok && next.count ? skeleton : nullptr);
    ReleaseSRWLockExclusive(&gate);
    return ok;
}
bool preview(const std::string& name, unsigned token, const Batch& next, unsigned& passes) {
    return previewPose(name, token, next, passes, {});
}
void shutdown() {
    active.store(nullptr);
    if (original) MH_DisableHook(reinterpret_cast<void*>(base+evalRva));
}
}
