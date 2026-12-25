// Connected POSIX UDP socket used by the Linux protocol core.
#pragma once

#include <cerrno>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

namespace vimp_linux {

class UdpSocket {
public:
    UdpSocket() = default;
    ~UdpSocket() { close(); }
    UdpSocket(const UdpSocket&) = delete;
    UdpSocket& operator=(const UdpSocket&) = delete;

    bool open(const std::string& host, uint16_t port, std::string& error) {
        close();
        addrinfo hints{};
        hints.ai_family = AF_UNSPEC;
        hints.ai_socktype = SOCK_DGRAM;
        hints.ai_protocol = IPPROTO_UDP;
        const std::string service = std::to_string(port);
        addrinfo* result = nullptr;
        const int rc = ::getaddrinfo(host.c_str(), service.c_str(), &hints, &result);
        if (rc != 0) {
            error = "resolve " + host + ": " + ::gai_strerror(rc);
            return false;
        }
        int last_errno = 0;
        for (addrinfo* ai = result; ai != nullptr; ai = ai->ai_next) {
            const int fd = ::socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
            if (fd < 0) {
                last_errno = errno;
                continue;
            }
            (void)::fcntl(fd, F_SETFD, FD_CLOEXEC);
            if (::connect(fd, ai->ai_addr, ai->ai_addrlen) != 0) {
                last_errno = errno;
                ::close(fd);
                continue;
            }
            fd_ = fd;
            break;
        }
        ::freeaddrinfo(result);
        if (fd_ < 0) {
            error = "connect udp " + host + ":" + service + ": " + (last_errno ? std::strerror(last_errno) : "no address");
            return false;
        }
        return true;
    }

    void close() {
        if (fd_ >= 0) {
            ::close(fd_);
            fd_ = -1;
        }
    }

    bool isOpen() const { return fd_ >= 0; }
    int fd() const { return fd_; }

    bool send(const uint8_t* data, size_t size, std::string& error) const {
        ssize_t n = 0;
        do {
            n = ::send(fd_, data, size, 0);
        } while (n < 0 && errno == EINTR);
        if (n < 0) {
            error = std::string("send: ") + std::strerror(errno);
            return false;
        }
        if (static_cast<size_t>(n) != size) {
            error = "send: short UDP datagram";
            return false;
        }
        return true;
    }

    // > 0: datagram bytes. 0: timeout. -1: error.
    ssize_t recvDatagram(uint8_t* buf, size_t cap, int timeout_ms, std::string& error) const {
        pollfd pfd{};
        pfd.fd = fd_;
        pfd.events = POLLIN;
        int rc = 0;
        do {
            rc = ::poll(&pfd, 1, timeout_ms);
        } while (rc < 0 && errno == EINTR);
        if (rc == 0) return 0;
        if (rc < 0) {
            error = std::string("poll: ") + std::strerror(errno);
            return -1;
        }
        return recvNow(buf, cap, error);
    }

    // Drains one datagram without waiting. Returns > 0: bytes, 0: none left, -1: error.
    ssize_t recvNow(uint8_t* buf, size_t cap, std::string& error) const {
        ssize_t n = 0;
        do {
            n = ::recv(fd_, buf, cap, MSG_DONTWAIT);
        } while (n < 0 && errno == EINTR);
        if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) return 0;
            error = std::string("recv: ") + std::strerror(errno);
            return -1;
        }
        return n;
    }

private:
    int fd_ = -1;
};

}  // namespace vimp_linux
