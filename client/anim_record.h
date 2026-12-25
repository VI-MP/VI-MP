#pragma once
#include <array>
#include <cstdint>
namespace task_animation {
struct alignas(16) Record {
    std::array<uint32_t,36> words{};
    Record(uint32_t dictionary, uint32_t clip) {
        words[2] = dictionary;
        words[3] = clip;
        words[4] = 0x40800000u; // +4.0
        words[5] = 0xc0800000u; // -4.0
        words[6] = 0x3f800000u; // rate 1
        words[7] = 0xffffffffu; // duration -1
        words[9] = 0x3f800000u; // weight 1
        // No filters, flags, IK, initial transforms or secondary animation.
    }
};
static_assert(alignof(Record)==16 && sizeof(Record)==144);
}
