// console.h: the F8 console, as in FiveM. console_key (F8) opens and closes it; console=0: none.
//
// - The console shows commands and their responses. Debug > Show client log opts into the separate vimp.log feed.
//   Errors are red, warnings amber and commands aqua. PgUp/PgDn scroll; Ctrl+L empties the F8 history.
// - A line is a command: the console's own (help, clear, resmon, settings, cmdlist, say, quit), a setting of this game
//   (debug, fps, tags...: the name alone says or turns it over, with a value sets it, until the game closes), a test
//   command (ents, mark, clearworld, tasks, scripts, controls: with debug on; they were the chat's until 2026-12-14),
//   one of the chat's (players, time, ping...: as /players in the chat), a command of a client resource
//   (RegisterCommand), else the server's (sent as /<line> in the chat, as FiveM's console does).
// - Tab completes the command; Up/Down: the lines typed before; the line edits as the chat's does (chatedit.h).
// - resmon: a panel with what each resource takes: in this game, ms of its Lua per frame and memory; on the server
//   (KIND_RESMON_ASK, once a second while it shows), ms per second and memory, for a player its access lists allow
//   command.resmon (`add_ace group.admin command allow` covers it).
// - F8 is also VODKA's vehicle camera: the layer does not see console_key (keyfilter, phone.h), whatever is open.
//
// Included by vimp.cpp after phone.h; console::frame runs after settings::frame, console::step on the tick (the
// commands need the game's thread), console::onKey on ViceHook's input thread.
#pragma once
#include "concore.h"
#include "contoolbar.h"

namespace console {

bool g_enabled = true;
int g_key = VK_F8;
std::atomic<bool> g_open{false};
std::mutex g_mu;                // the line, the history, the names for Tab (the key thread and the game's)
chatedit::Line g_line;
chatedit::History g_hist;
std::vector<std::string> g_names;  // every command name, for Tab and the hints (made on the game's thread)
std::string g_tabBase;
int g_tabNext = -1;
wchar_t g_dead = 0;
std::atomic<int> g_scroll{0};   // lines back from the newest
bool g_showClientLog = false;  // game thread: the full client log feed is opt-in each session
uint64_t g_lastEdit = 0;
DWORD g_closingKey = 0;         // the key that closed it, still held: the game must not get it
int g_holdFrames = 0;
std::mutex g_qMu;
std::vector<std::string> g_queue;  // lines typed, run by step
constexpr size_t kMaxChars = 400;
contoolbar::State g_toolbar;      // protected by g_mu, like the entry line
bool g_mouseDrain = false;        // game thread only, keeps a held console click from gameplay

void enqueueToolbar(const char* command) {
    if (!command) return;
    std::lock_guard<std::mutex> q(g_qMu);
    if (g_queue.size() >= 32) return;
    g_queue.push_back(command);   // the same dispatch and ACLs as typing at the prompt
    g_conLog.push(std::string("> ") + command, concore::TYPED);
    g_scroll = 0;
}

contoolbar::Pointer g_pointer;    // protected by g_mu, like the toolbar

// The left button as Windows has it. user32's GetAsyncKeyState answers "up" for every key while the console is open:
// blockGameInput(VH_BLOCK_KEYBOARD) hooks the function itself, for us too. win32u's is what user32's calls.
bool leftDown() {
    using KeyFn = SHORT(WINAPI*)(int);
    static const KeyFn direct = [] {
        HMODULE m = GetModuleHandleW(L"win32u.dll");
        return m ? reinterpret_cast<KeyFn>(GetProcAddress(m, "NtUserGetAsyncKeyState")) : nullptr;
    }();
    return ((direct ? direct(VK_LBUTTON) : GetAsyncKeyState(VK_LBUTTON)) & 0x8000) != 0;
}

bool ownsMouse() {
    if (!gameInFront() || nui::cursorTaken()) { g_mouseDrain = false; return false; }
    if (g_open) { g_mouseDrain = leftDown(); return true; }
    const bool held = g_mouseDrain;
    if (!leftDown()) g_mouseDrain = false;
    return held;  // Blocks the mouse through the release frame if the console closed mid-click.
}


void reply(const std::string& s, concore::Level l = concore::REPLY) { g_conLog.push(s, l); }
void warn(const std::string& s) { reply(s, concore::WARN); }

// ---- settings -----------------------------------------------------------------------------------------------
struct Setting {
    const char* name;
    const char* what;
    bool* b = nullptr;
    float* f = nullptr;
    float lo = 0, hi = 0;
};

std::vector<Setting>& settingsList() {
    static std::vector<Setting> s = {
        {"debug", "the F11 panel, the marks over remote players and the test commands", &g_cfg.debug},
        {"prompt_debug", "the game prompts' state and labels in vimp.log", &g_cfg.promptDebug},
        {"fps", "a frames-a-second counter", &ui::g_fpsShown},
        {"cl_drawperf", "a strip with FPS, ping, packet loss, CPU, GPU, its temperature and memory", &perf::g_strip},
        {"perfgraph", "graphs of the last minute: FPS, CPU, GPU, its temperature and memory", &perf::g_graph},
        {"netgraph", "graphs of the last minute: ping, jitter, packet loss, data in and out", &perf::g_net},
        {"tag_range", "no name tag past this many metres", nullptr, &ui::s.tagRange, 10, 2000},
        {"ui_scale", "everything of VI:MP bigger or smaller", nullptr, &ui::s.scale, 0.5f, 3},
    };
    return s;
}

Setting* findSetting(const std::string& name) {
    for (Setting& s : settingsList())
        if (name == s.name) return &s;
    return nullptr;
}

std::string valueText(const Setting& s) {
    if (s.b) return *s.b ? "1" : "0";
    char b[32];
    snprintf(b, sizeof b, "%g", *s.f);
    return b;
}

void setting(Setting& s, const std::vector<std::string>& w) {
    if (w.size() < 2) {
        if (s.b) *s.b = !*s.b;  // the name alone: an on/off one turns over
        reply(std::string(s.name) + " = " + valueText(s) + "  (" + s.what + ")");
    } else if (s.b) {
        int v = concore::onOff(w[1]);
        if (v < 0) { warn(std::string(s.name) + ": 0 or 1"); return; }
        *s.b = v == 1;
        reply(std::string(s.name) + " = " + valueText(s));
    } else {
        char* end = nullptr;
        float v = std::strtof(w[1].c_str(), &end);
        if (end == w[1].c_str() || *end || v < s.lo || v > s.hi) {
            char b[96];
            snprintf(b, sizeof b, "%s: a number from %g to %g", s.name, s.lo, s.hi);
            warn(b);
            return;
        }
        *s.f = v;
        reply(std::string(s.name) + " = " + valueText(s));
    }
    logf("console: %s=%s (until the game closes; vimp.ini keeps it)", s.name, valueText(s).c_str());
    if (s.b == &g_cfg.debug && g_cfg.debug) g_debugShown = true;
}

// ---- resmon -------------------------------------------------------------------------------------------------
bool g_resmon = false;
std::vector<concore::Row> g_mine, g_srv;
uint64_t g_mineAt = 0, g_askedAt = 0, g_firstAsk = 0, g_answerAt = 0;
int g_srvStatus = -1;  // -1: no answer yet; else RESMON_* (proto/src/blob.rs)
constexpr uint8_t KIND_RESMON_ASK = 36, KIND_RESMON = 37;
constexpr uint8_t RESMON_OK = 0, RESMON_DENIED = 1, RESMON_NO_SCRIPTS = 2;

void onResmon(const std::vector<uint8_t>& body) {
    uint8_t status = 0;
    std::vector<concore::Row> rows;
    if (!concore::readResmon(body.data(), body.size(), status, rows)) {
        logf("console: a resmon answer we could not read (%zu bytes)", body.size());
        return;
    }
    concore::sortRows(rows);
    g_srv = std::move(rows);
    g_srvStatus = status;
    g_answerAt = nowMs();
}

void resmonStep(uint64_t now) {
    if (!g_resmon) return;
    if (now - g_mineAt >= 500) {
        g_mineAt = now;
        g_mine.clear();
        for (const scripts::Usage& u : scripts::usage()) g_mine.push_back({u.name, u.msPerFrame, u.peakMs, u.memKb});
        concore::sortRows(g_mine);
    }
    if (g_myId >= 0 && now - g_askedAt >= 1000) {
        g_askedAt = now;
        if (!g_firstAsk) g_firstAsk = now;
        sendBlob(KIND_RESMON_ASK, {});
    }
}

void resmonCommand(const std::vector<std::string>& w) {
    int v = w.size() > 1 ? concore::onOff(w[1]) : -1;
    g_resmon = v < 0 ? !g_resmon : v == 1;
    g_srvStatus = -1;
    g_firstAsk = g_askedAt = g_mineAt = 0;
    g_srv.clear();
    reply(g_resmon ? "resmon: on (resmon again: off)" : "resmon: off");
}

void resmonTable(float x, float& y, float w, const char* title, const char* unit, const std::vector<concore::Row>& rows,
                 const std::string& empty) {
    using namespace kit;
    const float px = std::round(u(15)), rowH = u(20);
    const float cMem = x + w - u(12), cPeak = cMem - u(96), cMs = cPeak - u(86);
    text(title, x + u(12), y, u(14), XBOLD, kAqua, 1, 0, false, 100);
    auto right = [&](const std::string& s, float at, uint32_t c) { plain(s, at - plainMeasure(s, px), y, px, c, 1); };
    y += u(4);
    right(unit, cMs, kMist2);
    right("peak", cPeak, kMist2);
    right("memory", cMem, kMist2);
    y += rowH;
    if (rows.empty()) {
        plain(empty, x + u(12), y, px, kMist, 1);
        y += rowH;
        return;
    }
    float ms = 0;
    uint64_t kb = 0;
    size_t shown = 0;
    for (const concore::Row& r : rows) {
        ms += r.ms;
        kb += r.kb;
        if (shown++ >= 14) continue;
        std::string name = r.name.size() > 26 ? r.name.substr(0, 25) + "~" : r.name;
        plain(name, x + u(12), y, px, kSand, 1);
        right(concore::msText(r.ms), cMs, r.ms >= 1.0f ? kDanger : (r.ms >= 0.3f ? kWarn : kSand));
        right(concore::msText(r.peakMs), cPeak, kMist);
        right(concore::memText(r.kb), cMem, kMist);
        y += rowH;
    }
    char b[96];
    snprintf(b, sizeof b, "%zu resource(s)%s", rows.size(), rows.size() > 14 ? " (the 14 busiest shown)" : "");
    plain(b, x + u(12), y, px, kMist2, 1);
    right(concore::msText(ms), cMs, kMist);
    right(concore::memText(static_cast<uint32_t>(std::min<uint64_t>(kb, UINT32_MAX))), cMem, kMist);
    y += rowH;
}

void drawResmon(uint64_t now) {
    if (!g_resmon) return;
    using namespace kit;
    const float w = u(470), x = W - w - u(24);
    // Under the console when it is open (it takes the top 44%), else a third of the way down.
    float y = g_open ? u(16) + std::round(H * 0.44f) + u(12) : std::round(H * 0.36f);
    const float top = y;
    // The panel first, its height from the rows (a frame late is not seen).
    static float lastH = u(200);
    rect(x, top, w, lastH, kNight0, 0.86f);
    rect(x, top, u(3), lastH, kAqua, 1);
    y += u(8);
    text("RESMON", x + u(12), y, u(18), BLACK_IT, kSand, 1, 0, false, 40);
    y += u(30);
    resmonTable(x, y, w, "THIS GAME", "ms/frame", g_mine, scripts::running() ? "measuring..." : "no resources running");
    y += u(8);
    std::string srvEmpty;
    if (g_myId < 0) srvEmpty = "not in a server";
    else if (g_srvStatus == RESMON_DENIED) srvEmpty = "only for its admins (command.resmon)";
    else if (g_srvStatus == RESMON_NO_SCRIPTS) srvEmpty = "it runs no scripts";
    else if (g_srvStatus < 0 && g_firstAsk && now - g_firstAsk > 4000) srvEmpty = "no answer: an older server";
    else if (g_srvStatus < 0) srvEmpty = "asking...";
    else srvEmpty = "no resources running";
    resmonTable(x, y, w, "SERVER", "ms/s", g_srvStatus == RESMON_OK ? g_srv : std::vector<concore::Row>{}, srvEmpty);
    lastH = y - top + u(8);
}

// ---- the commands -------------------------------------------------------------------------------------------
// Every name Tab knows: the console's, the settings, the chat's, the client resources' and the server's.
std::vector<std::string> allNames() {
    std::vector<std::string> n;
    for (const concore::Spec& s : concore::specs())
        if (s.kind != concore::TEST || g_cfg.debug) n.push_back(s.name);
    for (const Setting& s : settingsList()) n.push_back(s.name);
    for (const chatcmd::Spec& s : chatcmd::specs())
        if (s.where == chatcmd::LOCAL && std::string(s.name) != "help" && std::string(s.name) != "clear") n.push_back(s.name);
    for (const std::string& c : scripts::commandNames()) n.push_back(concore::lower(c));
    for (const std::string& c : ui::serverChat().commands) n.push_back(c);
    std::sort(n.begin(), n.end());
    n.erase(std::unique(n.begin(), n.end()), n.end());
    return n;
}

void help(const std::vector<std::string>& w) {
    if (w.size() > 1) {
        std::string c = concore::lower(w[1]);
        if (const concore::Spec* s = concore::find(c)) {
            reply(c + (s->args[0] ? std::string(" ") + s->args : "") + " · " + s->what +
                  (s->kind == concore::TEST ? " (with debug on)" : ""));
        } else if (const Setting* s = findSetting(c)) {
            reply(c + (s->b ? " [0 | 1]" : " [value]") + " · " + s->what + " (now " + valueText(*s) + ")");
        } else if (const chatcmd::Spec* s = chatcmd::find(c)) {
            reply(c + (s->args[0] ? std::string(" ") + s->args : "") + " · " + s->what);
        } else {
            warn("no command " + c + " here: help lists them");
        }
        return;
    }
    std::string own, tests, sets;
    for (const concore::Spec& s : concore::specs()) (s.kind == concore::TEST ? tests : own) += std::string(" ") + s.name;
    for (const Setting& s : settingsList()) sets += std::string(" ") + s.name;
    reply("Console:" + own);
    reply("Settings (the name alone says or turns it over; with a value sets it, until the game closes):" + sets);
    reply("Tests (with debug on):" + tests + (g_cfg.debug ? "" : "  [debug is off: debug 1]"));
    reply("cmdlist: every command, the chat's, the resources' and the server's too. help <command>: how to use it.");
    reply("Tab completes, Up/Down: lines typed before, PgUp/PgDn scroll, Ctrl+L empties, F8 or Esc closes.");
}

void cmdlist() {
    std::string chat, res, srv;
    for (const chatcmd::Spec& s : chatcmd::specs())
        if (s.where == chatcmd::LOCAL) chat += std::string(" ") + s.name;
    for (const std::string& c : scripts::commandNames()) res += " " + c;
    chatcmd::ServerChat sc = ui::serverChat();
    for (const std::string& c : sc.commands) srv += " " + c;
    std::string own;
    for (const concore::Spec& s : concore::specs()) own += std::string(" ") + s.name;
    for (const Setting& s : settingsList()) own += std::string(" ") + s.name;
    reply("Console:" + own);
    reply("Chat's (here without the /):" + chat);
    reply("Client resources':" + (res.empty() ? std::string(" none") : res));
    reply("Server's:" + (sc.listed ? (srv.empty() ? std::string(" none") : srv) : std::string(" it does not list them (an older one)")));
}

void onDevtools(const std::vector<uint8_t>& body) {
    if (body.empty() || body[0] != 1) warn("nui_devtools: this server turns DevTools off (vimp_nui_devtools off; vimp.nui_devtools allows them)");
    else if (nui::openDevTools()) reply("opening NUI DevTools window...");
    else warn("no NUI window running yet (join a server with a resource page first)");
}

// Sends `line` to the server as a chat line ("/kick 3" is its command).
void toServer(const std::string& line) {
    if (g_myId < 0) { warn("not in a server"); return; }
    sendBlob(8, std::vector<uint8_t>(line.begin(), line.end()));  // KIND_CHAT
    logf("console: sent to the server: %s", line.c_str());
}

// Open the local log as text in the Windows editor, never execute it or use a resource-provided path.
void openLog() {
    const std::wstring path = kit::wide(g_dir + g_logName);
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY) || path.find(L'"') != path.npos) {
        warn("open_log: no client log is available");
        return;
    }
    wchar_t system[MAX_PATH] = {};
    UINT n = GetSystemDirectoryW(system, MAX_PATH);
    if (!n || n >= MAX_PATH) { warn("open_log: cannot find the Windows text editor"); return; }
    const std::wstring editor = std::wstring(system, n) + L"\\notepad.exe";
    std::wstring command = L"\"" + editor + L"\" \"" + path + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(editor.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        warn("open_log: could not start the Windows text editor");
        return;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    reply("open_log: opened the local client log");
}

// A line typed, on the game's thread.
void run(const std::string& raw, uint64_t now) {
    std::string line = raw;
    while (!line.empty() && (line[0] == ' ' || line[0] == '/')) line.erase(0, 1);
    std::vector<std::string> w = concore::words(line);
    if (w.empty()) return;
    const std::string cmd = concore::lower(w[0]);
    if (const concore::Spec* s = concore::find(cmd)) {
        if (s->kind == concore::TEST) {
            if (!g_cfg.debug) { warn(cmd + ": a test command: debug 1 first"); return; }
            const std::string l = "/" + cmd + (line.size() > w[0].size() ? line.substr(w[0].size()) : "");
            if (entsCommand(l) || markCommand(l) || phone::command(l) || clearworld::command(l) || actionprobe::command(l) ||
                gamescripts::command(l))
                return;
            warn(cmd + ": did not take " + line);
            return;
        }
        if (cmd == "help") help(w);
        else if (cmd == "clear") { g_conLog.clear(); g_scroll = 0; }
        else if (cmd == "console_log") {
            if (w.size() == 2 && concore::lower(w[1]) == "toggle") {
                g_showClientLog = !g_showClientLog;
            } else if (w.size() > 1) {
                const int enabled = concore::onOff(w[1]);
                if (w.size() != 2 || enabled < 0) { warn("usage: console_log [0 | 1 | toggle]"); return; }
                g_showClientLog = enabled != 0;
            }
            g_scroll = 0;
            reply(g_showClientLog ? "F8: client log visible. Disable it in Debug > Show client log."
                                  : "F8: client log hidden. vimp.log is still being written.");
        }
        else if (cmd == "resmon") resmonCommand(w);
        else if (cmd == "open_log") openLog();
        else if (cmd == "profiler") {
            for (const std::string& l : scripts::profiler(w)) reply(l);
        }
        else if (cmd == "nui_devtools") {
            if (nuiDevtoolsOff() && g_myId >= 0) {
                sendBlob(KIND_DEVTOOLS_ASK, {});
                reply("nui_devtools: asking this server (vimp.nui_devtools)...");
            } else if (nui::openDevTools()) reply("opening NUI DevTools window...");
            else warn("no NUI window running yet (join a server with a resource page first)");
        }
        else if (cmd == "nui_profile") {
            if (nuiDevtoolsOff()) warn("nui_profile: this server turns NUI diagnostics off");
            else if (!nui::toggleProfile()) warn("no NUI window running yet (join a server with a resource page first)");
        }
        else if (cmd == "settings") {
            for (const Setting& st : settingsList()) reply(std::string(st.name) + " = " + valueText(st) + "  (" + st.what + ")");
        } else if (cmd == "cmdlist") cmdlist();
        else if (cmd == "say") {
            std::string t = concore::rest(line);
            if (t.empty()) warn("say <text>");
            else toServer(t);
        } else if (cmd == "quit") {
            logf("console: quit");
            TerminateProcess(GetCurrentProcess(), 0);
        }
        return;
    }
    if (Setting* s = findSetting(cmd)) { setting(*s, w); return; }
    // The chat's own (/players, /time...): their answers go to the chat and vimp.log, so here too.
    if (const chatcmd::Spec* s = chatcmd::find(cmd); s && s->where == chatcmd::LOCAL && !chatcmd::has(ui::serverChat().commands, cmd)) {
        if (chatcmds::line("/" + line, now)) return;
    }
    if (scripts::command(line)) return;
    chatcmd::ServerChat sc = ui::serverChat();
    if (!sc.listed || chatcmd::has(sc.commands, cmd)) { toServer("/" + line); return; }
    warn("no command " + cmd + " here or on this server: help lists them");
}

// ---- keys (ViceHook's input thread) --------------------------------------------------------------------------
void close(DWORD key) {
    g_open = false;
    ui::g_consoleOpen = false;
    g_closingKey = key;
    g_hist.reset();
    g_toolbar.reset();
}

void onKey(DWORD key, WORD, BYTE scan, BOOL, BOOL, BOOL wasDown, BOOL isUp) {
    // In-game pages: a page holding the keyboard gets the keys, not us (the page window in front
    // used to keep them from the game's window).
    if (!isUp && nui::keyboardTaken()) return;
    if (isUp) {
        if (g_closingKey && key == g_closingKey) { g_closingKey = 0; g_holdFrames = 6; }
        return;
    }
    if (!g_enabled) return;
    if (key <= VK_XBUTTON2 && key != VK_CANCEL && static_cast<int>(key) != g_key) return;  // a mouse button is no typing: it would close the open menu
    if (!g_open) {
        if (static_cast<int>(key) == g_key && !wasDown && !ui::g_typing && !ui::g_menuOpen && !g_closingKey) {
            std::lock_guard<std::mutex> lk(g_mu);
            g_open = true;
            ui::g_consoleOpen = true;
            g_tabNext = -1;
            g_toolbar.reset();
            g_pointer.reset();
            g_dead = 0;
            g_lastEdit = nowMs();
            blockGameInput(VH_BLOCK_KEYBOARD);
        }
        return;
    }
    std::lock_guard<std::mutex> lk(g_mu);
    if (static_cast<int>(key) == g_key && !wasDown) { close(key); return; }
    if (key == VK_ESCAPE) {
        if (wasDown) return;
        if (g_toolbar.menu >= 0) g_toolbar.hide();
        else close(key);
        return;
    }
    const bool shift = ui::modHeld(VK_SHIFT) || ui::modHeld(VK_LSHIFT) || ui::modHeld(VK_RSHIFT);
    const bool ctrl = ui::modHeld(VK_CONTROL) || ui::modHeld(VK_LCONTROL) || ui::modHeld(VK_RCONTROL);
    const bool alt = ui::modHeld(VK_MENU) || ui::modHeld(VK_LMENU) || ui::modHeld(VK_RMENU);
    if (ctrl && !alt && key == 'M') {
        if (!wasDown) {
            if (g_toolbar.menu < 0) g_toolbar.nextMenu(1);
            else g_toolbar.hide();
        }
        return;
    }
    if (g_toolbar.menu >= 0) {
        switch (key) {
        case VK_LEFT: g_toolbar.nextMenu(-1); return;
        case VK_RIGHT: g_toolbar.nextMenu(1); return;
        case VK_UP: g_toolbar.nextRow(-1); return;
        case VK_DOWN: g_toolbar.nextRow(1); return;
        case VK_RETURN: case VK_SPACE:
            if (!wasDown) enqueueToolbar(g_toolbar.activate());
            return;
        }
        g_toolbar.hide();  // Ordinary typing returns focus to the prompt and keeps the character.
    }
    g_lastEdit = nowMs();
    if (key != VK_TAB) g_tabNext = -1;
    switch (key) {
    case VK_RETURN:
        if (wasDown) return;
        if (!g_line.text.empty()) {
            g_conLog.push("> " + g_line.text, concore::TYPED);
            g_hist.push(g_line.text);
            std::lock_guard<std::mutex> q(g_qMu);
            if (g_queue.size() < 32) g_queue.push_back(g_line.text);
        }
        g_hist.reset();
        g_line.clear();
        g_scroll = 0;
        return;
    case VK_LEFT: g_line.left(shift, ctrl); g_dead = 0; return;
    case VK_RIGHT: g_line.right(shift, ctrl); g_dead = 0; return;
    case VK_HOME: g_line.home(shift); return;
    case VK_END: g_line.end(shift); return;
    case VK_BACK: g_line.backspace(ctrl); g_dead = 0; return;
    case VK_DELETE: g_line.del(ctrl); return;
    case VK_UP: g_hist.up(g_line); return;
    case VK_DOWN: g_hist.down(g_line); return;
    case VK_PRIOR: g_scroll += 10; return;  // clamped by the frame, which knows how many lines there are
    case VK_NEXT: g_scroll = std::max(0, g_scroll - 10); return;
    case VK_TAB: {
        // The first word only: the one that fits, else what all that fit share; again: each that fits in turn.
        if (g_line.text.find(' ') != std::string::npos) return;
        if (g_tabNext < 0) g_tabBase = g_line.text;
        std::vector<std::string> fit = concore::matches(g_tabBase, g_names);
        if (fit.empty()) return;
        if (g_tabNext < 0) {
            std::string done = fit.size() == 1 ? fit[0] + " " : concore::shared(fit);
            if (done.size() > g_line.text.size()) { g_line.set(done); return; }
        }
        g_tabNext = (g_tabNext + 1) % static_cast<int>(fit.size());
        g_line.set(fit[static_cast<size_t>(g_tabNext)]);
        return;
    }
    }
    if (ctrl && !alt) {
        switch (key) {
        case 'A': g_line.selectAll(); break;
        case 'C': if (g_line.hasSel()) ui::setClipboard(g_line.selected()); break;
        case 'X': if (g_line.hasSel() && ui::setClipboard(g_line.selected())) g_line.eraseSel(); break;
        case 'V': g_line.insert(ui::clipboardText(), kMaxChars); break;
        case 'L': g_conLog.clear(); g_scroll = 0; break;
        }
        return;
    }
    bool dead = false;
    std::wstring wc = ui::keyChars(key, scan, dead);
    if (wc.empty()) return;
    if (dead) { g_dead = wc[0]; return; }
    if (g_dead) { wc = ui::compose(g_dead, wc[0]) + wc.substr(1); g_dead = 0; }
    std::wstring keep;
    for (wchar_t c : wc)
        if (c >= 0x20 && c != 0x7F) keep += c;
    if (!keep.empty()) g_line.insert(kit::narrow(keep), kMaxChars);
}

void load() {
    g_enabled = iniString("console", "1") != "0";
    std::string k = iniString("console_key", "F8");
    if (int vk = keyByName(k)) g_key = vk;
    else logf("console: console_key=%s is not a key (a letter, a digit or F1-F24): F8", k.c_str());
    keyboardHandlerRegister(onKey);
    // F8 is VODKA's vehicle camera (and F5-F10 the layer's): the layer must not see the console's key.
    if (g_enabled && g_key >= VK_F1 && g_key <= VK_F24) keyfilter::g_extra.push_back(g_key);
    logf("console: %s on %s (console=0: none)", g_enabled ? "on" : "off", k.c_str());
    reply("VI:MP console. help: the commands. resmon: what each resource takes.");
}

// ---- every tick: the lines typed (natives work here) ----------------------------------------------------------
void step(uint64_t now) {
    std::vector<std::string> q;
    {
        std::lock_guard<std::mutex> lk(g_qMu);
        q.swap(g_queue);
    }
    for (const std::string& l : q) run(l, now);
    resmonStep(now);
    for (const std::string& l : scripts::profilerSaid()) reply(l);
}

// Screen input is converted into the same client-sized coordinate space as the overlay.
void drawToolbar(const contoolbar::Layout& layout) {
    using namespace kit;
    HWND window = GetForegroundWindow();
    POINT pt{};
    RECT r{};
    bool at = gameInFront() && !nui::cursorTaken() && window && GetCursorPos(&pt) &&
              ScreenToClient(window, &pt) && GetClientRect(window, &r) && r.right > 0 && r.bottom > 0;
    int dx = 0, dy = 0;
    mouseblock::takeMotion(dx, dy);
    if (at) {
        CURSORINFO ci{sizeof ci};
        const bool visible = GetCursorInfo(&ci) && (ci.flags & CURSOR_SHOWING) && ci.hCursor;
        g_pointer.step(pt.x, pt.y, visible, dx, dy, static_cast<float>(r.right), static_cast<float>(r.bottom));
    } else {
        g_pointer.reset();
    }
    const float mx = at ? g_pointer.x * W / r.right : -1;
    const float my = at ? g_pointer.y * H / r.bottom : -1;
    at = at && mx >= 0 && my >= 0 && mx < W && my < H;
    enqueueToolbar(g_toolbar.pointer(layout, mx, my, leftDown(), at));
    const int hot = at ? g_toolbar.hit(layout, mx, my) : -1;
    const auto button = [&](const contoolbar::Bounds& b, const std::string& label, bool active, bool hover) {
        rect(b.x, b.y, b.w, b.h, active || hover ? kNight2 : kNight0, 0.98f);
        if (active || hover) rect(b.x, b.y + b.h - u(2), b.w, u(2), kAqua, active ? 1 : .55f);
        const float font = std::min(u(14), b.w / 6);
        text(label, b.x + u(9), b.y + std::max(0.0f, (b.h - font * 1.3f) / 2),
             font, SEMI, active || hover ? kSand : kMist, 1, 0, false, 100);
    };
    for (int i = 0; i < contoolbar::menuCount; ++i)
        button(layout.header(i), contoolbar::menus[i].label, i == g_toolbar.menu, i == hot);
    for (int i = 0; i < g_toolbar.count(); ++i) {
        const auto& item = g_toolbar.item(i);
        const std::string cmd = item.command ? item.command : "";
        const bool checked = (cmd == "console_log toggle" && g_showClientLog) ||
                             (cmd == "debug" && g_cfg.debug) || (cmd == "prompt_debug" && g_cfg.promptDebug) ||
                             (cmd == "fps" && ui::g_fpsShown) || (cmd == "cl_drawperf" && perf::g_strip) ||
                             (cmd == "perfgraph" && perf::g_graph) || (cmd == "netgraph" && perf::g_net) || (cmd == "resmon" && g_resmon);
        button(layout.entry(g_toolbar.menu, i), std::string(checked ? "[x] " : "") + item.label,
               i == g_toolbar.row, hot == contoolbar::menuCount + i);
    }
    if (at) {  // The game can hide the OS cursor; the toolbar still shows the hit point.
        rect(mx, my, u(2), u(12), kSand);
        rect(mx, my, u(9), u(2), kSand);
    }
}

// ---- every frame, after settings::frame ------------------------------------------------------------------------
void drawPanel(uint64_t now) {
    using namespace kit;
    const float x = u(16), y = u(16), w = W - u(32), h = std::round(H * 0.44f);
    const float px = std::round(u(16)), rowH = u(21), barH = u(36), headH = u(34);
    rect(x, y, w, h, kNight0, 0.93f);
    // The head: the name, and what the keys do.
    text("CONSOLE", x + u(14), y + u(8), u(18), BLACK_IT, kSand, 1, 0, false, 40);
    text("CTRL+M MENUS · TAB COMPLETES · PGUP/PGDN SCROLL · F8 CLOSES", x + w - u(14), y + u(11), u(13), SEMI, kMist2, 1, 2,
         false, 100);
    stripe(x, y + headH, w * 0.25f, u(3), 1);
    // The lines, newest at the bottom.
    const float menuRow = std::min(u(26), std::max(12.0f, (h - headH - u(12)) / 6));
    const contoolbar::Layout toolbar(x + u(8), y + headH + u(5), w - u(16), menuRow, u(112), u(232));
    const float top = toolbar.y + menuRow + u(8), barY = y + h - barH - u(8);
    const int rows = std::max(1, static_cast<int>((barY - top - u(6)) / rowH));
    const int total = static_cast<int>(g_conLog.size(g_showClientLog));
    int scroll = std::clamp(g_scroll.load(), 0, std::max(0, total - rows));
    g_scroll = scroll;
    std::vector<concore::Line> lines = g_conLog.tail(static_cast<size_t>(rows), static_cast<size_t>(scroll), g_showClientLog);
    // Long lines are cut: about how many characters fit, from the face's average width.
    static float avg = 0;
    static float avgPx = 0;
    if (avgPx != px) { avgPx = px; avg = std::max(1.0f, plainMeasure("abcdefghijklmnopqrstuvwxyz ABCDEFGHIJKL 0123456789:.", px) / 52.0f); }
    const size_t fits = static_cast<size_t>(std::max(10.0f, (w - u(40)) / avg));
    float ly = barY - u(6) - rowH * static_cast<float>(lines.size());
    for (const concore::Line& l : lines) {
        uint32_t c = l.level == concore::ERR ? kDanger : l.level == concore::WARN ? kWarn : l.level == concore::TYPED ? kAqua
                   : l.level == concore::REPLY ? kSand : kMist;
        std::string t = l.text;
        if (chatedit::count(t) > fits) {
            size_t at = 0, n = 0;
            while (at < t.size() && n < fits - 1) { at = chatedit::nextChar(t, at); ++n; }
            t = t.substr(0, at) + "~";
        }
        plain(t, x + u(16), ly, px, c, 1);
        ly += rowH;
    }
    if (scroll > 0) {
        char b[48];
        snprintf(b, sizeof b, "%d LINES BELOW · PGDN", scroll);
        text(b, x + w - u(14), barY - u(24), u(13), XBOLD, kSun, 1, 2, false, 100);
    }
    // The entry line.
    std::lock_guard<std::mutex> lk(g_mu);
    rect(x + u(8), barY, w - u(16), barH, kNight2, 1);
    rect(x + u(8), barY, u(3), barH, kAqua, 1);
    const float tx = x + u(24), ty = barY + (barH - px * 1.25f) / 2;
    plain(">", tx, ty, px, kAqua, 1);
    const float ex = tx + u(18);
    const std::string& e = g_line.text;
    // The names that fit the first word, on the right.
    float room = x + w - u(24) - ex;
    if (!e.empty() && e.find(' ') == std::string::npos) {
        std::vector<std::string> fit = concore::matches(g_tabNext >= 0 ? g_tabBase : e, g_names);
        std::string hint;
        for (size_t i = 0; i < fit.size() && i < 8; ++i) hint += (i ? "  " : "") + fit[i];
        if (fit.size() > 8) hint += "  +" + std::to_string(fit.size() - 8);
        if (!hint.empty()) {
            float hw = plainMeasure(hint, std::round(u(14)));
            plain(hint, x + w - u(24) - hw, barY + (barH - u(14) * 1.25f) / 2, std::round(u(14)), kMist2, 1);
            room -= hw + u(16);
        }
    }
    // The text, its end in view when it is longer than the bar.
    size_t from = 0;
    while (from < g_line.cur && plainMeasure(e.substr(from, g_line.cur - from), px) > room) from = chatedit::nextChar(e, from);
    auto at = [&](size_t i) { i = std::max(i, from); return ex + plainMeasure(e.substr(from, i - from), px); };
    if (g_line.hasSel()) {
        float a0 = at(g_line.selLo()), a1 = at(g_line.selHi());
        rect(a0, barY + u(7), a1 - a0, barH - u(14), kAqua, 0.42f);
    }
    std::string shown = e.substr(from);
    while (!shown.empty() && plainMeasure(shown, px) > room) shown.resize(chatedit::prevChar(shown, shown.size()));
    plain(shown, ex, ty, px, kSand, 1);
    if (now - g_lastEdit < 600 || (now / 530) % 2 == 0) rect(std::round(at(g_line.cur)), barY + u(8), u(2), barH - u(16), kAqua, 1);
    drawToolbar(toolbar);
}

void frame(uint64_t now) {
    static bool loaded = false;
    if (!loaded) { load(); loaded = true; }
    drawResmon(now);
    perf::frame(now, g_open ? kit::u(16) + std::round(kit::H * 0.44f) : 0.0f);
    if (g_open) {
        {
            std::vector<std::string> names = allNames();  // on this thread: the resources' commands live here
            std::lock_guard<std::mutex> lk(g_mu);
            g_names.swap(names);
        }
        blockGameInput(VH_BLOCK_KEYBOARD);
        drawPanel(now);
    } else if (g_closingKey || g_holdFrames > 0) {
        // The key that closed it is still down, or just went up: the game must not see it.
        blockGameInput(VH_BLOCK_KEYBOARD);
        if (g_closingKey && !(GetAsyncKeyState(static_cast<int>(g_closingKey)) & 0x8000) && !(GetKeyState(static_cast<int>(g_closingKey)) & 0x8000)) {
            g_closingKey = 0;
            g_holdFrames = 6;
        }
        if (!g_closingKey && g_holdFrames > 0) --g_holdFrames;
    }
}

}  // namespace console
