#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>

namespace scenario_search {
constexpr uint32_t limit = 4096;
constexpr uint64_t guardWord = 0x7758df378e15339bull;

// Non-null caller slot. The two 1.0.2.1 queries filter at most 4096 candidates.
// Mode 1 appends one low word per match; the host never interprets it as a handle.
struct alignas(16) Scratch {
    uint64_t reserved{};
    uint32_t length{}, capacity = limit, stride = 8, mode = 1;
    uint64_t padding{}, descriptor{};
    uint64_t words[limit]{};
    uint64_t guard = guardWord;

    int checked(const Scratch* slot) const {
        if (slot != this || length > limit || capacity != limit || stride != 8 ||
            mode != 1 || reserved || padding || descriptor || guard != guardWord) return -1;
        return static_cast<int>(length);
    }
};
static_assert(alignof(Scratch) == 16 && sizeof(Scratch) == 32816);
static_assert(offsetof(Scratch, length) == 8 && offsetof(Scratch, capacity) == 12);
static_assert(offsetof(Scratch, stride) == 16 && offsetof(Scratch, mode) == 20);
static_assert(offsetof(Scratch, descriptor) == 32 && offsetof(Scratch, words) == 40);
static_assert(offsetof(Scratch, guard) == 32808);

template<class Invoke> int count(Invoke invoke) {
    std::unique_ptr<Scratch> owner(new (std::nothrow) Scratch);
    if (!owner) return -1;
    auto* slot = owner.get();
    if (!invoke(&slot)) return -1;
    return owner->checked(slot);
}
}
