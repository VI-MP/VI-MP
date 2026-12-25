// SPDX-License-Identifier: GPL-3.0-or-later
#include <windows.h>
#include <main.h>

#include "helper_link.hpp"

#include <fcntl.h>
#include <signal.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>

namespace {
void nonblocking(int fd) { fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK); }
void closeFd(int &fd) {
    if (fd >= 0) close(fd);
    fd = -1;
}
}  // namespace

HelperLink::~HelperLink() { stop(); }

bool HelperLink::start(const pengvin_programs_api_t &programs, const std::string &helper_path,
                       const std::string &ini_path, std::string *error) {
    if (!programs.run) {
        *error = "this PengVIn has no programs API (ABI 1.4)";
        return false;
    }
    int to_helper[2];
    if (pipe2(to_helper, O_CLOEXEC) != 0) {
        *error = std::string("pipe: ") + std::strerror(errno);
        return false;
    }
    const char *argv[2] = {helper_path.c_str(), ini_path.c_str()};
    pengvin_program_run_t run{};
    run.size = sizeof run;
    run.argc = 2;
    run.argv = argv;
    run.input = to_helper[0];  // the helper's stdin; lent for the call
    run.extra = 0;
    run.flags = PENGVIN_PROGRAM_NETWORK;
    pengvin_program_started_t started{};
    started.size = sizeof started;
    const int rc = programs.run(programs.ctx, &run, &started);
    close(to_helper[0]);
    if (rc != 0) {
        close(to_helper[1]);
        *error = std::string("could not start ") + helper_path + ": " + std::strerror(rc) +
                 (rc == EACCES ? " (mod.toml must say network = true)" : "");
        return false;
    }
    in_ = to_helper[1];
    out_ = started.output;
    err_ = started.errors;
    pid_ = started.pid;
    nonblocking(in_);
    nonblocking(out_);
    nonblocking(err_);
    signal(SIGPIPE, SIG_IGN);
    return true;
}

void HelperLink::sendLocal(const vimp_linux::LocalSample &sample) {
    if (in_ < 0) return;
    const std::string line = vimp_linux::encodeLocal(sample);
    if (write(in_, line.data(), line.size()) < 0 && errno != EAGAIN && errno != EINTR) closeFd(in_);
}

bool HelperLink::poll(std::vector<vimp_linux::GhostWant> *wants, bool *got) {
    *got = false;
    if (out_ < 0) return false;
    char buf[4096];
    bool alive = true;
    for (;;) {
        const ssize_t n = read(out_, buf, sizeof buf);
        if (n > 0) {
            frames_.feed(buf, static_cast<size_t>(n));
            continue;
        }
        if (n == 0 || (errno != EAGAIN && errno != EINTR)) alive = false;
        if (n < 0 && errno == EINTR) continue;
        break;
    }
    *got = frames_.take(wants);
    if (err_ >= 0) {
        for (ssize_t n; (n = read(err_, buf, sizeof buf)) > 0;) {
            for (ssize_t i = 0; i < n; ++i) {
                if (buf[i] == '\n') {
                    logLine(("vimp " + err_line_).c_str());
                    err_line_.clear();
                } else if (err_line_.size() < 400) {
                    err_line_.push_back(buf[i]);
                }
            }
        }
    }
    if (!alive) logLine("vimp: the helper has ended");
    return alive;
}

void HelperLink::stop() {
    closeFd(in_);  // the helper reads the end, says goodbye to the server and exits
    closeFd(out_);
    closeFd(err_);
}
