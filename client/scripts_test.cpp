// scripts_test: the client scripts (scripts.cpp) against a real vimp-server, with no game.
//
//   vimp-server --bind 127.0.0.1:7799 --cfg <server.cfg>
//   scripts_test [127.0.0.1:7799] [seconds 12]
//
// One client: joins, says HELLO_SCRIPTS, gets the resources and runs their client scripts here,
// with natives answered by stubs (zeros; PlayerPedId a ped, GetEntityCoords a fixed place).
// Prints what the scripts log. Exit code 0 when resources started and no script error happened.
// VIMP_TEST_REMOTE=1: there is also another player, whose copy is made again after 4 s and who leaves after 8 s,
// and the blips the scripts add and remove on it are counted.
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <cstdio>
#include <cstring>

#include "main.h"
#include "native_prompts.h"
#include "scripts.h"
#include "voice.h"
#include "wire.h"

#pragma comment(lib, "ws2_32.lib")

using namespace wire;

// ---- native stubs (what ViceHook.dll gives in the game) ----
namespace {
uint64_t g_nativeId = 0;
uint64_t g_cells[16];
int g_nativeCalls = 0;
uint64_t g_pushed[16];
int g_pushedN = 0;
int g_blipsAdded = 0, g_blipsRemoved = 0;
uint64_t g_lastRemoved = 0;
}  // namespace

VH_API void nativeInit(uint64_t id) {
    g_nativeId = id;
    g_pushedN = 0;
    ++g_nativeCalls;
}
VH_API void nativePush64(uint64_t v) {
    if (g_pushedN < 16) g_pushed[g_pushedN++] = v;
}
VH_API uint64_t* nativeCall() {
    memset(g_cells, 0, sizeof g_cells);
    if (g_nativeId == 0x6471F11FF69D8A77ull) {  // PLAYER_PED_ID
        g_cells[0] = 0x1111;
        g_cells[1] = 0x2222;
    } else if (g_nativeId == 0xA5AE6BE6FB06821Bull) {  // _UI_PROMPT_REGISTER_BEGIN: a prompt id
        g_cells[0] = 7;
    } else if (g_nativeId == 0x6C660BB25792A0F9ull) {  // GET_ENTITY_COORDS
        float v[4] = {-2349.1f, -5531.3f, 7.0f, 0};
        memcpy(g_cells, v, sizeof v);
    } else if (g_nativeId == 0xD1F0E9882BD42914ull) {  // DOES_ENTITY_EXIST
        g_cells[0] = 1;
    } else if (g_nativeId == 0x2591839EDC08B3D0ull) {  // BLIP_ADD_FOR_ENTITY: a blip handle
        g_cells[0] = 100 + static_cast<uint64_t>(++g_blipsAdded);
    } else if (g_nativeId == 0xB8555AB50D3C3625ull && g_pushedN == 1) {  // REMOVE_BLIP(&blip): read and clear it
        uint64_t* at = reinterpret_cast<uint64_t*>(g_pushed[0]);
        g_lastRemoved = *at;
        *at = 0;
        ++g_blipsRemoved;
    }
    return g_cells;
}
VH_API BOOL nativeExists(uint64_t) { return TRUE; }
// SetGameKeyboardBlocked asks ViceHook to block the game's keys each frame; nothing to block here.
VH_API void blockGameInput(uint32_t) {}

namespace {

SOCKET g_s = INVALID_SOCKET;
sockaddr_in g_server{};
int g_id = -1;
RelSend g_tx;
RelRecv g_rx;
std::vector<uint8_t> g_blob;
uint8_t g_blobKind = 0;
int g_errors = 0;
int g_blobs[32] = {};
int g_rels = 0;
int g_prompts = 0;  // prompts the scripts registered (native_prompts saw them)

void send(const Writer& w) {
    sendto(g_s, reinterpret_cast<const char*>(w.b.data()), static_cast<int>(w.b.size()), 0,
           reinterpret_cast<const sockaddr*>(&g_server), sizeof g_server);
}

void sendBlob(uint8_t kind, const std::vector<uint8_t>& body) {
    size_t off = 0;
    do {
        size_t n = std::min(kMaxData, body.size() - off);
        Item it;
        it.kind = ITEM_BLOB;
        it.blobKind = kind;
        it.more = off + n < body.size() ? 1 : 0;
        it.data.assign(body.begin() + off, body.begin() + off + n);
        g_tx.push(it);
        off += n;
    } while (off < body.size());
}

void receive() {
    uint8_t buf[1500];
    for (;;) {
        int n = recv(g_s, reinterpret_cast<char*>(buf), sizeof buf, 0);
        if (n < 3) break;
        Reader r{buf + 3, static_cast<size_t>(n - 3)};
        switch (buf[2]) {
        case WELCOME: {
            uint16_t got = r.get<uint16_t>();
            if (r.ok && g_id < 0) {
                g_id = got;
                printf("welcome, id %d\n", g_id);
                sendBlob(14, {});  // HELLO_LATENT
                if (scripts::javascript()) sendBlob(50, {});
                if (scripts::csharp()) sendBlob(51, {});
                sendBlob(1, {});   // HELLO_SCRIPTS
            }
            break;
        }
        case REFUSE:
            printf("refused: %s\n", r.str().c_str());
            exit(2);
        case REL: {
            uint32_t sq = r.get<uint32_t>();
            Item it = r.item();
            ++g_rels;
            if (!r.ok) { printf("bad REL item kind %u\n", it.kind); break; }
            for (const Item& got : g_rx.onRel(sq, std::move(it))) {
                if (got.kind != ITEM_BLOB) continue;
                if (g_blobKind != got.blobKind) {
                    g_blob.clear();
                    g_blobKind = got.blobKind;
                }
                g_blob.insert(g_blob.end(), got.data.begin(), got.data.end());
                if (!got.more) {
                    std::vector<uint8_t> body;
                    body.swap(g_blob);
                    g_blobKind = 0;
                    if (got.blobKind < 32) ++g_blobs[got.blobKind];
                    scripts::onBlob(got.blobKind, body);
                }
            }
            break;
        }
        case ACK: {
            uint32_t upto = r.get<uint32_t>(), mask = r.get<uint32_t>();
            if (r.ok) g_tx.onAck(upto, mask);
            break;
        }
        default: break;
        }
    }
}

void putTestString(std::vector<uint8_t>& out, const std::string& s) {
    out.push_back(static_cast<uint8_t>(s.size()));
    out.push_back(static_cast<uint8_t>(s.size() >> 8));
    out.insert(out.end(), s.begin(), s.end());
}

void startTestResource(const std::string& name, const std::string& code) {
    std::vector<uint8_t> file;
    putTestString(file, name);
    putTestString(file, "client.lua");
    file.insert(file.end(), code.begin(), code.end());
    scripts::onBlob(3, file);
    std::vector<uint8_t> start;
    putTestString(start, name);
    putTestString(start, "client.lua");
    scripts::onBlob(4, start);
}

int drawingTest() {
    scripts::Env env;
    env.log = [](const char* line) {
        std::printf("%s\n", line);
        if (std::strstr(line, "script error")) ++g_errors;
    };
    env.measureResourceText = [](const std::string& text, float size) { return static_cast<float>(text.size()) * size; };
    env.enabled = false;
    scripts::init(env, ".");
    startTestResource("scripts_off", "DrawVimpRect(0, 0, 1, 1, 0, 1)");
    if (scripts::running() != 0 || !scripts::drawCommands().empty()) ++g_errors;
    scripts::reset();

    env.enabled = true;
    scripts::init(env, ".");
    scripts::beginDrawFrame();
    startTestResource("first", R"lua(
        assert(MeasureVimpText("abc", 10, "plain") == 30)
        assert(not pcall(MeasureVimpText, "x", 10, "plain\0bad"))
        assert(not pcall(MeasureVimpText, string.rep("a", 257), 10, "plain"))
        assert(not pcall(DrawVimpText, "a\0b", 0, 0, 10, "plain", 0, 1, 0))
        assert(not pcall(DrawVimpRect, 0/0, 0, 1, 1, 0, 1))
        assert(not pcall(DrawVimpRect, 0, 0, -1, 1, 0, 1))
        assert(not pcall(DrawVimpRect, 0, 0, 1, 1, 0, 2))
        assert(not pcall(DrawVimpText, "a", 0, 0, 10, "plain", 0, 1, 3))
        DrawVimpRect(1, 2, 30, 40, 0xabcdef, 0.5)
        DrawVimpText("hello", 3, 4, 12, "plain", 0xffffff, 1, 2)
        AddEventHandler("onResourceStop", function() DrawVimpRect(0, 0, 1, 1, 0, 1) end)
    )lua");
    startTestResource("second", "DrawVimpRect(5, 6, 7, 8, 0, 1)");
    const auto& cmds = scripts::drawCommands();
    if (cmds.size() != 3 || cmds[0].resource != "first" || cmds[0].kind != resource_draw::Command::Rect ||
        cmds[0].width != 30 || cmds[1].text != "hello" || cmds[1].align != 2 || cmds[2].resource != "second") ++g_errors;
    scripts::onBlob(5, std::vector<uint8_t>{'f','i','r','s','t'});
    if (cmds.size() != 1 || cmds[0].resource != "second") ++g_errors;
    scripts::beginDrawFrame();
    if (!cmds.empty()) ++g_errors;
    startTestResource("limit", R"lua(
        for i = 1, 256 do MeasureVimpText("x", 10, "plain") end
        assert(not pcall(DrawVimpRect, 0, 0, 1, 1, 0, 1))
    )lua");
    if (!cmds.empty()) ++g_errors;
    scripts::reset();
    startTestResource("reset_limit", "assert(not pcall(DrawVimpRect, 0, 0, 1, 1, 0, 1))");
    scripts::beginDrawFrame();
    startTestResource("again", R"lua(
        for i = 1, 256 do DrawVimpRect(0, 0, 1, 1, 0, 1) end
        assert(not pcall(MeasureVimpText, "x", 10, "plain"))
    )lua");
    if (cmds.size() != 256) ++g_errors;
    scripts::reset();
    if (!cmds.empty()) ++g_errors;
    std::printf(g_errors ? "drawing test failed: %d\n" : "drawing test passed\n", g_errors);
    return g_errors ? 1 : 0;
}

int settingTest() {
    char temp[MAX_PATH], dir[MAX_PATH];
    if (!GetTempPathA(MAX_PATH, temp) || !GetTempFileNameA(temp, "vis", 0, dir) ||
        !DeleteFileA(dir) || !CreateDirectoryA(dir, nullptr)) {
        std::printf("cannot create isolated test directory\n");
        return 1;
    }
    scripts::Env env;
    env.nuiIngame = false;
    env.log = [](const char* line) {
        std::printf("%s\n", line);
        if (std::strstr(line, "script error")) ++g_errors;
    };
    scripts::init(env, dir);
    const std::string first = R"lua(
        assert(not pcall(RegisterVimpSetting, "", "Label", "boolean", false))
        assert(not pcall(RegisterVimpSetting, "bad/name", "Label", "boolean", false))
        assert(not pcall(RegisterVimpSetting, "a", "bad\0label", "boolean", false))
        assert(not pcall(RegisterVimpSetting, "a", "\255", "boolean", false))
        assert(not pcall(RegisterVimpSetting, "a", "\194\133", "boolean", false))
        assert(not pcall(RegisterVimpSetting, "a", "\226\128\174", "boolean", false))
        assert(not pcall(RegisterVimpSetting, "a", "Label", "number", false))
        assert(not pcall(RegisterVimpSetting, "a", "Label", "boolean", 1))
        assert(not pcall(GetVimpSetting, "missing"))
        assert(not pcall(SetResourceKvp, "__vimp_setting:show", "1"))
        assert(not pcall(GetResourceKvpString, "__vimp_setting:show"))
        RegisterVimpSetting("show", "Show panel", "boolean", false)
        assert(not GetVimpSetting("show"))
        assert(not pcall(RegisterVimpSetting, "show", "Duplicate", "boolean", false))
        local changes = 0
        AddEventHandler("onVimpSettingChanged", function(name, value)
            assert(name == "show" and value == GetVimpSetting(name))
            changes = changes + 1
        end)
        RegisterCommand("checksetting", function()
            assert(changes == 1 and GetVimpSetting("show"))
        end)
    )lua";
    startTestResource("setting_a", first);
    startTestResource("setting_b", R"lua(
        RegisterVimpSetting("show", "Other setting", "boolean", false)
        AddEventHandler("onVimpSettingChanged", function() error("event escaped resource") end)
    )lua");
    auto rows = scripts::settingRows();
    if (rows.size() != 2 || rows[0].value || rows[1].value || !scripts::toggleSetting(rows[0].id)) ++g_errors;
    scripts::tick();
    if (!scripts::command("checksetting")) ++g_errors;
    rows = scripts::settingRows();
    if (rows.size() != 2 || !rows[0].value || rows[1].value) ++g_errors;
    const uint64_t stale = rows[0].id;
    if (!scripts::toggleSetting(stale)) ++g_errors;
    scripts::onBlob(5, std::vector<uint8_t>{'s','e','t','t','i','n','g','_','a'});
    if (scripts::toggleSetting(stale) || scripts::settingRows().size() != 1) ++g_errors;
    startTestResource("setting_a", R"lua(
        RegisterVimpSetting("show", "Show panel", "boolean", false)
        assert(GetVimpSetting("show"))
        AddEventHandler("onVimpSettingChanged", function() error("stale event") end)
    )lua");
    scripts::tick();
    rows = scripts::settingRows();
    if (rows.size() != 2 || rows[0].value || !rows[1].value) ++g_errors;
    scripts::reset();
    if (!scripts::settingRows().empty()) ++g_errors;
    startTestResource("limit", R"lua(
        for i = 1, 16 do RegisterVimpSetting("s" .. i, "Label", "boolean", false) end
        assert(not pcall(RegisterVimpSetting, "overflow", "Label", "boolean", false))
    )lua");
    if (scripts::settingRows().size() != 16) ++g_errors;
    scripts::reset();
    for (int i = 0; i < 8; ++i) {
        startTestResource("cap" + std::to_string(i), R"lua(
            for i = 1, 16 do RegisterVimpSetting("s" .. i, "Label", "boolean", false) end
        )lua");
    }
    startTestResource("overflow", R"lua(
        assert(not pcall(RegisterVimpSetting, "s", "Label", "boolean", false))
    )lua");
    if (scripts::settingRows().size() != 128) ++g_errors;
    scripts::reset();
    startTestResource("Case", R"lua(RegisterVimpSetting("show", "Upper", "boolean", false))lua");
    startTestResource("case", R"lua(RegisterVimpSetting("show", "Lower", "boolean", true))lua");
    rows = scripts::settingRows();
    if (rows.size() != 2 || !scripts::toggleSetting(rows[0].id) || !scripts::toggleSetting(rows[1].id)) ++g_errors;
    scripts::tick();
    scripts::reset();
    startTestResource("Case", R"lua(
        RegisterVimpSetting("show", "Upper", "boolean", false)
        assert(GetVimpSetting("show"))
    )lua");
    startTestResource("case", R"lua(
        RegisterVimpSetting("show", "Lower", "boolean", true)
        assert(not GetVimpSetting("show"))
    )lua");
    scripts::reset();
    const std::string file = std::string(dir) + "\\vimp-kvp-setting_a.txt";
    const std::string caseFile = std::string(dir) + "\\vimp-kvp-Case.txt";
    if (!DeleteFileA(file.c_str()) || !DeleteFileA(caseFile.c_str()) || !RemoveDirectoryA(dir)) {
        std::printf("cannot clean isolated test directory %s\n", dir);
        ++g_errors;
    }
    std::printf(g_errors ? "setting test failed: %d\n" : "setting test passed\n", g_errors);
    return g_errors ? 1 : 0;
}

}  // namespace

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc > 1 && std::strcmp(argv[1], "--draw-test") == 0) return drawingTest();
    if (argc > 1 && std::strcmp(argv[1], "--setting-test") == 0) return settingTest();
    std::string addr = argc > 1 ? argv[1] : "127.0.0.1:7799";
    int seconds = argc > 2 ? atoi(argv[2]) : 12;
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    g_s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    u_long nb = 1;
    ioctlsocket(g_s, FIONBIO, &nb);
    g_server.sin_family = AF_INET;
    size_t colon = addr.find(':');
    g_server.sin_port = htons(static_cast<u_short>(atoi(addr.c_str() + colon + 1)));
    inet_pton(AF_INET, addr.substr(0, colon).c_str(), &g_server.sin_addr);

    scripts::Env env;
    env.sendBlob = [](uint8_t kind, const std::vector<uint8_t>& body) { sendBlob(kind, body); };
    env.pending = []() { return g_tx.pending.size(); };
    env.log = [](const char* line) {
        printf("%s\n", line);
        if (strstr(line, "script error")) ++g_errors;
    };
    // No game here: native_prompts stays off, but with debug it says which prompts the scripts registered.
    native_prompts::init(0, 0, [](const char* line) {
        printf("%s\n", line);
        if (strstr(line, " registered by ")) ++g_prompts;
    }, true);
    env.myServerId = []() { return g_id; };
    env.myName = []() { return std::string("scripts_test"); };
    static bool fakeRemote = getenv("VIMP_TEST_REMOTE") != nullptr;
    static uint64_t began = GetTickCount64();
    env.remotes = []() {
        std::vector<scripts::Env::Remote> out;
        uint64_t t = GetTickCount64() - began;
        if (fakeRemote && g_id >= 0 && t < 8000) {
            Entity ped;
            ped.a = t < 4000 ? 0x3333u : 0x4444u;  // the copy is made again: another ped
            ped.b = 1;
            out.push_back({g_id + 1, "Other", ped});
        }
        return out;
    };
    char tmp[MAX_PATH];
    GetTempPathA(MAX_PATH, tmp);
    if (getenv("VIMP_TEST_JS")) {
        char exe[MAX_PATH];
        GetModuleFileNameA(nullptr, exe, MAX_PATH);
        std::string dir = exe;
        env.js = true;
        env.jsDir = dir.substr(0, dir.find_last_of("\\/") + 1) + "v8\\";
    }
    if (getenv("VIMP_TEST_CS")) {
        char exe[MAX_PATH];
        GetModuleFileNameA(nullptr, exe, MAX_PATH);
        std::string dir = exe;
        env.cs = true;
        // VIMP_TEST_CS_DENY: the test server is not one C# may run for (cs= names another): its .net.dll files
        // must be left out, as a server that sends C# to a game whose player did not name it.
        env.csAllowed = getenv("VIMP_TEST_CS_DENY") ? +[]() { return false; } : +[]() { return true; };
        env.csDir = dir.substr(0, dir.find_last_of("\\/") + 1) + "cs\\";
        if (const char* root = getenv("VIMP_TEST_DOTNET")) {
            // hostfxr is loaded by full path: a relative one (third_party\dotnet, as CSHARP.md says) is made whole here.
            char full[MAX_PATH];
            const DWORD got = GetFullPathNameA(root, MAX_PATH, full, nullptr);
            env.dotnetDir = got > 0 && got < MAX_PATH ? full : root;
        }
    }
    scripts::init(env, tmp);

    uint64_t start = GetTickCount64(), lastHello = 0, lastPing = 0;
    while (GetTickCount64() - start < static_cast<uint64_t>(seconds) * 1000) {
        uint64_t now = GetTickCount64();
        receive();
        if (g_id < 0 && now - lastHello >= 300) {
            Writer w(HELLO);
            w.put<uint16_t>(kVersion);
            w.str("scripts_test");
            // As vimp.asi sends it: an empty install key, an empty password, a session number, then our version.
            // A server with vimp_min_client_version (its own version by default) turns a HELLO without one away.
            w.put<uint8_t>(0);
            w.put<uint8_t>(0);
            w.put<uint64_t>(1);
            const char* ver = VIMP_VERSION_STR;
            w.put<uint8_t>(static_cast<uint8_t>(std::strlen(ver)));
            for (const char* p = ver; *p; ++p) w.put<uint8_t>(static_cast<uint8_t>(*p));
            send(w);
            lastHello = now;
        }
        if (now - lastPing >= 1000) {
            Writer w(PING);
            w.put<uint64_t>(now);
            send(w);
            lastPing = now;
        }
        scripts::tick();
        if (g_id >= 0) g_tx.due(now, 32, [](const Writer& w) { send(w); });
        if (g_rx.ackDue) {
            send(g_rx.ack());
            g_rx.ackDue = false;
        }
        static uint64_t lastStat = 0;
        if (now - lastStat >= 1000) {
            lastStat = now;
            printf("t=%llus rel=%d blobs: event %d file %d start %d state %d convar %d latent %d\n", (unsigned long long)((now - start) / 1000),
                   g_rels, g_blobs[2], g_blobs[3], g_blobs[4], g_blobs[6], g_blobs[7], g_blobs[15]);
        }
        Sleep(16);
    }
    {
        const voice::Scripted& v = voice::scripted();
        printf("voice from scripts: %s, channel %d, %zu listened, target %s (%zu channels, %zu players), heard at %.1f m\n",
               v.active ? "set" : "not set", v.channel, v.listens.size(), v.hasTarget ? "set" : "none",
               v.targetChannels.size(), v.targetPlayers.size(), v.proximity);
    }
    send(Writer(BYE));
    printf("resources running: %zu, natives called: %d, script errors: %d, prompts registered: %d\n", scripts::running(), g_nativeCalls,
           g_errors, g_prompts);
    if (fakeRemote)
        printf("blips: %d added, %d removed, last removed %llu\n", g_blipsAdded, g_blipsRemoved, (unsigned long long)g_lastRemoved);
    return scripts::running() > 0 && g_errors == 0 ? 0 : 1;
}
