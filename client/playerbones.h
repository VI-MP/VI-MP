// Only the script thread resolves handles and talks to Lua.
#pragma once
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
Scan rig{};
Batch batch{};
bool failed = false;
std::atomic<void*> eyeState{nullptr};
Scan eyeRig{};
Batch eyeEdits{};
void* eyeActor=nullptr;
constexpr int remoteLimit=24;
std::atomic<void*> remoteStates[remoteLimit]{};
struct RemoteRig {
    SRWLOCK lock=SRWLOCK_INIT;
    int count=0, slots=0;
    Batch edits{};
    int slot[face::rigTagsCount]{}, parents[face::rigTagsCount]{}, parentSlot[face::rigTagsCount]{};
};
RemoteRig remoteRigs[remoteLimit];
std::atomic<unsigned> remoteCount{0};
void detachRemote(int index) {
    auto& lock = remoteRigs[index].lock;
    AcquireSRWLockExclusive(&lock);
    if (remoteStates[index].exchange(nullptr)) --remoteCount;
    ReleaseSRWLockExclusive(&lock);
}

int parent(void* state, int id) {
    return reinterpret_cast<int (*)(void*, int)>(base + 0x04DA5A50)(state, id);
}
bool resolve(void*& ped, void*& state, Entity e=pedread::local_ped()) {
    if (!e.valid() || !PED::IS_PED_HUMAN(e)) return false;
    __try {
        ped = reinterpret_cast<void* (*)(const void*)>(base + 0x0526E340)(&e);
        if (!ped) return false;
        state = reinterpret_cast<void* (*)(void*)>(base + 0x04E258A0)(ped);
        return state != nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool sample(void* state, void* ped, Scan* out, const RemoteRig* remote=nullptr) {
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
        Change changes[maxEdits+face::rigTagsCount];
        int used=0;
        if(remote) {
            if(count!=remote->count || n!=remote->slots || remote->edits.count>face::rigTagsCount) return false;
            for(int i=0;i<remote->edits.count;++i){
                const auto& edit=remote->edits.rows[i];
                if(map[edit.bone]!=remote->slot[i] || parent(state,edit.bone)!=remote->parents[i] ||
                    map[remote->parents[i]]!=remote->parentSlot[i] ||
                    !stage(changes[used],data+12*remote->slot[i],edit)) return false;
                ++used;
            }
        }
        for (int pass=0; !remote && pass<2; ++pass) {
            if ((pass ? eyeState.load() : active.load())!=state) continue;
            const auto& mapping=pass ? eyeRig : rig;
            const auto& edits=pass ? eyeEdits : batch;
            if (count!=mapping.count || n!=mapping.slots) return false;
            for (int i=0; i<edits.count; ++i) {
                const auto& e=edits.rows[i];
                const auto& b=mapping.bones[e.bone];
                if (map[e.bone]!=b.slot || parent(state,e.bone)!=b.parent ||
                    map[b.parent]!=mapping.bones[b.parent].slot) return false;
                float* dest=data+12*b.slot;
                bool skip=false;
                if(pass) for(int j=0;j<used;++j) if(changes[j].dest==dest) skip=true;
                if(skip) continue;
                if(used>=maxEdits+face::rigTagsCount || !stage(changes[used],dest,e)) return false;
                ++used;
            }
        }
        __try {
            write(changes, used, false);
            reinterpret_cast<void (*)(void*)>(base + 0x04DA4DB0)(state);
        } __finally {
            write(changes, used, true);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
uintptr_t evaluate(void* state, float* frame, uint8_t* records, uintptr_t defaults) {
    auto result = original(state, frame, records, defaults);
    if (!state) return result;
    if (state!=active.load() && state!=eyeState.load()) {
        if (!remoteCount.load()) return result;
        for (int i=0; i<remoteLimit; ++i) {
            if (remoteStates[i].load()!=state) continue;
            auto& row=remoteRigs[i];
            if (!TryAcquireSRWLockExclusive(&row.lock)) break;
            if (remoteStates[i].load()==state && !sample(state,nullptr,nullptr,&row)) {
                remoteStates[i].store(nullptr);
                --remoteCount;
            }
            ReleaseSRWLockExclusive(&row.lock);
            break;
        }
        return result;
    }
    if (TryAcquireSRWLockExclusive(&gate)) {
        if (active.load()==state && GetTickCount64()>=expiry) active.store(nullptr);
        const bool previewing=active.load()==state;
        if (previewing || eyeState.load()==state) {
            if(sample(state,nullptr,nullptr)) {
                if(previewing) ++frames;
            } else {
                if(previewing) { failed=true; active.store(nullptr); }
                if(eyeState.load()==state) eyeState.store(nullptr);
            }
        }
        ReleaseSRWLockExclusive(&gate);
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
bool bindRemote(int index,Entity entity,uintptr_t actor,const face::Shape& shape) {
    void *p=nullptr,*state=nullptr;
    if(!install() || !resolve(p,state,entity) || reinterpret_cast<uintptr_t>(p)!=actor) {
        detachRemote(index);
        return false;
    }
    auto& target=remoteRigs[index];
    if(remoteStates[index].load()==state) return true;
    detachRemote(index);
    static_assert(face::rigTagsCount <= maxTags && face::rigTagsCount <= maxEdits);
    static Scan scan{};
    scan.tagCount=face::rigTagsCount;
    for(int i=0;i<scan.tagCount;++i) scan.tags[i]=gear::joaat(face::rigTags[i]);
    Batch edits{};
    if(!sample(state,p,&scan) || !face::eyeBatch(scan,face::eyeOffset(shape),edits,&shape) ||
       edits.count>face::rigTagsCount) return false;
    AcquireSRWLockExclusive(&target.lock);
    target.count=scan.count;
    target.slots=scan.slots;
    target.edits=edits;
    for(int i=0;i<edits.count;++i){
        auto& b=scan.bones[edits.rows[i].bone];
        target.slot[i]=b.slot;
        target.parents[i]=b.parent;
        target.parentSlot[i]=scan.bones[b.parent].slot;
    }
    remoteStates[index].store(state);
    ++remoteCount;
    ReleaseSRWLockExclusive(&target.lock);
    return true;
}
void clearEyes() {
    AcquireSRWLockExclusive(&gate);
    eyeState.store(nullptr);
    eyeActor=nullptr;
    ReleaseSRWLockExclusive(&gate);
}
bool bindEyes(uintptr_t actor,const face::Shape& shape) {
    auto offset=face::eyeOffset(shape);
    if (std::all_of(shape.begin()+face::features,shape.end(),[](float v){return v==0;}) && !offset.outward && !offset.up && !offset.forward && !offset.scale) {
        if (eyeState.load()) clearEyes();
        return true;
    }
    void *p, *s;
    if (!install() || !resolve(p,s) || reinterpret_cast<uintptr_t>(p)!=actor) {
        clearEyes();
        return false;
    }
    if (eyeState.load()!=s || eyeActor!=p) {
        clearEyes();
        eyeRig.tagCount=face::rigTagsCount;
        for(int i=0;i<eyeRig.tagCount;++i) eyeRig.tags[i]=gear::joaat(face::rigTags[i]);
        if (!sample(s,p,&eyeRig)) return false;
    }
    Batch next{};
    if (!face::eyeBatch(eyeRig,offset,next,&shape)) { clearEyes(); return false; }
    AcquireSRWLockExclusive(&gate);
    eyeEdits=next;
    eyeActor=p;
    eyeState.store(s);
    ReleaseSRWLockExclusive(&gate);
    return true;
}
void setEyes(uintptr_t actor,const face::Shape& shape) {
    static ULONGLONG retryAt=0;
    static uintptr_t missing=0;
    auto now=GetTickCount64();
    if (missing==actor && now<retryAt) return;
    if (bindEyes(actor,shape)) {
        missing=0;
        return;
    }
    if (missing!=actor) logf("face: eye rig unavailable, keeping the skin adjustments and retrying");
    missing=actor;
    retryAt=now+1500;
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
    void* eyes=eyeState.load();
    if (!skeleton && !eyes) return;
    void *p=nullptr, *s=nullptr;
    bool validActor=resolve(p,s);
    if (eyes && (!validActor || p!=eyeActor || s!=eyes)) clearEyes();
    if (skeleton && (GetTickCount64() >= lease || !validActor || p != owner || s != skeleton)) clear(resource);
}
unsigned scan(const std::string& name, Scan& out) {
    tick();
    if ((skeleton && name != resource) || !install()) return 0;
    clear(name);
    void *p, *s;
    if (!resolve(p,s) || !sample(s,p,&out)) return 0;
    resource = name;
    rig = out;
    skeleton = s;
    owner = p;
    frames = 0;
    failed = false;
    lease = GetTickCount64()+60000;
    if (++generation == 0) ++generation;
    return generation;
}
bool preview(const std::string& name, unsigned token, const Batch& next, unsigned& passes) {
    tick();
    if (!skeleton || name != resource || token != generation || (next.count && !valid(rig,next))) return false;
    AcquireSRWLockExclusive(&gate);
    batch = next;
    passes = frames;
    lease = GetTickCount64()+60000;
    expiry = GetTickCount64()+3500;
    bool ok = !failed;
    active.store(ok && next.count ? skeleton : nullptr);
    ReleaseSRWLockExclusive(&gate);
    return ok;
}
void shutdown() {
    for(auto& state:remoteStates) state.store(nullptr);
    eyeState.store(nullptr);
    active.store(nullptr);
    if (original) MH_DisableHook(reinterpret_cast<void*>(base+evalRva));
}
}
