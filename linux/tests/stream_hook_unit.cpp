// SPDX-License-Identifier: GPL-3.0-or-later
// The streamed-files hook (client/third_party/vise_vfs/stream_hook.cpp) as PengVIn builds it, against a fake title:
// a mapped image with the real RegisterStreamingFile prologue at its real RVA, and a fake PengVIn detour call. It
// checks what the hook decides before it writes anything (the image's fingerprint, the prologue), where the detour
// goes, and that a call the hook has nothing to do with reaches the original function unchanged, through the
// Win64 calling convention the game uses.
#include <sys/mman.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>

#include "pengvin_platform.hpp"
#include "stream_hook.hpp"
#include "stream_index.hpp"

namespace {

constexpr uint32_t kImageSize = 0x0B06D000u;
constexpr uint32_t kTimestamp = 0x6AF783D4u;
constexpr uintptr_t kRvaRegister = 0x0258E220u;
constexpr uint8_t kPrologue[16] = {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x48};

int g_failed = 0;
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok   " : "FAIL ", what);
    if (!ok) ++g_failed;
}

int g_originalCalls = 0;
uint32_t g_originalHandle = 0;
uint32_t* VISE_ABI fakeOriginal(uint32_t* out, uint32_t handle) {
    ++g_originalCalls;
    g_originalHandle = handle;
    if (out) *out = 0x1234u;
    return out;
}

uintptr_t g_target = 0;
uintptr_t g_detour = 0;
size_t g_expectedLen = 0;
bool g_expectedMatched = false;
int g_installCalls = 0;
bool g_accept = true;

bool fakeInstall(uintptr_t, uintptr_t target, const uint8_t* expected, size_t len, uintptr_t detour, uintptr_t* out) {
    ++g_installCalls;
    g_target = target;
    g_detour = detour;
    g_expectedLen = len;
    g_expectedMatched = expected && std::memcmp(expected, reinterpret_cast<const void*>(target), len) == 0;
    if (!g_accept) return false;
    *out = reinterpret_cast<uintptr_t>(&fakeOriginal);
    return true;
}

}  // namespace

int main() {
    using R = vise_vfs::StreamHookInstallResult;
    void* mem = mmap(nullptr, kImageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (mem == MAP_FAILED) {
        std::printf("FAIL could not map a fake title image\n");
        return 1;
    }
    const uintptr_t base = reinterpret_cast<uintptr_t>(mem);
    std::memcpy(reinterpret_cast<void*>(base + kRvaRegister), kPrologue, sizeof kPrologue);

    char tmpl[] = "/tmp/stream-hook-XXXXXX";
    const std::filesystem::path dir = mkdtemp(tmpl);
    vise_vfs::StreamIndex index;
    index.scan(dir);

    auto& host = vise_vfs::pengvin::host();
    host.base = base;
    host.image_size = kImageSize;
    host.timestamp = kTimestamp;
    host.install_detour = fakeInstall;

    vise_vfs::StreamHook hook;
    std::string detail;

    host.timestamp = kTimestamp + 1;
    check(hook.install(&index, nullptr, nullptr, &detail) == R::GameImageNotFound && g_installCalls == 0,
          "another game build is refused before anything is written");
    host.timestamp = kTimestamp;

    reinterpret_cast<uint8_t*>(base + kRvaRegister)[3] ^= 0xFF;
    check(hook.install(&index, nullptr, nullptr, &detail) == R::PrologueMismatch && g_installCalls == 0,
          "a changed prologue is refused before anything is written");
    reinterpret_cast<uint8_t*>(base + kRvaRegister)[3] ^= 0xFF;

    g_accept = false;
    check(hook.install(&index, nullptr, nullptr, &detail) == R::PatchBusy && !hook.installed(), "PengVIn refusing the detour leaves the hook off");
    g_accept = true;

    check(hook.install(&index, nullptr, nullptr, &detail) == R::Installed && hook.installed(), "the real prologue installs");
    check(g_target == base + kRvaRegister, "the detour is placed at RegisterStreamingFile's RVA");
    check(g_expectedLen == sizeof kPrologue && g_expectedMatched, "PengVIn is given the whole 16-byte prologue to check");
    check(hook.install(&index, nullptr, nullptr, &detail) == R::AlreadyInstalled, "a second install does nothing");

    using Detour = uint32_t* VISE_ABI (*)(uint32_t*, uint32_t);
    const auto detour = reinterpret_cast<Detour>(g_detour);
    uint32_t out = 0;
    uint32_t* ret = detour(&out, 0x00010002u);
    check(g_originalCalls == 1 && g_originalHandle == 0x00010002u && out == 0x1234u && ret == &out,
          "a call with nothing to swap reaches the original with its own handle and result");

    check(hook.uninstall() && !hook.installed(), "uninstall turns the hook off");
    ret = detour(&out, 7u);
    check(g_originalCalls == 2 && g_originalHandle == 7u, "after uninstall the detour still passes calls through");

    void* guard = mmap(nullptr, 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    std::memset(guard, 0x5A, 8192);
    uint8_t got[6000] = {};
    check(vise_vfs::pengvin::read_self(reinterpret_cast<uintptr_t>(guard), got, 6000) && got[0] == 0x5A && got[5999] == 0x5A,
          "a read across more than one chunk of mapped memory works");
    mprotect(static_cast<uint8_t*>(guard) + 4096, 4096, PROT_NONE);
    check(!vise_vfs::pengvin::read_self(reinterpret_cast<uintptr_t>(guard), got, 6000), "a read that runs into a protected page fails and does not crash");
    check(vise_vfs::pengvin::read_self(reinterpret_cast<uintptr_t>(guard), got, 100), "and the next read is not left with the bytes of the failed one");
    check(!vise_vfs::pengvin::read_self(0x10, got, 8), "a null-ish address fails and does not crash");
    munmap(guard, 8192);

    munmap(mem, kImageSize);
    std::filesystem::remove_all(dir);
    std::printf(g_failed ? "stream hook unit FAILED\n" : "stream hook unit OK\n");
    return g_failed ? 1 : 0;
}
