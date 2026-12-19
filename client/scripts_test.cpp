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
#include <filesystem>
#include <fstream>
#include <iterator>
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
int g_shotAnswers = 0;  // TakeVimpScreenshot answers seen by the drawing test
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

int g_quits = 0;

int quitTest() {
    scripts::Env env;
    env.log = [](const char* line) {
        std::printf("%s\n", line);
        if (std::strstr(line, "script error")) ++g_errors;
    };
    env.quit = []() { ++g_quits; };
    scripts::init(env, ".");
    startTestResource("quitter", "ExecuteCommand('quit')");
    if (g_quits != 1) ++g_errors;
    startTestResource("own_quit", R"lua(
        RegisterCommand('quit', function() print('own quit ran') end, false)
        ExecuteCommand('quit')
    )lua");
    if (g_quits != 1) ++g_errors;
    scripts::reset();
    std::printf(g_errors ? "quit test failed: %d (quit %d times)\n" : "quit test passed\n", g_errors, g_quits);
    return g_errors ? 1 : 0;
}

int drawingTest() {
    scripts::Env env;
    env.log = [](const char* line) {
        std::printf("%s\n", line);
        if (std::strstr(line, "script error")) ++g_errors;
        // TakeVimpScreenshot with no game frame drawn on: answered through its callback, with no picture.
        if (std::strstr(line, "shot answer: nil not drawn")) ++g_shotAnswers;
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
        assert(PressVimpPhoneButton() == false)  -- no game: nothing to press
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

    // Screenshots: no game here, so each one is answered with an error, once, to the resource that asked.
    startTestResource("camera", R"lua(
        local function answer(data, err)
            print("shot answer: " .. tostring(data) .. " " .. ((err or ""):find("not drawn") and "not drawn" or tostring(err)))
        end
        assert(TakeVimpScreenshot({ width = 640, quality = 0.8 }, answer) > 0)
        assert(TakeVimpScreenshot(answer) > 0)
        TakeVimpScreenshot()  -- no callback: answered and forgotten
    )lua");
    scripts::tick();
    scripts::tick();
    if (g_shotAnswers != 2) {
        std::printf("screenshots: %d answers, 2 expected\n", g_shotAnswers);
        ++g_errors;
    }
    scripts::reset();
    std::printf(g_errors ? "drawing test failed: %d\n" : "drawing test passed\n", g_errors);
    return g_errors ? 1 : 0;
}

int g_blocked = 0, g_settings = 0, g_pauses = 0;

int pauseTest() {
    scripts::Env env;
    env.log = [](const char* line) {
        std::printf("%s\n", line);
        if (std::strstr(line, "script error")) ++g_errors;
    };
    env.blockPause = []() { ++g_blocked; };
    env.openFrontend = [](bool settings) { ++(settings ? g_settings : g_pauses); };
    scripts::init(env, ".");
    startTestResource("pause", R"lua(
        DisableControlAction(0, 200, true)
        DisableControlAction(0, 199, true)
        DisableControlAction(0, 200, false)
        DisableControlAction(0, 21, true)
        ActivateFrontendMenu(GetHashKey('FE_MENU_VERSION_LANDING_KEYMAPPING_MENU'), false, -1)
        ActivateFrontendMenu(GetHashKey('FE_MENU_VERSION_LANDING_MENU'), false, -1)
        ActivateFrontendMenu(GetHashKey('FE_MENU_VERSION_MP_PAUSE'), false, -1)
    )lua");
    if (g_blocked != 2 || g_settings != 2 || g_pauses != 1) ++g_errors;
    scripts::reset();
    std::printf(g_errors ? "pause test failed: %d (blocked %d, settings %d, pause %d)\n" : "pause test passed\n", g_errors,
                g_blocked, g_settings, g_pauses);
    return g_errors ? 1 : 0;
}

std::vector<std::string> g_shownLines, g_fileLines;

int countLines(const std::vector<std::string>& lines, const char* text) {
    int n = 0;
    for (const auto& l : lines) n += l.find(text) != std::string::npos;
    return n;
}

void expectLines(const std::vector<std::string>& lines, const char* text, int n) {
    const int got = countLines(lines, text);
    if (got == n) return;
    std::printf("expected %d of \"%s\", got %d\n", n, text, got);
    ++g_errors;
}

int errorTest() {
    scripts::Env env;
    env.log = [](const char* line) {
        std::printf("%s\n", line);
        g_shownLines.push_back(line);
    };
    env.logFile = [](const char* line) { g_fileLines.push_back(line); };
    scripts::init(env, ".");
    startTestResource("quiet", "error('before anyone listens')");
    expectLines(g_shownLines, "script error: [quiet] quiet/client.lua:1: before anyone listens", 1);
    startTestResource("listener", R"lua(
        AddEventHandler('onClientScriptError', function(e)
            print(('heard %s|%s|%s|%s|%s|%d|%s'):format(e.resource, e.runtime, e.message, e.file, e.line, e.count, GetInvokingResource()))
            assert(e.stack:find(e.message, 1, true))
            if e.message:find('hide') then CancelEvent() end
            if e.message:find('trap') then error('inside the handler') end
        end)
        AddEventHandler('plain', function() end)
        TriggerEvent('plain')
        assert(not WasEventCanceled())
        AddEventHandler('stopme', function() TriggerEvent('plain') CancelEvent() end)
        TriggerEvent('stopme')
        assert(WasEventCanceled())
    )lua");
    startTestResource("broken", R"lua(
        AddEventHandler('broken:show', function() error('show me') end)
        AddEventHandler('broken:hide', function() error('hide me') end)
        AddEventHandler('broken:trap', function() error('a trap') end)
        AddEventHandler('broken:table', function() local t = nil; print(t.x) end)
        AddEventHandler('broken:bare', function() error('no place', 0) end)
        CreateThread(function() while true do Wait(0) error('in a thread') end end)
    )lua");
    startTestResource("syntax", "local = 4");
    startTestResource("trigger", R"lua(
        for i = 1, 50 do TriggerEvent('broken:show') TriggerEvent('broken:hide') end
        TriggerEvent('broken:trap')
        TriggerEvent('broken:table')
        TriggerEvent('broken:bare')
    )lua");
    for (int i = 0; i < 5; ++i) scripts::tick();
    expectLines(g_shownLines, "heard broken|lua|show me|broken/client.lua|2|1|broken", 1);
    expectLines(g_shownLines, "script error: [broken] broken/client.lua:2: show me", 50);
    expectLines(g_shownLines, "heard broken|lua|hide me|broken/client.lua|3|1|broken", 1);
    expectLines(g_shownLines, "script error: [broken] broken/client.lua:3: hide me", 0);
    expectLines(g_fileLines, "script error: [broken] broken/client.lua:3: hide me", 50);
    expectLines(g_shownLines, "heard broken|lua|a trap|broken/client.lua|4|1|broken", 1);
    expectLines(g_shownLines, "inside the handler", 1);
    expectLines(g_shownLines, "heard listener", 0);
    expectLines(g_shownLines, "a nil value (local 't')|broken/client.lua|5|1|broken", 1);
    expectLines(g_shownLines, "heard broken|lua|no place|broken/client.lua|6|1|broken", 1);
    expectLines(g_shownLines, "heard broken|lua|in a thread|broken/client.lua|7|1|broken", 1);
    expectLines(g_shownLines, "heard syntax|lua|<name> expected near '='|syntax/client.lua|1|1|syntax", 1);
    scripts::reset();
    std::printf(g_errors ? "error test failed: %d\n" : "error test passed\n", g_errors);
    return g_errors ? 1 : 0;
}

// The F8 console's `profiler` on real resources: what it records, and the file it saves (in a folder of the test's).
int profilerTest() {
    scripts::Env env;
    env.log = [](const char* line) {
        std::printf("%s\n", line);
        g_shownLines.push_back(line);
    };
    scripts::init(env, ".");
    const auto dir = std::filesystem::temp_directory_path() / ("vimp-prof-" + std::to_string(GetCurrentProcessId()));
    SetEnvironmentVariableW(L"LOCALAPPDATA", dir.c_str());
    auto say = [](std::vector<std::string> words) {
        for (const auto& l : scripts::profiler(words)) {
            std::printf("%s\n", l.c_str());
            g_shownLines.push_back(l);
        }
    };
    say({"profiler", "record", "5"});
    expectLines(g_shownLines, "no resources running", 1);
    startTestResource("bank", "exports('pay', function(n)\n return n + 1 end)");
    say({"profiler", "save", "early"});
    expectLines(g_shownLines, "nothing recorded yet", 1);
    say({"profiler", "record", "3"});
    say({"profiler", "record", "3"});
    expectLines(g_shownLines, "A recording is already taking place", 1);
    scripts::tick();
    startTestResource("shop", R"lua(CreateThread(function()
            while true do ProfilerEnterScope('stock') Wait(0) ProfilerExitScope() end
        end)
        AddEventHandler('buy', function()
            ProfilerEnterScope('price') exports.bank:pay(1) ProfilerExitScope()
            print('recording: ' .. tostring(ProfilerIsRecording()))
        end)
        SetTimeout(0, function() TriggerEvent('buy') end)
    )lua");
    say({"profiler", "save", "half"});
    expectLines(g_shownLines, "it is still recording", 1);
    for (int i = 0; i < 4; ++i) {
        scripts::tick();
        Sleep(2);
    }
    expectLines(g_shownLines, "recording: true", 1);
    for (const auto& l : scripts::profilerSaid()) g_shownLines.push_back(l);
    expectLines(g_shownLines, "Stopped the recording after 3 frames", 1);
    say({"profiler", "status"});
    expectLines(g_shownLines, "Recording: No", 1);
    say({"profiler", "save", "shop"});
    expectLines(g_shownLines, "Saved: ", 1);
    std::ifstream f(dir / "ViMP" / "profiles" / "shop.json", std::ios::binary);
    const std::string j((std::istreambuf_iterator<char>(f)), {});
    f.close();
    for (const char* name : {"load [client.lua] (shop)", "tick (shop)", "tick (bank)", "shop/client.lua:1", "stock", "shop/client.lua:8",
                             "event [buy] (shop)", "shop/client.lua:4", "price", "export [pay] from shop (bank)", "bank/client.lua:1", "frame 3"})
        if (j.find(std::string("{\"name\":\"") + name + "\"") == std::string::npos) {
            std::printf("FAIL: no %s in the recording\n", name);
            ++g_errors;
        }
    if (j.find("vimp/") != std::string::npos) std::printf("FAIL: our own wrappers are named\n"), ++g_errors;
    if (g_errors) std::printf("%s\n", j.c_str());
    scripts::reset();
    std::filesystem::remove_all(dir);
    std::printf(g_errors ? "profiler test failed: %d\n" : "profiler test passed\n", g_errors);
    return g_errors ? 1 : 0;
}

std::vector<scripts::Env::Networked> g_net;
std::vector<Entity> g_pools[5];
std::vector<int> g_asked;
int g_netReads = 0, g_poolReads = 0;

int networkTest() {
    const auto thing = [](uint64_t n) {
        Entity e;
        e.a = n;
        e.b = 1;
        return e;
    };
    scripts::Env env;
    env.log = [](const char* line) {
        std::printf("%s\n", line);
        g_shownLines.push_back(line);
        if (std::strstr(line, "script error")) ++g_errors;
    };
    env.myServerId = []() { return 5; };
    env.myName = []() { return std::string("me"); };
    env.remotes = []() { return std::vector<scripts::Env::Remote>{{9, "Other", Entity{}}}; };
    env.networked = []() { ++g_netReads; return g_net; };
    env.pool = [](int type) { ++g_poolReads; return g_pools[type]; };
    env.askControl = [](int net) { g_asked.push_back(net); };
    scripts::init(env, ".");
    g_net = {{thing(0x10), 5, 5, false}, {thing(0x20), 9, 9, false}, {thing(0x30), 300, 5, true}, {thing(0x40), 301, 9, true},
             {thing(0x50), 302, 0, true}, {thing(0x70), 303, 77, true}};
    g_pools[2] = {thing(0x30), thing(0x40), thing(0x50), thing(0x60)};
    g_pools[3] = {thing(0x10), thing(0x20)};
    startTestResource("net", R"lua(
        local mine, theirs, kept = NetToVeh(300), NetworkGetEntityFromNetworkId(301), NetworkGetEntityFromNetworkId('302')
        local cars = GetGamePool('CVehicle')
        local alone = cars[4]
        print('ids', VehToNet(mine), NetworkGetNetworkIdFromEntity(theirs), PedToNet(NetToPed(5)), PedToNet(NetToPed(9)), VehToNet(alone))
        print('exist', NetworkDoesNetworkIdExist(300), NetworkDoesEntityExistWithNetworkId(400), NetworkGetEntityIsNetworked(kept),
            NetworkGetEntityIsNetworked(alone))
        print('owners', GetPlayerServerId(NetworkGetEntityOwner(mine)), GetPlayerServerId(NetworkGetEntityOwner(theirs)), NetworkGetEntityOwner(kept),
            GetPlayerServerId(NetworkGetEntityOwner(alone)), NetworkGetEntityOwner(0), GetPlayerServerId(NetworkGetEntityOwner(NetToVeh(303))))
        print('control', NetworkHasControlOfEntity(mine), NetworkHasControlOfEntity(theirs), NetworkHasControlOfEntity(kept),
            NetworkHasControlOfEntity(alone), NetworkHasControlOfNetworkId(300), NetworkHasControlOfNetworkId(301), NetworkHasControlOfNetworkId(400))
        print('request', NetworkRequestControlOfEntity(mine), NetworkRequestControlOfEntity(theirs), NetworkRequestControlOfNetworkId(302),
            NetworkRequestControlOfEntity(alone), NetworkRequestControlOfNetworkId(400))
        print('pools', #cars, #GetGamePool('CPed'), #GetGamePool('CObject'), #GetGamePool('CPickup'), #GetGamePool('nothing'), #GetGamePool())
        for _, bad in ipairs({ 0, -1, 1.5, 70000, 2 ^ 40, 0 / 0, 'x', {}, false }) do
            assert(NetworkGetEntityFromNetworkId(bad) == 0 and NetworkGetNetworkIdFromEntity(bad) == 0)
            assert(not NetworkDoesNetworkIdExist(bad) and not FindNextPed(bad))
            EndFindPed(bad)
        end
        assert(NetworkGetEntityFromNetworkId() == 0 and VehToNet() == 0 and not NetworkHasControlOfEntity())
        local seen = {}
        local find, car = FindFirstVehicle()
        repeat
            seen[#seen + 1] = car == cars[#seen + 1]
            local more
            more, car = FindNextVehicle(find)
        until not more
        EndFindVehicle(find)
        print('find', table.concat({ tostring(seen[1]), tostring(seen[4]), #seen }, ' '), FindNextVehicle(find))
        local none, object = FindFirstObject()
        print('empty', object, FindNextObject(none))
        for i = 1, 40 do FindFirstPed() end
        print('old find', (FindNextObject(none)))
        CreateThread(function()
            while true do
                Wait(0)
                if NetworkHasControlOfEntity(theirs) and #GetGamePool('CVehicle') == 1 then return print('handed over', VehToNet(theirs)) end
            end
        end)
    )lua");
    expectLines(g_shownLines, "ids 300 301 5 9 0", 1);
    expectLines(g_shownLines, "exist true false true false", 1);
    expectLines(g_shownLines, "owners 5 9 -1 5 -1 77", 1);
    expectLines(g_shownLines, "control true false false true true false false", 1);
    expectLines(g_shownLines, "request true false false true false", 1);
    expectLines(g_shownLines, "pools 4 2 0 0 0 0", 1);
    expectLines(g_shownLines, "find true true 4 false 0", 1);
    expectLines(g_shownLines, "empty 0 false 0", 1);
    expectLines(g_shownLines, "old find false", 1);
    if (g_asked != std::vector<int>{301, 302} || g_netReads != 1 || g_poolReads != 3) {
        std::printf("asked %zu, read the ids %d times and the pools %d times\n", g_asked.size(), g_netReads, g_poolReads);
        ++g_errors;
    }
    scripts::tick();
    expectLines(g_shownLines, "handed over", 0);
    g_net[3].owner = 5;
    g_pools[2].resize(1);
    Sleep(2);
    scripts::tick();
    expectLines(g_shownLines, "handed over 301", 1);
    scripts::reset();
    std::printf(g_errors ? "network test failed: %d\n" : "network test passed\n", g_errors);
    return g_errors ? 1 : 0;
}

}  // namespace

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc > 1 && std::strcmp(argv[1], "--profiler-test") == 0) return profilerTest();
    if (argc > 1 && std::strcmp(argv[1], "--quit-test") == 0) return quitTest();
    if (argc > 1 && std::strcmp(argv[1], "--network-test") == 0) return networkTest();
    if (argc > 1 && std::strcmp(argv[1], "--draw-test") == 0) return drawingTest();
    if (argc > 1 && std::strcmp(argv[1], "--pause-test") == 0) return pauseTest();
    if (argc > 1 && std::strcmp(argv[1], "--error-test") == 0) return errorTest();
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
    static Entity ownPed;
    ownPed.a = 0x1111;
    ownPed.b = 0x2222;
    env.networked = []() {
        std::vector<scripts::Env::Networked> out;
        if (g_id >= 0) out.push_back({ownPed, g_id, g_id, false});
        return out;
    };
    env.pool = [](int type) { return type == 3 ? std::vector<Entity>{ownPed} : std::vector<Entity>{}; };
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
    if (const char* host = getenv("VIMP_TEST_NUI")) env.nuiHost = host;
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
