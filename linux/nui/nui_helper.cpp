// SPDX-License-Identifier: GPL-3.0-or-later
// vimp-linux-nui: the page helper of the Linux client. The game cannot hold a browser, so resource pages (FiveM's
// ui_page) run here, in a WebKitGTK view that is drawn off screen, and the game gets the picture. It speaks the
// protocol of client/nui.cpp (the Windows helper's) over stdin and stdout, which are what PengVIn's programs API
// gives a helper (its network is cut, so no socket); stderr lines go to the game's log. Each changed part of the
// picture goes back as a FROM_PIXELS frame of straight RGBA (nui_core.hpp).
//
//   vimp-linux-nui [--size 1920x1080]
#include <fcntl.h>
#include <glib-unix.h>
#include <gtk/gtk.h>
#include <unistd.h>
#include <libsoup/soup.h>
#include <webkit2/webkit2.h>

#include <atomic>
#include <cerrno>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <mutex>
#include <set>
#include <thread>

#include "nui_core.hpp"
#include "nui_page.hpp"

using namespace vimp_nui;

namespace {

constexpr int kCaptureMs = 33;
constexpr int kIdleFrames = 12;

int g_w = 1920, g_h = 1080;
GMainLoop *g_loop = nullptr;
WebKitWebView *g_view = nullptr;
GtkWidget *g_win = nullptr;
std::vector<uint8_t> g_prev;
int g_idle = kIdleFrames;

struct Resource {
    std::string name;
    std::map<std::string, std::string> files;
};
std::map<std::string, Resource> g_res;
std::set<std::string> g_pages;
std::map<std::string, std::map<std::string, std::string>> g_personal;
std::set<std::string> g_personalPages;
bool g_rootReady = false;
std::vector<std::string> g_waiting;
int g_buttons = 0;
bool g_kbFocused = false;
GdkDevice *g_ptr = nullptr, *g_kbd = nullptr;

GdkEvent *baseEvent(GdkEventType t) {
    GdkEvent *e = gdk_event_new(t);
    e->any.window = static_cast<GdkWindow *>(g_object_ref(gtk_widget_get_window(GTK_WIDGET(g_view))));
    e->any.send_event = TRUE;
    return e;
}

void deliver(GdkEvent *e, GdkDevice *dev) {
    gdk_event_set_device(e, dev);
    gdk_event_set_source_device(e, dev);
    gtk_widget_event(GTK_WIDGET(g_view), e);
    gdk_event_free(e);
}

void initDevices() {
    if (g_ptr) return;
    GdkSeat *seat = gdk_display_get_default_seat(gdk_display_get_default());
    g_ptr = gdk_seat_get_pointer(seat);
    g_kbd = gdk_seat_get_keyboard(seat);
}

unsigned buttonMask() {
    unsigned m = 0;
    if (g_buttons & 1) m |= GDK_BUTTON1_MASK;
    if (g_buttons & 2) m |= GDK_BUTTON3_MASK;
    if (g_buttons & 4) m |= GDK_BUTTON2_MASK;
    return m;
}

void takeKeyboardFocus() {
    initDevices();
    if (g_kbFocused || !g_kbd) return;
    g_kbFocused = true;
    GdkEvent *f = gdk_event_new(GDK_FOCUS_CHANGE);
    f->focus_change.window = static_cast<GdkWindow *>(g_object_ref(gtk_widget_get_window(g_win)));
    f->focus_change.send_event = TRUE;
    f->focus_change.in = TRUE;
    gdk_event_set_device(f, g_kbd);
    gtk_widget_event(g_win, f);
    gdk_event_free(f);
    gtk_widget_grab_focus(GTK_WIDGET(g_view));
}

void sendMotion(double x, double y) {
    initDevices();
    if (!g_ptr) return;
    GdkEvent *e = baseEvent(GDK_MOTION_NOTIFY);
    e->motion.time = GDK_CURRENT_TIME;
    e->motion.x = e->motion.x_root = x;
    e->motion.y = e->motion.y_root = y;
    e->motion.state = buttonMask();
    deliver(e, g_ptr);
}

void sendButton(double x, double y, int b, bool down) {
    initDevices();
    if (!g_ptr || b < 1 || b > 3) return;
    sendMotion(x, y);
    const int bit = b == 1 ? 1 : b == 2 ? 2 : 4;
    const unsigned before = buttonMask();
    if (down) g_buttons |= bit;
    else g_buttons &= ~bit;
    GdkEvent *e = baseEvent(down ? GDK_BUTTON_PRESS : GDK_BUTTON_RELEASE);
    e->button.time = GDK_CURRENT_TIME;
    e->button.x = e->button.x_root = x;
    e->button.y = e->button.y_root = y;
    e->button.button = b == 1 ? 1 : b == 2 ? 3 : 2;
    e->button.state = before;
    deliver(e, g_ptr);
}

void sendWheel(double x, double y, int notches) {
    initDevices();
    if (!g_ptr || notches == 0) return;
    GdkEvent *e = baseEvent(GDK_SCROLL);
    e->scroll.time = GDK_CURRENT_TIME;
    e->scroll.x = e->scroll.x_root = x;
    e->scroll.y = e->scroll.y_root = y;
    e->scroll.direction = GDK_SCROLL_SMOOTH;
    e->scroll.delta_x = 0;
    e->scroll.delta_y = -notches;
    deliver(e, g_ptr);
}

void sendKeyval(guint keyval, bool down) {
    initDevices();
    if (!g_kbd) return;
    GdkKeymapKey *keys = nullptr;
    gint n = 0;
    gdk_keymap_get_entries_for_keyval(gdk_keymap_get_for_display(gdk_display_get_default()), keyval, &keys, &n);
    GdkEvent *e = baseEvent(down ? GDK_KEY_PRESS : GDK_KEY_RELEASE);
    e->key.time = GDK_CURRENT_TIME;
    e->key.keyval = keyval;
    e->key.state = 0;
    e->key.hardware_keycode = n ? keys[0].keycode : 0;
    e->key.group = n ? keys[0].group : 0;
    const gunichar c = gdk_keyval_to_unicode(keyval);
    char buf[8] = {0};
    if (c >= 0x20 && c != 0x7f) g_unichar_to_utf8(c, buf);
    e->key.string = g_strdup(buf);
    e->key.length = static_cast<gint>(std::strlen(buf));
    g_free(keys);
    deliver(e, g_kbd);
}

void sendVk(int vk, bool down) {
    guint kv = 0;
    switch (vk) {
    case 8: kv = GDK_KEY_BackSpace; break;
    case 9: kv = GDK_KEY_Tab; break;
    case 13: kv = GDK_KEY_Return; break;
    case 27: kv = GDK_KEY_Escape; break;
    case 33: kv = GDK_KEY_Page_Up; break;
    case 34: kv = GDK_KEY_Page_Down; break;
    case 35: kv = GDK_KEY_End; break;
    case 36: kv = GDK_KEY_Home; break;
    case 37: kv = GDK_KEY_Left; break;
    case 38: kv = GDK_KEY_Up; break;
    case 39: kv = GDK_KEY_Right; break;
    case 40: kv = GDK_KEY_Down; break;
    case 45: kv = GDK_KEY_Insert; break;
    case 46: kv = GDK_KEY_Delete; break;
    default: return;
    }
    sendKeyval(kv, down);
}

void sendText(const std::string &utf8) {
    const gchar *p = utf8.c_str();
    while (*p) {
        const gunichar c = g_utf8_get_char_validated(p, -1);
        if (c == static_cast<gunichar>(-1) || c == static_cast<gunichar>(-2)) break;
        p = g_utf8_next_char(p);
        if (c < 0x20 || c == 0x7f) continue;
        const guint kv = gdk_unicode_to_keyval(c);
        sendKeyval(kv, true);
        sendKeyval(kv, false);
    }
}

void say(const std::string &s) {
    std::fprintf(stderr, "%s\n", s.c_str());
    std::fflush(stderr);
}

struct Writer {
    std::mutex mu;
    std::condition_variable cv;
    std::deque<std::string> control;
    std::vector<uint8_t> rgba;
    Rect pending;
    bool stop = false;

    void post(std::string frame) {
        {
            std::lock_guard<std::mutex> lk(mu);
            control.push_back(std::move(frame));
        }
        cv.notify_one();
    }

    void addPixels(const Rect &r, const uint8_t *bgra, size_t stride) {
        std::lock_guard<std::mutex> lk(mu);
        if (rgba.size() != static_cast<size_t>(g_w) * g_h * 4) rgba.assign(static_cast<size_t>(g_w) * g_h * 4, 0);
        for (int y = 0; y < r.h; ++y) {
            const Rect row{r.x, r.y + y, r.w, 1};
            toStraightRgba(bgra, stride, row, rgba.data() + (static_cast<size_t>(r.y) + y) * g_w * 4 + static_cast<size_t>(r.x) * 4);
        }
        if (pending.empty()) {
            pending = r;
        } else {
            const int x0 = std::min(pending.x, r.x), y0 = std::min(pending.y, r.y);
            const int x1 = std::max(pending.x + pending.w, r.x + r.w), y1 = std::max(pending.y + pending.h, r.y + r.h);
            pending = {x0, y0, x1 - x0, y1 - y0};
        }
        cv.notify_one();
    }

    static bool writeAll(const char *p, size_t n) {
        while (n) {
            const ssize_t w = ::write(STDOUT_FILENO, p, n);
            if (w < 0) {
                if (errno == EINTR) continue;
                return false;
            }
            p += w;
            n -= static_cast<size_t>(w);
        }
        return true;
    }

    void run() {
        for (;;) {
            std::string frame;
            Rect r;
            std::string pixels;
            {
                std::unique_lock<std::mutex> lk(mu);
                cv.wait(lk, [&] { return stop || !control.empty() || !pending.empty(); });
                if (stop) return;
                if (!control.empty()) {
                    frame = std::move(control.front());
                    control.pop_front();
                } else {
                    r = pending;
                    pending = {};
                    pixels.resize(static_cast<size_t>(r.w) * r.h * 4);
                    for (int y = 0; y < r.h; ++y)
                        std::memcpy(&pixels[static_cast<size_t>(y) * r.w * 4],
                                    rgba.data() + (static_cast<size_t>(r.y) + y) * g_w * 4 + static_cast<size_t>(r.x) * 4,
                                    static_cast<size_t>(r.w) * 4);
                }
            }
            if (frame.empty()) {
                const uint32_t rect[4] = {static_cast<uint32_t>(r.x), static_cast<uint32_t>(r.y), static_cast<uint32_t>(r.w), static_cast<uint32_t>(r.h)};
                frame = encode(FROM_PIXELS, {std::string_view(reinterpret_cast<const char *>(rect), sizeof rect), pixels});
            }
            if (!writeAll(frame.data(), frame.size())) _exit(0);
        }
    }
} g_out;

void runJs(const std::string &js) {
    if (!g_rootReady) {
        g_waiting.push_back(js);
        return;
    }
    webkit_web_view_evaluate_javascript(g_view, js.c_str(), static_cast<gssize>(js.size()), nullptr, nullptr, nullptr, nullptr, nullptr);
}

std::string shimFor(const std::string &name) {
    std::string s = kShimJs;
    const std::string key = "__RES__";
    for (size_t at = s.find(key); at != std::string::npos; at = s.find(key, at)) {
        const std::string v = jsString(name);
        s.replace(at, key.size(), v);
        at += v.size();
    }
    return s;
}

std::string normalizePathKeepCase(const std::string &uriPath);

void onScheme(WebKitURISchemeRequest *req, gpointer) {
    const std::string uri = webkit_uri_scheme_request_get_uri(req);
    const size_t hostAt = uri.find("//");
    std::string host, path;
    if (hostAt != std::string::npos) {
        const size_t slash = uri.find('/', hostAt + 2);
        host = lower(uri.substr(hostAt + 2, slash == std::string::npos ? std::string::npos : slash - hostAt - 2));
        path = slash == std::string::npos ? "/" : uri.substr(slash);
    }
    std::string body, mime, csp;
    bool found = false, sandboxedOrigin = false;
    if (host == "personal") {
        std::string rest = normalizePathKeepCase(path);
        const size_t slash = rest.find('/');
        const std::string name = slash == std::string::npos ? "" : rest.substr(0, slash);
        const std::string file = slash == std::string::npos ? "" : rest.substr(slash + 1);
        auto it = g_personal.find(name);
        if (validPersonalName(name) && validFilePath(file) && it != g_personal.end()) {
            auto f = it->second.find(file);
            if (f != it->second.end()) {
                body = f->second;
                mime = mimeFor(file);
                csp = personalCsp(name);
                SoupMessageHeaders *rh = webkit_uri_scheme_request_get_http_headers(req);
                const char *origin = rh ? soup_message_headers_get_one(rh, "Origin") : nullptr;
                sandboxedOrigin = origin && std::strcmp(origin, "null") == 0;
                found = true;
            }
        }
    } else if (host == "nui") {
        body = kRootHtml;
        mime = "text/html; charset=utf-8";
        found = true;
    } else if (host.rfind("cfx-nui-", 0) == 0) {
        auto res = g_res.find(host.substr(8));
        const std::string key = normalizePath(path);
        if (res != g_res.end() && !key.empty()) {
            auto f = res->second.files.find(key);
            if (f != res->second.files.end()) {
                body = f->second;
                mime = mimeFor(key);
                if (mime.rfind("text/html", 0) == 0) body = injectShim(rewriteNuiUrls(body), shimFor(res->second.name));
                else if (mime.rfind("text/css", 0) == 0) body = rewriteNuiUrls(body);
                found = true;
            }
        }
    }
    if (!found) {
        GError *e = g_error_new(G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "not found: %s", uri.c_str());
        webkit_uri_scheme_request_finish_error(req, e);
        g_error_free(e);
        return;
    }
    const gsize n = body.size();
    gchar *copy = static_cast<gchar *>(g_memdup2(body.data(), n ? n : 1));
    GInputStream *in = g_memory_input_stream_new_from_data(copy, static_cast<gssize>(n), g_free);
    if (csp.empty()) {
        webkit_uri_scheme_request_finish(req, in, static_cast<gint64>(n), mime.c_str());
    } else {
        WebKitURISchemeResponse *resp = webkit_uri_scheme_response_new(in, static_cast<gint64>(n));
        webkit_uri_scheme_response_set_content_type(resp, mime.c_str());
        SoupMessageHeaders *hd = soup_message_headers_new(SOUP_MESSAGE_HEADERS_RESPONSE);
        soup_message_headers_append(hd, "Content-Security-Policy", csp.c_str());
        if (sandboxedOrigin) soup_message_headers_append(hd, "Access-Control-Allow-Origin", "null");
        webkit_uri_scheme_response_set_http_headers(resp, hd);
        webkit_uri_scheme_request_finish_with_response(req, resp);
        g_object_unref(resp);
    }
    g_object_unref(in);
}

std::string normalizePathKeepCase(const std::string &uriPath) {
    std::string p = uriPath.substr(0, uriPath.find_first_of("?#"));
    std::string d;
    for (size_t i = 0; i < p.size(); ++i) {
        if (p[i] == '%' && i + 2 < p.size() && std::isxdigit(static_cast<unsigned char>(p[i + 1])) &&
            std::isxdigit(static_cast<unsigned char>(p[i + 2]))) {
            d.push_back(static_cast<char>(std::stoi(p.substr(i + 1, 2), nullptr, 16)));
            i += 2;
        } else {
            d.push_back(p[i]);
        }
    }
    size_t start = 0;
    while (start < d.size() && d[start] == '/') ++start;
    return d.substr(start);
}

void openExternal(const std::string &url) {
    static gint64 last = 0;
    if (!externalLinkAllowed(url)) {
        say("nui: not opening " + url.substr(0, 200) + ": only https, http and discord links");
        return;
    }
    const gint64 now = g_get_monotonic_time();
    if (last && now - last < 1000000) return;
    last = now;
    const char *env = std::getenv("VIMP_NUI_OPENER");
    if (!(env && *env)) {
        GError *busErr = nullptr;
        GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &busErr);
        if (bus) {
            GVariantBuilder opts;
            g_variant_builder_init(&opts, G_VARIANT_TYPE("a{sv}"));
            g_dbus_connection_call(
                bus, "org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop", "org.freedesktop.portal.OpenURI", "OpenURI",
                g_variant_new("(ssa{sv})", "", url.c_str(), &opts), nullptr, G_DBUS_CALL_FLAGS_NONE, 5000, nullptr,
                [](GObject *src, GAsyncResult *res, gpointer data) {
                    GError *e = nullptr;
                    GVariant *r = g_dbus_connection_call_finish(G_DBUS_CONNECTION(src), res, &e);
                    std::string *u = static_cast<std::string *>(data);
                    if (r) {
                        g_variant_unref(r);
                    } else {
                        say("nui: the desktop portal would not open " + *u + ": " + (e ? e->message : "?") + "; trying xdg-open");
                        gchar *argv2[3] = {const_cast<gchar *>("xdg-open"), const_cast<gchar *>(u->c_str()), nullptr};
                        GError *e2 = nullptr;
                        if (!g_spawn_async(nullptr, argv2, nullptr, static_cast<GSpawnFlags>(G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL), nullptr, nullptr, nullptr, &e2)) {
                            say(std::string("nui: could not open the link: ") + (e2 ? e2->message : "?"));
                            if (e2) g_error_free(e2);
                        }
                    }
                    if (e) g_error_free(e);
                    delete u;
                },
                new std::string(url));
            g_object_unref(bus);
            return;
        }
        say(std::string("nui: no session bus for the portal (") + (busErr ? busErr->message : "?") + "); using xdg-open");
        if (busErr) g_error_free(busErr);
    }
    const std::string opener = env && *env ? env : "xdg-open";
    gchar *argv[3] = {const_cast<gchar *>(opener.c_str()), const_cast<gchar *>(url.c_str()), nullptr};
    GPid pid = 0;
    GError *err = nullptr;
    if (!g_spawn_async(nullptr, argv, nullptr,
                       static_cast<GSpawnFlags>(G_SPAWN_SEARCH_PATH | G_SPAWN_DO_NOT_REAP_CHILD | G_SPAWN_STDOUT_TO_DEV_NULL |
                                                G_SPAWN_STDERR_TO_DEV_NULL),
                       nullptr, nullptr, &pid, &err)) {
        say("nui: could not open " + url + ": " + (err ? err->message : "?"));
        if (err) g_error_free(err);
        return;
    }
    g_child_watch_add(pid, [](GPid p, gint, gpointer) { g_spawn_close_pid(p); }, nullptr);
}

std::string prop(JSCValue *v, const char *name) {
    JSCValue *p = jsc_value_object_get_property(v, name);
    std::string out;
    if (p && !jsc_value_is_undefined(p) && !jsc_value_is_null(p)) {
        gchar *s = jsc_value_to_string(p);
        if (s) out = s;
        g_free(s);
    }
    if (p) g_object_unref(p);
    return out;
}

gboolean onPolicy(WebKitWebView *, WebKitPolicyDecision *d, WebKitPolicyDecisionType type, gpointer) {
    if (type != WEBKIT_POLICY_DECISION_TYPE_NAVIGATION_ACTION && type != WEBKIT_POLICY_DECISION_TYPE_NEW_WINDOW_ACTION) return FALSE;
    WebKitNavigationAction *a = webkit_navigation_policy_decision_get_navigation_action(WEBKIT_NAVIGATION_POLICY_DECISION(d));
    WebKitURIRequest *r = webkit_navigation_action_get_request(a);
    const std::string uri = r ? webkit_uri_request_get_uri(r) : "";
    const std::string scheme = lower(uri.substr(0, uri.find(':')));
    if (type == WEBKIT_POLICY_DECISION_TYPE_NEW_WINDOW_ACTION || (scheme != "vnui" && scheme != "about" && scheme != "data" && scheme != "blob")) {
        if (type == WEBKIT_POLICY_DECISION_TYPE_NEW_WINDOW_ACTION && webkit_navigation_action_is_user_gesture(a)) openExternal(uri);
        webkit_policy_decision_ignore(d);
        return TRUE;
    }
    return FALSE;
}

void onRootMessage(WebKitUserContentManager *, WebKitJavascriptResult *result, gpointer) {
    JSCValue *v = webkit_javascript_result_get_js_value(result);
    if (!v || !jsc_value_is_object(v)) return;
    const std::string t = prop(v, "t");
    if (t == "root_ready") {
        g_rootReady = true;
        for (const std::string &js : g_waiting) runJs(js);
        g_waiting.clear();
        g_out.post(encode(FROM_HELLO, {}));
    } else if (t == "call") {
        const std::string res = prop(v, "res"), name = prop(v, "name"), body = prop(v, "body"), id = prop(v, "id");
        g_out.post(encode(FROM_CALL, {res, name, body, id}));
    } else if (t == "log") {
        const std::string res = prop(v, "res"), msg = prop(v, "msg"), stack = prop(v, "stack");
        if (stack.empty()) g_out.post(encode(FROM_LOG, {res, msg}));
        else g_out.post(encode(FROM_LOG, {res, msg, stack}));
    } else if (t == "console") {
        g_out.post(encode(FROM_CONSOLE, {prop(v, "res"), prop(v, "lv"), prop(v, "msg")}));
    } else if (t == "open_url") {
        openExternal(prop(v, "url"));
    }
}

void handle(const Frame &f) {
    auto field = [&](size_t i) { return i < f.fields.size() ? f.fields[i] : std::string(); };
    switch (f.kind) {
    case TO_FILE: {
        const std::string key = lower(field(0)), path = normalizePath(field(1));
        if (key.empty() || path.empty()) return;
        Resource &r = g_res[key];
        if (r.name.empty()) r.name = field(0);
        r.files[path] = field(2);
        break;
    }
    case TO_PAGE: {
        const std::string key = lower(field(0));
        std::string path = field(1);
        while (!path.empty() && path[0] == '/') path.erase(0, 1);
        const std::string origin = "vnui://cfx-nui-" + key;
        g_pages.insert(key);
        runJs("__vimpPage(" + jsString(field(0)) + "," + jsString(origin + "/" + path) + "," + jsString(origin) + ")");
        break;
    }
    case TO_DROP: {
        const std::string key = lower(field(0));
        g_pages.erase(key);
        g_res.erase(key);
        runJs("__vimpDrop(" + jsString(field(0)) + ")");
        break;
    }
    case TO_MESSAGE: {
        std::string json = field(1);
        if (json.empty()) json = "null";
        runJs("__vimpMsg(" + jsString(field(0)) + "," + json + ")");
        break;
    }
    case TO_PFILE: {
        const std::string name = field(0), path = field(1);
        if (!validPersonalName(name) || !validFilePath(path)) return;
        g_personal[name][path] = field(2);
        break;
    }
    case TO_PPAGE: {
        const std::string name = field(0), path = field(1);
        if (!validPersonalName(name) || !validFilePath(path)) return;
        g_personalPages.insert(name);
        runJs("__vimpPPage(" + jsString(name) + "," + jsString("vnui://personal/" + name + "/" + path) + ")");
        break;
    }
    case TO_PDROP: {
        const std::string name = field(0);
        g_personalPages.erase(name);
        g_personal.erase(name);
        runJs("__vimpPDrop(" + jsString(name) + ")");
        break;
    }
    case TO_PMESSAGE: {
        std::string json = field(1);
        if (json.empty()) json = "null";
        if (validPersonalName(field(0))) runJs("__vimpPMsg(" + jsString(field(0)) + "," + json + ")");
        break;
    }
    case TO_DEVTOOLS: {
        WebKitWebInspector *ins = webkit_web_view_get_inspector(g_view);
        webkit_web_inspector_show(ins);
        break;
    }
    case TO_REPLY: {
        const std::string id = field(0);
        if (id.empty() || id.find_first_not_of("0123456789") != std::string::npos) return;
        runJs("__vimpReply(" + id + "," + jsString(field(1)) + ")");
        break;
    }
    case TO_SIZE: {
        const int w = std::atoi(field(0).c_str()), h = std::atoi(field(1).c_str());
        if (w < 64 || h < 64 || w > 8192 || h > 8192 || (w == g_w && h == g_h)) break;
        {
            std::lock_guard<std::mutex> lk(g_out.mu);
            g_w = w;
            g_h = h;
            g_out.rgba.clear();
            g_out.pending = {};
        }
        g_prev.clear();
        gtk_widget_set_size_request(GTK_WIDGET(g_view), w, h);
        gtk_window_resize(GTK_WINDOW(g_win), w, h);
        g_idle = 0;
        break;
    }
    case TO_FOCUS: {
        const bool kb = field(1) == "1", cu = field(2) == "1";
        runJs("__vimpFocus(" + jsString(field(0)) + "," + (kb ? "true" : "false") + "," + (cu ? "true" : "false") + ")");
        if (kb) takeKeyboardFocus();
        break;
    }
    case TO_MOUSE: {
        const std::string kind = field(0);
        const double x = std::atof(field(1).c_str()), y = std::atof(field(2).c_str());
        const int b = std::atoi(field(3).c_str());
        if (kind == "m") sendMotion(x, y);
        else if (kind == "d" || kind == "u") sendButton(x, y, b, kind == "d");
        else if (kind == "w") sendWheel(x, y, b);
        break;
    }
    case TO_KEY:
        sendVk(std::atoi(field(0).c_str()), field(1) == "1");
        break;
    case TO_TEXT:
        sendText(field(0));
        break;
    default:
        break;
    }
}

FrameReader g_in;

gboolean onStdin(gint fd, GIOCondition cond, gpointer) {
    char buf[65536];
    for (;;) {
        const ssize_t n = ::read(fd, buf, sizeof buf);
        if (n > 0) {
            g_in.feed(buf, static_cast<size_t>(n));
            continue;
        }
        if (n == 0 || (errno != EAGAIN && errno != EINTR)) {
            g_main_loop_quit(g_loop);
            return G_SOURCE_REMOVE;
        }
        if (errno == EINTR) continue;
        break;
    }
    Frame f;
    while (g_in.take(&f)) handle(f);
    if (g_in.bad()) {
        say("nui: a bad frame on stdin, stopping");
        g_main_loop_quit(g_loop);
        return G_SOURCE_REMOVE;
    }
    if (cond & (G_IO_HUP | G_IO_ERR)) {
        g_main_loop_quit(g_loop);
        return G_SOURCE_REMOVE;
    }
    return G_SOURCE_CONTINUE;
}

bool g_inflight = false;

void onSnapshot(GObject *src, GAsyncResult *res, gpointer) {
    g_inflight = false;
    GError *err = nullptr;
    cairo_surface_t *s = webkit_web_view_get_snapshot_finish(WEBKIT_WEB_VIEW(src), res, &err);
    if (!s) {
        say(std::string("nui: snapshot failed: ") + (err ? err->message : "?"));
        if (err) g_error_free(err);
        return;
    }
    cairo_surface_flush(s);
    const int w = cairo_image_surface_get_width(s), h = cairo_image_surface_get_height(s), stride = cairo_image_surface_get_stride(s);
    const uint8_t *data = cairo_image_surface_get_data(s);
    if (data && w == g_w && h == g_h && stride == w * 4) {
        if (g_prev.size() != static_cast<size_t>(stride) * h) g_prev.assign(static_cast<size_t>(stride) * h, 0);
        const Rect box = diffBox(g_prev.data(), data, w, h);
        if (!box.empty()) {
            g_out.addPixels(box, data, static_cast<size_t>(stride));
            std::memcpy(g_prev.data(), data, g_prev.size());
            g_idle = 0;
        }
    }
    cairo_surface_destroy(s);
}

gboolean onTick(gpointer) {
    if (g_inflight || !g_rootReady) return G_SOURCE_CONTINUE;
    const bool none = g_pages.empty() && g_personalPages.empty();
    if (none && g_idle >= kIdleFrames) return G_SOURCE_CONTINUE;
    if (none) ++g_idle;
    g_inflight = true;
    webkit_web_view_get_snapshot(g_view, WEBKIT_SNAPSHOT_REGION_VISIBLE, WEBKIT_SNAPSHOT_OPTIONS_TRANSPARENT_BACKGROUND, nullptr, onSnapshot, nullptr);
    return G_SOURCE_CONTINUE;
}

}  // namespace

int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--size" && i + 1 < argc) {
            int w = 0, h = 0;
            if (std::sscanf(argv[++i], "%dx%d", &w, &h) == 2 && w > 0 && h > 0 && w <= 8192 && h <= 8192) {
                g_w = w;
                g_h = h;
            }
        }
    }
    setenv("WEBKIT_DISABLE_DMABUF_RENDERER", "1", 0);
    if (!gtk_init_check(&argc, &argv)) {
        say("nui: no display to draw pages on (GTK could not start)");
        return 2;
    }
    GtkWidget *win = gtk_offscreen_window_new();
    g_win = win;
    gtk_window_set_default_size(GTK_WINDOW(win), g_w, g_h);

    WebKitWebContext *ctx = webkit_web_context_new_ephemeral();
    webkit_web_context_register_uri_scheme(ctx, "vnui", onScheme, nullptr, nullptr);
    WebKitSecurityManager *sec = webkit_web_context_get_security_manager(ctx);
    webkit_security_manager_register_uri_scheme_as_secure(sec, "vnui");
    webkit_security_manager_register_uri_scheme_as_cors_enabled(sec, "vnui");

    WebKitUserContentManager *ucm = webkit_user_content_manager_new();
    webkit_user_content_manager_register_script_message_handler(ucm, "vimp");
    g_signal_connect(ucm, "script-message-received::vimp", G_CALLBACK(onRootMessage), nullptr);

    g_view = WEBKIT_WEB_VIEW(g_object_new(WEBKIT_TYPE_WEB_VIEW, "web-context", ctx, "user-content-manager", ucm, nullptr));
    const GdkRGBA clear = {0, 0, 0, 0};
    webkit_web_view_set_background_color(g_view, &clear);
    webkit_settings_set_enable_developer_extras(webkit_web_view_get_settings(g_view), TRUE);
    g_signal_connect(g_view, "create", G_CALLBACK(+[](WebKitWebView *, WebKitNavigationAction *a, gpointer) -> GtkWidget * {
        WebKitURIRequest *r = webkit_navigation_action_get_request(a);
        if (r && webkit_navigation_action_is_user_gesture(a)) openExternal(webkit_uri_request_get_uri(r));
        return nullptr;
    }), nullptr);
    g_signal_connect(g_view, "decide-policy", G_CALLBACK(onPolicy), nullptr);
    g_signal_connect(webkit_web_view_get_inspector(g_view), "attach", G_CALLBACK(+[](WebKitWebInspector *ins, gpointer) -> gboolean {
        static GtkWidget *win = nullptr;
        if (!win) {
            win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
            gtk_window_set_title(GTK_WINDOW(win), "VI:MP Web Inspector");
            gtk_window_set_default_size(GTK_WINDOW(win), 1000, 700);
            gtk_container_add(GTK_CONTAINER(win), GTK_WIDGET(webkit_web_inspector_get_web_view(ins)));
            g_signal_connect(win, "delete-event", G_CALLBACK(+[](GtkWidget *w, GdkEvent *, gpointer d) -> gboolean {
                gtk_widget_hide(w);
                webkit_web_inspector_close(WEBKIT_WEB_INSPECTOR(d));
                return TRUE;
            }), ins);
        }
        gtk_widget_show_all(win);
        gtk_window_present(GTK_WINDOW(win));
        return TRUE;
    }), nullptr);
    g_signal_connect(webkit_web_view_get_inspector(g_view), "bring-to-front", G_CALLBACK(+[](WebKitWebInspector *, gpointer) -> gboolean { say("nui: inspector bring-to-front"); return FALSE; }), nullptr);
    g_signal_connect(webkit_web_view_get_inspector(g_view), "closed", G_CALLBACK(+[](WebKitWebInspector *, gpointer) { say("nui: inspector closed"); }), nullptr);
    g_signal_connect(webkit_web_view_get_inspector(g_view), "open-window", G_CALLBACK(+[](WebKitWebInspector *, gpointer) -> gboolean {
        say("nui: the inspector asked for a window of its own");
        return FALSE;
    }), nullptr);
    gtk_container_add(GTK_CONTAINER(win), GTK_WIDGET(g_view));
    gtk_widget_set_size_request(GTK_WIDGET(g_view), g_w, g_h);
    gtk_widget_show_all(win);
    webkit_web_view_load_uri(g_view, "vnui://nui/");

    fcntl(STDIN_FILENO, F_SETFL, fcntl(STDIN_FILENO, F_GETFL) | O_NONBLOCK);
    g_unix_fd_add(STDIN_FILENO, static_cast<GIOCondition>(G_IO_IN | G_IO_HUP | G_IO_ERR), onStdin, nullptr);
    g_timeout_add(kCaptureMs, onTick, nullptr);

    std::thread writer([] { g_out.run(); });
    g_loop = g_main_loop_new(nullptr, FALSE);
    g_main_loop_run(g_loop);
    {
        std::lock_guard<std::mutex> lk(g_out.mu);
        g_out.stop = true;
    }
    g_out.cv.notify_all();
    writer.join();
    return 0;
}
