// SPDX-License-Identifier: GPL-3.0-or-later
// vimp-linux-cs: the process a server's C# runs in on Linux, started by bwrap (cs_box.hpp). It talks to the game over
// stdin and stdout, and serves one call at a time, as client/cs_host.cpp does on Windows.
//   vimp-linux-cs <libhostfxr.so> <.NET folder> <C# API folder> <a file that must not be visible>
//   vimp-linux-cs --probe <a file that must not be visible>     says what the box lets through (cs_box_test.cpp)
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/sched.h>
#include <linux/seccomp.h>
#include <stddef.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "../nui/nui_core.hpp"
#include "cs_box.hpp"

namespace {

struct Buf {
    const uint8_t *p;
    int32_t n;
};
using InitFn = int (*)(void *host, void *put);
using DispatchFn = int (*)(const Buf *fields, int32_t count, void *out);

int g_out = -1;
vimp_nui::FrameReader g_reader;
DispatchFn g_dispatch = nullptr;
std::string g_hostErrors;

// Without the game there is nothing to do here.
[[noreturn]] void lost() { _exit(3); }

void send(uint8_t kind, const std::vector<std::string> &fields) {
    const std::string frame = vimp_nui::encode(kind, {fields.begin(), fields.end()});
    for (size_t at = 0; at < frame.size();) {
        const ssize_t n = write(g_out, frame.data() + at, frame.size() - at);
        if (n > 0) at += static_cast<size_t>(n);
        else if (errno != EINTR) lost();
    }
}

vimp_nui::Frame next() {
    vimp_nui::Frame f;
    char buf[65536];
    while (!g_reader.take(&f)) {
        if (g_reader.bad()) lost();
        const ssize_t n = read(0, buf, sizeof buf);
        if (n > 0) g_reader.feed(buf, static_cast<size_t>(n));
        else if (n == 0 || errno != EINTR) lost();
    }
    return f;
}

void put(void *out, const uint8_t *p, int32_t n) {
    static_cast<std::string *>(out)->assign(reinterpret_cast<const char *>(p), n > 0 ? static_cast<size_t>(n) : 0);
}

void serve(const vimp_nui::Frame &m) {
    std::vector<Buf> b;
    for (const auto &s : m.fields) b.push_back({reinterpret_cast<const uint8_t *>(s.data()), static_cast<int32_t>(s.size())});
    std::string out;
    const int rc = g_dispatch(b.data(), static_cast<int32_t>(b.size()), &out);
    send(rc == 0 ? cs_box::kReply : cs_box::kFail, {std::move(out)});
}

int hostCall(const Buf *f, int32_t n, Buf *result) {
    static std::string answer;  // one thread calls the game (Host/Game.cs)
    std::vector<std::string> fields;
    for (int32_t i = 0; i < n; ++i) fields.emplace_back(reinterpret_cast<const char *>(f[i].p), static_cast<size_t>(f[i].n));
    send(cs_box::kCall, fields);
    vimp_nui::Frame m = next();
    while (m.kind == cs_box::kCall) {
        serve(m);
        m = next();
    }
    answer = m.fields.empty() ? std::string() : m.fields[0];
    result->p = reinterpret_cast<const uint8_t *>(answer.data());
    result->n = static_cast<int32_t>(answer.size());
    return m.kind == cs_box::kReply ? 0 : 1;
}

// The box checked from inside: the file is out of sight and the only network is loopback. "" when it holds.
std::string leak(const char *mustNotSee) {
    if (access(mustNotSee, F_OK) == 0) return std::string("the box does not hold: it can see ") + mustNotSee;
    std::ifstream dev("/proc/net/dev");
    if (!dev) return "the box cannot be checked: no /proc/net/dev";
    std::string line;
    for (int i = 0; std::getline(dev, line); ++i) {
        const size_t from = line.find_first_not_of(' '), to = line.find(':');
        if (i < 2 || to == std::string::npos) continue;
        const std::string name = line.substr(from, to - from);
        if (name != "lo") return "the box does not hold: it has the network interface " + name;
    }
    return {};
}

// One process, 2 GB (as the Windows job), no new programs, sockets, namespaces, tracing or kernel extension points, for
// every thread.
bool filterSyscalls() {
    const rlimit memory{2ull << 30, 2ull << 30};  // private writable memory; without capabilities it cannot be raised
    if (setrlimit(RLIMIT_DATA, &memory) != 0) return false;
    const int denied[] = {__NR_execve, __NR_execveat, __NR_socket, __NR_connect, __NR_ptrace, __NR_process_vm_readv,
                          __NR_process_vm_writev, __NR_mount, __NR_umount2, __NR_pivot_root, __NR_chroot, __NR_unshare,
                          __NR_setns, __NR_keyctl, __NR_add_key, __NR_request_key, __NR_bpf, __NR_perf_event_open,
                          __NR_userfaultfd, __NR_io_uring_setup, __NR_fork, __NR_vfork};
    const size_t count = sizeof denied / sizeof denied[0];
    std::vector<sock_filter> f = {
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, arch)),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AUDIT_ARCH_X86_64, 1, 0),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, nr)),
        BPF_JUMP(BPF_JMP | BPF_JGE | BPF_K, 0x40000000u, 0, 1),  // the x32 numbers would slip past the list
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
        // Threads only. clone3's flags cannot be read here: "not there" makes glibc use clone.
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_clone3, 0, 1),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | ENOSYS),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_clone, 0, 4),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, args)),
        BPF_JUMP(BPF_JMP | BPF_JSET | BPF_K, CLONE_THREAD, 0, 1),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM),
    };
    for (size_t i = 0; i < count; ++i)
        f.push_back(BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, static_cast<unsigned>(denied[i]), static_cast<unsigned char>(count - i), 0));
    f.push_back(BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW));
    f.push_back(BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM));
    const sock_fprog program{static_cast<unsigned short>(f.size()), f.data()};
    return prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) == 0 &&
           syscall(__NR_seccomp, SECCOMP_SET_MODE_FILTER, SECCOMP_FILTER_FLAG_TSYNC, &program) == 0;
}

int probe(const char *mustNotSee) {
    const std::string walls = leak(mustNotSee);
    std::puts(walls.empty() ? "blocked: the player's files and the network" : ("OPEN: " + walls).c_str());
    std::puts(access("/run/user", F_OK) == 0 ? "OPEN: the display and session sockets" : "blocked: the display and session sockets");
    std::puts(access("/tmp/.X11-unix", F_OK) == 0 ? "OPEN: the X server" : "blocked: the X server");
    std::puts(std::ofstream("/usr/vimp-box").good() ? "OPEN: writing to /usr" : "blocked: writing to /usr");
    std::puts(std::ofstream("/vimp-box").good() ? "OPEN: writing files" : "blocked: writing files");
    if (!filterSyscalls()) {
        std::puts("OPEN: no syscall filter");
        return 1;
    }
    std::puts(socket(AF_UNIX, SOCK_STREAM, 0) >= 0 ? "OPEN: sockets" : "blocked: sockets");
    const pid_t child = fork();
    if (child == 0) _exit(0);
    std::puts(child < 0 ? "blocked: a second process" : "OPEN: a second process");
    std::fflush(stdout);
    char *const argv[] = {const_cast<char *>("/usr/bin/true"), nullptr};
    execv(argv[0], argv);
    std::puts(errno == EPERM ? "blocked: starting a program" : "OPEN: starting a program");
    return 0;
}

void hostError(const char *message) {
    if (g_hostErrors.size() < 4000) g_hostErrors += std::string(message) + " ";
}

// Starts .NET with the C# API of `dir`. Returns what went wrong.
std::string boot(const std::string &fxr, const std::string &root, const std::string &dir) {
    struct Parameters {
        size_t size;
        const char *host_path;
        const char *dotnet_root;
    };
    using LoadFn = int (*)(const char *, const char *, const char *, const char *, void *, void **);
    void *lib = dlopen(fxr.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!lib) return "cannot load " + fxr;
    auto init = reinterpret_cast<int32_t (*)(const char *, const Parameters *, void **)>(dlsym(lib, "hostfxr_initialize_for_runtime_config"));
    auto getDelegate = reinterpret_cast<int32_t (*)(void *, int32_t, void **)>(dlsym(lib, "hostfxr_get_runtime_delegate"));
    auto close = reinterpret_cast<int32_t (*)(void *)>(dlsym(lib, "hostfxr_close"));
    auto setErrors = reinterpret_cast<void *(*)(void (*)(const char *))>(dlsym(lib, "hostfxr_set_error_writer"));
    if (!init || !getDelegate || !close) return fxr + " is too old: install a newer .NET runtime";
    if (setErrors) setErrors(hostError);
    const std::string config = dir + "/CitizenFX.Core.Client.runtimeconfig.json", assembly = dir + "/CitizenFX.Core.Client.dll";
    const Parameters params{sizeof(Parameters), nullptr, root.c_str()};
    void *ctx = nullptr;
    const int32_t rc = init(config.c_str(), &params, &ctx);
    if (rc < 0 || !ctx) return "the .NET runtime did not start: " + g_hostErrors;
    LoadFn load = nullptr;
    getDelegate(ctx, 5 /* load_assembly_and_get_function_pointer */, reinterpret_cast<void **>(&load));
    close(ctx);
    if (!load) return "the .NET runtime gave no way to load the API: " + g_hostErrors;
    InitFn initFn = nullptr;
    const char *type = "Vimp.Host.Game, CitizenFX.Core.Client";
    const char *unmanaged = reinterpret_cast<const char *>(-1);
    if (load(assembly.c_str(), type, "Init", unmanaged, nullptr, reinterpret_cast<void **>(&initFn)) != 0 || !initFn ||
        load(assembly.c_str(), type, "Dispatch", unmanaged, nullptr, reinterpret_cast<void **>(&g_dispatch)) != 0 || !g_dispatch)
        return "the C# API in " + assembly + " does not match this build: " + g_hostErrors;
    if (initFn(reinterpret_cast<void *>(&hostCall), reinterpret_cast<void *>(&put)) != 0) return "the C# API did not start";
    return {};
}

}  // namespace

int main(int argc, char **argv) {
    if (argc == 3 && std::strcmp(argv[1], "--probe") == 0) return probe(argv[2]);
    if (argc != 5) return 2;
    // A server's C# may write to stdout: the game's pipe moves out of its way.
    g_out = fcntl(1, F_DUPFD_CLOEXEC, 3);
    if (g_out < 0 || dup2(2, 1) < 0) return 2;
    std::string error = leak(argv[4]);
    if (error.empty()) error = boot(argv[1], argv[2], argv[3]);
    if (error.empty() && !filterSyscalls()) error = "the syscall filter could not be set";
    vimp_nui::Frame first = next();
    if (!error.empty()) {
        send(cs_box::kFail, {error});
        return 1;
    }
    serve(first);
    while (true) {
        const vimp_nui::Frame m = next();
        if (m.kind == cs_box::kCall) serve(m);
    }
}
