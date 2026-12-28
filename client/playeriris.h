#pragma once
namespace playeriris {
constexpr uint32_t male = 0x90355D25u, female = 0x9B098D4Eu, slot = 0xEA24B45Eu, worn = 0x44E21C90u;
struct Color {
    uint32_t choice, local, stock;
    uint64_t diffuse;
};
constexpr Color colors[] = {
    {0x7E8E71E1u, 0x8AB6E7FCu, male, 0x794f6d1c8c269f94ULL},
    {0x04211AAAu, 0xAE3C924Cu, male, 0x047a0ccd9ec53d59ULL},
    {0xD7C7CDBAu, 0x800BDB65u, male, 0x307eedd0f1687fbcULL},
    {0x5021A2F8u, 0x6DB45D3Cu, male, 0x39e23c8d94a8e2a1ULL},
    {0x3DD313ABu, 0x65922543u, male, 0x8bd44f831a9c0af5ULL},
    {0x7939191Bu, 0xA139DA4Fu, male, 0xbee188857a5fbf11ULL},
    {0xCD0B9B15u, 0x49C93D33u, female, 0x794f6d1c8c269f94ULL},
    {0x50E5EC51u, 0xF36BDD5Fu, female, 0x047a0ccd9ec53d59ULL},
    {0xE56F0FF0u, 0xEEE38BC9u, female, 0x39e23c8d94a8e2a1ULL},
    {0x13D3D1C8u, 0x7B8A88B6u, female, 0x8bd44f831a9c0af5ULL},
    {0x4F8AEBF2u, 0xDEC6CBD5u, female, 0xf4840ef42714d070ULL},
};
const Color* choice(uint32_t id) {
    for (auto& c : colors)
        if (c.choice == id) return &c;
    return nullptr;
}
uint32_t plain(uint32_t id) {
    for (auto& c : colors)
        if (c.local == id) return c.stock;
    return id;
}
uint32_t applyTo(uint32_t item, uint32_t previous, uint32_t next) {
    if (previous && item == previous) item = plain(previous);
    return next && item == plain(next) ? next : item;
}
struct Record {
    uint32_t id, parent, capacity, count;
    uintptr_t states;
    uint32_t category;
    uint8_t fields[0x58 - 28];
};
struct State {
    uint32_t name, flags;
    uint64_t drawable, diffuse, normal, material;
    uint8_t fields[0xb8 - 40];
};
static_assert(sizeof(Record) == 0x58 && sizeof(State) == 0xb8);
struct Kit {
    alignas(16) Record row{};
    uint8_t padding[8]{};
    alignas(16) State variants[8]{};
};
struct Catalog {
    uintptr_t rows = 0, groups = 0;
    uint32_t count = 0, size = 0;
    template <class T> static bool get(uintptr_t p, T& value) {
        return p >= 65536 && readBytes(p, &value, sizeof value);
    }
    bool open(uintptr_t base) {
        uintptr_t p = 0;
        uint8_t ready = 0;
        return get(base + 0xab566c0, p) && p && get(p + 0x28, ready) && ready == 1 && get(p + 0xc, count) && count &&
               count <= 1000000 && get(p + 0x10, rows) && rows && get(p + 0x18, size) && size && size <= 200000 &&
               !(size & (size - 1)) && get(p + 0x20, groups) && groups;
    }
    bool lookup(uint32_t id, Record& row) const {
        row = {};
        for (uint32_t i = 0; i < size; ++i) {
            uint8_t group[0xd0];
            const uint32_t index = ((id >> 7) + i) & (size - 1);
            if (!get(groups + sizeof(group) * index, group)) return false;
            bool available = false;
            for (int j = 0; j < 16; ++j) {
                if (group[j] >= 128) available = true;
                if (group[j] != (id & 127)) continue;
                uint32_t pair[2];
                memcpy(pair, group + 16 + j * 12, sizeof pair);
                if (pair[0] != id) continue;
                return pair[1] < count && get(rows + sizeof(Record) * pair[1], row) && row.id == id;
            }
            if (available) return true;
        }
        return false;
    }
};
struct Source {
    uint32_t item;
    uint64_t drawable, diffuse;
};
constexpr Source maleSources[] = {
    {0x7E8E71E1u, 0xe764076cbee4bc35ULL, 0x794f6d1c8c269f94ULL},
    {0x9AB7318Cu, 0x0752677a234b3987ULL, 0x242b967b64e4e425ULL},
};
constexpr Source femaleSource{female, 0x8b77064d77daeedcULL, 0x429453b7a2eb9980ULL};

template <class Lookup> bool prepareFrom(const Color& c, Kit& kit, Lookup lookup, const Source& src) {
    const uint64_t model = src.drawable, original = src.diffuse;
    uint32_t id = src.item;
    for (int depth = 0; id && depth < 6; ++depth) {
        Record r{};
        if (!lookup(id, r) || r.id != id || r.category != slot || r.count > 8 || r.count > r.capacity) return false;
        if (!depth) kit.row = r;
        if (r.count && (!r.states || !readBytes(r.states, kit.variants, r.count * sizeof(State)))) return false;
        int found = -1;
        for (unsigned j = 0; j < r.count; ++j) {
            auto& v = kit.variants[j];
            if (v.name == worn && v.drawable) {
                if (found >= 0 || v.drawable != model || v.diffuse != original) return false;
                found = int(j);
            }
        }
        if (found < 0) {
            id = r.parent;
            continue;
        }
        for (unsigned j = 0; j < r.count; ++j) {
            auto& variant = kit.variants[j];
            if (variant.drawable != model || variant.diffuse != original) continue;
            variant.diffuse = c.diffuse;
        }
        kit.row.id = c.local;
        kit.row.count = kit.row.capacity = r.count;
        kit.row.states = reinterpret_cast<uintptr_t>(kit.variants);
        return true;
    }
    return false;
}
template <class Lookup> bool prepare(const Color& c, Kit& kit, Lookup lookup, const Source*& selected) {
    if (c.stock == female) return prepareFrom(c, kit, lookup, femaleSource);
    if (selected) return prepareFrom(c, kit, lookup, *selected);
    for (const auto& src : maleSources) {
        if (!prepareFrom(c, kit, lookup, src)) continue;
        selected = &src;
        return true;
    }
    return false;
}
bool matches(const Record& row, const Kit& expected) {
    if (row.id != expected.row.id || row.category != slot || row.count != expected.row.count ||
        row.capacity < row.count || !row.states || row.states == expected.row.states)
        return false;
    for (unsigned i = 0; i < row.count; ++i) {
        State v{};
        if (!Catalog::get(row.states + i * sizeof(State), v)) return false;
        const auto& want = expected.variants[i];
        if (v.name != want.name || v.drawable != want.drawable || v.diffuse != want.diffuse ||
            v.normal != want.normal || v.material != want.material)
            return false;
    }
    return true;
}
bool compatible(uintptr_t base) {
    struct Check {
        uintptr_t where;
        uint32_t fingerprint;
    };
    constexpr Check checks[] = {{0x4b40, 0xd2f91a3c}, {0x4d9dab0, 0x3bddbef9}, {0x3e4a090, 0x86ada19f}};
    for (auto& c : checks) {
        uint8_t data[16];
        uint32_t sum = 2166136261u;
        if (!readBytes(base + c.where, data, sizeof data)) return false;
        for (auto byte : data)
            sum = (sum ^ byte) * 16777619u;
        if (sum != c.fingerprint) return false;
    }
    return true;
}
bool lockCatalog(uintptr_t base, bool enter) {
    __try {
        reinterpret_cast<void (*)(void*)>(base +
                                          (enter ? 0x4b40 : 0x4d9dab0))(reinterpret_cast<void*>(base + 0x98d4618));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool insert(uintptr_t base, const Record& row) {
    __try {
        reinterpret_cast<void (*)(uint8_t, const void*)>(base + 0x3e4a090)(0, &row);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
const Source* maleSource = nullptr;
bool ensure(uintptr_t base, const Color& c, const char*& why) {
    static Kit kits[sizeof(colors) / sizeof(colors[0])]{};
    static bool failed = false;
    Catalog catalog;
    Record existing{};
    why = failed ? "previous insert failed" : "catalogue";
    if (failed || !catalog.open(base) || !catalog.lookup(c.local, existing)) return false;
    why = "variant collision";
    auto& kit = kits[&c - colors];
    if (existing.id) return kit.row.id == c.local && matches(existing, kit);
    why = "missing or incompatible eye template";
    if (!prepare(c, kit, [&](uint32_t id, Record& r) { return catalog.lookup(id, r); }, maleSource)) return false;
    why = "catalogue insert";
    Catalog after;
    if (!insert(base, kit.row) || !after.open(base) || after.count != catalog.count + 1 ||
        !after.lookup(c.local, existing) || !matches(existing, kit)) {
        failed = true;
        return false;
    }
    return true;
}
bool privateData(std::wstring path) {
    for (auto& ch : path) {
        if (ch == L'/') ch = L'\\';
        if (ch >= L'A' && ch <= L'Z') ch += L'a' - L'A';
    }
    while (!path.empty() && path.back() == L'\\')
        path.pop_back();
    auto take = [&]() {
        auto pos = path.rfind(L'\\');
        auto part = path.substr(pos + 1);
        if (pos == std::wstring::npos)
            path.clear();
        else
            path.resize(pos);
        return part;
    };
    if (take() != L"data") return false;
    auto name = take();
    if (name.empty() || name == L"." || name == L"..") return false;
    auto layer = take();
    if (layer == L"vimp") return !path.empty();
    return (layer == L"larp" || layer == L"victory" || layer == L"darner" || layer == L"bogdy" ||
            layer == L"suspect") &&
           take() == L"vimp" && !path.empty();
}
bool isolated() {
    wchar_t buf[1024];
    if (GetEnvironmentVariableW(L"VIMP_FREEROAM", buf, 1024) != 1 || buf[0] != L'1') return false;
    bool found = false;
    for (auto key :
         {L"LARP_DATA_DIR", L"VICTORY_DATA_DIR", L"DARNER_DATA_DIR", L"BOGDY_DATA_DIR", L"SUSPECT_DATA_DIR"}) {
        auto n = GetEnvironmentVariableW(key, buf, 1024);
        if (!n) continue;
        if (n >= 1024 || found || !privateData(buf)) return false;
        found = true;
    }
    return found;
}
uint32_t resolve(uint32_t key, const char** diagnostic = nullptr) {
    if (key == male || key == female) return key;
    auto c = choice(key);
    static const bool safe = isolated();
    const auto fail = [&](const char* reason) -> uint32_t {
        if (diagnostic) *diagnostic = reason;
        return 0;
    };
    if (!c || !playerface::supported()) return fail("unsupported colour or build");
    if (!safe) return fail("profile is not isolated");
    const auto base = playerface::base;
    if (!compatible(base) || !lockCatalog(base, true)) return fail("catalogue guard");
    const char* reason = nullptr;
    const bool ready = ensure(base, *c, reason);
    if (!lockCatalog(base, false)) return fail("catalogue unlock");
    return ready ? c->local : fail(reason);
}
enum class Binding { Unsupported, Loading, Different, Ready };
Binding bindings(uintptr_t ped, uint32_t item, uintptr_t expected) {
    using playerface::ptr;
    auto app = ptr(ptr(ped, 0x28), 0x150);
    auto list = ptr(app, 32), rows = ptr(app, 48);
    uint32_t count = 0, nrows = 0, capacity = 0, rowCapacity = 0;
    if (!list || !rows || !Catalog::get(app + 28, count) || !Catalog::get(app + 44, nrows) || !count || count > 128 ||
        nrows != count || !Catalog::get(app + 24, capacity) || !Catalog::get(app + 40, rowCapacity) ||
        count > capacity || count > rowCapacity)
        return Binding::Loading;
    unsigned match = count;
    for (unsigned i = 0; i < count; ++i) {
        uint32_t h = 0;
        if (!Catalog::get(list + 272 * i + 16, h)) return Binding::Loading;
        if (h == item) {
            if (match != count) return Binding::Loading;
            match = i;
        }
    }
    if (match == count || !expected) return Binding::Loading;
    unsigned seen = 0;
    constexpr uintptr_t tag = 1ull << 63;
    for (int lod = 0; lod < 3; ++lod) {
        const auto row = rows + 80 * match + 24 * lod;
        const auto mesh = ptr(row, 0), group = ptr(row, 8);
        auto original = ptr(mesh, 16);
        if (!original || !group || group == original) continue;
        uint16_t shaders = 0;
        if (!Catalog::get(group + 24, shaders) || shaders != 1) continue;
        const auto shader = ptr(ptr(group, 16), 0);
        const auto params = ptr(shader, 16);
        const auto tagged = ptr(params, 32);
        if (!(tagged & tag)) continue;
        if ((tagged & ~tag) != expected) return Binding::Different;
        ++seen;
    }
    if (ptr(app, 48) != rows || ptr(app, 32) != list) return Binding::Loading;
    return seen == 3 ? Binding::Ready : Binding::Loading;
}
Binding observe(uint32_t key) {
    static bool fault = false;
    const auto* c = choice(key);
    if (!c || fault || !playerface::supported()) return Binding::Unsupported;
    constexpr uintptr_t find = 0x4f66ac0;
    const auto at = playerface::base + find;
    uint8_t bytes[16];
    if (!readBytes(at, bytes, sizeof bytes)) return Binding::Unsupported;
    uint32_t hash = 2166136261u;
    for (auto byte : bytes)
        hash = (hash ^ byte) * 16777619u;
    if (hash != 0x3ae79efcu) return Binding::Unsupported;
    uintptr_t entry = 0;
    __try {
        entry = reinterpret_cast<uintptr_t (*)(uint64_t)>(at)(c->diffuse);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        fault = true;
        return Binding::Unsupported;
    }
    return bindings(playerface::actor(pedread::local_ped()), c->local, entry);
}
}
