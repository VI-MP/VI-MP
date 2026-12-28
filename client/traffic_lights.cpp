#include "traffic_lights.h"
#include "map_hooks.h"

#include <windows.h>
#include <atomic>
#include <string_view>

namespace traffic_lights {
namespace {
using namespace std::string_view_literals;
constexpr uintptr_t kPlace = 0x51EBB90;  // u32 (u32 cycle, u32 offset): (the timer + offset) % cycle
using Place = uint32_t (*)(uint32_t, uint32_t);

// The clock when it was last told, and Windows' own then: the lights go on between two frames of ours, and while the
// player has the game paused. Both in one word, since traffic asks from other threads.
std::atomic<uint64_t> told{0};
std::atomic<void*> original{nullptr};

static_assert(place(100000, 0, 27000) == 19000 && place(100000, 13500, 40500) == 32500 && place(5, 7, 0) == 0);
static_assert(place(0xFFFFFFFF, 2, 27000) == 1);  // the sum wraps, as the game's does

uint32_t onPlace(uint32_t cycle, uint32_t offset) noexcept {
    const uint64_t t = told.load(std::memory_order_acquire);
    if (!t) {
        auto next = reinterpret_cast<Place>(original.load(std::memory_order_acquire));
        return next ? next(cycle, offset) : 0;
    }
    const uint32_t now = static_cast<uint32_t>(t) + (static_cast<uint32_t>(GetTickCount64()) - static_cast<uint32_t>(t >> 32));
    return place(now, offset, cycle);
}
}  // namespace

const char* init(uintptr_t image, uint32_t build) noexcept {
    // Up to the call of the timer: the two registers it keeps, and its arguments in them.
    constexpr auto prefix = "\x56\x57\x48\x83\xEC\x28\x89\xD6\x89\xCF"sv;
    return map_hooks::detour(image, build, kPlace, prefix, reinterpret_cast<void*>(&onPlace), original);
}

void setClock(uint32_t sharedMs) noexcept {
    const uint64_t windows = static_cast<uint32_t>(GetTickCount64());
    const uint64_t t = windows << 32 | sharedMs;
    told.store(t ? t : 1, std::memory_order_release);
}
}  // namespace traffic_lights
