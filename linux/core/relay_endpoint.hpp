// SPDX-License-Identifier: GPL-3.0-or-later
// The game's end of the relay: two non-blocking pipe ends to vimp-linux-helper --relay. Script thread only.
#pragma once

#include "relay_protocol.hpp"

#include <unistd.h>

#include <cerrno>
#include <deque>
#include <vector>

namespace vimp_linux {

class RelayEndpoint {
public:
    // `to_helper` is the helper's stdin, `from_helper` its stdout; both already non-blocking. Not owned.
    RelayEndpoint(int to_helper, int from_helper) : to_(to_helper), from_(from_helper) {}

    // One datagram out. false: it was not sent (no room in the pipe, or a size the relay does not carry). A
    // datagram lost here is a datagram lost on the network: the protocol already copes (REL/ACK, newer pose).
    bool send(const uint8_t* data, size_t size) {
        std::string frame;
        if (!encodeRelayFrame(data, size, &frame)) return false;
        const ssize_t n = ::write(to_, frame.data(), frame.size());  // a pipe writes up to PIPE_BUF whole or not at all
        return n == static_cast<ssize_t>(frame.size());
    }

    // The next datagram into `buf` (`cap` bytes). > 0: its size. 0: none now. -1: the helper has gone, or the stream
    // is broken. A datagram longer than `cap` is cut, as recv does.
    int recv(uint8_t* buf, size_t cap) {
        if (ready_.empty()) fill();
        if (ready_.empty()) return ended_ ? -1 : 0;
        const std::vector<uint8_t>& d = ready_.front();
        const size_t n = d.size() < cap ? d.size() : cap;
        for (size_t i = 0; i < n; ++i) buf[i] = d[i];
        ready_.pop_front();
        return static_cast<int>(n);
    }

private:
    void fill() {
        char tmp[4096];
        std::vector<std::vector<uint8_t>> got;
        for (;;) {
            const ssize_t n = ::read(from_, tmp, sizeof tmp);
            if (n > 0) {
                reader_.feed(tmp, static_cast<size_t>(n), &got);
                if (reader_.broken()) {
                    ended_ = true;
                    break;
                }
                continue;
            }
            if (n == 0) ended_ = true;
            else if (errno == EINTR) continue;
            break;
        }
        for (auto& d : got) ready_.push_back(std::move(d));
    }

    int to_, from_;
    RelayReader reader_;
    std::deque<std::vector<uint8_t>> ready_;
    bool ended_ = false;
};

}  // namespace vimp_linux
