// SPDX-License-Identifier: GPL-3.0-or-later
// Just enough of Winsock for client/voice_test.cpp to build on Linux.
#pragma once
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <chrono>
#include <cstdint>
#include <thread>

using SOCKET = int;
constexpr SOCKET INVALID_SOCKET = -1;
constexpr int SOCKET_ERROR = -1;
using u_long = unsigned long;
constexpr int FIONBIO = 1;
struct WSADATA { int unused; };
#define MAKEWORD(a, b) 0
inline int WSAStartup(int, WSADATA *) { return 0; }
inline int closesocket(SOCKET s) { return close(s); }
inline int ioctlsocket(SOCKET s, int, u_long *on) {
    const int fl = fcntl(s, F_GETFL, 0);
    return fcntl(s, F_SETFL, *on ? (fl | O_NONBLOCK) : (fl & ~O_NONBLOCK));
}
inline void Sleep(unsigned ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
inline uint64_t GetTickCount64() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}
