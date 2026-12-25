// SPDX-License-Identifier: GPL-3.0-or-later
// The page helper's parts that need no browser (nui/nui_core.hpp).
#include <cstdio>
#include <cstdlib>

#include "../nui/nui_core.hpp"

using namespace vimp_nui;

static int g_failed = 0;
static void check(bool ok, const char *what) {
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_failed;
}

int main() {
    {
        const std::string f = encode(TO_FILE, {"Speedo", "html/index.html", std::string("a\0b", 3)});
        FrameReader r;
        r.feed(f.data(), 7);
        Frame out;
        check(!r.take(&out), "half a frame is not a frame");
        r.feed(f.data() + 7, f.size() - 7);
        check(r.take(&out) && out.kind == TO_FILE && out.fields.size() == 3, "a whole frame comes out with its fields");
        check(out.fields[0] == "Speedo" && out.fields[2] == std::string("a\0b", 3), "fields keep their bytes, a zero too");
        check(!r.take(&out), "and then nothing");
        const std::string two = encode(TO_DROP, {"a"}) + encode(TO_DROP, {"b"});
        FrameReader q;
        q.feed(two.data(), two.size());
        check(q.take(&out) && out.fields[0] == "a" && q.take(&out) && out.fields[0] == "b" && !q.take(&out), "two frames in one read");
        const std::string empty = encode(FROM_HELLO, {});
        FrameReader e;
        e.feed(empty.data(), empty.size());
        check(e.take(&out) && out.kind == FROM_HELLO && out.fields.empty(), "a frame with no fields");
        FrameReader big;
        const uint32_t huge = kMaxFrameBytes + 1;
        big.feed(reinterpret_cast<const char *>(&huge), 4);
        check(!big.take(&out) && big.bad(), "a length over the limit makes the stream bad");
        std::string cut = encode(TO_FILE, {"abc"});
        cut[5] = 100;
        FrameReader c;
        c.feed(cut.data(), cut.size());
        check(!c.take(&out) && c.bad(), "a field longer than its frame makes the stream bad");
    }
    {
        check(normalizePath("/html/Index.HTML") == "html/index.html", "a path is lower case without its leading slash");
        check(normalizePath("/a/b.js?x=1#top") == "a/b.js", "query and fragment go");
        check(normalizePath("/fonts/My%20Font.ttf") == "fonts/my font.ttf", "percent-encoding is decoded");
        check(normalizePath("/a/../../etc/passwd") == "", "a path out of the folder is refused");
        check(normalizePath("/a/%2e%2e/b") == "", "an encoded .. is refused too");
        check(normalizePath("\\a\\b.css") == "a/b.css", "backslashes become slashes");
        check(std::string(mimeFor("x/app.JS")) == "text/javascript; charset=utf-8", "js mime");
        check(std::string(mimeFor("a.woff2")) == "font/woff2" && std::string(mimeFor("a.unknown")) == "application/octet-stream", "font and unknown mime");
    }
    {
        check(rewriteNuiUrls("<img src=\"nui://MyHud/img/logo.png\">") == "<img src=\"vnui://cfx-nui-myhud/img/logo.png\">", "nui:// in html");
        check(rewriteNuiUrls("background: url(nui://menu-v2/bg.webp)") == "background: url(vnui://cfx-nui-menu-v2/bg.webp)", "nui:// in css");
        check(rewriteNuiUrls("nui://bad.host/x") == "nui://bad.host/x", "a host that is not a resource name stays");
        check(rewriteNuiUrls("no pages here") == "no pages here", "text without one is unchanged");
        check(rewriteNuiUrls("nui://a/x nui://b/y") == "vnui://cfx-nui-a/x vnui://cfx-nui-b/y", "several in a row");
    }
    {
        const std::string s = "S();";
        check(injectShim("<!DOCTYPE html><html><head class=\"a\"><title>x</title></head></html>", s) ==
                  "<!DOCTYPE html><html><head class=\"a\"><script>S();</script><title>x</title></head></html>",
              "the shim goes first in <head> and keeps the doctype and attributes");
        check(injectShim("<html><body>x</body></html>", s) == "<html><script>S();</script><body>x</body></html>", "no head: after <html>");
        check(injectShim("<p>hi</p>", s) == "<script>S();</script><p>hi</p>", "neither: in front");
        check(injectShim("<header>x</header><head>y</head>", s).find("<header><script>") == std::string::npos, "<header> is not <head>");
    }
    {
        check(jsString("a\"b\\c\nd") == "\"a\\\"b\\\\c\\nd\"", "a js string is escaped");
        check(jsString(std::string("\x01")) == "\"\\u0001\"", "a control character becomes \\u0001");
    }
    {
        const int w = 8, h = 6;
        std::vector<uint8_t> a(w * h * 4, 0), b = a;
        check(diffBox(a.data(), b.data(), w, h).empty(), "two equal pictures differ nowhere");
        b[(2 * w + 3) * 4] = 1;
        b[(4 * w + 6) * 4 + 3] = 9;
        const Rect r = diffBox(a.data(), b.data(), w, h);
        check(r.x == 3 && r.y == 2 && r.w == 4 && r.h == 3, "the box spans the first and last changed pixel");
        b = a;
        b[(5 * w + 7) * 4 + 1] = 2;
        const Rect c = diffBox(a.data(), b.data(), w, h);
        check(c.x == 7 && c.y == 5 && c.w == 1 && c.h == 1, "a corner pixel is a 1x1 box");
    }
    {
        const uint8_t bgra[8] = {15, 15, 100, 128, 10, 20, 30, 255};
        uint8_t out[8] = {};
        toStraightRgba(bgra, 8, {0, 0, 2, 1}, out);
        check(out[0] == 199 && out[1] == 30 && out[2] == 30 && out[3] == 128, "premultiplied BGRA at alpha 128 becomes straight RGBA, red 100 back to 199 (200 premultiplied loses one)");
        check(out[4] == 30 && out[5] == 20 && out[6] == 10 && out[7] == 255, "an opaque pixel only swaps its channels");
        const uint8_t clear[4] = {0, 0, 0, 0};
        uint8_t o[4] = {9, 9, 9, 9};
        toStraightRgba(clear, 4, {0, 0, 1, 1}, o);
        check(o[3] == 0 && o[0] == 0, "a clear pixel stays clear");
        uint8_t pic[16] = {1, 2, 3, 255, 4, 5, 6, 255, 7, 8, 9, 255, 10, 11, 12, 255};
        uint8_t sub[4] = {};
        toStraightRgba(pic, 8, {1, 1, 1, 1}, sub);
        check(sub[0] == 12 && sub[2] == 10, "a rectangle inside a picture reads from its own place");
    }
    {
        check(validPersonalName("hud-clock") && validPersonalName("a1") && validPersonalName("0x_y"), "personal names that are fine");
        check(!validPersonalName("a") && !validPersonalName("-ab") && !validPersonalName("Ab") && !validPersonalName("a b") &&
                  !validPersonalName(std::string(49, 'a')),
              "personal names that are not");
        check(validFilePath("index.html") && validFilePath("img/a b.png") && validFilePath("a/b/c.js"), "file paths that are fine");
        check(!validFilePath("") && !validFilePath("/a") && !validFilePath("a//b") && !validFilePath("../a") && !validFilePath("a/./b") &&
                  !validFilePath("a\\b") && !validFilePath("c:x") && !validFilePath("a?b") && !validFilePath(std::string(261, 'a')),
              "file paths that are not");
        check(externalLinkAllowed("https://discord.gg/abc") && externalLinkAllowed("HTTP://example.com/x?y=1#z") &&
                  externalLinkAllowed("discord://-/channels/1/2"),
              "links that may open");
        check(!externalLinkAllowed("file:///etc/passwd") && !externalLinkAllowed("javascript:alert(1)") && !externalLinkAllowed("https://") &&
                  !externalLinkAllowed("https:///x") && !externalLinkAllowed("https://a b") && !externalLinkAllowed("https://a\"b") &&
                  !externalLinkAllowed("vnui://nui/") && !externalLinkAllowed("") && !externalLinkAllowed(std::string(2049, 'a')) &&
                  !externalLinkAllowed("https://a.b/x\ny"),
              "links that may not");
        check(personalCsp("hud").find("default-src vnui://personal/hud/;") == 0 && personalCsp("hud").find("connect-src vnui://personal/hud/;") != std::string::npos,
              "the policy names the page's own folder");
    }
    {
        FocusState f;
        check(f.set("join", true, true) && f.keyboardTaken() && f.cursorTaken(), "a page takes the keys");
        check(f.set("menu", true, false) && f.res == "menu", "the latest page holds the focus");
        check(f.set("menu", false, false) && !f.focused() && !f.keyboardTaken(),
              "its release gives the keys back, though the first page never released");
        f.set("menu", true, true);
        check(!f.set("join", false, false) && f.res == "menu", "a release by a page that holds nothing is ignored");
        f.keep["menu"] = true;
        check(f.focused() && f.keepingInput() && !f.keyboardTaken() && !f.cursorTaken(), "keepInput leaves the keys to the game");
        f.drop("menu");
        check(!f.focused() && !f.kept("menu"), "a dropped page lets go and its setting is forgotten");
    }
    std::printf(g_failed ? "nui core unit: %d FAILED\n" : "nui core unit OK\n", g_failed);
    return g_failed ? 1 : 0;
}
