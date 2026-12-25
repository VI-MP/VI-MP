#pragma once
#include <cstddef>
#include <cstdint>

namespace scenario_count {
constexpr uint32_t limit = 128;
constexpr uint64_t canary = 0x9c5dc48d638bf17bull;

// 4483500 uses the initial length as the append limit. The first half stays
// unused. 0E5EF40 records one low word per result without a type descriptor.
// Only the count leaves this object. Do not treat its elements as handles.
struct alignas(16) Scratch {
    uint64_t reserved{};
    uint32_t length = limit;
    uint32_t capacity = 2 * limit;
    uint32_t stride = 8;
    uint32_t mode = 1;
    uint64_t padding{}, descriptor{};
    uint64_t words[2 * limit]{};
    uint64_t guard = canary;

    int checked(const Scratch* slot, const uint64_t* result) const {
        if (slot != this || !result || *result > limit || length < limit || length > 2 * limit ||
            length - limit != *result || capacity != 2 * limit || stride != 8 || mode != 1 ||
            padding || descriptor || reserved || guard != canary) return -1;
        return static_cast<int>(*result);
    }
};
static_assert(sizeof(Scratch) == 2096 && alignof(Scratch) == 16);
static_assert(offsetof(Scratch, length) == 8 && offsetof(Scratch, capacity) == 12);
static_assert(offsetof(Scratch, stride) == 16 && offsetof(Scratch, mode) == 20);
static_assert(offsetof(Scratch, descriptor) == 32 && offsetof(Scratch, words) == 40);
static_assert(offsetof(Scratch, guard) == 2088);
}
