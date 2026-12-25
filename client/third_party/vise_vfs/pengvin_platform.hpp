// SPDX-License-Identifier: MIT
// What stream_hook.cpp takes from the host on PengVIn (VIMP_PENGVIN), where the Win64 title runs inside a Linux
// process: the game image's place and fingerprint, PengVIn's runtime detour, a read that fails instead of faulting,
// and the small lock the Windows build gets from SRWLOCK. Added by VI:MP; the rest of vise_vfs is VISE's.
#pragma once

#include <fcntl.h>
#include <unistd.h>

#include <cstddef>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <shared_mutex>

#define VISE_ABI __attribute__((ms_abi))

namespace vise_vfs {

using DWORD = uint32_t;

struct SRWLOCK {
    std::shared_mutex m;
};
#define SRWLOCK_INIT {}
inline void AcquireSRWLockShared(SRWLOCK* l) noexcept { l->m.lock_shared(); }
inline void ReleaseSRWLockShared(SRWLOCK* l) noexcept { l->m.unlock_shared(); }
inline void AcquireSRWLockExclusive(SRWLOCK* l) noexcept { l->m.lock(); }
inline void ReleaseSRWLockExclusive(SRWLOCK* l) noexcept { l->m.unlock(); }

namespace pengvin {

struct Host {
    uintptr_t base = 0;
    uint32_t image_size = 0;
    uint32_t timestamp = 0;
    uintptr_t ctx = 0;
    bool (*install_detour)(uintptr_t ctx, uintptr_t target, const uint8_t* expected, size_t expected_len,
                           uintptr_t detour, uintptr_t* out_trampoline) = nullptr;
    bool (*remove_detour)(uintptr_t ctx, uintptr_t target) = nullptr;
    uintptr_t (*alloc_near_stub)(const uint8_t* code, size_t len) = nullptr;
    uintptr_t ext_ctx = 0;
    uint64_t (*register_script_observer)(uintptr_t ctx, bool (*cb)(uintptr_t, uintptr_t, uint32_t), uintptr_t user) = nullptr;
    std::atomic<uint64_t> calls{0};
    std::atomic<uint64_t> packfile_calls{0};
};

inline Host& host() {
    static Host h;
    return h;
}

// A write into a pipe copies from the address with the kernel's own fault handling: a bad address is EFAULT, not a
// crash, and pages process_vm_readv refuses (PengVIn keeps the title's heap in dmabuf mappings) are read.
inline bool read_self(uintptr_t addr, void* dst, size_t len) noexcept {
    static std::mutex lock;
    static int fds[2] = {-1, -1};
    std::lock_guard<std::mutex> guard(lock);
    if (fds[0] < 0 && pipe2(fds, O_NONBLOCK | O_CLOEXEC) != 0) return false;
    auto* out = static_cast<uint8_t*>(dst);
    while (len > 0) {
        const size_t chunk = len < 4096 ? len : 4096;
        if (write(fds[1], reinterpret_cast<const void*>(addr), chunk) != static_cast<ssize_t>(chunk)) {
            uint8_t drop[4096];
            while (read(fds[0], drop, sizeof drop) > 0) {
            }
            return false;
        }
        if (read(fds[0], out, chunk) != static_cast<ssize_t>(chunk)) return false;
        addr += chunk;
        out += chunk;
        len -= chunk;
    }
    return true;
}

}  // namespace pengvin
}  // namespace vise_vfs
