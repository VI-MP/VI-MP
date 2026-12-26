// loadprogress_test: loadprogress.h (how far the loading is, for the server's loading screen). No game.
#include "loadprogress.h"

#include <cstdio>
#include <cstring>

using namespace loadprogress;

static int g_fail = 0;
static void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++g_fail;
    }
}

struct Count {
    double at;  // seconds after the window
    uint64_t left;
};

// Plays a start: the shaders' counts as the layer's log had them, then when each stage ended. The furthest the fraction
// was from the share of the wait that had really passed, and whether it ever went back.
static double at90 = -1;  // the fraction 90 s after the window
static double play(Meter& m, const Count* counts, int n, double drained, double scripts, double joined, double in, bool say) {
    const char* manifest = "INFO larp_gpu::pipeline::manifest: pipeline warm manifest: loaded, pipelines with a blob on disk entries=100154 file=\"current\"\n";
    ShaderLog log;
    log.feed(manifest, std::strlen(manifest));
    double worst = 0, last = 0;
    at90 = -1;
    int next = 0;
    bool back = false;
    m.start(1000);
    for (int step = 0; step * 0.25 < in; ++step) {
        const double at = step * 0.25;
        const uint64_t now = 1000 + static_cast<uint64_t>(at * 1000);
        while (next < n && counts[next].at <= at) {
            char line[160];
            std::snprintf(line, sizeof line, "INFO larp_gpu::host: 60.0 fps; dropped per frame: 0 without a host pipeline (%llu being made), 0 indirect\n",
                          static_cast<unsigned long long>(counts[next++].left));
            log.feed(line, std::strlen(line));
        }
        if (at >= drained && !log.drained()) log.feed("INFO x: pipelines: startup queue drained, switching\n", 52);
        if (m.stage() == kShaders) m.counted(log.fraction(), now);
        if (log.drained()) m.enter(kGame, now);
        if (at >= scripts) m.enter(kJoin, now);
        if (at >= joined) m.enter(kWorld, now);
        const double f = m.fraction(now);
        back = back || f < last;
        last = f;
        worst = std::max(worst, std::abs(f - at / in));
        if (std::abs(at - 90) < 0.01) at90 = f;
        if (say && step % 20 == 0) std::printf("  %5.1f s  %3.0f %%  (%3.0f %% of the wait)\n", at, f * 100, 100 * at / in);
    }
    check(!back, "it never goes back");
    check(last < 1, "1 only once the player is in");
    check(m.finish(1000 + static_cast<uint64_t>(in * 1000)) && m.fraction(0) == 1, "and then it is 1");
    check(!m.finish(0), "once");
    return worst;
}

int main() {
    // Two starts of VODKA 0.9.1 on one PC: the shaders in its cache, and nearly all of them made again.
    const Count warm[] = {{5.8, 84480}, {11.3, 0}};
    const Count cold[] = {{5.8, 102044}, {16.0, 101118}, {26.2, 99835}, {36.2, 98454}, {46.4, 98036}, {56.5, 97731}, {67.2, 96175},
                          {77.4, 95929}, {87.6, 95592}, {97.7, 93981}, {107.9, 90136}, {112.9, 85274}, {118.0, 22997}, {123.0, 10275}, {128.1, 0}};
    Meter m;
    const double first = play(m, warm, 2, 9.1, 32.4, 36, 40, true);
    std::printf("a start like the first times written here: %.0f points off at most\n", first * 100);
    check(first < 0.12, "close to the wait on a usual start");

    // Another day on that PC, on a server with 46 resources: shaders 19.8 s, game 16.1 s, join 2.7 s, world 2 s.
    const Count other[] = {{6.2, 51750}, {11.5, 47580}, {19.8, 0}};
    Meter day;
    const double second = play(day, other, 3, 19.8, 35.9, 38.6, 40.6, true);
    std::printf("the same with slower shaders: %.0f points off at most\n", second * 100);
    check(second < 0.2, "still close");

    Meter slow;
    slow.usual.load(m.usual.text());
    const double again = play(slow, cold, 15, 130.0, 132.9, 141.0, 146.0, true);
    std::printf("every shader made again: %.0f points off at most\n", again * 100);
    check(at90 > 0 && at90 < 0.2, "few shaders are done after 90 s, and it says so");

    // A PC twice as slow learns it.
    Meter learn;
    for (int i = 0; i < 2; ++i) {
        Meter one;
        one.usual.load(learn.usual.text());
        play(one, nullptr, 0, 18, 65, 82, 92, false);
        learn.usual = one.usual;
    }
    const double learned = play(learn, nullptr, 0, 18, 65, 82, 92, false);
    std::printf("a slower PC, third start: %.0f points off at most\n", learned * 100);
    check(learned < 0.05, "a PC's own times are learned");

    Usual u;
    u.add(kGame, 3000);
    check(u.ms(kGame) == kFirstMs[kGame], "one odd start changes nothing");
    u.add(kGame, 3000);
    check(u.ms(kGame) == 3000, "two do");
    Usual read;
    read.load(u.text() + "nonsense\nshaders x\nworld 1 99999999999 -4\n");
    check(read.ms(kGame) == 3000 && read.ms(kShaders) == kFirstMs[kShaders], "kept and read back");

    ShaderLog log;
    check(log.fraction() < 0 && !log.told(), "nothing is known without a log");
    for (const char* part : {"INFO pipeline warm manifest: loa", "ded, entries=200 file\nINFO without a host pipe", "line (50 being made), 0\nINFO other\n"})
        log.feed(part, std::strlen(part));
    check(log.told() && log.done() == 150 && log.fraction() == 0.75, "a line read in pieces");
    log.feed("without a host pipeline (500 being made)\n", 41);
    check(log.done() == 0 && log.fraction() == 0, "more left than the list had: none done");
    ShaderLog fresh;  // a new cache: no manifest, the list alone
    for (const char* part : {"INFO x: pipeline warm manifest: no entries file=\"none\"\n",
                             "INFO x: pipelines: those of the title's creations in earlier runs are queued listed=89051 drawn_only=false "
                             "quad_mask_variants=13785 drawn_preloads=5336\n",
                             "INFO x: without a host pipeline (29425 being made)\n"})
        fresh.feed(part, std::strlen(part));
    check(fresh.total() == 102836 && fresh.done() == 73411, "the whole list with a new cache");
    ShaderLog bare;
    bare.feed("without a host pipeline (100 being made)\nwithout a host pipeline (25 being made)\n", 81);
    check(bare.told() && bare.total() == 100 && bare.done() == 75, "no total said: the first count is it");
    check(message(0.4201, kShaders, log.done(), log.total()) ==
              "{\"type\":\"loadProgress\",\"eventName\":\"loadProgress\",\"loadFraction\":0.420,\"stage\":\"shaders\",\"done\":0,\"total\":500}",
          "the message, counted");
    check(message(1, kStages, 0, 0) == "{\"type\":\"loadProgress\",\"eventName\":\"loadProgress\",\"loadFraction\":1.000,\"stage\":\"done\"}", "and at the end");

    Meter skip;
    skip.start(0);
    skip.enter(kJoin, 5000);
    check(skip.usual.ms(kShaders) == kFirstMs[kShaders], "a stage passed over is not learned from");
    skip.enter(kGame, 6000);
    check(skip.stage() == kJoin, "stages only go forward");

    std::printf(g_fail ? "loadprogress_test: %d failed\n" : "loadprogress_test: all checks passed\n", g_fail);
    return g_fail != 0;
}
