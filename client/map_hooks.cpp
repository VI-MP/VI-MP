// Native pause-map hooks for game build 1.0.2.1. Use the same guarded patcher as vimp_stream
// (VISE, MIT, third_party/vise_vfs/LICENSE). No script can supply a code address or patch bytes.
#include "map_hooks.h"
#ifndef _WIN32
#include "third_party/vise_vfs/pengvin_platform.hpp"
namespace pengvin = vise_vfs::pengvin;
#else
#include "third_party/vise_vfs/hook_memory.hpp"
#endif

#include <cstring>
#include <map>
#include <mutex>
#include <cstdio>

namespace map_hooks {
namespace {
#ifdef _WIN32
namespace mem = vise::core::hook_memory;
#endif
using namespace std::string_view_literals;
constexpr uintptr_t kImageSize = 0x0B06D000;

bool validImage(uintptr_t image, uint32_t build) noexcept {
    return image && build == 1794606036u && image <= UINTPTR_MAX - kImageSize;
}

const char* at(uintptr_t rva, const char* error) noexcept {
    if (!error) return nullptr;
    static thread_local char message[160];
    std::snprintf(message, sizeof message, "map hook at 0x%X: %s", unsigned(rva), error);
    return message;
}

// Only complete instructions, stopping before any branch or RIP-relative read. Source and
// byte checks in docs/ENGINE-ADDRESSES.md. This is deliberately not a general x64 relocator.
std::string_view prefix(uintptr_t rva) noexcept {
    switch (rva) {
    case 0x44CCEE0:  // Register source
    case 0x44CE460:  // Unregister source
    case 0x44CD140:  // Register type
        return "\x56\x48\x83\xEC\x30\x83\x79\x10\x00\x48\x89\xCE"sv;
    case 0x22AD500:  // Evaluate a map filter node
        return "\x41\x56\x56\x57\x53\x48\x83\xEC\x28"sv;
    case 0x591A70:  // UI colour with style modifiers and opacity applied
        return "\x56\x57\x48\x83\xEC\x38\x48\x89\xD6\x48\x89\xCF"sv;
    case 0x37580D0:  // Text lookup
        return "\x41\x57\x41\x56\x41\x55\x41\x54\x56\x57\x55\x53\x48\x83\xEC\x78"sv;
    default:
        return {};
    }
}

#ifdef _WIN32
bool matches(const uint8_t* site, std::span<const uint8_t> bytes) noexcept {
    __try {
        return std::memcmp(site, bytes.data(), bytes.size()) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The patcher rechecks the full signature under thread suspension and publishes the original
// before making the redirect live. Keep the stub mapped even on a committed flush warning.
const char* install(uintptr_t address, std::span<const uint8_t> expected, void* handler,
                    std::atomic<void*>& original, void* callee) noexcept {
    if (!handler || original.load()) return "invalid or already installed map hook";
    auto* site = reinterpret_cast<uint8_t*>(address);
    if (!matches(site, expected)) return "unexpected map instruction";

    mem::ExecutableBlock block(address);
    if (!block.data()) return "no room near map code";
    auto* stub = block.data();
    mem::write_abs_jmp64(stub, reinterpret_cast<uintptr_t>(handler));
    if (!callee) {
        auto* resume = stub + 16;
        std::memcpy(resume, expected.data(), expected.size());
        mem::write_abs_jmp64(resume + expected.size(), address + expected.size());
        callee = resume;
    }
    if (!block.make_executable()) return "map stub unavailable";

    // At a call site leave the E8 in place, even when its four-byte operand spans two words.
    uint8_t jump[5]{0xE9};
    int32_t delta = 0;
    if (!mem::rel32(address + sizeof jump, reinterpret_cast<uintptr_t>(stub), delta))
        return "map stub out of range";
    std::memcpy(jump + 1, &delta, sizeof delta);
    const size_t offset = expected.front() == 0xE8 ? 1 : 0;
    auto result = mem::patch_code(site, expected, offset, std::span(jump).subspan(offset),
                                  &original, callee);
    if (result.committed) block.retain();
    return result.error;
}
#endif
}  // namespace

#ifndef _WIN32
namespace {
struct Dispatch {
    static constexpr size_t kSites = 8;
    uint64_t table[2 * kSites + 2]{};
    uintptr_t original = 0;
    size_t used = 0;
};
std::mutex dispatchLock;
std::map<uintptr_t, Dispatch*> dispatches;

const char* viaPengvin(uintptr_t address, std::string_view bytes, void* handler, std::atomic<void*>& original) noexcept {
    auto& host = pengvin::host();
    if (!handler || original.load()) return "invalid or already installed map hook";
    if (!host.install_detour) return "this PengVIn has no runtime detour";
    uint8_t seen[32];
    if (bytes.size() > sizeof seen || !pengvin::read_self(address, seen, bytes.size()) ||
        std::memcmp(seen, bytes.data(), bytes.size()) != 0)
        return "unexpected map instruction";
    uintptr_t trampoline = 0;
    if (!host.install_detour(host.ctx, address, reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size(),
                             reinterpret_cast<uintptr_t>(handler), &trampoline) || !trampoline)
        return "PengVIn refused the map detour";
    original.store(reinterpret_cast<void*>(trampoline));
    return nullptr;
}

// Entry stub for a function hooked once and reached from several call sites. It reads the return address, finds
// the handler registered for that site in the table, and jumps to it with the caller's registers and stack as they
// were. A call from any other site goes to the original. Only rax, r10 and r11 are touched.
bool buildStub(Dispatch& d, uintptr_t& out) noexcept {
    uint8_t code[56] = {
        0x4C, 0x8B, 0x1C, 0x24,
        0x49, 0xBA, 0, 0, 0, 0, 0, 0, 0, 0,
        0x49, 0x8B, 0x02,
        0x48, 0x85, 0xC0,
        0x74, 0x12,
        0x4C, 0x39, 0xD8,
        0x74, 0x06,
        0x49, 0x83, 0xC2, 0x10,
        0xEB, 0xED,
        0x4D, 0x8B, 0x52, 0x08,
        0x41, 0xFF, 0xE2,
        0x49, 0xBA, 0, 0, 0, 0, 0, 0, 0, 0,
        0x4D, 0x8B, 0x12,
        0x41, 0xFF, 0xE2,
    };
    const uint64_t table = reinterpret_cast<uint64_t>(d.table), slot = reinterpret_cast<uint64_t>(&d.original);
    std::memcpy(code + 6, &table, 8);
    std::memcpy(code + 42, &slot, 8);
    auto& host = pengvin::host();
    if (!host.alloc_near_stub) return false;
    out = host.alloc_near_stub(code, sizeof code);
    return out != 0;
}

const char* hookOnce(uintptr_t image, uintptr_t targetRva, uintptr_t returnAddress, void* handler,
                     std::atomic<void*>& original) noexcept {
    auto& host = pengvin::host();
    if (!handler || original.load()) return "invalid or already installed map hook";
    if (!host.install_detour) return "this PengVIn has no runtime detour";
    try {
        std::lock_guard guard(dispatchLock);
        const uintptr_t asked = targetRva;
        auto known = dispatches.find(asked);
        for (int hop = 0; known == dispatches.end() && hop < 4; ++hop) {
            uint8_t jump[5];
            if (!pengvin::read_self(image + targetRva, jump, sizeof jump)) return "map function unreadable";
            if (jump[0] != 0xE9) break;
            int32_t rel;
            std::memcpy(&rel, jump + 1, sizeof rel);
            const int64_t next = static_cast<int64_t>(targetRva) + 5 + rel;
            if (next <= 0 || next >= static_cast<int64_t>(kImageSize)) return "map function unreadable";
            targetRva = static_cast<uintptr_t>(next);
        }
        auto& slot = known != dispatches.end() ? known->second : dispatches[targetRva];
        if (!slot) {
            auto* d = new Dispatch;
            uintptr_t stub = 0;
            if (!buildStub(*d, stub) ||
                !host.install_detour(host.ctx, image + targetRva, nullptr, 0, stub, &d->original) || !d->original) {
                delete d;
                dispatches.erase(targetRva);
                return "PengVIn refused the map detour";
            }
            slot = d;
            dispatches[asked] = d;
        }
        if (slot->used >= Dispatch::kSites) return "too many map sites on one function";
        original.store(reinterpret_cast<void*>(slot->original));
        const size_t n = slot->used++;
        slot->table[2 * n + 1] = reinterpret_cast<uint64_t>(handler);
        std::atomic_thread_fence(std::memory_order_release);
        slot->table[2 * n] = returnAddress;
        return nullptr;
    } catch (...) { return "map storage"; }
}
}  // namespace

const char* redirect(uintptr_t image, uint32_t build, uintptr_t callRva, uintptr_t targetRva,
                     void* handler, std::atomic<void*>& original) noexcept {
    if (!validImage(image, build)) return "unsupported game build";
    if (!callRva || callRva > kImageSize - 5 || !targetRva || targetRva >= kImageSize)
        return "invalid map call";
    uint8_t call[5]{0xE8};
    const int64_t delta = static_cast<int64_t>(targetRva) - static_cast<int64_t>(callRva + sizeof call);
    if (delta < INT32_MIN || delta > INT32_MAX) return "invalid map call";
    const int32_t d32 = static_cast<int32_t>(delta);
    std::memcpy(call + 1, &d32, sizeof d32);
    uint8_t seen[5];
    if (!pengvin::read_self(image + callRva, seen, sizeof seen) || std::memcmp(seen, call, sizeof call) != 0)
        return at(callRva, "unexpected map instruction");
    return at(targetRva, hookOnce(image, targetRva, image + callRva + sizeof call, handler, original));
}

const char* detour(uintptr_t image, uint32_t build, uintptr_t rva, std::string_view verifiedPrefix,
                   void* handler, std::atomic<void*>& original) noexcept {
    if (!validImage(image, build)) return "unsupported game build";
    const auto bytes = prefix(rva);
    if (bytes.empty() || bytes != verifiedPrefix) return "unsupported map function";
    return at(rva, viaPengvin(image + rva, bytes, handler, original));
}
#else
const char* redirect(uintptr_t image, uint32_t build, uintptr_t callRva, uintptr_t targetRva,
                     void* handler, std::atomic<void*>& original) noexcept {
    if (!validImage(image, build)) return "unsupported game build";
    if (!callRva || callRva > kImageSize - 5 || !targetRva || targetRva >= kImageSize)
        return "invalid map call";
    uint8_t call[5]{0xE8};
    int32_t delta = 0;
    if (!mem::rel32(image + callRva + sizeof call, image + targetRva, delta)) return "invalid map call";
    std::memcpy(call + 1, &delta, sizeof delta);
    return at(callRva, install(image + callRva, call, handler, original, reinterpret_cast<void*>(image + targetRva)));
}

const char* detour(uintptr_t image, uint32_t build, uintptr_t rva, std::string_view verifiedPrefix,
                   void* handler, std::atomic<void*>& original) noexcept {
    if (!validImage(image, build)) return "unsupported game build";
    const auto bytes = prefix(rva);
    if (bytes.empty() || bytes != verifiedPrefix) return "unsupported map function";
    return at(rva, install(image + rva, {reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()},
                           handler, original, nullptr));
}
#endif

#ifndef _WIN32
const char* hookFunction(uintptr_t image, uintptr_t rva, std::string_view expected, void* handler,
                         std::atomic<void*>& original) noexcept {
    return viaPengvin(image + rva, expected, handler, original);
}
#else
const char* hookFunction(uintptr_t, uintptr_t, std::string_view, void*, std::atomic<void*>&) noexcept {
    return "unsupported on Windows";
}
#endif

#ifndef _WIN32
namespace {
void (*observer)() = nullptr;
bool onScript(uintptr_t, uintptr_t, uint32_t) {
    if (observer) observer();
    return true;
}
}  // namespace

bool observeScripts(void (*fn)()) noexcept {
    auto& host = pengvin::host();
    if (observer || !fn || !host.register_script_observer) return false;
    observer = fn;
    if (host.register_script_observer(host.ext_ctx, &onScript, 0)) return true;
    observer = nullptr;
    return false;
}
#else
bool observeScripts(void (*)()) noexcept { return false; }
#endif
}  // namespace map_hooks
