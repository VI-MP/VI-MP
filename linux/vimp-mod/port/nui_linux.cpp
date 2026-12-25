// SPDX-License-Identifier: GPL-3.0-or-later
// The Linux side of client/nui.h: resource pages run in vimp-linux-nui (linux/nui), started through PengVIn's
// programs API with pipes and no network (so the frames of client/nui.cpp go over stdin and stdout, not a socket),
// and what it draws comes back as rectangles for the overlay canvas (src/nuicanvas.rs).
#include <windows.h>
#include <main.h>
#include <vhshim.h>

#include "nui.h"
#include "nui_linux.hpp"
#include "pausemenu.h"

#include <fcntl.h>
#include <signal.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <chrono>
#include <cstring>
#include <map>
#include <set>

#include "../../core/cs_spawn.hpp"
#include "../../nui/nui_core.hpp"

extern "C" {
void vimp_nui_reset(uint32_t w, uint32_t h);
bool vimp_nui_pixels(uint32_t x, uint32_t y, uint32_t w, uint32_t h, const uint8_t *data, size_t len);
void vimp_nui_hide();
void vimp_nui_want(bool mouse, bool keys);
size_t vimp_nui_take_events(int32_t *out, size_t cap);
bool vimp_nui_pointer(float *x, float *y);
void vimp_nui_cursor(bool visible);
int vimp_nui_take_text(char *out, int cap);
}

namespace {
pengvin_programs_api_t g_programs{};
bool g_have_programs = false;
std::string g_helper;
int g_in = -1, g_out = -1, g_err = -1;
bool g_failed = false;
int g_w = 0, g_h = 0, g_wantW = 0, g_wantH = 0;
std::chrono::steady_clock::time_point g_wantSince;
std::set<std::string> g_personal;
std::string g_pending, g_err_line;
std::set<std::string> g_pages;
struct Focus {
    bool kb = false, cursor = false, keep = false;
};
std::map<std::string, Focus> g_focus;
bool g_wantMouse = false, g_wantKeys = false, g_cursorShown = false;
float g_px = -1, g_py = -1;
float g_lastSentX = -1, g_lastSentY = -1;
std::vector<nui::PageError> g_errors;
static void (*g_said)(const std::string &, int, const std::string &) = nullptr;
vimp_nui::FrameReader g_reader;

void nonblocking(int fd) { fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK); }
void closeFd(int &fd) {
    if (fd >= 0) close(fd);
    fd = -1;
}
void say(const std::string &s) { logLine(("vimp: " + s).c_str()); }

void applyFocus();

void fail(const std::string &why) {
    if (!g_failed) say("resource pages are off: " + why);
    g_failed = true;
    closeFd(g_in);
    closeFd(g_out);
    closeFd(g_err);
    g_pending.clear();
    g_pages.clear();
    g_personal.clear();
    g_focus.clear();
    applyFocus();
    vimp_nui_hide();
}

bool start() {
    if (g_in >= 0) return true;
    if (g_failed) return false;
    if (!g_have_programs || !g_programs.run) {
        fail("this PengVIn has no programs API (ABI 1.4)");
        return false;
    }
    int w = 1920, h = 1080;
    vhshim_window_size(&w, &h);
    if (w < 64 || h < 64) {
        w = 1920;
        h = 1080;
    }
    int to_helper[2];
    if (pipe2(to_helper, O_CLOEXEC) != 0) {
        fail(std::string("pipe: ") + std::strerror(errno));
        return false;
    }
    const std::string size = std::to_string(w) + "x" + std::to_string(h);
    const char *argv[3] = {g_helper.c_str(), "--size", size.c_str()};
    pengvin_program_run_t run{};
    run.size = sizeof run;
    run.argc = 3;
    run.argv = argv;
    run.input = to_helper[0];
    pengvin_program_started_t started{};
    started.size = sizeof started;
    const int rc = g_programs.run(g_programs.ctx, &run, &started);
    close(to_helper[0]);
    if (rc != 0) {
        close(to_helper[1]);
        fail("could not start " + g_helper + ": " + std::strerror(rc));
        return false;
    }
    g_in = to_helper[1];
    g_out = started.output;
    g_err = started.errors;
    nonblocking(g_in);
    nonblocking(g_out);
    nonblocking(g_err);
    fcntl(g_in, F_SETPIPE_SZ, 1 << 20);
    fcntl(g_out, F_SETPIPE_SZ, 1 << 20);
    signal(SIGPIPE, SIG_IGN);
    g_w = g_wantW = w;
    g_h = g_wantH = h;
    vimp_nui_reset(static_cast<uint32_t>(w), static_cast<uint32_t>(h));
    say("resource pages: helper started at " + size);
    return true;
}

void flush() {
    while (g_in >= 0 && !g_pending.empty()) {
        const ssize_t n = write(g_in, g_pending.data(), g_pending.size());
        if (n > 0) {
            g_pending.erase(0, static_cast<size_t>(n));
            continue;
        }
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && errno != EAGAIN) fail("the helper's pipe closed");
        break;
    }
}

void send(uint8_t kind, const std::vector<std::string_view> &fields) {
    if (g_failed) return;
    g_pending += vimp_nui::encode(kind, fields);
    flush();
}

void followWindow() {
    int w = 0, h = 0;
    vhshim_window_size(&w, &h);
    if (w < 64 || h < 64 || w > 8192 || h > 8192) return;
    const auto now = std::chrono::steady_clock::now();
    if (w != g_wantW || h != g_wantH) {
        g_wantW = w;
        g_wantH = h;
        g_wantSince = now;
        return;
    }
    if ((w == g_w && h == g_h) || now - g_wantSince < std::chrono::milliseconds(500)) return;
    g_w = w;
    g_h = h;
    send(vimp_nui::TO_SIZE, {std::to_string(w), std::to_string(h)});
    vimp_nui_reset(static_cast<uint32_t>(w), static_cast<uint32_t>(h));
    say("resource pages: window is now " + std::to_string(w) + "x" + std::to_string(h));
}

bool anyFocus(bool (*pick)(const Focus &)) {
    for (const auto &f : g_focus)
        if (pick(f.second)) return true;
    return false;
}

void applyFocus() {
    const bool cursor = anyFocus([](const Focus &f) { return f.cursor; });
    const bool kb = anyFocus([](const Focus &f) { return f.kb; });
    if (cursor != g_wantMouse || kb != g_wantKeys) {
        g_wantMouse = cursor;
        g_wantKeys = kb;
        vimp_nui_want(cursor, kb);
    }
    if (cursor != g_cursorShown) {
        g_cursorShown = cursor;
        vimp_nui_cursor(cursor);
        g_lastSentX = g_lastSentY = -1;
    }
}

void sendMouse(const char *kind, float x, float y, int arg) {
    send(vimp_nui::TO_MOUSE, {kind, std::to_string(x), std::to_string(y), std::to_string(arg)});
}

void forwardInput() {
    if (!g_wantMouse && !g_wantKeys) return;
    float x = 0, y = 0;
    if (g_wantMouse && vimp_nui_pointer(&x, &y)) {
        g_px = x;
        g_py = y;
        if (x != g_lastSentX || y != g_lastSentY) {
            g_lastSentX = x;
            g_lastSentY = y;
            sendMouse("m", x, y, 0);
        }
    }
    int32_t ev[96 * 3];
    const size_t n = vimp_nui_take_events(ev, 96);
    for (size_t i = 0; i < n; ++i) {
        const int32_t kind = ev[i * 3], a = ev[i * 3 + 1], b = ev[i * 3 + 2];
        if (kind == 1 && g_wantMouse) sendMouse(b ? "d" : "u", g_px, g_py, a);
        else if (kind == 2 && g_wantMouse) sendMouse("w", g_px, g_py, a);
        else if (kind == 3 && g_wantKeys) send(vimp_nui::TO_KEY, {std::to_string(a), b ? "1" : "0"});
    }
    if (g_wantKeys) {
        char typed[256];
        const int len = vimp_nui_take_text(typed, sizeof typed);
        if (len > 0) send(vimp_nui::TO_TEXT, {std::string_view(typed, static_cast<size_t>(len))});
    }
}

void drainErrors() {
    if (g_err < 0) return;
    char buf[1024];
    for (ssize_t n; (n = read(g_err, buf, sizeof buf)) > 0;) {
        for (ssize_t i = 0; i < n; ++i) {
            if (buf[i] == '\n') {
                logLine(("vimp " + g_err_line).c_str());
                g_err_line.clear();
            } else if (g_err_line.size() < 400) {
                g_err_line.push_back(buf[i]);
            }
        }
    }
}
}  // namespace

// linux/core/cs_linux.cpp's way to start the C# box: the same programs API, without the network.
bool cs::spawn(const std::vector<std::string> &argv, cs::Spawned &child, std::string &why) {
    if (!g_have_programs || !g_programs.run) return why = "this PengVIn has no programs API (ABI 1.4)", false;
    int to_box[2];
    if (pipe2(to_box, O_CLOEXEC) != 0) return why = std::strerror(errno), false;
    std::vector<const char *> args;
    for (const auto &a : argv) args.push_back(a.c_str());
    pengvin_program_run_t run{};
    run.size = sizeof run;
    run.argc = static_cast<uint32_t>(args.size());
    run.argv = args.data();
    run.input = to_box[0];
    pengvin_program_started_t started{};
    started.size = sizeof started;
    const int rc = g_programs.run(g_programs.ctx, &run, &started);
    close(to_box[0]);
    if (rc != 0) {
        close(to_box[1]);
        return why = argv[0] + ": " + std::strerror(rc), false;
    }
    child = {to_box[1], started.output, started.errors, static_cast<int>(started.pid)};
    return true;
}

void nuiLinuxConfigure(const pengvin_programs_api_t &programs, const std::string &helper_path) {
    g_programs = programs;
    g_have_programs = true;
    g_helper = helper_path;
}

namespace nui {
bool ingame() { return true; }
bool keyboardTaken() { return anyFocus([](const Focus &f) { return f.kb && !f.keep; }); }
bool cursorTaken() { return anyFocus([](const Focus &f) { return f.cursor && !f.keep; }); }
bool focused() { return anyFocus([](const Focus &f) { return f.kb || f.cursor; }); }
bool keepingInput() { return anyFocus([](const Focus &f) { return (f.kb || f.cursor) && f.keep; }); }
bool helperFocused() { return false; }
bool usable() { return !g_failed; }
bool openDevTools() {
    if (g_failed || (g_pages.empty() && g_personal.empty())) return false;
    send(vimp_nui::TO_DEVTOOLS, {});
    return true;
}
bool hasPersonal() { return !g_personal.empty(); }

void shutdown() {
    closeFd(g_in);
    closeFd(g_out);
    closeFd(g_err);
}

void personalPage(const std::string &name, const std::string &path, const std::map<std::string, std::string> &files) {
    if (!start()) return;
    for (const auto &f : files) send(vimp_nui::TO_PFILE, {name, f.first, f.second});
    send(vimp_nui::TO_PPAGE, {name, path});
    g_personal.insert(name);
}
void personalDrop(const std::string &name) {
    if (g_personal.erase(name) == 0) return;
    send(vimp_nui::TO_PDROP, {name});
}
void personalMessage(const std::string &name, const std::string &json) {
    if (g_personal.count(name)) send(vimp_nui::TO_PMESSAGE, {name, json});
}

void init(const std::string &, void (*)(const char *), bool, int, bool, bool (*)()) {}

void page(const std::string &res, const std::string &path, const std::map<std::string, std::string> &files) {
    if (!start()) return;
    for (const auto &f : files) send(vimp_nui::TO_FILE, {res, f.first, f.second});
    send(vimp_nui::TO_PAGE, {res, path});
    g_pages.insert(res);
}

void drop(const std::string &res) {
    if (g_pages.erase(res) == 0) return;
    g_focus.erase(res);
    applyFocus();
    send(vimp_nui::TO_DROP, {res});
    if (g_pages.empty()) vimp_nui_hide();
}

bool hasPage(const std::string &res) { return g_pages.count(res) != 0; }

void message(const std::string &res, const std::string &json) {
    if (g_pages.count(res)) send(vimp_nui::TO_MESSAGE, {res, json});
}

void focus(const std::string &res, bool keyboard, bool cursor) {
    if (!g_pages.count(res)) return;
    Focus &f = g_focus[res];
    f.kb = keyboard;
    f.cursor = cursor;
    if (!keyboard && !cursor) f.keep = false;
    send(vimp_nui::TO_FOCUS, {res, keyboard ? "1" : "0", cursor ? "1" : "0", f.keep ? "1" : "0"});
    if (!keyboard && !cursor) g_focus.erase(res);
    applyFocus();
}
void keepInput(const std::string &res, bool keep) {
    auto it = g_focus.find(res);
    if (it == g_focus.end()) return;
    it->second.keep = keep;
    send(vimp_nui::TO_FOCUS, {res, it->second.kb ? "1" : "0", it->second.cursor ? "1" : "0", keep ? "1" : "0"});
}
bool cursorPosition(int &x, int &y) {
    float fx = 0, fy = 0;
    if (!vimp_nui_pointer(&fx, &fy)) return false;
    x = static_cast<int>(fx);
    y = static_cast<int>(fy);
    return true;
}
bool setCursorLocation(float, float) { return false; }

void reply(uint32_t id, const std::string &text, const std::string &) { send(vimp_nui::TO_REPLY, {std::to_string(id), text}); }

void poll(const std::function<void(const std::string &, const std::string &, const std::string &, uint32_t, const std::string &)> &call) {
    if (g_out < 0) return;
    followWindow();
    forwardInput();
    flush();
    char buf[65536];
    bool alive = true;
    for (;;) {
        const ssize_t n = read(g_out, buf, sizeof buf);
        if (n > 0) {
            g_reader.feed(buf, static_cast<size_t>(n));
            continue;
        }
        if (n < 0 && errno == EINTR) continue;
        if (n == 0 || errno != EAGAIN) alive = false;
        break;
    }
    vimp_nui::Frame f;
    while (g_reader.take(&f)) {
        auto field = [&](size_t i) { return i < f.fields.size() ? f.fields[i] : std::string(); };
        if (f.kind == vimp_nui::FROM_PIXELS && f.fields.size() >= 2 && f.fields[0].size() == 16) {
            uint32_t r[4];
            std::memcpy(r, f.fields[0].data(), 16);
            vimp_nui_pixels(r[0], r[1], r[2], r[3], reinterpret_cast<const uint8_t *>(f.fields[1].data()), f.fields[1].size());
        } else if (f.kind == vimp_nui::FROM_CALL) {
            const std::string id = field(3);
            call(field(0), field(1), field(2), static_cast<uint32_t>(std::strtoul(id.c_str(), nullptr, 10)), field(4));
        } else if (f.kind == vimp_nui::FROM_CONSOLE) {
            static uint64_t since = 0;
            static int count[2] = {};
            const uint64_t now = GetTickCount64();
            if (now - since > 2000) {
                since = now;
                count[0] = count[1] = 0;
            }
            const int lv = std::atoi(field(1).c_str());
            if (g_said && ++count[lv == 2] <= 60) g_said(field(0), lv, field(2));
        } else if (f.kind == vimp_nui::FROM_LOG) {
            if (g_errors.size() < 64) g_errors.push_back({field(0), field(1), field(2)});
        }
    }
    drainErrors();
    if (g_reader.bad()) fail("the helper sent a bad frame");
    else if (!alive) fail("the helper has ended");
}

ResourceStartup::ResourceStartup(const std::string &) : offset_(0), previous_(nullptr) {}
ResourceStartup::~ResourceStartup() = default;
void rawRoute(const std::string &, const std::string &, bool) {}
void zIndex(const std::string &, int32_t) {}
void suspendKeyboard(bool) {}

uint32_t duiCreate(const std::string &, const std::string &, int, int, const FilesOf &, std::string &why) {
    why = "DUI is not in the Linux client yet";
    return 0;
}
void duiDestroy(uint32_t) {}
bool duiAvailable(uint32_t) { return false; }
bool duiUrl(uint32_t, const std::string &, const FilesOf &) { return false; }
bool duiMessage(uint32_t, const std::string &) { return false; }
bool duiMouse(uint32_t, const char *, const std::string &, const std::string &) { return false; }
bool duiTexture(uint32_t, uint32_t &, uint32_t &, uint32_t, std::string &why) {
    why = "DUI is not in the Linux client yet";
    return false;
}
void duiClearTexture(uint32_t) {}

void mediaInit(const std::string &, const std::string &) {}
nui_media::Permissions &media() {
    static nui_media::Permissions none;
    return none;
}

void onConsole(void (*said)(const std::string &, int, const std::string &)) { g_said = said; }

void flush() {}

std::vector<PageError> takeErrors() {
    std::vector<PageError> out;
    out.swap(g_errors);
    return out;
}

void reset(const std::string &keep) {
    for (const std::string &res : std::vector<std::string>(g_pages.begin(), g_pages.end()))
        if (res != keep) drop(res);
    g_errors.clear();
}
}  // namespace nui

namespace pausemenu {
bool start(uintptr_t, uint32_t, LogFn log, Hooks) {
    log("pause menu: not in the Linux client yet");
    return false;
}
bool on() { return false; }
void stop() {}
}  // namespace pausemenu
