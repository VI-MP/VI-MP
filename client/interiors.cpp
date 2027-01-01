// The interior loader: a server's own interiors (MLO) out of loose streamed files, done the way FiveM does it.
//
// Of an interior the game reads two things from its archive's table and not from the files: which collision it has, and
// where its map file streams in. Loose files have no table. FiveM solves it for GTA V by giving a resource's
// _manifest.ymf to the game's own functions (gta-streaming-five, LoadManifest). Here a small text file beside the
// models, `<name>.interior`, says the same, and the game's own functions take it: the same calls the game makes for an
// interior of its archives, in the same order. After that the interior is the game's: rooms, portals, doors, light.
//
// GTA VI 1.0.2.1 only. Every function is known by its first bytes (docs/ENGINE-ADDRESSES.md, "Interiors"): one that
// differs, and nothing is called.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <sstream>

#include "interiors.h"
#include "mapper.h"  // name64

namespace interiors {
namespace {

struct Fn {
    const char* what;
    uint32_t at;
    uint8_t head[16];
};
constexpr Fn kSolidBox{"solidBox", 0x3E5CA90, {0x48, 0x83, 0xEC, 0x48, 0x44, 0x8B, 0x15, 0x9D, 0x73, 0xC7, 0x06, 0x4C, 0x8B, 0x0D, 0x8E, 0x73}};
constexpr Fn kSolids{"solids", 0x3E5C570, {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x48}};
constexpr Fn kMap{"map", 0x3E5CB50, {0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x70, 0x4C, 0x8B, 0x01, 0x44, 0x8B}};
constexpr Fn kPlaced{"placed", 0x1717990, {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x58}};
constexpr Fn kMake{"make", 0x1702E30, {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81, 0xEC, 0xB8}};
constexpr Fn kSolidify{"solidify", 0x1744930, {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81, 0xEC, 0xA8}};
constexpr Fn kProxy{"proxy", 0x55B0430, {0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x8B, 0x15, 0x89, 0x72, 0x8A, 0x04, 0x44}};
constexpr Fn kStreamBox{"streamBox", 0x54832E0, {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x78}};
constexpr Fn kSlot{"slot", 0x4DA24A0, {0x89, 0xD0, 0x25, 0xFF, 0xFF, 0x3F, 0x00, 0x3D, 0xFF, 0xFF, 0x3F, 0x00, 0x74, 0x26, 0x48, 0x8B}};
constexpr Fn kKeep{"keep", 0x1A24810, {0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x28, 0x49, 0x89, 0xCE, 0x48, 0x89, 0xD3, 0x4C}};
constexpr Fn kArchive{"archive", 0x4EFC9F0, {0x48, 0x83, 0xEC, 0x28, 0xE8, 0x37, 0x00, 0x00, 0x00, 0x48, 0x85, 0xC0, 0x74, 0x26, 0x48, 0x8B}};
// The registration of a streaming file. The stream hook (third_party/vise_vfs) sits on its start, so it is known by
// what follows its first 12 bytes (eight pushes), and entered past them.
constexpr uint32_t kRegisterAt = 0x258E220;
constexpr uint8_t kRegisterStart[12] = {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53};
constexpr uint8_t kRegisterRest[32] = {0x48, 0x83, 0xEC, 0x48, 0x49, 0x89, 0xCE, 0x48, 0x8B, 0x0D, 0xF6, 0x68, 0x34, 0x07, 0x89, 0xD6,
                                       0xE8, 0xAF, 0xE7, 0x96, 0x02, 0x48, 0x89, 0xC7, 0x48, 0x8B, 0x00, 0x89, 0xF2, 0x48, 0x89, 0xF9};

// The game's lists of files by name: buckets, how many, entries.
struct List {
    uint32_t buckets, count, entries;
};
constexpr List kMaps{0xA0242C0, 0xA0242C8, 0xA0242B0};
constexpr List kCollisions{0xAAD3E30, 0xAAD3E38, 0xAAD3E20};
constexpr List kTypes{0x7C21B58, 0x7C21B60, 0x7C21B48};   // by the 32-bit name
constexpr List kShapes{0xABCC548, 0xABCC550, 0xABCC538};  // room shapes (.zmt), by the 32-bit name
constexpr uint32_t kMapStore = 0xA024230, kCollisionStore = 0xAAD3DA0, kTypeStore = 0x7C21AC8;
constexpr uint32_t kMapBoxes = 0xA0242F8;
constexpr uint32_t kArchives = 0x98D4B30, kLooseFiles = 0x631CDD0;  // all archives; the vtable of the one of loose files
constexpr uint32_t kTypeCollision = 6, kTypeMap = 73;

uint8_t* g_game = nullptr;
Log g_log = nullptr;
std::vector<Interior> g_all;
enum { kNew, kOn, kOff } g_state = kNew;
int g_tries = 0;
uint64_t g_next = 0;
void (*g_register)(uint32_t*, uint32_t) = nullptr;

void say(const std::string& s) {
    if (g_log) g_log("interiors: " + s);
}

template <class T>
T& at(uint32_t rva) {
    return *reinterpret_cast<T*>(g_game + rva);
}

// Our own way into the registration: its first 12 bytes, then a jump to the 13th.
bool openRegister() {
    auto* p = static_cast<uint8_t*>(VirtualAlloc(nullptr, 64, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    if (!p) return false;
    const uint8_t jump[6] = {0xFF, 0x25, 0, 0, 0, 0};  // jmp [the 8 bytes that follow]
    const uint8_t* to = g_game + kRegisterAt + 12;
    memcpy(p, kRegisterStart, 12);
    memcpy(p + 12, jump, 6);
    memcpy(p + 18, &to, 8);
    DWORD old = 0;
    if (!VirtualProtect(p, 64, PAGE_EXECUTE_READ, &old)) return false;
    FlushInstructionCache(GetCurrentProcess(), p, 64);
    g_register = reinterpret_cast<decltype(g_register)>(p);
    return true;
}

// Empty when this is the build the addresses are of, otherwise the first function that differs.
const char* unknownPart() {
    for (const Fn* f : {&kSolidBox, &kSolids, &kMap, &kPlaced, &kMake, &kArchive, &kProxy, &kStreamBox, &kSolidify, &kSlot, &kKeep})
        if (memcmp(g_game + f->at, f->head, sizeof f->head) != 0) return f->what;
    if (memcmp(g_game + kRegisterAt + 12, kRegisterRest, sizeof kRegisterRest) != 0) return "register";
    return nullptr;
}

// The number of a file in a list, or -1 when the game doesn't have it.
template <class Name>
int64_t find(const List& list, Name name) {
    struct Entry {
        Name name;
        uint32_t slot, next;
    };
    const uint32_t n = at<uint32_t>(list.count);
    const uint32_t* buckets = at<const uint32_t*>(list.buckets);
    const Entry* e = at<const Entry*>(list.entries);
    if (!n || !buckets || !e) return -1;
    for (uint32_t i = buckets[name % n]; i != ~0u; i = e[i].next)
        if (e[i].name == name) return e[i].slot == ~0u ? -1 : int64_t(e[i].slot & 0x3FFFFF);
    return -1;
}

// The stream hook puts every file among the game's loose files, but gives a new .zmap or .zbn (types 73 and 6) no
// place in the game's lists. This does for them what it does for the others. Returns the file's number among the loose
// ones, -1 when it isn't there (yet), -2 when the list is full, -3 on a fault.
int enroll(uint64_t name, uint32_t type, uint32_t store) {
    __try {
        void* archives = at<void*>(kArchives);
        uint8_t* loose = archives ? reinterpret_cast<uint8_t* (*)(void*, uint32_t)>(g_game + kArchive.at)(archives, 0) : nullptr;
        if (!loose || *reinterpret_cast<uint8_t**>(loose) != g_game + kLooseFiles) return -1;
        void** methods = *reinterpret_cast<void***>(loose);
        auto nameOf = reinterpret_cast<uint64_t (*)(void*, uint32_t)>(methods[0x2B8 / 8]);
        auto typeOf = reinterpret_cast<uint32_t (*)(void*, uint32_t)>(methods[0x2C0 / 8]);
        for (uint32_t c = 0; c < 64; ++c) {
            const uint8_t* chunk = *reinterpret_cast<uint8_t**>(loose + 0x25A8 + 8 * c);
            if (!chunk) break;
            for (uint32_t i = 0; i < 1024; ++i) {
                if (!*reinterpret_cast<const uint64_t*>(chunk + 48 * i + 0x20)) continue;  // no name: an empty place
                const uint32_t file = c << 10 | i;
                if (typeOf(loose, file) != type || nameOf(loose, file) != name) continue;
                if (at<uint32_t>(store + 0x58) == 0xFFFFFFFEu) return -2;
                uint32_t index = ~0u;
                g_register(&index, file);
                return index < 0xFFFFFFF ? int(file) : -1;
            }
        }
        return -1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -3;
    }
}

uint32_t joaat(const std::string& t) {
    uint32_t h = 0;
    for (unsigned char c : t) {
        if (c >= 'A' && c <= 'Z') c += 32;
        h += c;
        h += h << 10;
        h ^= h >> 6;
    }
    h += h << 3;
    h ^= h >> 11;
    return h + (h << 15);
}

// What the game takes for a map file (read at 0x23D14C0).
struct MapRecord {
    uint64_t name;
    uint32_t childCap, childCount;
    uint64_t* children;
    uint64_t links[5];
    uint32_t flags;
    uint8_t noBit0, bit1, pad[2];
    float nearest[3], farthest[3], lo[3], hi[3];
    uint32_t world, pad2;
    uint32_t typeCap, typeCount;
    uint32_t* types;
};
static_assert(sizeof(MapRecord) == 0x90 && offsetof(MapRecord, flags) == 0x40 && offsetof(MapRecord, nearest) == 0x48 &&
              offsetof(MapRecord, world) == 0x78 && offsetof(MapRecord, typeCap) == 0x80);
// What it takes for a placed interior (read at 0x23DDE00).
struct PlacedRecord {
    uint64_t id;
    uint32_t a, floor, outside, pad0;
    uint64_t name, nameAgain, map;
    uint32_t joaatName, pad1[3];
    float at[4], rot[4], lo[4], hi[4];
    uint32_t otherCap, otherCount;
    uint64_t* others;
    uint8_t noParent, pad2[15];
};
static_assert(sizeof(PlacedRecord) == 0xA0 && offsetof(PlacedRecord, joaatName) == 0x30 && offsetof(PlacedRecord, at) == 0x40 &&
              offsetof(PlacedRecord, otherCap) == 0x80 && offsetof(PlacedRecord, noParent) == 0x90);

// Only plain data: the calls are guarded, a fault is written down instead of closing the game. Never freed, the game
// may hold on to it. The heap gives 16-byte alignment, which is what the vectors of PlacedRecord need.
struct Call {
    PlacedRecord placed;
    MapRecord map;
    struct {
        float box[6];
        uint8_t kind;
    } solids[kMaxSolids];
    uint64_t solidNames[kMaxSolids];
    struct {
        uint32_t offset, count;
        uint64_t names[kMaxSolids];
    } list;
    const char* step;
    uint32_t solidCount, places;
    uint32_t types[kMaxTypes];
    uint8_t* typeState[kMaxTypes];
    uint32_t typeCount, mapSlot, collision;
    bool made;
};

// Makes a map file never stream in: with an interior in it that the game doesn't know, loading it stops the game
// (0xA5FD6C).
void putAway(uint32_t slot) {
    constexpr float k = 3.4028235e38f;
    alignas(16) const float none[8] = {k, k, k, k, -k, -k, -k, -k};
    const uint32_t index = (at<uint32_t>(kMapStore + 0xC) & 0x3F) << 22 | slot;
    reinterpret_cast<void (*)(void*, uint32_t, const float*, const float*)>(g_game + kStreamBox.at)(g_game + kMapBoxes, index, none, none);
}

bool give(Call* c) {
    uint32_t pinned = 0;
    bool ok = false;
    __try {
        c->step = kSolidBox.what;
        for (uint32_t i = 0; i < c->solidCount; ++i)
            reinterpret_cast<void (*)(uint64_t, const void*)>(g_game + kSolidBox.at)(c->solidNames[i], &c->solids[i]);
        c->step = kSolids.what;
        reinterpret_cast<void (*)(uint64_t, const void*)>(g_game + kSolids.at)(c->placed.name, &c->list);
        // An archetype file marked as always loaded (byte +0xC, bit 0) is left out of what a map needs, and a map that
        // needs none gets no interior (0x124D761). So the mark is off while the map is written down.
        c->step = kMap.what;
        for (uint32_t i = 0; i < c->typeCount; ++i)
            if (c->typeState[i][0xC] & 1) {
                pinned |= 1u << i;
                c->typeState[i][0xC] &= 0xFE;
            }
        reinterpret_cast<void (*)(const MapRecord*, const uint32_t*)>(g_game + kMap.at)(&c->map, &c->places);
        for (uint32_t i = 0; i < c->typeCount; ++i)
            if (pinned >> i & 1) c->typeState[i][0xC] |= 1;
        pinned = 0;
        c->step = kPlaced.what;
        reinterpret_cast<void (*)(uint32_t, const PlacedRecord*)>(g_game + kPlaced.at)(1, &c->placed);
        c->step = kMake.what;
        reinterpret_cast<void (*)()>(g_game + kMake.at)();
        c->step = kProxy.what;
        const uint8_t* proxy = reinterpret_cast<uint8_t* (*)(uint32_t)>(g_game + kProxy.at)(c->mapSlot);
        c->made = proxy != nullptr;
        if (proxy) {
            // Without this the interior is seen, but nothing in it is solid and nobody is ever "in" it: the room is told
            // by the floor. The game does it after `make` too (0x27572ED, 0x275FBD1), and it leaves alone the interiors
            // that have theirs; the argument picks loaded ones to refresh as well: none.
            c->step = kSolidify.what;
            reinterpret_cast<void (*)(uint32_t)>(g_game + kSolidify.at)(~0u);
            c->collision = *reinterpret_cast<const uint32_t*>(proxy + 0xA4) & 0x3FFFFF;
        }
        ok = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    __try {
        for (uint32_t i = 0; i < c->typeCount; ++i)
            if (pinned >> i & 1) c->typeState[i][0xC] |= 1;
        if (!c->made) putAway(c->mapSlot);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = false;
    }
    return ok;
}

// Whether the game has an interior from this map already. A second one at the same place makes both black: the player
// is in one, the rooms loaded are the other's.
bool placedAlready(uint32_t slot) {
    __try {
        return reinterpret_cast<uint8_t* (*)(uint32_t)>(g_game + kProxy.at)(slot) != nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// False when the game faulted: nothing more is given to it.
bool add(const Interior& o, uint32_t mapSlot) {
    auto* const kept = static_cast<Call*>(HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(Call)));
    if (!kept) return false;
    Call& c = *kept;
    c.step = "types";
    for (const uint32_t t : o.types) {
        c.types[c.typeCount] = t;
        c.typeState[c.typeCount++] = at<uint8_t*>(kTypeStore + 0x38) + find(kTypes, t) * at<uint32_t>(kTypeStore + 0x40);
    }
    c.map.name = c.placed.map = mapper::name64(o.map);
    c.map.flags = o.flags;
    c.map.noBit0 = 1;
    memcpy(c.map.nearest, o.nearest, 12);
    memcpy(c.map.farthest, o.farthest, 12);
    memcpy(c.map.lo, o.lo, 12);
    memcpy(c.map.hi, o.hi, 12);
    c.map.world = o.world;
    c.map.typeCap = c.map.typeCount = c.typeCount;
    c.map.types = c.types;
    c.placed.id = o.id;
    c.placed.outside = o.outside;
    c.placed.name = c.placed.nameAgain = mapper::name64(o.name);
    c.placed.joaatName = joaat(o.name);
    const auto wide = [](float* d, const float* s) {
        d[0] = d[3] = s[0];
        d[1] = s[1];
        d[2] = s[2];
    };
    wide(c.placed.at, o.at);
    wide(c.placed.lo, o.lo);
    wide(c.placed.hi, o.hi);
    memcpy(c.placed.rot, o.rot, 16);
    c.solidCount = uint32_t(o.solids.size());
    for (uint32_t i = 0; i < c.solidCount; ++i) {
        memcpy(c.solids[i].box, o.solids[i].box, 24);
        c.solids[i].kind = o.solids[i].kind;
        c.solidNames[i] = c.list.names[i] = mapper::name64(o.solids[i].name);
    }
    c.list.offset = 8;
    c.list.count = c.solidCount;
    c.places = 1;
    c.mapSlot = mapSlot;
    if (!give(&c)) {
        say(o.name + ": the game faulted in step " + c.step + ", nothing more is added");
        return false;
    }
    if (!c.made) say(o.name + ": the game did not make the interior, its map is put away");
    else if (c.collision == 0x3FFFFF) say(o.name + ": added, but the game gave it no collision");
    else say(o.name + ": added");
    return true;
}

// Keeps an archetype file loaded, as the game does with its own data files (0x5807E81). Models that stand in the
// game's own maps need it: no map of the game asks for a server's archetypes, and what the game doesn't know when the
// map comes in stays out for good.
bool keepLoaded(uint32_t slot) {
    __try {
        const uint32_t store = (at<uint32_t>(kTypeStore + 0xC) & 0x3F) << 22 | slot, file = at<uint32_t>(kTypeStore + 8) + slot;
        uint8_t* const record = reinterpret_cast<uint8_t* (*)(void*, uint32_t)>(g_game + kSlot.at)(g_game + kTypeStore, store);
        if (!record) return false;
        record[0xC] |= 1;
        struct {
            uint64_t table;
            uint32_t capacity, slot;
            uint8_t inserted;
        } done = {0, 0, 0, 0xFF};
        const uint16_t flags = 2;
        reinterpret_cast<void (*)(void*, const uint32_t*, const uint32_t*, const uint16_t*)>(g_game + kKeep.at)(&done, &store, &file, &flags);
        return done.inserted <= 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The number of a file in a list; one the game doesn't have there yet is entered first. False on a fault.
bool listed(const std::string& name, const char* ext, uint32_t type, uint32_t store, const List& list, int64_t& number) {
    const uint64_t key = mapper::name64(name);
    if ((number = find(list, key)) >= 0) return true;
    const int k = enroll(key, type, store);
    if (k == -3) say(name + ext + ": the game faulted, nothing more is added");
    if (k == -2 && g_tries == 0) say(name + ext + ": the game's list of these files is full");
    if (k >= 0) number = find(list, key);
    return k != -3;
}

// One try to give the game an interior. False on a fault; done stays false while files of it are missing.
bool step(Interior& o) {
    for (const uint32_t t : o.types)
        if (find(kTypes, t) < 0) return true;
    if (o.name.empty()) {
        bool kept = true;
        for (const uint32_t t : o.types) kept = keepLoaded(uint32_t(find(kTypes, t))) && kept;
        o.done = true;
        say(std::to_string(o.types.size()) + (kept ? " archetype file(s) kept loaded" : " archetype file(s): the game refused to keep them loaded"));
        return true;
    }
    int64_t map = -1;
    if (!listed(o.map, ".zmap", kTypeMap, kMapStore, kMaps, map)) return false;
    bool have = map >= 0;
    for (const Solid& s : o.solids) {
        int64_t n = -1;
        if (!listed(s.name, ".zbn", kTypeCollision, kCollisionStore, kCollisions, n)) return false;
        have = have && n >= 0;
    }
    if (!have || find(kShapes, joaat(o.name)) < 0) return true;
    o.done = true;
    if (!placedAlready(uint32_t(map))) return add(o, uint32_t(map));
    say(o.name + ": the game has it already");
    return true;
}

}  // namespace

std::string parse(const std::string& text, Interior& o) {
    std::istringstream f(text);
    std::string line;
    int version = 0, number = 0;
    while (std::getline(f, line)) {
        ++number;
        std::istringstream s(line);
        std::string k;
        if (!(s >> k)) continue;
        const auto floats = [&](float* v, int n) {
            for (int i = 0; i < n; ++i)
                if (s >> v[i] && !std::isfinite(v[i])) s.setstate(std::ios::failbit);
        };
        if (k == "interior") s >> version;
        else if (k == "map") s >> o.map;
        else if (k == "name") s >> o.name;
        else if (k == "world") s >> o.world;
        else if (k == "flags") s >> o.flags;
        else if (k == "outside") s >> o.outside;
        else if (k == "id") s >> o.id;
        else if (k == "near") floats(o.nearest, 3);
        else if (k == "far") floats(o.farthest, 3);
        else if (k == "lo") floats(o.lo, 3);
        else if (k == "hi") floats(o.hi, 3);
        else if (k == "at") floats(o.at, 3);
        else if (k == "rot") floats(o.rot, 4);
        else if (k == "types") {
            for (std::string t; s >> t;) o.types.push_back(joaat(t));
            s.clear();
        } else if (k == "solid") {
            Solid q;
            unsigned kind = 256;
            s >> q.name >> kind;
            q.kind = uint8_t(kind);
            floats(q.box, 6);
            if (kind > 255) s.setstate(std::ios::failbit);
            o.solids.push_back(std::move(q));
        } else return "line " + std::to_string(number) + ": unknown word \"" + k.substr(0, 32) + "\"";
        if (s.fail()) return "line " + std::to_string(number) + ": a value of \"" + k + "\" is missing or not a number";
    }
    if (version != 1) return "it does not start with \"interior 1\"";
    if (o.types.empty()) return "no types";
    if (o.types.size() > kMaxTypes) return "more than " + std::to_string(kMaxTypes) + " types";
    if (o.map.empty() && o.name.empty() && o.solids.empty()) return {};
    if (o.map.empty() || o.name.empty() || o.solids.empty()) return "it needs a map, a name and a solid";
    if (o.solids.size() > kMaxSolids) return "more than " + std::to_string(kMaxSolids) + " solids";
    const float* r = o.rot;
    if (std::fabs(r[0] * r[0] + r[1] * r[1] + r[2] * r[2] + r[3] * r[3] - 1.f) > 0.01f) return "rot is not a unit quaternion";
    return {};
}

size_t load(const std::filesystem::path& dir, Log log) {
    g_log = log;
    std::error_code ec;
    for (std::filesystem::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e;
        if (!it->is_regular_file(e) || _wcsicmp(it->path().extension().c_str(), L".interior") != 0) continue;
        const auto u8 = it->path().filename().u8string();
        const std::string file(reinterpret_cast<const char*>(u8.data()), u8.size());
        std::ifstream f(it->path(), std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(f)), {});
        Interior o;
        std::string wrong = f ? parse(text, o) : "it can't be read";
        if (wrong.empty() && !o.name.empty() && std::any_of(g_all.begin(), g_all.end(), [&](const Interior& q) { return _stricmp(q.name.c_str(), o.name.c_str()) == 0; }))
            wrong = "another file has an interior of this name";
        if (wrong.empty()) g_all.push_back(std::move(o));
        else say(file + ": left out, " + wrong);
    }
    if (!g_all.empty()) say(std::to_string(g_all.size()) + " file(s) of interiors");
    return g_all.size();
}

void tick(uint8_t* game) {
    if (g_all.empty() || g_state == kOff || !game) return;
    const uint64_t now = GetTickCount64();
    if (now < g_next) return;
    g_next = now + (g_tries < 60 ? 1000 : 15000);
    if (g_state == kNew) {
        g_game = game;
        const char* unknown = unknownPart();
        g_state = !unknown && openRegister() ? kOn : kOff;
        if (g_state == kOff) return say(std::string("off, ") + (unknown ? std::string("not the known game build (") + unknown + ")" : "no memory"));
    }
    for (Interior& o : g_all)
        if (!o.done && !step(o)) {
            g_state = kOff;
            return;
        }
    if (++g_tries == 60)
        for (const Interior& o : g_all)
            if (!o.done) say((o.name.empty() ? "a list of types" : o.name) + ": the game doesn't have its files: are they all in the resource's stream folder?");
    if (std::all_of(g_all.begin(), g_all.end(), [](const Interior& o) { return o.done; })) g_all.clear();
}

}  // namespace interiors
