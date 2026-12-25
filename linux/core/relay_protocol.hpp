// SPDX-License-Identifier: GPL-3.0-or-later
// The relay: how the game's own network code reaches the server on PengVIn.
//
// The game has no network (PengVIn), so client/vimp.cpp's UDP datagrams go through vimp-linux-helper --relay, which
// holds the one socket. On the pipes between them every datagram is a frame: its length as two bytes (little endian),
// then the datagram, exactly as it goes on the wire. The helper adds nothing and reads nothing: the protocol stays in
// the client code, as on Windows.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace vimp_linux {

// The largest datagram the client reads (client/vimp.cpp receiveAll: 1500).
constexpr size_t kRelayMaxDatagram = 1500;

// Appends the frame for one datagram to `out`. false (nothing appended): empty, or over kRelayMaxDatagram.
inline bool encodeRelayFrame(const uint8_t* data, size_t size, std::string* out) {
    if (size == 0 || size > kRelayMaxDatagram) return false;
    out->push_back(static_cast<char>(size & 0xFF));
    out->push_back(static_cast<char>((size >> 8) & 0xFF));
    out->append(reinterpret_cast<const char*>(data), size);
    return true;
}

// Cuts a byte stream into frames. A length of 0 or over the maximum cannot be what this program wrote: the stream is
// broken (a pipe cannot be resynchronised), and `broken()` says so.
class RelayReader {
public:
    void feed(const char* data, size_t size, std::vector<std::vector<uint8_t>>* frames) {
        if (broken_) return;
        buf_.append(data, size);
        size_t at = 0;
        while (buf_.size() - at >= 2) {
            const size_t n = static_cast<uint8_t>(buf_[at]) | (static_cast<size_t>(static_cast<uint8_t>(buf_[at + 1])) << 8);
            if (n == 0 || n > kRelayMaxDatagram) {
                broken_ = true;
                break;
            }
            if (buf_.size() - at - 2 < n) break;
            frames->emplace_back(buf_.begin() + static_cast<long>(at) + 2, buf_.begin() + static_cast<long>(at) + 2 + static_cast<long>(n));
            at += 2 + n;
        }
        buf_.erase(0, at);
    }
    bool broken() const { return broken_; }

private:
    std::string buf_;
    bool broken_ = false;
};

}  // namespace vimp_linux
