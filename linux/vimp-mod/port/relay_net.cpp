// SPDX-License-Identifier: GPL-3.0-or-later
// client/net_seam.h on PengVIn: the game has no network, so vimp.cpp's datagrams go to vimp-linux-helper --relay over
// pipes (core/relay_protocol.hpp), and the helper holds the socket. Script thread only, as vimp.cpp's network is.
#include <windows.h>
#include <main.h>

#include "net_seam.h"
#include "http_get.hpp"
#include "relay_endpoint.hpp"
#include "relay_net.hpp"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <fstream>
#include <memory>
#include <vector>

namespace {
pengvin_programs_api_t g_programs{};
bool g_have_programs = false;
std::string g_helper, g_data_dir;
int g_in = -1, g_out = -1, g_err = -1;
bool g_ended = false;
std::unique_ptr<vimp_linux::RelayEndpoint> g_relay;
std::string g_err_line;

void nonblocking(int fd) { fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK); }
void closeFd(int &fd) {
    if (fd >= 0) close(fd);
    fd = -1;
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

void relayNetConfigure(const pengvin_programs_api_t &programs, const std::string &helper_path,
                       const std::string &data_dir) {
    g_programs = programs;
    g_have_programs = true;
    g_helper = helper_path;
    g_data_dir = data_dir;
}

bool netOpen(const std::string &server) {
    if (!g_have_programs || !g_programs.run) {
        logLine("vimp: no PengVIn programs API (ABI 1.4): the network cannot be reached");
        return false;
    }
    const std::string ini = g_data_dir + "/vimp-relay.ini";
    {
        std::ofstream f(ini);
        f << "server = " << server << "\n";
        if (!f) {
            logLine(("vimp: cannot write " + ini).c_str());
            return false;
        }
    }
    int to_helper[2];
    if (pipe2(to_helper, O_CLOEXEC) != 0) {
        logLine("vimp: pipe failed");
        return false;
    }
    const char *argv[3] = {g_helper.c_str(), "--relay", ini.c_str()};
    pengvin_program_run_t run{};
    run.size = sizeof run;
    run.argc = 3;
    run.argv = argv;
    run.input = to_helper[0];  // the helper's stdin; lent for the call
    run.extra = 0;
    run.flags = PENGVIN_PROGRAM_NETWORK;
    pengvin_program_started_t started{};
    started.size = sizeof started;
    const int rc = g_programs.run(g_programs.ctx, &run, &started);
    close(to_helper[0]);
    if (rc != 0) {
        close(to_helper[1]);
        logLine((std::string("vimp: could not start ") + g_helper + ": " + std::strerror(rc) +
                 (rc == EACCES ? " (mod.toml must say network = true)" : "")).c_str());
        return false;
    }
    g_in = to_helper[1];
    g_out = started.output;
    g_err = started.errors;
    nonblocking(g_in);
    nonblocking(g_out);
    nonblocking(g_err);
    signal(SIGPIPE, SIG_IGN);
    g_ended = false;
    g_relay = std::make_unique<vimp_linux::RelayEndpoint>(g_in, g_out);
    logLine(("vimp: relay started for " + server).c_str());
    return true;
}

bool netIsOpen() { return g_relay && !g_ended; }

void netSend(const void *data, size_t size) {
    if (g_relay) g_relay->send(static_cast<const uint8_t *>(data), size);
}

int netRecv(void *buf, size_t cap) {
    drainErrors();
    if (!g_relay || g_ended) return 0;
    const int n = g_relay->recv(static_cast<uint8_t *>(buf), cap);
    if (n < 0) {
        g_ended = true;
        logLine("vimp: the relay has ended");
        return 0;
    }
    return n;
}

void netClose() {
    g_relay.reset();
    closeFd(g_in);  // the helper sees the end, and exits
    closeFd(g_out);
    drainErrors();
    closeFd(g_err);
}

namespace {
// Starts the helper with `args` (after its path) and `input` on its stdin, and reads what it prints until it ends or
// `limitMs` passes. false: it could not be started.
bool runProgram(const std::string &program, const std::vector<std::string> &args, const std::string &input, int limitMs,
                std::string *out, bool withErrors = false) {
    if (!g_have_programs || !g_programs.run) return false;
    int in[2];
    if (pipe2(in, O_CLOEXEC) != 0) return false;
    std::vector<const char *> argv{program.c_str()};
    for (const std::string &a : args) argv.push_back(a.c_str());
    pengvin_program_run_t run{};
    run.size = sizeof run;
    run.argc = static_cast<uint32_t>(argv.size());
    run.argv = argv.data();
    run.input = in[0];
    run.flags = PENGVIN_PROGRAM_NETWORK;
    pengvin_program_started_t started{};
    started.size = sizeof started;
    const int rc = g_programs.run(g_programs.ctx, &run, &started);
    close(in[0]);
    if (rc != 0) {
        close(in[1]);
        logLine((std::string("vimp: could not start the helper: ") + std::strerror(rc)).c_str());
        return false;
    }
    signal(SIGPIPE, SIG_IGN);
    if (!input.empty()) (void)!write(in[1], input.data(), input.size());
    close(in[1]);
    pollfd p[2] = {{started.output, POLLIN, 0}, {started.errors, POLLIN, 0}};
    for (int waited = 0; waited < limitMs && (p[0].fd >= 0 || p[1].fd >= 0);) {
        const int r = poll(p, 2, 200);
        if (r < 0 && errno == EINTR) continue;
        if (r == 0) {
            waited += 200;
            continue;
        }
        for (pollfd &f : p) {
            if (f.fd < 0 || !(f.revents & (POLLIN | POLLHUP | POLLERR))) continue;
            char buf[4096];
            const ssize_t n = read(f.fd, buf, sizeof buf);
            if (n <= 0)
                f.fd = -1;
            else if (&f == &p[0] || withErrors)
                out->append(buf, static_cast<size_t>(n));
        }
    }
    close(started.output);
    if (started.errors >= 0) close(started.errors);
    return true;
}
bool runHelper(const std::vector<std::string> &args, const std::string &input, int limitMs, std::string *out) {
    return runProgram(g_helper, args, input, limitMs, out);
}
}  // namespace

bool netRunProgram(const std::string &program, const std::vector<std::string> &args, std::string *out) {
    return runProgram(program, args, "", 25000, out, true);
}

bool netStartDetached(const std::string &program, const std::vector<std::string> &args, const std::string &logPath) {
    if (!g_have_programs || !g_programs.run) return false;
    std::vector<const char *> argv{"sh", "-c", "exec setsid -f \"$@\" >\"$0\" 2>&1 </dev/null", logPath.c_str(), program.c_str()};
    for (const std::string &a : args) argv.push_back(a.c_str());
    pengvin_program_run_t run{};
    run.size = sizeof run;
    run.argc = static_cast<uint32_t>(argv.size());
    run.argv = argv.data();
    run.input = -1;
    run.flags = PENGVIN_PROGRAM_NETWORK;
    pengvin_program_started_t started{};
    started.size = sizeof started;
    const int rc = g_programs.run(g_programs.ctx, &run, &started);
    if (rc != 0) {
        logLine((std::string("vimp: could not start ") + program + ": " + std::strerror(rc)).c_str());
        return false;
    }
    if (started.output >= 0) close(started.output);
    if (started.errors >= 0) close(started.errors);
    return true;
}

bool netHttpGet(const std::string &host, const std::string &port, const std::string &path, std::string *body) {
    std::string out;
    return runHelper({"--http", host, port, path}, "", 6000, &out) && vimp_linux::decodeHttpReply(out, body);
}

std::string netResolveEndpoint(const std::string &host, const std::string &port) {
    std::string out;
    if (!runHelper({"--resolve", host, port}, "", 4000, &out)) return {};
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
    return out;
}

std::string netStreamFetch(const std::string &host, const std::string &port, const std::string &server,
                           const std::string &password) {
    std::string out;
    if (!runHelper({"--stream-fetch", host, port, server, g_data_dir + "/stream"}, password + "\n", 10 * 60 * 1000, &out))
        return "error\tcannot start the helper";
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
    return out.empty() ? "error\tthe helper said nothing" : out;
}
