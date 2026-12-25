// VI:MP's client scripts (see scripts.h). The Lua side is server/src/prelude.lua, shared with the
// server; this file is the host under it: msgpack and json, natives by FiveM name, resources,
// events, exports, state bags, convars, commands, key mappings and key-value storage.
//
// Scripts come from the server. They get no `io`, no `package`, no binary chunks, only the clock
// part of `os` and only debug.traceback (script_sandbox.cpp): a server must not reach a player's files.
// What the server names (resources, their files) is checked first (script_guard.h).
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include "vehicle_shop_types.h"
#include "vehicle_model_tags.h"
#include <windows.h>
#include <shellapi.h>

#include "nui.h"
#include "page_texture.h"
#include "discord_presence.h"
#include "nui_frame.h"
#include "nui_surface.h"
#include "frame_capture.h"
#include "shot.h"
#include "script_guard.h"
#include "item_target_output.h"
#include "drop_carried_input.h"
#include "task_interaction_coord_input.h"
#include "task_investigate_coord_input.h"
#include "rappel_rope_cells.h"
#include "anim_record.h"
#include "vehicle_waypoint.h"
#include "scenario_count.h"
#include "scenario_search.h"
#include "lead_settings.h"
#include "lead-converse-update-record.h"
#include "speed_input.h"
#include "task_vehicle_boot_input.h"
#include "loadscreen.h"
#include "kvp_namespace.h"
#include "script_sandbox.h"
#include "scripterror.h"
#include "scripts.h"
#include "gamehost/natives.h"
#include "plate.h"
#include "native_prompts.h"
#include "native_blip_names.h"
#include "native_interactions.h"
#include "blip_legend.h"
#include "map_categories.h"
#include "map_tooltip.h"
#include "blip_scale.h"
#include "voice.h"
#include "rawkeys.h"
#include "filecache.h"
#include "sessionseal.h"
#include "cs.h"
#include "js.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <atomic>
#include <cerrno>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <thread>
#include <unordered_map>
#include <utility>

#include <math.h>
extern "C" {
#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"
#include "lgrit_lib.h"  // CfxLua's vectors: lua_tovector, lua_pushvector
}

#include "host/types.h"  // Ped, Vehicle, Vector3
#include "gamehost/script_cells.h"
#include "gamehost/active_input.h"
#include "prelude_lua.h"  // kPreludeLua: server/src/prelude.lua, made by CMake
#include "prelude_compat_lua.h"  // kPreludeCompatLua: server/src/prelude_compat.lua
#include "prelude_runtimes_lua.h"
#include "profiler.h"
#include "profiler_html.h"  // kProfilerHtml: server/src/profiler.html
#include "latent.h"
#include "bodynames.h"
#include "colshape.h"
#include "gameevents.h"
#include "mapper.h"
#include "keyheld.h"

// RtlGenRandom (advapi32): the secret half of each session key.
extern "C" BOOLEAN NTAPI SystemFunction036(PVOID buf, ULONG len);
#pragma comment(lib, "advapi32.lib")

namespace scripts {
namespace {

// proto/src/blob.rs
enum : uint8_t { KIND_HELLO_SCRIPTS = 1, KIND_EVENT = 2, KIND_FILE = 3, KIND_START = 4, KIND_STOP = 5, KIND_STATE = 6, KIND_CONVAR = 7,
                 KIND_HELLO_LATENT = 14, KIND_LATENT = 15, KIND_FILE_REF = 33, KIND_FILE_WANT = 34, KIND_FILE_KEY = 35,
                 KIND_HELLO_SEAL = 61, KIND_FILE_KEY_SEALED = 62, KIND_FILE_SEALED = 63 };
constexpr int kFromServer = 65535;
// The file that holds a resource's ui_page path (server/src/manager.rs, UI_PAGE_FILE).
const char* const kUiPageFile = "__vimp_ui_page";  // `source` of an event from the server, as in FiveM
const char* const kMapsFile = "__vimp_maps";  // the paths of its `map` files, one a line (server/src/manager.rs)
// It is the server's loading screen: its page, and `manual` (server/src/manager.rs, LOADSCREEN_FILE; loadscreen.h).
const char* const kLoadscreenFile = "__vimp_loadscreen";

// The loading screen: which resource's page it is, whether only its script closes it, whether it shows, and whether it
// already closed (it does not come back in this game: a later START of the resource is a restart, not a join).
struct LoadscreenState {
    std::string res;
    bool manual = false, up = false, done = false;
    uint64_t openedAt = 0;
} g_ls;

struct NativeDef {
    const char* name;
    uint64_t id;
    char ret;
    const char* args;
};
const NativeDef kNatives[] = {
#include "natives_fivem.inc"
};
constexpr size_t kNativeCount = sizeof kNatives / sizeof kNatives[0];

struct BlipOptions {
    blip_legend::Membership legend;
    bool visible = false;
    float scale = 0;
    unsigned retries = 0;
};

struct Vm {
    int32_t sampleRoute = 0;
    uint64_t sampleRouteAt = 0;
    discord_presence::Activity presence;
    std::map<lua_Integer, tuning::Equipment> tuningCaptures;
    // Only unshared CreateObject requests issued and collected by this VM qualify.
    std::set<int> pendingPrivateProps;
    std::set<int> privatePropHandles;
    std::map<int, BlipOptions> blips;
    bool pendingBlips = false;
    std::string name;
    lua_State* L = nullptr;
    std::map<std::string, std::string> kvp;
    bool kvpDirty = false;
    bool js = false;
    bool cs = false;
    // resmon (the F8 console): the time its Lua took in the second being counted, and in the last whole one.
    int64_t busyTicks = 0, peakTicks = 0;
    float lastMsPerFrame = 0, lastPeakMs = 0;
    // SetGameKeyboardBlocked(true): the game reads no keyboard (nor the pad's d-pad, A and B) while this is set,
    // from the next frame until false or the resource stops. Keys bound by scripts still work.
    bool blockKeys = false;
    bool gameEvents = false;  // it listens to gameEventTriggered
    // SetGameMouseBlocked(true): the game reads no mouse (the camera does not turn, clicks do not reach it) while
    // this is set, from the next frame until false or the resource stops (mouseblock.h).
    bool blockMouse = false;
    // CreateWorldMarker: the handles this resource was given (ours, 1, 2, ...) and the game's marker id behind each.
    // Removed with the resource (stopResource), so a stop, a rejoin or a disconnect leaves none in the world.
    std::map<int, int> markers;
    int nextMarker = 1;
};

// resmon: QueryPerformanceCounter ticks, and the frames in the second being counted.
int64_t qpcNow() {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart;
}
int64_t qpcHz() {
    static int64_t hz = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return f.QuadPart ? f.QuadPart : 1; }();
    return hz;
}
uint64_t g_usageSince = 0;
int g_usageFrames = 0;

// The F8 console's profiler (profiler.h): all of it on the script thread.
prof::Recorder g_prof;
uint64_t g_nuiProfileUntil = 0;
bool g_lastProfileNui = false;
std::vector<std::string> g_profSaid;  // what the console has still to show
uint64_t profNow() {
    const int64_t t = qpcNow(), hz = qpcHz();
    return static_cast<uint64_t>(t / hz * 1'000'000 + t % hz * 1'000'000 / hz);
}
// A call into a resource's scripts while it records: "event [chat:addMessage]". Ends with the block it is in.
struct ProfCall {
    size_t depth = prof::kOff;
    ProfCall(const std::string& res, const char* kind, const std::string& what = {}) {
        if (g_prof.on()) depth = g_prof.enter(res, what.empty() ? kind : std::string(kind) + " [" + what + "]", profNow());
    }
    ~ProfCall() {
        if (depth != prof::kOff) g_prof.leave(depth, profNow());
    }
    ProfCall(const ProfCall&) = delete;
    ProfCall& operator=(const ProfCall&) = delete;
};

// Charges a call into vm's Lua that began at t0. A call from one resource into another (an export, TriggerEvent)
// counts for both: the caller waited for it.
void charge(Vm* vm, int64_t t0) {
    int64_t took = qpcNow() - t0;
    vm->busyTicks += took;
    vm->peakTicks = std::max(vm->peakTicks, took);
}

Env g_env;
std::string g_dataDir;
bool g_enabled = true;
// Latent events (latent.h): in pieces once the server said it puts them together.
bool g_latent = false;
latent::Outbox g_latentOut;
latent::Inbox g_latentIn;
std::vector<std::unique_ptr<Vm>> g_vms;
resource_draw::Frame g_drawFrame;
resource_settings::Registry g_settings;
// Files that came for each resource, until (and after) it starts: resource -> path -> bytes.
std::map<std::string, std::map<std::string, std::string>> g_files;
script_guard::FileBudget g_fileBudget;  // what g_files holds (script_guard.h)
std::map<std::string, std::string> g_convars;
// bag -> key -> packed value
std::map<std::string, std::map<std::string, std::string>> g_states;
std::map<std::string, std::string> g_commands;  // command -> resource
struct KeyMap {
    std::string cmd;  // a command, or the raw keymap's name (raw: true)
    std::string res;
    int vk = 0;
    bool raw = false;
    bool down = false;
    bool stale = false;
    keyheld::Motion movement{};
};
std::vector<KeyMap> g_keys;
std::string g_lastError;
uint64_t g_start = GetTickCount64();
std::deque<std::string> g_joinLog;
size_t g_resourcesStarted = 0;
std::string g_currentFile;
uint64_t g_lastFileAt = 0;
uint64_t g_scriptsHelloAt = 0;

// The resource cache (filecache.h): VIMP_CACHE_DIR, set by the vimp.exe that started the game. Empty: no cache, and
// no HELLO_CACHE (the server sends the files whole, as before).
std::filesystem::path g_cacheDir;
// The files a resource still waits for (asked with KIND_FILE_WANT), and its START when it came before them: it
// runs once the last one is in.
struct Waiting {
    std::set<std::string> paths;
    bool start = false;
    std::vector<std::string> scripts;
};
std::map<std::string, Waiting> g_waiting;
// The key this server seals its cached files with (KIND_FILE_KEY); none: they are plain.
bool g_hasFileKey = false;
filecache::Key g_fileKey{};
// This session's X25519 halves and key (KIND_HELLO_SEAL, sessionseal.h): the file key comes wrapped under it.
bool g_sealAsked = false;
bool g_hasSession = false;
sessionseal::Bytes32 g_sealSecret{}, g_sealPub{}, g_sessionKey{};

void joinLog(const std::string& line) {
    if (line.empty()) return;
    if (!g_joinLog.empty() && g_joinLog.back() == line) return;
    g_joinLog.push_back(line);
    while (g_joinLog.size() > 14) g_joinLog.pop_front();
}

// Entities are 16-byte references in GTA VI; scripts get small numbers for them, as in FiveM.
std::vector<Entity> g_ents{Entity{}};  // 0: none
std::map<std::pair<uint64_t, uint64_t>, int> g_entIds;

int handleOf(const Entity& e) {
    if (!e.valid()) return 0;
    auto k = std::make_pair(e.a, e.b);
    auto f = g_entIds.find(k);
    if (f != g_entIds.end()) return f->second;
    int id = static_cast<int>(g_ents.size());
    g_ents.push_back(e);
    g_entIds[k] = id;
    return id;
}

Entity entityOf(lua_Integer h) {
    if (h <= 0 || h >= static_cast<lua_Integer>(g_ents.size())) return Entity{};
    return g_ents[static_cast<size_t>(h)];
}

bool ownsLocalProp(Vm* owner, lua_Integer handle) {
    return owner && handle > 0 && handle <= INT32_MAX &&
           owner->privatePropHandles.count(static_cast<int>(handle)) && entityOf(handle).valid();
}

Vm* findVm(const std::string& name);

concore::Level levelOf(const std::string& s) {
    const size_t end = s.find("] ");
    if (s.empty() || s[0] != '[' || end == std::string::npos || !findVm(s.substr(1, end - 1))) return concore::levelOf(s);
    return concore::saidLevel(s.substr(end + 2));
}

void logLine(const std::string& s) {
    if (g_env.say) g_env.say(s, levelOf(s));
    else if (g_env.log) g_env.log(s.c_str());
}

void putStr(std::vector<uint8_t>& out, const std::string& s) {
    uint16_t n = static_cast<uint16_t>(std::min<size_t>(s.size(), 0xFFFF));
    out.push_back(static_cast<uint8_t>(n & 0xFF));
    out.push_back(static_cast<uint8_t>(n >> 8));
    out.insert(out.end(), s.begin(), s.begin() + n);
}

bool takeStr(const uint8_t*& p, size_t& n, std::string& out) {
    if (n < 2) return false;
    size_t len = p[0] | (p[1] << 8);
    if (n < 2 + len) return false;
    out.assign(reinterpret_cast<const char*>(p + 2), len);
    p += 2 + len;
    n -= 2 + len;
    return true;
}

uint32_t joaat(const std::string& s) {
    uint32_t h = 0;
    for (unsigned char c : s) {
        h += static_cast<uint32_t>(tolower(c));
        h += h << 10;
        h ^= h >> 6;
    }
    h += h << 3;
    h ^= h >> 11;
    h += h << 15;
    return h;
}

// ---- msgpack (server/src/luaval.rs, the same format) ---------------------------------------------
constexpr int8_t EXT_FUNCREF = 10, EXT_VEC2 = 20;

void be(std::string& o, uint64_t v, int bytes) {
    for (int i = bytes - 1; i >= 0; --i) o.push_back(static_cast<char>((v >> (i * 8)) & 0xFF));
}

void putLen(std::string& o, size_t n, uint8_t fix, size_t fixMax, uint8_t b16, uint8_t b32) {
    if (n <= fixMax) o.push_back(static_cast<char>(fix | n));
    else if (n <= 0xFFFF) { o.push_back(static_cast<char>(b16)); be(o, n, 2); }
    else { o.push_back(static_cast<char>(b32)); be(o, n, 4); }
}

void putExt(std::string& o, int8_t ty, const std::string& d) {
    size_t n = d.size();
    if (n == 1) o.push_back('\xd4');
    else if (n == 2) o.push_back('\xd5');
    else if (n == 4) o.push_back('\xd6');
    else if (n == 8) o.push_back('\xd7');
    else if (n == 16) o.push_back('\xd8');
    else if (n <= 0xFF) { o.push_back('\xc7'); o.push_back(static_cast<char>(n)); }
    else if (n <= 0xFFFF) { o.push_back('\xc8'); be(o, n, 2); }
    else { o.push_back('\xc9'); be(o, n, 4); }
    o.push_back(static_cast<char>(ty));
    o += d;
}

void putInt(std::string& o, int64_t i) {
    if (i >= 0 && i < 128) o.push_back(static_cast<char>(i));
    else if (i < 0 && i >= -32) o.push_back(static_cast<char>(static_cast<int8_t>(i)));
    else if (i >= 0 && i <= 0xFFFFFFFFll) { o.push_back('\xce'); be(o, static_cast<uint64_t>(i), 4); }
    else if (i < 0 && i >= INT32_MIN) { o.push_back('\xd2'); be(o, static_cast<uint32_t>(static_cast<int32_t>(i)), 4); }
    else { o.push_back('\xd3'); be(o, static_cast<uint64_t>(i), 8); }
}

// The numbers of the CfxLua vector at `idx` (a type of its own, FiveM's): how many, 2 to 4, or 5 for
// a quaternion (x, y, z, w); 0 if it is not one.
int nativeVec(lua_State* L, int idx, float c[4]) {
    if (lua_type(L, idx) != LUA_TVECTOR) return 0;
    lua_Float4 f{};
    int n = 0;
    switch (lua_tovector(L, idx, V_NOTABLE, &f)) {
    case LUA_VVECTOR2: n = 2; break;
    case LUA_VVECTOR3: n = 3; break;
    case LUA_VVECTOR4: n = 4; break;
    case LUA_VQUAT: n = 5; break;
    default: return 0;
    }
    c[0] = static_cast<float>(f.x), c[1] = static_cast<float>(f.y), c[2] = static_cast<float>(f.z), c[3] = static_cast<float>(f.w);
    return n;
}

// The vector size of the table at `idx` (its metatable's __vimp_vec), or 0.
int vecSize(lua_State* L, int idx) {
    if (!lua_getmetatable(L, idx)) return 0;
    lua_getfield(L, -1, "__vimp_vec");
    int n = lua_isinteger(L, -1) ? static_cast<int>(lua_tointeger(L, -1)) : 0;
    lua_pop(L, 2);
    return n;
}

// Is the table at idx a sequence 1..n? -1 if not.
lua_Integer seqLen(lua_State* L, int idx) {
    idx = lua_absindex(L, idx);
    lua_Integer n = static_cast<lua_Integer>(lua_rawlen(L, idx)), count = 0;
    lua_pushnil(L);
    while (lua_next(L, idx)) {
        lua_pop(L, 1);
        if (!lua_isinteger(L, -1)) { lua_pop(L, 1); return -1; }
        lua_Integer k = lua_tointeger(L, -1);
        if (k < 1 || k > n) { lua_pop(L, 1); return -1; }
        ++count;
    }
    return count == n ? n : -1;
}

void pack(lua_State* L, int idx, std::string& o, int depth) {
    if (depth > 64) luaL_error(L, "msgpack: table nested too deep (a cycle?)");
    idx = lua_absindex(L, idx);
    switch (lua_type(L, idx)) {
    case LUA_TNIL: o.push_back('\xc0'); break;
    case LUA_TBOOLEAN: o.push_back(lua_toboolean(L, idx) ? '\xc3' : '\xc2'); break;
    case LUA_TNUMBER:
        if (lua_isinteger(L, idx)) putInt(o, lua_tointeger(L, idx));
        else {
            double d = lua_tonumber(L, idx);
            uint64_t b;
            memcpy(&b, &d, 8);
            o.push_back('\xcb');
            be(o, b, 8);
        }
        break;
    case LUA_TSTRING: {
        size_t n;
        const char* s = lua_tolstring(L, idx, &n);
        if (n < 32) o.push_back(static_cast<char>(0xa0 | n));
        else if (n <= 0xFF) { o.push_back('\xd9'); o.push_back(static_cast<char>(n)); }
        else if (n <= 0xFFFF) { o.push_back('\xda'); be(o, n, 2); }
        else { o.push_back('\xdb'); be(o, n, 4); }
        o.append(s, n);
        break;
    }
    case LUA_TFUNCTION: {
        lua_getglobal(L, "__vimp_reffunc");
        lua_pushvalue(L, idx);
        lua_call(L, 1, 1);
        putExt(o, EXT_FUNCREF, lua_tostring(L, -1));
        lua_pop(L, 1);
        break;
    }
    case LUA_TVECTOR: {
        float c[4];
        int n = nativeVec(L, idx, c);
        if (!n) { o.push_back('\xc0'); break; }
        putExt(o, static_cast<int8_t>(EXT_VEC2 + n - 2), std::string(reinterpret_cast<const char*>(c), 4 * (n > 4 ? 4 : n)));
        break;
    }
    case LUA_TTABLE: {
        if (int n = vecSize(L, idx)) {
            std::string d;
            for (int i = 1; i <= n; ++i) {
                lua_rawgeti(L, idx, i);
                float f = static_cast<float>(lua_tonumber(L, -1));
                lua_pop(L, 1);
                d.append(reinterpret_cast<const char*>(&f), 4);
            }
            putExt(o, static_cast<int8_t>(EXT_VEC2 + n - 2), d);
            break;
        }
        lua_getfield(L, idx, "__cfx_functionReference");
        if (lua_type(L, -1) == LUA_TSTRING) {
            putExt(o, EXT_FUNCREF, lua_tostring(L, -1));
            lua_pop(L, 1);
            break;
        }
        lua_pop(L, 1);
        lua_Integer n = seqLen(L, idx);
        if (n >= 0) {
            putLen(o, static_cast<size_t>(n), 0x90, 15, 0xdc, 0xdd);
            for (lua_Integer i = 1; i <= n; ++i) {
                lua_rawgeti(L, idx, i);
                pack(L, -1, o, depth + 1);
                lua_pop(L, 1);
            }
        } else {
            size_t count = 0;
            lua_pushnil(L);
            while (lua_next(L, idx)) { lua_pop(L, 1); ++count; }
            putLen(o, count, 0x80, 15, 0xde, 0xdf);
            lua_pushnil(L);
            while (lua_next(L, idx)) {
                pack(L, -2, o, depth + 1);
                pack(L, -1, o, depth + 1);
                lua_pop(L, 1);
            }
        }
        break;
    }
    default: o.push_back('\xc0');
    }
}

struct Rd {
    const uint8_t* b;
    size_t n, i = 0;
    uint64_t get(lua_State* L, int bytes) {
        if (i + bytes > n) luaL_error(L, "msgpack: truncated");
        uint64_t v = 0;
        for (int k = 0; k < bytes; ++k) v = (v << 8) | b[i++];
        return v;
    }
    const char* take(lua_State* L, size_t k) {
        if (i + k > n) luaL_error(L, "msgpack: truncated");
        const char* p = reinterpret_cast<const char*>(b + i);
        i += k;
        return p;
    }
};

void unpackOne(lua_State* L, Rd& r, int depth);

void unpackArr(lua_State* L, Rd& r, size_t n, int depth) {
    lua_createtable(L, static_cast<int>(std::min<size_t>(n, 1024)), 0);
    for (size_t k = 1; k <= n; ++k) {
        unpackOne(L, r, depth + 1);
        lua_rawseti(L, -2, static_cast<lua_Integer>(k));
    }
}

void unpackMap(lua_State* L, Rd& r, size_t n, int depth) {
    lua_createtable(L, 0, static_cast<int>(std::min<size_t>(n, 1024)));
    for (size_t k = 0; k < n; ++k) {
        unpackOne(L, r, depth + 1);
        unpackOne(L, r, depth + 1);
        if (lua_isnil(L, -2)) lua_pop(L, 2);
        else lua_rawset(L, -3);
    }
}

void unpackExt(lua_State* L, Rd& r, size_t n) {
    int8_t ty = static_cast<int8_t>(r.get(L, 1));
    const char* d = r.take(L, n);
    if (ty == EXT_FUNCREF) {
        lua_getglobal(L, "__vimp_makeref");
        lua_pushlstring(L, d, n);
        lua_call(L, 1, 1);
        return;
    }
    if (ty == EXT_VEC2 + 3) {  // a quaternion (FiveM's number for it): x, y, z, w
        float q[4] = {};
        if (n >= 16) memcpy(q, d, 16);
        lua_Float4 f{};
        f.x = q[0], f.y = q[1], f.z = q[2], f.w = q[3];
        lua_pushvector(L, f, LUA_VQUAT);
        return;
    }
    if (ty >= EXT_VEC2 && ty <= EXT_VEC2 + 2) {
        int c = ty - EXT_VEC2 + 2;
        char fn[16];
        snprintf(fn, sizeof fn, "vector%d", c);
        lua_getglobal(L, fn);
        for (int k = 0; k < c; ++k) {
            float f = 0;
            if (static_cast<size_t>(k * 4 + 4) <= n) memcpy(&f, d + k * 4, 4);
            lua_pushnumber(L, f);
        }
        lua_call(L, c, 1);
        return;
    }
    lua_pushnil(L);
}

void unpackOne(lua_State* L, Rd& r, int depth) {
    if (depth > 64) luaL_error(L, "msgpack: nested too deep");
    luaL_checkstack(L, 4, "msgpack");
    uint8_t t = static_cast<uint8_t>(r.get(L, 1));
    if (t <= 0x7f) { lua_pushinteger(L, t); return; }
    if (t >= 0xe0) { lua_pushinteger(L, static_cast<int8_t>(t)); return; }
    if (t >= 0x80 && t <= 0x8f) { unpackMap(L, r, t & 0x0f, depth); return; }
    if (t >= 0x90 && t <= 0x9f) { unpackArr(L, r, t & 0x0f, depth); return; }
    if (t >= 0xa0 && t <= 0xbf) { size_t k = t & 0x1f; lua_pushlstring(L, r.take(L, k), k); return; }
    switch (t) {
    case 0xc0: lua_pushnil(L); return;
    case 0xc2: lua_pushboolean(L, 0); return;
    case 0xc3: lua_pushboolean(L, 1); return;
    case 0xc4: case 0xd9: { size_t k = r.get(L, 1); lua_pushlstring(L, r.take(L, k), k); return; }
    case 0xc5: case 0xda: { size_t k = r.get(L, 2); lua_pushlstring(L, r.take(L, k), k); return; }
    case 0xc6: case 0xdb: { size_t k = r.get(L, 4); lua_pushlstring(L, r.take(L, k), k); return; }
    case 0xc7: unpackExt(L, r, r.get(L, 1)); return;
    case 0xc8: unpackExt(L, r, r.get(L, 2)); return;
    case 0xc9: unpackExt(L, r, r.get(L, 4)); return;
    case 0xca: { uint32_t b = static_cast<uint32_t>(r.get(L, 4)); float f; memcpy(&f, &b, 4); lua_pushnumber(L, f); return; }
    case 0xcb: { uint64_t b = r.get(L, 8); double d; memcpy(&d, &b, 8); lua_pushnumber(L, d); return; }
    case 0xcc: lua_pushinteger(L, static_cast<lua_Integer>(r.get(L, 1))); return;
    case 0xcd: lua_pushinteger(L, static_cast<lua_Integer>(r.get(L, 2))); return;
    case 0xce: lua_pushinteger(L, static_cast<lua_Integer>(r.get(L, 4))); return;
    case 0xcf: lua_pushinteger(L, static_cast<lua_Integer>(r.get(L, 8))); return;
    case 0xd0: lua_pushinteger(L, static_cast<int8_t>(r.get(L, 1))); return;
    case 0xd1: lua_pushinteger(L, static_cast<int16_t>(r.get(L, 2))); return;
    case 0xd2: lua_pushinteger(L, static_cast<int32_t>(r.get(L, 4))); return;
    case 0xd3: lua_pushinteger(L, static_cast<int64_t>(r.get(L, 8))); return;
    case 0xd4: unpackExt(L, r, 1); return;
    case 0xd5: unpackExt(L, r, 2); return;
    case 0xd6: unpackExt(L, r, 4); return;
    case 0xd7: unpackExt(L, r, 8); return;
    case 0xd8: unpackExt(L, r, 16); return;
    case 0xdc: unpackArr(L, r, r.get(L, 2), depth); return;
    case 0xdd: unpackArr(L, r, r.get(L, 4), depth); return;
    case 0xde: unpackMap(L, r, r.get(L, 2), depth); return;
    case 0xdf: unpackMap(L, r, r.get(L, 4), depth); return;
    default: luaL_error(L, "msgpack: bad byte 0x%02x", t);
    }
}

int l_pack(lua_State* L) {
    std::string o;
    pack(L, 1, o, 0);
    lua_pushlstring(L, o.data(), o.size());
    return 1;
}

int l_pack_args(lua_State* L) {
    int n = lua_gettop(L);
    std::string o;
    putLen(o, static_cast<size_t>(n), 0x90, 15, 0xdc, 0xdd);
    for (int i = 1; i <= n; ++i) pack(L, i, o, 0);
    lua_pushlstring(L, o.data(), o.size());
    return 1;
}

int l_unpack(lua_State* L) {
    size_t n;
    const char* s = luaL_checklstring(L, 1, &n);
    if (n == 0) { lua_pushnil(L); return 1; }
    Rd r{reinterpret_cast<const uint8_t*>(s), n};
    unpackOne(L, r, 0);
    return 1;
}

int l_unpack_args(lua_State* L) {
    size_t n;
    const char* s = luaL_checklstring(L, 1, &n);
    if (n == 0) return 0;
    Rd r{reinterpret_cast<const uint8_t*>(s), n};
    uint8_t t = static_cast<uint8_t>(s[0]);
    size_t count;
    if (t >= 0x90 && t <= 0x9f) { r.i = 1; count = t & 0x0f; }
    else if (t == 0xdc) { r.i = 1; count = r.get(L, 2); }
    else if (t == 0xdd) { r.i = 1; count = r.get(L, 4); }
    else { unpackOne(L, r, 0); return 1; }
    luaL_checkstack(L, static_cast<int>(std::min<size_t>(count, 200)) + 4, "msgpack: too many arguments");
    for (size_t k = 0; k < count; ++k) unpackOne(L, r, 0);
    return static_cast<int>(count);
}

// ---- json ----------------------------------------------------------------------------------------
void jsonStr(std::string& o, const char* s, size_t n) {
    o.push_back('"');
    for (size_t i = 0; i < n; ++i) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        switch (c) {
        case '"': o += "\\\""; break;
        case '\\': o += "\\\\"; break;
        case '\n': o += "\\n"; break;
        case '\r': o += "\\r"; break;
        case '\t': o += "\\t"; break;
        default:
            if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); o += b; }
            else o.push_back(static_cast<char>(c));
        }
    }
    o.push_back('"');
}

void jsonEnc(lua_State* L, int idx, std::string& o, int depth) {
    if (depth > 64) luaL_error(L, "json: nested too deep");
    idx = lua_absindex(L, idx);
    switch (lua_type(L, idx)) {
    case LUA_TBOOLEAN: o += lua_toboolean(L, idx) ? "true" : "false"; return;
    case LUA_TNUMBER: {
        if (lua_isinteger(L, idx)) { o += std::to_string(lua_tointeger(L, idx)); return; }
        double d = lua_tonumber(L, idx);
        if (!std::isfinite(d)) { o += "null"; return; }
        char b[32];
        if (d == std::floor(d) && std::fabs(d) < 1e15) snprintf(b, sizeof b, "%lld", static_cast<long long>(d));
        else snprintf(b, sizeof b, "%.14g", d);
        o += b;
        return;
    }
    case LUA_TSTRING: { size_t n; const char* s = lua_tolstring(L, idx, &n); jsonStr(o, s, n); return; }
    case LUA_TVECTOR: {  // an object of its numbers, as FiveM's json writes it
        float c[4];
        int vn = nativeVec(L, idx, c);
        if (!vn) { o += "null"; return; }
        static const char* const names[4] = {"x", "y", "z", "w"};
        o.push_back('{');
        for (int k = 0; k < (vn > 4 ? 4 : vn); ++k) {
            if (k) o.push_back(',');
            o.push_back('"'), o += names[k], o += "\":";
            lua_pushnumber(L, c[k]);
            jsonEnc(L, -1, o, depth + 1);
            lua_pop(L, 1);
        }
        o.push_back('}');
        return;
    }
    case LUA_TTABLE: {
        int vn = vecSize(L, idx);
        lua_Integer n = vn ? vn : seqLen(L, idx);
        if (n > 0) {
            o.push_back('[');
            for (lua_Integer i = 1; i <= n; ++i) {
                if (i > 1) o.push_back(',');
                lua_rawgeti(L, idx, i);
                jsonEnc(L, -1, o, depth + 1);
                lua_pop(L, 1);
            }
            o.push_back(']');
            return;
        }
        if (n == 0) { o += "[]"; return; }
        o.push_back('{');
        bool first = true;
        lua_pushnil(L);
        while (lua_next(L, idx)) {
            int kt = lua_type(L, -2);
            if (lua_type(L, -1) != LUA_TFUNCTION && (kt == LUA_TSTRING || kt == LUA_TNUMBER)) {
                if (!first) o.push_back(',');
                first = false;
                lua_pushvalue(L, -2);
                size_t kn;
                const char* ks = lua_tolstring(L, -1, &kn);
                jsonStr(o, ks, kn);
                lua_pop(L, 1);
                o.push_back(':');
                jsonEnc(L, -1, o, depth + 1);
            }
            lua_pop(L, 1);
        }
        o.push_back('}');
        return;
    }
    default: o += "null";
    }
}

struct Jd {
    const char* s;
    size_t n, i = 0;
    void ws() { while (i < n && isspace(static_cast<unsigned char>(s[i]))) ++i; }
};

bool jsonDec(lua_State* L, Jd& d, int depth) {
    if (depth > 128) return false;
    luaL_checkstack(L, 4, "json");
    d.ws();
    if (d.i >= d.n) return false;
    char c = d.s[d.i];
    if (c == '{') {
        ++d.i;
        lua_newtable(L);
        d.ws();
        if (d.i < d.n && d.s[d.i] == '}') { ++d.i; return true; }
        while (true) {
            d.ws();
            if (!jsonDec(L, d, depth + 1) || !lua_isstring(L, -1)) return false;
            d.ws();
            if (d.i >= d.n || d.s[d.i] != ':') return false;
            ++d.i;
            if (!jsonDec(L, d, depth + 1)) return false;
            lua_rawset(L, -3);
            d.ws();
            if (d.i < d.n && d.s[d.i] == ',') { ++d.i; continue; }
            if (d.i < d.n && d.s[d.i] == '}') { ++d.i; return true; }
            return false;
        }
    }
    if (c == '[') {
        ++d.i;
        lua_newtable(L);
        d.ws();
        if (d.i < d.n && d.s[d.i] == ']') { ++d.i; return true; }
        for (lua_Integer k = 1;; ++k) {
            if (!jsonDec(L, d, depth + 1)) return false;
            lua_rawseti(L, -2, k);
            d.ws();
            if (d.i < d.n && d.s[d.i] == ',') { ++d.i; continue; }
            if (d.i < d.n && d.s[d.i] == ']') { ++d.i; return true; }
            return false;
        }
    }
    if (c == '"') {
        ++d.i;
        std::string out;
        while (d.i < d.n) {
            char ch = d.s[d.i++];
            if (ch == '"') { lua_pushlstring(L, out.data(), out.size()); return true; }
            if (ch != '\\') { out.push_back(ch); continue; }
            if (d.i >= d.n) return false;
            char e = d.s[d.i++];
            switch (e) {
            case 'n': out.push_back('\n'); break;
            case 't': out.push_back('\t'); break;
            case 'r': out.push_back('\r'); break;
            case 'b': out.push_back('\b'); break;
            case 'f': out.push_back('\f'); break;
            case 'u': {
                if (d.i + 4 > d.n) return false;
                unsigned cp = static_cast<unsigned>(strtoul(std::string(d.s + d.i, 4).c_str(), nullptr, 16));
                d.i += 4;
                if (cp < 0x80) out.push_back(static_cast<char>(cp));
                else if (cp < 0x800) { out.push_back(static_cast<char>(0xC0 | (cp >> 6))); out.push_back(static_cast<char>(0x80 | (cp & 0x3F))); }
                else { out.push_back(static_cast<char>(0xE0 | (cp >> 12))); out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F))); out.push_back(static_cast<char>(0x80 | (cp & 0x3F))); }
                break;
            }
            default: out.push_back(e);
            }
        }
        return false;
    }
    if (!strncmp(d.s + d.i, "true", std::min<size_t>(4, d.n - d.i)) && d.n - d.i >= 4) { d.i += 4; lua_pushboolean(L, 1); return true; }
    if (!strncmp(d.s + d.i, "false", std::min<size_t>(5, d.n - d.i)) && d.n - d.i >= 5) { d.i += 5; lua_pushboolean(L, 0); return true; }
    if (!strncmp(d.s + d.i, "null", std::min<size_t>(4, d.n - d.i)) && d.n - d.i >= 4) { d.i += 4; lua_pushnil(L); return true; }
    size_t st = d.i;
    bool isFloat = false;
    while (d.i < d.n && (isdigit(static_cast<unsigned char>(d.s[d.i])) || strchr("+-.eE", d.s[d.i]))) {
        if (strchr(".eE", d.s[d.i])) isFloat = true;
        ++d.i;
    }
    if (st == d.i) return false;
    std::string num(d.s + st, d.i - st);
    if (isFloat) lua_pushnumber(L, strtod(num.c_str(), nullptr));
    else lua_pushinteger(L, strtoll(num.c_str(), nullptr, 10));
    return true;
}

int l_json_encode(lua_State* L) {
    std::string o;
    jsonEnc(L, 1, o, 0);
    lua_pushlstring(L, o.data(), o.size());
    return 1;
}

int l_json_decode(lua_State* L) {
    size_t n;
    const char* s = luaL_checklstring(L, 1, &n);
    Jd d{s, n};
    int top = lua_gettop(L);
    if (!jsonDec(L, d, 0)) {
        lua_settop(L, top);
        lua_pushnil(L);
    }
    return 1;
}

// ---- natives -------------------------------------------------------------------------------------
const NativeDef* findNative(const char* name) {
    auto it = std::lower_bound(kNatives, kNatives + kNativeCount, name,
                               [](const NativeDef& d, const char* n) { return strcmp(d.name, n) < 0; });
    if (it != kNatives + kNativeCount && !strcmp(it->name, name)) return it;
    return nullptr;
}

const NativeDef* findNativeById(uint64_t id) {
    // Preserve the original numeric route alongside the corrected PATHFIND name.
    if (id == 0x9A14672A29C1B934ull) return findNative("DoesLatestBriefStringExist");
    if (id == 0xD4D958DC886674C1ull) return findNative("GetVehicleAcceleration");
    if (id == 0x44D7211106D733B8ull) return findNative("GetVehicleNumOfBrokenLoosenParts");
    if (id == 0x3F29BC097139E9E0ull) return findNative("N_0x3f29bc097139e9e0");
    if (id == 0x4670BDA1B8A2937Bull) return findNative("N_0x4670bda1b8a2937b");
    if (id == 0x54A7A9BEF9C3D1B2ull) return findNative("N_0x54a7a9bef9c3d1b2");
    if (id == 0x5F097CD78E049BE2ull) return findNative("N_0x5f097cd78e049be2");
    if (id == 0x78EDA3613BACC1C1ull) return findNative("N_0x78eda3613bacc1c1");
    if (id == 0x80F03F9F84F9BF26ull) return findNative("N_0x80f03f9f84f9bf26");
    if (id == 0x9A6A856B3A41D3ABull) return findNative("N_0x9a6a856b3a41d3ab");
    if (id == 0xA124491FF5466661ull) return findNative("N_0xa124491ff5466661");
    if (id == 0xA9E47CBABF8E33DDull) return findNative("N_0xa9e47cbabf8e33dd");
    if (id == 0xC0A47B91D6754971ull) return findNative("N_0xc0a47b91d6754971");
    if (id == 0xDFF0F2C237224174ull) return findNative("N_0xdff0f2c237224174");
    if (id == 0xE51744387071BD00ull) return findNative("N_0xe51744387071bd00");
    if (id == 0xEB7F0F5F5731E5B8ull) return findNative("N_0xeb7f0f5f5731e5b8");
    if (id == 0xEA51341D15921F32ull) return findNative("SetMaxWantedLevel2");
    if (id == 0x10F7701F2CDFDC59ull) return findNative("SetVehicleActiveForPedNavigation");
    if (id == 0xEAD93914F4F2AE6Full) return findNative("N_0xead93914f4f2ae6f");
    if (id == 0xD02B687D871EB9E6ull) return findNative("N_0xd02b687d871eb9e6");
    // Numeric invocation uses the old argument list, not the two-handle convenience form.
    if (id == 0xF0472BBAAAD07D6Dull) return findNative("N_0xf0472bbaaad07d6d");
    if (id == 0x485347F7F7732E64ull) return findNative("N_0x485347f7f7732e64");
    if (id == 0x4ADD532BD741B248ull) return findNative("N_0x4add532bd741b248");
    if (id == 0x8852786E0E699005ull) return findNative("N_0x8852786e0e699005");
    if (id == 0x26DCE7A7FFB4EFE4ull) return findNative("N_0x26dce7a7ffb4efe4");
    if (id == 0xC554E190C71CC675ull) return findNative("N_0xc554e190c71cc675");
    if (id == 0xC16F576B054990ACull) return findNative("N_0xc16f576b054990ac");
    if (id == 0x593B20376E51EA4Aull) return findNative("N_0x593b20376e51ea4a");
    if (id == 0x996762451A138FFAull) return findNative("N_0x996762451a138ffa");
    if (id == 0x9FB305D8317CB29Full) return findNative("N_0x9fb305d8317cb29f");
    if (id == 0xFE7761FB8EF77B8Cull) return findNative("N_0xfe7761fb8ef77b8c");
    if (id == 0xABA16E88DDC31078ull) return findNative("N_0xaba16e88ddc31078");
    if (id == 0x34E64E76400AF82Eull) return findNative("N_0x34e64e76400af82e");
    if (id == 0x1DDE51CFFBE2E856ull) return findNative("N_0x1dde51cffbe2e856");
    if (id == 0x100615D94FDC6AEDull) return findNative("N_0x100615d94fdc6aed");
    if (id == 0x7615D0A185F4B2ACull) return findNative("N_0x7615d0a185f4b2ac");
    if (id == 0xAE525813EE9C9927ull) return findNative("N_0xae525813ee9c9927");
    if (id == 0x6BE8C71E50E68923ull) return findNative("N_0x6be8c71e50e68923");
    if (id == 0xEDAA64445FAD9F75ull) return findNative("N_0xedaa64445fad9f75");
    if (id == 0x36EB3900A8A0EB2Full) return findNative("N_0x36eb3900a8a0eb2f");
    if (id == 0x654F5B4D56EE660Cull) return findNative("N_0x654f5b4d56ee660c");
    if (id == 0x80376182069907CDull) return findNative("N_0x80376182069907cd");
    if (id == 0xD0C86B82471DEC2Full) return findNative("N_0xd0c86b82471dec2f");
    if (id == 0x2EBDAACF261592AAull) return findNative("N_0x2ebdaacf261592aa");
    if (id == 0xA811ABDA63DACBFCull) return findNative("N_0xa811abda63dacbfc");
    if (id == 0x3CF3A8C6822394F8ull) return findNative("N_0x3cf3a8c6822394f8");
    if (id == 0x36B0DA5231CFE40Bull) return findNative("N_0x36b0da5231cfe40b");
    if (id == 0x8F32D78F7BC2CA1Dull) return findNative("N_0x8f32d78f7bc2ca1d");
    if (id == 0x5B05B42C8B16249Bull) return findNative("N_0x5b05b42c8b16249b");
    if (id == 0x5C14911DCD0BCDF9ull) return findNative("N_0x5c14911dcd0bcdf9");
    if (id == 0x2B88CDD863B13AF6ull) return findNative("N_0x2b88cdd863b13af6");
    static std::map<uint64_t, const NativeDef*> byId;
    if (byId.empty())
        for (size_t i = 0; i < kNativeCount; ++i) byId[kNatives[i].id] = &kNatives[i];
    if (id == 0xFA37CC1E975D99EEull) return findNative("N_0xfa37cc1e975d99ee");
    auto f = byId.find(id);
    return f == byId.end() ? nullptr : f->second;
}

// An int argument: integers, numbers, booleans, and strings as their hash (GTA VI takes hashes
// where GTA V took names: anim dicts, models).
uint32_t argInt(lua_State* L, int i) {
    switch (lua_type(L, i)) {
    case LUA_TBOOLEAN: return lua_toboolean(L, i) ? 1u : 0u;
    case LUA_TNUMBER: return lua_isinteger(L, i) ? static_cast<uint32_t>(lua_tointeger(L, i)) : static_cast<uint32_t>(static_cast<int64_t>(lua_tonumber(L, i)));
    case LUA_TSTRING: return joaat(lua_tostring(L, i));
    default: return 0;
    }
}

// A hash argument. GTA VI's model keys are 64 bits wide, more than a Lua number of a script written for FiveM
// usually carries, so a string "0x" + 9 to 16 hex digits is the whole 64-bit key ("0xAB8A9425D879B1C4"), and a
// Lua integer outside the signed/unsigned 32-bit ranges goes whole too. An integer in those ranges is
// a legacy 32-bit hash; use the hex form when the 64-bit key has the same value as a signed int32.
uint64_t argHash(lua_State* L, int i) {
    if (lua_type(L, i) == LUA_TSTRING) {
        const char* s = lua_tostring(L, i);
        if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
            size_t n = 0;
            uint64_t v = 0;
            for (const char* c = s + 2; *c; ++c, ++n) {
                int d = *c >= '0' && *c <= '9' ? *c - '0' : *c >= 'a' && *c <= 'f' ? *c - 'a' + 10 : *c >= 'A' && *c <= 'F' ? *c - 'A' + 10 : -1;
                if (d < 0 || n >= 16) { n = 0; break; }
                v = v << 4 | static_cast<uint64_t>(d);
            }
            if (n >= 9) return v;
        }
    } else if (lua_type(L, i) == LUA_TNUMBER && lua_isinteger(L, i)) {
        const lua_Integer v = lua_tointeger(L, i);
        if (v < INT32_MIN || v > UINT32_MAX) return static_cast<uint64_t>(v);
    }
    return argInt(L, i);
}

// A string a native returned at `p`, read only from committed readable memory, at most 4 KB; nil
// when `p` is not such memory.
void pushSafeString(lua_State* L, uint64_t p) {
    if (p < 0x10000) { lua_pushnil(L); return; }
    MEMORY_BASIC_INFORMATION mi{};
    if (!VirtualQuery(reinterpret_cast<const void*>(p), &mi, sizeof mi) || mi.State != MEM_COMMIT ||
        (mi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) ||
        !(mi.Protect & (PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY))) {
        lua_pushnil(L);
        return;
    }
    uint64_t end = reinterpret_cast<uint64_t>(mi.BaseAddress) + mi.RegionSize;
    size_t room = static_cast<size_t>(std::min<uint64_t>(end - p, 4096));
    const char* s = reinterpret_cast<const char*>(p);
    const void* z = memchr(s, 0, room);
    if (!z) { lua_pushnil(L); return; }
    lua_pushlstring(L, s, static_cast<size_t>(static_cast<const char*>(z) - s));
}

// Pushes the result of a native in Lua, by its result code.
int pushResult(lua_State* L, char ret, const uint64_t* r) {
    switch (ret) {
    case '-': return 0;
    case 'b': lua_pushboolean(L, (r[0] & 0xFF) != 0); return 1;
    case 'i': lua_pushinteger(L, static_cast<int32_t>(r[0])); return 1;
    case 'h': lua_pushinteger(L, static_cast<int32_t>(r[0])); return 1;
    case 'k': lua_pushinteger(L, r ? static_cast<lua_Integer>(r[0]) : 0); return 1;
    case 'f': { float f; memcpy(&f, r, 4); lua_pushnumber(L, f); return 1; }
    case 'e': { Entity e; memcpy(&e, r, sizeof e); lua_pushinteger(L, handleOf(e)); return 1; }
    case 'v': {
        Vector3 v;
        memcpy(&v, r, sizeof v);
        lua_getglobal(L, "vector3");
        lua_pushnumber(L, v.x);
        lua_pushnumber(L, v.y);
        lua_pushnumber(L, v.z);
        lua_call(L, 3, 1);
        return 1;
    }
    case 's': pushSafeString(L, r[0]); return 1;
    default: lua_pushinteger(L, static_cast<lua_Integer>(r[0])); return 1;
    }
}

// Citizen.PointerValueInt() and friends: a pointer argument, to memory this host owns for the call.
// Its value after the call is one more result, as in FiveM.
const char* const kPointerMeta = "vimp.pointer";
struct PointerArg {
    char type;  // 'i' int, 'f' float, 'v' vector3, 'e' entity (a 16-byte reference, given back as a handle)
    int32_t i;
    float f;
};

// The strings handed to natives (script_guard.h): copied here, each with kStringSlack zeroed bytes after
// it; after the arena comes memory nothing may touch. Taken once, for the life of the game, and filled
// round and round: a string stays as it was for the next thousand or so (a native may keep its address
// until a later call, as the text commands do).
struct StringArena {
    uint8_t* base = nullptr;
    size_t cap = 0, used = 0;
    bool tried = false;

    char* put(const char* s, size_t n) {
        if (!tried) {
            tried = true;
            const size_t want = 4u << 20, guard = 64u << 10;
            auto* m = static_cast<uint8_t*>(VirtualAlloc(nullptr, want + guard, MEM_RESERVE, PAGE_NOACCESS));
            if (m && VirtualAlloc(m, want, MEM_COMMIT, PAGE_READWRITE)) {
                base = m;
                cap = want;
            } else if (m) {
                VirtualFree(m, 0, MEM_RELEASE);
            }
        }
        size_t at = script_guard::arenaPlace(used, cap, n);
        if (at == static_cast<size_t>(-1)) at = script_guard::arenaPlace(0, cap, n);  // round again
        if (at == static_cast<size_t>(-1)) return nullptr;
        char* out = reinterpret_cast<char*>(base + at);
        memcpy(out, s, n);
        memset(out + n, 0, script_guard::kStringSlack);
        used = at + n + script_guard::kStringSlack;
        return out;
    }
} g_strArena;

// Whether this process has memory at `v` (an untyped argument given as a number; script_guard.h).
bool committedAt(uint32_t v) {
    MEMORY_BASIC_INFORMATION mbi{};
    return VirtualQuery(reinterpret_cast<void*>(static_cast<uintptr_t>(v)), &mbi, sizeof mbi) && mbi.State == MEM_COMMIT;
}

// Said at most 8 times: a script whose numbers name memory would fill the log.
void refusedNumber(const NativeDef* d, uint32_t v) {
    static int said = 0;
    if (said >= 8) return;
    ++said;
    char b[160];
    snprintf(b, sizeof b, "scripts: native 0x%016llX: the number 0x%08X names memory of the game; the native got 0 instead",
             static_cast<unsigned long long>(d->id), v);
    logLine(b);
}

// Result markers for Citizen.InvokeNative (Citizen.ResultAsInteger() and friends).
char kResInt = 'i', kResFloat = 'f', kResString = 's', kResVector = 'v', kResLong = 'a';

// The result marker given among `from`..top, or 0.
char resultMarker(lua_State* L, int from) {
    for (int k = from; k <= lua_gettop(L); ++k) {
        if (lua_type(L, k) != LUA_TLIGHTUSERDATA) continue;
        void* u = lua_touserdata(L, k);
        if (u == &kResInt || u == &kResFloat || u == &kResString || u == &kResVector || u == &kResLong) return *static_cast<char*>(u);
    }
    return 0;
}

// Calls native `d` with Lua arguments from `first` on.
//
// An `a` (any) argument may be an integer, a pointer or a string: the native table cannot say which.
// So a pointer is only ever one this host made: a string (copied first into g_strArena, with 4 KB to
// spare and no heap after it) or a Citizen.PointerValue* marker. A plain number is a value, cut to its
// low 32 bits, so that it cannot name the game's memory above 4 GB as an address; one that names
// memory the process has below 4 GB is not handed over at all (the native gets 0).
// Natives that set the clock or weather: a script calling one owns the world for a while (worldTouchedAgoMs).
std::atomic<uint64_t> g_worldTouchedAt{0};
bool setsWorld(const char* name) {
    static const char* const kPrefixes[] = {"SetClock", "PauseClock", "AddToClockTime", "AdvanceClockTime", "SetWeather",
                                            "SetOverrideWeather", "ClearOverrideWeather", "ClearWeatherTypePersist",
                                            "SetMillisecondsPerGameMinute"};
    for (const char* p : kPrefixes)
        if (std::strncmp(name, p, std::strlen(p)) == 0) return true;
    return false;
}

// TASK_START_SCENARIO_IN_PLACE_HASH and TASK_START_SCENARIO_AT_POSITION: both take the ped, then the scenario's hash.
constexpr uint64_t kScenarioInPlaceHash = 0xEDD6EAB0ADB4ABC9ull, kScenarioAtPosition = 0xCB50C32EB2E09E03ull;
ScenarioAsk g_scenarioAsk;

// Natives that write a float where their last argument points. Without a pointer there the game writes to address 0 and
// closes (GET_WATER_HEIGHT, 2026-12-22), and FiveM's GTA V natives are called without one: the host gives its own, and
// the height comes back as the second result.
constexpr uint64_t kWritesHeight[] = {
    0xD77EC09603574DC0ull,  // GET_WATER_HEIGHT
    0x5D9D3FC0230C96F5ull,  // GET_WATER_HEIGHT_NO_WAVES
    0xE1CEBD1DD4CBAE05ull,  // TEST_VERTICAL_PROBE_AGAINST_ALL_WATER
};

bool writesHeight(uint64_t id) {
    for (uint64_t w : kWritesHeight)
        if (w == id) return true;
    return false;
}

// GET_CURRENT_PED_WEAPON(ped, out, int, bool). FiveM's is (ped, bool) and gives the weapon as a second result.
constexpr uint64_t kCurrentWeapon = 0x465FE2ABC5781BB4ull;

// The parameters a native's handler uses as an address without a test for 0 (native_pointers.inc). Given a plain value there
// the handler faults half done. A host that does not give the natives' lock back after a fault (VI:MP before 0.3.8) then freezes
// the game: seen with GET_CURRENT_PED_WEAPON called as in FiveM. Without a pointer the native works on g_spare instead.
struct PointerParams {
    uint64_t id;
    uint32_t mask;
};
constexpr PointerParams kPointerParams[] = {
#include "native_pointers.inc"
};
alignas(16) uint8_t g_spare[4096];

uint32_t pointerParams(uint64_t id) {
    const auto it = std::lower_bound(std::begin(kPointerParams), std::end(kPointerParams), id,
                                     [](const PointerParams& p, uint64_t v) { return p.id < v; });
    return it != std::end(kPointerParams) && it->id == id ? it->mask : 0;
}

// Said at most 8 times, as refusedNumber.
void missingPointer(const NativeDef* d, int param) {
    static int said = 0;
    if (said >= 8) return;
    ++said;
    char b[200];
    snprintf(b, sizeof b, "scripts: %s: parameter %d is a pointer (Citizen.PointerValue*); none was given, so what the native writes there is lost",
             d->name, param + 1);
    logLine(b);
}

// Natives a resource may not call, whatever runtime it uses: their parameters in this table are wrong and calling
// them hangs the game. SET_AMMO_IN_CLIP takes no weapon hash in GTA VI: given one, its handler faults while it holds a
// lock of the game's, and the game freezes and aborts 30 s later (0.3.5-beta.8, seen when another player reloaded).
constexpr uint64_t kRefusedNatives[] = {
    0x29A34B68232D56CBull,  // SET_AMMO_IN_CLIP
};

bool refusedNative(uint64_t id) {
    for (uint64_t r : kRefusedNatives)
        if (r == id) return true;
    return false;
}

void forgetBlip(Vm* vm, int handle) {
    auto it = vm->blips.find(handle);
    if (it == vm->blips.end()) return;
    map_categories::forget(vm, handle);
    map_tooltip::forget(handle);
    auto& membership = it->second.legend;
    if (membership.added || membership.tagged) blip_legend::set(handle, false, membership);
    vm->blips.erase(it);
}

// A blip can disappear in the game or be removed by another resource. The low
// byte is a generation and can wrap. A new allocation owns the entire slot.
void rememberBlip(Vm* owner, int handle) {
    const int slot = handle & ~0xFF;
    for (auto& vm : g_vms) {
        auto it = vm->blips.lower_bound(slot);
        if (it == vm->blips.end() || (it->first & ~0xFF) != slot) continue;
        if (it->first == handle) {
            map_categories::forget(vm.get(), handle);
            map_tooltip::forget(handle);
            vm->blips.erase(it);  // never edit the new instance
        }
        else forgetBlip(vm.get(), it->first);
    }
    owner->blips.try_emplace(handle);
}

// The engine can queue a sprite or style change. Reapply the instance options
// for a bounded number of frames, then stop looking at the blips.
void queueBlip(Vm* vm, BlipOptions& options) {
    if (!options.visible && !options.scale) {
        options.retries = 0;
        return;
    }
    options.retries = 6;
    vm->pendingBlips = true;
}

void refreshBlips(Vm* vm) {
    if (!vm->pendingBlips) return;
    vm->pendingBlips = false;
    for (auto it = vm->blips.begin(); it != vm->blips.end();) {
        auto& [handle, options] = *it++;
        if (!options.retries) continue;
        const char* legend = options.visible ? blip_legend::set(handle, true, options.legend) : nullptr;
        const char* scale = options.scale ? blip_scale::set(handle, options.scale) : nullptr;
        if ((legend && !strcmp(legend, "blip_missing")) || (scale && !strcmp(scale, "blip_missing"))) {
            forgetBlip(vm, handle);
            continue;
        }
        if (--options.retries) vm->pendingBlips = true;
    }
}

// A native that gives its ped a task or ends one (its first argument is the ped, and it returns nothing).
bool givesOrder(const NativeDef* d) {
    switch (d->id) {
    case 0x213B0A1D34B279B2ull:
    case 0xE15FC0E50D632A34ull:
    case 0xA61F8F084BE6748Aull:
    case 0x8FF7D24E3A0C8899ull:
    case 0xBA5FD42BD0178906ull:
    case 0xEE6A12B8EBB94842ull:
    case 0x67CE305FCA5A9DD2ull:
    case 0xEBD9415696ACCF5Cull:
    case 0xFD9C071918446FC4ull:
    case 0x150500A642E44E63ull:
    case 0xBF113FA5B6CEF325ull:
    case 0xF035151831499B64ull:
    case 0x44AA727631184CF8ull:
    case 0x93CA7214A2F6FBF2ull:
    case 0x6B61356A2F44E035ull:
    case 0xF83F8C7E731618B1ull:
    case 0x98BD55FC51470162ull:
    case 0x48726646BBCF10ACull:
    case 0xD91AA37E72B91618ull:
    case 0x4C1B2FDA9FA72AB4ull:
    case 0xCAFC7CEBDD4BECF4ull:
    case 0xCFD4D778F92C407Cull:
    case 0x17E214FB5D7EA2ADull:
    case 0xDAF07979EB8FCFB3ull:
    case 0x2DBA2FFFBC28D8D8ull:
    case 0x6D1F986F8011C5A2ull:
    case 0x82BB5D1CB8C31D00ull:
    case 0xB81803F7C1D71069ull:
    case 0x45B71D2E50847A12ull:
    case 0xA65DE3A60F3447F0ull:
    case 0x78C7A7C05A6882F3ull:
    case 0x65906998C42CE8FFull:
    case 0x3C237D14184A9CF6ull:
    case 0x70B54640DE6D2450ull:
    case 0x0B0B2E48F90A640Dull:
    case 0x68915BF02FAFDE5Eull:
    case 0x6D7347397E589D74ull:
    case 0x12D28EC456982957ull:
    case 0x2BDC2796D016ECADull:
    case 0xCB20DACD0159ED93ull:
    case 0xD34A375954DCB0DAull:
    case 0x30C33E1C061B4932ull:
    case 0x11F9F41C1A1C8E20ull:
    case 0x645D354421E46E97ull:
    case 0x604D19A4CFF22B27ull:
    case 0x01FA1D628C520E9Dull:
    case 0xFACA287A3CDA126Bull:
    case 0xD4284D0DB6C62766ull:
    case 0xBB571B3FB0D89FC1ull:
    case 0x93FD186DEF384C9Dull:
    case 0x934298353F8068EEull:
    case 0x5117488EEC420EA9ull:
    case 0xA57AD1B55EB4E1D8ull:
    case 0xCF589DFC76C97EBEull:
    case 0xC3085EDD7CED87A3ull:
    case 0x382010F8E2E729CBull:
    case 0x3E81CFC1C0233E07ull:
    case 0x2C5522121E4C41F8ull:
    case 0xE25769A7AD5DB275ull:
    case 0xEB91589DF2AD15B8ull:
    case 0x14D76F7A8AFEFF04ull:
    case 0xF14EF1058EFF53D6ull:
    case 0x76C62781469099DDull:
    case 0x4D29D2CF663C93A0ull:
    case 0x8260873322470EBBull:
    case 0x5A3D1D7221172CF5ull:
    case 0x4BAA8037E4C3064Bull:
    case 0x6A46AA81E4012DFBull:
    case 0x5002B783FE5F3AEDull:
    case 0x516322E6F37A93FDull:
    case 0xDB77266A4B13AB46ull:
    case 0x1634B203627201D2ull:
    case 0xA87E58867CC7A463ull:
    case 0x67530AF895703165ull:
    case 0xBE805B0AA4322FE8ull:
    case 0x8D7996B61B2A921Bull:
    case 0x8AC5E6383DD0BCACull:
    case 0xAEAA97FF9C8439D2ull:
    case 0x485DD97F8E207DDEull:
    case 0x79532B92071E7FE2ull:
    case 0x8667064CC3AD657Dull:
    case 0xAAB2F810D2AA2CDCull:
    case 0xD1E1C64DF6DEA04Full:
    case 0x220270C5B0DFC3A8ull:
    case 0x13CB5954F167AFCEull:
    case 0xB666544A553F11C4ull:
    case 0x58A5FA329C21404Bull:
    case 0x00B9ADCF9CDA1D8Full:
    case 0x49BF8B0B044F142Full:
    case 0x7C3F6121E0BB481Dull:
    case 0x84A34B66F4F04D1Eull:
    case 0x9B68CBAF97FBC591ull:
    case 0xA2EC0942BAD52D3Cull:
    case 0xB1F8CF64CD9B6CBBull:
    case 0xC1ADE66288E969C9ull:
    case 0xEBAC1F71D1A4A2E0ull:
    case 0x3CA1D725E547A8A6ull:
    case 0x2FCC5740A93ADE31ull:
    case 0x1EA21DD31BB8EA95ull:
    case 0x25AB50A437E9F166ull:
    case 0x1E9DC3DD4AF70C88ull:
    case 0x0CB02CC860BE597Full:
    case 0x82DFA1E171C31EAEull:
    case 0x582CE5FAC780410Full:
    case 0x7021A23EF6E8E590ull:
    case 0x7C2F08A9C0A19B60ull:
    case 0x75136DAA2702537Eull:
    case 0x38CE207FD2689242ull:
    case 0x54D7E080B8E64ED9ull:
    case 0x55B556B1A49A69CEull:
    case 0x27BE6103257184C7ull:
    case 0xF2E666008D26ABD8ull:
    case 0xF9F92877E2DC2C08ull:
    case 0x42048AA32DF5BD8Aull:
    case 0x9BA014F6206A6627ull:
    case 0x07C52E35B40B2BFBull:
    case 0xEA8C9C6AE5A5C392ull:
    case 0x438EF01B6A17C8D7ull:
    case 0x759F299DA10575C2ull:
    case 0x439346CDFF90167Aull:
    case 0x55F58B62FE399A9Bull:
    case 0x895DCFB4698674C9ull:
    case 0xCBB3608EE82081CEull:
    case 0xEA9F883BDDE03F25ull:
    case 0x08584BD1E6D5028Full:
    case 0x0C193C41D7E53FD3ull:
    case 0x16CFD25ABCDDB94Eull:
    case 0x1C20467F01ED5D89ull:
    case 0x560614D4B5362510ull:
    case 0x568CC7DB2DA2B00Bull:
    case 0xCFFBC2925714DF35ull:
    case 0xED711D804A7D349Cull:
    case 0x7D90D2B4E5F7B682ull:
    case 0x7E61DEB7D20A1709ull:
    case 0xB5420FA979ACD641ull:
    case 0x8618285D86AEC909ull:
    case 0xD26887942AEDDDC6ull:
    case 0xD7FEAF17C2AFD118ull:
    case 0x6442E99B24BDFAB4ull:
    case 0x13066B13F0A0EA11ull:
    case 0x59791CA11BEAE9E6ull:
    case 0x5EBF4ADCC6B66A5Aull:
    case 0xF2BC1ABE7FE3E12Aull:
    case 0x6652173C0D388D13ull:
    case 0x6FFAB5DFE61D6A06ull:
    case 0xAFD758C5B0C02604ull:
    case 0xCFAD082CABF447A9ull:
    case 0xD5EB02416EA6AA82ull:
    case 0x192B8E7233431AB2ull:
    case 0x99C31C733F25BFC5ull:
    case 0x047A20AA90AD25A6ull:
    case 0xD97D0242193AB931ull:
    case 0x44A9F41AFDE31DEDull:
    case 0x75691FE93672D757ull:
    case 0x0C6A7F2CD96BA89Aull:
    case 0xA65A49DF750B91AEull:
    case 0xAB23D30A68850FA4ull:
    case 0x969EC4B3DBF5952Aull:
    case 0x575318448FBD32EAull:
    case 0xBFAF3D9680FAF84Aull:
    case 0x2A14D691EE772826ull:
    case 0x0309AB028BDB9FDCull:
    case 0xCC6FFA99B91E0EFCull:
    case 0x0F03683D848CC760ull:
    case 0x4B847FD75D0C01AAull:
    case 0x97A08EC5E58CA267ull:
    case 0x778EAF02CB3EEEEBull:
    case 0xEDFA1696DFAA29EFull:
    case 0xFDF5C2281251A7ECull:
    case 0xE87223F8BC3B8547ull:
    case 0x302FF9A2AA99315Bull:
    case 0xFE37866B9CC07C4Cull:
    case 0x879D40B162C2AFA6ull:
    case 0x88C196C67D49FB05ull:
    case 0xEFD6DB54B79843AAull:
    case 0x134DBE063DED7CF7ull:
    case 0xB296653CEE857CE8ull:
    case 0xBF02DDDA499ADDB5ull:
    case 0x70D4F90A3421A63Bull:
    case 0x762C1D88D60CAC6Eull:
    case 0x5B0D5C1759968CECull:
    case 0xB60F8316E79B116Dull:
    case 0xD23A06ED14825609ull:
    case 0xA222228308F4B874ull:
    case 0x1DE2344762D1AE35ull:
    case 0xCE9DC6B2D62696E0ull:
    case 0x3F2BDF2ECE34FAD6ull:
    case 0x4B82B05DFBDE3A99ull:
    case 0x8D4C9CA7B13B15D0ull:
    case 0x5885467E66E0494Dull:
    case 0x08ADEC6B6C8DF312ull:
    case 0xEFD72B9234D304F3ull:
    case 0xCA84E292EA0B8CD3ull:
    case 0xBCFB5D1318C82A0Eull:
    case 0x1484A0E459DAA87Eull:
    case 0x115D54F1C14FDA93ull:
    case 0x5024FE6DF99FBFD5ull:
    case 0xFFE64C367C8FF442ull:
    case 0x6A27F4C73C40C1A5ull:
    case 0x2190BED3ECEB9AE7ull:
    case 0x1782B2A3176DB5F1ull:
    case 0xCA1DD9726ADFE8A4ull:
    case 0x8E9AFE80626AEE27ull:
    case 0xC9B528B5CB1222A6ull:
    case 0xD3DC4A2C27EBE4E7ull:
    case 0xFF89AC1327885E72ull:
    case 0x06CF752F2E7B4B9Cull:
    case 0x295DD86469A6A4C9ull:
    case 0x44BEF7812CAA1D0Eull:
    case 0x8CC3E571D2F493D1ull:
        return true;
    default: break;
    }
    return d->ret == '-' && d->args[0] == 'e' &&
           (d->id == 0x519147A7E5AB0182ull || d->id == 0x1CE39AED1B36A1F5ull ||
            d->id == 0x805795B80008F164ull || !strncmp(d->name, "Task", 4) || !strcmp(d->name, "DriveVehicleToPointFast") ||
            !strcmp(d->name, "PutPedDirectlyIntoCoverFromTarget") || !strcmp(d->name, "ClearPedTaskTarget") ||
            !strcmp(d->name, "ClearPedTaskAimTarget") ||
            !strncmp(d->name, "FleePed", 7) || !strncmp(d->name, "FleeCoord", 9) ||
             !strncmp(d->name, "ClearPedTasks", 13) || !strcmp(d->name, "StopAnimTask"));
}

constexpr uint64_t kAttachEntity = 0x54F86920946442C7ull;  // ATTACH_ENTITY_TO_ENTITY
constexpr uint64_t kSetEntityHealth = 0x742054EA53D89812ull;  // SET_ENTITY_HEALTH
constexpr uint64_t kIntoVehicle = 0x61E3F9C208A4F29Dull;   // SET_PED_INTO_VEHICLE
constexpr uint64_t kWarpIntoVehicle = 0xEE3A097B6582F6EBull;  // TASK_WARP_PED_INTO_VEHICLE

int callTyped(lua_State* L, const NativeDef* d, int first, Vm* owner = nullptr) {
    // Restrict the named fishing query to finite coordinates and one turn in radians.
    if (first == 1 && d->id == 0x96F1441FCF093B9Aull && !strcmp(d->name, "DoesPedPassFishingPositionCheck")) {
        if (!lua_isinteger(L, 1)) return luaL_argerror(L, 1, "expected a ped handle");
        float xyz[4]{};
        int angleIndex = 3;
        if (nativeVec(L, 2, xyz) >= 3) {
            if (lua_gettop(L) != 3) return luaL_error(L, "expected ped, vector, angle");
        } else if (lua_type(L, 2) == LUA_TTABLE) {
            if (lua_gettop(L) != 3) return luaL_error(L, "expected ped, vector, angle");
            for (int j = 0; j < 3; ++j) {
                lua_rawgeti(L, 2, j + 1);
                const bool valid = lua_type(L, -1) == LUA_TNUMBER;
                const double value = lua_tonumber(L, -1);
                lua_pop(L, 1);
                if (!valid || !std::isfinite(value) || std::abs(value) > 100000.0) return luaL_argerror(L, 2, "invalid coordinate");
                xyz[j] = static_cast<float>(value);
            }
        } else {
            if (lua_gettop(L) != 5) return luaL_error(L, "expected ped, x, y, z, angle");
            for (int j = 0; j < 3; ++j) {
                const double value = lua_tonumber(L, j + 2);
                if (lua_type(L, j + 2) != LUA_TNUMBER || !std::isfinite(value) || std::abs(value) > 100000.0)
                    return luaL_argerror(L, j + 2, "invalid coordinate");
                xyz[j] = static_cast<float>(value);
            }
            angleIndex = 5;
        }
        for (int j = 0; j < 3; ++j)
            if (!std::isfinite(xyz[j]) || std::abs(xyz[j]) > 100000.0f) return luaL_argerror(L, 2, "invalid coordinates");
        const double angle = lua_tonumber(L, angleIndex);
        if (lua_type(L, angleIndex) != LUA_TNUMBER || !std::isfinite(angle) || std::abs(angle) > 3.1415927410125732)
            return luaL_argerror(L, angleIndex, "expected angle in radians from -pi to pi");
        Entity ped = entityOf(lua_tointeger(L, 1));
        if (!ped.valid()) { lua_pushboolean(L, false); return 1; }
        vimp::gamehost::detail::ScriptCells query(d->id);
        query.push(ped.a);
        query.push(ped.b);
        query.push_vec3(xyz[0], xyz[1], xyz[2]);
        query.push_float(static_cast<float>(angle));
        const auto* result = query.finish();
        lua_pushboolean(L, result && (result[0] & 0xff));
        return 1;
    }
    // Each named call updates one local buddy reference, never a group membership.
    if (first == 1 && ((d->id == 0xCB3636BCC4F7AAC1ull && !strcmp(d->name, "AddPedBuddyReference")) ||
                       (d->id == 0x8453F121B238CB53ull && !strcmp(d->name, "DropPedBuddyReference")))) {
        if (!owner || owner->name.empty() || !g_env.ownsLocalScriptPed || !g_env.pedTakesOrders ||
            lua_gettop(L) != 2 || !lua_isinteger(L, 1) || !lua_isinteger(L, 2)) return 0;
        const auto a = lua_tointeger(L, 1);
        const auto b = lua_tointeger(L, 2);
        if (a <= 0 || b <= 0 || a > INT32_MAX || b > INT32_MAX || a == b) return 0;
        const Entity ped = entityOf(a);
        const Entity other = entityOf(b);
        if (!ped.valid() || !other.valid() || (ped.a == other.a && ped.b == other.b)) return 0;
        const auto check = [](Entity e, uint64_t id) {
            vimp::gamehost::detail::ScriptCells query(id);
            query.push(e.a);
            query.push(e.b);
            const auto* result = query.finish();
            return result && (result[0] & 0xff);
        };
        const auto eligible = [&](Entity e) {
            return g_env.ownsLocalScriptPed(owner->name, e) && check(e, 0xD225B15A307E896Eull) &&
                   check(e, 0xB24B442EEC7E6F09ull) && g_env.pedTakesOrders(e);
        };
        if (!eligible(ped) || !eligible(other)) return 0;
        vimp::gamehost::detail::ScriptCells call(d->id);
        call.push(ped.a);
        call.push(ped.b);
        call.push(other.a);
        call.push(other.b);
        call.finish();
        return 0;
    }
    // The owner may clear only its own ped's local reference slots.
    if (first == 1 && d->id == 0x00D2F92BE706DCA6ull && !strcmp(d->name, "ClearPedBuddyReferences")) {
        if (!owner || owner->name.empty() || !g_env.ownsLocalScriptPed || !g_env.pedTakesOrders ||
            lua_gettop(L) != 1 || !lua_isinteger(L, 1)) return 0;
        const auto h = lua_tointeger(L, 1);
        if (h <= 0 || h > INT32_MAX) return 0;
        const Entity ped = entityOf(h);
        if (!ped.valid() || !g_env.ownsLocalScriptPed(owner->name, ped)) return 0;
        const auto check = [&](uint64_t id) {
            vimp::gamehost::detail::ScriptCells query(id);
            query.push(ped.a);
            query.push(ped.b);
            const auto* result = query.finish();
            return result && (result[0] & 0xff);
        };
        if (!check(0xD225B15A307E896Eull) || !check(0xB24B442EEC7E6F09ull) ||
            !g_env.pedTakesOrders(ped)) return 0;
        vimp::gamehost::detail::ScriptCells call(d->id);
        call.push(ped.a);
        call.push(ped.b);
        call.finish();
        return 0;
    }
    // Readiness does not establish ownership. Scope this check to the new named calls.
    if (first == 1) {
        bool requiresOwnedPed = false;
        switch (d->id) {
        case 0x5C14911DCD0BCDF9ull: requiresOwnedPed = !strcmp(d->name, "SetPedAiScalar184"); break;
        case 0x2B88CDD863B13AF6ull: requiresOwnedPed = !strcmp(d->name, "SetPedComponent43Mode1C8"); break;
        case 0x4370DDF79A0D1F61ull: requiresOwnedPed = !strcmp(d->name, "ApplyAllPedMeleeActionDisableFlags"); break;
        case 0x9DE5C2D4763927E9ull: requiresOwnedPed = !strcmp(d->name, "ClearAllPedMeleeActionDisableFlags"); break;
        case 0xDFF0F2C237224174ull: requiresOwnedPed = !strcmp(d->name, "ResetPedBuddyAreas"); break;
        case 0x45E5B9B501DFA9A8ull: requiresOwnedPed = !strcmp(d->name, "AddPedBuddyAreaDefault"); break;
        case 0xD7E6EB2F7F2ABEB3ull: requiresOwnedPed = !strcmp(d->name, "ApplyPedComponent47Override4"); break;
        case 0x16949799D9A3FD3Aull: requiresOwnedPed = !strcmp(d->name, "ClearPedComponent47Override4"); break;
        case 0xF2D80404A37AEBABull: requiresOwnedPed = !strcmp(d->name, "TaskCoordinateInvestigation"); break;
        case 0xB18F2271E4EB8ABEull: requiresOwnedPed = !strcmp(d->name, "TaskFollowPavementAtCoord"); break;
        case 0xB0E190742894A84Bull: requiresOwnedPed = !strcmp(d->name, "TaskGoDirectToCoord"); break;
        case 0xE56DFA02B0C7B1A4ull: requiresOwnedPed = !strcmp(d->name, "ChangePedComponent43Flag3"); break;
        case 0x62B93B18D3732493ull: requiresOwnedPed = !strcmp(d->name, "ClearPedInventoryOverride50"); break;
        default: break;
        }
        if (requiresOwnedPed) {
            if (!owner || owner->name.empty() || !g_env.ownsLocalScriptPed || !lua_isinteger(L, first)) return 0;
            const auto h = lua_tointeger(L, first);
            if (h <= 0 || h > INT32_MAX) return 0;
            const Entity ped = entityOf(h);
            if (!ped.valid() || !g_env.ownsLocalScriptPed(owner->name, ped)) return 0;
            const auto checkPed = [&](uint64_t id) {
                vimp::gamehost::detail::ScriptCells query(id);
                query.push(ped.a);
                query.push(ped.b);
                const auto* result = query.finish();
                return result && (result[0] & 0xff);
            };
            if (!checkPed(0xD225B15A307E896Eull) || !checkPed(0xB24B442EEC7E6F09ull)) return 0;
        }
    }
    // Closest ped, scalar coordinates and six explicit Boolean filters.
    // A legacy output marker at slot 7 always falls through to the normal marshaller.
    if (d->id == 0x58807E9B3CC54789ull && first == 1 && lua_gettop(L) == 10 &&
        !strcmp(d->name, "GetClosestPed") && lua_type(L, 1) == LUA_TNUMBER && lua_isboolean(L, 7)) {
        float value[4]{};
        for (int i = 0; i < 4; ++i) {
            const double v = lua_tonumber(L, i + 1);
            if (lua_type(L, i + 1) != LUA_TNUMBER || !std::isfinite(v) ||
                std::abs(v) > 100000.0 || (i == 3 && (v < 0 || v > 1000.0)))
                return luaL_argerror(L, i + 1, "expected bounded coordinates and radius in [0, 1000]");
            value[i] = static_cast<float>(v);
        }
        for (int i = 5; i <= 10; ++i)
            if (!lua_isboolean(L, i)) return luaL_argerror(L, i, "expected a Boolean filter");
        alignas(16) Entity selected{};
        static_assert(sizeof(selected) == 16);
        vimp::gamehost::detail::ScriptCells query(d->id);
        query.push_vec3(value[0], value[1], value[2]);
        query.push_float(value[3]);
        query.push(lua_toboolean(L, 5));
        query.push(lua_toboolean(L, 6));
        query.push(reinterpret_cast<uint64_t>(&selected));
        for (int i = 7; i <= 10; ++i) query.push(lua_toboolean(L, i));
        const auto* status = query.finish();
        const int ped = status && (*status & 0xff) && selected.valid() ? handleOf(selected) : 0;
        lua_pushboolean(L, ped != 0);
        lua_pushinteger(L, ped);
        return 2;
    }

    // Named single-handle form. The native leaves the output untouched on failure.
    if (first == 1 && d->id == 0x613CF8BE307985DCull && lua_gettop(L) == 1 &&
        !strcmp(d->name, "GetVehicleTrailerVehicle")) {
        if (!lua_isinteger(L, first))
            return luaL_argerror(L, first, "expected an integer vehicle handle");
        const auto h = lua_tointeger(L, first);
        int trailer = 0;
        if (h > 0 && h <= INT32_MAX) {
            const Entity vehicle = entityOf(h);
            if (vehicle.valid()) {
                alignas(16) Entity output{};
                static_assert(sizeof(output) == 16);
                vimp::gamehost::detail::ScriptCells query(d->id);
                query.push(vehicle.a);
                query.push(vehicle.b);
                query.push(reinterpret_cast<uint64_t>(&output));
                const auto* result = query.finish();
                if (result && (result[0] & 0xff) && output.valid()) trailer = handleOf(output);
            }
        }
        lua_pushboolean(L, trailer > 0);
        lua_pushinteger(L, trailer > 0 ? trailer : 0);
        return 2;
    }
    int32_t sequenceId = 0;
    if (d->id == 0x63B77273C7BEBDD1ull) {
        auto* marker = static_cast<PointerArg*>(luaL_testudata(L, first, kPointerMeta));
        if (marker && marker->type == 'i') sequenceId = marker->i;
        else if (lua_isinteger(L, first) && lua_tointeger(L, first) >= INT32_MIN &&
                 lua_tointeger(L, first) <= INT32_MAX)
            sequenceId = static_cast<int32_t>(lua_tointeger(L, first));
        else return luaL_argerror(L, first, "expected sequence ID or initialized integer pointer");
    }
    // The handler's disabled branch ignores the key and forces the last flag off.
    if (first == 1 && d->id == 0x62B93B18D3732493ull && !strcmp(d->name, "ClearPedInventoryOverride50")) {
        if (lua_gettop(L) != 1 || !lua_isinteger(L, 1))
            return luaL_error(L, "expected one ped handle");
        const auto h = lua_tointeger(L, 1);
        if (h <= 0 || h > INT32_MAX) return 0;
        const Entity ped = entityOf(h);
        if (!ped.valid() || !g_env.pedTakesOrders || !g_env.pedTakesOrders(ped)) return 0;
        vimp::gamehost::detail::ScriptCells clear(d->id);
        clear.push(ped.a);
        clear.push(ped.b);
        clear.push(0);
        clear.push(0);
        clear.push(0);
        (void)clear.finish();
        return 0;
    }
    // Both key predicates consume a QWORD even through their legacy any aliases.
    NativeDef keyCall{};
    if (d->id == 0x68495DFA15517D68ull || d->id == 0xD6AEBF3B054E328Cull) {
        keyCall = *d;
        keyCall.args = "ki";
        d = &keyCall;
    }
    // A 12-byte request handle is passed by value, never as an address.
    if (first == 1 && d->id == 0x9C41AE345C272F36ull && !strcmp(d->name, "IsRequestHandleValid")) {
        if (!lua_isinteger(L, first) || !lua_isinteger(L, first + 1))
            return luaL_error(L, "expected packed request ID/token and integer kind");
        const auto kind = lua_tointeger(L, first + 1);
        if (kind < INT32_MIN || kind > static_cast<int64_t>(UINT32_MAX))
            return luaL_argerror(L, first + 1, "expected a 32-bit request kind");
    }
    // Validate before nativeInit and before constructing objects a Lua error would skip.
    if (strchr(d->args, 'k')) {
        int index = first;
        for (const char* arg = d->args; *arg; ++arg) {
            if (*arg == 'k' && !lua_isinteger(L, index))
                return luaL_argerror(L, index, "expected exact 64-bit integer");
            float vec[4];
            index += (*arg == 'v' && nativeVec(L, index, vec) < 3 && lua_type(L, index) != LUA_TTABLE) ? 3 : 1;
        }
    }
    // Before anything is pushed or allocated, so the Lua error jumps over nothing.
    if (refusedNative(d->id)) return luaL_error(L, "%s is not available: it hangs the game with these arguments", d->name);
    // Restricted adapters that choose their native conditionally still use the
    // declared-ID ScriptCells transport and complete each call synchronously.
    std::optional<vimp::gamehost::detail::ScriptCells> adapterCells;
    auto beginCells = [&](uint64_t id) { adapterCells.emplace(id); };
    auto pushCell = [&](uint64_t value) { adapterCells->push(value); };
    auto pushFloatCell = [&](float value) { adapterCells->push_float(value); };
    auto finishCells = [&]() {
        const auto* result = adapterCells->finish();
        adapterCells.reset();
        return result;
    };
    // The raw capacity test can report free space even for a missing entity.
    if (first == 1 && d->id == 0xE53F76C4D9FAB147ull && !strcmp(d->name, "CanAddOwnedEntity")) {
        if (lua_gettop(L) != 1 || !lua_isinteger(L, 1))
            return luaL_argerror(L, 1, "expected one mapped entity handle");
        const Entity entity = entityOf(lua_tointeger(L, 1));
        if (!entity.valid()) {
            lua_pushboolean(L, 0);
            return 1;
        }
        const auto query = [&](uint64_t id) {
            vimp::gamehost::detail::ScriptCells call(id);
            call.push(entity.a);
            call.push(entity.b);
            const auto* result = call.finish();
            return result && (result[0] & 0xff);
        };
        lua_pushboolean(L, query(0xD1F0E9882BD42914ull) && query(d->id));  // DoesEntityExist
        return 1;
    }
    // Named output overloads only. Keep the raw hash and explicit marker paths intact.
    if (first == 1 && (
        (d->id == 0x13EB5E998516C3BAull && lua_gettop(L) == 1 && !strcmp(d->name, "GetPlayerFreeAimClosestEntity")) ||
        (d->id == 0x6637598F5199C222ull && lua_gettop(L) == 1 && !strcmp(d->name, "GetPlayerTargetEntity")) ||
        (d->id == 0x3CD0DB1EC11E0857ull && lua_gettop(L) == 3 && lua_type(L, 2) != LUA_TUSERDATA && !strcmp(d->name, "GetPlayerInteractionTargetEntity")))) {
        const bool interaction = d->id == 0x3CD0DB1EC11E0857ull;
        if (!lua_isinteger(L, 1)) return luaL_argerror(L, 1, "expected a local player index");
        if (interaction && (lua_type(L, 2) != LUA_TBOOLEAN || lua_type(L, 3) != LUA_TBOOLEAN))
            return luaL_error(L, "expected two interaction flags");
        int handle = 0;
        // 1.0.2.1 resolves only index zero. Avoid truncating arbitrary values to a byte.
        if (lua_tointeger(L, 1) == 0) {
            alignas(16) Entity target{};
            beginCells(d->id);
            pushCell(0);
            pushCell(reinterpret_cast<uint64_t>(&target));
            if (interaction) {
                pushCell(lua_toboolean(L, 2) ? 1 : 0);
                pushCell(lua_toboolean(L, 3) ? 1 : 0);
            }
            const auto* result = finishCells();
            if (result && (result[0] & 0xff) && target.valid()) handle = handleOf(target);
        }
        lua_pushboolean(L, handle != 0);
        lua_pushinteger(L, handle);
        return 2;
    }
    if (first == 1 && d->id == 0xC4007492FEC69C85ull && lua_gettop(L) == 1 &&
        !strcmp(d->name, "GetDiscoverableNameHashAndTypeForEntity")) {
        if (!lua_isinteger(L, 1)) return luaL_argerror(L, 1, "expected a mapped entity handle");
        const auto handle = lua_tointeger(L, 1);
        const Entity subject = handle > 0 && handle <= INT32_MAX ? entityOf(handle) : Entity{};
        uint32_t hash = 0, type = 4;
        if (subject.valid()) {
            beginCells(d->id);
            pushCell(subject.a);
            pushCell(subject.b);
            pushCell(reinterpret_cast<uint64_t>(&type));
            const auto* result = finishCells();
            if (result) hash = static_cast<uint32_t>(result[0]);
            else type = 4;
        }
        lua_pushinteger(L, hash);
        lua_pushinteger(L, type);
        return 2;
    }

    // Model-only lookup. The two optional keys must stay zero to bypass the
    // unguarded secondary registry. Leave the legacy three-cell ABI intact.
    if (first == 1 && d->id == 0xCE0179A02562841Dull &&
        !strcmp(d->name, "GetStandardNameHashForPedModel")) {
        if (lua_gettop(L) != 1 || !lua_isinteger(L, 1))
            return luaL_error(L, "expected one exact 64-bit model key");
        beginCells(d->id);
        pushCell(static_cast<uint64_t>(lua_tointeger(L, 1)));
        pushCell(0);
        pushCell(0);
        const auto result = finishCells();
        lua_pushinteger(L, result ? static_cast<int32_t>(result[0]) : 0);
        return 1;
    }
    // The native reads only the low byte of its player argument. Do not let
    // truncated user-supplied indices select the local player on the named path.
    if (first == 1 && d->id == 0xA0AE833CB17398C0ull &&
        !strcmp(d->name, "ClearLocalPlayerPositionOffsetFromVehicle")) {
        if (lua_gettop(L) != 0)
            return luaL_error(L, "expected no arguments for local vehicle offset reset");
        beginCells(d->id);
        pushCell(0);
        finishCells();
        return 0;
    }
    // Limit the named movement override to the range observed in scripts.
    if (first == 1 && d->id == 0x80F03F9F84F9BF26ull &&
        !strcmp(d->name, "SetScriptedPlayerMoveSpeedMultiplier")) {
        const int count = lua_gettop(L);
        if (count < 1 || count > 2 || lua_type(L, 1) != LUA_TNUMBER ||
            (count == 2 && lua_type(L, 2) != LUA_TBOOLEAN))
            return luaL_error(L, "expected a speed multiplier and optional boolean");
        const double value = lua_tonumber(L, 1);
        if (!(value >= 0.0 && value <= 10.0))
            return luaL_argerror(L, 1, "expected a finite multiplier from 0 to 10");
        const float multiplier = static_cast<float>(value);
        uint32_t bits;
        memcpy(&bits, &multiplier, sizeof(bits));
        beginCells(d->id);
        pushCell(bits);
        pushCell(count == 2 && lua_toboolean(L, 2) ? 1 : 0);
        finishCells();
        return 0;
    }
    // Avoid truncating a large positive score into the negative reset sentinel.
    if (first == 1 && d->id == 0xEA51341D15921F32ull &&
        !strcmp(d->name, "SetMaxWantedScore")) {
        if (lua_gettop(L) != 1 || !lua_isinteger(L, 1))
            return luaL_error(L, "expected one signed integer wanted score");
        const auto score = lua_tointeger(L, 1);
        if (score < INT32_MIN || score > INT32_MAX)
            return luaL_argerror(L, 1, "wanted score must fit a signed 32-bit integer");
    }
    // The named form accepts only the two selector values used by coastguardstealhelis.
    // Numeric and raw calls retain the original ped and integer signature.
    if (first == 1 && d->id == 0xD552A25ECFC8B5DDull && !strcmp(d->name, "ApplyLocalSpecialFocusSelector")) {
        if (lua_gettop(L) != first || lua_type(L, first) != LUA_TBOOLEAN)
            return luaL_argerror(L, first, "expected one boolean for the local focus selector");
        const bool enabled = lua_toboolean(L, first) != 0;
        if (!g_env.pedTakesOrders) return 0;
        beginCells(0x6471F11FF69D8A77ull);
        const auto* local = finishCells();
        if (!local) return 0;
        Entity ped{};
        static_assert(sizeof(ped) == 16);
        memcpy(&ped, local, sizeof(ped));
        if (!ped.valid()) return 0;
        beginCells(0xD225B15A307E896Eull);
        pushCell(ped.a);
        pushCell(ped.b);
        const auto* check = finishCells();
        if (!check || !(check[0] & 0xff) || !g_env.pedTakesOrders(ped)) return 0;
        beginCells(d->id);
        pushCell(ped.a);
        pushCell(ped.b);
        pushCell(enabled ? 0x25A7CF01u : 0u);
        finishCells();
        return 0;
    }
    // Local slot only. The paired cleanup restores the game default, not a saved value.
    const bool setLocalState = d->id == 0xFB9613A8A15AECAFull &&
        !strcmp(d->name, "ApplyLocalPlayerStateHashOverride");
    if (first == 1 && (setLocalState || (d->id == 0xDAAF288E4A0E2383ull &&
            !strcmp(d->name, "ClearLocalPlayerStateHashOverride")))) {
        if (lua_gettop(L) != (setLocalState ? 1 : 0) ||
            (setLocalState && (!lua_isinteger(L, 1) || lua_tointeger(L, 1) != 0x5F6F612F)))
            return luaL_error(L, "expected only the observed override key 0x5F6F612F or no arguments for reset");
        vimp::gamehost::detail::ScriptCells stateCall(d->id);
        stateCall.push(0);
        if (setLocalState) stateCall.push(0x5F6F612Fu);
        stateCall.finish();
        return 0;
    }
    // shared.cs uses slot 0, part 1. Never forward a caller-supplied slot index.
    if (first == 1 && d->id == 0xFBAEC2554BC03245ull && !strcmp(d->name, "ResetLocalSpecialAbilitySlotZeroPartOne")) {
        if (lua_gettop(L) != 0) return luaL_argerror(L, first, "expected no arguments");
        if (!g_env.pedTakesOrders) return 0;
        beginCells(0x6471F11FF69D8A77ull);
        const auto* local = finishCells();
        if (!local) return 0;
        Entity ped{};
        static_assert(sizeof(ped) == 16);
        memcpy(&ped, local, sizeof(ped));
        if (!ped.valid()) return 0;
        beginCells(0xD225B15A307E896Eull);
        pushCell(ped.a);
        pushCell(ped.b);
        const auto* check = finishCells();
        if (!check || !(check[0] & 0xff) || !g_env.pedTakesOrders(ped)) return 0;
        beginCells(d->id);
        pushCell(ped.a);
        pushCell(ped.b);
        pushCell(0);
        pushCell(1);
        finishCells();
        return 0;
    }
    // Both handlers read slot[scriptIndex] unchecked. The local forms only query slot zero.
    if (first == 1 &&
        ((d->id == 0x82569A0F4E9DDC34ull && !strcmp(d->name, "IsLocalSpecialAbilitySlotZeroActive")) ||
         (d->id == 0xA062B76B21937A68ull && !strcmp(d->name, "IsLocalSpecialAbilitySlotZeroEnabled")))) {
        const auto missing = [L]() { lua_pushboolean(L, false); return 1; };
        if (lua_gettop(L) != 0) return luaL_argerror(L, first, "expected no arguments");
        if (!g_env.pedTakesOrders) return missing();
        beginCells(0x6471F11FF69D8A77ull);
        const auto* local = finishCells();
        if (!local) return missing();
        Entity ped{};
        static_assert(sizeof(ped) == 16);
        memcpy(&ped, local, sizeof(ped));
        if (!ped.valid()) return missing();
        beginCells(0xD225B15A307E896Eull);
        pushCell(ped.a);
        pushCell(ped.b);
        const auto* check = finishCells();
        if (!check || !(check[0] & 0xff) || !g_env.pedTakesOrders(ped)) return missing();
        beginCells(d->id);
        pushCell(ped.a);
        pushCell(ped.b);
        pushCell(0);
        const auto* result = finishCells();
        lua_pushboolean(L, result && (result[0] & 0xff));
        return 1;
    }
    if (first == 1 && d->id == 0x8D34043E3C6231B9ull && !strcmp(d->name, "IsLocalPlayerTeleportInactive")) {
        if (lua_gettop(L) != 0) return luaL_argerror(L, first, "expected no arguments");
        beginCells(d->id);
        pushCell(0); // Player 0 only. The second legacy Boolean is never read.
        pushCell(0);
        const auto* result = finishCells();
        lua_pushboolean(L, result && (result[0] & 0xff));
        return 1;
    }
    // The second slot is compared to record keys. Disable the separate third-slot registry.
    if (first == 1 && d->id == 0xDC3E99DC717BEE65ull &&
        !strcmp(d->name, "BuildDiscoverableCharacterNameHashFromKey")) {
        if (lua_gettop(L) != 2 || !lua_isinteger(L, 1))
            return luaL_argerror(L, 1, "expected a model and one key");
        if (!lua_isinteger(L, 2))
            return luaL_argerror(L, 2, "expected an integer key");
        const auto key = lua_tointeger(L, 2);
        if (key < INT32_MIN || key > 0xffffffffLL)
            return luaL_argerror(L, 2, "key outside DWORD range");
        beginCells(d->id);
        pushCell(static_cast<uint64_t>(lua_tointeger(L, 1)));
        pushCell(static_cast<uint32_t>(key));
        pushCell(0);
        const auto* result = finishCells();
        lua_pushinteger(L, result ? static_cast<uint32_t>(result[0]) : 0);
        return 1;
    }
    // Restrict the named form to the three values observed in game scripts.
    if (first == 1 && d->id == 0x3F29BC097139E9E0ull &&
        !strcmp(d->name, "SetRelationshipState")) {
        if (lua_gettop(L) != 1 || !lua_isinteger(L, 1))
            return luaL_error(L, "expected one integer relationship state");
        const auto state = lua_tointeger(L, 1);
        if (state != 0 && state != 1 && state != 3)
            return luaL_argerror(L, 1, "supported relationship states are 0, 1 and 3");
        beginCells(d->id);
        pushCell(static_cast<uint32_t>(state));
        finishCells();
        return 0;
    }
    // Only update an existing local preset. Zero entity cells select the
    // coordinate path and the native checks the active preset before copying.
    const bool focusHeading = d->id == 0x1347937AA833A71Aull &&
        !strcmp(d->name, "AdjustLocalPlayerInteractiveFocusAtCoordsWithHeading");
    if (first == 1 && (focusHeading || (d->id == 0xB4C04754C63F26C5ull &&
            !strcmp(d->name, "AdjustLocalPlayerInteractiveFocusAtCoords")))) {
        if (lua_gettop(L) != (focusHeading ? 5 : 4) || !lua_isinteger(L, 4))
            return luaL_error(L, "expected x, y, z, preset key and heading only for the heading form");
        const auto key = lua_tointeger(L, 4);
        if (key < INT32_MIN || key > static_cast<lua_Integer>(UINT32_MAX))
            return luaL_error(L, "expected a 32-bit preset key");
        float xyz[3];
        for (int i = 0; i < 3; ++i) {
            const double v = lua_tonumber(L, i+1);
            if (lua_type(L, i+1) != LUA_TNUMBER || !std::isfinite(v) || std::abs(v) > 100000.0)
                return luaL_error(L, "expected finite coordinates within +/-100000");
            xyz[i] = static_cast<float>(v);
        }
        if (xyz[0] == 0 && xyz[1] == 0 && xyz[2] == 0)
            return luaL_error(L, "zero vector does not select a focus target");
        float heading = 0;
        if (focusHeading) {
            const double v = lua_tonumber(L, 5);
            if (lua_type(L, 5) != LUA_TNUMBER || !std::isfinite(v) || std::abs(v) > 3.1415927410125732)
                return luaL_error(L, "expected heading in radians from -pi to pi");
            heading = static_cast<float>(v);
        }
        vimp::gamehost::detail::ScriptCells focusCall(d->id);
        focusCall.push(0);
        focusCall.push_vec3(xyz[0], xyz[1], xyz[2]);
        focusCall.push(0);
        focusCall.push(0);
        if (focusHeading) focusCall.push(0);
        focusCall.push(static_cast<uint32_t>(key));
        if (focusHeading) {
            focusCall.push_float(heading);
            focusCall.push_vec3(0, 0, 0);
        }
        focusCall.finish();
        return 0;
    }
    // A single input pointer to a full object reference, never a script address.
    if (first == 1 && d->id == 0x24F3F576C9731D15ull && !strcmp(d->name, "GetObjectItemTypeHash")) {
        if (lua_gettop(L) != 1 || !lua_isinteger(L, 1))
            return luaL_argerror(L, 1, "expected one object handle");
        alignas(16) Entity object = entityOf(lua_tointeger(L, 1));
        static_assert(sizeof(object) == 16);
        if (!object.valid()) { lua_pushinteger(L, 0); return 1; }
        beginCells(d->id);
        pushCell(reinterpret_cast<uint64_t>(&object));
        const auto* result = finishCells();
        lua_pushinteger(L, result ? static_cast<int32_t>(result[0]) : 0);
        return 1;
    }
    if (first == 1 &&
        ((d->id == 0x0FF370C83441E757ull && !strcmp(d->name, "ConfigurePrivatePropFragmentBit31")) ||
         (d->id == 0x263424AFBCBFBE12ull && !strcmp(d->name, "ConfigurePrivatePropDamageBit0")))) {
        if (lua_gettop(L) != 2 || !lua_isinteger(L, 1) || !lua_isboolean(L, 2))
            return luaL_argerror(L, 1, "expected a local prop handle and a boolean");
        if (!ownsLocalProp(owner, lua_tointeger(L, 1)))
            return luaL_argerror(L, 1, "expected an unshared prop created by this resource");
        const auto object = entityOf(lua_tointeger(L, 1));
        beginCells(d->id);
        pushCell(object.a);
        pushCell(object.b);
        pushCell(lua_toboolean(L, 2) ? 1 : 0);
        finishCells();
        return 0;
    }
    // Signed negative bone indexes can pass an engine upper-bound-only check.
    // Scope the preflight to the named OBJECT calls. Keep raw/hash dispatch intact.
    if (first == 1 && (
            (d->id == 0x36281907A619C964ull && !strcmp(d->name, "HasEntityObjectJoint")) ||
            (d->id == 0x1BBAD5B14554E7F0ull && !strcmp(d->name, "GetDriveArticulatedJointSpeedStrength")) ||
            (d->id == 0xF7ADED1969731342ull && !strcmp(d->name, "GetObjectJointDriveMagnitude")) ||
            (d->id == 0x6289CDECA0F87635ull && !strcmp(d->name, "IsGroupJointBroken")) ||
            (d->id == 0xC7AE675388554FF1ull && !strcmp(d->name, "IsGroupJointLatched")))) {
        if (lua_gettop(L) != 2 || !lua_isinteger(L, 1) || !lua_isinteger(L, 2))
            return luaL_error(L, "expected object handle and bone index");
        const auto h = lua_tointeger(L, 1);
        const auto bone = lua_tointeger(L, 2);
        if (h <= 0 || h > INT32_MAX || bone < 0 || bone > INT32_MAX)
            return luaL_error(L, "expected positive handle and nonnegative int32 bone index");
        const Entity obj = entityOf(static_cast<int>(h));
        const bool scalar = d->id == 0x1BBAD5B14554E7F0ull || d->id == 0xF7ADED1969731342ull;
        bool present = false;
        if (obj.valid()) {
            beginCells(0x36281907A619C964ull);
            pushCell(obj.a); pushCell(obj.b); pushCell(static_cast<uint32_t>(bone));
            const auto result = finishCells();
            present = result && static_cast<uint32_t>(result[0]) != 0;
        }
        if (!present || d->id == 0x36281907A619C964ull) {
            if (scalar) lua_pushnumber(L, 0);
            else lua_pushboolean(L, present);
            return 1;
        }
    }
    // Only the named queries own these output buffers. Raw calls keep their original ABI.
    if (first == 1 && (
        (d->id == 0x04D5B3652DDC5779ull && !strcmp(d->name, "GetObjectEffectParamWord")) ||
        (d->id == 0x0BA017E7BE1AA375ull && !strcmp(d->name, "GetObjectEffectParamFloat")) ||
        (d->id == 0xEAD93914F4F2AE6Full && !strcmp(d->name, "TryGetObjectGuidWords")))) {
        const bool guid = d->id == 0xEAD93914F4F2AE6Full;
        const bool real = d->id == 0x0BA017E7BE1AA375ull;
        if (lua_gettop(L) != (guid ? 1 : 3) || !lua_isinteger(L, 1))
            return luaL_error(L, "expected an entity handle and any required effect keys");
        const auto handle = lua_tointeger(L, 1);
        uint32_t keys[2]{};
        if (!guid) {
            for (int i = 0; i != 2; ++i) {
                if (!lua_isinteger(L, 2 + i))
                    return luaL_error(L, "expected integer effect keys");
                const auto key = lua_tointeger(L, 2 + i);
                if (key < INT32_MIN || key > static_cast<int64_t>(UINT32_MAX))
                    return luaL_error(L, "effect keys must fit 32 bits");
                keys[i] = static_cast<uint32_t>(key);
            }
        }
        const Entity target = handle > 0 && handle <= INT32_MAX ? entityOf(static_cast<int>(handle)) : Entity{};
        alignas(16) uint32_t words[4]{};
        alignas(16) float number = 0;
        bool ok = false;
        if (target.valid()) {
            beginCells(d->id);
            pushCell(target.a);
            pushCell(target.b);
            if (!guid) { pushCell(keys[0]); pushCell(keys[1]); }
            pushCell(real ? reinterpret_cast<uint64_t>(&number) : reinterpret_cast<uint64_t>(words));
            const auto* result = finishCells();
            ok = result && (result[0] & 0xff) && (!real || std::isfinite(number));
        }
        lua_pushboolean(L, ok);
        if (real) lua_pushnumber(L, ok ? number : 0.0f);
        else for (int i = 0; i < (guid ? 4 : 1); ++i) lua_pushinteger(L, ok ? words[i] : 0);
        return guid ? 5 : 2;
    }
    // Local aliases require the creating resource's unshared prop and an observed scale range.
    if (first == 1 &&
        ((d->id == 0x9CD391093154AB0Bull && !strcmp(d->name, "SetLocalObjectFragmentDamageScale")) ||
         (d->id == 0xE809A77600466002ull && !strcmp(d->name, "SetLocalObjectBreakScale")))) {
        if (lua_gettop(L) != 2 || !lua_isinteger(L, 1))
            return luaL_argerror(L, 1, "expected a local prop handle and a scale");
        if (lua_type(L, 2) != LUA_TNUMBER)
            return luaL_argerror(L, 2, "expected a numeric scale");
        const double scale = lua_tonumber(L, 2);
        if (!std::isfinite(scale) || scale < 0 || scale > 100)
            return luaL_argerror(L, 2, "expected a finite scale from 0 to 100");
        const lua_Integer handle = lua_tointeger(L, 1);
        if (!owner || handle <= 0 || handle > INT32_MAX || !ownsLocalProp(owner, handle)) return 0;
        const Entity object = entityOf(handle);
        if (!object.valid()) return 0;
        beginCells(d->id);
        pushCell(object.a);
        pushCell(object.b);
        pushFloatCell(static_cast<float>(scale));
        finishCells();
        return 0;
    }
    // The named query accepts only a mapped handle. The legacy hash keeps its pointer ABI.
    if (first == 1 && d->id == 0xAA9383B0DA81FB6Cull && !strcmp(d->name, "GetObjectModelExtensionHash")) {
        if (lua_gettop(L) != 1 || !lua_isinteger(L, 1))
            return luaL_error(L, "expected one object handle");
        const auto handle = lua_tointeger(L, 1);
        alignas(16) Entity object = handle > 0 && handle <= INT32_MAX ? entityOf(static_cast<int>(handle)) : Entity{};
        static_assert(sizeof(object) == 16);
        uint32_t key = 0;
        if (object.valid()) {
            beginCells(d->id);
            pushCell(reinterpret_cast<uint64_t>(&object));
            const auto* result = finishCells();
            if (result) key = static_cast<uint32_t>(result[0]);
        }
        lua_pushinteger(L, key);
        return 1;
    }
    // Only script-observed effect keys on props created privately by this VM.
    if (first == 1 &&
        ((d->id == 0xF96D5A8E41EFEA9Dull && !strcmp(d->name, "ApplyLocalObjectEffectBool")) ||
         (d->id == 0x95D8CC32BFAFCE0Bull && !strcmp(d->name, "ApplyLocalObjectEffectFloat")) ||
         (d->id == 0x76F4E17736ADDD93ull && !strcmp(d->name, "ApplyLocalObjectEffectInt")))) {
        if (lua_gettop(L) != 4 || !lua_isinteger(L, 1) ||
            !lua_isinteger(L, 2) || !lua_isinteger(L, 3))
            return luaL_error(L, "expected local object, group key, parameter key and value");
        const auto handle = lua_tointeger(L, 1);
        const auto group = lua_tointeger(L, 2);
        const auto param = lua_tointeger(L, 3);
        if (group < INT32_MIN || group > static_cast<int64_t>(UINT32_MAX) ||
            param < INT32_MIN || param > static_cast<int64_t>(UINT32_MAX))
            return luaL_error(L, "effect keys must fit 32 bits");
        const auto g = static_cast<uint32_t>(group);
        const auto p = static_cast<uint32_t>(param);
        const bool flag = d->id == 0xF96D5A8E41EFEA9Dull;
        const bool real = d->id == 0x95D8CC32BFAFCE0Bull;
        uint32_t word = 0;
        float fraction = 0;
        if (flag) {
            if (g != 0x2DEEFADDu || (p != 0x41A508E6u && p != 0x267D2908u) || !lua_isboolean(L, 4))
                return luaL_error(L, "unsupported Boolean effect key or value");
            word = lua_toboolean(L, 4) ? 1 : 0;
        } else if (real) {
            if (g != 0x2DEEFADDu || p != 0x6C041910u || lua_type(L, 4) != LUA_TNUMBER)
                return luaL_error(L, "unsupported float effect key or value");
            const double value = lua_tonumber(L, 4);
            if (!std::isfinite(value) || value < 0 || value > 1)
                return luaL_argerror(L, 4, "expected finite value in [0, 1]");
            fraction = static_cast<float>(value);
        } else {
            if (g != 0x8BC157A3u || p != 0x888E1F12u || !lua_isinteger(L, 4) ||
                lua_tointeger(L, 4) < INT32_MIN || lua_tointeger(L, 4) > INT32_MAX)
                return luaL_error(L, "expected mission timer key and signed 32-bit value");
            word = static_cast<uint32_t>(lua_tointeger(L, 4));
        }
        if (!ownsLocalProp(owner, handle))
            return luaL_argerror(L, 1, "expected an unshared prop created by this resource");
        const auto object = entityOf(handle);
        beginCells(d->id);
        pushCell(object.a); pushCell(object.b);
        pushCell(g); pushCell(p);
        if (real) pushFloatCell(fraction);
        else pushCell(word);
        finishCells();
        return 0;
    }
    // Named position only. The SDK owns 16 result cells; this handler writes ten.
    if (first == 1 && d->id == 0xFCE6DF4CC56FA9C8ull && !strcmp(d->name, "GetObjectPathSamplePosition")) {
        if (lua_gettop(L) != 2 || !lua_isinteger(L, 1) || lua_type(L, 2) != LUA_TNUMBER)
            return luaL_error(L, "expected object and numeric path sample");
        const auto h = lua_tointeger(L, 1);
        const double sample = lua_tonumber(L, 2);
        if (!(sample >= 0 && sample <= 100000))
            return luaL_error(L, "path sample outside 0..100000");
        const Entity object = h > 0 && h <= INT32_MAX ? entityOf(static_cast<int>(h)) : Entity{};
        float xyz[3]{};
        if (object.valid()) {
            beginCells(d->id);
            pushCell(object.a);
            pushCell(object.b);
            pushFloatCell(static_cast<float>(sample));
            const auto* result = finishCells();
            if (result) std::memcpy(xyz, result + 2, sizeof(xyz));
        }
        for (float v : xyz) lua_pushnumber(L, v);
        return 3;
    }
    // Only named, resource-owned prop calls. The native also accepts a ped and
    // redirects to its held item, so reject that path before dispatch.
    if (first == 1 && (
            (d->id == 0x13271B19192BEE83ull && !strcmp(d->name, "ApplyPrivateFishingRodScalar94")) ||
            (d->id == 0x73406ED11F4030B6ull && !strcmp(d->name, "ApplyPrivateFishingRodLineTension")) ||
            (d->id == 0x0F456975F69039B3ull && !strcmp(d->name, "ApplyPrivateFishingRodStateFlags")) ||
            (d->id == 0x778A1EDA835E6355ull && !strcmp(d->name, "ApplyPrivateFishingRodBit13")) ||
            (d->id == 0xD24BF2C8F2E87588ull && !strcmp(d->name, "ApplyPrivateFishingRodScalar9c")))) {
        const bool flags = d->id == 0x0F456975F69039B3ull;
        const bool toggle = d->id == 0x778A1EDA835E6355ull;
        if (lua_gettop(L) != (flags ? 3 : 2) || !lua_isinteger(L, 1) ||
            !ownsLocalProp(owner, lua_tointeger(L, 1)))
            return luaL_argerror(L, 1, "expected an unshared prop created by this resource");
        const auto rod = entityOf(lua_tointeger(L, 1));
        if (flags) {
            if (!lua_isinteger(L, 2))
                return luaL_argerror(L, 2, "expected an integer state mask");
            const auto mask = lua_tointeger(L, 2);
            if (mask != 128 && mask != 256 && mask != 2048)
                return luaL_argerror(L, 2, "expected 128, 256 or 2048");
        }
        float scalar = 0;
        if (flags || toggle) {
            if (!lua_isboolean(L, flags ? 3 : 2))
                return luaL_argerror(L, flags ? 3 : 2, "expected boolean");
        } else {
            const double v = lua_tonumber(L, 2);
            if (lua_type(L, 2) != LUA_TNUMBER || !std::isfinite(v) || v < 0 || v > 1)
                return luaL_argerror(L, 2, "expected a finite value from 0 to 1");
            scalar = static_cast<float>(v);
        }
        beginCells(0x5C8A0210F5D85AB9ull);
        pushCell(rod.a); pushCell(rod.b);
        const auto typeResult = finishCells();
        if (!typeResult || !(typeResult[0] & 0xff))
            return luaL_argerror(L, 1, "expected an object, not a ped or vehicle");
        beginCells(d->id);
        pushCell(rod.a); pushCell(rod.b);
        if (flags) pushCell(static_cast<uint32_t>(lua_tointeger(L, 2)));
        if (flags || toggle) pushCell(lua_toboolean(L, flags ? 3 : 2) ? 1 : 0);
        else pushFloatCell(scalar);
        finishCells();
        return 0;
    }
    // Remove only an existing drive on this resource's private object.
    if (first == 1 && d->id == 0x40BAB5B3BF4A5426ull && !strcmp(d->name, "DisableLocalObjectJointDrive")) {
        if (lua_gettop(L) != 2 || !lua_isinteger(L, 1) || !lua_isinteger(L, 2))
            return luaL_error(L, "expected local object and joint index");
        const auto h = lua_tointeger(L, 1);
        const auto bone = lua_tointeger(L, 2);
        if (bone <= 0 || bone > INT16_MAX)
            return luaL_error(L, "expected positive int16 joint index");
        if (!ownsLocalProp(owner, h)) return 0;
        const Entity obj = entityOf(static_cast<int>(h));
        if (!obj.valid()) return 0;
        beginCells(0x36281907A619C964ull);
        pushCell(obj.a); pushCell(obj.b); pushCell(static_cast<uint32_t>(bone));
        const auto result = finishCells();
        if (!result || !static_cast<uint32_t>(result[0])) return 0;
        beginCells(d->id);
        pushCell(obj.a); pushCell(obj.b); pushCell(0); pushCell(static_cast<uint32_t>(bone));
        pushFloatCell(0.0f); pushFloatCell(0.0f);
        finishCells();
        return 0;
    }
    // Never expose native addresses to the caller. Preserve the original numeric and raw ABI.
    if (first == 1 && d->id == 0x5BEB396E809C3855ull && !strcmp(d->name, "GetEntityLocalBoundingBox")) {
        if (lua_gettop(L) != 1 || !lua_isinteger(L, 1))
            return luaL_error(L, "expected one entity handle");
        const auto h = lua_tointeger(L, 1);
        const Entity e = h > 0 && h <= INT32_MAX ? entityOf(static_cast<int>(h)) : Entity{};
        alignas(16) float bounds[2][4]{};
        bool ok = e.valid();
        if (ok) {
            // Sentinel distinguishes a no-write from a valid all-zero box.
            for (auto& row : bounds)
                for (auto& f : row) f = std::numeric_limits<float>::quiet_NaN();
            beginCells(d->id);
            pushCell(e.a); pushCell(e.b);
            pushCell(reinterpret_cast<uint64_t>(bounds[0]));
            pushCell(reinterpret_cast<uint64_t>(bounds[1]));
            finishCells();
            for (int i = 0; i < 3; ++i)
                ok = ok && std::isfinite(bounds[0][i]) && std::isfinite(bounds[1][i]) &&
                     bounds[0][i] <= bounds[1][i];
        }
        lua_pushboolean(L, ok);
        for (const auto& row : bounds)
            for (int i = 0; i < 3; ++i) lua_pushnumber(L, ok ? row[i] : 0.0f);
        return 7;
    }
    if (first == 1 && (
        (d->id == 0x2120C1A1A2CE9F84ull && !strcmp(d->name, "ConfigureLocalPropTowFlag")) ||
        (d->id == 0x75EDE2B7C4BC2672ull && !strcmp(d->name, "ClearLocalPropLockonPosition")))) {
        const bool tow = d->id == 0x2120C1A1A2CE9F84ull;
        if (lua_gettop(L) != (tow ? 2 : 1) || !lua_isinteger(L, 1) || (tow && !lua_isboolean(L, 2)))
            return luaL_error(L, "expected local prop handle and required flag for towing");
        const auto h = lua_tointeger(L, 1);
        if (!ownsLocalProp(owner, h)) return 0;
        const Entity obj = entityOf(static_cast<int>(h));
        if (!obj.valid()) return 0;
        beginCells(0x5C8A0210F5D85AB9ull);
        pushCell(obj.a); pushCell(obj.b);
        const auto result = finishCells();
        if (!result || !static_cast<uint32_t>(result[0])) return 0;
        beginCells(d->id);
        pushCell(obj.a); pushCell(obj.b);
        if (tow) pushCell(lua_toboolean(L, 2) ? 1 : 0);
        finishCells();
        return 0;
    }
    // Only clear slots on the caller's unshared props. Never create an interaction record.
    if (first == 1 && (
        (d->id == 0x19438C0E76A3F5C0ull && !strcmp(d->name, "ClearLocalPropInteractionType")) ||
        (d->id == 0x5F1BAD05D88F4B02ull && !strcmp(d->name, "ClearLocalPropInteractionMode")) ||
        (d->id == 0x71510E0E24F643D8ull && !strcmp(d->name, "ClearLocalPropInteractionAnimHash")) ||
        (d->id == 0x4773360D08FBE3F7ull && !strcmp(d->name, "ClearLocalPropInteractionDistance")))) {
        if (lua_gettop(L) != 2 || !lua_isinteger(L, 1) || !lua_isinteger(L, 2))
            return luaL_error(L, "expected private prop and interaction slot");
        const auto h = lua_tointeger(L, 1);
        const auto slot = lua_tointeger(L, 2);
        if (slot < 0 || slot > 3)
            return luaL_error(L, "expected interaction slot 0..3");
        if (!ownsLocalProp(owner, h)) return 0;
        const Entity obj = entityOf(static_cast<int>(h));
        if (!obj.valid()) return 0;
        beginCells(0x5C8A0210F5D85AB9ull);
        pushCell(obj.a); pushCell(obj.b);
        const auto result = finishCells();
        if (!result || !static_cast<uint32_t>(result[0])) return 0;
        beginCells(d->id);
        pushCell(obj.a); pushCell(obj.b); pushCell(static_cast<uint32_t>(slot));
        if (d->id == 0x4773360D08FBE3F7ull) pushFloatCell(-1.0f);
        finishCells();
        return 0;
    }
    // The source query writes one mandatory type key. Keep its address inside the host.
    if (first == 1 && ((d->id == 0x0B9CD4714F596CF2ull && !strcmp(d->name, "GetLastEntityDamageBySource")) ||
                       (d->id == 0x0576C0D444F18393ull && !strcmp(d->name, "GetFirstMatchingEntityDamageByType")))) {
        const bool bySource = d->id == 0x0B9CD4714F596CF2ull;
        if (lua_gettop(L) != (bySource ? 2 : 3) || !lua_isinteger(L, 1) || !lua_isinteger(L, 2) ||
            (!bySource && !lua_isinteger(L, 3)))
            return luaL_error(L, "expected entity and source or type key and age");
        const auto h = lua_tointeger(L, 1);
        const auto other = lua_tointeger(L, 2);
        const auto age = bySource ? 0 : lua_tointeger(L, 3);
        if (!bySource && (other < INT32_MIN || other > 4294967295LL || age < 0 || age > INT32_MAX))
            return luaL_error(L, "expected DWORD type and nonnegative int32 age");
        const Entity entity = h > 0 && h <= INT32_MAX ? entityOf(static_cast<int>(h)) : Entity{};
        const Entity source = bySource && other > 0 && other <= INT32_MAX ? entityOf(static_cast<int>(other)) : Entity{};
        float amount = 0;
        alignas(16) uint32_t type = 0;
        if (entity.valid() && (!bySource || source.valid())) {
            beginCells(d->id);
            pushCell(entity.a); pushCell(entity.b);
            if (bySource) {
                pushCell(source.a); pushCell(source.b);
                pushCell(reinterpret_cast<uint64_t>(&type));
            } else {
                pushCell(static_cast<uint32_t>(other));
                pushCell(static_cast<uint32_t>(age));
            }
            const auto* result = finishCells();
            if (result) std::memcpy(&amount, result, sizeof(amount));
            else type = 0;
        }
        lua_pushnumber(L, amount);
        if (bySource) lua_pushinteger(L, type);
        return bySource ? 2 : 1;
    }
    // Only existing attachment state on a prop created privately by this VM.
    if (first == 1 && d->id == 0xFA37CC1E975D99EEull && !strcmp(d->name, "SetLocalPropAttachmentFlag")) {
        if (lua_gettop(L) != 2 || !lua_isinteger(L, 1) || !lua_isboolean(L, 2))
            return luaL_error(L, "expected private prop and Boolean attachment flag");
        const auto h = lua_tointeger(L, 1);
        if (!ownsLocalProp(owner, h)) return 0;
        const Entity prop = entityOf(static_cast<int>(h));
        if (!prop.valid()) return 0;
        beginCells(0x5C8A0210F5D85AB9ull);
        pushCell(prop.a); pushCell(prop.b);
        const auto result = finishCells();
        if (!result || !static_cast<uint32_t>(result[0])) return 0;
        beginCells(d->id);
        pushCell(prop.a); pushCell(prop.b);
        pushCell(lua_toboolean(L, 2) ? 1 : 0);
        finishCells();
        return 0;
    }
    // Named ENTITY outputs only. Preserve raw aliases and numeric hash calls.
    if (first == 1 && (
            (d->id == 0x2B2BAEAC460E8369ull && !strcmp(d->name, "GetNormalizedScreenSizeOfEntity")) ||
            (d->id == 0xD792AE61AEF08048ull && !strcmp(d->name, "GetEntityItemStateByte")))) {
        if (lua_gettop(L) != 1 || !lua_isinteger(L, 1))
            return luaL_error(L, "expected one entity handle");
        const auto h = lua_tointeger(L, 1);
        const Entity e = h > 0 && h <= INT32_MAX ? entityOf(static_cast<int>(h)) : Entity{};
        const bool screen = d->id == 0x2B2BAEAC460E8369ull;
        alignas(16) float size[4]{};
        alignas(16) int state = -1;
        bool ok = false;
        if (e.valid()) {
            beginCells(d->id);
            pushCell(e.a);
            pushCell(e.b);
            pushCell(screen ? reinterpret_cast<uint64_t>(size) : reinterpret_cast<uint64_t>(&state));
            const auto* r = finishCells();
            ok = r && r[0] != 0;
        }
        lua_pushboolean(L, ok);
        if (screen) {
            lua_pushnumber(L, ok ? size[0] : 0.0f);
            lua_pushnumber(L, ok ? size[1] : 0.0f);
            return 3;
        }
        lua_pushinteger(L, ok ? state : -1);
        return 2;
    }
    // The zero-key branch edits only an existing interaction component.
    if (first == 1 && d->id == 0x44726F38EDF74992ull && !strcmp(d->name, "ClearLocalPropLootInteractionKey")) {
        if (lua_gettop(L) != 1 || !lua_isinteger(L, 1))
            return luaL_error(L, "expected one private prop handle");
        const auto h = lua_tointeger(L, 1);
        if (!ownsLocalProp(owner, h)) return 0;
        const Entity obj = entityOf(static_cast<int>(h));
        if (!obj.valid()) return 0;
        beginCells(0x5C8A0210F5D85AB9ull);
        pushCell(obj.a); pushCell(obj.b);
        const auto result = finishCells();
        if (!result || !static_cast<uint32_t>(result[0])) return 0;
        beginCells(d->id);
        pushCell(obj.a); pushCell(obj.b); pushCell(0);
        finishCells();
        return 0;
    }
    // Interaction point outputs are aligned 16-byte slots, plus a separate variant byte for coordinates.
    if (first == 1 && (
            (d->id == 0x29903C7A0C637A32ull && !strcmp(d->name, "GetInteractionPointCoords")) ||
            (d->id == 0x90764633157666D2ull && !strcmp(d->name, "GetInteractionPointTransform")))) {
        const bool coords = d->id == 0x29903C7A0C637A32ull;
        if (lua_gettop(L) != (coords ? 2 : 3) || !lua_isinteger(L, 1) || !lua_isinteger(L, 2)
            || (!coords && !lua_isboolean(L, 3)))
            return luaL_error(L, "expected entity, point hash and (transform only) world flag");
        const auto h = lua_tointeger(L, 1);
        const auto key = lua_tointeger(L, 2);
        if (key < INT32_MIN || key > 0xffffffffLL)
            return luaL_error(L, "expected a 32-bit point hash");
        const Entity e = h > 0 && h <= INT32_MAX ? entityOf(static_cast<int>(h)) : Entity{};
        alignas(16) float a[4]{}, b[4]{};
        alignas(16) unsigned char variant{};
        bool ok = false;
        if (e.valid()) {
            beginCells(d->id);
            pushCell(e.a);
            pushCell(e.b);
            pushCell(static_cast<uint32_t>(key));
            pushCell(reinterpret_cast<uint64_t>(a));
            pushCell(reinterpret_cast<uint64_t>(b));
            pushCell(coords ? reinterpret_cast<uint64_t>(&variant) : (lua_toboolean(L, 3) ? 1u : 0u));
            const auto* r = finishCells();
            ok = r && r[0] != 0;
        }
        const bool second = !coords || variant != 0;
        for (int i = 0; i < 3; ++i)
            ok = ok && std::isfinite(a[i]) && (!second || std::isfinite(b[i]));
        lua_pushboolean(L, ok);
        for (int i = 0; i < 3; ++i) lua_pushnumber(L, ok ? a[i] : 0.0f);
        for (int i = 0; i < 3; ++i) lua_pushnumber(L, ok && second ? b[i] : 0.0f);
        if (coords) lua_pushboolean(L, ok && second);
        return coords ? 8 : 7;
    }
    // Null filter selects the native's count-only branch. No script array or callback.
    if (first == 1 && d->id == 0xE692F121AA0A2CCAull && !strcmp(d->name, "CountEntitiesWithTag")) {
        if (lua_gettop(L) != 2 || !lua_isinteger(L, 1) || !lua_isinteger(L, 2))
            return luaL_error(L, "expected tag hash and entity type mask");
        const auto key = lua_tointeger(L, 1);
        const auto mask = lua_tointeger(L, 2);
        if (key < INT32_MIN || key > 4294967295LL || mask < 1 || mask > 15)
            return luaL_error(L, "expected DWORD tag and mask 1..15");
        beginCells(d->id);
        pushCell(static_cast<uint32_t>(key)); pushCell(static_cast<uint32_t>(mask)); pushCell(0);
        const auto* result = finishCells();
        lua_pushinteger(L, result ? static_cast<uint32_t>(result[0]) : 0);
        return 1;
    }
    // Restrict the named subset to objects, avoiding the ped-specific fallback.
    if (first == 1 && d->id == 0xB40DF5812D83D419ull && !strcmp(d->name, "GetCarriableObjectCarryType")) {
        if (lua_gettop(L) != 1 || !lua_isinteger(L, 1))
            return luaL_error(L, "expected one object handle");
        const auto h = lua_tointeger(L, 1);
        const Entity object = h > 0 && h <= INT32_MAX ? entityOf(static_cast<int>(h)) : Entity{};
        int32_t type = 0;
        if (object.valid()) {
            beginCells(0x5C8A0210F5D85AB9ull);
            pushCell(object.a); pushCell(object.b);
            const auto* proof = finishCells();
            if (proof && proof[0] == 1) {
                beginCells(d->id);
                pushCell(object.a); pushCell(object.b);
                const auto* result = finishCells();
                if (result) std::memcpy(&type, result, sizeof(type));
            }
        }
        lua_pushinteger(L, type);
        return 1;
    }
    // Only a recent route created by this VM can enter the named sampling path.
    if (first == 1 && d->id == 0xC192853F65E4A3DCull && !strcmp(d->name, "GetSimulatedRouteCoordAndDirection")) {
        if (lua_gettop(L) != 2 || !lua_isinteger(L, 1) || lua_type(L, 2) != LUA_TNUMBER)
            return luaL_error(L, "expected simulated route and fraction");
        const auto route = lua_tointeger(L, 1);
        const double fraction = lua_tonumber(L, 2);
        if (!std::isfinite(fraction) || fraction < 0 || fraction > 1)
            return luaL_error(L, "expected a fraction from 0 to 1");
        alignas(16) float out[2][4]{};
        bool ok = false;
        if (owner && route > 0 && route == owner->sampleRoute &&
                GetTickCount64() - owner->sampleRouteAt <= 60000) {
            beginCells(0xC3486628DBF6EAFBull);  // SimulatedRouteIsLoaded
            pushCell(static_cast<uint32_t>(route));
            const auto loaded = finishCells();
            if (loaded && (loaded[0] & 0xff)) {
                for (auto& vec : out)
                    for (auto& f : vec) f = std::numeric_limits<float>::quiet_NaN();
                beginCells(d->id);
                pushCell(static_cast<uint32_t>(route));
                pushFloatCell(static_cast<float>(fraction));
                pushCell(reinterpret_cast<uint64_t>(out[0]));
                pushCell(reinterpret_cast<uint64_t>(out[1]));
                finishCells();
                ok = true;
                for (const auto& vec : out)
                    for (int i = 0; i < 3; ++i) ok = ok && std::isfinite(vec[i]);
            }
        }
        lua_pushboolean(L, ok);
        for (const auto& vec : out)
            for (int i = 0; i < 3; ++i) lua_pushnumber(L, ok ? vec[i] : 0.0f);
        return 7;
    }
    // The single-argument named form uses an aligned, host-owned output.
    if (first == 1 && lua_gettop(L) == 1 && d->id == 0xDB211E0471728D00ull &&
            !strcmp(d->name, "GetVehicleNodePosition")) {
        if (!lua_isinteger(L, 1))
            return luaL_error(L, "expected a vehicle node id");
        const auto id = lua_tointeger(L, 1);
        if (id < INT32_MIN || id > 0xffffffffLL)
            return luaL_error(L, "node id outside 32-bit range");
        alignas(16) float position[4]{};
        beginCells(d->id);
        pushCell(static_cast<uint32_t>(id));
        pushCell(reinterpret_cast<uint64_t>(position));
        finishCells();
        const bool finite = std::isfinite(position[0]) && std::isfinite(position[1]) && std::isfinite(position[2]);
        for (int axis = 0; axis < 3; ++axis)
            lua_pushnumber(L, finite ? position[axis] : 0.0f);
        return 3;
    }
    // Three scalar coordinates select owned output storage during initialized gameplay.
    // Existing vector + two markers, five arguments and numeric calls stay on their original paths.
    if (first == 1 && lua_gettop(L) == 3 && lua_type(L, 1) == LUA_TNUMBER &&
        ((d->id == 0x4B3E1B3FD14BEF8Dull && !strcmp(d->name, "GetStreetNameAtCoord")) ||
         (d->id == 0x578EFCBCA05A775Eull && !strcmp(d->name, "GetVehicleNodeProperties")))) {
        float xyz[3];
        for (int i = 0; i < 3; ++i) {
            if (lua_type(L, i + 1) != LUA_TNUMBER)
                return luaL_error(L, "expected three coordinates");
            const double value = lua_tonumber(L, i + 1);
            if (!std::isfinite(value) || std::abs(value) > 100000.0)
                return luaL_error(L, "coordinate outside supported range");
            xyz[i] = static_cast<float>(value);
        }
        const bool properties = d->id == 0x578EFCBCA05A775Eull;
        alignas(16) uint32_t a = 0, b = 0;
        beginCells(d->id);
        adapterCells->push_vec3(xyz[0], xyz[1], xyz[2]);
        pushCell(reinterpret_cast<uint64_t>(&a));
        pushCell(reinterpret_cast<uint64_t>(&b));
        const auto result = finishCells();
        if (properties) {
            const bool ok = result && (result[0] & 0xff);
            if (!ok) a = b = 0;
            lua_pushboolean(L, ok);
        }
        lua_pushinteger(L, a);
        lua_pushinteger(L, b);
        return properties ? 3 : 2;
    }
    if (first == 1 && (
            (d->id == 0x37E7EAF72A7ECC79ull && !strcmp(d->name, "IsRoadNodeRegionLoadedOrUnassigned")) ||
            (d->id == 0x59B3347D71B7FBF2ull && !strcmp(d->name, "GetJunctionIdClosestToCoords")) ||
            (d->id == 0x9DD1D317E14F1501ull && !strcmp(d->name, "GetCurrentLocalPathNodeType")) ||
            (d->id == 0xFBB64A2F78B3A94Cull && !strcmp(d->name, "GetVehicleNodeType")))) {
        const bool region = d->id == 0x37E7EAF72A7ECC79ull;
        const bool junction = d->id == 0x59B3347D71B7FBF2ull;
        const bool byId = d->id == 0xFBB64A2F78B3A94Cull;
        const int n = region ? 2 : junction ? 3 : byId ? 1 : 0;
        if (lua_gettop(L) != n)
            return luaL_error(L, "unexpected path query arguments");
        float point[3]{};
        uint32_t node = 0;
        if (byId) {
            if (!lua_isinteger(L, 1)) return luaL_error(L, "expected a node id");
            const auto id = lua_tointeger(L, 1);
            if (id < INT32_MIN || id > 0xffffffffLL)
                return luaL_error(L, "node id outside 32-bit range");
            node = static_cast<uint32_t>(id);
        } else {
            for (int i = 0; i < n; ++i) {
                if (lua_type(L, i + 1) != LUA_TNUMBER)
                    return luaL_error(L, "expected a coordinate");
                point[i] = static_cast<float>(lua_tonumber(L, i + 1));
                if (!std::isfinite(point[i]) || std::abs(point[i]) > 100000.0f) return luaL_error(L, "coordinate outside supported range");
            }
        }
        alignas(16) int value = -1;
        beginCells(d->id);
        if (byId) pushCell(node);
        if (junction) adapterCells->push_vec3(point[0], point[1], point[2]);
        if (region) {
            // Both XY floats occupy one cell.
            uint64_t xy;
            memcpy(&xy, point, sizeof xy);
            pushCell(xy);
        } else pushCell(reinterpret_cast<uint64_t>(&value));
        const auto* r = finishCells();
        const bool ok = r && r[0] != 0;
        lua_pushboolean(L, ok);
        if (region) return 1;
        lua_pushinteger(L, ok ? value : -1);
        return 2;
    }
    if (first == 1 && d->id == 0xA0F855F83DB2884Bull && !strcmp(d->name, "GetRandomRoadNodeWithBit3")) {
        if (lua_gettop(L) != 5 || !lua_isboolean(L, 5))
            return luaL_error(L, "expected x, y, z, radius, requireZeroField");
        float p[4]{};
        for (int i = 0; i < 4; ++i) {
            if (lua_type(L, i + 1) != LUA_TNUMBER)
                return luaL_error(L, "expected a number");
            p[i] = static_cast<float>(lua_tonumber(L, i + 1));
            if (!std::isfinite(p[i]) || (i < 3 && std::abs(p[i]) > 100000.0f)) return luaL_error(L, "coordinate outside supported range");
        }
        // Keep the search local, within the largest observed story example used here.
        if (p[3] <= 0 || p[3] > 100) return luaL_error(L, "radius must be in (0, 100]");
        alignas(16) float pos[4]{};
        alignas(16) uint32_t node = 0;
        beginCells(d->id);
        adapterCells->push_vec3(p[0], p[1], p[2]);
        pushFloatCell(p[3]);
        pushCell(0);
        pushCell(lua_toboolean(L, 5) ? 1u : 0u);
        pushCell(0);
        pushCell(reinterpret_cast<uint64_t>(pos));
        pushCell(reinterpret_cast<uint64_t>(&node));
        const auto* r = finishCells();
        const bool ok = r && r[0] && (node & 0xffffu) < 4800 &&
            std::isfinite(pos[0]) && std::isfinite(pos[1]) && std::isfinite(pos[2]);
        lua_pushboolean(L, ok);
        for (int i = 0; i < 3; ++i) lua_pushnumber(L, ok ? pos[i] : 0.0f);
        lua_pushinteger(L, ok ? static_cast<int32_t>(node) : -1);
        return 5;
    }
    // A single host-owned road query. Keep the original raw pointer ABI untouched.
    if (first == 1 && d->id == 0x3C43E9F6C5800962ull && !strcmp(d->name, "FindClosestPointOnRoad")) {
        if (lua_gettop(L) != 4) return luaL_error(L, "expected x, y, z and radius");
        struct alignas(16) RoadQuery {
            float position[4];
            float radius;
            uint32_t include, exclude;
            float vertical;
            uint32_t link, reserved[3];
            float closest[4], extra[4], tail[4];
        };
        static_assert(sizeof(RoadQuery) == 0x60);
        RoadQuery q{};
        for (int i = 0; i < 4; ++i) {
            if (lua_type(L, i + 1) != LUA_TNUMBER) return luaL_error(L, "expected numeric road input");
            const float v = static_cast<float>(lua_tonumber(L, i + 1));
            if (!std::isfinite(v) || (i < 3 && std::abs(v) > 100000.0f)) return luaL_error(L, "coordinate outside supported range");
            if (i == 3) q.radius = v;
            else q.position[i] = v;
        }
        if (q.radius <= 0 || q.radius > 50) return luaL_error(L, "radius must be in (0, 50]");
        q.vertical = -1.0f;
        q.link = 0xffffffffu;
        beginCells(d->id);
        pushCell(reinterpret_cast<uint64_t>(&q));
        const auto* r = finishCells();
        const bool ok = r && r[0] && (q.link & 0xffffu) < 4800 &&
            std::isfinite(q.closest[0]) && std::isfinite(q.closest[1]) && std::isfinite(q.closest[2]);
        lua_pushboolean(L, ok);
        for (int i = 0; i < 3; ++i) lua_pushnumber(L, ok ? q.closest[i] : 0.0f);
        return 4;
    }
    // Each output is a separate float written synchronously on success.
    if (d->id == 0x2D3AC8F409FE9A1Eull && first == 1 && lua_gettop(L) == 1 &&
        !strcmp(d->name, "GetPedCurrentMoveBlendRatio")) {
        if (!lua_isinteger(L, first))
            return luaL_argerror(L, first, "expected an integer ped handle");
        const auto h = lua_tointeger(L, first);
        float x = 0.0f, y = 0.0f;
        bool ok = false;
        if (h > 0 && h <= INT32_MAX) {
            const Entity ped = entityOf(static_cast<int>(h));
            if (ped.valid()) {
                // Legacy marker and hash calls continue through the existing dispatcher.
                vimp::gamehost::detail::ScriptCells blend(d->id);
                blend.push(ped.a);
                blend.push(ped.b);
                blend.push(reinterpret_cast<uint64_t>(&x));
                blend.push(reinterpret_cast<uint64_t>(&y));
                const uint64_t* result = blend.finish();
                ok = result && (result[0] & 0xff) && std::isfinite(x) && std::isfinite(y);
            }
        }
        lua_pushboolean(L, ok);
        lua_pushnumber(L, ok ? x : 0.0f);
        lua_pushnumber(L, ok ? y : 0.0f);
        return 3;
    }

    // Only the new named form adds readiness and failure-sentinel checks.
    if (d->id == 0x3811EA41E678F3BFull && first == 1 &&
        !strcmp(d->name, "DoesGravityWellExist")) {
        if (lua_gettop(L) != 2 || !lua_isinteger(L, 1) || !lua_isinteger(L, 2))
            return luaL_error(L, "expected integer gravity well type and ID");
        const auto type = lua_tointeger(L, 1);
        const auto id = lua_tointeger(L, 2);
        if (type < INT32_MIN || type > static_cast<int64_t>(UINT32_MAX) ||
            id < INT32_MIN || id > static_cast<int64_t>(UINT32_MAX) ||
            static_cast<uint32_t>(id) == UINT32_MAX ||
            !g_env.gravityWellReady || !g_env.gravityWellReady()) {
            lua_pushboolean(L, 0);
            return 1;
        }
        beginCells(d->id);
        pushCell(static_cast<uint32_t>(type));
        pushCell(static_cast<uint32_t>(id));
        const auto result = finishCells();
        lua_pushboolean(L, result && (result[0] & 0xff));
        return 1;
    }
    // Only all 64 indices guarantee complete mask initialization on both TLS paths.
    if (first == 1 && ((d->id == 0x4370DDF79A0D1F61ull && !strcmp(d->name, "ApplyAllPedMeleeActionDisableFlags")) ||
                       (d->id == 0x9DE5C2D4763927E9ull && !strcmp(d->name, "ClearAllPedMeleeActionDisableFlags")))) {
        if (lua_gettop(L) != 1 || !lua_isinteger(L, 1))
            return luaL_error(L, "%s requires one ped handle", d->name);
        const auto handle = lua_tointeger(L, 1);
        if (handle < 1 || handle > INT32_MAX || !g_env.pedTakesOrders) return 0;
        const Entity ped = entityOf(handle);
        if (!ped.valid()) return 0;
        beginCells(0xD225B15A307E896Eull);
        pushCell(ped.a);
        pushCell(ped.b);
        const auto* type = finishCells();
        if (!type || !(type[0] & 0xff) || !g_env.pedTakesOrders(ped)) return 0;
        alignas(16) uint32_t indices[74] = {};
        indices[2] = indices[3] = 64;
        indices[4] = sizeof(uint32_t);
        for (uint32_t bit = 0; bit < 64; ++bit) indices[10 + bit] = bit;
        beginCells(d->id);
        pushCell(ped.a);
        pushCell(ped.b);
        pushCell(reinterpret_cast<uint64_t>(indices));
        (void)finishCells();
        return 0;
    }
    // Reset only the selected ped's buddy-area list. Keep legacy raw calls unchanged.
    if (d->id == 0xDFF0F2C237224174ull && first == 1 && !strcmp(d->name, "ResetPedBuddyAreas")) {
        if (lua_gettop(L) != 1 || !lua_isinteger(L, 1))
            return luaL_error(L, "ResetPedBuddyAreas requires one integer ped handle");
        const auto h = lua_tointeger(L, 1);
        if (h <= 0 || h > INT32_MAX || !g_env.pedTakesOrders) return 0;
        const Entity ped = entityOf(static_cast<int>(h));
        if (!ped.valid()) return 0;
        beginCells(0xD225B15A307E896Eull);
        pushCell(ped.a);
        pushCell(ped.b);
        const auto* isPedResult = finishCells();
        if (!isPedResult || !(isPedResult[0] & 0xff) || !g_env.pedTakesOrders(ped)) return 0;
        beginCells(d->id);
        pushCell(ped.a);
        pushCell(ped.b);
        finishCells();
        return 0;
    }
    // The named calls set the indicated flag directly. Raw calls retain the original polarity.
    if ((d->id == 0x5B8FBCE89C08F648ull && !strcmp(d->name, "ApplyTowArmFlag125")) ||
        (d->id == 0x11ECF43F24F334C0ull && !strcmp(d->name, "ApplyTowArmFlag123")) ||
        (d->id == 0x1440C81C22EFF31Eull && !strcmp(d->name, "ApplyTrainFlag9"))) {
        if (lua_gettop(L) != first + 1 || !lua_isinteger(L, first) || lua_type(L, first + 1) != LUA_TBOOLEAN)
            return luaL_error(L, "%s: expected vehicle and boolean", d->name);
        const auto handle = lua_tointeger(L, first);
        if (handle <= 0 || handle > INT32_MAX)
            return luaL_error(L, "%s: invalid vehicle", d->name);
        const Entity vehicle = entityOf(static_cast<int>(handle));
        if (!vehicle.valid() || !g_env.ownsCurrentVehicle || !g_env.ownsCurrentVehicle(vehicle)) return 0;
        const bool enabled = lua_toboolean(L, first + 1) != 0;
        const bool argument = d->id == 0x11ECF43F24F334C0ull ? !enabled : enabled;
        beginCells(d->id);
        pushCell(vehicle.a);
        pushCell(vehicle.b);
        pushCell(argument ? 1 : 0);
        finishCells();
        return 0;
    }
    // The native reads a player byte. The named API always uses local slot zero.
    if (first == 1 && d->id == 0xF646A4510EBC893Full &&
        !strcmp(d->name, "ConfigureLocalPlayerInfiniteBreath")) {
        if (lua_gettop(L) != 1 || lua_type(L, 1) != LUA_TBOOLEAN)
            return luaL_argerror(L, 1, "expected an explicit infinite breath Boolean");
        const bool enabled = lua_toboolean(L, 1) != 0;
        beginCells(d->id);
        pushCell(0);
        pushCell(enabled ? 1 : 0);
        finishCells();
        return 0;
    }
    // Accept only blips created by this VM. The game retains just the integer ID.
    if (first == 1 && d->id == 0xD53B89EF900F8F54ull &&
        !strcmp(d->name, "AttachBlipToLocalPlayerRecord")) {
        if (lua_gettop(L) != 2 || !lua_isinteger(L, 1) || !lua_isinteger(L, 2))
            return luaL_error(L, "expected a record key and a resource-owned blip handle");
        const auto key = lua_tointeger(L, 1);
        if (key == 0 || key < INT32_MIN || key > static_cast<lua_Integer>(UINT32_MAX))
            return luaL_argerror(L, 1, "expected a nonzero 32-bit record key");
        const auto handle = lua_tointeger(L, 2);
        if (handle <= 0 || handle > INT32_MAX || !owner ||
            !owner->blips.count(static_cast<int>(handle)))
            return luaL_argerror(L, 2, "expected a blip created by this resource");
        beginCells(0xBF7F4C4E327D05E8ull);  // DOES_BLIP_EXIST
        pushCell(static_cast<uint32_t>(handle));
        const auto* exists = finishCells();
        if (!exists || !(exists[0] & 0xff)) return 0;
        beginCells(d->id);
        pushCell(static_cast<uint32_t>(key));
        pushCell(static_cast<uint32_t>(handle));
        finishCells();
        return 0;
    }
    // Current vehicle item reads component 0x1e without a null check.
    // A fitted make item proves that the same component exists; no witness means
    // return zero conservatively, even if the vehicle has no fitted make item.
    if (d->id == 0xDE8970004F3DF5DEull) {
        if (lua_gettop(L) != first || !lua_isinteger(L, first))
            return luaL_error(L, "%s requires one exact vehicle handle", d->name);
        const auto h = lua_tointeger(L, first);
        if (h <= 0 || h > INT32_MAX) { lua_pushinteger(L, 0); return 1; }
        const Entity v = entityOf(static_cast<int>(h));
        if (!v.valid()) { lua_pushinteger(L, 0); return 1; }
        beginCells(0xC5FDA9F7CD48D9FFull);
        pushCell(v.a); pushCell(v.b);
        const auto proof = finishCells();
        if (!proof || !static_cast<uint32_t>(proof[0])) {
            lua_pushinteger(L, 0); return 1;
        }
        beginCells(d->id);
        pushCell(v.a); pushCell(v.b);
        const auto result = finishCells();
        lua_pushinteger(L, result ? static_cast<int32_t>(result[0]) : 0);
        return 1;
    }
    // Focus success describes the record. Its entity is optional even on success.
    if (first == 1 && d->id == 0xB845C964C7984C2Eull && !strcmp(d->name, "GetPlayerCurrentFocusInfo")) {
        if (lua_gettop(L) != 1 || !lua_isinteger(L, 1))
            return luaL_error(L, "expected a local player index");
        struct alignas(16) FocusRecord { Entity entity; uint8_t reserved[48]; };
        static_assert(sizeof(FocusRecord) == 64);
        FocusRecord record{};
        bool ok = false;
        if (lua_tointeger(L, 1) == 0) {
            beginCells(d->id);
            pushCell(0);
            pushCell(reinterpret_cast<uint64_t>(&record));
            const auto* result = finishCells();
            ok = result && (result[0] & 0xff);
        }
        lua_pushboolean(L, ok);
        lua_pushinteger(L, ok && record.entity.valid() ? handleOf(record.entity) : 0);
        return 2;
    }
    if (first == 1 && d->id == 0x4C4D76F1366EEE3Aull && !strcmp(d->name, "GetCurrentPlayerScriptAreaOfType")) {
        if (lua_gettop(L) != 1 || !lua_isinteger(L, 1))
            return luaL_error(L, "expected a script area type");
        const auto areaType = lua_tointeger(L, 1);
        uint32_t area[4]{};
        bool ok = false;
        if (areaType >= 0 && areaType <= 9) {
            beginCells(d->id);
            pushCell(reinterpret_cast<uint64_t>(area));
            pushCell(static_cast<uint64_t>(areaType));
            const auto* result = finishCells();
            ok = result && (result[0] & 0xff);
        }
        lua_pushboolean(L, ok);
        lua_pushinteger(L, ok ? area[0] : 0);
        lua_pushinteger(L, ok ? area[1] : 0);
        lua_pushinteger(L, ok ? area[3] : 0);
        return 4;
    }

    // These names own their output buffers. Legacy hash dispatch keeps its original ABI.
    if (first == 1 && (
        (d->id == 0x71A21D7AE3FF7F6Cull && !strcmp(d->name, "GetPlayerIdealAimTargetBone")) ||
        (d->id == 0xC60B3730990C83E4ull && !strcmp(d->name, "GetPlayerCurrentFocusEntity")))) {
        if (lua_gettop(L) != 1 || !lua_isinteger(L, 1))
            return luaL_error(L, "expected a local player index");
        const bool bone = d->id == 0x71A21D7AE3FF7F6Cull;
        uint32_t tag = 0;
        alignas(16) Entity target{};
        int handle = 0;
        if (lua_tointeger(L, 1) == 0) {
            beginCells(d->id);
            pushCell(0);
            pushCell(bone ? reinterpret_cast<uint64_t>(&tag) : reinterpret_cast<uint64_t>(&target));
            const auto* result = finishCells();
            if (!result || !(result[0] & 0xff)) tag = 0;
            else if (!bone && target.valid()) handle = handleOf(target);
        }
        lua_pushboolean(L, bone ? tag != 0 : handle != 0);
        lua_pushinteger(L, bone ? tag : static_cast<uint32_t>(handle));
        return 2;
    }

    // The native result is an engine record, including a non-null fallback on failure.
    // Only the independent byte written to the final argument indicates a match.
    if (first == 1 && (
        (d->id == 0x27BFC989DE9F7B5Bull && !strcmp(d->name, "HasPlayerDataEntryById")) ||
        (d->id == 0x2F989D7004B07C3Full && !strcmp(d->name, "HasPlayerDataEntryByPair")) ||
        (d->id == 0x55413AD8FBD994C2ull && !strcmp(d->name, "HasPlayerDataTrackEntry")) ||
        (d->id == 0xA55825FFCF7E16EFull && !strcmp(d->name, "IsPlayerDataTableAvailable")))) {
        const int count = d->id == 0xA55825FFCF7E16EFull ? 0 : d->id == 0x27BFC989DE9F7B5Bull ? 2 : 3;
        if (lua_gettop(L) != count) return luaL_error(L, "wrong number of player data keys");
        uint32_t keys[3]{};
        for (int i = 0; i < count; ++i) {
            if (!lua_isinteger(L, i + 1)) return luaL_argerror(L, i + 1, "expected a 32-bit key");
            const auto value = lua_tointeger(L, i + 1);
            if (value < INT32_MIN || value > static_cast<int64_t>(UINT32_MAX))
                return luaL_argerror(L, i + 1, "key outside 32-bit range");
            keys[i] = static_cast<uint32_t>(value);
        }
        if (d->id == 0x55413AD8FBD994C2ull && (keys[1] > 3 || keys[2] > INT32_MAX)) {
            lua_pushboolean(L, false);
            return 1;
        }
        uint8_t found = 0;
        beginCells(d->id);
        for (int i = 0; i < count; ++i) pushCell(keys[i]);
        pushCell(reinterpret_cast<uint64_t>(&found));
        const bool completed = finishCells() != nullptr;
        lua_pushboolean(L, completed && found == 1);
        return 1;
    }

    // Keep the native failure sentinel and all 32 bits of the bone identifier.
    if (d->id == 0x42615B6328A69F09ull && first == 1 && lua_gettop(L) == 1 &&
        !strcmp(d->name, "GetPedLastDamageBone")) {
        if (!lua_isinteger(L, first))
            return luaL_argerror(L, first, "expected an integer ped handle");
        const auto h = lua_tointeger(L, first);
        constexpr uint32_t missing = 0x6686685Cu;
        uint32_t bone = missing;
        bool ok = false;
        if (h > 0 && h <= INT32_MAX) {
            const Entity ped = entityOf(static_cast<int>(h));
            if (ped.valid()) {
                // Legacy marker and hash calls continue through the existing dispatcher.
                vimp::gamehost::detail::ScriptCells query(d->id);
                query.push(ped.a);
                query.push(ped.b);
                query.push(reinterpret_cast<uint64_t>(&bone));
                const uint64_t* result = query.finish();
                ok = result && (result[0] & 0xff);
            }
        }
        lua_pushboolean(L, ok);
        lua_pushinteger(L, ok ? bone : missing);
        return 2;
    }

    // The instance tag set contains five DWORDs. Each set bit emits at most one hash.
    if (d->id == 0x6701043B76F92249ull) {
        if (lua_gettop(L) != first || !lua_isinteger(L, first))
            return luaL_error(L, "%s requires one vehicle handle", d->name);
        const auto h = lua_tointeger(L, first);
        const Entity vehicle = h > 0 && h <= INT32_MAX ? entityOf(static_cast<int>(h)) : Entity{};
        if (!vehicle.valid()) { lua_createtable(L, 0, 0); return 1; }
        // The collector uses the tag component without checking it. A nonzero
        // component key witnesses its presence. Unset keys conservatively fail.
        beginCells(0x30781299D6C7DCAAull);
        pushCell(vehicle.a);
        pushCell(vehicle.b);
        pushCell(1);
        const auto key = finishCells();
        if (!key || !static_cast<uint32_t>(key[0])) { lua_createtable(L, 0, 0); return 1; }
        vehicle_shop_types::Descriptor descriptor{};
        vehicle_shop_types::TagOutput out{};
        out.descriptor = &descriptor;
        auto* slot = &out;
        beginCells(d->id);
        pushCell(vehicle.a);
        pushCell(vehicle.b);
        pushCell(reinterpret_cast<uint64_t>(&slot));
        finishCells();
        if (!vehicle_shop_types::validLayout(out, descriptor, slot))
            return luaL_error(L, "%s: invalid tag output", d->name);
        lua_createtable(L, static_cast<int>(out.count), 0);
        for (uint32_t i=0; i<out.count; ++i) {
            lua_pushinteger(L, static_cast<lua_Integer>(out.values[i]));
            lua_rawseti(L, -2, i+1);
        }
        return 1;
    }
    // Add a default buddy area with two XYZ lanes. Preserve the legacy raw alias.
    if (d->id == 0x45E5B9B501DFA9A8ull && first == 1 && !strcmp(d->name, "AddPedBuddyAreaDefault")) {
        if (lua_gettop(L) != 7 || !lua_isinteger(L, 1))
            return luaL_error(L, "AddPedBuddyAreaDefault requires a ped handle and six coordinates");
        alignas(16) float area[12] = {0, 0, 0, 0, 0, 0, 0, 0, 2, 5, 7, 0};
        static_assert(sizeof(area) == 48);
        for (int i = 0; i < 6; ++i) {
            const double v = lua_tonumber(L, i + 2);
            if (lua_type(L, i + 2) != LUA_TNUMBER || !std::isfinite(v) || std::abs(v) > 100000.0)
                return luaL_argerror(L, i + 2, "expected a finite coordinate within +/-100000");
            area[i + i / 3] = static_cast<float>(v);
        }
        const auto h = lua_tointeger(L, 1);
        if (h <= 0 || h > INT32_MAX || !g_env.pedTakesOrders) return 0;
        const Entity ped = entityOf(static_cast<int>(h));
        if (!ped.valid()) return 0;
        beginCells(0xD225B15A307E896Eull);
        pushCell(ped.a);
        pushCell(ped.b);
        const auto* isPedResult = finishCells();
        if (!isPedResult || !(isPedResult[0] & 0xff) || !g_env.pedTakesOrders(ped)) return 0;
        beginCells(d->id);
        pushCell(ped.a);
        pushCell(ped.b);
        pushCell(reinterpret_cast<uint64_t>(area));
        finishCells();
        return 0;
    }
    // Both shop-type collectors loop over a fixed 44-bit mask, so no VM allocation is needed.
    if (d->id == 0xE9DBC6AEE3CA9477ull || d->id == 0xEDF4BCCE7422ED10ull) {
        if (lua_gettop(L) != first || !lua_isinteger(L, first))
            return luaL_error(L, "%s requires one exact integer item key", d->name);
        const auto key = lua_tointeger(L, first);
        if (key < INT32_MIN || key > static_cast<lua_Integer>(UINT32_MAX))
            return luaL_argerror(L, first, "item key exceeds 32 bits");
        vehicle_shop_types::Descriptor desc{};
        vehicle_shop_types::Output out{};
        out.descriptor = &desc;
        auto* slot = &out;
        beginCells(d->id);
        pushCell(static_cast<uint32_t>(key));
        pushCell(reinterpret_cast<uint64_t>(&slot));
        finishCells();
        if (!vehicle_shop_types::valid(out, desc, slot))
            return luaL_error(L, "%s: unexpected shop type array layout", d->name);
        lua_createtable(L, static_cast<int>(out.count), 0);
        for (uint32_t i=0;i<out.count;++i) {
            lua_pushinteger(L, out.values[i]);
            lua_rawseti(L, -2, i+1);
        }
        return 1;
    }
    // Opaque vehicle make asset keys may never disclose process pointers.
    if (d->id == 0x23ABD12A62A2B452ull || d->id == 0x9226881282A84EA0ull ||
        d->id == 0x925CCED065F1D275ull || d->id == 0xF5794C05D9290ABCull ||
        d->id == 0x71BAF6DA5F71A88Full) {
        if (lua_gettop(L) != first || !lua_isinteger(L, first))
            return luaL_error(L, "%s requires one exact integer model key or vehicle handle", d->name);
        auto safeKey = [](uint64_t value) {
            if (!value) return true;
            SYSTEM_INFO si{};
            GetSystemInfo(&si);
            if (value < reinterpret_cast<uintptr_t>(si.lpMinimumApplicationAddress) ||
                value > reinterpret_cast<uintptr_t>(si.lpMaximumApplicationAddress)) return true;
            MEMORY_BASIC_INFORMATION mbi{};
            return VirtualQuery(reinterpret_cast<void*>(static_cast<uintptr_t>(value)), &mbi, sizeof mbi) &&
                   mbi.State == MEM_FREE;
        };
        const bool info = d->id == 0x71BAF6DA5F71A88Full;
        const bool vehicle = d->id == 0xF5794C05D9290ABCull;
        uint64_t opaque = 0;
        uint32_t label = 0;
        const auto input = lua_tointeger(L, first);
        if (vehicle) {
            if (input < 1 || input > INT32_MAX) return luaL_argerror(L, first, "invalid vehicle handle");
            const Entity v = entityOf(static_cast<int>(input));
            if (!v.valid()) { lua_pushinteger(L, 0); return 1; }
            beginCells(0xA03313B33C26950Bull);
            pushCell(v.a); pushCell(v.b);
            const auto type = finishCells();
            if (!type || !(type[0] & 0xff)) { lua_pushinteger(L, 0); return 1; }
            beginCells(d->id);
            pushCell(v.a); pushCell(v.b);
        } else {
            beginCells(d->id);
            pushCell(static_cast<uint64_t>(input));
        }
        if (info) {
            pushCell(reinterpret_cast<uint64_t>(&opaque));
            pushCell(reinterpret_cast<uint64_t>(&label));
            const auto result = finishCells();
            const bool ok = result && (result[0] & 0xff) && safeKey(opaque);
            lua_pushboolean(L, ok);
            lua_pushinteger(L, ok ? static_cast<lua_Integer>(opaque) : 0);
            lua_pushinteger(L, ok ? label : 0);
            return 3;
        }
        const auto result = finishCells();
        const uint64_t key = result ? result[0] : 0;
        lua_pushinteger(L, safeKey(key) ? static_cast<lua_Integer>(key) : 0);
        return 1;
    }
    if (d->id == 0x9CD285459F2C40F9ull && !strcmp(d->name, "GetVehicleBounds")) {
        if (lua_gettop(L) != first || !lua_isinteger(L, first))
            return luaL_error(L, "%s: expected one vehicle handle", d->name);
        const auto handle = lua_tointeger(L, first);
        const Entity vehicle = handle > 0 && handle <= INT32_MAX ? entityOf(static_cast<int>(handle)) : Entity{};
        alignas(16) float corners[2][4] = {};
        bool ok = false;
        if (vehicle.valid()) {
            for (auto& corner : corners)
                for (int i = 0; i < 3; ++i) corner[i] = std::nanf("");
            beginCells(d->id);
            pushCell(vehicle.a);
            pushCell(vehicle.b);
            pushCell(reinterpret_cast<uint64_t>(corners[0]));
            pushCell(reinterpret_cast<uint64_t>(corners[1]));
            finishCells();
            ok = true;
            for (int i = 0; i < 3; ++i)
                ok = ok && std::isfinite(corners[0][i]) && std::isfinite(corners[1][i]) && corners[0][i] < corners[1][i];
        }
        lua_pushboolean(L, ok);
        for (const auto& corner : corners)
            for (int i = 0; i < 3; ++i) lua_pushnumber(L, ok ? corner[i] : 0.0f);
        return 7;
    }
    if (d->id == 0xE01AA75E6EB59490ull && !strcmp(d->name, "ClearBoatMotionScalar")) {
        if (lua_gettop(L) != first || !lua_isinteger(L, first))
            return luaL_error(L, "%s: expected vehicle", d->name);
        const auto handle = lua_tointeger(L, first);
        if (handle <= 0 || handle > INT32_MAX)
            return luaL_error(L, "%s: invalid vehicle", d->name);
        const Entity vehicle = entityOf(static_cast<int>(handle));
        if (!vehicle.valid() || !g_env.ownsCurrentVehicle || !g_env.ownsCurrentVehicle(vehicle)) return 0;
        beginCells(d->id);
        pushCell(vehicle.a);
        pushCell(vehicle.b);
        pushFloatCell(0.0f);
        finishCells();
        return 0;
    }
    if (d->id == 0xBDCF7852670F10D8ull && !strcmp(d->name, "ApplyBoatGroundingScalar")) {
        if (lua_gettop(L) != first + 1 || !lua_isinteger(L, first) || lua_type(L, first+1) != LUA_TNUMBER)
            return luaL_error(L, "%s: expected vehicle and scalar", d->name);
        const auto handle = lua_tointeger(L, first);
        const auto scalar = lua_tonumber(L, first+1);
        if (handle <= 0 || handle > INT32_MAX || !std::isfinite(scalar) || std::abs(scalar) > 3.4028234663852886e38)
            return luaL_error(L, "%s: invalid vehicle or scalar", d->name);
        const Entity vehicle = entityOf(static_cast<int>(handle));
        if (!vehicle.valid() || !g_env.ownsCurrentVehicle || !g_env.ownsCurrentVehicle(vehicle)) return 0;
        beginCells(d->id);
        pushCell(vehicle.a);
        pushCell(vehicle.b);
        pushFloatCell(static_cast<float>(scalar));
        finishCells();
        return 0;
    }
    // Guard handlers which otherwise assume a live model or control component.
    if (d->id == 0x5410392A22E7E34Dull || d->id == 0x3D56226E656A4724ull ||
        d->id == 0x112FE25D2FF11EC7ull || d->id == 0x67096786675FFCB9ull) {
        const bool query = d->id == 0x5410392A22E7E34Dull;
        const bool mode = d->id == 0x3D56226E656A4724ull;
        if (!lua_isinteger(L,first) || lua_gettop(L) != first + int(!query))
            return luaL_error(L, "%s: invalid vehicle or argument count", d->name);
        if (mode && lua_type(L,first+1) != LUA_TBOOLEAN)
            return luaL_argerror(L,first+1,"expected a boolean");
        float bias = 0;
        if (!query && !mode) {
            if (lua_type(L,first+1) != LUA_TNUMBER)
                return luaL_argerror(L,first+1,"expected a numeric bias");
            const auto value = lua_tonumber(L,first+1);
            if (!std::isfinite(value) || value < -1 || value > 1)
                return luaL_argerror(L,first+1,"expected a finite bias from -1 to 1");
            bias = static_cast<float>(value);
        }
        const auto h = lua_tointeger(L,first);
        const Entity v = h > 0 && h <= INT32_MAX ? entityOf(static_cast<int>(h)) : Entity{};
        auto begin = [&](uint64_t id) {
            beginCells(id);
            pushCell(v.a);
            pushCell(v.b);
        };
        bool valid = v.valid();
        if (valid) {
            begin(0xA03313B33C26950Bull);
            const auto type = finishCells();
            valid = type && (type[0] & 0xff);
        }
        if (valid && (query || mode)) {
            begin(0x6DEF2C9A2589560Cull);
            const auto model = finishCells();
            valid = model && model[0] != 0;
        } else if (valid) {
            alignas(16) uint32_t scratch = 0;
            begin(0x2FB102F52A8CC950ull);
            pushCell(0x74D5E091u);
            pushCell(reinterpret_cast<uint64_t>(&scratch));
            const auto present = finishCells();
            valid = present && (present[0] & 0xff);
        }
        if (!valid) {
            if (query) lua_pushboolean(L,false);
            return query ? 1 : 0;
        }
        begin(d->id);
        if (mode) pushCell(lua_toboolean(L,first+1) ? 1 : 0);
        else if (!query) pushFloatCell(bias);
        const auto result = finishCells();
        if (query) lua_pushboolean(L,result && (result[0] & 0xff));
        return query ? 1 : 0;
    }
    // Query or request only a single exact 32-bit registered definition/item key.
    if (d->id == 0x15E60C8CAACBDB32ull || d->id == 0x813BB26FB97959B2ull) {
        if (lua_gettop(L) != first || !lua_isinteger(L, first))
            return luaL_error(L, "%s requires one integer item key", d->name);
        const auto value = lua_tointeger(L, first);
        if (value < INT32_MIN || value > static_cast<lua_Integer>(UINT32_MAX))
            return luaL_argerror(L, first, "item key exceeds 32 bits");
        beginCells(d->id);
        pushCell(static_cast<uint32_t>(value));
        const auto r = finishCells();
        if (d->id == 0x813BB26FB97959B2ull) return 0;
        lua_pushboolean(L, r && (r[0] & 0xff));
        return 1;
    }
    // Build the read-only tag array on the host; both named and hash calls share this path.
    const bool vehicleTags = d->id == 0x3FAFC54A40461B2Eull || d->id == 0x1A15286F2D390FFAull;
    if (vehicleTags || d->id == 0x59FFCC19B9968A8Cull || d->id == 0xEE98B7EB81B808CCull) {
        if (!lua_isinteger(L, first)) return luaL_argerror(L, first, "expected integer vehicle handle or exact model key");
        vehicle_model_tags::Input tags{};
        const int top = lua_gettop(L);
        if (lua_istable(L, first + 1)) {
            if (top != first + 1 || lua_rawlen(L, first + 1) > vehicle_model_tags::max_tags)
                return luaL_error(L, "%s: expected one bounded tag array", d->name);
            const auto n = lua_rawlen(L, first + 1);
            for (size_t i = 1; i <= n; ++i) {
                lua_rawgeti(L, first + 1, static_cast<lua_Integer>(i));
                const bool valid = lua_isinteger(L, -1) && vehicle_model_tags::append(tags, lua_tointeger(L, -1));
                lua_pop(L, 1);
                if (!valid) return luaL_error(L, "%s: expected dense 32-bit integer tags", d->name);
            }
            // Reject sparse/out-of-range keys and non-array fields rather than ignore them.
            lua_pushnil(L);
            while (lua_next(L, first + 1) != 0) {
                const bool valid = lua_isinteger(L, -2) && lua_tointeger(L, -2) >= 1 &&
                    static_cast<uint64_t>(lua_tointeger(L, -2)) <= n;
                lua_pop(L, 1);
                if (!valid) return luaL_error(L, "%s: tag array must be dense", d->name);
            }
        } else {
            if (top < first || top - first > static_cast<int>(vehicle_model_tags::max_tags))
                return luaL_error(L, "%s: too many tags", d->name);
            for (int i = first + 1; i <= top; ++i)
                if (!lua_isinteger(L, i) || !vehicle_model_tags::append(tags, lua_tointeger(L, i)))
                    return luaL_argerror(L, i, "expected a 32-bit integer tag");
        }
        if (vehicleTags) {
            const auto h = lua_tointeger(L, first);
            if (h < 1 || h > INT32_MAX || !tags.count) {
                lua_pushboolean(L, false);
                return 1;
            }
            const Entity vehicle = entityOf(static_cast<int>(h));
            if (!vehicle.valid()) {
                lua_pushboolean(L, false);
                return 1;
            }
            // The tag readers dereference slot 13 unconditionally. This separate
            // vehicle-class checked probe returns zero if the slot is absent.
            beginCells(0x30781299D6C7DCAAull);
            pushCell(vehicle.a);
            pushCell(vehicle.b);
            pushCell(1);
            const auto probe = finishCells();
            if (!probe || !static_cast<uint32_t>(probe[0])) {
                lua_pushboolean(L, false);
                return 1;
            }
            beginCells(d->id);
            pushCell(vehicle.a);
            pushCell(vehicle.b);
        } else {
            beginCells(d->id);
            pushCell(static_cast<uint64_t>(lua_tointeger(L, first)));
        }
        pushCell(reinterpret_cast<uint64_t>(&tags));
        const uint64_t* r = finishCells();
        lua_pushboolean(L, r && (r[0] & 0xff));
        return 1;
    }

    // Group references share the two-cell handle transport. Both outputs are DWORDs.
    if (d->id == 0xA35F65BA7219601Cull && first == 1 && lua_gettop(L) == 1 &&
        !strcmp(d->name, "GetGroupSize")) {
        if (!lua_isinteger(L, first))
            return luaL_argerror(L, first, "expected an integer group handle");
        const auto handle = lua_tointeger(L, first);
        const Entity group = handle > 0 && handle <= INT32_MAX ? entityOf(static_cast<int>(handle)) : Entity{};
        int32_t leader = 0, members = 0;
        if (group.valid()) {
            vimp::gamehost::detail::ScriptCells query(d->id);
            query.push(group.a);
            query.push(group.b);
            query.push(reinterpret_cast<uint64_t>(&leader));
            query.push(reinterpret_cast<uint64_t>(&members));
            query.finish();
        }
        lua_pushinteger(L, leader);
        lua_pushinteger(L, members);
        return 2;
    }

    // Vehicle interaction event 0x15 requires a locally controllable ped.
    if (d->id == 0x45CA593B91381B6Full) {
        if (lua_gettop(L) != first + 2 || !lua_isinteger(L, first) ||
            !lua_isinteger(L, first + 1) || lua_type(L, first + 2) != LUA_TBOOLEAN)
            return luaL_error(L, "%s requires a vehicle, ped and boolean", d->name);
        const auto vh = lua_tointeger(L, first);
        const auto ph = lua_tointeger(L, first + 1);
        if (vh < 1 || vh > INT32_MAX || ph < 1 || ph > INT32_MAX || vh == ph) return 0;
        const Entity vehicle = entityOf(static_cast<int>(vh));
        const Entity ped = entityOf(static_cast<int>(ph));
        if (!vehicle.valid() || !ped.valid() || !g_env.pedTakesOrders) return 0;
        auto matches = [&](Entity e, uint64_t hash) {
            beginCells(hash);
            pushCell(e.a);
            pushCell(e.b);
            const auto r = finishCells();
            return r && (r[0] & 0xff);
        };
        if (!matches(vehicle, 0xA03313B33C26950Bull) ||
            !matches(ped, 0xD225B15A307E896Eull) || !g_env.pedTakesOrders(ped)) return 0;
        beginCells(d->id);
        pushCell(vehicle.a);
        pushCell(vehicle.b);
        pushCell(ped.a);
        pushCell(ped.b);
        pushCell(lua_toboolean(L, first + 2) ? 1 : 0);
        finishCells();
        return 0;
    }
    // This build indexes the ability array without checking the slot. Offer only
    // local slot zero and the two records observed in scripts. A negative field
    // preserves its previous value. The third field always remains unchanged.
    if (first == 1 && d->id == 0xF6D6BFE6D03EA251ull &&
        !strcmp(d->name, "ApplyLocalPlayerSpecialAbilityParams")) {
        if (lua_gettop(L) != 2 || lua_type(L, 1) != LUA_TNUMBER || lua_type(L, 2) != LUA_TNUMBER)
            return luaL_error(L, "expected two special ability parameters");
        const auto firstValue = lua_tonumber(L, 1);
        const auto secondValue = lua_tonumber(L, 2);
        if (!(firstValue >= -1.0 && firstValue <= 3.0 && secondValue >= -1.0 && secondValue <= 3.0))
            return luaL_error(L, "special ability parameters outside supported range");
        const float a = static_cast<float>(firstValue);
        const float b = static_cast<float>(secondValue);
        if (!((a == 2.8f && b == 0.125f) || (a == -1.0f && b == 0.5f)))
            return luaL_error(L, "supported parameter pairs are (2.8, 0.125) and (-1, 0.5)");
        if (!g_env.pedTakesOrders) return 0;
        beginCells(0x6471F11FF69D8A77ull); // PlayerPedId
        const auto* local = finishCells();
        if (!local) return 0;
        Entity ped{};
        memcpy(&ped, local, sizeof ped);
        if (!ped.valid()) return 0;
        beginCells(0xD225B15A307E896Eull); // IsEntityAPed
        pushCell(ped.a);
        pushCell(ped.b);
        const auto* check = finishCells();
        if (!check || !(check[0] & 0xff) || !g_env.pedTakesOrders(ped)) return 0;
        alignas(16) const float params[4] = {a, b, -1.0f, 0.0f};
        beginCells(d->id);
        pushCell(ped.a);
        pushCell(ped.b);
        pushCell(0);
        pushCell(reinterpret_cast<uint64_t>(params));
        finishCells();
        return 0;
    }

    // Vehicle part and population outputs stay on the host.
    if (d->id == 0x282FA1C2890CEA5Full || d->id == 0x132937CB80C520A3ull) {
        const bool part = d->id == 0x282FA1C2890CEA5Full;
        if (lua_gettop(L) != first + int(part) || !lua_isinteger(L,first) || !lua_isinteger(L,first+int(part)))
            return luaL_error(L,"%s: expected integer keys only",d->name);
        const auto key = lua_tointeger(L,first+int(part));
        if (key < -2147483647LL-1 || key > 4294967295LL)
            return luaL_error(L,"%s: key exceeds 32 bits",d->name);
        if (part) {
            const auto handle = lua_tointeger(L,first);
            if (handle < 1 || handle > 2147483647)
                return luaL_error(L,"%s: invalid vehicle handle",d->name);
            const Entity v = entityOf(int(handle));
            int32_t match = 0;
            bool found = false;
            if (v.valid()) {
                beginCells(0xA03313B33C26950Bull);
                pushCell(v.a);
                pushCell(v.b);
                const auto type = finishCells();
                if (type && (type[0]&255)) {
                    beginCells(d->id);
                    pushCell(v.a);
                    pushCell(v.b);
                    pushCell(uint32_t(key));
                    pushCell(reinterpret_cast<uint64_t>(&match));
                    const auto r = finishCells();
                    found = r && (r[0]&255);
                }
            }
            lua_pushboolean(L,found);
            lua_pushinteger(L,found ? match : 0);
            return 2;
        }
        uint64_t model = ~uint64_t(0);
        int32_t variation = -1;
        beginCells(d->id);
        pushCell(uint32_t(key));
        pushCell(reinterpret_cast<uint64_t>(&model));
        pushCell(reinterpret_cast<uint64_t>(&variation));
        finishCells();
        lua_pushinteger(L,int32_t(model));
        lua_pushinteger(L,int32_t(model>>32));
        lua_pushinteger(L,variation);
        return 3;
    }
    // Vehicle reference queries own their output buffers and return mapped handles.
    if (d->id == 0x4A445400B6B64704ull) {
        if (lua_gettop(L) != first || !lua_isinteger(L,first))
            return luaL_error(L, "%s requires one vehicle handle", d->name);
        const Entity v = entityOf(lua_tointeger(L,first));
        alignas(16) Entity parent{};
        bool found = false;
        if (v.valid()) {
            beginCells(0xA03313B33C26950Bull);
            pushCell(v.a);
            pushCell(v.b);
            const uint64_t* type = finishCells();
            if (type && (type[0]&0xff)) {
                beginCells(d->id);
                pushCell(v.a);
                pushCell(v.b);
                pushCell(reinterpret_cast<uint64_t>(&parent));
                const uint64_t* r = finishCells();
                found = r && (r[0]&0xff) && parent.valid();
            }
        }
        const int mapped = found ? handleOf(parent) : 0;
        lua_pushboolean(L, mapped != 0);
        lua_pushinteger(L, mapped);
        return 2;
    }
    if (d->id == 0x0655B748BDA840CCull) {
        if (lua_gettop(L) != first+3 && !(lua_gettop(L) == first+4 &&
            lua_isinteger(L,first+4) && lua_tointeger(L,first+4) == 0))
            return luaL_error(L, "%s requires four bounds without a model filter", d->name);
        float xy[4];
        for (int i=0; i<4; ++i) {
            const auto value = lua_tonumber(L,first+i);
            if (lua_type(L,first+i) != LUA_TNUMBER || !std::isfinite(value) || std::abs(value)>3.4028234663852886e38)
                return luaL_error(L, "%s: invalid area bounds", d->name);
            xy[i] = static_cast<float>(value);
        }
        if (xy[0]>xy[2] || xy[1]>xy[3]) return luaL_error(L, "%s: reversed area bounds", d->name);
        beginCells(d->id);
        for (float x : xy) pushFloatCell(x);
        pushCell(0);
        const uint64_t* r = finishCells();
        Entity selected{};
        if (r) memcpy(&selected, r, sizeof selected);
        lua_pushinteger(L, selected.valid() ? handleOf(selected) : 0);
        return 1;
    }
    // The game checks completion and the upper limit but sign-extends the index.
    if (d->id == 0x380A916FD7F381C5ull && first == 1 && lua_gettop(L) == 1 &&
        !strcmp(d->name, "SpawnpointsGetSearchResult")) {
        if (!lua_isinteger(L, first))
            return luaL_argerror(L, first, "expected a zero-based spawnpoint index");
        const auto index = lua_tointeger(L, first);
        float x = 0.0f, y = 0.0f, z = 0.0f;
        if (index >= 0 && index <= INT32_MAX) {
            vimp::gamehost::detail::ScriptCells query(d->id);
            query.push(static_cast<uint32_t>(index));
            query.push(reinterpret_cast<uint64_t>(&x));
            query.push(reinterpret_cast<uint64_t>(&y));
            query.push(reinterpret_cast<uint64_t>(&z));
            query.finish();
        }
        lua_pushnumber(L, x);
        lua_pushnumber(L, y);
        lua_pushnumber(L, z);
        return 3;
    }

    // VEHICLE control keys are restricted to index zero. Never accept script addresses.
    switch (d->id) {
    case 0xCC9674C536710C5Cull:
    case 0xD8BAC4EDE0891D4Cull:
    case 0x67ECBD982B3D09A5ull:
    case 0xB400FB7162A3A5BEull:
    case 0xCE8D72FFBB04E340ull:
    case 0x42BCC36F0815FE67ull:
    case 0x2FB102F52A8CC950ull: {
        const bool paint = d->id == 0xCC9674C536710C5Cull;
        const bool route = d->id == 0xD8BAC4EDE0891D4Cull;
        const bool enable = d->id == 0xCE8D72FFBB04E340ull;
        const bool getFloat = d->id == 0x2FB102F52A8CC950ull;
        const bool getInt = d->id == 0x42BCC36F0815FE67ull;
        const bool setFloat = d->id == 0x67ECBD982B3D09A5ull;
        const bool read = paint || route || getFloat || getInt;
        const int last = first + ((paint || route) ? 0 : read ? 1 : enable ? 2 : 3);
        auto word = [&](int i) {
            const auto v = lua_tointeger(L, i);
            return lua_isinteger(L, i) && v >= -2147483648LL && v <= 4294967295LL;
        };
        if (lua_gettop(L) != last || !word(first) || (!paint && !route && !word(first+1)))
            return luaL_error(L, "%s: invalid handle, key or argument count", d->name);
        if (enable && lua_type(L, first+2) != LUA_TBOOLEAN)
            return luaL_error(L, "%s: expected boolean", d->name);
        if (!read && !enable && (!word(first+3) || (!setFloat && !word(first+2))))
            return luaL_error(L, "%s: expected integer input and flags", d->name);
        if (setFloat && (lua_type(L,first+2) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L,first+2)) ||
                         std::abs(lua_tonumber(L,first+2)) > 3.4028234663852886e38))
            return luaL_error(L, "%s: invalid control value", d->name);
        alignas(16) uint32_t out[3] = {};
        const uint64_t* result = nullptr;
        if (paint) {
            beginCells(d->id);
            pushCell(static_cast<uint32_t>(lua_tointeger(L,first)));
            for (auto& slot : out) pushCell(reinterpret_cast<uint64_t>(&slot));
            result = finishCells();
        } else {
            const Entity vehicle = entityOf(lua_tointeger(L,first));
            bool valid = vehicle.valid();
            if (valid) {
                beginCells(0xA03313B33C26950Bull);
                pushCell(vehicle.a);
                pushCell(vehicle.b);
                const uint64_t* type = finishCells();
                valid = type && (type[0] & 0xff);
            }
            if (valid) {
                beginCells(d->id);
                pushCell(vehicle.a);
                pushCell(vehicle.b);
                if (route) {
                    pushCell(reinterpret_cast<uint64_t>(&out[0]));
                    pushCell(reinterpret_cast<uint64_t>(&out[1]));
                } else {
                    pushCell(static_cast<uint32_t>(lua_tointeger(L,first+1)));
                    if (read) pushCell(reinterpret_cast<uint64_t>(&out[0]));
                    else if (enable) pushCell(lua_toboolean(L,first+2) ? 1 : 0);
                    else {
                        if (setFloat) pushFloatCell(static_cast<float>(lua_tonumber(L,first+2)));
                        else pushCell(static_cast<uint32_t>(lua_tointeger(L,first+2)));
                        pushCell(static_cast<uint32_t>(lua_tointeger(L,first+3)));
                    }
                }
                result = finishCells();
            }
        }
        if (!read) return 0;
        bool ok = result && (result[0] & 0xff);
        float value = 0;
        if (getFloat) {
            memcpy(&value, &out[0], sizeof value);
            ok = ok && std::isfinite(value);
        }
        lua_pushboolean(L, ok);
        if (paint) {
            for (auto channel : out) lua_pushinteger(L, ok ? channel & 255u : 0);
            return 4;
        }
        if (route) {
            lua_pushboolean(L, (out[0] & 255u) != 0);
            lua_pushboolean(L, (out[1] & 255u) != 0);
            return 3;
        }
        if (getFloat) lua_pushnumber(L, ok ? value : 0.0f);
        else lua_pushinteger(L, ok ? static_cast<int32_t>(out[0]) : 0);
        return 2;
    }
    default: break;
    }
    // VEHICLE argument bounds by native ID, including legacy aliases.
    switch (d->id) {
    case 0xE328B8CEB1FC19FAull:
        if (lua_type(L, first+2) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+2)) || std::abs(lua_tonumber(L, first+2)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        break;
    case 0xCC88631CFFBC6758ull: {
        const auto ms = lua_tointeger(L, first+2);
        if (!lua_isinteger(L, first+2) || ms < -1 || ms == 0 || ms > 2147483647) return luaL_error(L, "%s: expected positive ms or -1", d->name);
        if (!std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38) return luaL_error(L, "%s: invalid distance", d->name);
        break;
    }
    case 0x12F6388599A76A09ull: {
        const auto ms = lua_tointeger(L, first+3);
        if (!lua_isinteger(L, first+3) || ms < -1 || ms == 0 || ms > 2147483647) return luaL_error(L, "%s: expected positive ms or -1", d->name);
        if (!lua_isinteger(L, first+6) || lua_tointeger(L, first+6) > ms || lua_tointeger(L, first+6) < -2147483648LL) return luaL_error(L, "%s: invalid final value", d->name);
        if (!std::isfinite(lua_tonumber(L, first+2)) || std::abs(lua_tonumber(L, first+2)) > 3.4028234663852886e38) return luaL_error(L, "%s: invalid distance", d->name);
        break;
    }
    case 0xBF127666B81CD656ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 65535)
            return luaL_error(L, "%s: argument 2 outside 0 to 65535", d->name);
        if (!lua_isinteger(L, first+2) || lua_tointeger(L, first+2) < 0 || lua_tointeger(L, first+2) > 65535)
            return luaL_error(L, "%s: argument 3 outside 0 to 65535", d->name);
        if (!lua_isinteger(L, first+3) || lua_tointeger(L, first+3) < 0 || lua_tointeger(L, first+3) > 65535)
            return luaL_error(L, "%s: argument 4 outside 0 to 65535", d->name);
        if (!lua_isinteger(L, first+4) || lua_tointeger(L, first+4) < 0 || lua_tointeger(L, first+4) > 65535)
            return luaL_error(L, "%s: argument 5 outside 0 to 65535", d->name);
        break;
    case 0x1AD3930C68CFA872ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 3)
            return luaL_error(L, "%s: argument 2 outside 0 to 3", d->name);
        if (!lua_isinteger(L, first+2) || lua_tointeger(L, first+2) < 0 || lua_tointeger(L, first+2) > 2147483647)
            return luaL_error(L, "%s: argument 3 outside 0 to 2147483647", d->name);
        break;
    case 0x3662484A019EC053ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 3)
            return luaL_error(L, "%s: argument 2 outside 0 to 3", d->name);
        break;
    case 0xB24186B0315E971Bull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < -1 || lua_tointeger(L, first+1) > 31)
            return luaL_error(L, "%s: argument 2 outside -1 to 31", d->name);
        break;
    case 0xF79B7B595908D70Bull:
        if (lua_type(L, first+0) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+0)) || std::abs(lua_tonumber(L, first+0)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        if (lua_type(L, first+1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        break;
    case 0x23E82748BCEE97B8ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 5)
            return luaL_error(L, "%s: argument 2 outside 0 to 5", d->name);
        if (!lua_isinteger(L, first+2) || lua_tointeger(L, first+2) < 0 || lua_tointeger(L, first+2) > 2)
            return luaL_error(L, "%s: argument 3 outside 0 to 2", d->name);
        break;
    case 0x322DBCF7D628E999ull:
        if (!lua_isinteger(L, first+3) || lua_tointeger(L, first+3) < 0 || lua_tointeger(L, first+3) > 2)
            return luaL_error(L, "%s: argument 4 outside 0 to 2", d->name);
        break;
    case 0xE4DD7ADCA161102Bull:
        if (!lua_isinteger(L, first+3) || lua_tointeger(L, first+3) < 0 || lua_tointeger(L, first+3) > 2)
            return luaL_error(L, "%s: argument 4 outside 0 to 2", d->name);
        break;
    case 0x4F5D183C846CFE99ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 3)
            return luaL_error(L, "%s: argument 2 outside 0 to 3", d->name);
        if (!lua_isinteger(L, first+2) || lua_tointeger(L, first+2) < 0 || lua_tointeger(L, first+2) > 2)
            return luaL_error(L, "%s: argument 3 outside 0 to 2", d->name);
        break;
    case 0x5575CDEB38C8B5A0ull:
        if (lua_type(L, first+1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        if (lua_tonumber(L,first+1) < 0 || lua_tonumber(L,first+1) > 1) return luaL_error(L, "%s: ratio outside 0 to 1", d->name);
        break;
    case 0xB9B374CC2F030170ull:
        if (lua_type(L, first+2+(lua_type(L, first+1) == LUA_TNUMBER ? 2 : 0)) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+2+(lua_type(L, first+1) == LUA_TNUMBER ? 2 : 0))) || std::abs(lua_tonumber(L, first+2+(lua_type(L, first+1) == LUA_TNUMBER ? 2 : 0))) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        break;
    case 0xCD28527820488E8Bull:
        if (lua_type(L, first+1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        break;
    case 0xF226BDE7A9A50C8Full:
        if (lua_type(L, first+1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        break;
    case 0xA44FA5AF6C1D21B8ull:
        if (lua_type(L, first+1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        if (lua_tonumber(L,first+1) < 0 || lua_tonumber(L,first+1) > 1) return luaL_error(L, "%s: ratio outside 0 to 1", d->name);
        break;
    case 0xD1C9210493224FBFull:
        if (lua_type(L, first+1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        break;
    case 0xE385B1084ABE6B63ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 2)
            return luaL_error(L, "%s: argument 2 outside 0 to 2", d->name);
        if (lua_type(L, first+2) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+2)) || std::abs(lua_tonumber(L, first+2)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        break;
    case 0x44910DF88ADCA835ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 2)
            return luaL_error(L, "%s: argument 2 outside 0 to 2", d->name);
        if (lua_type(L, first+2) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+2)) || std::abs(lua_tonumber(L, first+2)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        if (lua_type(L, first+3) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+3)) || std::abs(lua_tonumber(L, first+3)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        break;
    case 0x2EC822AA99C53D68ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 2)
            return luaL_error(L, "%s: argument 2 outside 0 to 2", d->name);
        break;
    case 0x54C380911DBA2857ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 255)
            return luaL_error(L, "%s: argument 2 outside 0 to 255", d->name);
        break;
    case 0x49332DB0E89E355Eull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 1055)
            return luaL_error(L, "%s: argument 2 outside 0 to 1055", d->name);
        break;
    case 0xF572D40E6E37C972ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 255)
            return luaL_error(L, "%s: argument 2 outside 0 to 255", d->name);
        if (!lua_isinteger(L, first+2) || lua_tointeger(L, first+2) < 0 || lua_tointeger(L, first+2) > 255)
            return luaL_error(L, "%s: argument 3 outside 0 to 255", d->name);
        if (!lua_isinteger(L, first+3) || lua_tointeger(L, first+3) < 0 || lua_tointeger(L, first+3) > 255)
            return luaL_error(L, "%s: argument 4 outside 0 to 255", d->name);
        break;
    case 0xBB2C8FCDBC316DF1ull:
        if (!lua_isinteger(L, first+2) || lua_tointeger(L, first+2) < -1 || lua_tointeger(L, first+2) > 31)
            return luaL_error(L, "%s: argument 3 outside -1 to 31", d->name);
        break;
    case 0x1B9C1D158B720C17ull:
        if (lua_type(L, first+1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        if (lua_type(L, first+2) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+2)) || std::abs(lua_tonumber(L, first+2)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        if (lua_type(L, first+3) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+3)) || std::abs(lua_tonumber(L, first+3)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        break;
    case 0x67ECBD982B3D09A5ull:
        if (lua_type(L, first+2) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+2)) || std::abs(lua_tonumber(L, first+2)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        break;
    case 0xF695BB46F6B5FD33ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 32)
            return luaL_error(L, "%s: argument 2 outside 0 to 32", d->name);
        break;
    case 0x26C8AB6462ED073Bull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < -1 || lua_tointeger(L, first+1) > 3)
            return luaL_error(L, "%s: argument 2 outside -1 to 3", d->name);
        break;
    case 0x545A532061BB3115ull:
        if (lua_type(L, first+1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        break;
    case 0xA7EA74E43F9AD851ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < -1 || lua_tointeger(L, first+1) > 31)
            return luaL_error(L, "%s: argument 2 outside -1 to 31", d->name);
        break;
    case 0x5EACBDEB0F91A9D4ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 7)
            return luaL_error(L, "%s: argument 2 outside 0 to 7", d->name);
        break;
    case 0x6491AA8BD4A69DB8ull:
        if (lua_type(L, first+1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        if (lua_type(L, first+2) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+2)) || std::abs(lua_tonumber(L, first+2)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        break;
    case 0x6B577B79D6CBA4DAull:
        if (!lua_isinteger(L, first+2) || lua_tointeger(L, first+2) < 0 || lua_tointeger(L, first+2) > 64)
            return luaL_error(L, "%s: argument 3 outside 0 to 64", d->name);
        break;
    case 0x5500241FDEFFE663ull:
        if (lua_type(L, first+0) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+0)) || std::abs(lua_tonumber(L, first+0)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        break;
    case 0xE0650B81A99AC517ull:
        if (lua_type(L, first+0) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+0)) || std::abs(lua_tonumber(L, first+0)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        break;
    case 0x0655B748BDA840CCull:
        if (lua_type(L, first+0) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+0)) || std::abs(lua_tonumber(L, first+0)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        if (lua_type(L, first+1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        if (lua_type(L, first+2) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+2)) || std::abs(lua_tonumber(L, first+2)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        if (lua_type(L, first+3) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+3)) || std::abs(lua_tonumber(L, first+3)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        break;
    case 0x066BB7701A1F08A3ull: {
        const auto wheel = lua_tointeger(L, first+1);
        if (!lua_isinteger(L, first+1) || (wheel != 0 && wheel != 1 && wheel != 4 && wheel != 5))
            return luaL_error(L, "%s: unsupported wheel index", d->name);
        break;
    }
    case 0x3D3EFDBC5EF45AE0ull:
        if (lua_type(L, first+1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        break;
    case 0x6B5AE56CDDA2D72Aull:
        if (lua_type(L, first+1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        break;
    case 0x7D6D6C67FD875D32ull:
        if (lua_type(L, first+2) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+2)) || std::abs(lua_tonumber(L, first+2)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        break;
    case 0x900563B76B45FEF7ull:
        if (lua_type(L, first+1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        break;
    case 0x6619251BCEC81237ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 11)
            return luaL_error(L, "%s: argument 2 outside 0 to 11", d->name);
        break;
    case 0x9329D1192BF3BB2Dull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 31)
            return luaL_error(L, "%s: argument 2 outside 0 to 31", d->name);
        break;
    case 0xC94FBBCAD4B9A1F2ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 31)
            return luaL_error(L, "%s: argument 2 outside 0 to 31", d->name);
        break;
    case 0xAA47986C76046EAAull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 31)
            return luaL_error(L, "%s: argument 2 outside 0 to 31", d->name);
        break;
    case 0xBFF4BED033D87F63ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 31)
            return luaL_error(L, "%s: argument 2 outside 0 to 31", d->name);
        break;
    case 0xDCDA5E7A5BF07361ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 31)
            return luaL_error(L, "%s: argument 2 outside 0 to 31", d->name);
        break;
    case 0x20040CD6E8318D64ull:
        if (lua_type(L, first+1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        break;
    case 0x14E5F2782BB15189ull:
        if (!lua_isinteger(L, first+2) || lua_tointeger(L, first+2) < 0 || lua_tointeger(L, first+2) > 255)
            return luaL_error(L, "%s: argument 3 outside 0 to 255", d->name);
        break;
    case 0x7DA10FE89C13A666ull:
        if (!lua_isinteger(L, first+2) || lua_tointeger(L, first+2) < 0 || lua_tointeger(L, first+2) > 2)
            return luaL_error(L, "%s: argument 3 outside 0 to 2", d->name);
        break;
    case 0xD1CDEF5332C972ABull:
        if (!lua_isinteger(L, first+2) || lua_tointeger(L, first+2) < -1 || lua_tointeger(L, first+2) > 1)
            return luaL_error(L, "%s: argument 3 outside -1 to 1", d->name);
        break;
    case 0xF8608BD96BB7A1E7ull:
        if (lua_type(L, first+1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        if (lua_tonumber(L,first+1) < 0 || lua_tonumber(L,first+1) > 1) return luaL_error(L, "%s: ratio outside 0 to 1", d->name);
        break;
    case 0xAE3C5DD8D5A27CA5ull:
        if (lua_type(L, first+2) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+2)) || std::abs(lua_tonumber(L, first+2)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        break;
    case 0x3DC6DBB87789B026ull:
        if (lua_type(L, first+1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        break;
    case 0x48E24B3273B0167Dull:
        if (lua_type(L, first+0) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+0)) || std::abs(lua_tonumber(L, first+0)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        break;
    case 0xBD344EA606A608E5ull:
        if (lua_type(L, first+2) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+2)) || std::abs(lua_tonumber(L, first+2)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        if (lua_type(L, first+3) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+3)) || std::abs(lua_tonumber(L, first+3)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        if (lua_type(L, first+4) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+4)) || std::abs(lua_tonumber(L, first+4)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        if (lua_type(L, first+5) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+5)) || std::abs(lua_tonumber(L, first+5)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        if (lua_type(L, first+6) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+6)) || std::abs(lua_tonumber(L, first+6)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        if (lua_type(L, first+7) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+7)) || std::abs(lua_tonumber(L, first+7)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        if (lua_type(L, first+8) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+8)) || std::abs(lua_tonumber(L, first+8)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        if (lua_type(L, first+9) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+9)) || std::abs(lua_tonumber(L, first+9)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        if (lua_type(L, first+10) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+10)) || std::abs(lua_tonumber(L, first+10)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        break;
    case 0x5A75DDC1186C4668ull:
        if (lua_type(L, first+1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        break;
    case 0x097595D7B800F25Dull:
        if (lua_type(L, first+1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        break;
    case 0xC8BFEBB65D78B4E6ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 2)
            return luaL_error(L, "%s: argument 2 outside 0 to 2", d->name);
        if (lua_type(L, first+2) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+2)) || std::abs(lua_tonumber(L, first+2)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        break;
    case 0xF130C437FD58B580ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 31)
            return luaL_error(L, "%s: argument 2 outside 0 to 31", d->name);
        break;
    case 0x93B934401587D3FFull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 31)
            return luaL_error(L, "%s: argument 2 outside 0 to 31", d->name);
        break;
    case 0x1A527EDDB4568D2Full:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < -1 || lua_tointeger(L, first+1) > 0)
            return luaL_error(L, "%s: argument 2 outside -1 to 0", d->name);
        break;
    case 0x112FE25D2FF11EC7ull:
        if (lua_type(L, first+1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        break;
    case 0x67096786675FFCB9ull:
        if (lua_type(L, first+1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected finite number", d->name);
        break;
    default: break;
    }
    // PED per-character scalar writes; refuse absent authority and keep the boolean return ABI.
    if (d->id == 0x295DD86469A6A4C9ull || d->id == 0x44BEF7812CAA1D0Eull) {
        const bool senses=d->id==0x44BEF7812CAA1D0Eull;
        if (lua_gettop(L) != first+1 || !lua_isinteger(L,first))
            return luaL_error(L,"%s requires a ped handle and one scalar",d->name);
        double amount=0;
        bool toggle=false;
        if (senses) {
            if (lua_type(L,first+1)!=LUA_TNUMBER) return luaL_error(L,"%s requires a number",d->name);
            amount=lua_tonumber(L,first+1);
            if (!std::isfinite(amount)||amount<0.0||amount>3.0) { lua_pushboolean(L,0); return 1; }
        } else {
            if (lua_type(L,first+1)!=LUA_TBOOLEAN) return luaL_error(L,"%s requires a boolean",d->name);
            toggle=lua_toboolean(L,first+1)!=0;
        }
        const Entity ped=entityOf(lua_tointeger(L,first));
        if (!ped.valid() || !g_env.pedTakesOrders || !g_env.pedTakesOrders(ped)) {
            if (senses) { lua_pushboolean(L,0); return 1; } return 0;
        }
        beginCells(0xD225B15A307E896Eull);
        pushCell(ped.a); pushCell(ped.b);
        const uint64_t* type=finishCells();
        if (!type || !(type[0]&0xff)) {
            if (senses) { lua_pushboolean(L,0); return 1; } return 0;
        }
        beginCells(d->id);
        pushCell(ped.a); pushCell(ped.b);
        if (senses) pushFloatCell(static_cast<float>(amount)); else pushCell(toggle?1u:0u);
        const uint64_t* result=finishCells();
        if (senses) { lua_pushboolean(L,result && (result[0]&0xff)); return 1; }
        return 0;
    }
    // Only these named setters restrict values and require control of the ped.
    if (first == 1 && ((d->id == 0x5C14911DCD0BCDF9ull && !strcmp(d->name, "SetPedAiScalar184")) ||
                       (d->id == 0x2B88CDD863B13AF6ull && !strcmp(d->name, "SetPedComponent43Mode1C8")))) {
        const bool scalar = d->id == 0x5C14911DCD0BCDF9ull;
        if (lua_gettop(L) != 2 || !lua_isinteger(L, 1) ||
            (scalar ? lua_type(L, 2) != LUA_TNUMBER : !lua_isinteger(L, 2)))
            return luaL_error(L, "%s requires a ped handle and a numeric value", d->name);
        const auto value = lua_tonumber(L, 2);
        if (scalar ? (!std::isfinite(value) || value < 0 || value > 1) : (value < 2 || value > 4))
            return luaL_argerror(L, 2, scalar ? "expected a finite number in [0,1]" : "expected mode 2, 3 or 4");
        const auto handle = lua_tointeger(L, 1);
        if (handle <= 0 || handle > INT32_MAX) return 0;
        const Entity ped = entityOf(static_cast<int>(handle));
        if (!ped.valid() || !g_env.pedTakesOrders) return 0;
        beginCells(0xD225B15A307E896Eull);
        pushCell(ped.a);
        pushCell(ped.b);
        const auto* type = finishCells();
        if (!type || !(type[0] & 0xff) || !g_env.pedTakesOrders(ped)) return 0;
        beginCells(d->id);
        pushCell(ped.a);
        pushCell(ped.b);
        if (scalar) pushFloatCell(static_cast<float>(value));
        else pushCell(static_cast<uint32_t>(value));
        (void)finishCells();
        return 0;
    }
    // PED scalar writes: fail closed without local ped authority, and validate all cells.
    if (d->id == 0x5024FE6DF99FBFD5ull ||
        d->id == 0xB296653CEE857CE8ull ||
        d->id == 0xEFD72B9234D304F3ull) {
        if (lua_gettop(L) != first+1 || !lua_isinteger(L,first))
            return luaL_error(L,"%s requires a ped handle and one scalar",d->name);
        const bool radius=d->id==0x5024FE6DF99FBFD5ull;
        const bool flag=d->id==0xB296653CEE857CE8ull;
        double amount=0;
        int64_t value=0;
        if (radius) {
            if (lua_type(L,first+1)!=LUA_TNUMBER) return luaL_error(L,"%s requires a number",d->name);
            amount=lua_tonumber(L,first+1);
            if (!std::isfinite(amount) || amount<0.0 || amount>10.0) return 0;
        } else if (flag) {
            if (lua_type(L,first+1)!=LUA_TBOOLEAN) return luaL_error(L,"%s requires a boolean",d->name);
            value=lua_toboolean(L,first+1)?1:0;
        } else {
            if (!lua_isinteger(L,first+1)) return luaL_error(L,"%s requires an integer",d->name);
            value=lua_tointeger(L,first+1);
            if (value < -2147483648ll || value>2147483647ll) return 0;
        }
        const Entity ped=entityOf(lua_tointeger(L,first));
        if (!ped.valid() || !g_env.pedTakesOrders || !g_env.pedTakesOrders(ped)) return 0;
        beginCells(0xD225B15A307E896Eull);
        pushCell(ped.a); pushCell(ped.b);
        const uint64_t* type=finishCells();
        if (!type || !(type[0]&0xff)) return 0;
        beginCells(d->id);
        pushCell(ped.a); pushCell(ped.b);
        if (radius) pushFloatCell(static_cast<float>(amount)); else pushCell(static_cast<uint32_t>(value));
        (void)finishCells();
        return 0;
    }
    // The loot query returns two hashes in one native result cell.
    if (d->id == 0xF70DA920004908BAull && !strcmp(d->name, "GetPedKnownLootTables")) {
        if (lua_gettop(L) != first || !lua_isinteger(L, first))
            return luaL_error(L, "%s requires a ped handle", d->name);
        const Entity ped = entityOf(lua_tointeger(L, first));
        uint64_t hashes = 0;
        if (ped.valid()) {
            beginCells(d->id);
            pushCell(ped.a);
            pushCell(ped.b);
            const uint64_t* result = finishCells();
            if (result) hashes = result[0];
        }
        lua_pushinteger(L, static_cast<lua_Integer>(hashes & 0xffffffffull));
        lua_pushinteger(L, static_cast<lua_Integer>(hashes >> 32));
        return 2;
    }
    // The engine does not bound the bit index. Only bit 3 is exposed here.
    if (first == 1 && d->id == 0xE56DFA02B0C7B1A4ull && !strcmp(d->name, "ChangePedComponent43Flag3")) {
        if (lua_gettop(L) != 2 || !lua_isinteger(L, 1) || lua_type(L, 2) != LUA_TBOOLEAN)
            return luaL_error(L, "%s requires a ped handle and a boolean", d->name);
        const auto handle = lua_tointeger(L, 1);
        if (handle < 1 || handle > INT32_MAX || !g_env.pedTakesOrders) return 0;
        const Entity ped = entityOf(handle);
        if (!ped.valid()) return 0;
        beginCells(0xD225B15A307E896Eull);
        pushCell(ped.a);
        pushCell(ped.b);
        const auto* type = finishCells();
        if (!type || !(type[0] & 0xff) || !g_env.pedTakesOrders(ped)) return 0;
        beginCells(d->id);
        pushCell(ped.a);
        pushCell(ped.b);
        pushCell(3u);
        pushCell(lua_toboolean(L, 2) ? 1u : 0u);
        (void)finishCells();
        return 0;
    }
    // PED singleton lists. The hand selector is true for left, false for right.
    if (d->id == 0xC9B528B5CB1222A6ull || d->id == 0xD3DC4A2C27EBE4E7ull ||
        d->id == 0xFF89AC1327885E72ull) {
        const bool target = d->id == 0xC9B528B5CB1222A6ull;
        const bool request = d->id == 0xD3DC4A2C27EBE4E7ull;
        if (lua_gettop(L) != first + (request ? 2 : 1) || !lua_isinteger(L, first) ||
            (target ? !lua_isinteger(L,first+1) : lua_type(L,first+1)!=LUA_TBOOLEAN) ||
            (request && lua_type(L,first+2)!=LUA_TBOOLEAN))
            return luaL_error(L, "%s: invalid singleton arguments", d->name);
        const Entity ped = entityOf(lua_tointeger(L, first));
        auto isPed = [&](const Entity& e) {
            if (!e.valid()) return false;
            beginCells(0xD225B15A307E896Eull);
            pushCell(e.a);
            pushCell(e.b);
            const uint64_t* result = finishCells();
            return result && (result[0] & 0xff) != 0;
        };
        if (!isPed(ped) || !g_env.pedTakesOrders || !g_env.pedTakesOrders(ped)) return 0;
        alignas(16) uint32_t data[16] = {};
        data[2] = data[3] = 1;
        data[4] = target ? 16 : 4;
        if (target) {
            const Entity other = entityOf(lua_tointeger(L,first+1));
            if (!isPed(other) || (other.a == ped.a && other.b == ped.b)) return 0;
            memcpy(data+10, &other.a, 8);
            memcpy(data+12, &other.b, 8);
        } else {
            data[10] = lua_toboolean(L,first+1) ? 0xC9843C43u : 0xE4B1CF68u;
        }
        beginCells(d->id);
        pushCell(ped.a);
        pushCell(ped.b);
        pushCell(reinterpret_cast<uint64_t>(data));
        if (request) pushCell(lua_toboolean(L,first+2) ? 1 : 0);
        (void)finishCells();
        return 0;
    }
    // Override value false still installs the override. Only the clear call removes it.
    if (first == 1 && ((d->id == 0xD7E6EB2F7F2ABEB3ull && !strcmp(d->name, "ApplyPedComponent47Override4")) ||
                       (d->id == 0x16949799D9A3FD3Aull && !strcmp(d->name, "ClearPedComponent47Override4")))) {
        const bool apply = d->id == 0xD7E6EB2F7F2ABEB3ull;
        if (lua_gettop(L) != (apply ? 2 : 1) || !lua_isinteger(L, 1) ||
            (apply && lua_type(L, 2) != LUA_TBOOLEAN))
            return luaL_error(L, "%s: expected a ped handle and a boolean only for apply", d->name);
        const auto handle = lua_tointeger(L, 1);
        if (handle < 1 || handle > INT32_MAX || !g_env.pedTakesOrders) return 0;
        const Entity ped = entityOf(handle);
        if (!ped.valid()) return 0;
        beginCells(0xD225B15A307E896Eull);
        pushCell(ped.a);
        pushCell(ped.b);
        const auto* type = finishCells();
        if (!type || !(type[0] & 0xff) || !g_env.pedTakesOrders(ped)) return 0;
        beginCells(d->id);
        pushCell(ped.a);
        pushCell(ped.b);
        if (apply) pushCell(lua_toboolean(L, 2) ? 1u : 0u);
        (void)finishCells();
        return 0;
    }
    // PED timed state carries two opaque keys in one cell.
    if (d->id == 0x06CF752F2E7B4B9Cull) {
        if (lua_gettop(L) != first+3 || !lua_isinteger(L, first))
            return luaL_error(L, "%s: expected ped, two keys and duration", d->name);
        uint64_t keys = 0;
        for (int i = 0; i < 2; ++i) {
            const auto key = lua_tointeger(L,first+1+i);
            if (!lua_isinteger(L,first+1+i) || key < -2147483648LL || key > 4294967295LL)
                return luaL_error(L, "%s: invalid key", d->name);
            keys |= static_cast<uint64_t>(static_cast<uint32_t>(key)) << (32*i);
        }
        const auto ms = lua_tointeger(L,first+3);
        if (!lua_isinteger(L,first+3) || (ms != 5000 && ms != 10000))
            return luaL_error(L, "%s: duration must be 5000 or 10000 milliseconds", d->name);
        const Entity ped = entityOf(lua_tointeger(L,first));
        if (!ped.valid() || !g_env.pedTakesOrders || !g_env.pedTakesOrders(ped)) return 0;
        beginCells(0xD225B15A307E896Eull);
        pushCell(ped.a);
        pushCell(ped.b);
        const uint64_t* type = finishCells();
        if (!type || !(type[0]&0xff)) return 0;
        beginCells(d->id);
        pushCell(ped.a);
        pushCell(ped.b);
        pushCell(keys);
        pushCell(static_cast<uint32_t>(ms));
        (void)finishCells();
        return 0;
    }
    // PED structured arguments. All storage is private to a synchronous call.
    switch (d->id) {
    case 0x2479A6CCC3FDE36Cull:
    case 0xE50CC3D9642FC865ull:
    case 0x44A9F41AFDE31DEDull:
    case 0x184592ADA7D46AFBull:
    case 0x886750AC410F0141ull:
    case 0xD97D0242193AB931ull:
    case 0x75691FE93672D757ull:
    case 0x0C6A7F2CD96BA89Aull:
    case 0x6598E15722018E76ull: {
        const bool timer = d->id == 0xD97D0242193AB931ull;
        const bool item = d->id == 0x44A9F41AFDE31DEDull;
        const bool output = item || d->id == 0x2479A6CCC3FDE36Cull || d->id == 0xE50CC3D9642FC865ull;
        const bool key = d->id == 0x886750AC410F0141ull;
        const bool write = timer || d->id == 0x75691FE93672D757ull || d->id == 0x0C6A7F2CD96BA89Aull;
        if (!lua_isinteger(L, first) || lua_gettop(L) != first + (output ? 0 : timer ? 3 : 2))
            return luaL_error(L, "%s: invalid typed arguments", d->name);
        alignas(16) uint32_t storage[74] = {};
        uint64_t cell = reinterpret_cast<uint64_t>(storage);
        auto word = [&](int offset) {
            if (!lua_isinteger(L, first+offset)) return false;
            const auto value = lua_tointeger(L, first+offset);
            return value >= -2147483648LL && value <= 4294967295LL;
        };
        if (timer) {
            const double lo = lua_tonumber(L, first+1), hi = lua_tonumber(L, first+2);
            if (lua_type(L, first+1) != LUA_TNUMBER || lua_type(L, first+2) != LUA_TNUMBER ||
                !std::isfinite(lo) || !std::isfinite(hi) || lo < 0 || lo > hi || hi > 60000 || !word(3))
                return luaL_error(L, "%s: expected ordered milliseconds up to 60000 and a hash", d->name);
            const float pair[2] = {static_cast<float>(lo), static_cast<float>(hi)};
            memcpy(&cell, pair, sizeof cell);
        } else if (!output) {
            if (!word(1) || !word(2))
                return luaL_error(L, "%s: expected low and high 32-bit words", d->name);
            const uint64_t bits = static_cast<uint32_t>(lua_tointeger(L, first+1)) |
                (static_cast<uint64_t>(static_cast<uint32_t>(lua_tointeger(L, first+2))) << 32);
            if (key) cell = bits;
            else {
                if (!bits) return luaL_error(L, "%s: empty mask", d->name);
                storage[4] = sizeof(uint32_t);
                for (unsigned bit = 0; bit < 64; ++bit)
                    if (bits & (1ull << bit)) storage[10 + storage[2]++] = bit;
            }
        }
        const Entity ped = entityOf(lua_tointeger(L, first));
        bool valid = ped.valid() && (!write || !g_env.pedTakesOrders || g_env.pedTakesOrders(ped));
        if (valid) {
            beginCells(0xD225B15A307E896Eull);
            pushCell(ped.a);
            pushCell(ped.b);
            const uint64_t* type = finishCells();
            valid = type && (type[0] & 0xff);
        }
        const uint64_t* result = nullptr;
        if (valid) {
            beginCells(d->id);
            pushCell(ped.a);
            pushCell(ped.b);
            pushCell(cell);
            if (timer) pushCell(static_cast<uint32_t>(lua_tointeger(L, first+3)));
            result = finishCells();
        }
        if (write) return 0;
        if (item) lua_pushinteger(L, storage[17] <= 4 ? storage[17] : 0);
        else lua_pushboolean(L, result && (result[0] & 0xff));
        return 1;
    }
    default: break;
    }
    // PED query outputs stay on this stack. Raw aliases follow the same arity checks.
    if (d->id == 0x1A1EA23ED253F291ull || d->id == 0xEC17EE9CC45CD0F3ull) {
        const bool point = d->id == 0xEC17EE9CC45CD0F3ull;
        if (lua_gettop(L) != first + (point ? 1 : 0) || !lua_isinteger(L, first) ||
            (point && lua_type(L, first+1) != LUA_TBOOLEAN))
            return luaL_error(L, "%s: expected a ped handle and only the documented options", d->name);
        const Entity ped = entityOf(lua_tointeger(L, first));
        bool valid = ped.valid();
        if (valid) {
            beginCells(0xD225B15A307E896Eull);
            pushCell(ped.a);
            pushCell(ped.b);
            const uint64_t* type = finishCells();
            valid = type && (type[0] & 0xff);
        }
        alignas(16) float xyz[4] = {};
        alignas(16) uint32_t weapon = 0;
        const uint64_t* result = nullptr;
        if (valid) {
            beginCells(d->id);
            pushCell(ped.a);
            pushCell(ped.b);
            pushCell(point ? reinterpret_cast<uint64_t>(xyz) : reinterpret_cast<uint64_t>(&weapon));
            if (point) pushCell(lua_toboolean(L, first+1) ? 1 : 0);
            result = finishCells();
        }
        if (point) {
            const bool ok = result && (result[0] & 0xff) && std::isfinite(xyz[0]) &&
                            std::isfinite(xyz[1]) && std::isfinite(xyz[2]);
            lua_pushboolean(L, ok);
            for (int i = 0; i < 3; ++i) lua_pushnumber(L, ok ? xyz[i] : 0.0f);
            return 4;
        }
        Entity source{};
        if (result) memcpy(&source, result, sizeof source);
        lua_pushinteger(L, result && source.valid() ? handleOf(source) : 0);
        lua_pushinteger(L, result ? static_cast<lua_Integer>(weapon) : 0);
        return 2;
    }
    // PED relax requests use a host-owned zeroed block. Never forward script addresses.
    if (d->id == 0x54B629567F80CD9Aull) {
        if (lua_gettop(L) != first + 2 || !lua_isinteger(L, first) ||
            !lua_isinteger(L, first+1) || !lua_isinteger(L, first+2))
            return luaL_error(L, "%s requires ped, minimum ms and maximum ms", d->name);
        const auto lo = lua_tointeger(L, first+1);
        const auto hi = lua_tointeger(L, first+2);
        if (lo < 0 || hi < lo || hi > 60000)
            return luaL_error(L, "%s requires 0 <= minimum <= maximum <= 60000 ms", d->name);
        const Entity ped = entityOf(lua_tointeger(L, first));
        if (!ped.valid() || (g_env.pedTakesOrders && !g_env.pedTakesOrders(ped))) {
            lua_pushboolean(L, false);
            return 1;
        }
        beginCells(0xD225B15A307E896Eull);
        pushCell(ped.a);
        pushCell(ped.b);
        const uint64_t* type = finishCells();
        if (!type || !(type[0] & 0xff)) {
            lua_pushboolean(L, false);
            return 1;
        }
        alignas(16) uint32_t request[32] = {0x4349E22Bu, static_cast<uint32_t>(lo), static_cast<uint32_t>(hi)};
        beginCells(d->id);
        pushCell(ped.a);
        pushCell(ped.b);
        pushCell(reinterpret_cast<uint64_t>(request));
        const uint64_t* result = finishCells();
        lua_pushboolean(L, result && (result[0] & 0xff) != 0);
        return 1;
    }
    // PED scalar constraints apply to named and raw calls.
    switch (d->id) {
    case 0x438EF01B6A17C8D7ull:
        if (lua_type(L, first+1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected a finite float", d->name);
        break;
    case 0xFD9C071918446FC4ull:
        if (lua_type(L, first+1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected a finite float", d->name);
        break;
    case 0x150500A642E44E63ull:
        if (lua_type(L, first+1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected a finite float", d->name);
        if (lua_type(L, first+2) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+2)) || std::abs(lua_tonumber(L, first+2)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected a finite float", d->name);
        break;
    case 0xF035151831499B64ull:
        if (lua_type(L, first+1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected a finite float", d->name);
        break;
    case 0x93CA7214A2F6FBF2ull:
        if (lua_type(L, first+1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected a finite float", d->name);
        break;
    case 0xDAF07979EB8FCFB3ull:
        if (lua_type(L, first+1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected a finite float", d->name);
        break;
    case 0x3C237D14184A9CF6ull:
        if (lua_type(L, first+1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected a finite float", d->name);
        break;
    case 0xEF631C3EEEA7FB66ull:
        if (lua_type(L, first+1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected a finite float", d->name);
        break;
    case 0xFACA287A3CDA126Bull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 6)
            return luaL_error(L, "%s: invalid selector or duration", d->name);
        break;
    case 0xD4284D0DB6C62766ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 6)
            return luaL_error(L, "%s: invalid selector or duration", d->name);
        break;
    case 0xF2068B9D18FB0D3Dull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 18)
            return luaL_error(L, "%s: invalid selector or duration", d->name);
        break;
    case 0xBB571B3FB0D89FC1ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 18)
            return luaL_error(L, "%s: invalid selector or duration", d->name);
        break;
    case 0x93FD186DEF384C9Dull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 18)
            return luaL_error(L, "%s: invalid selector or duration", d->name);
        break;
    case 0x5F561C8939A0B416ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 5)
            return luaL_error(L, "%s: invalid selector or duration", d->name);
        break;
    case 0xF377EDDFD1720842ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 5)
            return luaL_error(L, "%s: invalid selector or duration", d->name);
        break;
    case 0x934298353F8068EEull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 63)
            return luaL_error(L, "%s: invalid selector or duration", d->name);
        break;
    case 0x5117488EEC420EA9ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 63)
            return luaL_error(L, "%s: invalid selector or duration", d->name);
        break;
    case 0x103436A0113B31BAull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 63)
            return luaL_error(L, "%s: invalid selector or duration", d->name);
        break;
    case 0xA57AD1B55EB4E1D8ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 63)
            return luaL_error(L, "%s: invalid selector or duration", d->name);
        break;
    case 0xCF589DFC76C97EBEull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 63)
            return luaL_error(L, "%s: invalid selector or duration", d->name);
        break;
    case 0xA5A0127C4208D043ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 127)
            return luaL_error(L, "%s: invalid selector or duration", d->name);
        break;
    case 0x895DCFB4698674C9ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 299)
            return luaL_error(L, "%s: invalid selector or duration", d->name);
        break;
    case 0x07451A88ADFCFC70ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 291)
            return luaL_error(L, "%s: invalid selector or duration", d->name);
        break;
    case 0x516A49E480F6F6A7ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 291)
            return luaL_error(L, "%s: invalid selector or duration", d->name);
        break;
    case 0xC3085EDD7CED87A3ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 2147483647)
            return luaL_error(L, "%s: invalid selector or duration", d->name);
        break;
    case 0x382010F8E2E729CBull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 18)
            return luaL_error(L, "%s: invalid selector or duration", d->name);
        if (lua_type(L, first+2) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+2)) || std::abs(lua_tonumber(L, first+2)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected a finite float", d->name);
        break;
    case 0xF5F81D30CBD8EC18ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 18)
            return luaL_error(L, "%s: invalid selector or duration", d->name);
        break;
    case 0x3E81CFC1C0233E07ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 18)
            return luaL_error(L, "%s: invalid selector or duration", d->name);
        if (lua_type(L, first+2) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+2)) || std::abs(lua_tonumber(L, first+2)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected a finite float", d->name);
        break;
    case 0x2C5522121E4C41F8ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 18)
            return luaL_error(L, "%s: invalid selector or duration", d->name);
        break;
    case 0xE25769A7AD5DB275ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 18)
            return luaL_error(L, "%s: invalid selector or duration", d->name);
        break;
    case 0xEB91589DF2AD15B8ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 127)
            return luaL_error(L, "%s: invalid selector or duration", d->name);
        break;
    case 0x14D76F7A8AFEFF04ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 127)
            return luaL_error(L, "%s: invalid selector or duration", d->name);
        break;
    case 0xF14EF1058EFF53D6ull:
        if (lua_type(L, first+1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected a finite float", d->name);
        break;
    case 0x4D29D2CF663C93A0ull:
        if (lua_type(L, first+2) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+2)) || std::abs(lua_tonumber(L, first+2)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected a finite float", d->name);
        break;
    case 0x8260873322470EBBull:
        if (lua_type(L, first+2) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+2)) || std::abs(lua_tonumber(L, first+2)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected a finite float", d->name);
        break;
    case 0x4BAA8037E4C3064Bull:
        if (lua_type(L, first+1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected a finite float", d->name);
        break;
    case 0xD1E1C64DF6DEA04Full:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 4)
            return luaL_error(L, "%s: invalid selector or duration", d->name);
        break;
    case 0x13CB5954F167AFCEull:
        if (lua_type(L, first+3) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+3)) || std::abs(lua_tonumber(L, first+3)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected a finite float", d->name);
        break;
    case 0x58A5FA329C21404Bull:
        if (lua_type(L, first+1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected a finite float", d->name);
        break;
    case 0x49BF8B0B044F142Full:
        if (lua_type(L, first+1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected a finite float", d->name);
        break;
    case 0x7C3F6121E0BB481Dull:
        if (lua_type(L, first+1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected a finite float", d->name);
        break;
    case 0xEBAC1F71D1A4A2E0ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 2000)
            return luaL_error(L, "%s: invalid selector or duration", d->name);
        break;
    case 0x2C947385734B6018ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 1)
            return luaL_error(L, "%s: invalid selector or duration", d->name);
        break;
    case 0x25561F473062A7F5ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 31)
            return luaL_error(L, "%s: invalid selector or duration", d->name);
        break;
    case 0x1EA21DD31BB8EA95ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 31)
            return luaL_error(L, "%s: invalid selector or duration", d->name);
        break;
    case 0xA037B6BDB9712179ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 23)
            return luaL_error(L, "%s: invalid selector or duration", d->name);
        break;
    case 0x1E9DC3DD4AF70C88ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 23)
            return luaL_error(L, "%s: invalid selector or duration", d->name);
        break;
    case 0x620D66EB6419777Aull:
        if (lua_type(L, first+2+(lua_type(L, first+1)==LUA_TNUMBER ? 2 : 0)) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+2+(lua_type(L, first+1)==LUA_TNUMBER ? 2 : 0))) || std::abs(lua_tonumber(L, first+2+(lua_type(L, first+1)==LUA_TNUMBER ? 2 : 0))) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected a finite float", d->name);
        break;
    case 0x4717A06054BEA8CBull:
        if (lua_type(L, first+2+(lua_type(L, first+1)==LUA_TNUMBER ? 2 : 0)) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+2+(lua_type(L, first+1)==LUA_TNUMBER ? 2 : 0))) || std::abs(lua_tonumber(L, first+2+(lua_type(L, first+1)==LUA_TNUMBER ? 2 : 0))) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected a finite float", d->name);
        break;
    case 0x82DFA1E171C31EAEull:
        if (lua_type(L, first+2+(lua_type(L, first+1)==LUA_TNUMBER ? 2 : 0)) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+2+(lua_type(L, first+1)==LUA_TNUMBER ? 2 : 0))) || std::abs(lua_tonumber(L, first+2+(lua_type(L, first+1)==LUA_TNUMBER ? 2 : 0))) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected a finite float", d->name);
        if (lua_type(L, first+3+(lua_type(L, first+1)==LUA_TNUMBER ? 2 : 0)) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+3+(lua_type(L, first+1)==LUA_TNUMBER ? 2 : 0))) || std::abs(lua_tonumber(L, first+3+(lua_type(L, first+1)==LUA_TNUMBER ? 2 : 0))) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected a finite float", d->name);
        break;
    case 0x582CE5FAC780410Full:
        if (lua_type(L, first+2+(lua_type(L, first+1)==LUA_TNUMBER ? 2 : 0)) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+2+(lua_type(L, first+1)==LUA_TNUMBER ? 2 : 0))) || std::abs(lua_tonumber(L, first+2+(lua_type(L, first+1)==LUA_TNUMBER ? 2 : 0))) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected a finite float", d->name);
        break;
    case 0xF9F92877E2DC2C08ull:
        if (lua_type(L, first+1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected a finite float", d->name);
        break;
    case 0x8576510E08CD8533ull: {
        if (!lua_isinteger(L, first+1)) return luaL_error(L, "%s: expected event type", d->name);
        const auto eventType = lua_tointeger(L, first+1);
        if (eventType != 0 && eventType != 1 && eventType != 3 && eventType != 45 && eventType != 88 && eventType != 90 && eventType != 92 && eventType != 97)
            return luaL_error(L, "%s: unsupported memory event type", d->name);
        break;
    }
    case 0x9F5C423BCDBE8347ull: {
        if (!lua_isinteger(L, first+1)) return luaL_error(L, "%s: expected event type", d->name);
        const auto eventType = lua_tointeger(L, first+1);
        if (eventType != 27)
            return luaL_error(L, "%s: unsupported memory event type", d->name);
        break;
    }
    case 0xD7FEAF17C2AFD118ull:
        if (lua_type(L, first+1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected a finite float", d->name);
        if (lua_type(L, first+2) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+2)) || std::abs(lua_tonumber(L, first+2)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected a finite float", d->name);
        break;
    case 0xFDAB495C21F6C315ull:
        if (lua_type(L, first+2) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+2)) || std::abs(lua_tonumber(L, first+2)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected a finite float", d->name);
        break;
    case 0x59791CA11BEAE9E6ull:
        if (!lua_isinteger(L, first+2) || lua_tointeger(L, first+2) < 0 || lua_tointeger(L, first+2) > 6)
            return luaL_error(L, "%s: priority must be 0 through 6", d->name);
        break;
    case 0xD97D0242193AB931ull:
        if (lua_type(L, first+1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected a finite float", d->name);
        break;
    case 0x575318448FBD32EAull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 13)
            return luaL_error(L, "%s: invalid selector or duration", d->name);
        break;
    case 0x69E888B9B88DD7CBull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 0)
            return luaL_error(L, "%s: invalid selector or duration", d->name);
        break;
    case 0x97A08EC5E58CA267ull: {
        const auto index = lua_tointeger(L, first+1);
        if (!lua_isinteger(L, first+1) || (index != 7))
            return luaL_error(L, "%s: unsupported index", d->name);
        break;
    }
    case 0x778EAF02CB3EEEEBull: {
        const auto index = lua_tointeger(L, first+1);
        if (!lua_isinteger(L, first+1) || (index != 1 && index != 5 && index != 8 && index != 17))
            return luaL_error(L, "%s: unsupported index", d->name);
        break;
    }
    case 0xEDFA1696DFAA29EFull: {
        const auto index = lua_tointeger(L, first+1);
        if (!lua_isinteger(L, first+1) || (index != 1 && index != 5 && index != 8 && index != 17))
            return luaL_error(L, "%s: unsupported index", d->name);
        if (lua_type(L, first+2) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+2)) || std::abs(lua_tonumber(L, first+2)) > 3.4028234663852886e38) return luaL_error(L, "%s: invalid fade", d->name);
        break;
    }
    case 0xFDF5C2281251A7ECull: {
        const auto index = lua_tointeger(L, first+1);
        if (!lua_isinteger(L, first+1) || (index != 1 && index != 5 && index != 8 && index != 17))
            return luaL_error(L, "%s: unsupported index", d->name);
        break;
    }
    case 0xE87223F8BC3B8547ull: {
        const auto index = lua_tointeger(L, first+1);
        if (!lua_isinteger(L, first+1) || (index != 0 && index != 1 && index != 2 && index != 3 && index != 4 && index != 5 && index != 6 && index != 7))
            return luaL_error(L, "%s: unsupported index", d->name);
        if (!lua_isinteger(L, first+2) || lua_tointeger(L, first+2) < 0 || lua_tointeger(L, first+2) > 11) return luaL_error(L, "%s: invalid level", d->name);
        break;
    }
    case 0x302FF9A2AA99315Bull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 70)
            return luaL_error(L, "%s: invalid selector or duration", d->name);
        break;
    case 0x5CA5CEF4405ADB37ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 3)
            return luaL_error(L, "%s: invalid selector or duration", d->name);
        break;
    case 0xFE37866B9CC07C4Cull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 291)
            return luaL_error(L, "%s: invalid selector or duration", d->name);
        break;
    case 0xBF02DDDA499ADDB5ull:
        if (lua_type(L, first+1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected a finite float", d->name);
        break;
    case 0x70D4F90A3421A63Bull:
        if (lua_type(L, first+2) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+2)) || lua_tonumber(L, first+2) < 0 || lua_tonumber(L, first+2) > 2000) return luaL_error(L, "%s: range must be 0 through 2000", d->name);
        break;
    case 0x7BC29BDDF6231CC4ull:
        if (!lua_isinteger(L, first+2) || lua_tointeger(L, first+2) < 0 || lua_tointeger(L, first+2) > 3) return luaL_error(L, "%s: invalid group slot", d->name);
        break;
    case 0x4B82B05DFBDE3A99ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 31)
            return luaL_error(L, "%s: invalid selector or duration", d->name);
        break;
    case 0x8D4C9CA7B13B15D0ull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 7)
            return luaL_error(L, "%s: invalid selector or duration", d->name);
        break;
    case 0x5885467E66E0494Dull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 255)
            return luaL_error(L, "%s: invalid selector or duration", d->name);
        break;
    case 0x5024FE6DF99FBFD5ull:
        if (lua_type(L, first+1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected a finite float", d->name);
        break;
    case 0x58F42912BE725C5Aull:
        if (!lua_isinteger(L, first+1) || lua_tointeger(L, first+1) < 0 || lua_tointeger(L, first+1) > 3)
            return luaL_error(L, "%s: invalid selector or duration", d->name);
        break;
    case 0x2190BED3ECEB9AE7ull:
        if (lua_type(L, first+1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected a finite float", d->name);
        break;
    case 0x44BEF7812CAA1D0Eull:
        if (lua_type(L, first+1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, first+1)) || std::abs(lua_tonumber(L, first+1)) > 3.4028234663852886e38)
            return luaL_error(L, "%s: expected a finite float", d->name);
        break;
    default: break;
    }
    // PED appearance: restrict to a mapped, controllable ped and finite normalized amount.
    if (d->id == 0x10128FD6A87EE4A5ull) {
        if (lua_gettop(L) != first+1 || !lua_isinteger(L,first) || lua_type(L,first+1)!=LUA_TNUMBER)
            return luaL_error(L,"%s requires a ped handle and wetness from 0 to 1",d->name);
        const double value=lua_tonumber(L,first+1);
        if (!std::isfinite(value) || value<0.0 || value>1.0) return 0;
        const Entity ped=entityOf(lua_tointeger(L,first));
        if (!ped.valid() || (g_env.pedTakesOrders && !g_env.pedTakesOrders(ped))) return 0;
        beginCells(0xD225B15A307E896Eull); // IsEntityAPed
        pushCell(ped.a); pushCell(ped.b);
        const uint64_t* type=finishCells();
        if (!type || !(type[0]&0xff)) return 0;
        beginCells(d->id);
        pushCell(ped.a); pushCell(ped.b); pushFloatCell(static_cast<float>(value));
        (void)finishCells();
        return 0;
    }

    // The named predicate owns the required output. Leave the raw pointer alias alone.
    // Both aliases use a loaded recording, five explicit float settings and one option byte.
    if (d->id == 0xC16F576B054990ACull) {
        if (lua_gettop(L) != first + 8 || !lua_isinteger(L, first) ||
            !lua_isinteger(L, first + 1) || !lua_isinteger(L, first + 2) ||
            lua_tointeger(L, first) < INT32_MIN || lua_tointeger(L, first) > INT32_MAX ||
            lua_tointeger(L, first + 1) < INT32_MIN || lua_tointeger(L, first + 1) > INT32_MAX ||
            lua_type(L, first + 8) != LUA_TBOOLEAN)
            return luaL_error(L, "%s requires ped, target ped, recording hash, five numbers and bool", d->name);
        std::array<double,5> fields{};
        for (int i = 0; i < 5; ++i) {
            if (lua_type(L, first + 3 + i) != LUA_TNUMBER)
                return luaL_error(L, "%s requires five numeric settings", d->name);
            fields[i] = lua_tonumber(L, first + 3 + i);
        }
        task_lead_settings::Settings settings{};
        if (!settings.prepare(fields, lua_toboolean(L, first + 8) != 0))
            return luaL_error(L, "%s requires finite float settings", d->name);
        const Entity ped = entityOf(lua_tointeger(L, first));
        const Entity other = entityOf(lua_tointeger(L, first + 1));
        const auto hash = lua_tointeger(L, first + 2);
        if (!ped.valid() || !other.valid() || (ped.a == other.a && ped.b == other.b) ||
            hash <= 0 || static_cast<uint64_t>(hash) > 0xffffffffull ||
            (g_env.pedTakesOrders && !g_env.pedTakesOrders(ped))) return 0;
        for (const auto& target : {ped, other}) {
            vimp::gamehost::detail::ScriptCells taskCall1(0xD225B15A307E896Eull);
            taskCall1.push(target.a); taskCall1.push(target.b);
            const uint64_t* isPed = taskCall1.finish();
            if (!isPed || !(isPed[0] & 0xff)) return 0;
        }
        vimp::gamehost::detail::ScriptCells taskCall2(0x5FF9C3A234B17417ull);
        taskCall2.push(static_cast<uint32_t>(hash));
        const uint64_t* loaded = taskCall2.finish();
        if (!loaded || !(loaded[0] & 0xff)) return 0;
        vimp::gamehost::detail::ScriptCells taskCall3(d->id);
        taskCall3.push(ped.a); taskCall3.push(ped.b);
        taskCall3.push(other.a); taskCall3.push(other.b);
        for (const auto cell : task_lead_update::route(static_cast<uint32_t>(hash))) taskCall3.push(cell);
        for (const auto cell : settings.cells) taskCall3.push(cell);
        (void)taskCall3.finish();
        return 0;
    }
    // TASK_FOLLOW_PAVEMENT_TO_COORD uses four packed cells after the ped reference.
    if (d->id == 0xB18F2271E4EB8ABEull && first == 1 &&
        !strcmp(d->name, "TaskFollowPavementAtCoord")) {
        if (lua_gettop(L) != 8 || !lua_isinteger(L, 1) || !lua_isinteger(L, 6) ||
            lua_type(L, 7) != LUA_TNUMBER)
            return luaL_error(L, "expected ped, x, y, z, blend, timeoutMs, scalar18, headingRadians");
        const auto handle = lua_tointeger(L, 1), timeout = lua_tointeger(L, 6);
        if (handle <= 0 || handle > INT32_MAX || timeout < -1 || timeout == 0 || timeout > INT32_MAX)
            return luaL_error(L, "invalid ped or timeout");
        auto numberIn = [&](int slot, double limit) {
            const double value = lua_tonumber(L, slot);
            return lua_type(L, slot) == LUA_TNUMBER && std::isfinite(value) && std::abs(value) <= limit;
        };
        if (!numberIn(2, 1e6) || !numberIn(3, 1e6) || !numberIn(4, 1e6) ||
            !numberIn(5, 3) || static_cast<float>(lua_tonumber(L, 5)) <= 0 || !numberIn(7, 100) || lua_tonumber(L, 7) < 0 ||
            !numberIn(8, 3.141593))
            return luaL_error(L, "invalid coordinate, movement blend or scalar");
        uint64_t record[4] = {};
        auto putFloat = [&](unsigned offset, int slot) {
            const float value = static_cast<float>(lua_tonumber(L, slot));
            memcpy(reinterpret_cast<char*>(record) + offset, &value, sizeof(value));
        };
        putFloat(0, 2);
        putFloat(4, 3);
        putFloat(8, 4);
        putFloat(0x10, 5);
        const auto ms = static_cast<int32_t>(timeout);
        memcpy(reinterpret_cast<char*>(record) + 0x14, &ms, sizeof(ms));
        putFloat(0x18, 7);
        putFloat(0x1c, 8);
        const Entity ped = entityOf(static_cast<int>(handle));
        if (!ped.valid() || !g_env.pedTakesOrders) return 0;
        vimp::gamehost::detail::ScriptCells check(0xD225B15A307E896Eull);
        check.push(ped.a);
        check.push(ped.b);
        const auto* ok = check.finish();
        if (!ok || !(ok[0] & 0xff) || !g_env.pedTakesOrders(ped)) return 0;
        vimp::gamehost::detail::ScriptCells direct(d->id);
        direct.push(ped.a);
        direct.push(ped.b);
        for (auto cell : record) direct.push(cell);
        (void)direct.finish();
        return 0;
    }

    // Both spellings use the checked waypoint route and an owned script-speed record.
    if (d->id == 0x593B20376E51EA4Aull) {
        if (lua_gettop(L) != first + 9 || !lua_isinteger(L, first) ||
            !lua_isinteger(L, first + 1) || !lua_isinteger(L, first + 2) ||
            lua_tointeger(L, first) < INT32_MIN || lua_tointeger(L, first) > INT32_MAX ||
            lua_tointeger(L, first + 1) < INT32_MIN || lua_tointeger(L, first + 1) > INT32_MAX ||
            lua_type(L, first + 8) != LUA_TBOOLEAN || lua_type(L, first + 9) != LUA_TNUMBER)
            return luaL_error(L, "%s requires two peds, recording, five settings, bool and magnitude", d->name);
        std::array<double,5> fields{};
        for (int i = 0; i < 5; ++i) {
            if (lua_type(L, first + 3 + i) != LUA_TNUMBER)
                return luaL_error(L, "%s requires numeric settings", d->name);
            fields[i] = lua_tonumber(L, first + 3 + i);
        }
        task_lead_settings::Settings settings{};
        task_speed_input::Record speed{};
        uint32_t ignored{};
        if (!settings.prepare(fields, lua_toboolean(L, first + 8) != 0) ||
            !task_speed_input::prepare(speed, lua_tonumber(L, first + 9), 0, 0, ignored))
            return luaL_error(L, "%s requires finite float settings and magnitude in [0,1]", d->name);
        const auto hash = lua_tointeger(L, first + 2);
        const Entity ped = entityOf(static_cast<int>(lua_tointeger(L, first)));
        const Entity other = entityOf(static_cast<int>(lua_tointeger(L, first + 1)));
        if (hash <= 0 || static_cast<uint64_t>(hash) > 0xffffffffull ||
            !ped.valid() || !other.valid() || (ped.a == other.a && ped.b == other.b) ||
            (g_env.pedTakesOrders && !g_env.pedTakesOrders(ped))) return 0;
        for (const auto& target : {ped, other}) {
            vimp::gamehost::detail::ScriptCells taskCall4(0xD225B15A307E896Eull);
            taskCall4.push(target.a); taskCall4.push(target.b);
            const uint64_t* isPed = taskCall4.finish();
            if (!isPed || !(isPed[0] & 0xff)) return 0;
        }
        vimp::gamehost::detail::ScriptCells taskCall5(0x5FF9C3A234B17417ull);
        taskCall5.push(static_cast<uint32_t>(hash));
        const uint64_t* loaded = taskCall5.finish();
        if (!loaded || !(loaded[0] & 0xff)) return 0;
        vimp::gamehost::detail::ScriptCells taskCall6(d->id);
        taskCall6.push(ped.a); taskCall6.push(ped.b);
        taskCall6.push(other.a); taskCall6.push(other.b);
        for (auto cell : task_lead_update::route(static_cast<uint32_t>(hash))) taskCall6.push(cell);
        for (auto cell : settings.cells) taskCall6.push(cell);
        taskCall6.push(reinterpret_cast<uint64_t>(&speed));
        (void)taskCall6.finish();
        return 0;
    }
    // Restrict to key lookup with +0x0C and every optional setting zero.
    if (d->id == 0x09D93418D2E643B2ull) {
        if (lua_gettop(L) != first + 1 || !lua_isinteger(L, first) ||
            !lua_isinteger(L, first+1) || lua_tointeger(L, first) < INT32_MIN ||
            lua_tointeger(L, first) > INT32_MAX)
            return luaL_error(L, "%s requires a ped handle and an interaction key", d->name);
        const auto key = lua_tointeger(L, first+1);
        const Entity ped = entityOf(static_cast<int>(lua_tointeger(L, first)));
        if (key <= 0 || key > 0xffffffffll || !ped.valid()) {
            lua_pushboolean(L, false);
            return 1;
        }
        vimp::gamehost::detail::ScriptCells taskCall7(0xD225B15A307E896Eull);
        taskCall7.push(ped.a); taskCall7.push(ped.b);
        const uint64_t* isPed = taskCall7.finish();
        if (!isPed || !(isPed[0] & 0xff)) {
            lua_pushboolean(L, false);
            return 1;
        }
        // 44F7E60 reads through +0x42 and writes the resolution at +4.
        // 80 bytes cover the accessed span rounded up to 16-byte alignment.
        alignas(16) uint32_t lookup[20]{};
        lookup[0] = static_cast<uint32_t>(key);
        vimp::gamehost::detail::ScriptCells taskCall8(d->id);
        taskCall8.push(ped.a); taskCall8.push(ped.b);
        taskCall8.push(reinterpret_cast<uint64_t>(lookup));
        const uint64_t* result = taskCall8.finish();
        lua_pushboolean(L, result && (result[0] & 0xff));
        return 1;
    }
    // Restricted ped animation, no caller pointer, flags or optional transforms.
    if (d->id == 0xB818030E885E113Aull) {
        if (lua_gettop(L) != first + 2 || !lua_isinteger(L, first) ||
            lua_tointeger(L, first) < INT32_MIN || lua_tointeger(L, first) > INT32_MAX ||
            !lua_isinteger(L, first + 1) || !lua_isinteger(L, first + 2))
            return luaL_error(L, "%s requires a ped and dictionary and clip hashes", d->name);
        const auto dictionary = lua_tointeger(L, first + 1);
        const auto clip = lua_tointeger(L, first + 2);
        if (dictionary <= 0 || dictionary > 0xffffffffll || clip <= 0 || clip > 0xffffffffll)
            return luaL_error(L, "%s requires nonzero 32-bit hashes", d->name);
        const Entity ped = entityOf(static_cast<int>(lua_tointeger(L, first)));
        if (!ped.valid() || (g_env.pedTakesOrders && !g_env.pedTakesOrders(ped))) return 0;
        vimp::gamehost::detail::ScriptCells taskCall9(0xD225B15A307E896Eull);
        taskCall9.push(ped.a); taskCall9.push(ped.b);
        const uint64_t* isPed = taskCall9.finish();
        if (!isPed || !(isPed[0] & 0xff)) return 0;
        vimp::gamehost::detail::ScriptCells taskCall10(0xFF64BF35D8009017ull);
        taskCall10.push(static_cast<uint32_t>(dictionary));
        const uint64_t* loaded = taskCall10.finish();
        if (!loaded || !(loaded[0] & 0xff)) return 0;
        task_animation::Record data(static_cast<uint32_t>(dictionary), static_cast<uint32_t>(clip));
        vimp::gamehost::detail::ScriptCells taskCall11(d->id);
        taskCall11.push(ped.a); taskCall11.push(ped.b);
        taskCall11.push(reinterpret_cast<uint64_t>(&data));
        (void)taskCall11.finish();
        return 0;
    }
    // The optional vehicle is absent so the engine searches near the ped.
    if (d->id == 0x9FB305D8317CB29Full) {
        if (lua_gettop(L) != first || !lua_isinteger(L, first) ||
            lua_tointeger(L, first) < INT32_MIN || lua_tointeger(L, first) > INT32_MAX)
            return luaL_error(L, "%s requires one ped handle", d->name);
        const Entity ped = entityOf(lua_tointeger(L, first));
        if (!ped.valid() || (g_env.pedTakesOrders && !g_env.pedTakesOrders(ped))) {
            lua_pushboolean(L, false);
            return 1;
        }
        vimp::gamehost::detail::ScriptCells taskCall12(0xD225B15A307E896Eull);
        taskCall12.push(ped.a);
        taskCall12.push(ped.b);
        const auto* isPed = taskCall12.finish();
        if (!isPed || !(isPed[0] & 0xff)) {
            lua_pushboolean(L, false);
            return 1;
        }
        alignas(16) uint64_t refs[4]{ped.a, ped.b, 0, 0};
        vimp::gamehost::detail::ScriptCells taskCall13(d->id);
        taskCall13.push(reinterpret_cast<uint64_t>(refs));
        const auto* result = taskCall13.finish();
        lua_pushboolean(L, result && (result[0] & 0xff) != 0);
        return 1;
    }
    // Build 1.0.2.1: synchronous read of four packed floats and a flag word.
    if (d->id == 0xFE7761FB8EF77B8Cull && !strcmp(d->name, "CheckPedItemInteractionState")) {
        const int count = lua_gettop(L) - first + 1;
        if ((count != 1 && count != 6) || !lua_isinteger(L, first) ||
            lua_tointeger(L, first) < INT32_MIN || lua_tointeger(L, first) > INT32_MAX)
            return luaL_error(L, "%s requires ped or ped, phaseMin, phaseMax, clipMin, clipMax, flags", d->name);
        struct Criteria { float bounds[4]; uint32_t flags; };
        static_assert(sizeof(Criteria) == 20);
        alignas(16) Criteria criteria{{}, 4};
        if (count == 6) {
            for (int j = 0; j < 4; ++j) {
                const int idx = first + 1 + j;
                const double value = lua_tonumber(L, idx);
                if (lua_type(L, idx) != LUA_TNUMBER || !std::isfinite(value) ||
                    value < 0 || value > 3.4028234663852886e38)
                    return luaL_error(L, "%s requires finite nonnegative float bounds", d->name);
                criteria.bounds[j] = static_cast<float>(value);
                if (value > 0 && criteria.bounds[j] == 0)
                    return luaL_error(L, "%s bound underflows float", d->name);
            }
            const auto flags = lua_tointeger(L, first + 5);
            if (!lua_isinteger(L, first + 5) || (static_cast<uint64_t>(flags) & ~0x3Eull))
                return luaL_error(L, "%s accepts only flag bits 2, 4, 8, 16, 32", d->name);
            criteria.flags = static_cast<uint32_t>(flags);
        }
        const Entity ped = entityOf(lua_tointeger(L, first));
        bool matched = false;
        if (ped.valid()) {
            vimp::gamehost::detail::ScriptCells taskCall14(d->id);
            taskCall14.push(ped.a);
            taskCall14.push(ped.b);
            taskCall14.push(reinterpret_cast<uint64_t>(&criteria));
            const uint64_t* result = taskCall14.finish();
            matched = result && (result[0] & 0xff) != 0;
        }
        lua_pushboolean(L, matched);
        return 1;
    }
    // Build 1.0.2.1, hash-only item interaction. Keep the normal item validator enabled.
    if (d->id == 0xABA16E88DDC31078ull && !strcmp(d->name, "StartPedItemInteractionByHash")) {
        if (lua_gettop(L) != first + 1 || !lua_isinteger(L, first) || !lua_isinteger(L, first + 1) ||
            lua_tointeger(L, first) < INT32_MIN || lua_tointeger(L, first) > INT32_MAX ||
            lua_tointeger(L, first + 1) <= 0 || lua_tointeger(L, first + 1) > 0xffffffffll)
            return luaL_error(L, "%s requires ped and nonzero 32-bit item hash", d->name);
        const Entity ped = entityOf(lua_tointeger(L, first));
        bool accepted = false;
        if (ped.valid() && (!g_env.pedTakesOrders || g_env.pedTakesOrders(ped))) {
            vimp::gamehost::detail::ScriptCells taskCall15(0xD225B15A307E896Eull);
            taskCall15.push(ped.a);
            taskCall15.push(ped.b);
            const uint64_t* isPed = taskCall15.finish();
            if (isPed && (isPed[0] & 0xff)) {
                alignas(16) uint32_t record[24]{};
                record[1] = static_cast<uint32_t>(lua_tointeger(L, first + 1));
                vimp::gamehost::detail::ScriptCells taskCall16(d->id);
                taskCall16.push(ped.a);
                taskCall16.push(ped.b);
                taskCall16.push(reinterpret_cast<uint64_t>(record));
                const uint64_t* result = taskCall16.finish();
                accepted = result && (result[0] & 0xff) != 0;
            }
        }
        lua_pushboolean(L, accepted);
        return 1;
    }
    // Vehicle waypoint calls with the inline auxiliary block and flags clear.
    if (d->id == 0x34E64E76400AF82Eull || d->id == 0x1DDE51CFFBE2E856ull) {
        const bool driver = d->id == 0x34E64E76400AF82Eull;
        const int vehicleSlot = first + (driver ? 1 : 0);
        const int count = driver ? 16 : 18;
        if (lua_gettop(L) != vehicleSlot + count)
            return luaL_error(L, "%s requires %d arguments", d->name, vehicleSlot-first+1+count);
        for (int i=first; i<=vehicleSlot; ++i)
            if (!lua_isinteger(L,i) || lua_tointeger(L,i)<INT32_MIN || lua_tointeger(L,i)>INT32_MAX)
                return luaL_error(L, "%s requires entity handles", d->name);
        const Entity vehicle = entityOf(lua_tointeger(L,vehicleSlot));
        const Entity ped = driver ? entityOf(lua_tointeger(L,first)) : Entity{};
        if (!vehicle.valid() || (driver && (!ped.valid() ||
            (g_env.pedTakesOrders && !g_env.pedTakesOrders(ped))))) return 0;
        vehicle_waypoint::Fields v{};
        constexpr char types[] = "uiiiiibbffififfifb";
        for (int i=0; i<count; ++i) {
            const int slot = vehicleSlot+1+i;
            if (types[i]=='b') {
                if (lua_type(L,slot)!=LUA_TBOOLEAN) return luaL_error(L,"%s expected bool",d->name);
                v[i] = lua_toboolean(L,slot) ? 1 : 0;
            } else if (types[i]=='f') {
                if (lua_type(L,slot)!=LUA_TNUMBER || !vehicle_waypoint::packFloat(lua_tonumber(L,slot),v[i]))
                    return luaL_error(L,"%s expected finite float",d->name);
            } else {
                if (!lua_isinteger(L,slot)) return luaL_error(L,"%s expected integer",d->name);
                const auto n = lua_tointeger(L,slot);
                if (i==0 ? (n<=0 || n>0xffffffffLL) : (n<INT32_MIN || n>INT32_MAX))
                    return luaL_error(L,"%s invalid integer range",d->name);
                v[i] = static_cast<uint32_t>(n);
            }
        }
        if (v[1]>INT32_MAX || v[2]>INT32_MAX || v[2]<v[1]) return 0;
        const auto check = [](uint64_t id, Entity e) {
            vimp::gamehost::detail::ScriptCells taskCall17(id);
            taskCall17.push(e.a); taskCall17.push(e.b);
            const auto* result = taskCall17.finish();
            return result && (result[0]&0xff);
        };
        if ((driver && !check(0xD225B15A307E896Eull,ped)) || !check(0xA03313B33C26950Bull,vehicle)) return 0;
        vimp::gamehost::detail::ScriptCells taskCall18(0x8F49AC9944BF22DDull); // GET_PED_IN_VEHICLE_SEAT, driver
        taskCall18.push(vehicle.a); taskCall18.push(vehicle.b); taskCall18.push(UINT32_MAX);
        const auto* seat = taskCall18.finish();
        if (!seat || seat[0] != ped.a || seat[1] != ped.b) return 0;
        if (!driver) {
            vimp::gamehost::detail::ScriptCells taskCall19(0x355B131B1FAD3E4Eull); // IS_VEHICLE_SEAT_FREE
            taskCall19.push(vehicle.a); taskCall19.push(vehicle.b); taskCall19.push(UINT32_MAX);
            const auto* available = taskCall19.finish();
            if (!available || !(available[0]&0xff)) return 0;
        }
        vimp::gamehost::detail::ScriptCells taskCall20(0x5FF9C3A234B17417ull);
        taskCall20.push(v[0]);
        const auto* loaded = taskCall20.finish();
        if (!loaded || !(loaded[0]&0xff)) return 0;
        alignas(16) int32_t points[4]{};
        vimp::gamehost::detail::ScriptCells taskCall21(0xFE5F8DCBACBCACD3ull); // WAYPOINT_RECORDING_GET_NUM_POINTS
        taskCall21.push(v[0]);
        taskCall21.push(reinterpret_cast<uint64_t>(points));
        const auto* counted = taskCall21.finish();
        if (!counted || !(counted[0]&0xff) || points[0]<=0 || v[2]>=static_cast<uint32_t>(points[0])) return 0;
        vimp::gamehost::detail::ScriptCells taskCall22(d->id);
        if (driver) { taskCall22.push(ped.a); taskCall22.push(ped.b); }
        taskCall22.push(vehicle.a); taskCall22.push(vehicle.b);
        if (driver) {
            for (auto cell : vehicle_waypoint::advanced(v)) taskCall22.push(cell);
        } else {
            for (auto cell : vehicle_waypoint::noDriver(v)) taskCall22.push(cell);
        }
        (void)taskCall22.finish();
        return 0;
    }
    // Entity query only. The raw alias keeps its existing dispatch.
    if (d->id == 0x100615D94FDC6AEDull && !strcmp(d->name, "GetEntityScenarioPointCountUpTo128")) {
        if (lua_gettop(L) != first || !lua_isinteger(L, first) ||
            lua_tointeger(L, first) < INT32_MIN || lua_tointeger(L, first) > INT32_MAX)
            return luaL_error(L, "%s requires one entity handle", d->name);
        const Entity entity = entityOf(lua_tointeger(L, first));
        int count = -1;
        if (entity.valid()) {
            scenario_count::Scratch scratch;
            auto* slot = &scratch;
            vimp::gamehost::detail::ScriptCells taskCall23(d->id);
            taskCall23.push(entity.a);
            taskCall23.push(entity.b);
            taskCall23.push(reinterpret_cast<uint64_t>(&slot));
            const uint64_t* result = taskCall23.finish();
            count = scratch.checked(slot, result);
        }
        lua_pushinteger(L, count);
        return 1;
    }
    // These four TASK handlers append one DWORD per array element to distinct task 221 lists.
    // Neither the numeric alias nor the named form accepts an address or caller-supplied count.
    if (d->id == 0x7615D0A185F4B2ACull || d->id == 0xAE525813EE9C9927ull ||
        d->id == 0x6BE8C71E50E68923ull || d->id == 0xEDAA64445FAD9F75ull) {
        if (lua_gettop(L) != first + 1 || !lua_isinteger(L, first) ||
            lua_tointeger(L, first) < INT32_MIN || lua_tointeger(L, first) > INT32_MAX ||
            !lua_isinteger(L, first + 1))
            return luaL_error(L, "%s requires a ped and one integer tag ID", d->name);
        const auto tag = lua_tointeger(L, first + 1);
        if (tag <= 0 || static_cast<uint64_t>(tag) > 0xffffffffull)
            return luaL_error(L, "%s requires a nonzero 32-bit tag ID", d->name);
        const Entity ped = entityOf(static_cast<int>(lua_tointeger(L, first)));
        if (!ped.valid() || (g_env.pedTakesOrders && !g_env.pedTakesOrders(ped))) return 0;
        vimp::gamehost::detail::ScriptCells taskCall24(0xD225B15A307E896Eull);
        taskCall24.push(ped.a); taskCall24.push(ped.b);
        const uint64_t* isPed = taskCall24.finish();
        if (!isPed || !(isPed[0] & 0xff)) return 0;
        alignas(16) uint32_t record[12]{};
        record[2] = 1; // +0x08 count
        record[4] = sizeof(uint32_t); // +0x10 stride
        record[10] = static_cast<uint32_t>(tag); // +0x28 first element
        vimp::gamehost::detail::ScriptCells taskCall25(d->id);
        taskCall25.push(ped.a); taskCall25.push(ped.b);
        taskCall25.push(reinterpret_cast<uint64_t>(record));
        (void)taskCall25.finish();
        return 0;
    }
    // Register an association between a mapped scenario point and an object.
    // The key is a 32-bit opaque comparison key; no raw addresses accepted.
    if (d->id == 0x36EB3900A8A0EB2Full) {
        if (lua_gettop(L) != first + 3 || !lua_isinteger(L, first) ||
            !lua_isinteger(L, first + 1) || !lua_isinteger(L, first + 2) ||
            lua_tointeger(L, first) < INT32_MIN || lua_tointeger(L, first) > INT32_MAX ||
            lua_tointeger(L, first + 1) < INT32_MIN || lua_tointeger(L, first + 1) > INT32_MAX ||
            lua_type(L, first + 3) != LUA_TBOOLEAN)
            return luaL_error(L, "%s requires scenario point, object, 32-bit key and bool", d->name);
        const Entity point = entityOf(lua_tointeger(L, first));
        const Entity object = entityOf(lua_tointeger(L, first + 1));
        const auto key = lua_tointeger(L, first + 2);
        bool ok = false;
        if (point.valid() && object.valid() && key >= -2147483648LL && key <= 4294967295LL) {
            vimp::gamehost::detail::ScriptCells taskCall26(0x69186B2E7BEB8A53ull);
            taskCall26.push(point.a); taskCall26.push(point.b);
            const uint64_t* exists = taskCall26.finish();
            if (exists && (exists[0] & 0xff)) {
                vimp::gamehost::detail::ScriptCells taskCall27(0x5C8A0210F5D85AB9ull);
                taskCall27.push(object.a); taskCall27.push(object.b);
                const uint64_t* type = taskCall27.finish();
                if (type && (type[0] & 0xff)) {
                    vimp::gamehost::detail::ScriptCells taskCall28(d->id);
                    taskCall28.push(point.a); taskCall28.push(point.b);
                    taskCall28.push(object.a); taskCall28.push(object.b);
                    taskCall28.push(static_cast<uint32_t>(key));
                    taskCall28.push(lua_toboolean(L, first + 3) ? 1 : 0);
                    const uint64_t* result = taskCall28.finish();
                    ok = result && (result[0] & 0xff);
                }
            }
        }
        lua_pushboolean(L, ok);
        return 1;
    }
    // Script area registry key, default type selector and all options disabled.
    if (d->id == 0x654F5B4D56EE660Cull && !strcmp(d->name, "GetScriptAreaScenarioPointCount")) {
        if (lua_gettop(L) != first || !lua_isinteger(L, first) ||
            lua_tointeger(L, first) < INT32_MIN || lua_tointeger(L, first) > INT32_MAX ||
            lua_tointeger(L, first) == 0)
            return luaL_error(L, "%s requires a nonzero script area ID", d->name);
        const auto key = static_cast<uint32_t>(lua_tointeger(L, first));
        const int count = scenario_search::count([&](scenario_search::Scratch** slot) {
            vimp::gamehost::detail::ScriptCells taskCall29(d->id);
            taskCall29.push(key);
            taskCall29.push(reinterpret_cast<uint64_t>(slot));
            for (int j = 0; j < 5; ++j) taskCall29.push(0);
            return taskCall29.finish() != nullptr;
        });
        lua_pushinteger(L, count);
        return 1;
    }
    // Animation-item motion clip lookup: two DWORD output hashes, not external pointers.
    if (d->id == 0x80376182069907CDull) {
        if (lua_gettop(L) != first || !lua_isinteger(L, first))
            return luaL_error(L, "%s requires one animation item hash", d->name);
        const auto key = lua_tointeger(L, first);
        alignas(8) uint32_t dictionary = 0;
        alignas(8) uint32_t clip = 0;
        bool ok = false;
        if (key != 0 && key >= -2147483648LL && key <= 4294967295LL) {
            vimp::gamehost::detail::ScriptCells taskCall30(d->id);
            taskCall30.push(static_cast<uint32_t>(key));
            taskCall30.push(reinterpret_cast<uint64_t>(&dictionary));
            taskCall30.push(reinterpret_cast<uint64_t>(&clip));
            const uint64_t* result = taskCall30.finish();
            ok = result && (result[0] & 0xff);
        }
        lua_pushboolean(L, ok);
        lua_pushinteger(L, ok ? dictionary : 0);
        lua_pushinteger(L, ok ? clip : 0);
        return 3;
    }
    // Count scenario points inside a temporary, axis-aligned box. Never trust a caller volume ID.
    if (d->id == 0xD0C86B82471DEC2Full) {
        if (lua_gettop(L) != first + 5)
            return luaL_error(L, "%s requires center x,y,z and positive scale x,y,z", d->name);
        float v[6]{};
        bool valid = true;
        for (int i=0; i<6; ++i) {
            if (lua_type(L, first+i) != LUA_TNUMBER)
                return luaL_error(L, "%s requires six numeric coordinates and scales", d->name);
            const double x = lua_tonumber(L, first+i);
            if (!std::isfinite(x) || (i<3 ? std::abs(x)>100000.0 : x<0.01 || x>1000.0)) valid = false;
            v[i] = valid ? static_cast<float>(x) : 0.0f;
        }
        int count = -1;
        if (valid) {
            using Scratch = scenario_search::Scratch;
            std::unique_ptr<Scratch> scratch(new (std::nothrow) Scratch);
            if (scratch) {
                vimp::gamehost::detail::ScriptCells taskCall31(0xE5062379AFDFDD05ull); // CreateVolumeByHash: exact volbox shape.
                taskCall31.push(0x9FDE1AC6u);
                taskCall31.push_vec3(v[0],v[1],v[2]);
                taskCall31.push_vec3(0,0,0);
                taskCall31.push_vec3(v[3],v[4],v[5]);
                const uint64_t* result = taskCall31.finish();
                const uint32_t volume = result ? static_cast<uint32_t>(result[0]) : 0xffffffffu;
                if (volume != 0 && volume != 0xffffffffu) {
                    Scratch* slot = scratch.get();
                    vimp::gamehost::detail::ScriptCells taskCall32(d->id);
                    taskCall32.push(volume); taskCall32.push(reinterpret_cast<uint64_t>(&slot));
                    for (int i=0;i<5;++i) taskCall32.push(0); // no type filter, extra checks or sorting
                    const bool invoked = taskCall32.finish() != nullptr;
                    if (invoked) count = scratch->checked(slot);
                    vimp::gamehost::detail::ScriptCells taskCall33(0xA3B9C5ACBC079810ull); // Delete only the just-created volume.
                    taskCall33.push(volume);
                    (void)taskCall33.finish();
                }
            }
        }
        lua_pushinteger(L,count);
        return 1;
    }
    // All six cells following the item key are separate output addresses.
    if (d->id == 0xA811ABDA63DACBFCull) {
        if (lua_gettop(L) != first || !lua_isinteger(L, first))
            return luaL_error(L, "%s requires one animation item hash", d->name);
        const auto key = lua_tointeger(L, first);
        alignas(8) uint32_t dictionary = 0;
        alignas(8) uint32_t clip = 0;
        alignas(8) float phase = 0;
        alignas(8) float value36 = 0;
        alignas(8) float rate = 0;
        alignas(8) uint32_t flags = 0;
        bool ok = false;
        if (key != 0 && key >= -2147483648LL && key <= 4294967295LL) {
            vimp::gamehost::detail::ScriptCells taskCall34(d->id);
            taskCall34.push(static_cast<uint32_t>(key));
            taskCall34.push(reinterpret_cast<uint64_t>(&dictionary));
            taskCall34.push(reinterpret_cast<uint64_t>(&clip));
            taskCall34.push(reinterpret_cast<uint64_t>(&phase));
            taskCall34.push(reinterpret_cast<uint64_t>(&value36));
            taskCall34.push(reinterpret_cast<uint64_t>(&rate));
            taskCall34.push(reinterpret_cast<uint64_t>(&flags));
            const uint64_t* result = taskCall34.finish();
            ok = result && (result[0] & 0xff);
        }
        lua_pushboolean(L, ok);
        lua_pushinteger(L, ok ? dictionary : 0);
        lua_pushinteger(L, ok ? clip : 0);
        lua_pushnumber(L, ok ? phase : 0);
        lua_pushnumber(L, ok ? value36 : 0);
        lua_pushnumber(L, ok ? rate : 0);
        lua_pushinteger(L, ok ? flags : 0);
        return 7;
    }
    // Catalogue animation helper. The original vector alias remains unchanged.
    // The engine returns 1 even when the item is absent or ineligible.
    if (d->id == 0x2EBDAACF261592AAull && !strcmp(d->name, "MarkAnimItemUsed")) {
        if (lua_gettop(L) != first + 4 || !lua_isinteger(L, first) ||
            lua_tointeger(L, first) < INT32_MIN || lua_tointeger(L, first) > INT32_MAX)
            return luaL_error(L, "%s requires an item ID and four unsigned owner words", d->name);
        uint32_t owner[4]{};
        for (int i = 0; i < 4; ++i) {
            const int slot = first + 1 + i;
            if (!lua_isinteger(L, slot) || lua_tointeger(L, slot) < 0 || lua_tointeger(L, slot) > 0xffffffffLL)
                return luaL_error(L, "%s requires four unsigned 32-bit owner words", d->name);
            owner[i] = static_cast<uint32_t>(lua_tointeger(L, slot));
        }
        vimp::gamehost::detail::ScriptCells taskCall35(d->id);
        taskCall35.push(static_cast<uint32_t>(lua_tointeger(L, first)));
        taskCall35.push(owner[0] | (uint64_t{owner[1]} << 32));
        taskCall35.push(owner[2] | (uint64_t{owner[3]} << 32));
        const auto* result = taskCall35.finish();
        lua_pushinteger(L, result ? static_cast<int32_t>(result[0]) : 0);
        return 1;
    }
    // Basic animation-item selection: no external list, material, or opaque filters.
    if (d->id == 0x3CF3A8C6822394F8ull) {
        if (lua_gettop(L) != first + 3 || !lua_isinteger(L,first))
            return luaL_error(L,"%s requires set hash and three finite context components",d->name);
        const auto hash=lua_tointeger(L,first);
        bool valid=hash!=0 && hash>=-2147483648LL && hash<=4294967295LL;
        float context[3]{};
        for (int i=0;i<3;++i) {
            if (lua_type(L,first+1+i)!=LUA_TNUMBER)
                return luaL_error(L,"%s requires numeric context components",d->name);
            const double x=lua_tonumber(L,first+1+i);
            if (!std::isfinite(x)||std::abs(x)>100000.0) valid=false;
            context[i]=valid?static_cast<float>(x):0.0f;
        }
        uint32_t item=0;
        if (valid) {
            // 5B552D0 reads capacity +C and 5B552F9 reads count +8.
            // Empty list skips all references; 17DC264 skips material on UINT64_MAX.
            alignas(16) uint8_t emptyList[48]{};
            vimp::gamehost::detail::ScriptCells taskCall36(d->id);
            taskCall36.push(static_cast<uint32_t>(hash));
            taskCall36.push_vec3(context[0],context[1],context[2]); // exact 16B context, fourth word zero
            for (int i=3;i<=7;++i) taskCall36.push(0);
            taskCall36.push(~uint64_t{0}); // no material override
            for (int i=9;i<=16;++i) taskCall36.push(0);
            taskCall36.push(reinterpret_cast<uint64_t>(emptyList));
            for (int i=18;i<=20;++i) taskCall36.push(0);
            const uint64_t* result=taskCall36.finish();
            if (result) item=static_cast<uint32_t>(result[0]);
        }
        lua_pushinteger(L,item);
        return 1;
    }
    // Recorded route sampling writes two aligned 16-byte vectors. The fourth
    // native argument is an auxiliary output vector, not a scalar/foreign address.
    if (d->id == 0x996762451A138FFAull) {
        if (lua_gettop(L) != first + 1 || !lua_isinteger(L, first) ||
            lua_type(L, first + 1) != LUA_TNUMBER)
            return luaL_error(L, "%s requires recording hash and distance", d->name);
        const auto hash = lua_tointeger(L, first);
        const double requested = lua_tonumber(L, first + 1);
        alignas(16) float position[4]{};
        alignas(16) float auxiliary[4]{};
        bool ok = false;
        if (hash > 0 && static_cast<uint64_t>(hash) <= 0xffffffffull &&
            requested >= 0.0 && requested <= 3.4028234663852886e38) {
            const auto distance = static_cast<float>(requested);
            vimp::gamehost::detail::ScriptCells taskCall37(d->id);
            taskCall37.push(static_cast<uint32_t>(hash)); taskCall37.push_float(distance);
            taskCall37.push(reinterpret_cast<uint64_t>(position));
            taskCall37.push(reinterpret_cast<uint64_t>(auxiliary));
            const uint64_t* result = taskCall37.finish();
            ok = result && (result[0] & 0xff);
        }
        lua_pushboolean(L, ok);
        for (int i=0;i<3;++i) lua_pushnumber(L, ok ? position[i] : 0.0f);
        for (int i=0;i<3;++i) lua_pushnumber(L, ok ? auxiliary[i] : 0.0f);
        return 7;
    }
    // Scenario deletion consumes a pointer to a 16-byte scenario reference.
    // Route named, managed and InvokeNative calls through the same owned copy.
    if (d->id == 0xB0A5FD7C7E6B7201ull) {
        if (lua_gettop(L) != first || !lua_isinteger(L, first) ||
            lua_tointeger(L, first) < INT32_MIN || lua_tointeger(L, first) > INT32_MAX)
            return luaL_error(L, "%s requires a scenario point handle", d->name);
        alignas(16) Entity ref = entityOf(lua_tointeger(L, first));
        static_assert(sizeof(Entity) == 16);
        if (!ref.valid()) return 0;
        vimp::gamehost::detail::ScriptCells taskCall38(0x69186B2E7BEB8A53ull); // DoesScenarioPointExist: same engine validity check.
        taskCall38.push(ref.a); taskCall38.push(ref.b);
        const uint64_t* exists = taskCall38.finish();
        if (!exists || !(exists[0] & 0xff)) return 0;
        vimp::gamehost::detail::ScriptCells taskCall39(d->id);
        taskCall39.push(reinterpret_cast<uint64_t>(&ref));
        (void)taskCall39.finish();
        return 0;
    }
    // TASK_GO_STRAIGHT_TO_COORD takes a packed 80-byte record, not ten separate scalars.
    if (d->id == 0xB0E190742894A84Bull && first == 1 &&
        !strcmp(d->name, "TaskGoDirectToCoord")) {
        if (lua_gettop(L) != 8 || !lua_isinteger(L, 1) || !lua_isinteger(L, 6) ||
            lua_type(L, 7) != LUA_TBOOLEAN)
            return luaL_error(L, "expected ped, x, y, z, blend, timeoutMs, option18, scalar1C");
        const auto handle = lua_tointeger(L, 1), timeout = lua_tointeger(L, 6);
        if (handle <= 0 || handle > INT32_MAX || timeout < -1 || timeout == 0 || timeout > INT32_MAX)
            return luaL_error(L, "invalid ped or timeout");
        auto numberIn = [&](int slot, double limit) {
            const double value = lua_tonumber(L, slot);
            return lua_type(L, slot) == LUA_TNUMBER && std::isfinite(value) && std::abs(value) <= limit;
        };
        if (!numberIn(2, 1e6) || !numberIn(3, 1e6) || !numberIn(4, 1e6) ||
            !numberIn(5, 3) || static_cast<float>(lua_tonumber(L, 5)) <= 0 || !numberIn(8, 100) || lua_tonumber(L, 8) < 0)
            return luaL_error(L, "invalid coordinate, movement blend or scalar");
        uint64_t record[10] = {};
        auto putFloat = [&](unsigned offset, int slot) {
            const float value = static_cast<float>(lua_tonumber(L, slot));
            memcpy(reinterpret_cast<char*>(record) + offset, &value, sizeof(value));
        };
        putFloat(0, 2);
        putFloat(4, 3);
        putFloat(8, 4);
        putFloat(0x10, 5);
        const auto ms = static_cast<int32_t>(timeout);
        memcpy(reinterpret_cast<char*>(record) + 0x14, &ms, sizeof(ms));
        record[3] = lua_toboolean(L, 7) ? 1 : 0;
        putFloat(0x1c, 8);
        const float heading = 40000.0f; // 11F2B40 sentinel, no entity or direction vector.
        memcpy(&record[4], &heading, sizeof(heading));
        const Entity ped = entityOf(static_cast<int>(handle));
        if (!ped.valid() || !g_env.pedTakesOrders) return 0;
        vimp::gamehost::detail::ScriptCells check(0xD225B15A307E896Eull);
        check.push(ped.a);
        check.push(ped.b);
        const auto* ok = check.finish();
        if (!ok || !(ok[0] & 0xff) || !g_env.pedTakesOrders(ped)) return 0;
        vimp::gamehost::detail::ScriptCells direct(d->id);
        direct.push(ped.a);
        direct.push(ped.b);
        for (auto cell : record) direct.push(cell);
        (void)direct.finish();
        return 0;
    }

    // Named lead-and-converse creation: exact 26 cells, recorded waypoint
    // route only, both ped handles, five engine-default distance settings.
    if (d->id == 0xCC398F7355E68EE2ull) {
        if (lua_gettop(L) != first + 3 || !lua_isinteger(L, first) ||
            !lua_isinteger(L, first + 1) || !lua_isinteger(L, first + 2) ||
            lua_tointeger(L, first) < INT32_MIN || lua_tointeger(L, first) > INT32_MAX ||
            lua_tointeger(L, first + 1) < INT32_MIN || lua_tointeger(L, first + 1) > INT32_MAX ||
            lua_type(L, first + 3) != LUA_TBOOLEAN)
            return luaL_error(L, "%s requires ped, other ped, recording hash, bool", d->name);
        const Entity ped = entityOf(lua_tointeger(L, first));
        const Entity other = entityOf(lua_tointeger(L, first + 1));
        const auto hash = lua_tointeger(L, first + 2);
        if (!ped.valid() || !other.valid() || (ped.a==other.a && ped.b==other.b) ||
            hash <= 0 || static_cast<uint64_t>(hash) > 0xffffffffull ||
            (g_env.pedTakesOrders && !g_env.pedTakesOrders(ped))) return 0;
        for (const auto& target : {ped, other}) {
            vimp::gamehost::detail::ScriptCells taskCall40(0xD225B15A307E896Eull);
            taskCall40.push(target.a); taskCall40.push(target.b);
            const uint64_t* isPed = taskCall40.finish();
            if (!isPed || !(isPed[0] & 0xff)) return 0;
        }
        vimp::gamehost::detail::ScriptCells taskCall41(0x5FF9C3A234B17417ull);
        taskCall41.push(static_cast<uint32_t>(hash));
        const uint64_t* loaded = taskCall41.finish();
        if (!loaded || !(loaded[0] & 0xff)) return 0;
        vimp::gamehost::detail::ScriptCells taskCall42(d->id);
        for (const auto cell : task_lead_update::startFrame(ped.a,ped.b,other.a,other.b,
                static_cast<uint32_t>(hash),lua_toboolean(L, first + 3))) taskCall42.push(cell);
        (void)taskCall42.finish();
        return 0;
    }
    // Existing lead-and-converse task, loaded waypoint mode 2 only.
    // Both spellings use the safe 19-cell frame rather than arbitrary raw words.
    if (d->id == 0xC554E190C71CC675ull) {
        if (lua_gettop(L) != first + 2 || !lua_isinteger(L, first) ||
            lua_tointeger(L, first) < INT32_MIN || lua_tointeger(L, first) > INT32_MAX ||
            !lua_isinteger(L, first + 1) || lua_type(L, first + 2) != LUA_TBOOLEAN)
            return luaL_error(L, "%s requires ped, recording hash, bool", d->name);
        const Entity ped = entityOf(lua_tointeger(L, first));
        const auto hash = lua_tointeger(L, first + 1);
        if (!ped.valid() || hash <= 0 || static_cast<uint64_t>(hash) > 0xffffffffull ||
            (g_env.pedTakesOrders && !g_env.pedTakesOrders(ped))) return 0;
        vimp::gamehost::detail::ScriptCells taskCall43(0xD225B15A307E896Eull);
        taskCall43.push(ped.a); taskCall43.push(ped.b);
        const uint64_t* isPed = taskCall43.finish();
        if (!isPed || !(isPed[0] & 0xff)) return 0;
        vimp::gamehost::detail::ScriptCells taskCall44(0x5FF9C3A234B17417ull);
        taskCall44.push(static_cast<uint32_t>(hash));
        const uint64_t* loaded = taskCall44.finish();
        if (!loaded || !(loaded[0] & 0xff)) return 0;
        vimp::gamehost::detail::ScriptCells taskCall45(d->id);
        for (const auto cell : task_lead_update::frame(ped.a,ped.b,static_cast<uint32_t>(hash),
                lua_toboolean(L, first + 2))) taskCall45.push(cell);
        (void)taskCall45.finish();
        return 0;
    }
    // GET_NAVMESH_ROUTE_DISTANCE_REMAINING: exact handler writes a float and
    // 32-bit 0/1 flag, returning status 0, 2 or 3. Preserve the legacy
    // three-argument pointer-marker form; offer a safe one-handle overload.
    if (d->id == 0x238B29D2390A3F43ull && lua_gettop(L) == first) {
        if (!lua_isinteger(L, first) || lua_tointeger(L, first) < INT32_MIN || lua_tointeger(L, first) > INT32_MAX)
            return luaL_error(L, "%s requires a ped handle", d->name);
        const Entity ped = entityOf(lua_tointeger(L, first));
        float distance = 0.0f;
        uint32_t ready = 0;
        uint32_t status = 0;
        if (ped.valid()) {
            vimp::gamehost::detail::ScriptCells taskCall46(d->id);
            taskCall46.push(ped.a);
            taskCall46.push(ped.b);
            taskCall46.push(reinterpret_cast<uint64_t>(&distance));
            taskCall46.push(reinterpret_cast<uint64_t>(&ready));
            const uint64_t* result = taskCall46.finish();
            if (result) status = static_cast<uint32_t>(result[0]);
        }
        lua_pushinteger(L, status);
        lua_pushnumber(L, distance);
        lua_pushboolean(L, ready != 0);
        return 3;
    }
    if (d->id == 0x19D25903B1E4B747ull && !strcmp(d->name, "HasScenarioPointExtension11Data")) {
        const Entity point = entityOf(lua_tointeger(L, first));
        if (!point.valid()) { lua_pushboolean(L, false); return 1; }
        alignas(16) uint8_t ignored[16]{};
        vimp::gamehost::detail::ScriptCells taskCall47(d->id);
        taskCall47.push(point.a);
        taskCall47.push(point.b);
        taskCall47.push(reinterpret_cast<uint64_t>(ignored));
        const uint64_t* result = taskCall47.finish();
        lua_pushboolean(L, result && (result[0] & 0xff) != 0);
        return 1;
    }
    if (d->id == 0xBD8101C828AA9FE6ull && !strcmp(d->name, "HasLocalPlayerItemInteractionTarget")) {
        if (!lua_isinteger(L, first) || lua_tointeger(L, first) < INT32_MIN ||
            lua_tointeger(L, first) > INT32_MAX)
            return luaL_argerror(L, first, "expected player index");
        // Only return success. Do not expose the target record to the caller.
        alignas(16) uint8_t ignored[4096]{};
        vimp::gamehost::detail::ScriptCells taskCall48(d->id);
        taskCall48.push(static_cast<uint32_t>(lua_tointeger(L, first)));
        taskCall48.push(reinterpret_cast<uint64_t>(ignored));
        const uint64_t* result = taskCall48.finish();
        lua_pushboolean(L, result && (result[0] & 0xff) != 0);
        return 1;
    }
    // This native writes 64 aligned bytes, more than the generic 32-byte pointer slot.
    // Preserve its raw id/signature, but always own the output buffer. Do not accept a
    // caller address or expose raw references or unused bytes to script resources.
    if (d->id == 0x5680856F01EE7C7Full) {
        item_target_output::Output out;
        const Entity ped = entityOf(lua_tointeger(L, first));
        vimp::gamehost::detail::ScriptCells taskCall49(d->id);
        taskCall49.push(ped.a);
        taskCall49.push(ped.b);
        taskCall49.push(reinterpret_cast<uint64_t>(out.data()));
        const uint64_t* result = taskCall49.finish();
        item_target_output::Fields data;
        const bool success = out.decode(result && (result[0] & 0xFF) != 0, data);
        Entity target{};
        target.a = data.entityA;
        target.b = data.entityB;
        lua_pushboolean(L, success);
        lua_pushinteger(L, success ? handleOf(target) : 0);
        lua_pushinteger(L, data.word16);
        lua_pushinteger(L, data.word20);
        for (float c : data.vector32) lua_pushnumber(L, c);
        for (float c : data.vector48) lua_pushnumber(L, c);
        return 10;
    }

    // TASK_DROP_ENTITY consumes a structured pointer, not a scalar or a generic 32-byte slot.
    // Expose only the verified single-carried-entity form; do not accept external addresses.
    if (d->id == 0x3DDECB7038C26DBEull) {
        if (!lua_isinteger(L, first) || !lua_isinteger(L, first + 1) || lua_gettop(L) != first + 1)
            return luaL_error(L, "%s requires ped and carried entity handles", d->name);
        const Entity ped = entityOf(lua_tointeger(L, first));
        const Entity target = entityOf(lua_tointeger(L, first + 1));
        if (!ped.valid() || !target.valid()) return 0;
        if (g_env.pedTakesOrders && !g_env.pedTakesOrders(ped)) return 0;
        // Verify it really is the ped's first carried object before constructing the record.
        vimp::gamehost::detail::ScriptCells taskCall50(0xB0D3D66927F932D5ull);
        taskCall50.push(ped.a);
        taskCall50.push(ped.b);
        const uint64_t* carried = taskCall50.finish();
        if (!carried || !drop_carried_input::matches(target.a, target.b, carried[0], carried[1])) return 0;
        drop_carried_input::Record record(target.a, target.b);
        vimp::gamehost::detail::ScriptCells taskCall51(d->id);
        taskCall51.push(ped.a);
        taskCall51.push(ped.b);
        taskCall51.push(reinterpret_cast<uint64_t>(record.data()));
        (void)taskCall51.finish();
        return 0;
    }

    // Both coordinate adapters own the full record. Never forward script pointers.
    if (d->id == 0x7446FD70077FF260ull || d->id == 0xCEEFB77101293046ull) {
        const bool explicitSelector = d->id == 0xCEEFB77101293046ull;
        const int xyz = first + (explicitSelector ? 2 : 1);
        if (!lua_isinteger(L, first) || lua_gettop(L) != xyz + 2 ||
            (explicitSelector && !lua_isinteger(L, first + 1)) ||
            lua_type(L, xyz) != LUA_TNUMBER || lua_type(L, xyz + 1) != LUA_TNUMBER ||
            lua_type(L, xyz + 2) != LUA_TNUMBER)
            return luaL_error(L, "%s requires %s", d->name,
                              explicitSelector ? "ped, selector, x, y, z" : "ped, x, y, z");
        const auto selector = explicitSelector ? lua_tointeger(L, first + 1) : 0;
        const Entity ped = entityOf(lua_tointeger(L, first));
        const double x = lua_tonumber(L, xyz);
        const double y = lua_tonumber(L, xyz + 1);
        const double z = lua_tonumber(L, xyz + 2);
        if ((explicitSelector && !task_interaction_coord_input::validSelector(selector)) ||
            !ped.valid() || !task_interaction_coord_input::finite(x, y, z) ||
            (g_env.pedTakesOrders && !g_env.pedTakesOrders(ped))) {
            lua_pushboolean(L, false);
            return 1;
        }
        using task_interaction_coord_input::Record;
        const auto fx = static_cast<float>(x), fy = static_cast<float>(y), fz = static_cast<float>(z);
        Record record = explicitSelector ? Record(static_cast<uint32_t>(selector), fx, fy, fz)
                                         : Record(fx, fy, fz);
        vimp::gamehost::detail::ScriptCells taskCall52(d->id);
        taskCall52.push(ped.a);
        taskCall52.push(ped.b);
        taskCall52.push(reinterpret_cast<uint64_t>(record.data()));
        const uint64_t* result = taskCall52.finish();
        lua_pushboolean(L, result && (result[0] & 0xff) != 0);
        return 1;
    }

    // TASK_INVESTIGATE reads the flags at +0x28, skipping the cell at +0x20.
    if (d->id == 0xF2D80404A37AEBABull && first == 1 &&
        !strcmp(d->name, "TaskCoordinateInvestigation")) {
        if (lua_gettop(L) != 5 || !lua_isinteger(L, 1) || !lua_isinteger(L, 5) ||
            lua_type(L, 2) != LUA_TNUMBER || lua_type(L, 3) != LUA_TNUMBER ||
            lua_type(L, 4) != LUA_TNUMBER)
            return luaL_error(L, "expected ped, x, y, z, flags");
        const auto handle = lua_tointeger(L, 1), flags = lua_tointeger(L, 5);
        const double x = lua_tonumber(L, 2), y = lua_tonumber(L, 3), z = lua_tonumber(L, 4);
        if (handle <= 0 || handle > INT32_MAX || flags < 0 || flags > 0x7fff ||
            !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) ||
            std::abs(x) > 1e6 || std::abs(y) > 1e6 || std::abs(z) > 1e6)
            return luaL_error(L, "invalid ped, coordinate or 15-bit investigation flags");
        const Entity ped = entityOf(static_cast<int>(handle));
        if (!ped.valid() || !g_env.pedTakesOrders) return 0;
        vimp::gamehost::detail::ScriptCells check(0xD225B15A307E896Eull);
        check.push(ped.a);
        check.push(ped.b);
        const auto* ok = check.finish();
        if (!ok || !(ok[0] & 0xff) || !g_env.pedTakesOrders(ped)) return 0;
        vimp::gamehost::detail::ScriptCells investigate(d->id);
        investigate.push(ped.a);
        investigate.push(ped.b);
        investigate.push_vec3(static_cast<float>(x), static_cast<float>(y), static_cast<float>(z));
        investigate.push(0);
        investigate.push(static_cast<uint32_t>(flags));
        (void)investigate.finish();
        return 0;
    }

    // The advanced investigate call needs an 80-byte record; expose its coordinate-only branch.
    if (d->id == 0x1787362C8E3DD9D5ull) {
        if (!lua_isinteger(L, first) || lua_gettop(L) != first + 3 ||
                lua_type(L, first + 1) != LUA_TNUMBER ||
                lua_type(L, first + 2) != LUA_TNUMBER ||
                lua_type(L, first + 3) != LUA_TNUMBER)
            return luaL_error(L, "%s requires ped, x, y, z", d->name);
        const Entity ped = entityOf(lua_tointeger(L, first));
        const double x = lua_tonumber(L, first + 1);
        const double y = lua_tonumber(L, first + 2);
        const double z = lua_tonumber(L, first + 3);
        if (!ped.valid() || !task_investigate_coord_input::valid(x, y, z) ||
            (g_env.pedTakesOrders && !g_env.pedTakesOrders(ped))) return 0;
        task_investigate_coord_input::Record record(static_cast<float>(x), static_cast<float>(y), static_cast<float>(z));
        vimp::gamehost::detail::ScriptCells taskCall53(d->id);
        taskCall53.push(ped.a);
        taskCall53.push(ped.b);
        taskCall53.push(reinterpret_cast<uint64_t>(record.data()));
        (void)taskCall53.finish();
        return 0;
    }

    // Named two-handle convenience form. Leave the original raw nine-cell ABI untouched.
    if (d->id == 0x8F32D78F7BC2CA1Dull &&
        !strcmp(d->name, "TaskRappelDownWallWithRope")) {
        if (lua_gettop(L) != first + 1 || !lua_isinteger(L, first) || !lua_isinteger(L, first + 1))
            return luaL_error(L, "%s requires ped and rope handles", d->name);
        const Entity ped = entityOf(lua_tointeger(L, first));
        const Entity rope = entityOf(lua_tointeger(L, first + 1));
        if (!ped.valid() || !rope.valid() ||
            (g_env.pedTakesOrders && !g_env.pedTakesOrders(ped))) return 0;
        // The engine itself checks that the supplied reference resolves to type 14.
        vimp::gamehost::detail::ScriptCells taskCall54(d->id);
        for (const auto cell : rappel_rope_cells::make(ped.a,ped.b,rope.a,rope.b)) taskCall54.push(cell);
        (void)taskCall54.finish();
        return 0;
    }

    // Same verified 96-byte mode-2 target descriptor; vehicle-entry selects interaction 9 or 11.
    if (d->id == 0xF0472BBAAAD07D6Dull) {
        if (!lua_isinteger(L, first) || !lua_isinteger(L, first + 1) ||
            !lua_isinteger(L, first + 2) || lua_gettop(L) != first + 3 ||
            lua_type(L, first + 3) != LUA_TBOOLEAN)
            return luaL_error(L, "%s requires ped, vehicle, mode 1 or 2, bool", d->name);
        const auto mode = lua_tointeger(L, first + 2);
        const Entity ped = entityOf(lua_tointeger(L, first));
        const Entity vehicle = entityOf(lua_tointeger(L, first + 1));
        if (!task_vehicle_boot_input::entryModeValid(mode) || !ped.valid() || !vehicle.valid() ||
            (g_env.pedTakesOrders && !g_env.pedTakesOrders(ped))) {
            lua_pushboolean(L, false);
            return 1;
        }
        task_vehicle_boot_input::Record record(vehicle.a, vehicle.b);
        vimp::gamehost::detail::ScriptCells taskCall55(d->id);
        taskCall55.push(ped.a);
        taskCall55.push(ped.b);
        taskCall55.push(reinterpret_cast<uint64_t>(record.data()));
        taskCall55.push(static_cast<uint32_t>(mode));
        taskCall55.push(lua_toboolean(L, first + 3) ? 1 : 0);
        const uint64_t* result = taskCall55.finish();
        lua_pushboolean(L, result && (result[0] & 0xff) != 0);
        return 1;
    }

    // Storage, kind 3, explicit selector. No item, auxiliary flags or caller pointer.
    if (d->id == 0x485347F7F7732E64ull) {
        if (lua_gettop(L) != first + 2 || !lua_isinteger(L, first) ||
            !lua_isinteger(L, first + 1) || !lua_isinteger(L, first + 2))
            return luaL_error(L, "%s requires ped and vehicle handles and a selector", d->name);
        const Entity ped = entityOf(lua_tointeger(L, first));
        const Entity vehicle = entityOf(lua_tointeger(L, first + 1));
        const auto selector = lua_tointeger(L, first + 2);
        if (!ped.valid() || !vehicle.valid() || !task_interaction_coord_input::validSelector(selector) ||
            (g_env.pedTakesOrders && !g_env.pedTakesOrders(ped))) {
            lua_pushboolean(L, false);
            return 1;
        }
        task_vehicle_boot_input::Record record(vehicle.a, vehicle.b);
        const uint32_t kind = 3, selected = static_cast<uint32_t>(selector);
        std::memcpy(record.bytes.data() + 4, &kind, sizeof(kind));
        std::memcpy(record.bytes.data() + 12, &selected, sizeof(selected));
        vimp::gamehost::detail::ScriptCells taskCall56(d->id);
        taskCall56.push(ped.a);
        taskCall56.push(ped.b);
        taskCall56.push(reinterpret_cast<uint64_t>(record.data()));
        const uint64_t* result = taskCall56.finish();
        lua_pushboolean(L, result && (result[0] & 0xff) != 0);
        return 1;
    }

    // Own the script speed pointer for both hash and named dispatch. Only mode 1/gait 1.
    if (d->id == 0x4ADD532BD741B248ull || d->id == 0x8852786E0E699005ull) {
        const bool wander = d->id == 0x4ADD532BD741B248ull;
        if (lua_gettop(L) != first + (wander ? 3 : 1) || !lua_isinteger(L,first) ||
            lua_tointeger(L,first) < INT32_MIN || lua_tointeger(L,first) > INT32_MAX ||
            lua_type(L,first+1) != LUA_TNUMBER ||
            (wander && (lua_type(L,first+2) != LUA_TNUMBER || !lua_isinteger(L,first+3))))
            return luaL_error(L,"%s expects a ped, speed magnitude and (for wander) scalar and flags",d->name);
        task_speed_input::Record speed{};
        uint32_t optionBits{};
        const auto flags = wander ? lua_tointeger(L,first+3) : 0;
        if (!task_speed_input::prepare(speed,lua_tonumber(L,first+1),
                wander ? lua_tonumber(L,first+2) : 0,flags,optionBits))
            return luaL_error(L,"%s requires speed in [0,1], finite float scalar and flags 0..15",d->name);
        const Entity ped = entityOf(static_cast<int>(lua_tointeger(L,first)));
        if (!ped.valid() || (g_env.pedTakesOrders && !g_env.pedTakesOrders(ped))) return 0;
        vimp::gamehost::detail::ScriptCells taskCall57(d->id);
        taskCall57.push(ped.a);
        taskCall57.push(ped.b);
        taskCall57.push(reinterpret_cast<uint64_t>(&speed));
        if (wander) { taskCall57.push(optionBits); taskCall57.push(static_cast<uint32_t>(flags)); }
        (void)taskCall57.finish();
        return 0;
    }
    // The game removes an item BEFORE task dispatch. False does not imply rollback.
    if (d->id == 0x26DCE7A7FFB4EFE4ull) {
        if (lua_gettop(L) != first + 7)
            return luaL_error(L, "%s requires ped, vehicle, selector, inventory ID and four item GUID words", d->name);
        for (int i = 0; i != 8; ++i)
            if (!lua_isinteger(L, first + i))
                return luaL_error(L, "%s requires integer arguments", d->name);
        for (int i=0; i<2; ++i) {
            const auto handle=lua_tointeger(L, first+i);
            if (handle < INT32_MIN || handle > INT32_MAX) return luaL_error(L, "%s handle outside int32", d->name);
        }
        const Entity ped = entityOf(lua_tointeger(L, first));
        const Entity vehicle = entityOf(lua_tointeger(L, first + 1));
        const auto selector = lua_tointeger(L, first + 2);
        const auto inventory = lua_tointeger(L, first + 3);
        alignas(16) uint32_t item[4]{};
        alignas(16) uint32_t absent[4]{};
        for (int i = 0; i != 4; ++i) {
            const auto word = lua_tointeger(L, first + 4 + i);
            if (word < 0 || word > UINT32_MAX)
                return luaL_error(L, "%s requires unsigned 32-bit GUID words", d->name);
            item[i] = static_cast<uint32_t>(word);
        }
        const auto query = [](uint64_t id, Entity entity) -> uint32_t {
            vimp::gamehost::detail::ScriptCells taskCall58(id);
            taskCall58.push(entity.a);
            taskCall58.push(entity.b);
            const uint64_t* result = taskCall58.finish();
            return result ? static_cast<uint32_t>(*result) : 0;
        };
        if (!ped.valid() || !vehicle.valid() || !task_interaction_coord_input::validSelector(selector) ||
            inventory <= 0 || inventory > INT32_MAX || !(item[0] | item[1]) || !(item[2] | item[3]) ||
            (g_env.pedTakesOrders && !g_env.pedTakesOrders(ped)) ||
            !(query(0xD225B15A307E896Eull, ped) & 0xff) ||
            !(query(0xA03313B33C26950Bull, vehicle) & 0xff) ||
            query(0x5C09919CEC2DCB5Dull, ped) != static_cast<uint32_t>(inventory)) {
            lua_pushboolean(L, false);
            return 1;
        }
        task_vehicle_boot_input::Record record(vehicle.a, vehicle.b);
        const uint32_t kind = 2, selected = static_cast<uint32_t>(selector);
        std::memcpy(record.bytes.data() + 4, &kind, sizeof(kind));
        std::memcpy(record.bytes.data() + 12, &selected, sizeof(selected));
        vimp::gamehost::detail::ScriptCells taskCall59(d->id);
        taskCall59.push(ped.a);
        taskCall59.push(ped.b);
        taskCall59.push(reinterpret_cast<uint64_t>(record.data()));
        taskCall59.push(static_cast<uint32_t>(inventory));
        taskCall59.push(reinterpret_cast<uint64_t>(item));
        taskCall59.push(reinterpret_cast<uint64_t>(absent));
        const uint64_t* result = taskCall59.finish();
        lua_pushboolean(L, result && (result[0] & 0xff) != 0);
        return 1;
    }
    // Door interaction: verified boot-index subset with a mode-2 vehicle target descriptor.
    if (d->id == 0x36B0DA5231CFE40Bull) {
        const bool namedBoot = !strcmp(d->name, "TaskVehicleBootInteraction") &&
                               lua_gettop(L) == first + 2;
        const int option = first + (namedBoot ? 2 : 3);
        if (!lua_isinteger(L, first) || !lua_isinteger(L, first + 1) ||
            lua_gettop(L) != option || lua_type(L, option) != LUA_TBOOLEAN ||
            (!namedBoot && (!lua_isinteger(L, first + 2) || lua_tointeger(L, first + 2) != 5)))
            return luaL_error(L, "%s requires ped and vehicle handles, boot index 5 (legacy form), and bool", d->name);
        const Entity ped = entityOf(lua_tointeger(L, first));
        const Entity vehicle = entityOf(lua_tointeger(L, first + 1));
        if (!ped.valid() || !vehicle.valid() || (g_env.pedTakesOrders && !g_env.pedTakesOrders(ped))) {
            lua_pushboolean(L, false);
            return 1;
        }
        task_vehicle_boot_input::Record record(vehicle.a, vehicle.b);
        vimp::gamehost::detail::ScriptCells taskCall60(d->id);
        taskCall60.push(ped.a);
        taskCall60.push(ped.b);
        taskCall60.push(reinterpret_cast<uint64_t>(record.data()));
        taskCall60.push(5);
        taskCall60.push(lua_toboolean(L, option) ? 1 : 0);
        const uint64_t* result = taskCall60.finish();
        lua_pushboolean(L, result && (result[0] & 0xff) != 0);
        return 1;
    }

    if (g_env.pedTakesOrders && givesOrder(d) && !g_env.pedTakesOrders(entityOf(lua_tointeger(L, first)))) return 0;
    if (d->id == kSetEntityHealth && g_env.takesHealth && !g_env.takesHealth(entityOf(lua_tointeger(L, first)))) return 0;
    if (setsWorld(d->name)) g_worldTouchedAt.store(GetTickCount64(), std::memory_order_relaxed);
    if ((d->id == kScenarioInPlaceHash || d->id == kScenarioAtPosition) && lua_isinteger(L, first)) {
        g_scenarioAsk.ped = entityOf(lua_tointeger(L, first));
        g_scenarioAsk.hash = static_cast<uint32_t>(argHash(L, first + 1));
        ++g_scenarioAsk.seq;
    }
    if (g_env.seated && (d->id == kIntoVehicle || d->id == kWarpIntoVehicle))
        g_env.seated(entityOf(lua_tointeger(L, first)), entityOf(lua_tointeger(L, first + 1)),
                     static_cast<int>(lua_tointeger(L, first + 2)));
    // Nothing here raises a Lua error before the results: it would jump over `strs`.
    struct Slot {
        alignas(16) uint8_t bytes[32];
        char type;
    };
    Slot slots[8];
    int nslots = 0;
    std::vector<std::unique_ptr<char[]>> strs;  // strings the arena had no room for
    auto number = [&](uint32_t v) -> uint64_t {
        if (!script_guard::numberNamesMemory(v, committedAt)) return v;
        refusedNumber(d, v);
        return 0;
    };
    vimp::gamehost::detail::ScriptCells call(d->id);
    // What a script attaches to what, for the other players (propsync.h): the arguments as the game gets them.
    Env::Attach att;
    const bool attaches = g_env.attached && d->id == kAttachEntity;
    int attInts = 0, attBools = 0, attVecs = 0, attEntities = 0;
    auto pushPlace = [&](float x, float y, float z) {
        if (attaches && attVecs < 2) {
            float* to = attVecs++ ? att.rot : att.off;
            to[0] = x, to[1] = y, to[2] = z;
        }
        call.push_vec3(x, y, z);
    };
    const uint32_t pointers = pointerParams(d->id);
    bool spareClean = false;
    // As in FiveM: the ped, then a bool or nothing. VI's int in between is 0, as our own reads give it.
    const bool fivemWeapon = d->id == kCurrentWeapon && lua_type(L, first + 1) <= LUA_TBOOLEAN && lua_gettop(L) <= first + 1;
    int i = first;
    if (fivemWeapon) {
        const Entity e = entityOf(lua_tointeger(L, i++));
        call.push(e.a);
        call.push(e.b);
        Slot& sl = slots[nslots++];
        memset(sl.bytes, 0, sizeof sl.bytes);
        sl.type = 'i';
        call.push(reinterpret_cast<uint64_t>(sl.bytes));
        call.push(0);
        call.push(lua_toboolean(L, i++) ? 1 : 0);
    }
    for (const char* a = fivemWeapon ? "" : d->args; *a; ++a) {
        switch (*a) {
        case 'i': {
            const auto v = argInt(L, i++);
            if (attaches) (attInts++ ? att.order : att.bone) = static_cast<int>(v);
            call.push(v);
            break;
        }
        case 'h': call.push(argHash(L, i++)); break;
        case 'k': {
            static_assert(sizeof(lua_Integer) == sizeof(uint64_t), "64-bit Lua required");
            call.push(static_cast<uint64_t>(lua_tointeger(L, i++)));
            break;
        }
        case 'f': call.push_float(static_cast<float>(lua_tonumber(L, i++))); break;
        case 'b': {
            const bool on = lua_toboolean(L, i++) != 0;
            if (attaches && on) att.bits |= static_cast<uint8_t>(1 << attBools);
            ++attBools;
            call.push(on ? 1 : 0);
            break;
        }
        case 'e': {
            Entity e = entityOf(lua_tointeger(L, i++));
            if (attaches) (attEntities++ ? att.to : att.what) = e;
            call.push(e.a);
            call.push(e.b);
            break;
        }
        case 'v': {
            // A vector3, or three numbers (how FiveM's GTA V natives took coordinates).
            float nv[4];
            if (nativeVec(L, i, nv) >= 3) {
                ++i;
                pushPlace(nv[0], nv[1], nv[2]);
            } else if (lua_type(L, i) == LUA_TTABLE) {
                float c[3];
                for (int k = 0; k < 3; ++k) {
                    lua_rawgeti(L, i, k + 1);
                    c[k] = static_cast<float>(lua_tonumber(L, -1));
                    lua_pop(L, 1);
                }
                ++i;
                pushPlace(c[0], c[1], c[2]);
            } else {
                pushPlace(static_cast<float>(lua_tonumber(L, i)), static_cast<float>(lua_tonumber(L, i + 1)),
                          static_cast<float>(lua_tonumber(L, i + 2)));
                i += 3;
            }
            break;
        }
        default: {  // 'a': see above
            // Fixed single-output TASK queries. Never forward script addresses.
            if (d->id == 0xC0DFB7B3685F237Bull || d->id == 0x790A5E6474E3089Full ||
                d->id == 0x8D79ED3867FA90ADull || d->id == 0xFE5F8DCBACBCACD3ull ||
                d->id == 0xA36F4C9ED04768BFull || d->id == 0xF7E0789049D65D67ull ||
                d->id == 0xD9461ED4177AB5BCull || d->id == 0x63B77273C7BEBDD1ull) {
                Slot& sl = slots[nslots++];
                memset(sl.bytes, 0, sizeof sl.bytes);
                sl.type = d->id == 0x790A5E6474E3089Full ? 'f' :
                          d->id == 0xA36F4C9ED04768BFull ? 'v' : 'i';
                if (d->id == 0x63B77273C7BEBDD1ull) memcpy(sl.bytes, &sequenceId, sizeof sequenceId);
                call.push(reinterpret_cast<uint64_t>(sl.bytes));
                ++i;
                break;
            }
            uint64_t c = 0;
            if ((writesHeight(d->id) || d->id == kCurrentWeapon) && !luaL_testudata(L, i, kPointerMeta)) {
                Slot& sl = slots[nslots++];  // the only pointer these take
                memset(sl.bytes, 0, sizeof sl.bytes);
                sl.type = d->id == kCurrentWeapon ? 'i' : 'f';
                call.push(reinterpret_cast<uint64_t>(sl.bytes));
                ++i;
                break;
            }
            switch (lua_type(L, i)) {
            case LUA_TSTRING: {
                size_t n;
                const char* s = lua_tolstring(L, i, &n);
                if (n > script_guard::kMaxNativeString) break;  // a native has no use for more; it gets 0
                if (char* in = g_strArena.put(s, n)) {
                    c = reinterpret_cast<uint64_t>(in);
                    break;
                }
                strs.emplace_back(new char[n + script_guard::kStringSlack]());
                memcpy(strs.back().get(), s, n);
                c = reinterpret_cast<uint64_t>(strs.back().get());
                break;
            }
            case LUA_TBOOLEAN: c = lua_toboolean(L, i) ? 1 : 0; break;
            case LUA_TNUMBER:
                if (lua_isinteger(L, i)) c = number(static_cast<uint32_t>(lua_tointeger(L, i)));
                else {
                    float f = static_cast<float>(lua_tonumber(L, i));
                    uint32_t bits;
                    memcpy(&bits, &f, 4);
                    c = number(bits);
                }
                break;
            case LUA_TUSERDATA:
                if (auto pa = static_cast<PointerArg*>(luaL_testudata(L, i, kPointerMeta))) {
                    if (nslots == 8) break;  // more than any native takes; 0
                    Slot& sl = slots[nslots++];
                    memset(sl.bytes, 0, sizeof sl.bytes);
                    sl.type = pa->type;
                    if (pa->type == 'i') memcpy(sl.bytes, &pa->i, 4);
                    else if (pa->type == 'f') memcpy(sl.bytes, &pa->f, 4);
                    c = reinterpret_cast<uint64_t>(sl.bytes);
                }
                break;
            default: break;
            }
            // Neither a string nor a marker: not memory of ours, so not an address the native may use.
            const int param = static_cast<int>(a - d->args), given = lua_type(L, i);
            if ((pointers >> param & 1) && (!c || (given != LUA_TSTRING && given != LUA_TUSERDATA))) {
                if (!spareClean) memset(g_spare, 0, sizeof g_spare);
                spareClean = true;
                missingPointer(d, param);
                c = reinterpret_cast<uint64_t>(g_spare);
            }
            ++i;
            call.push(c);
        }
        }
    }
    int removed = 0;
    // Both handlers pass the first pointer to the same removal routine.
    // Only retire a tracked handle if the game actually zeroed the slot.
    if (owner && (d->id == 0xB8555AB50D3C3625ull || d->id == 0xC1E34A625065B4E0ull)
            && nslots && slots[0].type == 'i' && lua_type(L, first) == LUA_TUSERDATA)
        memcpy(&removed, slots[0].bytes, sizeof removed);
    const uint64_t* r = call.finish();
    // Track only the latest ID, without changing create/delete dispatch or results.
    if (d->id == 0x547C02B702A44CA5ull || d->id == 0x04D9119AB6F82F1Bull) {
        const bool creating = d->id == 0x547C02B702A44CA5ull;
        const auto routeId = creating ? (r ? static_cast<int32_t>(r[0]) : -1) :
                                        static_cast<int32_t>(argInt(L, first));
        if (routeId > 0) {
            for (auto& vm : g_vms)
                if (vm->sampleRoute == routeId) vm->sampleRoute = 0;
        }
        if (creating && owner) {
            owner->sampleRoute = routeId > 0 ? routeId : 0;
            owner->sampleRouteAt = GetTickCount64();
        }
    }
    if (attaches) g_env.attached(att);
    if (removed > 0) {
        int remaining;
        memcpy(&remaining, slots[0].bytes, sizeof remaining);
        if (!remaining)
            for (auto& vm : g_vms) forgetBlip(vm.get(), removed);
    }
    if (owner) switch (d->id) {
    case 0x09692FFDAAB262ACull:  // BlipAddForCoords
    case 0x2591839EDC08B3D0ull:  // BlipAddForEntity
    case 0x3D69D139C1A6C206ull:  // BlipAddForStyle
        if (r && static_cast<int>(*r) > 0) rememberBlip(owner, static_cast<int>(*r));
        break;
    case 0xF812ADA38B08B2CDull:  // SetBlipSprite
    case 0x665C250F429D2678ull:  // BlipAddStyle
    case 0x67B53D6E12269B48ull:  // BlipSetStyle
    case 0x40E921D099D2C9B5ull:  // BlipAddModifier
    case 0xC2873E904FA62842ull: {  // BlipRemoveModifier
        auto it = owner->blips.find(static_cast<int>(lua_tointeger(L, first)));
        if (it != owner->blips.end()) queueBlip(owner, it->second);
        break;
    }
    }
    char ret = d->ret;
    // ResultAsString() on a native whose result the table does not type.
    if (ret == 'a' && resultMarker(L, i) == 's') ret = 's';
    int n = pushResult(L, ret, r);
    for (int k = 0; k < nslots; ++k) {
        const Slot& sl = slots[k];
        if (sl.type == 'i') { int32_t v; memcpy(&v, sl.bytes, 4); lua_pushinteger(L, v); }
        else if (sl.type == 'f') { float v; memcpy(&v, sl.bytes, 4); lua_pushnumber(L, v); }
        else if (sl.type == 'e') {
            // The game wrote a 16-byte entity reference: the script gets its handle, as a native that
            // returns an entity gives it (0 when none).
            Entity e{};
            static_assert(sizeof e <= sizeof sl.bytes, "an entity fits a pointer slot");
            memcpy(&e, sl.bytes, sizeof e);
            lua_pushinteger(L, handleOf(e));
        }
        else {
            Vector3 v;
            memcpy(&v, sl.bytes, sizeof v);
            lua_getglobal(L, "vector3");
            lua_pushnumber(L, v.x);
            lua_pushnumber(L, v.y);
            lua_pushnumber(L, v.z);
            lua_call(L, 3, 1);
        }
        ++n;
    }
    return n;
}

int l_native(lua_State* L) {
    auto d = static_cast<const NativeDef*>(lua_touserdata(L, lua_upvalueindex(1)));
    return callTyped(L, d, 1, static_cast<Vm*>(lua_touserdata(L, lua_upvalueindex(2))));
}

int l_building_door(lua_State* L) {
    Entity e = entityOf(lua_tointeger(L, 1));
    vimp::gamehost::detail::ScriptCells getDoor(0x00D31BCE46639701ull);  // _GET_DOOR_FROM_ENTITY
    getDoor.push(e.a);
    getDoor.push(e.b);
    uint64_t id = getDoor.finish()[0];
    if (id == 0) return 0;
    if (lua_isinteger(L, 3)) {
        uint64_t exp = static_cast<uint64_t>(lua_tointeger(L, 3));
        if (exp != 0 && exp != id) return 0;
    }
    const char* mode = luaL_optstring(L, 2, "read");
    auto requestFlags = [&](bool scripted, uint32_t mask, uint32_t val, uint32_t extra) {
        vimp::gamehost::detail::ScriptCells request(0x395269F19E3F424Eull);  // _REQUEST_SET_DOOR_FLAGS
        request.push(id);
        request.push(scripted ? 1 : 0);
        request.push(mask);
        request.push(val);
        request.push(extra);
        request.finish();
    };
    if (!strcmp(mode, "unlock")) {
        requestFlags(false, 0x00280001u, 0u, 0u);  // clear LOCKED (bit 0), bit 19, FORCE_LOCKED (bit 21)
    } else if (!strcmp(mode, "lock")) {
        vimp::gamehost::detail::ScriptCells close(0xA1F27C0D57E673AAull);  // _CLOSE_DOOR
        close.push(id);
        close.push(1);
        close.push(0);
        close.finish();
        requestFlags(false, 0x00000001u, 0x00000001u, 0u);  // set LOCKED (bit 0)
    } else if (!strcmp(mode, "clear")) {
        vimp::gamehost::detail::ScriptCells clear0(0xADC134C21B0AB75Dull);  // _CLEAR_DOOR_FLAGS_REQUEST
        clear0.push(id);
        clear0.push(0);
        clear0.finish();
        vimp::gamehost::detail::ScriptCells clear1(0xADC134C21B0AB75Dull);
        clear1.push(id);
        clear1.push(1);
        clear1.finish();
    } else if (!strcmp(mode, "move")) {
        float target = static_cast<float>(luaL_optnumber(L, 4, 0.0));
        if (target == 0.0f) {
            vimp::gamehost::detail::ScriptCells close(0xA1F27C0D57E673AAull);  // _CLOSE_DOOR
            close.push(id);
            close.push(0);
            close.push(0);
            close.finish();
        } else {
            vimp::gamehost::detail::ScriptCells move(0xD86113579EC79365ull);  // _SET_DOOR_OPEN_RATIO
            move.push(id);
            move.push_float(target);
            move.push(0);
            move.push(1);
            move.finish();
        }
    }
    vimp::gamehost::detail::ScriptCells lockedQuery(0x3ADEA79DDF95AD81ull);  // _IS_LOCKED_DOOR
    lockedQuery.push(id);
    bool locked = (lockedQuery.finish()[0] & 0xFF) != 0;
    vimp::gamehost::detail::ScriptCells ratioQuery(0x568293CB26F4DBBCull);  // _GET_DOOR_OPEN_RATIO
    ratioQuery.push(id);
    float ratio = 0.0f;
    uint64_t rawRatio = ratioQuery.finish()[0];
    memcpy(&ratio, &rawRatio, 4);
    lua_pushinteger(L, static_cast<lua_Integer>(id));
    lua_pushboolean(L, locked);
    lua_pushnumber(L, ratio);
    return 3;
}

int l_result_marker(lua_State* L) {
    lua_pushlightuserdata(L, lua_touserdata(L, lua_upvalueindex(1)));
    return 1;
}

// Citizen.PointerValueInt(), PointerValueIntInitialized(v), PointerValueFloat(),
// PointerValueFloatInitialized(v), PointerValueVector(), PointerValueEntity(): the type is the closure's upvalue.
int l_pointer_value(lua_State* L) {
    char type = static_cast<char>(lua_tointeger(L, lua_upvalueindex(1)));
    auto pa = static_cast<PointerArg*>(lua_newuserdatauv(L, sizeof(PointerArg), 0));
    pa->type = type;
    pa->i = type == 'i' && lua_isnumber(L, 1) ? static_cast<int32_t>(lua_tointeger(L, 1)) : 0;
    pa->f = type == 'f' && lua_isnumber(L, 1) ? static_cast<float>(lua_tonumber(L, 1)) : 0.0f;
    luaL_setmetatable(L, kPointerMeta);
    return 1;
}

// Citizen.InvokeNative(id, ...): natives this client knows only (natives_fivem.inc), each with its
// argument types; an id it does not know is an error, as its arguments could not be checked.
int l_invoke(lua_State* L) {
    uint64_t id = static_cast<uint64_t>(luaL_checkinteger(L, 1));
    const NativeDef* d = findNativeById(id);
    if (!d) return luaL_error(L, "InvokeNative: unknown native 0x%016llx", static_cast<unsigned long long>(id));
    return callTyped(L, d, 2, static_cast<Vm*>(lua_touserdata(L, lua_upvalueindex(1))));
}

// ---- resources and the host functions --------------------------------------------------------------
Vm* vmOf(lua_State* L) { return static_cast<Vm*>(lua_touserdata(L, lua_upvalueindex(1))); }

Vm* findVm(const std::string& name) {
    for (auto& v : g_vms)
        if (v->name == name) return v.get();
    return nullptr;
}

constexpr const char* kScriptErrorEvent = "onClientScriptError";
scripterror::Gate g_errorGate;
bool g_tellingError = false, g_eventCanceled = false, g_wasEventCanceled = false;

void dispatch(const std::string& name, const std::string& payload, int src, bool net, const char* invoker);

bool tellError(const std::string& res, const char* told, const std::string& text) {
    if (g_tellingError) return true;
    const scripterror::Info info = scripterror::parse(text);
    const std::string runtime = scripterror::runtimeOf(told, info.file);
    const std::string key = res + '\n' + runtime + '\n' + info.file + ':' + std::to_string(info.line) + '\n' + info.message;
    if (const int count = g_errorGate.pass(key, GetTickCount64())) {
        g_tellingError = true;
        dispatch(kScriptErrorEvent, scripterror::pack(res, runtime, info, count), 0, false, res.c_str());
        g_tellingError = false;
        g_errorGate.hide(key, g_wasEventCanceled);
    }
    return !g_errorGate.hidden(key);
}

void showError(const std::string& res, const char* runtime, const std::string& text, const std::string& line) {
    if (tellError(res, runtime, text)) logLine(line);
    else if (g_env.logFile) g_env.logFile(line.c_str());
}

void reportError(const std::string& res, const std::string& e, const char* runtime = "lua") {
    g_lastError = "[" + res + "] " + e;
    showError(res, runtime, e, "script error: " + g_lastError);
}

// Calls global `fn` of `vm` with the arguments `push` puts on the stack; errors are reported. `kind` and `what`: the
// profiler's name for it.
template <typename F>
bool callIn(Vm* vm, const char* kind, const std::string& what, const char* fn, F push, int nres = 0) {
    const ProfCall prof(vm->name, kind, what);
    lua_State* L = vm->L;
    lua_getglobal(L, fn);
    if (!lua_isfunction(L, -1)) {
        lua_pop(L, 1);
        return false;
    }
    int n = push(L);
    const int64_t t0 = qpcNow();
    if (lua_pcall(L, n, nres, 0) != LUA_OK) {
        charge(vm, t0);
        reportError(vm->name, lua_tostring(L, -1) ? lua_tostring(L, -1) : "?");
        lua_pop(L, 1);
        return false;
    }
    charge(vm, t0);
    return true;
}

void dispatch(const std::string& name, const std::string& payload, int src, bool net, const char* invoker) {
    const bool outer = g_eventCanceled;
    g_eventCanceled = false;
    // Snapshot: a handler may start or stop resources.
    std::vector<Vm*> vms;
    for (auto& v : g_vms) vms.push_back(v.get());
    for (Vm* vm : vms) {
        callIn(vm, "event", name, "__vimp_dispatch", [&](lua_State* L) {
            lua_pushlstring(L, name.data(), name.size());
            lua_pushlstring(L, payload.data(), payload.size());
            if (src) lua_pushinteger(L, src); else lua_pushnil(L);
            lua_pushboolean(L, net);
            if (invoker) lua_pushstring(L, invoker); else lua_pushnil(L);
            return 5;
        });
    }
    g_wasEventCanceled = g_eventCanceled;
    g_eventCanceled = outer;
}

std::string packOneString(const std::string& s) {
    std::string o;
    o.push_back('\x91');
    if (s.size() < 32) o.push_back(static_cast<char>(0xa0 | s.size()));
    else { o.push_back('\xda'); be(o, s.size(), 2); }
    o += s;
    return o;
}

void stateChanged(const std::string& bag, const std::string& key, const std::string& value, bool replicated) {
    std::vector<Vm*> vms;
    for (auto& v : g_vms) vms.push_back(v.get());
    for (Vm* vm : vms) {
        callIn(vm, "state", key, "__vimp_statechange", [&](lua_State* L) {
            lua_pushlstring(L, bag.data(), bag.size());
            lua_pushlstring(L, key.data(), key.size());
            lua_pushlstring(L, value.data(), value.size());
            lua_pushboolean(L, replicated);
            return 4;
        });
    }
}

void setState(const std::string& bag, const std::string& key, const std::string& value, bool replicated) {
    if (value == "\xc0") g_states[bag].erase(key);
    else g_states[bag][key] = value;
    stateChanged(bag, key, value, replicated);
}

void runCommand(const std::string& line) {
    std::string l = line;
    while (!l.empty() && (l[0] == '/' || l[0] == ' ')) l.erase(0, 1);
    std::string cmd = l.substr(0, l.find(' '));
    std::transform(cmd.begin(), cmd.end(), cmd.begin(), [](unsigned char c) { return static_cast<char>(tolower(c)); });
    auto f = g_commands.find(cmd);
    if (f == g_commands.end()) {
        if (cmd == "quit" && g_env.quit) g_env.quit();
        return;
    }
    if (Vm* vm = findVm(f->second)) {
        callIn(vm, "command", cmd, "__vimp_command", [&](lua_State* L) {
            lua_pushstring(L, cmd.c_str());
            lua_pushinteger(L, 0);
            lua_pushstring(L, l.c_str());
            return 3;
        });
    }
}

// FiveM's keyboard names (RegisterKeyMapping's last argument) to virtual keys.
int vkOf(std::string k) {
    std::transform(k.begin(), k.end(), k.begin(), [](unsigned char c) { return static_cast<char>(toupper(c)); });
    if (k.size() == 1 && ((k[0] >= 'A' && k[0] <= 'Z') || (k[0] >= '0' && k[0] <= '9'))) return k[0];
    if (k.size() >= 2 && k[0] == 'F' && isdigit(static_cast<unsigned char>(k[1]))) {
        int n = atoi(k.c_str() + 1);
        if (n >= 1 && n <= 24) return VK_F1 + n - 1;
    }
    if (k.rfind("NUMPAD", 0) == 0 && k.size() == 7 && isdigit(static_cast<unsigned char>(k[6]))) return VK_NUMPAD0 + (k[6] - '0');
    static const std::map<std::string, int> names = {
        {"LMENU", VK_LMENU}, {"RMENU", VK_RMENU}, {"LCONTROL", VK_LCONTROL}, {"RCONTROL", VK_RCONTROL},
        {"LSHIFT", VK_LSHIFT}, {"RSHIFT", VK_RSHIFT}, {"TAB", VK_TAB}, {"CAPITAL", VK_CAPITAL},
        {"SPACE", VK_SPACE}, {"RETURN", VK_RETURN}, {"ESCAPE", VK_ESCAPE}, {"BACK", VK_BACK},
        {"INSERT", VK_INSERT}, {"DELETE", VK_DELETE}, {"HOME", VK_HOME}, {"END", VK_END},
        {"PAGEUP", VK_PRIOR}, {"PAGEDOWN", VK_NEXT}, {"UP", VK_UP}, {"DOWN", VK_DOWN},
        {"LEFT", VK_LEFT}, {"RIGHT", VK_RIGHT}, {"MULTIPLY", VK_MULTIPLY}, {"ADD", VK_ADD},
        {"SUBTRACT", VK_SUBTRACT}, {"DECIMAL", VK_DECIMAL}, {"DIVIDE", VK_DIVIDE}, {"GRAVE", VK_OEM_3},
        {"MINUS", VK_OEM_MINUS}, {"EQUALS", VK_OEM_PLUS}, {"PLUS", VK_OEM_PLUS}, {"LBRACKET", VK_OEM_4},
        {"RBRACKET", VK_OEM_6}, {"SEMICOLON", VK_OEM_1}, {"APOSTROPHE", VK_OEM_7}, {"COMMA", VK_OEM_COMMA},
        {"PERIOD", VK_OEM_PERIOD}, {"SLASH", VK_OEM_2}, {"BACKSLASH", VK_OEM_5}, {"NUMLOCK", VK_NUMLOCK},
        {"SCROLL", VK_SCROLL}, {"PAUSE", VK_PAUSE}, {"CAPSLOCK", VK_CAPITAL}, {"LALT", VK_LMENU},
        {"RALT", VK_RMENU}, {"LCTRL", VK_LCONTROL}, {"RCTRL", VK_RCONTROL},
    };
    auto f = names.find(k);
    return f == names.end() ? 0 : f->second;
}

// Load and save in the same server/resource scope. Never fall back to a legacy resource-only file.
std::string kvpPath(const Vm* vm) {
    const std::filesystem::path base(g_dataDir.empty() ? std::string(".") : g_dataDir);
    return kvp_namespace::file(base, g_env.serverAddress, vm->name).string();
}

bool kvpLoad(Vm* vm) {
    std::string path = kvpPath(vm);
    if (path.empty()) return false;
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return errno == ENOENT;
    std::string all;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) all.append(buf, n);
    const bool read = !ferror(f);
    const bool closed = fclose(f) == 0;
    if (!read || !closed) return false;
    const uint8_t* p = reinterpret_cast<const uint8_t*>(all.data());
    size_t left = all.size();
    std::string k, v;
    while (takeStr(p, left, k) && takeStr(p, left, v)) vm->kvp[k] = v;
    return true;
}

std::string settingPrefix(const Vm* vm) {
    return std::string(resource_settings::kKvpPrefix) + vm->name + ":";
}

void kvpSave(Vm* vm) {
    // Windows may map names differing only in case to the same KVP file. Preserve the other
    // resource's reserved setting keys when two such resources flush their independent maps.
    Vm disk;
    disk.name = vm->name;
    if (!kvpLoad(&disk)) {
        logLine("scripts: cannot read storage for " + vm->name);
        return;
    }
    const std::string own = settingPrefix(vm);
    const std::string reserved = resource_settings::kKvpPrefix;
    for (auto it = vm->kvp.begin(); it != vm->kvp.end();) {
        if (it->first.compare(0, reserved.size(), reserved) == 0 &&
            it->first.compare(0, own.size(), own) != 0) it = vm->kvp.erase(it);
        else ++it;
    }
    for (const auto& entry : disk.kvp)
        if (entry.first.compare(0, reserved.size(), reserved) == 0 &&
            entry.first.compare(0, own.size(), own) != 0) vm->kvp[entry.first] = entry.second;
    std::vector<uint8_t> out;
    for (auto& kv : vm->kvp) {
        putStr(out, kv.first);
        putStr(out, kv.second);
    }
    std::string path = kvpPath(vm);
    if (path.empty()) {
        logLine("scripts: no storage file for " + vm->name);
        return;
    }
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) {
        logLine("scripts: cannot write storage for " + vm->name);
        return;
    }
    const bool wrote = fwrite(out.data(), 1, out.size(), f) == out.size();
    const bool closed = fclose(f) == 0;
    if (!wrote || !closed) {
        logLine("scripts: cannot write storage for " + vm->name);
        return;
    }
    vm->kvpDirty = false;
}

int h_resource_name(lua_State* L) { lua_pushstring(L, vmOf(L)->name.c_str()); return 1; }
int h_is_server(lua_State* L) { lua_pushboolean(L, 0); return 1; }
int h_now(lua_State* L) { lua_pushinteger(L, static_cast<lua_Integer>(GetTickCount64() - g_start)); return 1; }

// Keep callback IDs distinct across resource restarts, including restarts in the same tick.
int h_next_callback_id(lua_State* L) {
    static std::atomic<int64_t> next{1};
    lua_pushinteger(L, next.fetch_add(1, std::memory_order_relaxed));
    return 1;
}
// GetVimpServerTime(): the server's clock, nil until the game has heard from it.
int h_server_time(lua_State* L) {
    int64_t ms = 0;
    if (g_env.serverTime && g_env.serverTime(ms)) lua_pushinteger(L, static_cast<lua_Integer>(ms));
    else lua_pushnil(L);
    return 1;
}
int h_prof_on(lua_State* L) { lua_pushboolean(L, g_prof.on()); return 1; }
int h_prof_enter(lua_State* L) {
    const char* name = luaL_checkstring(L, 1);
    const bool own = lua_toboolean(L, 2) != 0;
    const size_t depth = g_prof.scope(vmOf(L)->name, name, own, profNow());
    if (depth == prof::kOff) lua_pushnil(L);
    else lua_pushinteger(L, static_cast<lua_Integer>(depth));
    return 1;
}
int h_prof_leave(lua_State* L) {
    const lua_Integer depth = luaL_checkinteger(L, 1);
    if (depth >= 0) g_prof.leave(static_cast<size_t>(depth), profNow());
    return 0;
}
// Where a function was written: its source ("@res/client.lua") and line, 0 for a whole file.
int h_fn_where(lua_State* L) {
    luaL_checktype(L, 1, LUA_TFUNCTION);
    lua_Debug d;
    lua_pushvalue(L, 1);
    lua_getinfo(L, ">S", &d);
    lua_pushstring(L, d.source);
    lua_pushinteger(L, std::max(0, d.linedefined));
    return 2;
}
int h_prof_exit(lua_State*) { g_prof.exitScope(profNow()); return 0; }
int h_print(lua_State* L) { logLine("[" + vmOf(L)->name + "] " + luaL_checkstring(L, 1)); return 0; }
int h_error(lua_State* L) { reportError(vmOf(L)->name, luaL_checkstring(L, 1)); return 0; }

double drawNumber(lua_State* L, int index, double min, double max) {
    const double n = luaL_checknumber(L, index);
    if (!resource_draw::inRange(n, min, max)) luaL_argerror(L, index, "number out of range or not finite");
    return n;
}

const char* drawTextArg(lua_State* L, size_t& n) {
    const char* text = luaL_checklstring(L, 1, &n);
    if (n > resource_draw::kMaxTextBytes || std::memchr(text, '\0', n))
        luaL_argerror(L, 1, "text must be at most 256 bytes without NUL");
    return text;
}

void drawFont(lua_State* L, int index) {
    size_t n;
    const char* font = luaL_checklstring(L, index, &n);
    if (n != 5 || std::memcmp(font, "plain", 5) != 0)
        luaL_argerror(L, index, "only the plain font is supported");
}

void drawReserve(lua_State* L) {
    if (!g_drawFrame.reserve()) luaL_error(L, "resource drawing frame limit reached");
}

int l_shared_npcs(lua_State* L) {
    lua_newtable(L);
    if (g_env.sharedNpcs) {
        for (const auto& npc : g_env.sharedNpcs()) {
            lua_pushinteger(L, handleOf(npc.ped));
            lua_rawseti(L, -2, npc.net);
        }
    }
    return 1;
}

uint16_t npcNet(lua_State* L) {
    const auto net = luaL_checkinteger(L, 1);
    luaL_argcheck(L, net > 0 && net <= UINT16_MAX, 1, "expected nonzero uint16");
    return static_cast<uint16_t>(net);
}

int l_npc_outfit(lua_State* L) {
    const auto net = npcNet(L);
    std::vector<std::array<uint32_t, 3>> rows;
    const char* why = g_env.npcOutfit ? g_env.npcOutfit(net, 0, 0, 0, rows) : "not available";
    if (why) {
        lua_pushnil(L);
        lua_pushstring(L, why);
        return 2;
    }
    lua_createtable(L, static_cast<int>(rows.size()), 0);
    lua_Integer i = 0;
    for (const auto& it : rows) {
        lua_createtable(L, 0, 3);
        lua_pushinteger(L, it[0]);
        lua_setfield(L, -2, "hash");
        lua_pushinteger(L, it[1]);
        lua_setfield(L, -2, "variant");
        lua_pushinteger(L, it[2]);
        lua_setfield(L, -2, "category");
        lua_rawseti(L, -2, ++i);
    }
    return 1;
}

int l_remove_npc_piece(lua_State* L) {
    const auto net = npcNet(L);
    const auto hash = luaL_checkinteger(L, 2);
    const auto variant = luaL_checkinteger(L, 3);
    const auto category = luaL_checkinteger(L, 4);
    luaL_argcheck(L, hash > 0 && hash <= UINT32_MAX, 2, "expected nonzero uint32");
    luaL_argcheck(L, variant >= 0 && variant <= UINT32_MAX, 3, "expected uint32");
    luaL_argcheck(L, category > 0 && category <= UINT32_MAX, 4, "expected nonzero uint32");
    std::vector<std::array<uint32_t, 3>> unused;
    const char* why = g_env.npcOutfit
        ? g_env.npcOutfit(net, static_cast<uint32_t>(hash), static_cast<uint32_t>(variant),
                          static_cast<uint32_t>(category), unused)
        : "not available";
    lua_pushboolean(L, !why);
    if (!why) return 1;
    lua_pushstring(L, why);
    return 2;
}

int l_draw_text(lua_State* L) {
    size_t n;
    const char* text = drawTextArg(L, n);
    const double x = drawNumber(L, 2, -8192, 8192), y = drawNumber(L, 3, -8192, 8192);
    const double size = drawNumber(L, 4, 6, 200);
    drawFont(L, 5);
    const lua_Integer colour = luaL_checkinteger(L, 6);
    if (colour < 0 || colour > 0xFFFFFF) return luaL_argerror(L, 6, "colour must be 0x000000..0xFFFFFF");
    const double alpha = drawNumber(L, 7, 0, 1);
    const lua_Integer align = luaL_checkinteger(L, 8);
    if (align < 0 || align > 2) return luaL_argerror(L, 8, "alignment must be 0, 1 or 2");
    drawReserve(L);
    resource_draw::Command c;
    c.kind = resource_draw::Command::Text;
    c.resource = vmOf(L)->name;
    c.text.assign(text, n);
    c.x = static_cast<float>(x); c.y = static_cast<float>(y); c.size = static_cast<float>(size);
    c.colour = static_cast<uint32_t>(colour); c.alpha = static_cast<float>(alpha); c.align = static_cast<int>(align);
    g_drawFrame.add(std::move(c));
    return 0;
}

int l_measure_text(lua_State* L) {
    size_t n;
    const char* text = drawTextArg(L, n);
    const double size = drawNumber(L, 2, 6, 200);
    drawFont(L, 3);
    if (!g_env.measureResourceText) return luaL_error(L, "resource text measurement is unavailable");
    drawReserve(L);
    lua_pushnumber(L, g_env.measureResourceText(std::string(text, n), static_cast<float>(size)));
    return 1;
}

int draw_box(lua_State* L, resource_draw::Command::Kind kind) {
    const double x = drawNumber(L, 1, -8192, 8192), y = drawNumber(L, 2, -8192, 8192);
    const double w = drawNumber(L, 3, 0, 8192), h = drawNumber(L, 4, 0, 8192);
    const lua_Integer colour = luaL_checkinteger(L, 5);
    if (colour < 0 || colour > 0xFFFFFF) return luaL_argerror(L, 5, "colour must be 0x000000..0xFFFFFF");
    const double alpha = drawNumber(L, 6, 0, 1);
    drawReserve(L);
    resource_draw::Command c;
    c.kind = kind;
    c.resource = vmOf(L)->name;
    c.x = static_cast<float>(x); c.y = static_cast<float>(y);
    c.width = static_cast<float>(w); c.height = static_cast<float>(h);
    c.colour = static_cast<uint32_t>(colour); c.alpha = static_cast<float>(alpha);
    g_drawFrame.add(std::move(c));
    return 0;
}

int l_draw_rect(lua_State* L) { return draw_box(L, resource_draw::Command::Rect); }
int l_draw_plate(lua_State* L) { return draw_box(L, resource_draw::Command::Plate); }

int h_trigger_local(lua_State* L) {
    size_t n;
    const char* p = luaL_checklstring(L, 2, &n);
    dispatch(luaL_checkstring(L, 1), std::string(p, n), 0, false, vmOf(L)->name.c_str());
    return 0;
}

int h_cancel_event(lua_State*) {
    g_eventCanceled = true;
    return 0;
}

int h_was_canceled(lua_State* L) {
    lua_pushboolean(L, g_wasEventCanceled);
    return 1;
}

int h_trigger_server(lua_State* L) {
    size_t n;
    const char* p = luaL_checklstring(L, 2, &n);
    std::vector<uint8_t> body;
    putStr(body, luaL_checkstring(L, 1));
    body.insert(body.end(), p, p + n);
    if (g_env.sendBlob) g_env.sendBlob(KIND_EVENT, body);
    return 0;
}

// TriggerLatentServerEvent: in pieces at so many bytes a second; at once to an older server.
int h_trigger_server_latent(lua_State* L) {
    size_t n;
    const char* p = luaL_checklstring(L, 2, &n);
    const char* name = luaL_checkstring(L, 1);
    const lua_Number rate = luaL_optnumber(L, 3, 0);
    std::vector<uint8_t> body;
    putStr(body, name);
    body.insert(body.end(), p, p + n);
    if (!g_latent) {
        if (g_env.sendBlob) g_env.sendBlob(KIND_EVENT, body);
    } else if (!g_latentOut.push(std::move(body), rate > 0 && rate < 4e9 ? static_cast<int64_t>(rate) : 0)) {
        logLine(std::string("latent event ") + name + " not sent: too big, or too much is waiting");
    }
    return 0;
}

// Runs global `fn` of resource `target` with (s1, payload, s3) and returns its packed result.
int callOther(lua_State* L, const char* fn, const std::string& target, const std::string& a, const std::string& payload, const std::string& c) {
    Vm* other = findVm(target);
    if (!other) return luaL_error(L, "no such resource %s", target.c_str());
    lua_State* O = other->L;
    lua_getglobal(O, fn);
    lua_pushlstring(O, a.data(), a.size());
    lua_pushlstring(O, payload.data(), payload.size());
    lua_pushlstring(O, c.data(), c.size());
    size_t depth = prof::kOff;  // no ProfCall: luaL_error below leaves without destructors
    if (g_prof.on()) depth = g_prof.enter(target, (c.empty() ? "function from " : "export [" + a + "] from ") + vmOf(L)->name, profNow());
    const int called = lua_pcall(O, 3, 1, 0);
    if (depth != prof::kOff) g_prof.leave(depth, profNow());
    if (called != LUA_OK) {
        std::string e = lua_tostring(O, -1) ? lua_tostring(O, -1) : "?";
        lua_pop(O, 1);
        return luaL_error(L, "%s", e.c_str());
    }
    size_t n;
    const char* r = lua_tolstring(O, -1, &n);
    std::string out(r ? r : "", r ? n : 0);
    lua_pop(O, 1);
    lua_pushlstring(L, out.data(), out.size());
    return 1;
}

int h_call_export(lua_State* L) {
    size_t n;
    const char* p = luaL_checklstring(L, 3, &n);
    return callOther(L, "__vimp_export", luaL_checkstring(L, 1), luaL_checkstring(L, 2), std::string(p, n), vmOf(L)->name);
}

int h_call_ref(lua_State* L) {
    std::string ref = luaL_checkstring(L, 1);
    size_t n;
    const char* p = luaL_checklstring(L, 2, &n);
    size_t colon = ref.rfind(':');
    if (colon == std::string::npos) return luaL_error(L, "bad function reference");
    // __vimp_callref takes (id, payload): the third argument is ignored.
    return callOther(L, "__vimp_callref", ref.substr(0, colon), ref.substr(colon + 1), std::string(p, n), "");
}

int h_register_command(lua_State* L) { g_commands[luaL_checkstring(L, 1)] = vmOf(L)->name; return 0; }
int h_execute(lua_State* L) { runCommand(luaL_checkstring(L, 1)); return 0; }

int h_get_convar(lua_State* L) {
    const char* name = luaL_checkstring(L, 1);
    if (g_env.clientConvar && !std::strncmp(name, "vimp_client_", 12)) {
        std::string v = g_env.clientConvar(name);
        if (!v.empty()) { lua_pushstring(L, v.c_str()); return 1; }
    }
    auto f = g_convars.find(name);
    if (f == g_convars.end()) lua_pushnil(L);
    else lua_pushstring(L, f->second.c_str());
    return 1;
}

int h_set_convar(lua_State*) { return 0; }  // clients cannot set convars

int h_state_get(lua_State* L) {
    auto b = g_states.find(luaL_checkstring(L, 1));
    if (b == g_states.end()) { lua_pushnil(L); return 1; }
    auto k = b->second.find(luaL_checkstring(L, 2));
    if (k == b->second.end()) { lua_pushnil(L); return 1; }
    lua_pushlstring(L, k->second.data(), k->second.size());
    return 1;
}

// A client may set its own player bag; replicated keys go to the server, which tells the others.
int h_state_set(lua_State* L) {
    std::string bag = luaL_checkstring(L, 1), key = luaL_checkstring(L, 2);
    size_t n;
    const char* p = luaL_checklstring(L, 3, &n);
    bool rep = lua_toboolean(L, 4);
    std::string value(p, n);
    int me = g_env.myServerId ? g_env.myServerId() : -1;
    if (rep && bag == "player:" + std::to_string(me) && g_env.sendBlob) {
        std::vector<uint8_t> body;
        putStr(body, bag);
        putStr(body, key);
        body.insert(body.end(), value.begin(), value.end());
        g_env.sendBlob(KIND_STATE, body);
    }
    setState(bag, key, value, rep);
    return 0;
}

int h_players(lua_State* L) {
    lua_newtable(L);
    if (!g_env.remotes) return 1;
    int i = 1;
    for (auto& r : g_env.remotes()) {
        lua_pushinteger(L, r.id);
        lua_rawseti(L, -2, i++);
    }
    return 1;
}

colshape::Set g_colshapes;
uint64_t g_colshapesAt = 0;
constexpr uint64_t kColshapeEveryMs = 50;

std::vector<colshape::Place> sharedPlaces() {
    std::vector<colshape::Place> out;
    if (!g_env.shared) return out;
    for (const auto& s : g_env.shared())
        out.push_back({handleOf(s.entity), s.kind == 1 ? 11 : s.kind == 2 ? 0 : 6, {s.pos[0], s.pos[1], s.pos[2]}});
    return out;
}

int colshapeArg(lua_State* L) { return static_cast<int>(luaL_checkinteger(L, 1)); }

int h_colshape_create(lua_State* L) {
    const uint8_t kind = static_cast<uint8_t>(luaL_checkinteger(L, 1));
    luaL_checktype(L, 2, LUA_TTABLE);
    std::vector<double> data(static_cast<size_t>(lua_rawlen(L, 2)));
    for (size_t i = 0; i < data.size(); ++i) {
        lua_rawgeti(L, 2, static_cast<lua_Integer>(i + 1));
        data[i] = lua_tonumber(L, -1);
        lua_pop(L, 1);
    }
    lua_pushinteger(L, g_colshapes.create(vmOf(L)->name, kind, std::move(data)));
    return 1;
}

int h_colshape_delete(lua_State* L) {
    g_colshapes.erase(colshapeArg(L));
    return 0;
}

int h_colshape_kind(lua_State* L) {
    const colshape::Shape* s = g_colshapes.find(colshapeArg(L));
    lua_pushinteger(L, s ? s->kind : 0);
    return 1;
}

int h_colshape_data(lua_State* L) {
    const colshape::Shape* s = g_colshapes.find(colshapeArg(L));
    if (!s || s->kind != luaL_checkinteger(L, 2)) {
        lua_pushnil(L);
        return 1;
    }
    lua_createtable(L, static_cast<int>(s->data.size()), 0);
    for (size_t i = 0; i < s->data.size(); ++i) {
        lua_pushnumber(L, s->data[i]);
        lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
    }
    return 1;
}

int h_colshape_contains(lua_State* L) {
    const double at[3] = {luaL_checknumber(L, 2), luaL_checknumber(L, 3), luaL_checknumber(L, 4)};
    const colshape::Shape* s = g_colshapes.find(colshapeArg(L));
    lua_pushboolean(L, s && s->contains(at));
    return 1;
}

int h_colshape_detect(lua_State* L) {
    g_colshapes.detect(colshapeArg(L), static_cast<int>(luaL_checkinteger(L, 2)), lua_toboolean(L, 3) != 0);
    return 0;
}

int h_colshape_detects(lua_State* L) {
    lua_pushboolean(L, g_colshapes.detects(colshapeArg(L), static_cast<int>(luaL_checkinteger(L, 2))));
    return 1;
}

int h_entities_near(lua_State* L) {
    const double at[3] = {luaL_checknumber(L, 1), luaL_checknumber(L, 2), luaL_checknumber(L, 3)}, radius = luaL_checknumber(L, 4);
    const bool vehicles = lua_toboolean(L, 5) != 0;
    std::vector<std::pair<double, int>> found;
    for (const colshape::Place& p : sharedPlaces()) {
        double d = 0;
        for (int i = 0; i < 3; ++i) d += (p.pos[i] - at[i]) * (p.pos[i] - at[i]);
        if ((p.type == 0) == vehicles && radius >= 0 && d <= radius * radius) found.emplace_back(d, p.entity);
    }
    std::sort(found.begin(), found.end());
    found.erase(std::unique(found.begin(), found.end()), found.end());
    lua_createtable(L, static_cast<int>(found.size()), 0);
    for (size_t i = 0; i < found.size(); ++i) {
        lua_pushinteger(L, found[i].second);
        lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
    }
    return 1;
}

void colshapeEvents() {
    const uint64_t now = GetTickCount64();
    if (now - g_colshapesAt < kColshapeEveryMs) return;
    g_colshapesAt = now;
    const auto crossings = g_colshapes.step(g_colshapes.empty() ? std::vector<colshape::Place>{} : sharedPlaces());
    for (const colshape::Crossing& c : crossings) {
        if (!g_colshapes.find(c.shape)) continue;
        std::string args = "\x92\xce";
        be(args, static_cast<uint32_t>(c.entity), 4);
        args.push_back('\xce');
        be(args, static_cast<uint32_t>(c.shape), 4);
        dispatch(c.enter ? "onColshapeEnter" : "onColshapeExit", args, 0, false, nullptr);
    }
}

int h_player_name(lua_State* L) {
    lua_Integer id = luaL_checkinteger(L, 1);
    if (g_env.myServerId && id == g_env.myServerId()) {
        lua_pushstring(L, g_env.myName ? g_env.myName().c_str() : "");
        return 1;
    }
    if (g_env.remotes)
        for (auto& r : g_env.remotes())
            if (r.id == id) { lua_pushstring(L, r.name.c_str()); return 1; }
    lua_pushnil(L);
    return 1;
}

int h_player_ped(lua_State* L) {
    lua_Integer id = luaL_checkinteger(L, 1);
    if (g_env.remotes)
        for (auto& r : g_env.remotes())
            if (r.id == id && r.ped.valid()) { lua_pushinteger(L, handleOf(r.ped)); return 1; }
    lua_pushnil(L);
    return 1;
}

int blipResult(lua_State* L, const char* error) {
    lua_pushboolean(L, !error);
    if (!error) return 1;
    lua_pushstring(L, error);
    return 2;
}

std::string_view mapString(lua_State* L, int arg) {
    if (lua_type(L, arg) != LUA_TSTRING) return {};
    size_t n = 0;
    const char* str = lua_tolstring(L, arg, &n);
    return {str, n};
}

// A short key names a stock filter. A full key or asset name can also
// address an image that is never used by a stock tab.
bool mapPicture(lua_State* L, int arg, uint64_t& key) {
    if (lua_isinteger(L, arg)) {
        key = argHash(L, arg);
        return true;
    }
    const auto text = mapString(L, arg);
    if (text.size() >= 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
        if (text.size() < 3 || text.size() > 18) return false;
        const auto end = text.data() + text.size();
        const auto result = std::from_chars(text.data() + 2, end, key, 16);
        return result.ec == std::errc{} && result.ptr == end;
    }
    if (text.empty() || text.size() > 128 || (text.front() >= '0' && text.front() <= '9')) return false;
    for (char c : text)
        if (!(c >= 'a' && c <= 'z') && !(c >= 'A' && c <= 'Z') &&
            !(c >= '0' && c <= '9') && c != '_') return false;
    key = mapper::name64(text);
    return true;
}

int l_map_edit(lua_State* L) {
    using map_categories::Action;
    auto* owner = vmOf(L);
    map_categories::Request r{static_cast<Action>(lua_tointeger(L, lua_upvalueindex(2))), owner};
    switch (r.action) {
        case Action::Tab:
        case Action::Icon: {
            r.id = mapString(L, 1);
            const int arg = r.action == Action::Icon ? 2 : 3;
            if (r.action == Action::Tab) r.text = mapString(L, 2);
            if ((r.action == Action::Icon || !lua_isnoneornil(L, arg)) && !mapPicture(L, arg, r.icon))
                return blipResult(L, "invalid_icon");
            break;
        }
        case Action::Highlight:
            if (!lua_isboolean(L, 2)) return blipResult(L, "invalid_highlight");
            r.marked = lua_toboolean(L, 2) != 0;
            r.id = mapString(L, 1);
            break;
        case Action::IconColor:
        case Action::HighlightColor:
            r.id = mapString(L, 1);
            if (!lua_isnil(L, 2)) {
                const auto color = lua_tointeger(L, 2);
                if (!lua_isinteger(L, 2) || color < 0 || color > 0xFFFFFF)
                    return blipResult(L, "invalid_color");
                if (r.action == Action::IconColor) r.iconColor = static_cast<uint32_t>(color);
                else r.highlightColor = static_cast<uint32_t>(color);
            }
            break;
        case Action::Group:
            r.parent = mapString(L, 1);
            r.id = mapString(L, 2);
            r.text = mapString(L, 3);
            break;
        case Action::Heading:
            r.parent = mapString(L, 1);
            r.text = mapString(L, 2);
            break;
        case Action::Assign: {
            const auto handle = lua_tointeger(L, 1);
            if (!lua_isinteger(L, 1) || handle <= 0 || handle > INT32_MAX)
                return blipResult(L, "invalid_handle");
            r.handle = static_cast<int>(handle);
            if (!owner->blips.count(r.handle)) return blipResult(L, "not_owned");
            r.parent = mapString(L, 2);
            if (r.parent.empty() && !lua_isnil(L, 2)) return blipResult(L, "invalid_parent");
            break;
        }
        case Action::Visibility:
            if (!lua_isboolean(L, 2)) return blipResult(L, "invalid_visibility");
            r.visible = lua_toboolean(L, 2) != 0;
            r.id = mapString(L, 1);
            break;
        case Action::Remove:
            r.id = mapString(L, 1);
            break;
    }
    return blipResult(L, map_categories::edit(r));
}

int l_blip_description(lua_State* L) {
    const auto id = lua_tointeger(L, 1);
    if (!lua_isinteger(L, 1) || id <= 0 || id > INT32_MAX) return blipResult(L, "invalid_handle");
    const auto handle = static_cast<int>(id);
    if (!vmOf(L)->blips.count(handle)) return blipResult(L, "not_owned");
    if (lua_type(L, 2) != LUA_TSTRING) return blipResult(L, "invalid_text");
    auto icon = lua_isnoneornil(L, 3) ? std::string_view{"none"} : mapString(L, 3);
    return blipResult(L, map_tooltip::set(handle, mapString(L, 2), icon));
}

int l_blip_legend(lua_State* L) {
    Vm* vm = vmOf(L);
    const auto id = lua_tointeger(L, 1);
    if (id <= 0 || id > INT32_MAX || !lua_isinteger(L, 1)) return blipResult(L, "invalid_handle");
    if (!lua_isboolean(L, 2)) return blipResult(L, "invalid_visibility");
    const bool visible = lua_toboolean(L, 2) != 0;
    auto it = vm->blips.find(static_cast<int>(id));
    if (it == vm->blips.end()) return blipResult(L, "not_owned");
    const char* error = blip_legend::set(it->first, visible, it->second.legend);
    if (error && strcmp(error, "sprite_pending")) return blipResult(L, error);
    it->second.visible = visible;
    queueBlip(vm, it->second);
    return blipResult(L, nullptr);
}

int l_blip_scale(lua_State* L) {
    Vm* vm = vmOf(L);
    const auto id = lua_tointeger(L, 1);
    if (id <= 0 || id > INT32_MAX || !lua_isinteger(L, 1)) return blipResult(L, "invalid_handle");
    float factor = static_cast<float>(lua_tonumber(L, 2));
    if (lua_type(L, 2) != LUA_TNUMBER || !blip_scale::valid(factor)) return blipResult(L, "invalid_scale");
    auto it = vm->blips.find(static_cast<int>(id));
    if (it == vm->blips.end()) return blipResult(L, "not_owned");
    const char* error = blip_scale::set(it->first, factor);
    if (error && strcmp(error, "sprite_pending")) return blipResult(L, error);
    it->second.scale = factor;
    queueBlip(vm, it->second);
    return blipResult(L, nullptr);
}

// SetBlipCustomName(handle, text) takes literal UTF-8. Never pass a Lua string as a game script object.
int l_blip_custom_name(lua_State* L) {
    Vm* vm = vmOf(L);
    const auto handle = lua_tointeger(L, 1);
    if (handle <= 0 || handle > INT32_MAX || !lua_isinteger(L, 1)) return blipResult(L, "invalid_handle");
    if (!vm->blips.count(static_cast<int>(handle))) return blipResult(L, "not_owned");
    size_t length = 0;
    const char* text = lua_type(L, 2) == LUA_TSTRING ? lua_tolstring(L, 2, &length) : nullptr;
    return blipResult(L, native_blip_names::set(static_cast<int>(handle), text, length));
}

int l_action_label_text(lua_State* L) {
    const auto handle = lua_tointeger(L, 1);
    if (handle <= 0 || handle > INT32_MAX || !lua_isinteger(L, 1)) return blipResult(L, "invalid_handle");
    size_t length = 0;
    const char* text = lua_type(L, 2) == LUA_TSTRING ? lua_tolstring(L, 2, &length) : nullptr;
    return blipResult(L, native_interactions::setLabelText(static_cast<int>(handle), text, length));
}

int l_insert_list_menu_item_text(lua_State* L) {
    size_t length = 0;
    const char* text = lua_type(L, 1) == LUA_TSTRING ? lua_tolstring(L, 1, &length) : nullptr;
    bool b1 = lua_isnone(L, 2) ? true : (lua_toboolean(L, 2) != 0);
    bool b2 = lua_isnone(L, 3) ? true : (lua_toboolean(L, 3) != 0);
    bool b3 = lua_isnone(L, 4) ? true : (lua_toboolean(L, 4) != 0);
    int idx = static_cast<int>(luaL_optinteger(L, 5, -1));
    return blipResult(L, native_interactions::insertListMenuItem(text, length, b1, b2, b3, idx));
}

int l_get_action_input(lua_State* L) {
    int handle = static_cast<int>(luaL_checkinteger(L, 1));
    uint16_t id1 = 0, id2 = 0;
    if (!native_interactions::getActionInput(handle, id1, id2)) {
        lua_pushnil(L);
        return 1;
    }
    lua_pushinteger(L, id1);
    lua_pushinteger(L, id2);
    return 2;
}

int l_set_action_input(lua_State* L) {
    int handle = static_cast<int>(luaL_checkinteger(L, 1));
    uint16_t id1 = static_cast<uint16_t>(luaL_checkinteger(L, 2));
    uint16_t id2 = static_cast<uint16_t>(luaL_optinteger(L, 3, id1));
    return blipResult(L, native_interactions::setActionInput(vmOf(L)->name.c_str(), handle, id1, id2));
}

int l_set_actions_by_name_hidden(lua_State* L) {
    uint32_t nameHash = static_cast<uint32_t>(luaL_checkinteger(L, 1));
    bool hidden = lua_isnone(L, 2) ? true : (lua_toboolean(L, 2) != 0);
    lua_pushinteger(L, native_interactions::setActionsByNameHidden(vmOf(L)->name.c_str(), nameHash, hidden));
    return 1;
}

// ---- the game's prompts (native_prompts.h) --------------------------------------------------------------
// The UiPrompt* natives are the game's, by their GTA VI names. What the engine needs on top, VI:MP does
// underneath: UiPromptRegisterEnd also puts the prompt in VI:MP's prompt group (so the game draws it),
// UiPromptDelete takes it out, and a stopping resource's prompts are deleted.
constexpr uint64_t kPromptDelete = 0xB2EC30A6FF121772ull;  // UI_PROMPT_DELETE

const NativeDef* upNative(lua_State* L) { return static_cast<const NativeDef*>(lua_touserdata(L, lua_upvalueindex(1))); }
Vm* upVm(lua_State* L) { return static_cast<Vm*>(lua_touserdata(L, lua_upvalueindex(2))); }

int l_prompt_register_end(lua_State* L) {
    int prompt = static_cast<int>(argInt(L, 1));
    int r = callTyped(L, upNative(L), 1);
    native_prompts::track(prompt, upVm(L)->name);
    return r;
}

int l_prompt_delete(lua_State* L) {
    native_prompts::untrack(static_cast<int>(argInt(L, 1)));
    return callTyped(L, upNative(L), 1);
}

// UiPromptSetText(prompt, label): the native takes a game label's hash. VI:MP's extension: a string is the
// text itself (the game has no native to add a label of our own). A string is never hashed here.
int l_prompt_set_text(lua_State* L) {
    if (lua_type(L, 2) == LUA_TSTRING) {
        native_prompts::setText(static_cast<int>(argInt(L, 1)), lua_tostring(L, 2));
        return 0;
    }
    return callTyped(L, upNative(L), 1);
}

// DeleteScenarioPoint(scenarioPoint): _DELETE_SCENARIO_POINT takes a pointer to a 16-byte Entity handle.
int l_delete_scenario_point(lua_State* L) {
    if (lua_gettop(L)==0 || lua_isnil(L,1)) return 0; // preserve named no-op
    return callTyped(L, upNative(L), 1);
}

void deletePrompts(const std::string& owner) {
    for (int p : native_prompts::untrackOwner(owner)) {
        vimp::gamehost::detail::ScriptCells remove(kPromptDelete);
        remove.push(static_cast<uint32_t>(p));
        remove.finish();
    }
}

int h_native(lua_State* L) {
    std::string name = luaL_checkstring(L, 1);
    const NativeDef* d = findNative(name.c_str());
    if (!d) { lua_pushnil(L); return 1; }
    lua_CFunction wrap = name == "UiPromptRegisterEnd" ? l_prompt_register_end
                         : name == "UiPromptDelete"    ? l_prompt_delete
                         : name == "UiPromptSetText"   ? l_prompt_set_text
                         : name == "DeleteScenarioPoint" ? l_delete_scenario_point
                                                       : nullptr;
    if (wrap) {
        lua_pushlightuserdata(L, const_cast<NativeDef*>(d));
        lua_pushlightuserdata(L, vmOf(L));
        lua_pushcclosure(L, wrap, 2);
        return 1;
    }
    lua_pushlightuserdata(L, const_cast<NativeDef*>(d));
    lua_pushlightuserdata(L, vmOf(L));
    lua_pushcclosure(L, l_native, 2);
    return 1;
}

int h_load_file(lua_State* L) {
    auto r = g_files.find(luaL_checkstring(L, 1));
    if (r == g_files.end()) { lua_pushnil(L); return 1; }
    auto f = r->second.find(luaL_checkstring(L, 2));
    if (f == r->second.end()) { lua_pushnil(L); return 1; }
    lua_pushlstring(L, f->second.data(), f->second.size());
    return 1;
}

int h_resource_state(lua_State* L) {
    std::string n = luaL_checkstring(L, 1);
    lua_pushstring(L, findVm(n) ? "started" : (g_files.count(n) ? "stopped" : "missing"));
    return 1;
}

int h_resource_path(lua_State* L) { lua_pushstring(L, ""); return 1; }

int h_resources(lua_State* L) {
    lua_newtable(L);
    int i = 1;
    for (auto& v : g_vms) {
        lua_pushstring(L, v->name.c_str());
        lua_rawseti(L, -2, i++);
    }
    return 1;
}

int h_joaat(lua_State* L) { lua_pushinteger(L, static_cast<int32_t>(joaat(luaL_checkstring(L, 1)))); return 1; }
int h_server_endpoint(lua_State* L) {
    const auto peer = g_env.serverEndpoint ? g_env.serverEndpoint() : std::string{};
    if (peer.empty()) lua_pushnil(L);
    else lua_pushlstring(L, peer.data(), peer.size());
    return 1;
}

// Each VM owns its entire activity. A stopped VM cannot leave its links on another server's status.
static discord_presence::Mailbox g_presence;
static uint64_t g_revision = 0;
static bool g_presenceDirty = false;

static void flushPresence() {
    if (!g_presenceDirty) return;
    const discord_presence::Activity* current = nullptr;
    for (const auto& vm : g_vms)
        if (vm->presence.revision && (!current || vm->presence.revision > current->revision))
            current = &vm->presence;
    g_presenceDirty = !g_presence.publish(current);
}

int h_discord_presence(lua_State* L) {
    const auto index = luaL_checkinteger(L, 1);
    auto& a = vmOf(L)->presence;
    if (index < 0 || index >= 10 || index == 7 || index == 9) return 0;
    const auto slot = static_cast<size_t>(index);
    const bool button = slot >= 6;
    size_t len = 0, extraLen = 0;
    const char* value = luaL_optlstring(L, 2, "", &len);
    const char* extra = (button || slot == 1) ? luaL_optlstring(L, 3, "", &extraLen) : "";
    // Bound the bytes before copying from Lua. The launcher checks characters and URLs independently.
    const size_t limit = slot == 0 ? 20 : button ? 128 : (slot == 2 || slot == 4) ? 256 : 512;
    if (len > limit || extraLen > 512 || std::memchr(value, 0, len) || std::memchr(extra, 0, extraLen)) return 0;
    if (button && (!len || !extraLen)) len = extraLen = 0;
    a.fields[slot].assign(value, len);
    if (button) a.fields[slot+1].assign(extra, extraLen);
    // Keep the ten original fields in place. A one-argument call also clears any previous state.
    if (slot == 1) a.fields[10].assign(extra, len ? extraLen : 0);
    // Clearing the description relinquishes the entire override until the next setter.
    a.revision = (slot == 1 && len == 0) ? 0 : ++g_revision;
    g_presenceDirty = true;
    return 0;
}

int h_game_build(lua_State* L) {
    lua_pushinteger(L, g_env.gameBuild ? static_cast<lua_Integer>(g_env.gameBuild()) : 0);
    return 1;
}

int h_my_server_id(lua_State* L) { lua_pushinteger(L, g_env.myServerId ? g_env.myServerId() : -1); return 1; }

// ---- voice: what the prelude's Mumble functions keep, handed over (server/src/prelude.lua) ----
// The keys of a set-like table field ({[k] = true}) as numbers.
template <typename T> std::vector<T> keysOf(lua_State* L, int t, const char* field) {
    std::vector<T> v;
    lua_getfield(L, t, field);
    if (lua_istable(L, -1)) {
        lua_pushnil(L);
        while (lua_next(L, -2)) {
            if (lua_isnumber(L, -2) && lua_toboolean(L, -1)) v.push_back(static_cast<T>(lua_tointeger(L, -2)));
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
    return v;
}

// The resource that drives voice (the last to hand its Mumble state over): when it stops, voice stops with it.
std::string g_voiceOwner;

int h_voice(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    voice::Scripted& s = voice::scripted();
    s.active = true;
    g_voiceOwner = vmOf(L)->name;
    lua_getfield(L, 1, "channel");
    s.channel = static_cast<int32_t>(lua_tointeger(L, -1));
    lua_getfield(L, 1, "proximity");
    s.proximity = static_cast<float>(lua_tonumber(L, -1));
    lua_getfield(L, 1, "muted");
    s.muted = lua_toboolean(L, -1) != 0;
    lua_getfield(L, 1, "target");
    lua_Integer target = lua_tointeger(L, -1);
    lua_pop(L, 4);
    s.listens = keysOf<int32_t>(L, 1, "listens");
    s.hasTarget = false;
    s.targetChannels.clear();
    s.targetPlayers.clear();
    if (target != 0) {
        lua_getfield(L, 1, "targets");
        if (lua_istable(L, -1)) {
            lua_rawgeti(L, -1, target);
            if (lua_istable(L, -1)) {
                int t = lua_gettop(L);
                s.hasTarget = true;
                s.targetChannels = keysOf<int32_t>(L, t, "channels");
                s.targetPlayers = keysOf<uint16_t>(L, t, "players");
            }
            lua_pop(L, 1);
        }
        lua_pop(L, 1);
    }
    s.overrides.clear();
    lua_getfield(L, 1, "overrides");
    if (lua_istable(L, -1)) {
        lua_pushnil(L);
        while (lua_next(L, -2)) {
            if (lua_isnumber(L, -2) && lua_isnumber(L, -1) && lua_tonumber(L, -1) >= 0)
                s.overrides[static_cast<uint16_t>(lua_tointeger(L, -2))] = static_cast<float>(lua_tonumber(L, -1));
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
    s.radio.clear();
    for (uint16_t id : keysOf<uint16_t>(L, 1, "submixes")) s.radio.insert(id);
    return 0;
}
int h_voice_ptt(lua_State*) {
    voice::scripted().pttUntil = GetTickCount64() + 150;
    return 0;
}
// FiveM exposes the script-controlled gate, not the player's voice setting or whether the mic is open.
int h_voice_active(lua_State* L) {
    lua_pushboolean(L, !voice::scripted().muted);
    return 1;
}
int h_voice_talking(lua_State* L) {
    lua_pushboolean(L, voice::talkingFn && voice::talkingFn(static_cast<int>(luaL_checkinteger(L, 1))));
    return 1;
}
// GetVimpVoiceState(): our own voice, for a resource's voice HUD; nil while voice does not run.
int h_voice_state(lua_State* L) {
    voice::State s;
    if (!voice::stateFn) { lua_pushnil(L); return 1; }
    voice::stateFn(s);
    if (!s.on) { lua_pushnil(L); return 1; }
    lua_createtable(L, 0, 10);
    lua_pushboolean(L, s.talking); lua_setfield(L, -2, "talking");
    lua_pushstring(L, voice::modeName(s.mode)); lua_setfield(L, -2, "mode");
    lua_pushstring(L, s.key.c_str()); lua_setfield(L, -2, "key");
    lua_pushnumber(L, s.level); lua_setfield(L, -2, "micLevel");
    lua_pushboolean(L, s.monitor); lua_setfield(L, -2, "monitor");
    lua_pushboolean(L, s.muted); lua_setfield(L, -2, "muted");
    // What the server last said about our voice, and how long ago (ms; -1: never, a server too old to say).
    lua_pushinteger(L, s.ackAt ? static_cast<lua_Integer>(s.now - s.ackAt) : -1); lua_setfield(L, -2, "ackAgo");
    lua_pushinteger(L, s.heardBy); lua_setfield(L, -2, "heardBy");
    lua_pushboolean(L, s.serverMuted); lua_setfield(L, -2, "serverMuted");
    return 1;
}

int h_pause_menu(lua_State* L) {
    lua_pushboolean(L, g_env.pauseMenu && g_env.pauseMenu());
    return 1;
}
int h_game_event_registered(lua_State* L) {
    vmOf(L)->gameEvents = lua_toboolean(L, 1) != 0;
    return 0;
}

int h_block_pause(lua_State*) {
    if (g_env.blockPause) g_env.blockPause();
    return 0;
}
int h_open_frontend(lua_State* L) {
    if (g_env.openFrontend) g_env.openFrontend(lua_toboolean(L, 1) != 0);
    return 0;
}

int h_press_phone(lua_State* L) {
    lua_pushboolean(L, g_env.pressPhone && g_env.pressPhone());
    return 1;
}
// PressVimpGameKey: keys a game's own screen waits for (R leaves an ATM). Not Escape (the pause menu), not the mouse.
int h_press_game_key(lua_State* L) {
    const int vk = static_cast<int>(luaL_checkinteger(L, 1));
    const bool allowed = (vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9') || (vk >= VK_LEFT && vk <= VK_DOWN) || vk == VK_RETURN;
    lua_pushboolean(L, allowed && g_env.pressKey && g_env.pressKey(vk));
    return 1;
}
int h_phone_pose(lua_State* L) {
    const char* why = g_env.phonePose ? g_env.phonePose(static_cast<int>(luaL_checkinteger(L, 1))) : "not supported by this client";
    lua_pushboolean(L, why == nullptr);
    if (!why) return 1;
    lua_pushstring(L, why);
    return 2;
}

// SetVimpPageTexture (page_texture.h): one resource at a time holds it.
std::string g_pageTextureOwner;
unsigned g_pageTextureSlots = 0;  // the slots the owner set (bit i: slot i + 1)
// A slot from Lua: 1 to kSlots, 1 when not given; -1 when out of range.
int pageSlot(lua_State* L, int i) {
    if (lua_isnoneornil(L, i)) return 0;
    const lua_Integer v = luaL_checkinteger(L, i);
    return v >= 1 && v <= pagetex::kSlots ? static_cast<int>(v - 1) : -1;
}
int h_page_texture(lua_State* L) {
    const std::string& name = vmOf(L)->name;
    if (!lua_isnumber(L, 1)) {
        if (g_pageTextureOwner == name) {
            pagetex::clear();
            g_pageTextureOwner.clear();
            g_pageTextureSlots = 0;
        }
        lua_pushboolean(L, true);
        return 1;
    }
    const int slot = pageSlot(L, 8);
    if (slot < 0) {
        lua_pushboolean(L, false);
        lua_pushstring(L, "the slot is 1 to 4");
        return 2;
    }
    const auto side = [&](int i) {
        const double v = luaL_checknumber(L, i);
        return v >= 1 && v <= pagetex::kMaxSide ? static_cast<uint32_t>(v) : 0u;
    };
    pagetex::Ask a;
    a.x = static_cast<float>(luaL_checknumber(L, 1));
    a.y = static_cast<float>(luaL_checknumber(L, 2));
    a.w = static_cast<float>(luaL_checknumber(L, 3));
    a.h = static_cast<float>(luaL_checknumber(L, 4));
    a.tw = side(5);
    a.th = side(6);
    std::string why;
    const bool held = !g_pageTextureOwner.empty() && g_pageTextureOwner != name;
    if (held) why = "resource " + g_pageTextureOwner + " holds it";
    if (!held && lua_isnumber(L, 7)) pagetex::setRate(slot, static_cast<uint32_t>(luaL_checkinteger(L, 7)));
    const bool ok = !held && pagetex::set(slot, a, why);
    if (ok) {
        g_pageTextureOwner = name;
        g_pageTextureSlots |= 1u << slot;
    }
    lua_pushboolean(L, ok);
    if (ok) return 1;
    lua_pushstring(L, why.c_str());
    return 2;
}
int h_page_texture_clear(lua_State* L) {
    const int slot = pageSlot(L, 1);
    if (slot >= 0 && g_pageTextureOwner == vmOf(L)->name) {
        pagetex::clear(slot);
        g_pageTextureSlots &= ~(1u << slot);
        if (!g_pageTextureSlots) g_pageTextureOwner.clear();
    }
    return 0;
}
int h_page_texture_pause(lua_State* L) {
    if (g_pageTextureOwner != vmOf(L)->name) return 0;
    const bool paused = lua_toboolean(L, 1) != 0;
    if (lua_isnoneornil(L, 2)) pagetex::pause(paused);
    else if (const int slot = pageSlot(L, 2); slot >= 0) pagetex::pause(slot, paused);
    return 0;
}
int h_page_texture_info(lua_State* L) {
    lua_pushstring(L, pagetex::info().c_str());
    return 1;
}
int h_page_texture_copies(lua_State* L) {
    const int slot = pageSlot(L, 1);
    lua_pushinteger(L, slot >= 0 ? pagetex::copies(slot) : 0);
    return 1;
}

// ---- DUI (nui.h, dui_surface.h): CreateDui and what goes with it ----------------------------------------
const std::map<std::string, std::string>* duiFiles(const std::string& asked, std::string& name) {
    for (const auto& [res, files] : g_files)
        if (_stricmp(res.c_str(), asked.c_str()) == 0) {
            name = res;
            return &files;
        }
    return nullptr;
}
// A DUI's number from Lua; 0 (none) for anything else.
uint32_t duiId(lua_State* L) {
    int ok = 0;
    const lua_Integer v = lua_tointegerx(L, 1, &ok);
    return ok && v > 0 && v <= 0xFFFFFFFFll ? static_cast<uint32_t>(v) : 0;
}
int duiSide(lua_State* L, int i) {
    const lua_Number v = lua_tonumber(L, i);
    return v >= 1 && v <= 65535 ? static_cast<int>(v) : 0;
}
int h_dui_create(lua_State* L) {
    size_t n = 0;
    const char* url = luaL_checklstring(L, 1, &n);
    std::string why;
    const uint32_t id = nui::duiCreate(vmOf(L)->name, std::string(url, n), duiSide(L, 2), duiSide(L, 3), duiFiles, why);
    lua_pushinteger(L, id);
    if (!id) logLine("scripts: " + vmOf(L)->name + ": CreateDui: " + why);
    return 1;
}
int h_dui_destroy(lua_State* L) {
    nui::duiDestroy(duiId(L));
    return 0;
}
int h_dui_available(lua_State* L) {
    lua_pushboolean(L, nui::duiAvailable(duiId(L)));
    return 1;
}
int h_dui_url(lua_State* L) {
    size_t n = 0;
    const char* url = luaL_checklstring(L, 2, &n);
    nui::duiUrl(duiId(L), std::string(url, n), duiFiles);
    return 0;
}
int h_dui_message(lua_State* L) {
    size_t n = 0;
    const char* json = luaL_checklstring(L, 2, &n);
    nui::duiMessage(duiId(L), std::string(json, n));
    return 0;
}
int h_dui_mouse(lua_State* L) {
    const char* kind = luaL_checkstring(L, 2);
    nui::duiMouse(duiId(L), kind, luaL_optstring(L, 3, "0"), luaL_optstring(L, 4, "0"));
    return 0;
}
// (dui[, width, height[, perSecond]]) -> true, width, height; or false, why. No size: one of its own.
int h_dui_texture(lua_State* L) {
    std::string why;
    uint32_t w = 0, h = 0;
    bool ok = true;
    if (!lua_isnoneornil(L, 2) || !lua_isnoneornil(L, 3)) {
        w = static_cast<uint32_t>(duiSide(L, 2));
        h = static_cast<uint32_t>(duiSide(L, 3));
        ok = w && h;
        if (!ok) why = "the texture is 16 to 4096 pixels a side";
    }
    const lua_Number rate = luaL_optnumber(L, 4, 30);
    ok = ok && nui::duiTexture(duiId(L), w, h, rate >= 0 && rate <= 120 ? static_cast<uint32_t>(rate) : 30u, why);
    lua_pushboolean(L, ok);
    if (!ok) {
        lua_pushstring(L, why.c_str());
        return 2;
    }
    lua_pushinteger(L, w);
    lua_pushinteger(L, h);
    return 3;
}
int h_dui_texture_clear(lua_State* L) {
    nui::duiClearTexture(duiId(L));
    return 0;
}

// ---- NUI (nui.h) -------------------------------------------------------------------------------------
int h_nui_message(lua_State* L) {
    nui::message(vmOf(L)->name, luaL_checkstring(L, 1));
    return 0;
}
// The server's loading screen (loadscreen.h), FiveM's SendLoadingScreenMessage and ShutdownLoadingScreenNui.
int h_loadscreen_message(lua_State* L) {
    loadscreenMessage(luaL_checkstring(L, 1));
    return 0;
}
int h_loadscreen_close(lua_State* L) {
    (void)L;
    loadscreenClose("its script closed it");
    return 0;
}
int h_loadscreen_up(lua_State* L) {
    lua_pushboolean(L, g_ls.up);
    return 1;
}
int h_nui_focus(lua_State* L) {
    nui::focus(vmOf(L)->name, lua_toboolean(L, 1) != 0, lua_toboolean(L, 2) != 0);
    return 0;
}
int h_nui_zindex(lua_State* L) {
    const lua_Integer layer = luaL_checkinteger(L, 1);
    luaL_argcheck(L, layer >= INT32_MIN && layer <= INT32_MAX, 1, "z-index outside signed 32-bit range");
    nui::zIndex(vmOf(L)->name, static_cast<int32_t>(layer));
    return 0;
}
int h_nui_keep_input(lua_State* L) {
    nui::keepInput(vmOf(L)->name, lua_toboolean(L, 1) != 0);
    return 0;
}
int h_nui_is_focused(lua_State* L) {
    lua_pushboolean(L, nui::focused());
    return 1;
}
int h_nui_is_keeping_input(lua_State* L) {
    lua_pushboolean(L, nui::keepingInput());
    return 1;
}
int h_nui_cursor_pos(lua_State* L) {
    int x = 0, y = 0;
    nui::cursorPosition(x, y);
    lua_pushinteger(L, x);
    lua_pushinteger(L, y);
    return 2;
}
int h_nui_set_cursor(lua_State* L) {
    bool ok = nui::setCursorLocation(static_cast<float>(luaL_checknumber(L, 1)), static_cast<float>(luaL_checknumber(L, 2)));
    lua_pushboolean(L, ok);
    return 1;
}
int h_nui_reply(lua_State* L) {
    size_t n = 0;
    const char* s = luaL_checklstring(L, 2, &n);
    size_t metaLen = 0;
    const char* meta = luaL_optlstring(L, 3, "", &metaLen);
    constexpr size_t maxReply = 64u * 1024u * 1024u - 32u;
    if (n > maxReply || metaLen > maxReply - n) return luaL_error(L, "NUI reply exceeds the frame limit");
    nui::reply(static_cast<uint32_t>(luaL_checkinteger(L, 1)), std::string(s, n), std::string(meta, metaLen));
    return 0;
}
int h_nui_raw_route(lua_State* L) {
    size_t n = 0;
    const char* name = luaL_checklstring(L, 1, &n);
    nui::rawRoute(vmOf(L)->name, std::string(name, n), lua_toboolean(L, 2) != 0);
    return 0;
}
// TakeVimpScreenshot (the prelude): asks the native capture queue for a picture of the game's frame; the answer comes back to
// the resource that asked through __vimp_shot (tick, below).
std::map<uint32_t, std::string> g_shots;  // picture id -> resource
int h_screenshot(lua_State* L) {
    const double w = luaL_optnumber(L, 1, shot::kDefaultWidth), q = luaL_optnumber(L, 2, 0.92);
    const uint32_t width = std::isfinite(w) && w > 0 ? static_cast<uint32_t>(std::min(w, double(shot::kMaxWidth))) : 0;
    std::string why;
    if (!nuisurf::ensureFrame(why) && why.empty()) why = "the game frame is unavailable";
    const uint32_t id = capture::request(width, shot::qualityOf(q), std::move(why));
    if (id) g_shots[id] = vmOf(L)->name;
    lua_pushinteger(L, id);
    return 1;
}

int h_nui_has_page(lua_State* L) {
    lua_pushboolean(L, nui::hasPage(vmOf(L)->name));
    return 1;
}

// Hashes are unsigned 32-bit integers. The 64-bit model is a string so it survives JSON.
int tuningError(lua_State* L, const char* reason) {
    lua_pushnil(L);
    lua_pushstring(L, reason);
    return 2;
}

void pushTuningItems(lua_State* L, const tuning::Hashes& items) {
    lua_createtable(L, static_cast<int>(items.size()), 0);
    lua_Integer index = 0;
    for (uint32_t hash : items) {
        lua_pushinteger(L, hash);
        lua_rawseti(L, -2, ++index);
    }
}

void pushTuningSnapshot(lua_State* L, const tuning::Snapshot& state) {
    lua_createtable(L, 0, 7);
    lua_pushboolean(L, state.pending);
    lua_setfield(L, -2, "pending");
    char model[19];
    std::snprintf(model, sizeof model, "0x%016llX", static_cast<unsigned long long>(state.model));
    lua_pushstring(L, model);
    lua_setfield(L, -2, "model");
    lua_pushinteger(L, state.kit);
    lua_setfield(L, -2, "kit");
    lua_pushinteger(L, state.preset);
    lua_setfield(L, -2, "preset");
    pushTuningItems(L, state.installed);
    lua_setfield(L, -2, "installed");
    if (state.linksKnown) {
        pushTuningItems(L, state.linkedOnly);
        lua_setfield(L, -2, "linkedOnly");
    }
    lua_createtable(L, static_cast<int>(state.slots.size()), 0);
    lua_Integer index = 0;
    for (const auto& slot : state.slots) {
        lua_createtable(L, 0, 3);
        lua_pushinteger(L, slot.hash);
        lua_setfield(L, -2, "hash");
        lua_pushinteger(L, slot.item);
        lua_setfield(L, -2, "item");
        pushTuningItems(L, slot.options);
        lua_setfield(L, -2, "options");
        lua_rawseti(L, -2, ++index);
    }
    lua_setfield(L, -2, "slots");
}

int readTuning(lua_State* L, bool capture) {
    Entity v = entityOf(luaL_checkinteger(L, 1));
    if (!v.valid()) return tuningError(L, "invalid vehicle");
    auto& captures = vmOf(L)->tuningCaptures;
    if (capture && captures.size() >= 8) return tuningError(L, "tuning capture limit");
    tuning::Snapshot state;
    if (const char* error = g_env.getTuning ? g_env.getTuning(v, state) : "not available")
        return tuningError(L, error);
    if (capture) {
        if (state.pending) return tuningError(L, "tuning pending");
        if (const char* error = tuning::validate(state)) return tuningError(L, error);
        // Never re-use a token across resource restarts or trust the Lua copy on restore.
        static lua_Integer next = 0;
        if (next == LUA_MAXINTEGER) return tuningError(L, "tuning tokens exhausted");
        captures.emplace(++next, static_cast<const tuning::Equipment&>(state));
        lua_pushinteger(L, next);
    }
    pushTuningSnapshot(L, state);
    return capture ? 2 : 1;
}

int l_get_vehicle_tuning(lua_State* L) { return readTuning(L, false); }
int l_capture_vehicle_tuning(lua_State* L) { return readTuning(L, true); }

int l_restore_vehicle_tuning(lua_State* L) {
    Entity v = entityOf(luaL_checkinteger(L, 1));
    if (!v.valid()) return tuningError(L, "invalid vehicle");
    const auto& captures = vmOf(L)->tuningCaptures;
    auto saved = captures.find(lua_isinteger(L, 2) ? lua_tointeger(L, 2) : 0);
    if (saved == captures.end()) return tuningError(L, "invalid tuning token");
    if (const char* error = g_env.restoreTuning ? g_env.restoreTuning(v, saved->second) : "not available")
        return tuningError(L, error);
    lua_pushboolean(L, 1);
    return 1;
}

int l_release_vehicle_tuning(lua_State* L) {
    lua_pushboolean(L, lua_isinteger(L, 1) && vmOf(L)->tuningCaptures.erase(lua_tointeger(L, 1)));
    return 1;
}

bool tuningHash(lua_State* L, int arg, uint32_t& result) {
    int ok = 0;
    lua_Integer n = lua_tointegerx(L, arg, &ok);
    if (!ok || lua_type(L, arg) != LUA_TNUMBER || n < 0 || n > UINT32_MAX) return false;
    result = static_cast<uint32_t>(n);
    return true;
}

int l_get_vehicle_tuning_slot(lua_State* L) {
    Entity v = entityOf(luaL_checkinteger(L, 1));
    if (!v.valid()) return tuningError(L, "invalid vehicle");
    uint32_t slot = 0, item = 0;
    if (!tuningHash(L, 2, slot) || !slot) return tuningError(L, "invalid tuning slot");
    if (const char* error = g_env.getTuningSlot ? g_env.getTuningSlot(v, slot, item) : "not available")
        return tuningError(L, error);
    lua_pushinteger(L, item);
    return 1;
}

int l_get_tuning_part_slot(lua_State* L) {
    uint32_t item = 0;
    const uint32_t slot = tuningHash(L, 1, item) && item && g_env.tuningPartSlot ? g_env.tuningPartSlot(item) : 0;
    if (slot) lua_pushinteger(L, slot);
    else lua_pushnil(L);
    return 1;
}

int l_set_vehicle_tuning_part(lua_State* L) {
    Entity v = entityOf(luaL_checkinteger(L, 1));
    if (!v.valid()) return tuningError(L, "invalid vehicle");
    uint32_t slot = 0, item = 0;
    if (!tuningHash(L, 2, slot) || !slot) return tuningError(L, "invalid tuning slot");
    if (!tuningHash(L, 3, item)) return tuningError(L, "invalid tuning item");
    if (const char* error = g_env.setTuningPart ? g_env.setTuningPart(v, slot, item) : "not available")
        return tuningError(L, error);
    lua_pushboolean(L, 1);
    return 1;
}

int l_get_vehicle_drivetrain(lua_State* L) {
    const Entity v = entityOf(luaL_checkinteger(L, 1));
    drivetrain::Readings r;
    if (const char* reason = g_env.getDrivetrain ? g_env.getDrivetrain(v, r) : "not available") {
        lua_pushnil(L);
        lua_pushstring(L, reason);
        return 2;
    }
    lua_createtable(L, 0, 14);
    const std::pair<const char*, int> whole[] = {{"gear", r.gear}, {"nextGear", r.next}, {"gears", static_cast<int>(r.ratios.size())}};
    for (const auto& f : whole) { lua_pushinteger(L, f.second); lua_setfield(L, -2, f.first); }
    const std::pair<const char*, float> numbers[] = {
        {"finalDrive", r.finalDrive}, {"clutch", r.clutch}, {"rpm", r.rpm}, {"idleRpm", r.idleRpm}, {"maxRpm", r.maxRpm},
        {"load", r.load}, {"temperature", r.temperature}};
    for (const auto& f : numbers) { lua_pushnumber(L, f.second); lua_setfield(L, -2, f.first); }
    if (r.turbo >= 0) { lua_pushnumber(L, r.turbo); lua_setfield(L, -2, "turbo"); }
    lua_pushboolean(L, r.hasReverse); lua_setfield(L, -2, "hasReverse");
    lua_pushboolean(L, r.electric); lua_setfield(L, -2, "electric");
    lua_createtable(L, static_cast<int>(r.ratios.size()), 0);
    for (size_t i = 0; i < r.ratios.size(); ++i) { lua_pushnumber(L, r.ratios[i]); lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1)); }
    lua_setfield(L, -2, "ratios");
    return 1;
}

// Garage storage uses the same opaque VDF1 bytes as the built-in vehicle sync.
int l_get_vehicle_deformation(lua_State* L) {
    Entity v = entityOf(luaL_checkinteger(L, 1));
    std::string bytes;
    if (const char* reason = g_env.getDeformation ? g_env.getDeformation(v, bytes) : "not available") {
        lua_pushnil(L);
        lua_pushstring(L, reason);
        return 2;
    }
    lua_pushlstring(L, bytes.data(), bytes.size());
    return 1;
}

int l_set_vehicle_deformation(lua_State* L) {
    const Entity v = entityOf(luaL_checkinteger(L, 1));
    size_t size = 0;
    luaL_checktype(L, 2, LUA_TSTRING);
    const char* data = luaL_checklstring(L, 2, &size);
    if (const char* error = g_env.setDeformation ? g_env.setDeformation(v, data, size) : "not available") {
        lua_pushboolean(L, 0);
        lua_pushstring(L, error);
        return 2;
    }
    lua_pushboolean(L, 1);
    return 1;
}

int l_set_idle_cam_enabled(lua_State* L) {
    const bool enabled = lua_toboolean(L, 1) != 0;
    if (g_env.setIdleCamEnabled) g_env.setIdleCamEnabled(vmOf(L)->name, enabled);
    return 0;
}

int l_is_idle_cam_enabled(lua_State* L) {
    lua_pushboolean(L, (g_env.isIdleCamEnabled && g_env.isIdleCamEnabled()) ? 1 : 0);
    return 1;
}

// ---- entities the game makes over a few frames (CreateVehicle), and what takes pointers ---------------
bool plateText(lua_State* L, int index, std::string& text) {
    if (lua_type(L, index) != LUA_TSTRING) return false;
    size_t n;
    const char* s = lua_tolstring(L, index, &n);
    if (n > 8) return false;
    text.assign(s, n);
    return plate::parse(text);
}
int h_vehicle_plate(lua_State* L) {
    const Entity v = entityOf(lua_tointeger(L, 1));
    std::string actual;
    bool pending = false;
    if (g_env.vehiclePlate && v.valid() && g_env.vehiclePlate(v, {}, actual, pending) && !actual.empty()) {
        const std::string text = plate::plain(actual);
        lua_pushlstring(L, text.data(), text.size());
    } else lua_pushnil(L);
    return 1;
}
int h_set_vehicle_plate(lua_State* L) {
    const Entity v = entityOf(lua_tointeger(L, 1));
    std::string text, actual;
    bool pending = false;
    lua_pushboolean(L, g_env.vehiclePlate && v.valid() && plateText(L, 2, text) && g_env.vehiclePlate(v, text, actual, pending));
    lua_pushboolean(L, pending);
    return 2;
}
// host.vehicle_sign(vehicle[, text]): without a text, the number on it or nil; with one, whether it was put on.
int h_vehicle_sign(lua_State* L) {
    const Entity v = entityOf(lua_tointeger(L, 1));
    std::string actual;
    if (lua_isnoneornil(L, 2)) {
        if (g_env.vehicleSign && v.valid() && g_env.vehicleSign(v, {}, actual)) lua_pushlstring(L, actual.data(), actual.size());
        else lua_pushnil(L);
        return 1;
    }
    size_t n = 0;
    const char* text = lua_type(L, 2) == LUA_TSTRING ? lua_tolstring(L, 2, &n) : "";
    lua_pushboolean(L, g_env.vehicleSign && v.valid() && n && g_env.vehicleSign(v, std::string(text, n), actual));
    return 1;
}
int h_spawn_vehicle(lua_State* L) {
    std::string plate;
    if (!lua_isnoneornil(L, 6) && !plateText(L, 6, plate)) { lua_pushnil(L); return 1; }
    if (!g_env.askVehicle) { lua_pushnil(L); return 1; }
    int t = g_env.askVehicle(vmOf(L)->name, static_cast<uint64_t>(luaL_checkinteger(L, 1)), static_cast<float>(luaL_checknumber(L, 2)),
                             static_cast<float>(luaL_checknumber(L, 3)), static_cast<float>(luaL_checknumber(L, 4)),
                             static_cast<float>(luaL_optnumber(L, 5, 0.0)));
    if (t <= 0) lua_pushnil(L);
    else lua_pushinteger(L, t);
    return 1;
}
// CreatePed: as CreateVehicle (the same queue and h_spawn_result), for a ped of this resource.
int h_spawn_ped(lua_State* L) {
    auto key = static_cast<uint64_t>(luaL_checkinteger(L, 1));
    float x = static_cast<float>(luaL_checknumber(L, 2)), y = static_cast<float>(luaL_checknumber(L, 3));
    float z = static_cast<float>(luaL_checknumber(L, 4)), h = static_cast<float>(luaL_optnumber(L, 5, 0.0));
    int t = g_env.askPed && key && std::isfinite(x) && std::isfinite(y) && std::isfinite(z) && std::isfinite(h)
        ? g_env.askPed(vmOf(L)->name, key, x, y, z, h) : 0;
    if (t <= 0) lua_pushnil(L);
    else lua_pushinteger(L, t);
    return 1;
}
// nil while it is being made, false if the game would not make it, else its handle.
int h_spawn_result(lua_State* L) {
    Entity e{};
    const bool consume = lua_isnoneornil(L, 2) || lua_toboolean(L, 2);
    int r = g_env.vehicleResult ? g_env.vehicleResult(vmOf(L)->name, static_cast<int>(luaL_checkinteger(L, 1)), &e, consume) : -1;
    if (r == 0) lua_pushnil(L);
    else if (r < 0 || !e.valid()) lua_pushboolean(L, 0);
    else lua_pushinteger(L, handleOf(e));
    return 1;
}
// TaskPlayAnim(ped, dictionary, clip, ms, flags, blend in, blend out; the blends FiveM's speeds): true once the game was asked to play it; false and why otherwise.
int h_play_ped_anim(lua_State* L) {
    Entity e = entityOf(luaL_checkinteger(L, 1));
    scriptpeds::Anim a;
    a.dict = argInt(L, 2), a.clip = argInt(L, 3);
    a.ms = static_cast<int>(std::clamp<lua_Integer>(luaL_optinteger(L, 4, -1), -1, INT32_MAX));
    a.flags = static_cast<uint32_t>(luaL_optinteger(L, 5, scriptpeds::kAnimLoop));
    a.in = scriptpeds::blendSeconds(static_cast<float>(luaL_optnumber(L, 6, 0)));
    a.out = scriptpeds::blendSeconds(static_cast<float>(luaL_optnumber(L, 7, 0)));
    const char* why = !g_env.playPedAnim ? "not available" : !a.dict || !a.clip ? "no animation named" : g_env.playPedAnim(e, a);
    lua_pushboolean(L, !why);
    if (!why) return 1;
    lua_pushstring(L, why);
    return 2;
}
// CreateObject: as CreateVehicle, for a prop.
int h_spawn_object(lua_State* L) {
    if (!g_env.askObject) { lua_pushnil(L); return 1; }
    int t = g_env.askObject(static_cast<uint64_t>(luaL_checkinteger(L, 1)), static_cast<float>(luaL_checknumber(L, 2)),
                            static_cast<float>(luaL_checknumber(L, 3)), static_cast<float>(luaL_checknumber(L, 4)),
                            lua_toboolean(L, 5) != 0, lua_toboolean(L, 6) != 0);
    if (t > 0 && !lua_toboolean(L, 6)) {
        auto& pending = vmOf(L)->pendingPrivateProps;
        pending.insert(t);
        if (pending.size() > 128) pending.erase(pending.begin());
    }
    if (t <= 0) lua_pushnil(L);
    else lua_pushinteger(L, t);
    return 1;
}
int h_object_result(lua_State* L) {
    Entity e{};
    int r = g_env.objectResult ? g_env.objectResult(static_cast<int>(luaL_checkinteger(L, 1)), &e) : -1;
    if (r != 0) {
        auto* vm = vmOf(L);
        const auto ticket = lua_tointeger(L, 1);
        if (ticket > 0 && ticket <= INT32_MAX &&
            vm->pendingPrivateProps.erase(static_cast<int>(ticket)) &&
            r > 0 && e.valid() && vm->privatePropHandles.size() < 4096)
            vm->privatePropHandles.insert(handleOf(e));
    }
    if (r == 0) lua_pushnil(L);
    else if (r < 0 || !e.valid()) lua_pushboolean(L, 0);
    else lua_pushinteger(L, handleOf(e));
    return 1;
}
// The game's 64-bit key of a model name (mapper::name64), as the integer Lua keeps it.
int h_model_key(lua_State* L) {
    lua_pushinteger(L, static_cast<lua_Integer>(mapper::name64(luaL_checkstring(L, 1))));
    return 1;
}
// GiveWeaponToPed(ped, item, ammo): true once the game took the request; false and why otherwise.
int h_give_weapon(lua_State* L) {
    Entity e = entityOf(luaL_checkinteger(L, 1));
    uint32_t item = argInt(L, 2);
    lua_Integer ammo = luaL_optinteger(L, 3, 120);
    if (ammo < 0) ammo = 0;
    if (ammo > 9999) ammo = 9999;
    int r = (g_env.giveWeapon && e.valid() && item) ? g_env.giveWeapon(e, item, static_cast<uint32_t>(ammo)) : -2;
    lua_pushboolean(L, r == 1);
    if (r == 1) return 1;
    lua_pushstring(L, r == 0 ? "refused" : r == -1 ? "unknown weapon" : "not allowed");
    return 2;
}
// RemoveWeaponFromPed(ped, item): true once the game was asked to take every item of that weapon out; false and why
// otherwise ("not carried", "refused", "not allowed").
int h_remove_weapon(lua_State* L) {
    Entity e = entityOf(luaL_checkinteger(L, 1));
    uint32_t item = argInt(L, 2);
    int r = (g_env.removeWeapon && e.valid() && item) ? g_env.removeWeapon(e, item) : -2;
    lua_pushboolean(L, r > 0);
    if (r > 0) return 1;
    lua_pushstring(L, r == 0 ? "not carried" : r == -1 ? "refused" : "not allowed");
    return 2;
}
// DrawPedWeapon(ped, item): true once the game was asked to put that carried weapon in the hand; false and why otherwise
// ("not carried", "refused", "not allowed").
int h_draw_weapon(lua_State* L) {
    Entity e = entityOf(luaL_checkinteger(L, 1));
    uint32_t item = argInt(L, 2);
    int r = (g_env.drawWeapon && e.valid() && item) ? g_env.drawWeapon(e, item) : -2;
    lua_pushboolean(L, r > 0);
    if (r > 0) return 1;
    lua_pushstring(L, r == 0 ? "not carried" : r == -1 ? "refused" : "not allowed");
    return 2;
}
// RemoveAllPedWeapons(ped): true once the game was asked to take every weapon but the hands out (or there was none);
// false and why otherwise ("refused", "not allowed").
int h_remove_all_weapons(lua_State* L) {
    Entity e = entityOf(luaL_checkinteger(L, 1));
    int r = (g_env.removeWeapon && e.valid()) ? g_env.removeWeapon(e, 0) : -2;
    lua_pushboolean(L, r >= 0);
    if (r >= 0) return 1;
    lua_pushstring(L, r == -1 ? "refused" : "not allowed");
    return 2;
}
// CreateWorldMarker(type, x, y, z, rotx, roty, rotz, scalex, scaley, scalez, colour, alpha): a handle (1, 2, ...) of a
// marker the game draws in the world until DeleteWorldMarker(handle) or the resource stops; or false and a reason
// ("unsupported", "not ready", "bad argument", "too many", "refused"). type: marker type hash or name; colour: the
// name of a game colour or its hash; rotation in degrees; alpha 0..255 (default 255).
constexpr size_t kMaxMarkersPerResource = 32;
constexpr size_t kMaxMarkersAll = 48;  // the game allows 64, shared with its own races
bool markerNumber(lua_State* L, int i, double lo, double hi, double def, bool optional, float& out) {
    if (optional && lua_isnoneornil(L, i)) { out = static_cast<float>(def); return true; }
    int ok = 0;
    double v = lua_tonumberx(L, i, &ok);
    if (!ok || !std::isfinite(v) || v < lo || v > hi) return false;
    out = static_cast<float>(v);
    return true;
}
int markerFail(lua_State* L, const char* why) {
    lua_pushboolean(L, 0);
    lua_pushstring(L, why);
    return 2;
}
int h_create_world_marker(lua_State* L) {
    if (!g_env.createMarker || !g_env.removeMarker) return markerFail(L, "unsupported");
    Vm* vm = vmOf(L);
    size_t all = 0;
    for (auto& v : g_vms) all += v->markers.size();
    if (vm->markers.size() >= kMaxMarkersPerResource || all >= kMaxMarkersAll) return markerFail(L, "too many");
    const int tt = lua_type(L, 1);
    if (tt != LUA_TNUMBER && tt != LUA_TSTRING) return markerFail(L, "bad argument");
    Env::WorldMarkerSpec m{};
    m.type = argInt(L, 1);
    if (m.type == 0) return markerFail(L, "bad argument");
    float v[9];
    constexpr double kPos = 100000.0;
    for (int k = 0; k < 3; k++)
        if (!markerNumber(L, 2 + k, -kPos, kPos, 0, false, v[k])) return markerFail(L, "bad argument");
    for (int k = 0; k < 3; k++)
        if (!markerNumber(L, 5 + k, -100000.0, 100000.0, 0, true, v[3 + k])) return markerFail(L, "bad argument");
    for (int k = 0; k < 3; k++)
        if (!markerNumber(L, 8 + k, 0.01, 500.0, 1.0, true, v[6 + k])) return markerFail(L, "bad argument");
    float alpha = 255.0f;
    if (!markerNumber(L, 12, 0.0, 255.0, 255.0, true, alpha)) return markerFail(L, "bad argument");
    const int ct = lua_type(L, 11);
    m.colour = ct == LUA_TNUMBER || ct == LUA_TSTRING ? argInt(L, 11) : joaat("COLOR_RED");
    if (m.colour == 0) return markerFail(L, "bad argument");
    for (int k = 0; k < 3; k++) {
        m.pos[k] = v[k];
        m.rot[k] = v[3 + k] * 0.017453292519943295f;  // degrees in, radians to the game
        m.scale[k] = v[6 + k];
    }
    m.opacity = alpha / 255.0f;
    const int id = g_env.createMarker(m);
    if (id < 0) return markerFail(L, id == -2 ? "not ready" : "refused");
    const int handle = vm->nextMarker++;
    vm->markers[handle] = id;
    lua_pushinteger(L, handle);
    return 1;
}
// DeleteWorldMarker(handle): true when it was this resource's and is gone.
int h_delete_world_marker(lua_State* L) {
    Vm* vm = vmOf(L);
    int ok = 0;
    lua_Integer handle = lua_tointegerx(L, 1, &ok);
    auto it = ok ? vm->markers.find(static_cast<int>(handle)) : vm->markers.end();
    if (it == vm->markers.end() || !g_env.removeMarker) {
        lua_pushboolean(L, 0);
        return 1;
    }
    const int id = it->second;
    vm->markers.erase(it);
    lua_pushboolean(L, g_env.removeMarker(id) ? 1 : 0);
    return 1;
}
// SetPlayerModel(player, model): true once asked. The game's own SET_PLAYER_MODEL does nothing in free roam (it
// queues a request nothing applies), so vimp.cpp does what works: a new ped of the model, and control moved to it.
int h_set_player_model(lua_State* L) {
    uint64_t model = argHash(L, 1);
    lua_pushboolean(L, g_env.askPlayerModel && model && g_env.askPlayerModel(model) == 1);
    return 1;
}
// 0 none asked yet, 1 being made, 2 done, -1 the last one failed.
int h_player_model_state(lua_State* L) {
    lua_pushinteger(L, g_env.playerModelState ? g_env.playerModelState() : 0);
    return 1;
}
int h_set_outfit_piece(lua_State* L) {
    const lua_Integer hash = luaL_checkinteger(L, 1);
    const lua_Integer variant = luaL_optinteger(L, 2, 0);
    luaL_argcheck(L, hash > 0 && hash <= UINT32_MAX, 1, "expected nonzero uint32");
    luaL_argcheck(L, variant >= 0 && variant <= UINT32_MAX, 2, "expected uint32");
    luaL_checktype(L, 3, LUA_TBOOLEAN);
    const char* reason = g_env.setOutfitPiece
        ? g_env.setOutfitPiece(static_cast<uint32_t>(hash), static_cast<uint32_t>(variant), lua_toboolean(L, 3) != 0)
        : "not available";
    lua_pushboolean(L, !reason);
    if (!reason) return 1;
    lua_pushstring(L, reason);
    return 2;
}
// RebuildPlayerOutfit(): true once the build started, or false and why.
int h_rebuild_outfit(lua_State* L) {
    const char* reason = g_env.rebuildOutfit ? g_env.rebuildOutfit() : "not available";
    lua_pushboolean(L, !reason);
    if (!reason) return 1;
    lua_pushstring(L, reason);
    return 2;
}
int h_replace_outfit_item(lua_State* L) {
    const lua_Integer hash = luaL_checkinteger(L, 1);
    const lua_Integer variant = luaL_optinteger(L, 2, 0);
    luaL_argcheck(L, hash > 0 && hash <= UINT32_MAX, 1, "expected nonzero uint32");
    luaL_argcheck(L, variant >= 0 && variant <= UINT32_MAX, 2, "expected uint32");
    const char* reason = g_env.replaceOutfitItem
        ? g_env.replaceOutfitItem(static_cast<uint32_t>(hash), static_cast<uint32_t>(variant))
        : "not available";
    lua_pushboolean(L, !reason);
    if (!reason) return 1;
    lua_pushstring(L, reason);
    return 2;
}
// SetPlayerOutfit({item, ...} [, {variant, ...}]): each an item hash, a number or "0x..." text; at most 64 (outfit.h's
// kMax). The variant at the same place is the style that item is worn in; none, or 0: its plain style.
int h_set_player_outfit(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    const bool styled = lua_istable(L, 2);
    std::vector<uint32_t> items, variants;
    const lua_Integer n = static_cast<lua_Integer>(lua_rawlen(L, 1));
    for (lua_Integer i = 1; i <= n && items.size() < 64; ++i) {
        lua_rawgeti(L, 1, i);
        uint32_t h = 0;
        if (lua_isinteger(L, -1)) h = static_cast<uint32_t>(lua_tointeger(L, -1));
        else if (lua_type(L, -1) == LUA_TSTRING) h = static_cast<uint32_t>(std::strtoull(lua_tostring(L, -1), nullptr, 0));
        else if (lua_isnumber(L, -1)) h = static_cast<uint32_t>(static_cast<int64_t>(lua_tonumber(L, -1)));
        lua_pop(L, 1);
        if (!h) continue;
        items.push_back(h);
        if (!styled) continue;
        lua_rawgeti(L, 2, i);
        uint32_t v = 0;
        if (lua_isinteger(L, -1)) v = static_cast<uint32_t>(lua_tointeger(L, -1));
        else if (lua_isnumber(L, -1)) v = static_cast<uint32_t>(static_cast<int64_t>(lua_tonumber(L, -1)));
        lua_pop(L, 1);
        variants.push_back(v);
    }
    const int r = g_env.setOutfit ? g_env.setOutfit(items, variants) : -1;
    lua_pushboolean(L, r == 1);
    if (r == 1) return 1;
    lua_pushstring(L, r == 0 ? "refused" : "not available");
    return 2;
}
int pushOutfit(lua_State* L, const std::vector<std::array<uint32_t, 3>>& rows, bool components) {
    lua_newtable(L);
    lua_Integer i = 0;
    for (const auto& it : rows) {
        lua_createtable(L, 0, 3);
        lua_pushinteger(L, static_cast<lua_Integer>(it[0]));
        lua_setfield(L, -2, "hash");
        if (!components) {
            lua_pushinteger(L, static_cast<lua_Integer>(it[1]));
            lua_setfield(L, -2, "variant");
        }
        lua_pushinteger(L, static_cast<lua_Integer>(it[2]));
        lua_setfield(L, -2, "category");
        lua_rawseti(L, -2, ++i);
    }
    return 1;
}
int h_get_player_outfit(lua_State* L) {
    if (g_env.myOutfit) return pushOutfit(L, g_env.myOutfit(), false);
    lua_newtable(L);
    return 1;
}

template <bool Components>
int readOutfit(lua_State* L) {
    std::vector<std::array<uint32_t, 3>> rows;
    const char* why = g_env.readOutfit ? g_env.readOutfit(Components, rows) : "unavailable";
    if (!why) return pushOutfit(L, rows, Components);
    lua_pushnil(L);
    lua_pushstring(L, why);
    return 2;
}

int h_get_player_outfit_refs(lua_State* L) {
    std::string token;
    const char* why = g_env.captureOutfitRefs ? g_env.captureOutfitRefs(token) : "not available";
    if (why || token.empty()) {
        lua_pushnil(L);
        lua_pushstring(L, why ? why : "capture failed");
        return 2;
    }
    lua_pushlstring(L, token.data(), token.size());
    return 1;
}
// true once the outfit is loading, or false and why.
int h_set_player_outfit_refs(lua_State* L) {
    size_t n = 0;
    const char* s = lua_type(L, 1) == LUA_TSTRING ? lua_tolstring(L, 1, &n) : nullptr;
    const char* why = !s ? "not a snapshot" : g_env.wearOutfitRefs ? g_env.wearOutfitRefs(std::string(s, n)) : "not available";
    lua_pushboolean(L, why == nullptr);
    if (!why) return 1;
    lua_pushstring(L, why);
    return 2;
}
int h_player_outfit_refs_state(lua_State* L) {
    lua_pushinteger(L, g_env.outfitRefsState ? g_env.outfitRefsState() : 0);
    return 1;
}
// true, or false and why.
int bodyResult(lua_State* L, const char* reason) {
    lua_pushboolean(L, !reason);
    if (!reason) return 1;
    lua_pushstring(L, reason);
    return 2;
}
// The local player only. Lua receives bone indices and a scan generation, never pointers.
int h_scan_bones(lua_State* L) {
    using namespace bonepreview;
    luaL_checktype(L, 1, LUA_TTABLE);
    if (lua_rawlen(L, 1) > maxTags) return luaL_error(L, "too many bone tags");
    auto* scan = static_cast<Scan*>(lua_newuserdatauv(L, sizeof(Scan), 0));
    scan->tagCount = static_cast<int>(lua_rawlen(L, 1));
    for (int i = 0; i < scan->tagCount; ++i) {
        lua_rawgeti(L, 1, i+1);
        auto tag = luaL_checkinteger(L, -1);
        if (tag < INT32_MIN || tag > UINT32_MAX) return luaL_error(L, "invalid bone tag");
        scan->tags[i] = static_cast<uint32_t>(tag);
        lua_pop(L, 1);
    }
    unsigned token = g_env.scanBones ? g_env.scanBones(vmOf(L)->name, *scan) : 0;
    if (!token) return 0;
    lua_pushinteger(L, token);
    lua_newtable(L);
    for (int i = 0; i < scan->count; ++i) {
        const auto& b = scan->bones[i];
        if (b.slot < 0) continue;
        lua_createtable(L, 9, 0);
        lua_pushinteger(L, b.parent); lua_rawseti(L, -2, 1);
        lua_pushinteger(L, b.slot); lua_rawseti(L, -2, 2);
        for (int j = 0; j < 3; ++j) { lua_pushnumber(L, b.position[j]); lua_rawseti(L, -2, j+3); }
        for (int j = 0; j < 4; ++j) { lua_pushnumber(L, b.rotation[j]); lua_rawseti(L, -2, j+6); }
        lua_rawseti(L, -2, i);
    }
    lua_newtable(L);
    for (int i = 0; i < scan->tagCount; ++i) {
        lua_pushinteger(L, scan->indices[i]); lua_rawseti(L, -2, i+1);
    }
    return 3;
}
int h_preview_bones(lua_State* L) {
    auto token = luaL_checkinteger(L, 1);
    luaL_checktype(L, 2, LUA_TTABLE);
    if (token <= 0 || token > UINT32_MAX || lua_rawlen(L, 2) > bonepreview::maxEdits) return 0;
    bonepreview::Batch batch{};
    batch.count = static_cast<int>(lua_rawlen(L, 2));
    for (int i = 0; i < batch.count; ++i) {
        lua_rawgeti(L, 2, i+1);
        luaL_checktype(L, -1, LUA_TTABLE);
        if (lua_rawlen(L, -1) != 11) return 0;
        auto& e = batch.rows[i];
        lua_rawgeti(L, -1, 1);
        auto bone = luaL_checkinteger(L, -1);
        if (bone <= 0 || bone >= bonepreview::maxBones) return 0;
        e.bone = static_cast<int>(bone);
        lua_pop(L, 1);
        for (int j = 0; j < 10; ++j) {
            lua_rawgeti(L, -1, j+2);
            float v = static_cast<float>(luaL_checknumber(L, -1));
            lua_pop(L, 1);
            if (j < 3) e.delta[j] = v;
            else if (j < 6) e.scale[j-3] = v;
            else e.rotation[j-6] = v;
        }
        lua_pop(L, 1);
    }
    unsigned frames = 0;
    if (!g_env.previewBones || !g_env.previewBones(vmOf(L)->name, static_cast<unsigned>(token), batch, frames)) return 0;
    lua_pushinteger(L, frames);
    return 1;
}
int h_clear_bones(lua_State* L) {
    if (g_env.clearBones) g_env.clearBones(vmOf(L)->name);
    return 0;
}
Entity bodyPed(lua_State* L) { return lua_isnumber(L, 1) ? entityOf(lua_tointeger(L, 1)) : Entity{}; }
// SetPedBodyShape(ped, { [id] = offset, ... }): an id is a uint32 or its hex text.
int h_set_ped_body_shape(lua_State* L) {
    const Entity e = bodyPed(L);
    if (!lua_istable(L, 2)) return bodyResult(L, "bad value");
    std::vector<bodyshape::Control> offsets;
    for (lua_pushnil(L); lua_next(L, 2); lua_pop(L, 1)) {
        bodyshape::Control c;
        const bodynames::Name* named = nullptr;
        if (lua_type(L, -2) == LUA_TSTRING) {
            named = bodynames::find(lua_tostring(L, -2));
            if (!named && !bodyshape::parseId(lua_tostring(L, -2), c.id)) return bodyResult(L, "bad control id");
        } else {
            int whole = 0;
            const lua_Integer id = lua_tointegerx(L, -2, &whole);
            if (!whole || id == 0 || id < INT32_MIN || id > UINT32_MAX) return bodyResult(L, "bad control id");
            c.id = static_cast<uint32_t>(id);
        }
        if (lua_type(L, -1) != LUA_TNUMBER) return bodyResult(L, "bad value");
        c.value = static_cast<float>(lua_tonumber(L, -1));
        std::vector<bodyshape::Control> some;
        if (named) bodynames::expand(*named, c.value, some);
        else some.push_back(c);
        for (const auto& one : some) {
            // A control named twice (by its name and by its id): the last one read counts.
            auto same = std::find_if(offsets.begin(), offsets.end(), [&](const bodyshape::Control& o) { return o.id == one.id; });
            if (same != offsets.end()) { same->value = one.value; continue; }
            if (offsets.size() >= bodyshape::kMaxControls) return bodyResult(L, "too many controls");
            offsets.push_back(one);
        }
    }
    return bodyResult(L, g_env.setBodyShape ? g_env.setBodyShape(e, offsets, vmOf(L)->name) : "unsupported");
}
void bodyIdText(lua_State* L, uint32_t id) {
    char text[9];
    std::snprintf(text, sizeof text, "%08x", id);
    lua_pushstring(L, text);
}
// { ["334633c1"] = offset, ... }, or nil when nothing is held on the ped.
int h_get_ped_body_shape(lua_State* L) {
    std::vector<bodyshape::Control> offsets;
    if (!g_env.bodyShape || !g_env.bodyShape(bodyPed(L), offsets)) return 0;
    lua_createtable(L, 0, static_cast<int>(offsets.size()));
    for (const auto& c : offsets) {
        bodyIdText(L, c.id);
        lua_pushnumber(L, c.value);
        lua_rawset(L, -3);
    }
    return 1;
}
// { { id = "334633c1", value = own }, ... }, or nil and why.
int h_get_ped_body_controls(lua_State* L) {
    std::vector<bodyshape::Control> own;
    const char* reason = g_env.bodyControls ? g_env.bodyControls(bodyPed(L), own) : "unsupported";
    if (reason) {
        lua_pushnil(L);
        lua_pushstring(L, reason);
        return 2;
    }
    lua_createtable(L, static_cast<int>(own.size()), 0);
    lua_Integer i = 0;
    for (const auto& c : own) {
        lua_createtable(L, 0, 2);
        bodyIdText(L, c.id);
        lua_setfield(L, -2, "id");
        lua_pushnumber(L, c.value);
        lua_setfield(L, -2, "value");
        bool less = false;
        if (const bodynames::Name* n = bodynames::of(c.id, less)) {
            lua_pushstring(L, n->key);
            lua_setfield(L, -2, "name");
            lua_pushboolean(L, less);
            lua_setfield(L, -2, "less");
        }
        lua_rawseti(L, -2, ++i);
    }
    return 1;
}
int h_set_ped_body_scale(lua_State* L) {
    if (lua_type(L, 2) != LUA_TNUMBER) return bodyResult(L, "bad value");
    const float scale = static_cast<float>(lua_tonumber(L, 2));
    return bodyResult(L, g_env.setBodyScale ? g_env.setBodyScale(bodyPed(L), scale, vmOf(L)->name) : "unsupported");
}
int h_reset_ped_body(lua_State* L) { return bodyResult(L, g_env.resetBody ? g_env.resetBody(bodyPed(L)) : "unsupported"); }
struct EntityLists {
    bool known = false;
    std::vector<Env::Networked> list;
    std::unordered_map<int, size_t> byHandle, byNet;
    std::unordered_map<int, std::vector<int>> pools;
} g_lists;

void forgetLists() {
    if (g_lists.known || !g_lists.pools.empty()) g_lists = {};
}

const EntityLists& networked() {
    if (!g_lists.known) {
        g_lists.known = true;
        if (g_env.networked) g_lists.list = g_env.networked();
        for (size_t i = 0; i < g_lists.list.size(); ++i) {
            g_lists.byHandle.emplace(handleOf(g_lists.list[i].entity), i);
            g_lists.byNet.emplace(g_lists.list[i].net, i);
        }
    }
    return g_lists;
}

const Env::Networked* networkedBy(const std::unordered_map<int, size_t>& by, lua_Integer key) {
    if (key <= 0 || key > INT32_MAX) return nullptr;
    auto f = by.find(static_cast<int>(key));
    return f == by.end() ? nullptr : &g_lists.list[f->second];
}

const std::vector<int>& poolHandles(int type) {
    auto f = g_lists.pools.find(type);
    if (f != g_lists.pools.end()) return f->second;
    std::vector<int> out;
    if (g_env.pool)
        for (const Entity& e : g_env.pool(type))
            if (int h = handleOf(e)) out.push_back(h);
    return g_lists.pools.emplace(type, std::move(out)).first->second;
}

// DELETE_ENTITY takes the reference by pointer (FiveM's Lua hides that).
// SetVimpEntityScreen(entity, nameHash, width, height[, flagA, flagB]): _SET_ENTITY_RENDER_TARGETS for one target. Read
// in the game's code (1.0.2.1, impl 0x143C24720): (entity, names[], -, a[], b[], count, flagA, flagB), each [] a script
// array (its element stride at +0x10, its elements from +0x28, 32 bits each); per target it keeps the name hash, the two
// numbers (the size), formats 28 and 29 and the flags. Here and not from Lua: the arrays are pointers.
int h_entity_screen(lua_State* L) {
    const Entity e = entityOf(luaL_checkinteger(L, 1));
    const uint32_t name = static_cast<uint32_t>(luaL_checkinteger(L, 2));
    const uint32_t a = static_cast<uint32_t>(luaL_checkinteger(L, 3)), b = static_cast<uint32_t>(luaL_checkinteger(L, 4));
    if (!e.valid() || a < 16 || a > 4096 || b < 16 || b > 4096) {
        lua_pushboolean(L, false);
        return 1;
    }
    struct alignas(16) ScriptArray {
        uint8_t head[0x28] = {};
        uint32_t data[4] = {};
    };
    ScriptArray names, as, bs;
    for (ScriptArray* s : {&names, &as, &bs}) *reinterpret_cast<uint32_t*>(s->head + 0x10) = 4;
    names.data[0] = name;
    as.data[0] = a;
    bs.data[0] = b;
    vimp::gamehost::detail::ScriptCells screen(0x1490BD4CB4A1F498ull);  // _SET_ENTITY_RENDER_TARGETS
    screen.push(e.a);
    screen.push(e.b);
    screen.push(reinterpret_cast<uint64_t>(&names));
    screen.push(0);
    screen.push(reinterpret_cast<uint64_t>(&as));
    screen.push(reinterpret_cast<uint64_t>(&bs));
    screen.push(1);
    screen.push(lua_toboolean(L, 5) ? 1 : 0);
    screen.push(lua_toboolean(L, 6) ? 1 : 0);
    lua_pushboolean(L, screen.finish() != nullptr);
    return 1;
}
int h_delete_entity(lua_State* L) {
    Entity e = entityOf(luaL_checkinteger(L, 1));
    if (!e.valid()) return 0;
    vimp::gamehost::detail::ScriptCells exists(0xD1F0E9882BD42914ull);  // DOES_ENTITY_EXIST: deleted already
    exists.push(e.a);
    exists.push(e.b);
    const uint64_t* there = exists.finish();
    if (!there || !(there[0] & 0xFF)) return 0;
    if (g_env.deletePed && g_env.deletePed(e)) return 0;
    vimp::gamehost::detail::ScriptCells claim(0xF7D1A79123E63D77ull);  // SET_ENTITY_AS_MISSION_ENTITY: the game deletes only its script's
    claim.push(e.a);
    claim.push(e.b);
    claim.push(1);
    claim.push(1);
    claim.finish();
    vimp::gamehost::detail::ScriptCells remove(0x42E65B68B32C7387ull);  // DELETE_ENTITY
    remove.push(reinterpret_cast<uint64_t>(&e));
    remove.finish();
    forgetLists();
    return 0;
}
int h_net_of(lua_State* L) {
    const auto* n = networkedBy(networked().byHandle, luaL_checkinteger(L, 1));
    lua_pushinteger(L, n ? n->net : 0);
    return 1;
}
int h_net_entity(lua_State* L) {
    const auto* n = networkedBy(networked().byNet, luaL_checkinteger(L, 1));
    lua_pushinteger(L, n ? handleOf(n->entity) : 0);
    return 1;
}
int h_net_owner(lua_State* L) {
    const auto* n = networkedBy(networked().byHandle, luaL_checkinteger(L, 1));
    if (n) lua_pushinteger(L, n->owner);
    else lua_pushnil(L);
    return 1;
}
int h_net_ask(lua_State* L) {
    const auto* n = networkedBy(networked().byHandle, luaL_checkinteger(L, 1));
    if (n && g_env.askControl) g_env.askControl(n->net);
    return 0;
}
int h_entity_pool(lua_State* L) {
    const std::vector<int>& handles = poolHandles(static_cast<int>(luaL_checkinteger(L, 1)));
    lua_createtable(L, static_cast<int>(handles.size()), 0);
    lua_Integer i = 0;
    for (int h : handles) {
        lua_pushinteger(L, h);
        lua_rawseti(L, -2, ++i);
    }
    return 1;
}
// Named wrapper also returns zero for an invalid entity.
int h_entity_model(lua_State* L) {
    Entity e = entityOf(luaL_checkinteger(L, 1));
    const auto model = vimp::gamehost::game_natives().entity_model({e.a, e.b});
    lua_pushinteger(L, static_cast<lua_Integer>(model));
    return 1;
}
// The joaat of the name of an entity's model (e.g. joaat("dinghy")), or nil if it cannot be read.
int h_entity_model_name_hash(lua_State* L) {
    Entity e = entityOf(luaL_checkinteger(L, 1));
    uint32_t h = (e.valid() && g_env.modelNameHash) ? g_env.modelNameHash(e) : 0;
    if (h) lua_pushinteger(L, static_cast<int32_t>(h));  // signed, as GetHashKey gives it
    else lua_pushnil(L);
    return 1;
}
// The vehicle models loaded now: an array of { key = <64-bit key>, nameHash = <joaat>, count = <vehicles> }.
int h_loaded_vehicle_models(lua_State* L) {
    lua_newtable(L);
    if (!g_env.loadedVehicleModels) return 1;
    lua_Integer i = 0;
    for (auto& m : g_env.loadedVehicleModels()) {
        lua_createtable(L, 0, 3);
        lua_pushinteger(L, static_cast<lua_Integer>(m.key));
        lua_setfield(L, -2, "key");
        lua_pushinteger(L, static_cast<int32_t>(m.nameHash));  // signed, as GetHashKey gives it
        lua_setfield(L, -2, "nameHash");
        lua_pushinteger(L, m.count);
        lua_setfield(L, -2, "count");
        lua_rawseti(L, -2, ++i);
    }
    return 1;
}
// GET_GROUND_Z_AND_NORMAL_FOR_3D_COORD from (x, y, z): the ground's height under it, or nil.
int h_ground_z(lua_State* L) {
    float z = 0;
    alignas(16) Vector3 normal{};  // the game writes it with an aligned store: 4, 8 or 12 bytes off it faults
    vimp::gamehost::detail::ScriptCells ground(0x9CE61954D5D63565ull);
    ground.push_vec3(static_cast<float>(luaL_checknumber(L, 1)), static_cast<float>(luaL_checknumber(L, 2)), static_cast<float>(luaL_checknumber(L, 3)));
    ground.push(reinterpret_cast<uint64_t>(&z));
    ground.push(reinterpret_cast<uint64_t>(&normal));
    const uint64_t* r = ground.finish();
    if (r && (r[0] & 0xFF)) lua_pushnumber(L, z);
    else lua_pushnil(L);
    return 1;
}

int h_key_mapping(lua_State* L) {
    std::string cmd = luaL_checkstring(L, 1), mapper = luaL_checkstring(L, 2), key = luaL_checkstring(L, 3);
    std::transform(mapper.begin(), mapper.end(), mapper.begin(), [](unsigned char c) { return static_cast<char>(tolower(c)); });
    if (mapper != "keyboard") return 0;  // pads and mice: not yet
    int vk = vkOf(key);
    if (!vk) {
        logLine("[" + vmOf(L)->name + "] RegisterKeyMapping: unknown key " + key + " for " + cmd);
        return 0;
    }
    // Keys the game layer or the host take for themselves, whatever a resource binds: the key does both. 13-12: the
    // staff panel on F6 also toggled VODKA's cursor lock, so every other panel left the cursor on screen once closed.
    struct Taken { int vk; const char* what; };
    static const Taken kTaken[] = {
        {VK_F5, "VODKA's on-foot mode"}, {VK_F6, "VODKA's cursor lock"},
        {VK_F7, "VODKA's first person"}, {VK_F8, "VODKA's vehicle camera"}, {VK_F9, "the layer's performance panel"},
        {VK_F10, "the layer's settings menu"}, {VK_OEM_3, "VI:MP's native console"},
    };
    for (const Taken& t : kTaken)
        if (t.vk == vk)
            logLine("[" + vmOf(L)->name + "] RegisterKeyMapping: " + key + " for " + cmd + " is also " + t.what +
                    " (the game layer gets it too): better another key");
    g_keys.push_back(KeyMap{cmd, vmOf(L)->name, vk, false, false});
    return 0;
}

int h_block_keys(lua_State* L) {
    vmOf(L)->blockKeys = lua_toboolean(L, 1) != 0;
    return 0;
}

bool gameFocused();
// FiveM's IsRawKey* functions (rawkeys.h): read once a frame by the tick, from a script's first ask on.
rawkeys::State g_raw;
bool g_rawFocused = false;  // whether keys counted at the latest tick
bool asyncHeld(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }

// raw_key(vk, ask, evenDisabled): ask 0 down, 1 pressed, 2 released, 3 up.
int h_raw_key(lua_State* L) {
    const int64_t vk = lua_isinteger(L, 1) ? lua_tointeger(L, 1) : 0;
    const lua_Integer a = luaL_checkinteger(L, 2);
    rawkeys::start(g_raw, g_rawFocused, asyncHeld);
    lua_pushboolean(L, a >= 0 && a <= 3 && rawkeys::ask(g_raw, vk, static_cast<rawkeys::Ask>(a), lua_toboolean(L, 3) != 0));
    return 1;
}

int h_raw_key_disable(lua_State* L) {
    const int64_t vk = lua_isinteger(L, 1) ? lua_tointeger(L, 1) : 0;
    rawkeys::start(g_raw, g_rawFocused, asyncHeld);
    lua_pushboolean(L, rawkeys::disable(g_raw, vk));
    return 1;
}

// GetGamepadButtons and GetGamepadAxes (VI:MP): the pad the host reads (XInput and SDL ones, merged), or none with no pad
// or the game not in front. Never blocked: a focused page can read it while blockGameInput hides the d-pad, A and B from
// every other reader.
std::optional<vimp::gamehost::input::GamepadState> readGamepad() {
    const bool front = nui::ingame() ? gameFocused() : gameFocused() || (nui::focused() && nui::helperFocused());
    return vimp::gamehost::input::Active::readGamepad(front);
}

int h_pad_buttons(lua_State* L) {
    if (const auto pad = readGamepad()) lua_pushinteger(L, pad->buttons);
    else lua_pushnil(L);
    return 1;
}

constexpr double stickAxis(std::int16_t value) {
    return value / (value < 0 ? 32768.0 : 32767.0);
}
static_assert(stickAxis(-32768) == -1.0 && stickAxis(0) == 0.0 && stickAxis(32767) == 1.0);

int h_pad_axes(lua_State* L) {
    const auto pad = readGamepad();
    if (!pad) {
        lua_pushnil(L);
        return 1;
    }
    lua_pushnumber(L, stickAxis(pad->thumbLX));
    lua_pushnumber(L, stickAxis(pad->thumbLY));
    lua_pushnumber(L, stickAxis(pad->thumbRX));
    lua_pushnumber(L, stickAxis(pad->thumbRY));
    return 4;
}

int h_block_mouse(lua_State* L) {
    vmOf(L)->blockMouse = lua_toboolean(L, 1) != 0;
    return 0;
}

int h_raw_keymap(lua_State* L) {
    int vk = static_cast<int>(luaL_checkinteger(L, 2));
    if (vk) g_keys.push_back(KeyMap{luaL_checkstring(L, 1), vmOf(L)->name, vk, true, false});
    return 0;
}

int h_movement_input(lua_State* L) {
    const auto vk = luaL_checkinteger(L, 1);
    const auto& name = vmOf(L)->name;
    keyheld::Motion sample{};
    for (const auto& k : g_keys) {
        if (k.raw && k.vk == vk && k.res == name) {
            sample = k.movement;
            break;
        }
    }
    lua_pushboolean(L, sample.held);
    lua_pushinteger(L, sample.tapMs);
    return 2;
}

// Only the local launcher's language tag, when available.
int h_launcher_language(lua_State* L) {
    char code[32];
    const DWORD n = GetEnvironmentVariableA("VIMP_LAUNCHER_LANGUAGE", code, sizeof code);
    if (!n || n >= sizeof code) return 0;
    for (DWORD i = 0; i < n; ++i) {
        const char c = code[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) continue;
        if (i && ((c >= '0' && c <= '9') || (c == '-' && i + 1 < n && code[i - 1] != '-'))) continue;
        return 0;
    }
    lua_pushlstring(L, code, n);
    return 1;
}

int h_kvp_get(lua_State* L) {
    Vm* vm = vmOf(L);
    const char* key = luaL_checkstring(L, 1);
    if (std::strncmp(key, resource_settings::kKvpPrefix, std::strlen(resource_settings::kKvpPrefix)) == 0)
        return luaL_error(L, "reserved setting storage key");
    auto f = vm->kvp.find(key);
    if (f == vm->kvp.end()) lua_pushnil(L);
    else lua_pushlstring(L, f->second.data(), f->second.size());
    return 1;
}

int h_kvp_set(lua_State* L) {
    Vm* vm = vmOf(L);
    const char* key = luaL_checkstring(L, 1);
    if (std::strncmp(key, resource_settings::kKvpPrefix, std::strlen(resource_settings::kKvpPrefix)) == 0)
        return luaL_error(L, "reserved setting storage key");
    if (lua_isnil(L, 2)) vm->kvp.erase(key);
    else vm->kvp[key] = luaL_checkstring(L, 2);
    vm->kvpDirty = true;
    return 0;
}

const char* registerSetting(lua_State* L, const char* name, size_t nameLen, const char* label, size_t labelLen) {
    Vm* vm = vmOf(L);
    const std::string key = settingPrefix(vm) + std::string(name, nameLen);
    const auto it = vm->kvp.find(key);
    bool value = lua_toboolean(L, 4) != 0;
    if (it != vm->kvp.end()) {
        if (it->second == "1") value = true;
        else if (it->second == "0") value = false;
        else return "invalid saved setting value";
    }
    return g_settings.add(vm->name, std::string(name, nameLen), std::string(label, labelLen), value);
}

int l_register_setting(lua_State* L) {
    size_t nameLen = 0, labelLen = 0, kindLen = 0;
    luaL_checktype(L, 1, LUA_TSTRING);
    luaL_checktype(L, 2, LUA_TSTRING);
    luaL_checktype(L, 3, LUA_TSTRING);
    luaL_checktype(L, 4, LUA_TBOOLEAN);
    const char* name = lua_tolstring(L, 1, &nameLen);
    const char* label = lua_tolstring(L, 2, &labelLen);
    const char* kind = lua_tolstring(L, 3, &kindLen);
    if (!nameLen || nameLen > 48) return luaL_argerror(L, 1, "expected 1 to 48 ASCII letters, digits, _ or -");
    for (size_t i = 0; i < nameLen; ++i) {
        const char c = name[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return luaL_argerror(L, 1, "expected ASCII letters, digits, _ or -");
    }
    wchar_t wideLabel[64];
    WORD types[64];
    if (!labelLen || labelLen > 64)
        return luaL_argerror(L, 2, "expected 1 to 64 bytes of UTF-8 text");
    const int wideLen = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, label, static_cast<int>(labelLen), wideLabel, 64);
    if (!wideLen || !GetStringTypeW(CT_CTYPE1, wideLabel, wideLen, types))
        return luaL_argerror(L, 2, "expected 1 to 64 bytes of UTF-8 text");
    for (int i = 0; i < wideLen; ++i) {
        const wchar_t c = wideLabel[i];
        if ((types[i] & C1_CNTRL) || (c >= 0x200b && c <= 0x200f) || (c >= 0x2028 && c <= 0x202e) ||
            (c >= 0x2066 && c <= 0x2069) || c == 0xfeff)
            return luaL_argerror(L, 2, "control characters are not allowed");
    }
    if (kindLen != 7 || std::memcmp(kind, "boolean", 7) != 0)
        return luaL_argerror(L, 3, "only boolean is supported");
    const char* error = registerSetting(L, name, nameLen, label, labelLen);
    if (error) return luaL_error(L, "%s", error);
    return 0;
}

int l_get_setting(lua_State* L) {
    size_t len = 0;
    luaL_checktype(L, 1, LUA_TSTRING);
    const char* name = lua_tolstring(L, 1, &len);
    bool value = false;
    if (!g_settings.value(vmOf(L)->name, std::string(name, len), value))
        return luaL_error(L, "setting is not registered");
    lua_pushboolean(L, value);
    return 1;
}

int h_rt_ref(lua_State* L) {
    const std::string kind = luaL_checkstring(L, 1), res = luaL_checkstring(L, 2), id = luaL_checkstring(L, 3);
    if (kind != "js" && kind != "cs") return luaL_error(L, "no %s scripts run in the game", kind.c_str());
    const std::string src = lua_isnoneornil(L, 4) ? std::string() : std::string(luaL_tolstring(L, 4, nullptr));
    size_t n = 0;
    const char* p = luaL_optlstring(L, 5, "", &n);
    std::string out;
    const bool ok = kind == "js" ? js::ref(res, id, src, std::string(p, n), out) : cs::ref(res, id, src, std::string(p, n), out);
    if (!ok) return luaL_error(L, "%s", out.c_str());
    lua_pushlstring(L, out.data(), out.size());
    return 1;
}

bool runtimeLua(const std::string& res, const std::string& op, const std::string& a, const std::string& b, const std::string& payload,
                std::string& out) {
    Vm* vm = findVm(res);
    if (!vm || (!vm->js && !vm->cs)) {
        out = "no JavaScript or C# resource " + res;
        return false;
    }
    lua_State* L = vm->L;
    const int top = lua_gettop(L);
    lua_getglobal(L, "__vimp_rt_in");
    lua_pushlstring(L, op.data(), op.size());
    lua_pushlstring(L, a.data(), a.size());
    lua_pushlstring(L, b.data(), b.size());
    lua_pushlstring(L, payload.data(), payload.size());
    const bool ok = lua_pcall(L, 4, 1, 0) == LUA_OK;
    size_t n = 0;
    const char* r = lua_tolstring(L, -1, &n);
    out.assign(r ? r : (ok ? "" : "?"), r ? n : (ok ? 0 : 1));
    lua_settop(L, top);
    return ok;
}

bool isJsFile(const std::string& path) { return path.size() > 3 && _stricmp(path.c_str() + path.size() - 3, ".js") == 0; }
bool isCsFile(const std::string& path) { return path.size() > 8 && _stricmp(path.c_str() + path.size() - 8, ".net.dll") == 0; }

bool csFile(const std::string& res, const std::string& name, std::string& out) {
    auto r = g_files.find(res);
    if (r == g_files.end()) return false;
    auto f = r->second.find(name);
    if (f == r->second.end()) {
        const size_t slash = name.find_last_of("/\\");
        const std::string base = slash == std::string::npos ? name : name.substr(slash + 1);
        f = std::find_if(r->second.begin(), r->second.end(), [&](const auto& kv) {
            const size_t s = kv.first.find_last_of("/\\");
            return _stricmp((s == std::string::npos ? kv.first : kv.first.substr(s + 1)).c_str(), base.c_str()) == 0;
        });
        if (f == r->second.end()) return false;
    }
    out = f->second;
    return true;
}

void stopResource(const std::string& name);

// onOwnPage.
std::string g_ownPage;
void (*g_ownPageCalled)(const std::string&, const std::string&) = nullptr;

// Shows the loading screen's page (loadscreen.h): from the launcher's folder as the game starts, or as its resource
// starts when the player came without it.
void openLoadscreen(const std::string& res, const std::string& page, const std::map<std::string, std::string>& files,
                    bool manual, const std::string& message, const char* how) {
    nui::page(res, page, files);
    if (!message.empty()) nui::message(res, message);
    g_ls.res = res;
    g_ls.manual = manual;
    g_ls.up = true;
    g_ls.openedAt = GetTickCount64();
    logLine("loadscreen: " + res + " (" + page + ", " + std::to_string(files.size()) + " files) shows, " + how +
            (manual ? "; its script closes it" : "; it closes once the player is in"));
}

bool startResource(const std::string& name, const std::vector<std::string>& scriptsList) {
    if (!script_guard::validResourceName(name)) return false;
    // A START of a resource that runs replaces it (the server's restart): the old state is closed
    // first, with its threads, handlers, commands and key mappings, and the new files run.
    if (findVm(name)) stopResource(name);
    logLine("scripts: starting " + name);
    nui::ResourceStartup nuiStartup(name);
    // Its page first (the prelude asks whether there is one), so that what its scripts send it waits in line.
    {
        auto& files = g_files[name];
        // The server's loading screen: the page the launcher brought stays (it is the same resource); without it, the
        // page shows now, unless it was already closed in this game.
        bool lsShown = false;
        auto ls = files.find(kLoadscreenFile);
        if (ls != files.end()) {
            std::string page;
            bool manual = false;
            if (!loadscreen::parseMarker(ls->second, page, manual)) {
                logLine("scripts: " + name + ": loadscreen refused");
            } else if (g_ls.up && g_ls.res == name) {
                g_ls.manual = manual;
                lsShown = true;
                logLine("loadscreen: " + name + " started; its page stays");
            } else if (!g_ls.up && !g_ls.done) {
                openLoadscreen(name, page, files, manual, std::string(), "as its resource started (no folder from the launcher)");
                lsShown = true;
            }
        }
        auto pg = files.find(kUiPageFile);
        if (pg != files.end() && !lsShown) {
            std::string page = script_guard::normalizedPagePath(pg->second);
            if (script_guard::validResourceFile(page)) nui::page(name, page, files);
            else logLine("scripts: " + name + ": ui_page refused");
        }
        // Its map files: placed by distance from now on (vimp.cpp), until it stops.
        auto mp = files.find(kMapsFile);
        if (mp != files.end() && g_env.mapLoad) {
            const std::string& list = mp->second;
            size_t at = 0;
            int n = 0;
            while (at < list.size() && n < 64) {
                size_t nl = list.find('\n', at);
                std::string path = list.substr(at, nl == std::string::npos ? std::string::npos : nl - at);
                at = nl == std::string::npos ? list.size() : nl + 1;
                while (!path.empty() && (path.back() == '\r' || path.back() == ' ')) path.pop_back();
                if (path.empty()) continue;
                ++n;
                auto f = files.find(path);
                std::string why;
                if (!script_guard::validResourceFile(path) || f == files.end())
                    logLine("scripts: " + name + ": map " + path + " is not among its files");
                else if (!g_env.mapLoad(name, path, f->second, &why))
                    logLine("scripts: " + name + ": map " + path + " left out: " + why);
            }
        }
    }
    auto vm = std::make_unique<Vm>();
    vm->name = name;
    lua_State* L = luaL_newstate();
    vm->L = L;
    Vm* raw = vm.get();
    script_sandbox::open(L);
    // msgpack, json
    lua_newtable(L);
    lua_pushcfunction(L, l_pack); lua_setfield(L, -2, "pack");
    lua_pushcfunction(L, l_unpack); lua_setfield(L, -2, "unpack");
    lua_pushcfunction(L, l_pack_args); lua_setfield(L, -2, "pack_args");
    lua_pushcfunction(L, l_unpack_args); lua_setfield(L, -2, "unpack_args");
    lua_setglobal(L, "msgpack");
    lua_newtable(L);
    lua_pushcfunction(L, l_json_encode); lua_setfield(L, -2, "encode");
    lua_pushcfunction(L, l_json_decode); lua_setfield(L, -2, "decode");
    lua_setglobal(L, "json");
    // __host
    const std::pair<const char*, lua_CFunction> fns[] = {
        {"resource_name", h_resource_name}, {"is_server", h_is_server}, {"now", h_now}, {"server_time", h_server_time}, {"print", h_print},
        {"error", h_error}, {"trigger_local", h_trigger_local}, {"trigger_server", h_trigger_server},
        {"cancel_event", h_cancel_event}, {"was_canceled", h_was_canceled},
        {"trigger_server_latent", h_trigger_server_latent},
        {"call_export", h_call_export}, {"call_ref", h_call_ref}, {"register_command", h_register_command},
        {"next_callback_id", h_next_callback_id},
        {"execute", h_execute}, {"get_convar", h_get_convar}, {"set_convar", h_set_convar},
        {"state_get", h_state_get}, {"state_set", h_state_set}, {"players", h_players},
        {"player_name", h_player_name}, {"player_ped", h_player_ped}, {"native", h_native},
        {"net_of", h_net_of}, {"net_entity", h_net_entity}, {"net_owner", h_net_owner}, {"net_ask", h_net_ask},
        {"entity_pool", h_entity_pool},
        {"load_file", h_load_file}, {"resource_state", h_resource_state}, {"resource_path", h_resource_path},
        {"resources", h_resources}, {"joaat", h_joaat}, {"my_server_id", h_my_server_id},
        {"discord_presence", h_discord_presence},
        {"server_endpoint", h_server_endpoint}, {"game_build", h_game_build},
        {"voice", h_voice}, {"voice_ptt", h_voice_ptt}, {"voice_talking", h_voice_talking}, {"voice_state", h_voice_state},
        {"key_mapping", h_key_mapping}, {"raw_keymap", h_raw_keymap},
        {"raw_key", h_raw_key}, {"raw_key_disable", h_raw_key_disable}, {"block_keys", h_block_keys},
        {"pad_buttons", h_pad_buttons}, {"pad_axes", h_pad_axes},
        {"movement_input", h_movement_input}, {"launcher_language", h_launcher_language},
        {"block_mouse", h_block_mouse}, {"kvp_get", h_kvp_get}, {"kvp_set", h_kvp_set},
        {"loadscreen_message", h_loadscreen_message}, {"loadscreen_close", h_loadscreen_close}, {"loadscreen_up", h_loadscreen_up},
        {"nui_message", h_nui_message}, {"nui_focus", h_nui_focus}, {"nui_zindex", h_nui_zindex}, {"nui_keep_input", h_nui_keep_input},
        {"nui_is_focused", h_nui_is_focused}, {"nui_is_keeping_input", h_nui_is_keeping_input},
        {"nui_cursor_pos", h_nui_cursor_pos}, {"nui_set_cursor", h_nui_set_cursor}, {"nui_reply", h_nui_reply},
        {"nui_raw_route", h_nui_raw_route},
        {"set_outfit_piece", h_set_outfit_piece},
        {"rebuild_outfit", h_rebuild_outfit},
        {"replace_outfit_item", h_replace_outfit_item}, {"get_player_outfit_refs", h_get_player_outfit_refs},
        {"set_player_outfit_refs", h_set_player_outfit_refs}, {"player_outfit_refs_state", h_player_outfit_refs_state},
        {"scan_player_bones", h_scan_bones}, {"preview_player_bones", h_preview_bones}, {"clear_player_bones", h_clear_bones},
        {"set_ped_body_shape", h_set_ped_body_shape}, {"get_ped_body_shape", h_get_ped_body_shape},
        {"get_ped_body_controls", h_get_ped_body_controls}, {"set_ped_body_scale", h_set_ped_body_scale},
        {"reset_ped_body", h_reset_ped_body},
        {"vehicle_plate", h_vehicle_plate}, {"set_vehicle_plate", h_set_vehicle_plate},
        {"vehicle_sign", h_vehicle_sign},
        {"nui_has_page", h_nui_has_page}, {"screenshot", h_screenshot}, {"spawn_ped", h_spawn_ped}, {"play_ped_anim", h_play_ped_anim}, {"spawn_vehicle", h_spawn_vehicle}, {"give_weapon", h_give_weapon}, {"remove_weapon", h_remove_weapon}, {"draw_weapon", h_draw_weapon}, {"remove_all_weapons", h_remove_all_weapons}, {"create_world_marker", h_create_world_marker}, {"delete_world_marker", h_delete_world_marker}, {"set_player_outfit", h_set_player_outfit}, {"get_player_outfit", h_get_player_outfit},
        {"get_player_outfit_now", readOutfit<false>}, {"get_player_outfit_components", readOutfit<true>}, {"spawn_result", h_spawn_result}, {"spawn_object", h_spawn_object}, {"object_result", h_object_result}, {"model_key", h_model_key},
        {"delete_entity", h_delete_entity}, {"entity_screen", h_entity_screen}, {"pause_menu", h_pause_menu}, {"press_phone", h_press_phone}, {"phone_pose", h_phone_pose}, {"press_game_key", h_press_game_key}, {"page_texture", h_page_texture}, {"dui_create", h_dui_create}, {"dui_destroy", h_dui_destroy}, {"dui_available", h_dui_available}, {"dui_url", h_dui_url}, {"dui_message", h_dui_message}, {"dui_mouse", h_dui_mouse}, {"dui_texture", h_dui_texture}, {"dui_texture_clear", h_dui_texture_clear}, {"page_texture_copies", h_page_texture_copies}, {"page_texture_info", h_page_texture_info}, {"page_texture_pause", h_page_texture_pause}, {"page_texture_clear", h_page_texture_clear}, {"block_pause", h_block_pause}, {"open_frontend", h_open_frontend}, {"ground_z", h_ground_z}, {"entity_model", h_entity_model}, {"entity_model_name_hash", h_entity_model_name_hash},
        {"loaded_vehicle_models", h_loaded_vehicle_models},
        {"colshape_create", h_colshape_create}, {"colshape_delete", h_colshape_delete}, {"colshape_kind", h_colshape_kind},
        {"colshape_data", h_colshape_data}, {"colshape_contains", h_colshape_contains}, {"colshape_detect", h_colshape_detect},
        {"colshape_detects", h_colshape_detects}, {"entities_near", h_entities_near},
        {"game_event_registered", h_game_event_registered},
        {"set_player_model", h_set_player_model}, {"player_model_state", h_player_model_state}, {"rt_ref", h_rt_ref},
        {"prof_on", h_prof_on}, {"prof_enter", h_prof_enter}, {"prof_leave", h_prof_leave}, {"prof_exit", h_prof_exit},
        {"fn_where", h_fn_where},
        {"voice_active", h_voice_active},
    };
    lua_newtable(L);
    for (auto& f : fns) {
        lua_pushlightuserdata(L, raw);
        lua_pushcclosure(L, f.second, 1);
        lua_setfield(L, -2, f.first);
    }
    lua_pushvalue(L, -1);
    int hostRef = luaL_ref(L, LUA_REGISTRYINDEX);  // the prelude takes __host away; the second layer gets it again
    lua_setglobal(L, "__host");
    if (luaL_loadbuffer(L, kPreludeLua, strlen(kPreludeLua), "@vimp/prelude.lua") != LUA_OK || lua_pcall(L, 0, 0, 0) != LUA_OK) {
        reportError(name, std::string("prelude: ") + (lua_tostring(L, -1) ? lua_tostring(L, -1) : "?"));
        lua_close(L);
        return false;
    }
    lua_rawgeti(L, LUA_REGISTRYINDEX, hostRef);
    lua_setglobal(L, "__host");
    if (luaL_loadbuffer(L, kPreludeCompatLua, strlen(kPreludeCompatLua), "@vimp/prelude_compat.lua") != LUA_OK || lua_pcall(L, 0, 0, 0) != LUA_OK) {
        reportError(name, std::string("prelude_compat: ") + (lua_tostring(L, -1) ? lua_tostring(L, -1) : "?"));
        lua_close(L);
        return false;
    }
    const bool hasJs = std::any_of(scriptsList.begin(), scriptsList.end(), isJsFile);
    const bool hasCs = std::any_of(scriptsList.begin(), scriptsList.end(), isCsFile);
    if (hasJs && !js::ready()) logLine("scripts: " + name + ": its JavaScript files are left out (JavaScript is off here)");
    const bool csHere = hasCs && cs::ready();
    if (hasCs && !csHere) logLine("scripts: " + name + ": its C# assemblies are left out (C# does not run here)");
    if ((hasJs && js::ready()) || csHere) {
        lua_rawgeti(L, LUA_REGISTRYINDEX, hostRef);
        lua_setglobal(L, "__host");
        if (luaL_loadbuffer(L, kPreludeRuntimesLua, strlen(kPreludeRuntimesLua), "@vimp/prelude_runtimes.lua") != LUA_OK ||
            lua_pcall(L, 0, 0, 0) != LUA_OK) {
            reportError(name, std::string("prelude_runtimes: ") + (lua_tostring(L, -1) ? lua_tostring(L, -1) : "?"));
            lua_pop(L, 1);
            lua_pushnil(L);
            lua_setglobal(L, "__host");
        } else {
            raw->js = hasJs && js::ready();
            raw->cs = csHere;
        }
    }
    luaL_unref(L, LUA_REGISTRYINDEX, hostRef);
    lua_pushlightuserdata(L, raw);
    lua_pushcclosure(L, l_blip_custom_name, 1);
    lua_setglobal(L, "SetBlipCustomName");
    lua_pushcfunction(L, l_action_label_text);
    lua_setglobal(L, "SetPlayerActionLabelText");
    lua_pushcfunction(L, l_insert_list_menu_item_text);
    lua_setglobal(L, "InsertListMenuItemText");
    lua_pushcfunction(L, l_get_action_input);
    lua_setglobal(L, "GetPlayerActionInput");
    lua_pushlightuserdata(L, raw);
    lua_pushcclosure(L, l_set_action_input, 1);
    lua_setglobal(L, "SetPlayerActionInput");
    lua_pushlightuserdata(L, raw);
    lua_pushcclosure(L, l_set_actions_by_name_hidden, 1);
    lua_setglobal(L, "SetPlayerActionsByNameHidden");
    lua_pushlightuserdata(L, raw);
    lua_pushcclosure(L, l_blip_description, 1);
    lua_setglobal(L, "SetBlipDescription");
    lua_pushlightuserdata(L, raw);
    lua_pushcclosure(L, l_blip_scale, 1);
    lua_setglobal(L, "SetBlipIconScale");
    lua_pushlightuserdata(L, raw);
    lua_pushcclosure(L, l_blip_legend, 1);
    lua_setglobal(L, "SetBlipInLegend");
    using map_categories::Action;
    const std::pair<const char*, Action> mapActions[] = {
        {"CreateMapCategory", Action::Tab}, {"CreateMapGroup", Action::Group},
        {"SetMapCategoryIcon", Action::Icon}, {"SetMapCategoryHighlighted", Action::Highlight},
        {"SetMapCategoryIconColor", Action::IconColor}, {"SetMapCategoryHighlightColor", Action::HighlightColor},
        {"AddMapHeading", Action::Heading}, {"SetBlipMapGroup", Action::Assign},
        {"SetMapCategoryVisible", Action::Visibility}, {"RemoveMapCategory", Action::Remove}
    };
    for (auto& action : mapActions) {
        lua_pushlightuserdata(L, raw);
        lua_pushinteger(L, static_cast<int>(action.second));
        lua_pushcclosure(L, l_map_edit, 2);
        lua_setglobal(L, action.first);
    }
    const std::pair<const char*, lua_CFunction> clientFns[] = {
        {"GetSharedNpcs", l_shared_npcs}, {"GetSharedNpcOutfit", l_npc_outfit},
        {"RemoveSharedNpcOutfitPiece", l_remove_npc_piece},
        {"DrawVimpText", l_draw_text}, {"MeasureVimpText", l_measure_text}, {"DrawVimpRect", l_draw_rect},
        {"DrawVimpPlate", l_draw_plate},
        {"RegisterVimpSetting", l_register_setting}, {"GetVimpSetting", l_get_setting},
        {"VimpBuildingDoor", l_building_door},
        {"GetVehicleTuning", l_get_vehicle_tuning},
        {"CaptureVehicleTuning", l_capture_vehicle_tuning},
        {"RestoreVehicleTuning", l_restore_vehicle_tuning},
        {"ReleaseVehicleTuning", l_release_vehicle_tuning},
        {"GetVehicleTuningSlot", l_get_vehicle_tuning_slot},
        {"SetVehicleTuningPart", l_set_vehicle_tuning_part},
        {"GetTuningPartSlot", l_get_tuning_part_slot},
        {"GetVehicleDrivetrain", l_get_vehicle_drivetrain},
        {"GetVehicleDeformationData", l_get_vehicle_deformation},
        {"SetVehicleDeformationData", l_set_vehicle_deformation},
        {"SetIdleCamEnabled", l_set_idle_cam_enabled},
        {"IsIdleCamEnabled", l_is_idle_cam_enabled},
    };
    for (const auto& f : clientFns) {
        lua_pushlightuserdata(L, raw);
        lua_pushcclosure(L, f.second, 1);
        lua_setglobal(L, f.first);
    }
    // Citizen.InvokeNative and its result markers.
    lua_getglobal(L, "Citizen");
    lua_pushlightuserdata(L, raw);
    lua_pushcclosure(L, l_invoke, 1);
    lua_setfield(L, -2, "InvokeNative");
    const std::pair<const char*, char*> markers[] = {{"ResultAsInteger", &kResInt}, {"ResultAsFloat", &kResFloat},
                                                     {"ResultAsString", &kResString}, {"ResultAsVector", &kResVector},
                                                     {"ResultAsLong", &kResLong}};
    for (auto& m : markers) {
        lua_pushlightuserdata(L, m.second);
        lua_pushcclosure(L, l_result_marker, 1);
        lua_setfield(L, -2, m.first);
    }
    const std::pair<const char*, char> pointers[] = {{"PointerValueInt", 'i'}, {"PointerValueIntInitialized", 'i'},
                                                     {"PointerValueFloat", 'f'}, {"PointerValueFloatInitialized", 'f'},
                                                     {"PointerValueVector", 'v'}, {"PointerValueEntity", 'e'}};
    for (auto& m : pointers) {
        lua_pushinteger(L, m.second);
        lua_pushcclosure(L, l_pointer_value, 1);
        lua_setfield(L, -2, m.first);
    }
    // ReturnResultAnyway(): results come back anyway here; a marker that changes nothing.
    lua_pushlightuserdata(L, &kResLong);
    lua_pushcclosure(L, l_result_marker, 1);
    lua_setfield(L, -2, "ReturnResultAnyway");
    lua_pop(L, 1);
    luaL_newmetatable(L, kPointerMeta);
    lua_pushstring(L, "pointer value");
    lua_setfield(L, -2, "__name");
    lua_pushboolean(L, 0);
    lua_setfield(L, -2, "__metatable");
    lua_pop(L, 1);
    if (!kvpLoad(raw)) logLine("scripts: cannot read storage for " + name);
    g_vms.push_back(std::move(vm));
    if (raw->js) {
        const std::string e = js::start(name);
        if (!e.empty()) {
            raw->js = false;
            reportError(name, "its JavaScript did not start: " + e, "js");
        }
    }
    if (raw->cs) {
        const std::string e = cs::start(name);
        if (!e.empty()) {
            raw->cs = false;
            reportError(name, "its C# did not start: " + e, "cs");
        }
    }
    const auto& files = g_files[name];
    for (const auto& path : scriptsList) {
        auto f = files.find(path);
        if (f == files.end()) {
            reportError(name, path + ": not received", isJsFile(path) ? "js" : isCsFile(path) ? "cs" : "lua");
            continue;
        }
        if (isJsFile(path)) {
            if (!raw->js) continue;
            const int64_t t0 = qpcNow();
            const ProfCall prof(name, "load", path);
            const std::string e = js::run(name, path, f->second);
            charge(raw, t0);
            if (!e.empty()) reportError(name, e, "js");
            continue;
        }
        if (isCsFile(path)) {
            if (!raw->cs) continue;
            const int64_t t0 = qpcNow();
            const ProfCall prof(name, "load", path);
            const std::string e = cs::load(name, path, f->second);
            charge(raw, t0);
            if (!e.empty()) reportError(name, path + ": " + e, "cs");
            continue;
        }
        std::string chunkName = "@" + name + "/" + path;
        // Through the prelude: FiveM's `hash` literals become numbers first.
        lua_getglobal(L, "__vimp_load");
        lua_pushlstring(L, f->second.data(), f->second.size());
        lua_pushstring(L, chunkName.c_str());
        if (lua_pcall(L, 2, 2, 0) != LUA_OK || lua_isnil(L, -2)) {
            reportError(name, lua_tostring(L, -1) ? lua_tostring(L, -1) : "?");
            lua_pop(L, 2);
            continue;
        }
        lua_pop(L, 1);  // the error slot (nil)
        // Run it as a thread, so its top level may Wait (as on the server).
        lua_getglobal(L, "CreateThreadNow");
        lua_insert(L, -2);
        const int64_t t0 = qpcNow();
        const size_t depth = g_prof.on() ? g_prof.enter(name, "load [" + path + "]", profNow()) : prof::kOff;
        const int ran = lua_pcall(L, 1, 0, 0);
        if (depth != prof::kOff) g_prof.leave(depth, profNow());
        charge(raw, t0);
        if (ran != LUA_OK) {
            reportError(name, lua_tostring(L, -1) ? lua_tostring(L, -1) : "?");
            lua_pop(L, 1);
        }
    }
    logLine("scripts: started " + name + " (" + std::to_string(scriptsList.size()) + " scripts)");
    std::string arg = packOneString(name);
    dispatch("onClientResourceStart", arg, 0, false, name.c_str());
    dispatch("onResourceStart", arg, 0, false, name.c_str());
    return true;
}

void stopResource(const std::string& nameIn) {
    // A copy: reset() passes the VM's own name, which goes with the VM below (2026-12-15: every key mapping and
    // command of a resource stayed after a rejoin, "scripts: stopped " with no name, so each press ran once more for
    // every rejoin: "aa" for one a, the phone's UP four times).
    const std::string name = nameIn;
    auto it = std::find_if(g_vms.begin(), g_vms.end(), [&](auto& v) { return v->name == name; });
    if (it == g_vms.end()) return;
    std::string arg = packOneString(name);
    dispatch("onClientResourceStop", arg, 0, false, name.c_str());
    dispatch("onResourceStop", arg, 0, false, name.c_str());
    it = std::find_if(g_vms.begin(), g_vms.end(), [&](auto& v) { return v->name == name; });
    if (it == g_vms.end()) return;
    g_drawFrame.remove(name);
    g_settings.remove(name);
    if (g_env.mapUnload) g_env.mapUnload(name);
    if ((*it)->kvpDirty) kvpSave(it->get());
    nui::drop(name);
    if (g_ls.up && g_ls.res == name) {
        g_ls.up = false;
        g_ls.done = true;
        logLine("loadscreen: closed (its resource stopped)");
    }
    deletePrompts(name);
    map_categories::release(it->get());
    while (!(*it)->blips.empty()) forgetBlip(it->get(), (*it)->blips.begin()->first);
    if (!(*it)->markers.empty()) {
        for (auto& m : (*it)->markers)
            if (g_env.removeMarker) g_env.removeMarker(m.second);
        logLine("scripts: " + name + ": removed " + std::to_string((*it)->markers.size()) + " world marker(s)");
        (*it)->markers.clear();
    }
    if ((*it)->js) js::stop(name);
    if ((*it)->cs) cs::stop(name);
    // A restart creates a different VM with the same name. Drop its predecessor's callbacks and queued work.
    for (auto shot = g_shots.begin(); shot != g_shots.end();) {
        if (shot->second != name) {
            ++shot;
            continue;
        }
        capture::cancel(shot->first);
        shot = g_shots.erase(shot);
    }
    if (g_pageTextureOwner == name) {
        pagetex::clear();
        g_pageTextureOwner.clear();
        g_pageTextureSlots = 0;
    }
    lua_close((*it)->L);
    if ((*it)->presence.revision) g_presenceDirty = true;
    g_vms.erase(it);
    flushPresence();
    if (g_env.clearBones) g_env.clearBones(name);
    if (g_env.idleCamResourceStopped) g_env.idleCamResourceStopped(name);
    native_interactions::resourceStopped(name.c_str());
    if (g_env.bodyResourceStopped) g_env.bodyResourceStopped(name);
    if (g_env.vehicleJobsResourceStopped) g_env.vehicleJobsResourceStopped(name);
    if (g_env.pedsResourceStopped) g_env.pedsResourceStopped(name);  // last: nothing of it holds them any more
    g_colshapes.resourceStopped(name);
    if (name == g_voiceOwner) {  // its voice goes with it: no resource drives voice, the microphone closes
        voice::scripted() = voice::Scripted{};
        g_voiceOwner.clear();
    }
    for (auto c = g_commands.begin(); c != g_commands.end();) c = c->second == name ? g_commands.erase(c) : std::next(c);
    g_keys.erase(std::remove_if(g_keys.begin(), g_keys.end(), [&](const KeyMap& k) { return k.res == name; }), g_keys.end());
    logLine("scripts: stopped " + name);
}

// A resource name that is not allowed: the blob is dropped, and said once in the log.
void refusedName(const std::string& res) {
    static bool said = false;
    if (said) return;
    said = true;
    std::string shown;
    for (char c : res.substr(0, 64)) shown.push_back(c >= 0x20 && c < 0x7F ? c : '?');
    logLine("scripts: refused a resource with a name that is not allowed (\"" + shown + "\"); only A-Z a-z 0-9 _ - are");
}

bool gameFocused() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}

// Whether a server's file may be kept: a resource name and a path script_guard.h allows (the ui_page file holds a
// path; the rest are the resource's own files).
bool fileAllowed(const std::string& res, const std::string& path) {
    if (!script_guard::validResourceName(res)) {
        refusedName(res);
        return false;
    }
    if (path != kUiPageFile && path != kMapsFile && !script_guard::validResourceFile(path)) {
        logLine("scripts: " + res + ": a file with a path that is not allowed was left out");
        return false;
    }
    return true;
}

// Keeps a file of a resource (sent whole, or found in the cache), no more than script_guard.h allows: a server
// cannot fill the game's memory with files. False if it was left out.
bool keepFile(const std::string& res, const std::string& path, std::string bytes, const char* how) {
    const size_t n = bytes.size();
    auto rf = g_files.find(res);
    size_t have = rf == g_files.end() ? 0 : rf->second.size(), old = 0;
    bool newFile = true;
    if (rf != g_files.end())
        if (auto f = rf->second.find(path); f != rf->second.end()) old = f->second.size(), newFile = false;
    if (!g_fileBudget.fits(n, old, newFile, have, rf == g_files.end(), g_files.size())) {
        static int said = 0;
        if (said++ < 4)
            logLine("scripts: " + res + ": a file was left out: the server's files are over the limit (" +
                    std::to_string(script_guard::kMaxFilesBytes >> 20) + " MB, " + std::to_string(script_guard::kMaxResourceFiles) +
                    " files a resource, " + std::to_string(script_guard::kMaxResources) + " resources)");
        return false;
    }
    g_fileBudget.kept(n, old);
    g_files[res][path] = std::move(bytes);
    g_currentFile = res + "/" + path;
    g_lastFileAt = GetTickCount64();
    joinLog(how + res + "/" + path);
    return true;
}

void runStart(const std::string& res, const std::vector<std::string>& list) {
    joinLog("Starting " + res);
    ++g_resourcesStarted;
    g_currentFile = res;
    g_lastFileAt = GetTickCount64();
    if (!startResource(res, list)) logLine("scripts: could not start " + res);
}

// Whether we asked for this file (KIND_FILE_WANT) and wait for it.
bool wanted(const std::string& res, const std::string& path) {
    auto w = g_waiting.find(res);
    return w != g_waiting.end() && w->second.paths.count(path);
}

// A file we asked for came (or was left out: the resource must not wait for it forever). The last one starts the
// resource if its START already came.
void arrived(const std::string& res, const std::string& path) {
    auto w = g_waiting.find(res);
    if (w == g_waiting.end()) return;
    w->second.paths.erase(path);
    if (!w->second.paths.empty()) return;
    Waiting done = std::move(w->second);
    g_waiting.erase(w);
    if (done.start) runStart(res, done.scripts);
}

}  // namespace

void init(const Env& env, const std::string& dataDir) {
    g_env = env;
    g_dataDir = dataDir;
    g_enabled = env.enabled;
    nui::init(env.nuiHost, env.log, env.nuiIngame, env.nuiCursor, env.nuiFrame, env.devtoolsOff);
    nui::mediaInit(dataDir + "vimp-nui-media.txt", env.serverAddress);  // no resource's data folder: the dot is in no name
    nui::onConsole([](const std::string& res, int level, const std::string& text) {
        const std::string line = "nui: [" + res + "] " + text;
        if (g_env.say) g_env.say(line, level == 2 ? concore::ERR : level == 1 ? concore::WARN : concore::INFO);
        else if (g_env.log) g_env.log(line.c_str());
    });
    if (g_enabled && env.js) {
        js::Env je;
        je.lua = runtimeLua;
        je.print = [](const std::string& res, const std::string& line) { logLine("[" + res + "] " + line); };
        je.error = [](const std::string& res, const std::string& e) { showError(res, "js", e, "[" + res + "] error: " + e); };
        je.log = [](const std::string& line) { logLine(line); };
        std::string why;
        if (js::init(env.jsDir, je, why)) logLine("scripts: JavaScript ready (V8 " + js::version() + ")");
        else logLine("scripts: no JavaScript: " + why);
    }
    if (g_enabled && env.cs) {
        cs::Env ce;
        ce.lua = runtimeLua;
        ce.file = csFile;
        ce.print = [](const std::string& res, const std::string& line) { logLine("[" + res + "] " + line); };
        ce.error = [](const std::string& res, const std::string& e) { showError(res, "cs", e, "[" + res + "] error: " + e); };
        ce.log = [](const std::string& line) { logLine(line); };
        ce.dotnet = env.dotnetDir;
        std::string why;
        if (cs::init(env.csDir, ce, why)) logLine("scripts: C# ready (.NET " + cs::version() + ")");
        else logLine("scripts: no C#: " + why);
    }
    wchar_t buf[1024];
    DWORD got = GetEnvironmentVariableW(L"VIMP_CACHE_DIR", buf, sizeof buf / sizeof buf[0]);
    g_cacheDir = got > 0 && got < sizeof buf / sizeof buf[0] ? std::filesystem::path(std::wstring(buf, got)) : std::filesystem::path();
    // The server's loading screen, which the launcher downloaded (cli/src/loadscreen.rs): shown now, before we are let in.
    got = GetEnvironmentVariableW(L"VIMP_LOADSCREEN_DIR", buf, sizeof buf / sizeof buf[0]);
    if (g_enabled && got > 0 && got < sizeof buf / sizeof buf[0]) {
        loadscreen::Folder f;
        std::string why;
        if (loadscreen::readFolder(std::filesystem::path(std::wstring(buf, got)), f, why))
            openLoadscreen(f.res, f.page, f.files, f.manual, f.message, "from the launcher's folder");
        else logLine("loadscreen: the launcher's folder is not usable: " + why);
    }
}

void onOwnPage(const std::string& page, void (*called)(const std::string&, const std::string&)) {
    g_ownPage = page;
    g_ownPageCalled = called;
}

bool caching() { return g_enabled && !g_cacheDir.empty(); }

std::vector<uint8_t> sealHello() {
    g_sealAsked = g_hasSession = false;
    if (!SystemFunction036(g_sealSecret.data(), static_cast<ULONG>(g_sealSecret.size()))) return {};
    g_sealPub = sessionseal::publicKey(g_sealSecret);
    g_sealAsked = true;
    return std::vector<uint8_t>(g_sealPub.begin(), g_sealPub.end());
}

bool javascript() { return g_enabled && js::ready(); }

bool csharp() { return g_enabled && cs::ready(); }

void onBlob(uint8_t kind, const std::vector<uint8_t>& body) {
    if (!script_guard::acceptBlob(kind, g_enabled)) return;
    forgetLists();
    const uint8_t* p = body.data();
    size_t n = body.size();
    switch (kind) {
    case KIND_FILE: {
        if (!g_scriptsHelloAt) g_scriptsHelloAt = GetTickCount64();
        std::string res, path;
        if (!takeStr(p, n, res) || !takeStr(p, n, path)) break;
        if (!fileAllowed(res, path)) break;
        const bool asked = wanted(res, path);
        if (keepFile(res, path, std::string(reinterpret_cast<const char*>(p), n), "Downloading ") && asked && !g_cacheDir.empty() &&
            !filecache::write(g_cacheDir, g_hasFileKey ? filecache::seal(g_fileKey, g_files[res][path]) : g_files[res][path])) {
            static int said = 0;
            if (said++ < 2) logLine("scripts: cannot write the resource cache (" + g_cacheDir.u8string() + ")");
        }
        if (asked) arrived(res, path);
        break;
    }
    case KIND_HELLO_SEAL: {
        // The server's half: this session's key, and the secret half is not needed again.
        if (!g_sealAsked || g_hasSession || n != 32) break;
        sessionseal::Bytes32 serverPub;
        std::memcpy(serverPub.data(), p, 32);
        g_hasSession = sessionseal::agree(g_sealSecret, serverPub, g_sealPub, serverPub, g_sessionKey);
        SecureZeroMemory(g_sealSecret.data(), g_sealSecret.size());
        if (!g_hasSession) logLine("scripts: the server's session key is not good; its files will not open");
        break;
    }
    case KIND_FILE_KEY_SEALED:
        if (g_hasSession && sessionseal::unwrapKey(g_sessionKey, p, n, g_fileKey)) g_hasFileKey = true;
        else logLine("scripts: the server's file key did not open under this session's key");
        break;
    case KIND_FILE_SEALED: {
        // A file we asked for, sealed under the file key: the bytes its hash is of, kept as they came.
        if (!g_scriptsHelloAt) g_scriptsHelloAt = GetTickCount64();
        std::string res, path, plain;
        if (!takeStr(p, n, res) || !takeStr(p, n, path)) break;
        if (!fileAllowed(res, path)) break;
        const bool asked = wanted(res, path);
        std::string sealed(reinterpret_cast<const char*>(p), n);
        if (asked && g_hasFileKey && filecache::open(g_fileKey, sealed, plain) &&
            keepFile(res, path, std::move(plain), "Downloading ") && !g_cacheDir.empty() && !filecache::write(g_cacheDir, sealed)) {
            static int said = 0;
            if (said++ < 2) logLine("scripts: cannot write the resource cache (" + g_cacheDir.u8string() + ")");
        }
        if (asked) arrived(res, path);
        break;
    }
    case KIND_FILE_KEY:
        if (n == 32) {
            std::memcpy(g_fileKey.data(), p, 32);
            g_hasFileKey = true;
        }
        break;
    case KIND_FILE_REF: {
        // A file by its hash (we said HELLO_CACHE): from the cache when it is there, else we ask for it.
        if (!g_scriptsHelloAt) g_scriptsHelloAt = GetTickCount64();
        std::string res, path;
        if (!takeStr(p, n, res) || !takeStr(p, n, path) || n < 36) break;
        if (!fileAllowed(res, path)) break;
        filecache::Hash h;
        std::memcpy(h.data(), p, 32);
        uint32_t size = uint32_t(p[32]) | (uint32_t(p[33]) << 8) | (uint32_t(p[34]) << 16) | (uint32_t(p[35]) << 24);
        std::string bytes, plain;
        if (size <= script_guard::kMaxFilesBytes && filecache::read(g_cacheDir, h, size, bytes) &&
            (!g_hasFileKey || filecache::open(g_fileKey, bytes, plain))) {
            keepFile(res, path, g_hasFileKey ? std::move(plain) : std::move(bytes), "Cached ");
            break;
        }
        std::vector<uint8_t> want;
        auto put = [&](const std::string& s) {
            want.push_back(static_cast<uint8_t>(s.size()));
            want.push_back(static_cast<uint8_t>(s.size() >> 8));
            want.insert(want.end(), s.begin(), s.end());
        };
        put(res);
        put(path);
        want.insert(want.end(), h.begin(), h.end());
        g_waiting[res].paths.insert(path);
        g_currentFile = res + "/" + path;
        g_lastFileAt = GetTickCount64();
        if (g_env.sendBlob) g_env.sendBlob(KIND_FILE_WANT, want);
        break;
    }
    case KIND_START: {
        if (!g_scriptsHelloAt) g_scriptsHelloAt = GetTickCount64();
        std::string res, s;
        std::vector<std::string> list;
        if (!takeStr(p, n, res)) break;
        if (!script_guard::validResourceName(res)) {
            refusedName(res);
            break;
        }
        while (n && takeStr(p, n, s)) list.push_back(s);
        // Files it asked for are still on their way: it starts when the last one is in (arrived).
        if (auto w = g_waiting.find(res); w != g_waiting.end() && !w->second.paths.empty()) {
            w->second.start = true;
            w->second.scripts = std::move(list);
            break;
        }
        runStart(res, list);
        break;
    }
    case KIND_STOP: {
        std::string res(reinterpret_cast<const char*>(p), n);
        if (!script_guard::validResourceName(res)) break;
        stopResource(res);
        g_waiting.erase(res);
        // A restart sends the files again; a file the new version dropped must not linger.
        if (auto rf = g_files.find(res); rf != g_files.end()) {
            for (auto& [path, bytes] : rf->second) g_fileBudget.dropped(bytes.size());
            g_files.erase(rf);
        }
        break;
    }
    case KIND_EVENT: {
        std::string name;
        if (takeStr(p, n, name)) dispatch(name, std::string(reinterpret_cast<const char*>(p), n), kFromServer, true, nullptr);
        break;
    }
    case KIND_HELLO_LATENT:
        g_latent = true;
        g_scriptsHelloAt = GetTickCount64();
        joinLog("Requesting resources...");
        break;
    case KIND_LATENT: {
        // A latent event: an ordinary one once it is whole.
        std::vector<uint8_t> event;
        if (g_latentIn.push(body, event)) onBlob(KIND_EVENT, event);
        break;
    }
    case KIND_STATE: {
        std::string bag, key;
        if (takeStr(p, n, bag) && takeStr(p, n, key)) setState(bag, key, std::string(reinterpret_cast<const char*>(p), n), true);
        break;
    }
    case KIND_CONVAR: {
        std::string name, value;
        if (takeStr(p, n, name) && takeStr(p, n, value)) g_convars[name] = value;
        break;
    }
    default: break;
    }
}

// Once a second: what each resource took in it becomes its resmon numbers (per frame, as FiveM's resmon shows them).
void rollUsage(uint64_t now) {
    ++g_usageFrames;
    if (!g_usageSince) g_usageSince = now;
    if (now - g_usageSince < 1000) return;
    const double msPerTick = 1000.0 / static_cast<double>(qpcHz());
    for (auto& v : g_vms) {
        v->lastMsPerFrame = static_cast<float>(v->busyTicks * msPerTick / std::max(1, g_usageFrames));
        v->lastPeakMs = static_cast<float>(v->peakTicks * msPerTick);
        v->busyTicks = v->peakTicks = 0;
    }
    g_usageSince = now;
    g_usageFrames = 0;
}

void tick() {
    flushPresence();
    g_tellingError = false;
    forgetLists();
    if (g_nuiProfileUntil && GetTickCount64() >= g_nuiProfileUntil) {
        nuiframe::stopProfile();
        g_nuiProfileUntil = 0;
        g_profSaid.push_back("NUI capture complete: profiler view, or profiler save <name>");
    }
    if (g_prof.on() && g_prof.frame(profNow()))
        g_profSaid.push_back("Stopped the recording after " + std::to_string(g_prof.frames()) + " frames" +
                             (g_prof.full() ? " (it is full)" : "") + ": profiler view, or profiler save <name>");
    auto pageVm = [](const std::string& res) -> Vm* {
        if (Vm* vm = findVm(res)) return vm;
        for (auto& v : g_vms)
            if (v->name.size() == res.size() && _stricmp(v->name.c_str(), res.c_str()) == 0) return v.get();
        return nullptr;
    };
    resource_settings::Row changed;
    while (g_settings.next(changed)) {
        Vm* vm = findVm(changed.resource);
        if (!vm) continue;
        vm->kvp[settingPrefix(vm) + changed.name] = changed.value ? "1" : "0";
        vm->kvpDirty = true;
        std::string payload = packOneString(changed.name);
        payload[0] = '\x92';
        payload.push_back(changed.value ? '\xc3' : '\xc2');
        callIn(vm, "event", "onVimpSettingChanged", "__vimp_dispatch", [&](lua_State* L) {
            lua_pushliteral(L, "onVimpSettingChanged");
            lua_pushlstring(L, payload.data(), payload.size());
            lua_pushnil(L);
            lua_pushboolean(L, false);
            lua_pushnil(L);
            return 5;
        });
    }
    nui::poll([&](const std::string& res, const std::string& name, const std::string& body, uint32_t id, const std::string& metadata) {
        if (g_ownPageCalled && res == g_ownPage) {
            nui::reply(id, "");
            return g_ownPageCalled(name, body);
        }
        Vm* vm = pageVm(res);
        if (!vm) return nui::reply(id, "");
        callIn(vm, "NUI callback", name, "__vimp_nui_call", [&](lua_State* L) {
            lua_pushstring(L, name.c_str());
            lua_pushlstring(L, body.data(), body.size());
            lua_pushinteger(L, id);
            if (metadata.empty()) lua_pushnil(L);
            else lua_pushlstring(L, metadata.data(), metadata.size());
            return 4;
        });
    });
    for (const auto& e : nui::takeErrors()) {
        const Vm* vm = pageVm(e.res);
        showError(vm ? vm->name : e.res, "nui", e.text, e.line);
    }
    if (g_latent)
        for (const auto& piece : g_latentOut.pump(GetTickCount64(), g_env.pending ? g_env.pending() : 0))
            if (g_env.sendBlob) g_env.sendBlob(KIND_LATENT, piece);
    for (auto& a : capture::takeResults()) {
        auto it = g_shots.find(a.id);
        if (it == g_shots.end()) continue;
        const std::string res = it->second;
        g_shots.erase(it);
        if (Vm* vm = findVm(res))
            callIn(vm, "screenshot", "", "__vimp_shot", [&](lua_State* L) {
                lua_pushinteger(L, a.id);
                if (a.data.empty()) lua_pushnil(L);
                else lua_pushlstring(L, a.data.data(), a.data.size());
                if (a.error.empty()) lua_pushnil(L);
                else lua_pushstring(L, a.error.c_str());
                return 3;
            });
    }
    if (g_vms.empty()) return;
    // In-game mode the game stays in front: keys count unless a page holds the keyboard (without keepInput).
    static bool wasFocused = false;
    const bool front = gameFocused(), taken = g_env.keysTaken && g_env.keysTaken();
    const bool gameKeys = nui::ingame() ? front && !nui::keyboardTaken()
                                         : front || (nui::focused() && nui::keepingInput() && nui::helperFocused());
    const bool focused = keyheld::steady(gameKeys && !taken, wasFocused);
    // Keep the existing key mappings' focus and stale-key rules unchanged. A
    // new game-window press can also prove a movement started after NUI closed.
    unsigned movement = 0;
    if (front && !taken) {
        for (const auto& k : g_keys) {
            const int index = k.raw ? keyheld::movementIndex(k.vk) : -1;
            if (index >= 0) movement |= 1u << index;
        }
    }
    const auto taps = nuisurf::sampleMovement(movement);
    g_rawFocused = focused;
    rawkeys::frame(g_raw, focused, asyncHeld);
    for (size_t i = 0; i < g_keys.size(); ++i) {
        KeyMap k = g_keys[i];
        const bool held = (GetAsyncKeyState(k.vk) & 0x8000) != 0;
        bool down = keyheld::down(held, focused, g_keys[i].stale);
        const int index = k.raw ? keyheld::movementIndex(k.vk) : -1;
        if (index >= 0) {
            g_keys[i].movement = front && !taken && !nui::keyboardTaken()
                ? keyheld::motion(taps[index], k.movement.held, down, held)
                : keyheld::Motion{};
        }
        if (down == k.down) continue;
        g_keys[i].down = down;
        if (k.raw) {
            if (Vm* vm = findVm(k.res))
                callIn(vm, "key", k.cmd, "__vimp_rawkey", [&](lua_State* L) {
                    lua_pushstring(L, k.cmd.c_str());
                    lua_pushboolean(L, down);
                    return 2;
                });
        } else if (!k.cmd.empty() && k.cmd[0] == '+') {
            runCommand(down ? k.cmd : "-" + k.cmd.substr(1));
        } else if (down) {
            runCommand(k.cmd);
        }
    }
    colshapeEvents();
    std::vector<Vm*> vms;
    for (auto& v : g_vms) {
        refreshBlips(v.get());
        vms.push_back(v.get());
    }
    for (Vm* vm : vms) callIn(vm, "tick", "", "__vimp_tick", [](lua_State*) { return 0; });
    std::vector<std::string> rtRes;
    for (auto& v : g_vms)
        if (v->js || v->cs) rtRes.push_back(v->name);
    for (const auto& name : rtRes) {
        Vm* vm = findVm(name);
        if (vm && vm->js) {
            const int64_t t0 = qpcNow();
            {
                const ProfCall prof(name, "tick, JavaScript");
                js::tick(name);
            }
            if ((vm = findVm(name)) != nullptr) charge(vm, t0);
        }
        if (vm && vm->cs) {
            const int64_t t0 = qpcNow();
            {
                const ProfCall prof(name, "tick, C#");
                cs::tick(name);
            }
            if ((vm = findVm(name)) != nullptr) charge(vm, t0);
        }
    }
    nui::flush();  // what the scripts sent their pages leaves now, not at the next frame's poll
    // In-game mode: a page with the keyboard keeps it from the game, as the page window in front did (the game reads
    // its keys with GetAsyncKeyState, which the message hook cannot hold back).
    if (nui::keyboardTaken()) vimp::gamehost::input::Active::blockForFrame(vimp::gamehost::input::FrameBlock::keyboardAndPadNavigation);
    // SetGameKeyboardBlocked: The host's block lapses each frame, so it is asked for every frame while one is set.
    for (auto& v : g_vms)
        if (v->blockKeys) {
            vimp::gamehost::input::Active::blockForFrame(vimp::gamehost::input::FrameBlock::keyboardAndPadNavigation);
            break;
        }
    rollUsage(GetTickCount64());
    static uint64_t lastSave = 0;
    if (GetTickCount64() - lastSave > 5000) {
        lastSave = GetTickCount64();
        for (auto& v : g_vms)
            if (v->kvpDirty) kvpSave(v.get());
    }
}

void beginDrawFrame() { g_drawFrame.begin(); }
const std::vector<resource_draw::Command>& drawCommands() { return g_drawFrame.commands(); }
std::vector<resource_settings::Row> settingRows() { return g_settings.rows(); }
bool toggleSetting(uint64_t id) { return g_settings.toggle(id); }

void reset() {
    if (g_nuiProfileUntil) {
        nuiframe::stopProfile();
        g_nuiProfileUntil = 0;
    }
    while (!g_vms.empty()) stopResource(std::string(g_vms.back()->name));
    g_drawFrame.clear();
    g_keys.clear();  // none of them belongs to a resource that runs now
    nuisurf::sampleMovement(0);
    g_commands.clear();
    nui::reset(g_ls.up ? g_ls.res : std::string());
    g_files.clear();
    g_fileBudget = {};
    g_convars.clear();
    g_states.clear();
    g_latent = false;
    g_latentOut.clear();
    g_latentIn.clear();
    g_joinLog.clear();
    g_waiting.clear();
    g_errorGate.clear();
    g_hasFileKey = false;
    SecureZeroMemory(g_fileKey.data(), g_fileKey.size());
    g_sealAsked = g_hasSession = false;
    SecureZeroMemory(g_sealSecret.data(), g_sealSecret.size());
    SecureZeroMemory(g_sessionKey.data(), g_sessionKey.size());
    g_resourcesStarted = 0;
    g_currentFile.clear();
    g_lastFileAt = 0;
    g_scriptsHelloAt = 0;
}

size_t running() { return g_vms.size(); }

std::string gameMouseBlockedBy() {
    for (auto& v : g_vms)
        if (v->blockMouse) return v->name;
    return "";
}

std::vector<Usage> usage() {
    std::vector<Usage> out;
    for (auto& v : g_vms) {
        const int kb = lua_gc(v->L, LUA_GCCOUNT, 0);
        out.push_back({v->name, v->lastMsPerFrame, v->lastPeakMs, static_cast<uint32_t>(std::max(0, kb))});
    }
    return out;
}

std::vector<std::string> profilerSaid() { return std::exchange(g_profSaid, {}); }

std::vector<std::string> profiler(const std::vector<std::string>& words) {
    namespace fs = std::filesystem;
    const prof::Ask a = prof::parse(words);
    auto folder = [] {
        wchar_t buf[MAX_PATH];
        const DWORD got = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
        return got > 0 && got < MAX_PATH ? fs::path(std::wstring(buf, got)) / L"ViMP" / L"profiles" : fs::path();
    };
    auto write = [](const fs::path& p, const std::string& text) {
        std::error_code ec;
        fs::create_directories(p.parent_path(), ec);
        std::ofstream f(p, std::ios::binary | std::ios::trunc);
        f.write(text.data(), static_cast<std::streamsize>(text.size()));
        f.close();
        return f.good();
    };
    switch (a.what) {
    case prof::Ask::HELP: return prof::help();
    case prof::Ask::BAD: return {a.bad};
    case prof::Ask::STATUS: {
        if (g_nuiProfileUntil) return {"Recording: NUI compositor"};
        if (g_lastProfileNui) return {"Recording: No; last capture: NUI compositor (profiler view)"};
        std::string rec = "Recording: No";
        if (g_prof.on()) rec = "Recording: Yes" + (g_prof.framesLeft() ? " (" + std::to_string(g_prof.framesLeft()) + " frames left)" : std::string());
        return {rec, "Buffer: " + std::to_string(g_prof.calls()) + " events over " + std::to_string(g_prof.frames()) + " frames"};
    }
    case prof::Ask::NUI:
        if (g_prof.on() || g_nuiProfileUntil) return {"A recording is already taking place"};
        g_lastProfileNui = true;
        nuiframe::startProfile(static_cast<unsigned>(a.seconds));
        g_nuiProfileUntil = GetTickCount64() + static_cast<uint64_t>(a.seconds) * 1000;
        return {"Recording the in-frame NUI compositor for " + std::to_string(a.seconds) +
                " s: profiler record stop ends it early"};
    case prof::Ask::START:
        if (g_prof.on() || g_nuiProfileUntil) return {"A recording is already taking place"};
        if (!a.resource.empty() && !findVm(a.resource)) return {"no resource " + a.resource + " runs here"};
        if (g_vms.empty()) return {"no resources running: join a server first"};
        g_lastProfileNui = false;
        g_prof.start(a.frames, a.resource, profNow());
        return {a.frames ? "Started recording " + std::to_string(a.frames) + " frames" : "Started recording: profiler record stop ends it"};
    case prof::Ask::STOP:
        if (g_nuiProfileUntil) {
            nuiframe::stopProfile();
            g_nuiProfileUntil = 0;
            return {"Stopped NUI capture: profiler view, or profiler save <name>"};
        }
        if (!g_prof.on()) return {"No active recording"};
        g_prof.stop(profNow());
        return {"Stopped the recording: profiler view, or profiler save <name>"};
    case prof::Ask::SAVE:
    case prof::Ask::VIEW: break;
    }
    const bool view = a.what == prof::Ask::VIEW, saved = view && !a.file.empty();
    if (!saved && (g_prof.on() || g_nuiProfileUntil)) return {"it is still recording: profiler record stop first"};
    if (!saved && !g_lastProfileNui && g_prof.empty()) return {"nothing recorded yet: profiler record <frames> or profiler nui"};
    const auto trace = [] { return g_lastProfileNui ? nuiframe::profileJson() : g_prof.json("client"); };
    const fs::path dir = folder();
    if (dir.empty()) return {"profiler: LOCALAPPDATA is not set"};
    if (!view) return {write(dir / a.file, trace()) ? "Saved: %LOCALAPPDATA%\\ViMP\\profiles\\" + a.file : "profiler save: the file cannot be written"};
    std::string json;
    if (saved) {
        std::ifstream f(dir / a.file, std::ios::binary);
        if (!f) return {"profiler view: no " + a.file + " in %LOCALAPPDATA%\\ViMP\\profiles"};
        json.assign(std::istreambuf_iterator<char>(f), {});
    } else {
        json = trace();
    }
    const fs::path page = dir / "view.html";
    if (!write(page, prof::page(kProfilerHtml, std::move(json)))) return {"profiler view: the page cannot be written"};
    // Off this thread: starting a browser takes a moment, and the game waits for this one.
    std::thread([page] { ShellExecuteW(nullptr, L"open", page.c_str(), nullptr, nullptr, SW_SHOWNORMAL); }).detach();
    return {"Opening the recording in your browser (%LOCALAPPDATA%\\ViMP\\profiles\\view.html)"};
}

bool command(const std::string& line) {
    std::string l = line;
    while (!l.empty() && (l[0] == '/' || l[0] == ' ')) l.erase(0, 1);
    std::string cmd = l.substr(0, l.find(' '));
    std::transform(cmd.begin(), cmd.end(), cmd.begin(), [](unsigned char c) { return static_cast<char>(tolower(c)); });
    if (cmd.empty() || !g_commands.count(cmd)) return false;
    forgetLists();
    runCommand(l);
    return true;
}

std::vector<std::string> commandNames() {
    std::vector<std::string> out;
    for (auto& [name, res] : g_commands) out.push_back(name);
    return out;
}
std::string lastError() { return g_lastError; }

std::string serverConvar(const std::string& name) {
    auto f = g_convars.find(name);
    return f == g_convars.end() ? std::string() : f->second;
}

JoinProgress joinProgress() {
    JoinProgress j;
    j.bytes = g_fileBudget.bytes;
    for (auto& [res, files] : g_files) {
        ++j.resourceCount;
        j.fileCount += files.size();
    }
    j.startedCount = g_resourcesStarted;
    j.current = g_currentFile;
    j.log.assign(g_joinLog.begin(), g_joinLog.end());
    return j;
}

bool gameEventsWanted() {
    return std::any_of(g_vms.begin(), g_vms.end(), [](const auto& v) { return v->gameEvents; });
}
void gameEvent(const std::string& name, const std::vector<int64_t>& args) {
    dispatch("gameEventTriggered", gevents::pack(name, args), 0, false, nullptr);
}
int handle(const Entity& e) { return handleOf(e); }

uint64_t worldTouchedAgoMs() {
    uint64_t at = g_worldTouchedAt.load(std::memory_order_relaxed);
    return at ? GetTickCount64() - at : UINT64_MAX;
}

ScenarioAsk lastScenarioAsk() { return g_scenarioAsk; }

bool loadscreenUp() { return g_ls.up; }
bool loadscreenManual() { return g_ls.manual; }
void loadscreenMessage(const std::string& json) {
    if (g_ls.up) nui::message(g_ls.res, json);
}
void loadscreenClose(const char* why) {
    if (!g_ls.up) return;
    nui::drop(g_ls.res);
    g_ls.up = false;
    g_ls.done = true;
    char line[256];
    std::snprintf(line, sizeof line, "loadscreen: closed (%s) after %.1f s", why, (GetTickCount64() - g_ls.openedAt) / 1000.0);
    logLine(line);
}

bool joinBusy() {
    if (!g_enabled) return false;
    const uint64_t now = GetTickCount64();
    const size_t resN = g_files.size();
    if (g_scriptsHelloAt && now - g_scriptsHelloAt < 60000) {
        if (resN == 0) return true;
        if (g_resourcesStarted < resN || !g_waiting.empty()) return true;
        if (g_lastFileAt && now - g_lastFileAt < 500) return true;
    }
    return false;
}

}  // namespace scripts
