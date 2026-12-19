// concore_test: concore.h (the F8 console's lines, words, on/off values, Tab and resmon's text), no game.
#include "concore.h"
#include "contoolbar.h"
#include "perfstats.h"

#include <cstdio>
#include <thread>

static int g_fail = 0;
static void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_fail;
}

#define CHECK(x) check((x), #x)

int main() {
    using namespace concore;
    check(levelOf("script error: [x] boom") == ERR && levelOf("download FAILED") == ERR, "errors by their words");
    check(levelOf("phone: cannot keep the key") == WARN && levelOf("Access denied for command x.") == WARN, "warnings");
    check(levelOf("scripts: started chat (1 scripts)") == INFO, "the rest is plain");
    {
        Log log(3);
        check(log.last() == 0 && log.tail(5).empty(), "an empty log");
        for (const char* s : {"a", "b", "c", "d"}) log.push(s);
        auto t = log.tail(10);
        check(log.size() == 3 && t.size() == 3 && t.front().text == "b" && t.back().text == "d", "keeps the newest");
        check(log.last() == 4 && t.back().seq == 4, "line numbers go on");
        auto s = log.tail(1, 1);
        check(s.size() == 1 && s[0].text == "c", "scrolled back one");
        check(log.tail(5, 3).empty() && log.tail(2, 2).size() == 1, "scrolled past the start");
        log.clear();
        check(log.size() == 0 && log.last() == 4, "cleared, numbers kept");
    }
    {
        Log log(100000);
        std::thread a([&] { for (int i = 0; i < 20000; ++i) log.push("a"); });
        std::thread b([&] { for (int i = 0; i < 20000; ++i) log.push("b"); });
        for (int i = 0; i < 1000; ++i) log.tail(30, static_cast<size_t>(i % 7));
        a.join();
        b.join();
        check(log.size() == 40000 && log.last() == 40000, "several threads at once");
    }
    {
        Log log(5);
        log.push("> say ready", TYPED);
        log.pushClientLog("net: cannot send");
        log.pushClientLog("nui: callback failed");
        log.push("command denied", WARN);
        log.push("command error", ERR);
        log.push("ready", REPLY);
        auto shown = log.tail(10);
        check(shown.size() == 4 && shown[0].level == TYPED && shown[1].level == WARN
            && shown[2].level == ERR && shown[3].level == REPLY,
            "raw vimp.log is opt-in regardless of severity; command outcomes stay visible");
        check(log.tail(10, 0, true)[0].text == "net: cannot send"
            && log.tail(10, 0, true)[1].text == "nui: callback failed",
            "client log opt-in exposes raw engine and NUI lines");
        for (int i = 0; i < 20; ++i) log.pushClientLog("net: sent 20 packets");
        check(log.size() == 4 && log.tail(1, 1)[0].text == "command error",
            "client log spam cannot evict commands and replies");
        check(log.size(true) == 5 && log.tail(1, 0, true)[0].text == "net: sent 20 packets",
            "opt-in feed retains client diagnostics");
        log.clear();
        check(log.size() == 0 && log.size(true) == 0, "clear clears both histories");
        check(find("console_log"), "client log command can complete");
        contoolbar::State menu;
        menu.select(1);
        menu.nextRow(-1);
        check(std::string(menu.activate()) == "console_log toggle", "Debug menu toggles the client log");
    }
    auto w = words("  set   tag_range  80 ");
    check(w.size() == 3 && w[0] == "set" && w[2] == "80", "words");
    check(rest("say  hola a  todos") == "hola a  todos" && rest("help") == "" && rest("  x y") == "y", "what follows");
    check(onOff("1") == 1 && onOff("On") == 1 && onOff("off") == 0 && onOff("NO") == 0 && onOff("2") == -1, "on and off");
    {
        std::vector<std::string> all = {"debug", "debug", "clear", "clearworld", "cmdlist", "resmon"};
        auto m = matches("CL", all);
        check(m.size() == 2 && m[0] == "clear" && m[1] == "clearworld", "what fits, sorted");
        check(matches("de", all).size() == 1, "each once");
        check(shared(m) == "clear" && shared({"cmdlist", "clear"}) == "c" && shared({}).empty(), "the start they share");
    }
    check(find("resmon") && find("ents")->kind == TEST && !find("nothing"), "the console's commands");
    {
        std::vector<Row> r = {{"b", 0.1f, 0, 1}, {"a", 0.1f, 0, 1}, {"c", 2.0f, 0, 1}};
        sortRows(r);
        check(r[0].name == "c" && r[1].name == "a" && r[2].name == "b", "busiest first, then by name");
    }
    {
        // As server/proto's resmon_round_trip_and_layout builds it: chat 0.5 / 0.25 / 312, x 0 / 0 / 90.
        std::vector<uint8_t> b = {0, 2, 0, 4, 0, 'c', 'h', 'a', 't'};
        auto put = [&](const void* p) { const uint8_t* q = static_cast<const uint8_t*>(p); b.insert(b.end(), q, q + 4); };
        float half = 0.5f, quarter = 0.25f, zero = 0;
        uint32_t kb1 = 312, kb2 = 90;
        put(&half); put(&quarter); put(&kb1);
        b.insert(b.end(), {1, 0, 'x'});
        put(&zero); put(&zero); put(&kb2);
        uint8_t st = 9;
        std::vector<Row> rows;
        check(readResmon(b.data(), b.size(), st, rows) && st == 0 && rows.size() == 2 && rows[0].name == "chat" &&
                  rows[0].ms == 0.5f && rows[0].peakMs == 0.25f && rows[0].kb == 312 && rows[1].name == "x" && rows[1].kb == 90,
              "a resmon answer");
        check(!readResmon(b.data(), b.size() - 1, st, rows), "cut short");
        b.push_back(0);
        check(!readResmon(b.data(), b.size(), st, rows), "bytes left over");
        const uint8_t denied[] = {1, 0, 0};
        check(readResmon(denied, 3, st, rows) && st == 1 && rows.empty(), "denied, no rows");
    }
    check(memText(312) == "312 KiB" && memText(1536) == "1.5 MiB", "memory");
    check(msText(0) == "0 ms" && msText(0.004f) == "<0.01 ms" && msText(1.234f) == "1.23 ms", "times");
    {
        using contoolbar::State;
        using contoolbar::Layout;
        const Layout l(10, 10, 300, 20, 80, 180);
        check(l.header(3).x == 235 && l.entry(3, 0).x == 130, "toolbar clamps tabs and dropdown at narrow width");
        State toolbar;
        toolbar.nextMenu(1);
        check(toolbar.menu == 0 && !toolbar.activate() && toolbar.confirming && toolbar.row == 0,
              "Quit first opens confirmation with Cancel selected");
        check(!toolbar.activate() && toolbar.menu == -1, "Enter on the default Cancel never quits");
        toolbar.nextMenu(1);
        toolbar.activate();
        toolbar.nextRow(1);
        const char* exit = toolbar.activate();
        check(exit && std::string(exit) == "quit" && toolbar.menu == -1, "Quit requires confirmed second action");
        toolbar.nextMenu(-1);
        check(toolbar.menu == 3, "left wraps to Overlays");
        toolbar.nextMenu(1);
        toolbar.nextMenu(1);
        const char* inspect = toolbar.activate();
        check(inspect && std::string(inspect) == "nui_devtools" && find(inspect),
              "debug toolbar reuses typed DevTools command");
        toolbar.reset();
        toolbar.pointer(l, 90, 20, true, true);
        toolbar.pointer(l, 90, 20, false, true);
        check(toolbar.menu == -1, "mouse held before opening cannot activate");
        toolbar.pointer(l, 90, 20, true, true);
        toolbar.pointer(l, 90, 20, false, true);
        check(toolbar.menu == 1 && toolbar.hit(l, 90, 32) == contoolbar::menuCount, "mouse opens Debug menu");
        toolbar.pointer(l, 90, 32, true, true);
        toolbar.pointer(l, 90, 32, true, false);
        check(!toolbar.pointer(l, 90, 32, false, true) && toolbar.menu == 1, "foreground loss cancels pending click");
        toolbar.pointer(l, 90, 32, true, true);
        check(!toolbar.pointer(l, 90, 55, false, true) && toolbar.menu == 1, "drag to another action does not execute");
        toolbar.pointer(l, 90, 32, true, true);
        const char* clicked = toolbar.pointer(l, 90, 32, false, true);
        check(clicked && std::string(clicked) == "nui_devtools", "same-entry click uses existing DevTools command");
        check(find("open_log") && find("resmon"), "toolbar log and resource monitor are typed commands");
        contoolbar::Pointer p;
        p.step(400, 300, true, 50, 50, 800, 600);
        check(p.x == 400 && p.y == 300, "the pointer opens where Windows' cursor is, without motion from before");
        p.step(410, 290, true, 9, -9, 800, 600);
        check(p.x == 410 && p.y == 290, "a cursor the game shows is followed, not the raw motion");
        p.step(410, 290, false, -30, 15, 800, 600);
        check(p.x == 380 && p.y == 305, "raw motion moves it while the game hides and holds the cursor");
        p.step(400, 300, false, 0, 0, 800, 600);
        check(p.x == 380 && p.y == 305, "a warp back to the centre does not move it");
        p.step(400, 300, false, -5000, -5000, 800, 600);
        check(p.x == 0 && p.y == 0, "it stays in the game's window");
        p.reset();
        p.step(400, 300, false, 0, 0, 800, 600);
        p.step(390, 310, false, 0, 0, 800, 600);
        check(p.x == 390 && p.y == 310, "with no raw motion a hidden cursor's own steps move it");
    }
    {
        // The performance overlays' numbers (perfstats.h).
        using namespace perfstats;
        CHECK(ceiling(58, 50) == 100 && ceiling(12, 50) == 50 && ceiling(130, 50) == 200 && ceiling(-1, 10) == 10);
        CHECK(say(-1, "%.0f%%") == "-" && say(61.4f, "%.0f%%") == "61%");
        Series s;
        for (int i = 0; i < 200; ++i) s.push(static_cast<float>(i));
        CHECK(s.v.size() == kReadings && s.last() == 199 && s.peak() == 199);

        Pings p;
        CHECK(p.loss(1000) == -1);
        for (uint64_t t = 1000; t < 11000; t += 1000) {  // one a second, one of ten lost
            p.sent(t, false);
            if (t != 4000) CHECK(p.answered(t, t + 40));
        }
        CHECK(p.rtt == 40 && p.jitter == 0);
        CHECK(p.loss(13000) == 10);
        p.sent(13000, true);
        CHECK(p.loss(13100) == 10);            // still on its way: not lost yet
        CHECK(!p.answered(13000, 13080));      // an extra one is not the clock's
        CHECK(p.rtt == 40 && p.jitter == 0);   // the best of the last five
        for (uint64_t t = 13010; t < 13050; t += 10) {
            p.sent(t, true);
            p.answered(t, t + 80);
        }
        CHECK(p.rtt == 80 && p.jitter == 5);
        p.sent(13070, true);
        p.answered(13070, 13060);              // sent after the frame began: no time at all, never negative
        CHECK(p.rtt == 0);
        CHECK(p.answered(4000, 13100));        // late after all: no longer lost
        CHECK(p.loss(13200) == 0);
        CHECK(p.answered(4000, 13200));        // a repeated answer changes nothing
        CHECK(p.loss(60000) == -1);            // nothing sent lately: not known
        p.reset();
        CHECK(p.rtt == -1 && p.pings.empty());
    }
    std::printf(g_fail ? "%d FAILED\n" : "all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
