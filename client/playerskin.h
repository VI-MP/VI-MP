// Local player only, script thread. Adapted from Modmee skin.inc (GPL-3.0-or-later).
#pragma once
namespace playerskin {
using playerface::base;
using playerface::ptr;
struct Site {
    uintptr_t rva;
    std::initializer_list<uint8_t> bytes;
};
bool site_ok(const Site& site) {
    uint8_t bytes[32]{};
    return site.bytes.size() <= sizeof bytes && readBytes(base + site.rva, bytes, site.bytes.size()) &&
           !memcmp(bytes, site.bytes.begin(), site.bytes.size());
}
template <class T> bool rd(uintptr_t at, T& value) { return at >= 65536 && readBytes(at, &value, sizeof value); }
bool readable(uintptr_t at, size_t size) {
    MEMORY_BASIC_INFORMATION m{};
    return at >= 65536 && VirtualQuery(reinterpret_cast<void*>(at), &m, sizeof m) && m.State == MEM_COMMIT &&
           !(m.Protect & (PAGE_NOACCESS | PAGE_GUARD)) && m.RegionSize >= size &&
           at - reinterpret_cast<uintptr_t>(m.BaseAddress) <= m.RegionSize - size;
}
constexpr int zones[] = {0, 1, 2, 4};
const Site S_SK_SORT{
    0x027BF6C0,
    {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81, 0xec, 0x78, 0x07, 0x00, 0x00}};
const Site S_SK_FIND{0x00ECA500,
                     {0x44, 0x8b, 0x05, 0x69, 0xbe, 0xb0, 0x09, 0x45, 0x85, 0xc0, 0x74, 0x29, 0x89, 0xc8, 0x31, 0xd2}};
const Site S_SK_ALLOC16{
    0x04F97130, {0xba, 0x10, 0x00, 0x00, 0x00, 0xe9, 0x36, 0x50, 0xe0, 0xff}};
constexpr uintptr_t RVA_SK_BUCKETS = 0x0A9D6368, RVA_SK_NBUCKETS = 0x0A9D6370, RVA_SK_COUNT = 0x0A9D6378,
                    RVA_SK_RECORDS = 0x0A9D7548;
constexpr size_t SK_PRE = 0x58, SK_REF = 0x80, SK_LAY = 0x60, SK_MAT = 0xB0;
constexpr int SK_ZONES = 5;
constexpr int SK_KINDS = 2;
constexpr int SK_N = SK_ZONES * SK_KINDS;
constexpr int SK_SLOT = 13;
constexpr float SK_DMEL = 0.5f;
constexpr uint32_t SK_TEMPLATE = 0xA4EEE66A;
struct SkBlock {
    uintptr_t rec_base;
    uint32_t hash[SK_N];
    uint32_t lay_hash[SK_N], mat_hash[SK_N];
    uint32_t placed;
    uint32_t pad[3];
    uintptr_t pre[SK_N];
    alignas(16) uint8_t ref[SK_N][SK_REF];
    alignas(16) uint8_t lay[SK_N][SK_LAY];
    alignas(16) uint8_t mat[SK_N][SK_MAT];
    alignas(16) uint8_t area[16];
};
constexpr size_t SK_BLOCK_BYTES = 0x10000;
SkBlock* g_skb = nullptr;

struct SkList {
    uint32_t cap, count;
    uint32_t* data;
};
uintptr_t sk_find(uint32_t h) {
    __try {
        return reinterpret_cast<uintptr_t (*)(uint32_t)>(base + S_SK_FIND.rva)(h);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}
SkBlock* sk_block_alloc(uintptr_t records) {
    MEMORY_BASIC_INFORMATION mbi{};
    uintptr_t a = (records + 0x100000 + 0xFFFF) & ~uintptr_t(0xFFFF);
    const uintptr_t limit = records + uintptr_t(0x58) * 0xFFFF0000ull;
    for (int n = 0; n < 200000 && a < limit; ++n) {
        if (!VirtualQuery(reinterpret_cast<const void*>(a), &mbi, sizeof mbi)) return nullptr;
        const uintptr_t rb = reinterpret_cast<uintptr_t>(mbi.BaseAddress), re = rb + mbi.RegionSize;
        if (mbi.State == MEM_FREE) {
            const uintptr_t s = (std::max(a, rb) + 0xFFFF) & ~uintptr_t(0xFFFF);
            if (s + SK_BLOCK_BYTES <= re)
                if (void* p = VirtualAlloc(reinterpret_cast<void*>(s), SK_BLOCK_BYTES, MEM_COMMIT | MEM_RESERVE,
                                           PAGE_READWRITE))
                    return static_cast<SkBlock*>(p);
        }
        if (re <= a) break;
        a = re;
    }
    return nullptr;
}
uint32_t sk_name(const char* what, int i) {
    char b[64];
    snprintf(b, sizeof b, "vimp_local_skin_%s_%d", what, i);
    return joaatName(std::string(b));
}
uintptr_t sk_game_alloc(size_t n)
{
    __try {
        return reinterpret_cast<uintptr_t (*)(size_t)>(base + S_SK_ALLOC16.rva)(n);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

bool insertNode(uintptr_t address, uintptr_t head, uintptr_t node, uint32_t name, uint32_t index) {
    __try {
        *reinterpret_cast<uint32_t*>(node) = name;
        *reinterpret_cast<uint32_t*>(node + 4) = index;
        *reinterpret_cast<uintptr_t*>(node + 8) = head;
        if (InterlockedCompareExchangePointer(reinterpret_cast<void* volatile*>(address), reinterpret_cast<void*>(node),
                                              reinterpret_cast<void*>(head)) != reinterpret_cast<void*>(head))
            return false;
        InterlockedIncrement(reinterpret_cast<volatile LONG*>(base + RVA_SK_COUNT));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool catalog() {
    auto& block = g_skb;
    uintptr_t records = 0, buckets = 0;
    uint32_t nb = 0;
    if (!rd(base + RVA_SK_RECORDS, records) || !rd(base + RVA_SK_BUCKETS, buckets) || !rd(base + RVA_SK_NBUCKETS, nb) ||
        records < 65536 || buckets < 65536 || !nb || nb > 0x100000 || (records & 7) || (buckets & 7))
        return false;
    if (block && block->placed) {
        if (block->rec_base != records) return false;
        for (int z : zones)
            for (int i : {2 * z, 2 * z + 1})
                if (sk_find(block->hash[i]) != block->pre[i]) return false;
        return true;
    }
    const uintptr_t tp = sk_find(SK_TEMPLATE);
    if (!tp || !readable(tp, SK_PRE)) return false;
    int8_t slots[29];
    uintptr_t refs = 0;
    if (!readBytes(tp + 0x18, slots, sizeof slots) || slots[12] < 0 || !rd(tp + 0x40, refs) ||
        !readable(refs + size_t(slots[12]) * SK_REF, SK_REF))
        return false;
    const uintptr_t tref = refs + size_t(slots[12]) * SK_REF;
    uintptr_t tlay = 0, tmat = 0;
    if (!rd(tref + 0x60, tlay) || !readable(tlay, SK_LAY) || !rd(tlay + 0x40, tmat) || !readable(tmat, SK_MAT))
        return false;

    if (!block) block = sk_block_alloc(records);
    if (!block) return false;
    SkBlock& B = *block;
    B.rec_base = records;
    const auto offset = (reinterpret_cast<uintptr_t>(B.area) - records + SK_PRE - 1) / SK_PRE;
    auto first = records + offset * SK_PRE;
    if (offset + SK_N > UINT32_MAX || first + SK_N * SK_PRE > reinterpret_cast<uintptr_t>(block) + SK_BLOCK_BYTES)
        return false;
    for (int z : zones)
        for (int kind = 0; kind < SK_KINDS; ++kind) {
            const int i = z * SK_KINDS + kind;
            B.pre[i] = first + size_t(i) * SK_PRE;
            B.hash[i] = sk_name(kind ? "light" : "dark", z);
            B.lay_hash[i] = sk_name(kind ? "light_layer" : "dark_layer", z);
            B.mat_hash[i] = sk_name(kind ? "light_mat" : "dark_mat", z);
            uint8_t* m = B.mat[i];
            uint8_t* l = B.lay[i];
            uint8_t* f = B.ref[i];
            auto* p = reinterpret_cast<uint8_t*>(B.pre[i]);
            if (!readBytes(tmat, m, SK_MAT) || !readBytes(tlay, l, SK_LAY) || !readBytes(tref, f, SK_REF) ||
                !readBytes(tp, p, SK_PRE))
                return false;
            for (int t = 0; t < 3; ++t) {
                memset(m + t * 0x10, 0, 8);
                m[t * 0x10 + 8] = 0;
            }
            const float flush = 0.f;
            const float dmel = kind ? -SK_DMEL : SK_DMEL, zero = 0.f, one = 1.f;
            memcpy(m + 0x74, &B.mat_hash[i], 4);
            memcpy(m + 0x78, &one, 4);
            memcpy(m + 0x7C, &zero, 4);
            memcpy(m + 0x80, &dmel, 4);
            memcpy(m + 0x84, &zero, 4);
            memcpy(m + 0x88, &flush, 4);
            memcpy(m + 0xA0, &one, 4);
            m[0xA8] = 4;
            memset(l + 0x00, 0, 8);
            l[0x08] = 0;
            const uintptr_t mp = reinterpret_cast<uintptr_t>(m);
            memcpy(l + 0x40, &mp, 8);
            memcpy(l + 0x48, &B.lay_hash[i], 4);
            memcpy(l + 0x4C, &B.mat_hash[i], 4);
            memcpy(l + 0x50, &one, 4);
            l[0x5C] = 4;
            l[0x5D] = static_cast<uint8_t>(z);
            memset(f + 0x18, 0, 8);
            f[0x20] = 0;
            const uintptr_t lp = reinterpret_cast<uintptr_t>(l);
            memcpy(f + 0x60, &lp, 8);
            memcpy(f + 0x68, &B.lay_hash[i], 4);
            memcpy(f + 0x6C, &one, 4);
            const uint8_t slot = SK_SLOT;
            f[0x74] = slot;
            f[0x75] = 1;
            memset(p + 0x18, 0xFF, 29);
            p[0x18 + slot] = 0;
            const uint32_t one_u = 1;
            memcpy(p + 0x38, &one_u, 4);
            memcpy(p + 0x3C, &one_u, 4);
            const uintptr_t fp = reinterpret_cast<uintptr_t>(f);
            memcpy(p + 0x40, &fp, 8);
            memcpy(p + 0x48, &B.hash[i], 4);
            p[0x50] = static_cast<uint8_t>(z);
        }

    for (int z : zones)
        for (int i : {2 * z, 2 * z + 1})
            if (sk_find(B.hash[i])) return false;
    B.placed = 1;
    for (int z : zones)
        for (int i : {2 * z, 2 * z + 1}) {
            const auto address = buckets + size_t(B.hash[i] % nb) * 8;
            uintptr_t head = 0;
            if (!rd(address, head)) return false;
            const auto node = sk_game_alloc(16);
            if (!node) return false;
            if (!insertNode(address, head, node, B.hash[i], static_cast<uint32_t>(offset + i))) return false;
            if (sk_find(B.hash[i]) != B.pre[i]) return false;
        }
    return true;
}
using SkSortFn = void (*)(SkList*, SkList*, SkList*, SkList*, uint64_t, uint64_t, uintptr_t*);
bool sk_call_sort(SkList* g, SkList* gp, SkList* p, SkList* o, uint64_t tex, uint64_t model, uintptr_t* out) {
    __try {
        reinterpret_cast<SkSortFn>(base + S_SK_SORT.rva)(g, gp, p, o, tex, model, out);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
uint64_t sk_tex_of(uintptr_t ent, uintptr_t h, uintptr_t app) {
    uint32_t want_n = 0;
    if (!rd(app + 0x2BC, want_n) || want_n > 4096) return 0;
    auto ok = [&](uint64_t tex) -> bool {
        uint32_t n = 0;
        uintptr_t d = 0;
        return tex > 0x10000 && rd(tex + 4, n) && n == want_n && rd(tex + 8, d) &&
               (!n || (d > 0x10000 && readable(d, size_t(n) * 4)));
    };
    uintptr_t c[3] = {};
    if (readBytes((app + 0x317) & ~uintptr_t(0xF), c, sizeof c) && c[0] == app && c[1] == ent && c[2] > 0x10000 &&
        ok(c[2] + 0x240))
        return c[2] + 0x240;
    if (readBytes((h + 0x9E7) & ~uintptr_t(0xF), c, sizeof c) && c[0] == h && c[1] == ent && c[2] > 0x10000 &&
        ok(c[2] + 0x240))
        return c[2] + 0x240;
    return 0;
}

using Stacks = std::array<uintptr_t, 5>;
struct View {
    uintptr_t ped = 0, handler = 0, app = 0;
    uint64_t model = 0;
    Stacks stacks{};
    bool get(Entity me = pedread::local_ped()) {
        ped = playerface::actor(me);
        handler = ptr(ped, 0x28);
        app = ptr(handler, 0x150);
        uint8_t stage = 0;
        model = ptr(ptr(ped, 0x20), 0x60);
        return app >= 65536 && model && rd(app + 0x3a2, stage) && (stage & 2) && rd(app + 0x220, stacks);
    }
    bool sameSkin(const View& v) const {
        if (!same(v)) return false;
        for (int z : zones)
            if (stacks[z] != v.stacks[z]) return false;
        return true;
    }
    bool same(const View& v) const { return ped == v.ped && handler == v.handler && app == v.app && model == v.model; }
};
bool exchange(uintptr_t app, int z, uintptr_t from, uintptr_t to) {
    auto slot = reinterpret_cast<void* volatile*>(app + 0x220 + z * 8);
    __try {
        return InterlockedCompareExchangePointer(slot, reinterpret_cast<void*>(to), reinterpret_cast<void*>(from)) ==
               reinterpret_cast<void*>(from);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool publish(const View& view, const Stacks& out) {
    for (int z : zones) {
        if (exchange(view.app, z, view.stacks[z], out[z])) continue;
        for (int prior : zones) {
            if (prior == z) break;
            exchange(view.app, prior, out[prior], view.stacks[prior]);
        }
        return false;
    }
    return true;
}
bool countOf(uintptr_t stack, int& count) {
    return stack >= 65536 && rd(stack + 0x1d0, count) && count >= 0 && count <= 29;
}
bool hasTone(const Stacks& stacks, int tone, const SkBlock& bank) {
    for (int z : zones) {
        int n = 0;
        if (!countOf(stacks[z], n)) return false;
        bool found = false;
        for (int i = 0; i < n; ++i) {
            auto entry = stacks[z] + 16 * i;
            if (ptr(entry, 0) != bank.pre[2 * z + (tone < 0)]) continue;
            float opacity = 0;
            if (!rd(entry + 8, opacity) || !std::isfinite(opacity) || std::abs(opacity * 100 - std::abs(tone)) > 0.51f)
                return false;
            found = true;
            break;
        }
        if (!found) return false;
    }
    return true;
}
struct Layers {
    static constexpr uint32_t limit = 4 * (29 + 1);
    uint32_t names[limit]{}, levels[limit]{}, n = 0;
    void add(uint32_t name, uint32_t level) {
        names[n] = name;
        levels[n++] = level;
    }
    bool prepare(const Stacks& original, int tone, const SkBlock& bank) {
        for (int z : zones)
            add(bank.hash[2 * z + (tone < 0)], std::abs(tone));
        for (int z : zones) {
            auto s = original[z];
            if (!s) continue;
            int count = 0;
            if (!countOf(s, count)) return false;
            uint32_t tint[29]{}, nt = 0;
            bool pigment[29]{};
            for (int i = 0; i < count; ++i) {
                auto p = ptr(s + 16 * i, 0);
                uint32_t hash = 0;
                float opacity = 0;
                int8_t slots[29]{};
                if (p < 65536 || !rd(p + 0x48, hash) || !hash || !rd(s + i * 16 + 8, opacity) ||
                    !std::isfinite(opacity) || !rd(p + 0x18, slots))
                    return false;
                for (auto preset : bank.pre)
                    if (p == preset) return false;
                bool only = true, color = false, tan = false;
                for (int j = 0; j < 29; ++j) {
                    if (slots[j] < 0) continue;
                    if (j < 12 || j > 14) {
                        only = false;
                        break;
                    }
                    color = true;
                    auto refs = ptr(p, 0x40);
                    if (!refs) return false;
                    auto mat = ptr(ptr(refs + slots[j] * SK_REF, 0x60), 0x40);
                    float shifts[2]{};
                    if (!mat) continue;
                    if (!rd(mat + 0x80, shifts)) return false;
                    tan = tan || shifts[0] != 0 || shifts[1] != 0;
                }
                if (only && color) {
                    pigment[n] = tan;
                    tint[nt++] = n;
                }
                add(hash, static_cast<uint32_t>(std::lround(std::clamp(opacity, 0.f, 1.f) * 100)));
            }
            if (nt >= 3)
                for (uint32_t i = 1; i < nt; ++i)
                    for (uint32_t j = i; j > 0; --j) {
                        auto a = tint[j - 1], b = tint[j];
                        if (pigment[a] != pigment[b] ? pigment[a] : levels[a] >= levels[b]) break;
                        std::swap(names[a], names[b]);
                        std::swap(levels[a], levels[b]);
                        std::swap(pigment[a], pigment[b]);
                    }
        }
        return true;
    }
    bool build(const View& view, uintptr_t tex, Stacks& out) {
        for (uint32_t i = 0; i < n; ++i)
            if (!sk_find(names[i])) return false;
        uint32_t grp[4]{}, gp[4]{};
        SkList p{limit, n, names}, op{limit, n, levels}, g{4, 0, grp}, go{4, 0, gp};
        return sk_call_sort(&g, &go, &p, &op, tex, view.model, out.data());
    }
};
template <bool cacheTones> struct Session {
    View active{};
    Stacks original{};
    std::array<Stacks, cacheTones ? 201 : 1> cache{};
    int applied = 0;
    int failures = 0;
    void restore(Entity me=pedread::local_ped()) {
        View now;
        if (now.get(me) && active.same(now))
            for (int z : zones)
                if (active.stacks[z] != original[z] && now.stacks[z] == active.stacks[z])
                    exchange(now.app, z, active.stacks[z], original[z]);
        applied = 0;
    }
    void observe(const View& v) {
        if (active.sameSkin(v)) return;
        const bool sameApp = active.same(v);
        for (int z : zones)
            if (!sameApp || active.stacks[z] != v.stacks[z]) original[z] = v.stacks[z];
        active = v;
        applied = 0;
        cache = {};
        failures = 0;
    }
    const char* apply(int tone,Entity me=pedread::local_ped()) {
        View v;
        if (!v.get(me)) return "appearance";
        observe(v);
        if (applied == tone) return nullptr;
        if (failures >= 3) return "layers";
        if (!site_ok(S_SK_SORT) || !site_ok(S_SK_FIND) || !site_ok(S_SK_ALLOC16)) return "build";
        if (!catalog()) return "presets";
        auto& next = cache[cacheTones ? 100 + tone : 0];
        if (!hasTone(next, tone, *g_skb)) {
            Layers layers{};
            if (!layers.prepare(original, tone, *g_skb)) return "layers";
            static SkList empty{};
            uint32_t textures = 0;
            if (!rd(v.app + 0x2bc, textures)) return "textures";
            auto tex =
                textures && layers.n > 4 ? sk_tex_of(v.ped, v.handler, v.app) : reinterpret_cast<uintptr_t>(&empty);
            if (!tex) return "textures";
            next = {};
            ++failures;
            if (!layers.build(v, tex, next) || !hasTone(next, tone, *g_skb)) {
                next = {};
                return "layers";
            }
        }
        View now;
        if (!now.get(me) || !now.sameSkin(v) || !publish(now, next)) return "stale";
        active = v;
        for (int z : zones)
            active.stacks[z] = next[z];
        failures = 0;
        applied = tone;
        return nullptr;
    }
};
Session<true> session{};
std::string owner;
int desired = 0;
uint64_t retryAt = 0, nextChange = 0;
unsigned retries = 0;
void clear(const std::string& name) {
    if (owner != name || owner.empty()) return;
    session.restore();
    session = {};
    owner.clear();
    desired = 0;
    nextChange = retryAt = retries = 0;
}
const char* set(const std::string& name, int tone) {
    if (tone < -100 || tone > 100) return "tone";
    if (!owner.empty() && owner != name) return "busy";
    if (!tone) {
        clear(name);
        return nullptr;
    }
    if (!playerface::supported()) return "build";
    auto now = GetTickCount64();
    if (now < nextChange && tone != desired) return "busy";
    if (!owner.empty() && playerface::actor(pedread::local_ped()) != session.active.ped) clear(name);
    nextChange = now + 80;
    if (auto error = session.apply(tone)) return error;
    owner = name;
    desired = tone;
    retryAt = retries = 0;
    return nullptr;
}
void tick(Entity me) {
    if (owner.empty()) return;
    View v;
    if (!v.get(me)) return;
    if (v.ped != session.active.ped) {
        if (playerface::actor(pedread::local_ped()) != session.active.ped) clear(owner);
        return;
    }
    if (!session.active.sameSkin(v)) {
        session.observe(v);
        retryAt = retries = 0;
    }
    if (session.applied == desired || session.failures >= 3) return;
    const auto now = GetTickCount64();
    if (now < retryAt) return;
    if (session.apply(desired)) {
        if (retries < 8)
            ++retries;
        else
            retryAt = now + 500;
    } else
        retryAt = retries = 0;
}
}
