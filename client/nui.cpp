// NUI (see nui.h): the vimp.asi side of resource pages.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include "nui.h"

#include "dui_surface.h"
#include "gamewindow.h"
#include "game_view.h"
#include "nui_surface.h"
#include "page_texture.h"
#include "serverkeys.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <set>
#include <utility>
#include <vector>

namespace nui {
namespace {

// Frame kinds (cli/src/nui.rs has the same).
enum : uint8_t {
    TO_FILE = 1,
    TO_PAGE = 2,
    TO_DROP = 3,
    TO_MESSAGE = 4,
    TO_FOCUS = 5,
    TO_REPLY = 6,
    FROM_CALL = 10,
    FROM_HELLO = 11,
    FROM_LOG = 13,
    FROM_CONSOLE = 17,
    TO_DEVTOOLS = 14,
    FROM_SURFACE = 15,  // in-game mode: picture section, width, height, frame event, input section, input event
    TO_SURFACE_OFF = 16,  // in-game mode failed here: the helper goes back to the window over the game
    FROM_GAME_VIEW = 18,  // first local game view request, shared section named after the helper PID
    TO_ZINDEX = 19,
    TO_RAW_ROUTE = 20,
    // CreateDui (cli/src/dui.rs); a helper older than it ignores them
    TO_DUI_OPEN = 50,
    TO_DUI_CLOSE = 51,
    TO_DUI_URL = 52,
    TO_DUI_MESSAGE = 53,
    TO_DUI_MOUSE = 54,
    FROM_DUI_SURFACE = 55,  // number, picture section, width, height, frame event
    FROM_DUI_FAILED = 56,   // number, why
    FROM_MEDIA_ASK = 40,  // the microphone and the webcam (nui_media.h)
    TO_MEDIA_ANSWER = 41,
    FROM_MEDIA_LIVE = 42,
    TO_MEDIA_REVOKE = 43,
};
// The player's own pages (personal.h), apart from the resources' (an older page window ignores these kinds).
enum : uint8_t { TO_PFILE = 7, TO_PPAGE = 8, TO_PDROP = 9, TO_PMESSAGE = 12 };

constexpr uint32_t kMaxFrameBytes = 64u * 1024u * 1024u;
const char* const kUiPageMarker = "__vimp_ui_page";

std::string g_exe;
void (*g_log)(const char*) = nullptr;
SOCKET g_listen = INVALID_SOCKET, g_sock = INVALID_SOCKET;
HANDLE g_proc = nullptr;
DWORD g_procId = 0;
bool g_failed = false;     // the helper could not start: no pages this session (said once)
std::string g_out, g_in;   // bytes waiting to go, bytes read and not yet a whole frame
size_t g_outOff = 0, g_inOff = 0;  // read cursors: O(N) drain instead of O(N^2) erase(0, ...) shifts
ResourceStartup* g_startup = nullptr;
std::set<std::string> g_pages;
std::map<std::string, std::set<std::string>> g_rawRoutes;
std::set<std::string> g_personal;  // the player's own pages shown
struct Dui {
    uint32_t id = 0;  // 0: free
    std::string res;  // whose
    uint32_t w = 0, h = 0, tw = 0, th = 0;
    bool drawn = false;
};
Dui g_duis[pagetex::kDuiSlots];
uint32_t g_duiLast = 0;
std::set<std::string> g_duiFiles;  // resources whose files went over for a DUI
std::map<std::string, bool> g_keepInputByRes;
std::string g_focusRes;    // the resource that holds the focus ("" none)
bool g_kb = false, g_cursor = false;
bool g_kbSuspended = false;   // suspendKeyboard
nui_media::Permissions g_media;
std::string g_mediaFile;
bool g_ingameWanted = false;  // in-game pages: the helper is asked for it (--surface)
bool g_ingame = false;        // and it said it does it (FROM_SURFACE): pages are drawn in the game
uint64_t g_logWindowStart = 0;
int g_logWindowCount = 0;
void (*g_said)(const std::string&, int, const std::string&) = nullptr;
uint64_t g_saidSince = 0;
int g_saidCount[2] = {};
bool (*g_devtoolsOff)() = nullptr;
std::vector<PageError> g_errors;
const char* const kDevtoolsVars[] = {"VIMP_NUI_DEVTOOLS", "WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS"};

void log(const std::string& s) {
    if (g_log) g_log(("nui: " + s).c_str());
}

void put(std::string& o, const std::string& field) {
    uint32_t n = static_cast<uint32_t>(field.size());
    o.append(reinterpret_cast<const char*>(&n), 4);
    o += field;
}

void frameTo(std::string& out, uint8_t kind, std::initializer_list<const std::string*> fields) {
    size_t bodyLen = 1;
    for (const std::string* f : fields) bodyLen += 4 + f->size();
    out.reserve(out.size() + 4 + bodyLen);
    uint32_t n = static_cast<uint32_t>(bodyLen);
    out.append(reinterpret_cast<const char*>(&n), 4);
    out.push_back(static_cast<char>(kind));
    for (const std::string* f : fields) put(out, *f);
}

void frame(uint8_t kind, std::initializer_list<const std::string*> fields) {
    frameTo(g_out, kind, fields);
}

void compact(std::string& buf, size_t& off) {
    if (off == 0) return;
    if (off >= buf.size()) {
        buf.clear();
        off = 0;
        if (buf.capacity() > (2u << 20)) buf.shrink_to_fit();
    } else if (off >= 65536 && off * 2 >= buf.size()) {
        buf.erase(0, off);
        off = 0;
    }
}

HWND findGameHwnd() { return gamewindow::find(); }

bool gameFocusedNow() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}

bool keepInputOf(const std::string& res) {
    auto it = g_keepInputByRes.find(res);
    return it != g_keepInputByRes.end() && it->second;
}

// The focus as the game's window should route it: a suspended keyboard goes to nobody's page.
nuisurf::Focus surfaceFocus(bool keyboard, bool cursor, bool keep) {
    return nuisurf::Focus{keyboard && !g_kbSuspended, cursor, keep};
}

void sendFocus(const std::string& res, bool keyboard, bool cursor, bool keep) {
    // The window mode: only without the focus does the page window give the game the keyboard back.
    if (g_kbSuspended && !g_ingame) keyboard = cursor = false;
    // Only allow taking foreground when activation is actually requested (keyboard, or cursor without keepInput).
    // In-game mode the page window never takes it: the game's own input goes to the page (nui_surface.cpp).
    if (!g_ingame && (keyboard || (cursor && !keep)) && g_procId) AllowSetForegroundWindow(g_procId);
    nuisurf::setFocus(surfaceFocus(keyboard, cursor, keep), res);
    std::string kb = keyboard ? "1" : "0", cu = cursor ? "1" : "0", ki = keep ? "1" : "0";
    frame(TO_FOCUS, {&res, &kb, &cu, &ki});
}

// Listens on a free local port and starts `vimp.exe nui` pointed at it and at the game's window.
void start() {
    if (g_proc || g_failed) return;
    const bool off = g_devtoolsOff && g_devtoolsOff();
    if (g_exe.empty() || GetFileAttributesA(g_exe.c_str()) == INVALID_FILE_ATTRIBUTES) {
        g_failed = true;
        log("no vimp.exe to show resource pages (nui_host in vimp.ini, or VIMP_NUI_HOST); pages stay off");
        return;
    }
    HWND game = findGameHwnd();
    g_listen = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int len = sizeof a;
    if (g_listen == INVALID_SOCKET || bind(g_listen, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0 || listen(g_listen, 1) != 0 ||
        getsockname(g_listen, reinterpret_cast<sockaddr*>(&a), &len) != 0) {
        g_failed = true;
        log("cannot open a local port for the pages");
        return;
    }
    u_long nb = 1;
    ioctlsocket(g_listen, FIONBIO, &nb);
    char cmd[1024];
    snprintf(cmd, sizeof cmd, "\"%s\" nui --port %u --hwnd %llu --pid %lu%s", g_exe.c_str(), ntohs(a.sin_port),
             static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(game)), GetCurrentProcessId(),
             g_ingameWanted ? " --surface" : "");
    STARTUPINFOA si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    std::vector<std::pair<std::string, std::string>> hidden;
    for (const char* name : kDevtoolsVars) {
        DWORD size = GetEnvironmentVariableA(name, nullptr, 0);
        if (!size || !off) continue;
        std::string value(size, '\0');
        value.resize(GetEnvironmentVariableA(name, value.data(), size));
        hidden.emplace_back(name, value);
        SetEnvironmentVariableA(name, nullptr);
    }
    const BOOL made = CreateProcessA(nullptr, cmd, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    const DWORD error = GetLastError();
    for (auto& [name, value] : hidden) SetEnvironmentVariableA(name.c_str(), value.c_str());
    SetLastError(error);
    if (!hidden.empty()) log("this server turns DevTools off (vimp_nui_devtools off): the page window starts without VIMP_NUI_DEVTOOLS and WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS");
    if (!made) {
        g_failed = true;
        log("cannot start " + g_exe + " (error " + std::to_string(GetLastError()) + "); pages stay off");
        return;
    }
    CloseHandle(pi.hThread);
    g_proc = pi.hProcess;
    g_procId = pi.dwProcessId;
    const std::string enabled = "1";
    for (const auto& [res, routes] : g_rawRoutes)
        for (const auto& route : routes) frame(TO_RAW_ROUTE, {&res, &route, &enabled});
    log(std::string("started the page window: ") + cmd);
}

int duiIndex(uint32_t id) {
    for (int i = 0; id && i < pagetex::kDuiSlots; ++i)
        if (g_duis[i].id == id) return i;
    return -1;
}

void duiForget(int i) {
    pagetex::clear(pagetex::kSlots + i);
    duisurf::close(i);
    g_duis[i] = Dui{};
}

// The files of the resource whose page `url` is, unless they are over there already.
void duiSendFiles(const std::string& url, const FilesOf& files) {
    const std::string asked = duiResource(url);
    std::string name;
    const auto* have = asked.empty() ? nullptr : files(asked, name);
    if (!have || g_pages.count(name) || !g_duiFiles.insert(name).second) return;
    for (const auto& [p, bytes] : *have) {
        if (p == kUiPageMarker) continue;
        if (p.size() > 4 && p.compare(p.size() - 4, 4, ".lua") == 0) continue;  // scripts stay here
        frame(TO_FILE, {&name, &p, &bytes});
    }
}

void closeAll(const char* why) {
    for (int i = 0; i < pagetex::kDuiSlots; ++i)
        if (g_duis[i].id) duiForget(i);
    g_duiFiles.clear();
    gameview::close();
    if (g_sock != INVALID_SOCKET) closesocket(g_sock);
    if (g_listen != INVALID_SOCKET) closesocket(g_listen);
    g_sock = g_listen = INVALID_SOCKET;
    if (g_proc) CloseHandle(g_proc);
    g_proc = nullptr;
    g_procId = 0;
    g_out.clear();
    g_in.clear();
    g_outOff = g_inOff = 0;
    g_pages.clear();
    g_keepInputByRes.clear();
    g_focusRes.clear();
    g_kb = false;
    g_cursor = false;
    g_failed = true;
    g_ingame = false;
    g_media.clear();
    nuisurf::setFocus(nuisurf::Focus{});
    nuisurf::setShown(false);
    log(why);
}

// In-game mode: whether anything is to be shown.
void shownChanged() { nuisurf::setShown(!g_pages.empty() || !g_personal.empty()); }

// In-game mode failed on this side (nuisurf::failed: its thread has ended, hook removed): back to the window
// mode for the session, with one line in the log. The helper is told (it then shows its window over the game) and
// the focus held is sent again, now allowed to take the foreground the window mode's way.
void surfaceOff(const std::string& why) {
    gameview::close();
    g_ingame = false;
    g_ingameWanted = false;  // a later FROM_SURFACE (a picture in flight) is ignored
    nuisurf::setShown(false);
    nuisurf::setFocus(nuisurf::Focus{});
    log("in-game pages off: " + why + "; pages are shown in the window over the game");
    frame(TO_SURFACE_OFF, {});
    if (!g_focusRes.empty()) sendFocus(g_focusRes, g_kb, g_cursor, keepInputOf(g_focusRes));
}

bool takeField(const char*& p, size_t& n, std::string& out) {
    if (n < 4) return false;
    uint32_t len;
    memcpy(&len, p, 4);
    p += 4;
    n -= 4;
    if (len > n) return false;
    out.assign(p, len);
    p += len;
    n -= len;
    return true;
}

// Writes what waits in g_out, as much as the socket takes now. False: the helper is gone (closeAll was called).
bool sendQueued() {
    while (g_outOff < g_out.size()) {
        size_t rem = g_out.size() - g_outOff;
        int sent = send(g_sock, g_out.data() + g_outOff, static_cast<int>(std::min<size_t>(rem, 1 << 20)), 0);
        if (sent > 0) {
            g_outOff += static_cast<size_t>(sent);
            continue;
        }
        if (WSAGetLastError() == WSAEWOULDBLOCK) break;
        closeAll("the page window went away (send)");
        return false;
    }
    compact(g_out, g_outOff);
    return true;
}

// What the player answered goes to the helper and to the file.
void mediaStep() {
    g_media.tick(GetTickCount64());
    for (const auto& [request, allow] : g_media.takeReplies()) {
        const std::string id = std::to_string(request), yes = allow ? "1" : "0";
        frame(TO_MEDIA_ANSWER, {&id, &yes});
    }
    for (const auto& [res, kind] : g_media.takeRevoked()) {
        const std::string what = nui_media::word(kind);
        frame(TO_MEDIA_REVOKE, {&res, &what});
        log("[" + res + "] may not use the " + nui_media::device(kind) + " any more");
    }
    std::string text;
    if (g_mediaFile.empty() || !g_media.changed(text)) return;
    // Written beside it and moved over it: a crash in between keeps the old answers.
    const std::string fresh = g_mediaFile + ".new";
    FILE* f = nullptr;
    if (fopen_s(&f, fresh.c_str(), "wb") == 0 && f) {
        const bool whole = fwrite(text.data(), 1, text.size(), f) == text.size();
        if (fclose(f) == 0 && whole && MoveFileExA(fresh.c_str(), g_mediaFile.c_str(), MOVEFILE_REPLACE_EXISTING)) return;
    }
    log("cannot write " + g_mediaFile + ": the answer counts until the game closes");
}

std::string sanitizeLog(const std::string& s) {
    std::string out;
    out.reserve(std::min<size_t>(s.size(), 512));
    for (size_t i = 0; i < s.size() && out.size() < 512; ++i) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        out.push_back(c >= 0x20 && c != 0x7F ? static_cast<char>(c) : ' ');
    }
    return out;
}

}  // namespace

ResourceStartup::ResourceStartup(const std::string& res)
    : res_(res), offset_(g_out.size()), previous_(g_startup) {
    g_startup = this;
}

ResourceStartup::~ResourceStartup() {
    g_startup = previous_;
    // Nothing is sent during resource startup. Announce its routes before opening its page.
    g_out.insert(offset_, routes_);
}

#ifdef VIMP_NUI_TEST
std::string pendingFramesForTest() { return g_out; }
#endif

void init(const std::string& hostExe, void (*logFn)(const char*), bool ingame, int cursorMode, bool inFrame,
          bool (*devtoolsOff)()) {
    g_exe = hostExe;
    g_log = logFn;
    g_devtoolsOff = devtoolsOff;
    g_ingameWanted = ingame;
    nuisurf::setCursorMode(cursorMode);
    nuisurf::setDrawInFrame(inFrame);
    if (ingame)
        log(std::string("in-game pages: resource pages are drawn in the game's window once the page window can (") +
            (inFrame ? "frame: into the game's own frame" : "overlay: in a window over the game") + ")");
}

void onConsole(void (*said)(const std::string&, int, const std::string&)) { g_said = said; }

bool ingame() { return g_ingame; }

bool keyboardTaken() { return g_ingame && !g_kbSuspended && !g_focusRes.empty() && g_kb && !keepInputOf(g_focusRes); }

bool cursorTaken() { return !g_failed && !g_focusRes.empty() && g_cursor && !keepInputOf(g_focusRes); }

void page(const std::string& res, const std::string& path, const std::map<std::string, std::string>& files) {
    start();
    if (g_failed) return;
    for (auto& [p, bytes] : files) {
        if (p == kUiPageMarker) continue;
        if (p.size() > 4 && p.compare(p.size() - 4, 4, ".lua") == 0) continue;  // scripts stay here
        frame(TO_FILE, {&res, &p, &bytes});
    }
    frame(TO_PAGE, {&res, &path});
    g_pages.insert(res);
    shownChanged();
    log("page of " + res + ": " + path);
}

void drop(const std::string& res) {
    g_keepInputByRes.erase(res);
    for (const Dui& d : g_duis)
        if (d.id && d.res == res) duiDestroy(d.id);
    const bool duiFiles = g_duiFiles.erase(res) != 0;
    auto routes = g_rawRoutes.find(res);
    if (routes != g_rawRoutes.end()) {
        const std::string disabled = "0";
        if (g_proc && !g_failed)
            for (const auto& route : routes->second) frame(TO_RAW_ROUTE, {&res, &route, &disabled});
        g_rawRoutes.erase(routes);
    }
    // While it is still in g_pages: focus() ignores a resource without a page, and the game would never get its keys back.
    if (g_focusRes == res) focus(res, false, false);
    if (!g_pages.erase(res)) {
        if (duiFiles && !g_failed) frame(TO_DROP, {&res});
        return;
    }
    g_media.drop(res);
    frame(TO_DROP, {&res});
    shownChanged();
}

void rawRoute(const std::string& res, const std::string& name, bool enabled) {
    if (enabled) g_rawRoutes[res].insert(name);
    else {
        auto it = g_rawRoutes.find(res);
        if (it != g_rawRoutes.end()) {
            it->second.erase(name);
            if (it->second.empty()) g_rawRoutes.erase(it);
        }
    }
    if (g_proc && !g_failed) {
        const std::string flag = enabled ? "1" : "0";
        for (auto* startup = g_startup; startup; startup = startup->previous_) {
            if (startup->res_ == res) {
                frameTo(startup->routes_, TO_RAW_ROUTE, {&res, &name, &flag});
                return;
            }
        }
        frame(TO_RAW_ROUTE, {&res, &name, &flag});
    }
}

bool hasPage(const std::string& res) { return g_pages.count(res) != 0; }

void message(const std::string& res, const std::string& json) {
    if (g_failed || !g_pages.count(res)) return;
    frame(TO_MESSAGE, {&res, &json});
}

void zIndex(const std::string& res, int32_t value) {
    if (g_failed || !g_pages.count(res)) return;
    const std::string layer = std::to_string(value);
    frame(TO_ZINDEX, {&res, &layer});
}

void focus(const std::string& res, bool keyboard, bool cursor) {
    if (g_failed || !g_pages.count(res)) return;
    if (!keyboard && !cursor && g_focusRes != res) return;  // it held nothing
    g_focusRes = keyboard || cursor ? res : "";
    g_kb = keyboard;
    g_cursor = cursor;
    bool keep = (keyboard || cursor) ? keepInputOf(res) : false;
    sendFocus(res, keyboard, cursor, keep);
}

void keepInput(const std::string& res, bool keep) {
    g_keepInputByRes[res] = keep;
    if (!g_failed && g_focusRes == res && (g_kb || g_cursor)) {
        sendFocus(res, g_kb, g_cursor, keep);
    }
}

bool focused() { return !g_focusRes.empty(); }

bool keepingInput() { return !g_focusRes.empty() && keepInputOf(g_focusRes); }

bool helperFocused() {
    if (g_procId == 0) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == g_procId;
}

bool cursorPosition(int& x, int& y) {
    x = 0;
    y = 0;
    if (g_ingame) return nuisurf::cursorPos(x, y);
    POINT pt{};
    if (!GetCursorPos(&pt)) return false;
    HWND game = findGameHwnd();
    if (!game) return false;
    if (!ScreenToClient(game, &pt)) return false;
    x = static_cast<int>(pt.x);
    y = static_cast<int>(pt.y);
    return true;
}

bool setCursorLocation(float x, float y) {
    if (g_ingame) return gameFocusedNow() && nuisurf::placeCursor(x, y);
    HWND fg = GetForegroundWindow();
    DWORD fgPid = 0;
    GetWindowThreadProcessId(fg, &fgPid);
    if (fgPid != GetCurrentProcessId() && (g_procId == 0 || fgPid != g_procId)) return false;
    HWND game = findGameHwnd();
    if (!game) return false;
    RECT r{};
    if (!GetClientRect(game, &r)) return false;
    int w = r.right - r.left, h = r.bottom - r.top;
    if (w <= 0 || h <= 0) return false;
    float cx = std::clamp(x, 0.0f, 1.0f);
    float cy = std::clamp(y, 0.0f, 1.0f);
    POINT pt{static_cast<LONG>(cx * static_cast<float>(w)), static_cast<LONG>(cy * static_cast<float>(h))};
    if (!ClientToScreen(game, &pt)) return false;
    return SetCursorPos(pt.x, pt.y) != 0;
}

void reply(uint32_t id, const std::string& text, const std::string& metadata) {
    if (g_failed) return;
    std::string sid = std::to_string(id);
    if (metadata.empty()) frame(TO_REPLY, {&sid, &text});
    else frame(TO_REPLY, {&sid, &text, &metadata});
}

void poll(const std::function<void(const std::string&, const std::string&, const std::string&, uint32_t, const std::string&)>& call) {
    if (!g_proc || g_failed) return;
    if (g_sock == INVALID_SOCKET) {
        DWORD code = 0;
        if (GetExitCodeProcess(g_proc, &code) && code != STILL_ACTIVE) {
            closeAll(("the page window ended (code " + std::to_string(code) + ") before it connected").c_str());
            return;
        }
        SOCKET s = accept(g_listen, nullptr, nullptr);
        if (s == INVALID_SOCKET) return;
        u_long nb = 1;
        ioctlsocket(s, FIONBIO, &nb);
        BOOL nd = TRUE;
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&nd), sizeof nd);
        int bufSz = 1 << 20;
        setsockopt(s, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<const char*>(&bufSz), sizeof bufSz);
        setsockopt(s, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&bufSz), sizeof bufSz);
        g_sock = s;
        closesocket(g_listen);
        g_listen = INVALID_SOCKET;
        log("the page window connected");
    }
    if (!sendQueued()) return;
    char buf[16384];
    while (true) {
        int got = recv(g_sock, buf, sizeof buf, 0);
        if (got > 0) {
            g_in.append(buf, static_cast<size_t>(got));
            continue;
        }
        if (got == 0 || WSAGetLastError() != WSAEWOULDBLOCK) {
            closeAll("the page window went away");
            return;
        }
        break;
    }
    while (g_in.size() - g_inOff >= 4) {
        uint32_t len;
        memcpy(&len, g_in.data() + g_inOff, 4);
        if (len > kMaxFrameBytes) {
            closeAll("the page window sent an oversized frame");
            return;
        }
        if (g_in.size() - g_inOff < 4 + static_cast<size_t>(len)) break;
        const char* p = g_in.data() + g_inOff + 4;
        size_t n = len;
        uint8_t kind = n ? static_cast<uint8_t>(*p) : 0;
        ++p;
        if (n) --n;
        if (kind == FROM_CALL) {
            std::string res, name, body, id, metadata;
            if (takeField(p, n, res) && takeField(p, n, name) && takeField(p, n, body) && takeField(p, n, id)) {
                if (!n || takeField(p, n, metadata))
                    call(res, name, body, static_cast<uint32_t>(strtoul(id.c_str(), nullptr, 10)), metadata);
            }
        } else if (kind == FROM_SURFACE) {
            std::string section, w, h, frameEv, input, inputEv;
            if (g_ingameWanted && takeField(p, n, section) && takeField(p, n, w) && takeField(p, n, h) && takeField(p, n, frameEv) &&
                takeField(p, n, input) && takeField(p, n, inputEv)) {
                const unsigned long ww = strtoul(w.c_str(), nullptr, 10), hh = strtoul(h.c_str(), nullptr, 10);
                if (ww > 0 && hh > 0 && ww <= 16384 && hh <= 16384) {
                    if (!g_ingame) log("the page window draws off-screen: pages are drawn in the game's window");
                    g_ingame = true;
                    nuisurf::open(section.c_str(), static_cast<uint32_t>(ww), static_cast<uint32_t>(hh), frameEv.c_str(),
                                  input.c_str(), inputEv.c_str());
                    shownChanged();
                    if (!g_focusRes.empty()) nuisurf::setFocus(surfaceFocus(g_kb, g_cursor, keepInputOf(g_focusRes)), g_focusRes);
                }
            }
        } else if (kind == FROM_DUI_SURFACE) {
            std::string id, section, w, h, frameEv;
            if (takeField(p, n, id) && takeField(p, n, section) && takeField(p, n, w) && takeField(p, n, h) && takeField(p, n, frameEv)) {
                const unsigned long ww = strtoul(w.c_str(), nullptr, 10), hh = strtoul(h.c_str(), nullptr, 10);
                const int i = duiIndex(static_cast<uint32_t>(strtoul(id.c_str(), nullptr, 10)));
                if (i >= 0 && ww > 0 && hh > 0 && ww <= pagetex::kMaxSide && hh <= pagetex::kMaxSide) {
                    duisurf::open(i, section, static_cast<uint32_t>(ww), static_cast<uint32_t>(hh), frameEv);
                    if (g_duis[i].tw) duisurf::again(i);
                    g_duis[i].drawn = true;
                }
            }
        } else if (kind == FROM_DUI_FAILED) {
            std::string id, said;
            if (takeField(p, n, id) && takeField(p, n, said)) {
                const int i = duiIndex(static_cast<uint32_t>(strtoul(id.c_str(), nullptr, 10)));
                log("dui " + sanitizeLog(id) + (i >= 0 ? " (" + g_duis[i].res + ")" : std::string()) + ": " + sanitizeLog(said));
            }
        } else if (kind == FROM_GAME_VIEW) {
            // Announced once per helper. A page may already have closed by the time we poll.
            if (g_ingameWanted && !gameview::open(g_procId))
                log("cannot open the game view section");
        } else if (kind == FROM_CONSOLE) {
            std::string res, level, text;
            if (takeField(p, n, res) && takeField(p, n, level) && takeField(p, n, text) && g_said) {
                const uint64_t now = GetTickCount64();
                if (now - g_saidSince > 2000) {
                    g_saidSince = now;
                    g_saidCount[0] = g_saidCount[1] = 0;
                }
                const int lv = atoi(level.c_str());
                if (++g_saidCount[lv == 2] <= 60) g_said(sanitizeLog(res), lv, text);
            }
        } else if (kind == FROM_MEDIA_ASK) {
            std::string id, res, what;
            if (takeField(p, n, id) && takeField(p, n, res) && takeField(p, n, what) && (what == "mic" || what == "cam")) {
                const uint32_t request = static_cast<uint32_t>(strtoul(id.c_str(), nullptr, 10));
                if (g_pages.count(res)) g_media.ask(request, res, what == "mic" ? nui_media::Kind::Mic : nui_media::Kind::Cam, GetTickCount64());
            }
        } else if (kind == FROM_MEDIA_LIVE) {
            std::string res, mic, cam;
            if (takeField(p, n, res) && takeField(p, n, mic) && takeField(p, n, cam) && g_pages.count(res)) {
                g_media.live(res, mic == "1", cam == "1");
                log("[" + sanitizeLog(res) + "] microphone " + (mic == "1" ? "in use" : "off") + ", webcam " + (cam == "1" ? "in use" : "off"));
            }
        } else if (kind == FROM_HELLO) {
            log("the page window is ready");
        } else if (kind == FROM_LOG) {
            std::string res, msg;
            if (takeField(p, n, res) && takeField(p, n, msg)) {
                uint64_t now = GetTickCount64();
                if (now - g_logWindowStart > 2000) {
                    g_logWindowStart = now;
                    g_logWindowCount = 0;
                }
                if (++g_logWindowCount <= 12) {
                    const std::string line = "[" + sanitizeLog(res) + "] " + sanitizeLog(msg);
                    std::string stack;
                    if (takeField(p, n, stack)) g_errors.push_back({res, msg.substr(0, msg.find('\n')) + "\n" + stack, "nui: " + line});
                    else log(line);
                }
            }
        }
        g_inOff += 4 + static_cast<size_t>(len);
    }
    compact(g_in, g_inOff);
    mediaStep();
    nuisurf::takeLog(g_log);
    std::string why;
    if (g_ingameWanted && nuisurf::failed(why)) surfaceOff(why);
}

std::vector<PageError> takeErrors() { return std::exchange(g_errors, {}); }

void flush() {
    if (g_proc && !g_failed && g_sock != INVALID_SOCKET) sendQueued();
}

void personalPage(const std::string& name, const std::string& path, const std::map<std::string, std::string>& files) {
    start();
    if (g_failed) return;
    for (auto& [p, bytes] : files) frame(TO_PFILE, {&name, &p, &bytes});
    frame(TO_PPAGE, {&name, &path});
    g_personal.insert(name);
    shownChanged();
    log("personal page " + name + ": " + path);
}

void personalDrop(const std::string& name) {
    if (!g_personal.erase(name)) return;
    frame(TO_PDROP, {&name});
    shownChanged();
}

void personalMessage(const std::string& name, const std::string& json) {
    if (g_failed || !g_personal.count(name)) return;
    // Only the newest feed matters: one that has not gone yet (the window not connected) is not queued behind others.
    if (g_out.size() - g_outOff > (4u << 20)) return;
    frame(TO_PMESSAGE, {&name, &json});
}

std::string duiResource(const std::string& url) {
    std::string low = url.substr(0, 256);
    std::transform(low.begin(), low.end(), low.begin(), [](unsigned char c) { return static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c); });
    size_t at = 0;
    for (const char* start : {"nui://", "https://cfx-nui-"})
        if (low.rfind(start, 0) == 0) at = std::strlen(start);
    if (!at) return {};
    return low.substr(at, low.find_first_of("/?#", at) - at);
}

uint32_t duiCreate(const std::string& res, const std::string& url, int w, int h, const FilesOf& files, std::string& why) {
    constexpr int kMin = static_cast<int>(pagetex::kMinSide), kMax = static_cast<int>(pagetex::kMaxSide);
    if (w < kMin || h < kMin || w > kMax || h > kMax) return why = "the size is 16 to 4096 pixels a side", 0;
    int i = 0;
    while (i < pagetex::kDuiSlots && g_duis[i].id) ++i;
    if (i == pagetex::kDuiSlots) return why = std::to_string(pagetex::kDuiSlots) + " are open already, the most at once", 0;
    start();
    if (g_failed) return why = "resource pages are off (vimp.log says why)", 0;
    if (++g_duiLast == 0) g_duiLast = 1;
    Dui& d = g_duis[i];
    d.id = g_duiLast;
    d.res = res;
    d.w = static_cast<uint32_t>(w);
    d.h = static_cast<uint32_t>(h);
    duiSendFiles(url, files);
    const std::string id = std::to_string(d.id), ws = std::to_string(w), hs = std::to_string(h);
    frame(TO_DUI_OPEN, {&id, &url, &ws, &hs});
    log("dui " + id + " of " + res + ": " + ws + "x" + hs + " " + sanitizeLog(url.substr(0, 200)));
    return d.id;
}

void duiDestroy(uint32_t id) {
    const int i = duiIndex(id);
    if (i < 0) return;
    duiForget(i);
    const std::string sid = std::to_string(id);
    if (!g_failed) frame(TO_DUI_CLOSE, {&sid});
}

bool duiAvailable(uint32_t id) {
    const int i = duiIndex(id);
    return i >= 0 && g_duis[i].drawn;
}

bool duiUrl(uint32_t id, const std::string& url, const FilesOf& files) {
    if (duiIndex(id) < 0) return false;
    duiSendFiles(url, files);
    const std::string sid = std::to_string(id);
    frame(TO_DUI_URL, {&sid, &url});
    return true;
}

bool duiMessage(uint32_t id, const std::string& json) {
    if (duiIndex(id) < 0) return false;
    const std::string sid = std::to_string(id);
    frame(TO_DUI_MESSAGE, {&sid, &json});
    return true;
}

bool duiMouse(uint32_t id, const char* kind, const std::string& a, const std::string& b) {
    if (duiIndex(id) < 0) return false;
    const std::string sid = std::to_string(id), k = kind;
    frame(TO_DUI_MOUSE, {&sid, &k, &a, &b});
    return true;
}

bool duiTexture(uint32_t id, uint32_t& tw, uint32_t& th, uint32_t perSecond, std::string& why) {
    const int i = duiIndex(id);
    if (i < 0) return why = "there is no such DUI", false;
    Dui& d = g_duis[i];
    const int slot = pagetex::kSlots + i;
    bool ok = false;
    if (tw || th) {
        ok = pagetex::set(slot, pagetex::Ask{0, 0, 1, 1, tw, th}, why);
    } else if (d.tw) {
        tw = d.tw;
        th = d.th;
        ok = true;
    } else {
        why = "it is too small for a texture of its own";
        for (int n = 0; n < duisurf::kSizes && !ok; ++n) {
            const duisurf::Size s = duisurf::textureSize(d.w, d.h, n);
            if (!s.w) continue;
            const float fw = static_cast<float>(d.w), fh = static_cast<float>(d.h);
            ok = pagetex::set(slot, pagetex::Ask{static_cast<float>((d.w - s.w) / 2) / fw, static_cast<float>((d.h - s.h) / 2) / fh,
                                                 static_cast<float>(s.w) / fw, static_cast<float>(s.h) / fh, s.w, s.h}, why);
            tw = s.w;
            th = s.h;
        }
    }
    if (!ok) return false;
    pagetex::setRate(slot, perSecond);
    d.tw = tw;
    d.th = th;
    duisurf::again(i);
    return true;
}

void duiClearTexture(uint32_t id) {
    const int i = duiIndex(id);
    if (i < 0) return;
    pagetex::clear(pagetex::kSlots + i);
    g_duis[i].tw = g_duis[i].th = 0;
}

bool hasPersonal() { return !g_personal.empty(); }

bool usable() { return !g_failed; }

void mediaInit(const std::string& file, const std::string& server) {
    g_mediaFile = file;
    std::string text;
    FILE* f = nullptr;
    if (fopen_s(&f, file.c_str(), "rb") == 0 && f) {
        char buf[4096];
        for (size_t got; text.size() < (1u << 20) && (got = fread(buf, 1, sizeof buf, f)) > 0;) text.append(buf, got);
        fclose(f);
    }
    g_media.load(text);
    g_media.server(serverkeys::normalize(server));
}

nui_media::Permissions& media() { return g_media; }

void suspendKeyboard(bool on) {
    if (g_kbSuspended == on) return;
    g_kbSuspended = on;
    if (!g_failed && !g_focusRes.empty()) sendFocus(g_focusRes, g_kb, g_cursor, keepInputOf(g_focusRes));
}

bool openDevTools() {
    if (!g_proc || g_failed) return false;
    frame(TO_DEVTOOLS, {});
    return true;
}

void reset(const std::string& keep) {
    std::set<std::string> pages = g_pages;
    for (const auto& [res, routes] : g_rawRoutes) pages.insert(res);
    for (const Dui& d : g_duis)
        if (d.id) pages.insert(d.res);
    pages.insert(g_duiFiles.begin(), g_duiFiles.end());
    for (auto& r : pages)
        if (r != keep) drop(r);
    g_keepInputByRes.clear();
    g_errors.clear();
}

void shutdown() {
    gameview::close();
    duisurf::stop();
    nuisurf::stop();  // the hook and the in-game window first: they belong to this module
    if (g_sock != INVALID_SOCKET) closesocket(g_sock);
    if (g_listen != INVALID_SOCKET) closesocket(g_listen);
    g_sock = g_listen = INVALID_SOCKET;
    if (g_proc) {
        TerminateProcess(g_proc, 0);
        CloseHandle(g_proc);
    }
    g_proc = nullptr;
    g_procId = 0;
}

}  // namespace nui
