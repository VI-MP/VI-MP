// NUI (see nui.h): the vimp.asi side of resource pages.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include "nui.h"

#include "gamewindow.h"
#include "nui_surface.h"

#include <algorithm>
#include <cstring>
#include <set>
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
    TO_DEVTOOLS = 14,
    FROM_SURFACE = 15,  // in-game mode: picture section, width, height, frame event, input section, input event
    TO_SURFACE_OFF = 16,  // in-game mode failed here: the helper goes back to the window over the game
    TO_SHEET = 17,     // world anchors: a resource's sprite sheet: resource, path, width, height (CSS pixels)
    FROM_LAYOUT = 18,  // in-game mode: what is where in the picture (nuianchor::parseLayout)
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
std::set<std::string> g_pages;
std::set<std::string> g_personal;  // the player's own pages shown
std::map<std::string, bool> g_keepInputByRes;
std::string g_focusRes;    // the resource that holds the focus ("" none)
bool g_kb = false, g_cursor = false;
bool g_ingameWanted = false;  // in-game pages: the helper is asked for it (--surface)
bool g_ingame = false;        // and it said it does it (FROM_SURFACE): pages are drawn in the game
// World anchors (nui_anchor.h).
nuianchor::Registry g_anchors;
nuianchor::Layouts g_layouts;
uint32_t g_picW = 0, g_picH = 0;  // the picture's size (0: none yet)
std::vector<nuianchor::Sprite> g_sprites;
bool g_spritesShown = false;  // the renderer holds some
uint64_t g_logWindowStart = 0;
int g_logWindowCount = 0;

void log(const std::string& s) {
    if (g_log) g_log(("nui: " + s).c_str());
}

void put(std::string& o, const std::string& field) {
    uint32_t n = static_cast<uint32_t>(field.size());
    o.append(reinterpret_cast<const char*>(&n), 4);
    o += field;
}

void frame(uint8_t kind, std::initializer_list<const std::string*> fields) {
    size_t bodyLen = 1;
    for (const std::string* f : fields) bodyLen += 4 + f->size();
    g_out.reserve(g_out.size() + 4 + bodyLen);
    uint32_t n = static_cast<uint32_t>(bodyLen);
    g_out.append(reinterpret_cast<const char*>(&n), 4);
    g_out.push_back(static_cast<char>(kind));
    for (const std::string* f : fields) put(g_out, *f);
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

void sendFocus(const std::string& res, bool keyboard, bool cursor, bool keep) {
    // Only allow taking foreground when activation is actually requested (keyboard, or cursor without keepInput).
    // In-game mode the page window never takes it: the game's own input goes to the page (nui_surface.cpp).
    if (!g_ingame && (keyboard || (cursor && !keep)) && g_procId) AllowSetForegroundWindow(g_procId);
    nuisurf::setFocus(nuisurf::Focus{keyboard, cursor, keep});
    std::string kb = keyboard ? "1" : "0", cu = cursor ? "1" : "0", ki = keep ? "1" : "0";
    frame(TO_FOCUS, {&res, &kb, &cu, &ki});
}

void noSprites() {
    if (!g_spritesShown) return;
    g_spritesShown = false;
    nuisurf::setSprites(nullptr, 0, 0, 0);
}

void forgetPicture() {
    g_layouts.clear();
    g_picW = g_picH = 0;
    noSprites();
}

// Listens on a free local port and starts `vimp.exe nui` pointed at it and at the game's window.
void start() {
    if (g_proc || g_failed) return;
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
    if (!CreateProcessA(nullptr, cmd, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        g_failed = true;
        log("cannot start " + g_exe + " (error " + std::to_string(GetLastError()) + "); pages stay off");
        return;
    }
    CloseHandle(pi.hThread);
    g_proc = pi.hProcess;
    g_procId = pi.dwProcessId;
    log(std::string("started the page window: ") + cmd);
}

void closeAll(const char* why) {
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
    g_anchors.clear();
    forgetPicture();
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
    g_ingame = false;
    g_ingameWanted = false;  // a later FROM_SURFACE (a picture in flight) is ignored
    forgetPicture();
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

void init(const std::string& hostExe, void (*logFn)(const char*), bool ingame, int cursorMode, bool inFrame) {
    g_exe = hostExe;
    g_log = logFn;
    g_ingameWanted = ingame;
    nuisurf::setCursorMode(cursorMode);
    nuisurf::setDrawInFrame(inFrame);
    if (ingame)
        log(std::string("in-game pages: resource pages are drawn in the game's window once the page window can (") +
            (inFrame ? "frame: into the game's own frame" : "overlay: in a window over the game") + ")");
}

bool ingame() { return g_ingame; }

bool keyboardTaken() { return g_ingame && !g_focusRes.empty() && g_kb && !keepInputOf(g_focusRes); }

void page(const std::string& res, const std::string& path, const std::map<std::string, std::string>& files) {
    start();
    if (g_failed) return;
    g_anchors.drop(res);  // a new start of the resource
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
    removeAnchors(res);
    if (!g_pages.erase(res)) return;
    if (g_focusRes == res) focus(res, false, false);
    frame(TO_DROP, {&res});
    shownChanged();
}

bool hasPage(const std::string& res) { return g_pages.count(res) != 0; }

void message(const std::string& res, const std::string& json) {
    if (g_failed || !g_pages.count(res)) return;
    frame(TO_MESSAGE, {&res, &json});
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

void reply(uint32_t id, const std::string& text) {
    if (g_failed) return;
    std::string sid = std::to_string(id);
    frame(TO_REPLY, {&sid, &text});
}

void poll(const std::function<void(const std::string&, const std::string&, const std::string&, uint32_t)>& call) {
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
            std::string res, name, body, id;
            if (takeField(p, n, res) && takeField(p, n, name) && takeField(p, n, body) && takeField(p, n, id))
                call(res, name, body, static_cast<uint32_t>(strtoul(id.c_str(), nullptr, 10)));
        } else if (kind == FROM_SURFACE) {
            std::string section, w, h, frameEv, input, inputEv;
            if (g_ingameWanted && takeField(p, n, section) && takeField(p, n, w) && takeField(p, n, h) && takeField(p, n, frameEv) &&
                takeField(p, n, input) && takeField(p, n, inputEv)) {
                const unsigned long ww = strtoul(w.c_str(), nullptr, 10), hh = strtoul(h.c_str(), nullptr, 10);
                if (ww > 0 && hh > 0 && ww <= 16384 && hh <= 16384) {
                    if (!g_ingame) log("the page window draws off-screen: pages are drawn in the game's window");
                    g_ingame = true;
                    g_picW = static_cast<uint32_t>(ww);
                    g_picH = static_cast<uint32_t>(hh);
                    const nuianchor::Layout* l = g_layouts.forPicture(g_picW, g_picH);
                    nuisurf::open(section.c_str(), g_picW, g_picH, l ? l->viewH : g_picH, frameEv.c_str(),
                                  input.c_str(), inputEv.c_str());
                    shownChanged();
                    if (!g_focusRes.empty()) nuisurf::setFocus(nuisurf::Focus{g_kb, g_cursor, keepInputOf(g_focusRes)});
                }
            }
        } else if (kind == FROM_LAYOUT) {
            std::vector<std::string> f;
            std::string one;
            while (f.size() <= 5 + 5 * nuianchor::kMaxSheets && takeField(p, n, one)) f.push_back(one);
            nuianchor::Layout l;
            if (g_ingameWanted && nuianchor::parseLayout(f, l)) {
                nuisurf::setView(l.w, l.h, l.viewH);  // when the picture has this size already
                g_layouts.add(std::move(l));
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
                if (++g_logWindowCount <= 12) log("[" + sanitizeLog(res) + "] " + sanitizeLog(msg));
            }
        }
        g_inOff += 4 + static_cast<size_t>(len);
    }
    compact(g_in, g_inOff);
    nuisurf::takeLog(g_log);
    std::string why;
    if (g_ingameWanted && nuisurf::failed(why)) surfaceOff(why);
}

void flush() {
    if (g_proc && !g_failed && g_sock != INVALID_SOCKET) sendQueued();
}

bool anchorSheet(const std::string& res, const std::string& path, float w, float h) {
    if (g_failed || !g_pages.count(res)) return false;
    if (!path.empty() && !(w >= 1 && h >= 1 && w <= nuianchor::kMaxSide && h <= nuianchor::kMaxSide)) return false;
    char ws[32] = "0", hs[32] = "0";
    if (!path.empty()) {
        snprintf(ws, sizeof ws, "%.3f", w);
        snprintf(hs, sizeof hs, "%.3f", h);
    }
    const std::string fw = ws, fh = hs;
    frame(TO_SHEET, {&res, &path, &fw, &fh});
    return true;
}

bool anchorsReady(const std::string& res, float& w, float& h) {
    w = h = 0;
    if (g_failed || !g_ingame) return false;
    if (const nuianchor::Layout* newest = g_layouts.newest()) {
        w = static_cast<float>(newest->viewW) / newest->scale;
        h = static_cast<float>(newest->viewH) / newest->scale;
    }
    const nuianchor::Layout* l = g_layouts.forPicture(g_picW, g_picH);
    return l && l->of(res) && nuisurf::drawsSprites();
}

const char* setAnchor(const std::string& res, const std::string& id, const nuianchor::Anchor& a) {
    if (g_failed || !g_pages.count(res)) return "the resource has no page";
    return g_anchors.set(res, id, a);
}

bool removeAnchor(const std::string& res, const std::string& id) { return g_anchors.remove(res, id); }

void removeAnchors(const std::string& res) {
    g_anchors.drop(res);
    if (g_anchors.empty()) noSprites();  // at once: with no resource left no frame of the scripts comes to do it
}

void placeAnchors(const std::function<bool(nuianchor::Vec3&)>& begin,
                  const std::function<bool(const nuianchor::Anchor&, nuianchor::Vec3&)>& where,
                  const std::function<nuianchor::Projected(const nuianchor::Vec3&)>& project) {
    const nuianchor::Layout* l = g_anchors.empty() || !g_ingame ? nullptr : g_layouts.forPicture(g_picW, g_picH);
    nuianchor::Vec3 me;
    if (!l || l->sheets.empty() || !nuisurf::drawsSprites() || !begin(me)) return noSprites();
    g_anchors.sprites(*l, me, where, project, g_sprites);
    if (g_sprites.empty()) return noSprites();
    g_spritesShown = true;
    nuisurf::setSprites(g_sprites.data(), g_sprites.size(), l->w, l->h);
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

bool hasPersonal() { return !g_personal.empty(); }

bool usable() { return !g_failed; }

bool openDevTools() {
    if (!g_proc || g_failed) return false;
    frame(TO_DEVTOOLS, {});
    return true;
}

void reset() {
    std::set<std::string> pages = g_pages;
    for (auto& r : pages) drop(r);
    g_keepInputByRes.clear();
}

void shutdown() {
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
