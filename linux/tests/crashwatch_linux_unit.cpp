// SPDX-License-Identifier: GPL-3.0-or-later
// client/crashwatch.h on Linux, the real header: a crash and a hang each leave their reason in the log. Child
// processes crash and hang for real (a null write, abort, a script thread that stops); the parent reads the log back.
#include <windows.h>
#include <vhshim.h>

#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>

FILE *g_log = nullptr;
const char *g_step = "";
std::atomic<bool> g_keepAlive{true};
bool logServerTime(uint32_t &) { return false; }
bool gameInFront() { return true; }
uint64_t nowMs() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}
void logf(const char *fmt, ...) {
    if (!g_log) return;
    char b[1024];
    va_list a;
    va_start(a, fmt);
    vsnprintf(b, sizeof b, fmt, a);
    va_end(a);
    fprintf(g_log, "[00:00:00.000] %s\n", b);
    fflush(g_log);
}

static VhshimFaultHook g_hook = nullptr;
static bool g_hookTaken = false;
bool vhshim_fault_hook(VhshimFaultHook h) {
    g_hook = h;
    return g_hookTaken;
}

#include "../../client/crashwatch.h"

static int g_failed = 0;
static void check(bool ok, const std::string &what) {
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) ++g_failed;
}

static std::string slurp(const std::string &path) {
    std::ifstream f(path);
    return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

template <class F>
static int child(const std::string &log, F body) {
    fflush(nullptr);
    const pid_t pid = fork();
    if (pid == 0) {
        g_log = fopen(log.c_str(), "w");
        body();
        _exit(0);
    }
    int status = 0;
    waitpid(pid, &status, 0);
    return status;
}

static bool has(const std::string &text, const char *part) { return text.find(part) != std::string::npos; }

__attribute__((noinline)) static void spinHere(std::atomic<bool> &stop) {
    while (!stop.load()) usleep(1000);
}

int main() {
    char tmpl[] = "/tmp/vimp-crash-XXXXXX";
    if (!mkdtemp(tmpl)) return 1;
    const std::string dir = tmpl;

    {
        const std::string log = dir + "/segv.log";
        const int st = child(log, [] {
            g_step = "testing";
            crashwatch::start(true, 0);
            *static_cast<volatile int *>(nullptr) = 1;
        });
        const std::string t = slurp(log);
        check(WIFSIGNALED(st) && WTERMSIG(st) == SIGSEGV, "a null write: the process still dies of SIGSEGV");
        check(has(t, "crash: crash_log=1"), "the start is logged");
        check(has(t, "crash: the game is closing: SIGSEGV (segmentation fault) at "), "the line names the signal and says where");
        check(has(t, "touching 0x0 (address not mapped)"), "it says what was touched and why it failed");
        check(has(t, "our step testing") && has(t, "not our script thread"), "our step and the thread are in it");
        check(has(t, "crash: stack: ") && !has(t, "stack: (not read)"), "the stack is there");
        check(has(t, " \"") && !has(t, "thread ? "), "the thread's name is in it");
    }
    {
        const std::string log = dir + "/abort.log";
        const int st = child(log, [] { crashwatch::start(true, 0); abort(); });
        const std::string t = slurp(log);
        check(WIFSIGNALED(st) && WTERMSIG(st) == SIGABRT, "abort: the process still dies of SIGABRT");
        check(has(t, "SIGABRT (abort)") && !has(t, "SIGABRT (abort) at "), "abort: logged, with no faulting address");
    }
    {
        const std::string log = dir + "/prev.log";
        const int st = child(log, [] {
            struct sigaction act {};
            act.sa_handler = [](int) { _exit(7); };
            sigaction(SIGSEGV, &act, nullptr);
            crashwatch::start(true, 0);
            *static_cast<volatile int *>(nullptr) = 1;
        });
        check(WIFEXITED(st) && WEXITSTATUS(st) == 7 && has(slurp(log), "the game is closing: SIGSEGV"), "the handler that was there runs after ours");
    }
    {
        const std::string log = dir + "/handled.log";
        const int st = child(log, [] {
            struct sigaction act {};
            act.sa_flags = SA_SIGINFO;
            act.sa_sigaction = [](int, siginfo_t *info, void *) {
                if (!info->si_addr) _exit(9);
                void *page = reinterpret_cast<void *>(reinterpret_cast<uintptr_t>(info->si_addr) & ~uintptr_t(4095));
                mprotect(page, 4096, PROT_READ | PROT_WRITE);
            };
            sigaction(SIGSEGV, &act, nullptr);
            crashwatch::start(true, 0);
            void *m = mmap(nullptr, 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            *static_cast<volatile int *>(m) = 1;
            *static_cast<volatile int *>(nullptr) = 1;
        });
        const std::string t = slurp(log);
        check(has(t, "crash: that fault was handled, the game carries on"), "a fault the earlier handler fixed: said to be handled");
        check(WIFEXITED(st) && WEXITSTATUS(st) == 9, "the next real crash reaches the earlier handler again");
        size_t n = 0;
        for (size_t at = t.find("the game is closing"); at != std::string::npos; at = t.find("the game is closing", at + 1)) ++n;
        check(n == 2, "a crash after a handled fault is logged too (two crash lines)");
    }
    {
        const std::string log = dir + "/hook.log";
        child(log, [] {
            g_hookTaken = true;
            struct sigaction before {};
            sigaction(SIGSEGV, nullptr, &before);
            crashwatch::start(true, 0);
            struct sigaction after {};
            sigaction(SIGSEGV, nullptr, &after);
            if (!g_hook || before.sa_handler != after.sa_handler) _exit(3);
            g_hook(SIGSEGV, nullptr, nullptr);
            g_hook(0, nullptr, nullptr);
            g_hook(SIGSEGV, nullptr, nullptr);
        });
        const std::string t = slurp(log);
        check(has(t, "the game is closing: SIGSEGV") && !has(t, "SIGSEGV (segmentation fault) at "), "through the shim's hook: logged, SIGSEGV left to the guard");
        size_t n = 0;
        for (size_t at = t.find("the game is closing"); at != std::string::npos; at = t.find("the game is closing", at + 1)) ++n;
        check(has(t, "that fault was handled, the game carries on") && n == 2, "through the shim's hook: a handled fault clears the flag, the next one is logged");
    }
    {
        const std::string log = dir + "/hang.log";
        const int st = child(log, [] {
            g_step = "the loop";
            std::atomic<bool> stop{false};
            std::thread script([&] {
                crashwatch::beat(nowMs());
                spinHere(stop);
            });
            crashwatch::start(false, 300);
            usleep(1500 * 1000);
            crashwatch::beat(nowMs());
            usleep(700 * 1000);
            stop = true;
            script.join();
            g_keepAlive = false;
        });
        const std::string t = slurp(log);
        check(WIFEXITED(st) && WEXITSTATUS(st) == 0, "hang: the watch ran and the process ended normally");
        check(has(t, "hang: hang_log_ms=300"), "hang: the start is logged");
        check(has(t, "hang: our pass has not run for ") && has(t, "our step the loop, game in front 1"), "hang: said, with our step");
        check(has(t, "the script thread is at: ") && !has(t, "the script thread is at: (not read)"), "hang: the script thread's stack was read");
        check(has(t, "hang: over: our pass ran again after "), "hang: said when a pass runs again");
    }

    std::string cmd = "rm -rf '" + dir + "'";
    if (std::system(cmd.c_str()) != 0) std::printf("note: could not remove %s\n", dir.c_str());
    std::printf(g_failed ? "FAILED\n" : "crashwatch linux unit OK\n");
    return g_failed ? 1 : 0;
}
