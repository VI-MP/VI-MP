#pragma once
#include <cstddef>
#include <cstdint>

namespace vehicle_shop_types {
// Build 1.0.2.1 only. The two handlers append at most 44 DWORD values.
// Supply existing, non-growing host storage, not a game-allocated array.
constexpr uint32_t capacity = 44;
struct alignas(8) Descriptor {
    uint8_t reserved0[0x6c]{};
    uint8_t flags{1};             // 0E5EEE0: inline primitive path
    uint8_t reserved6d[3]{};
    uint16_t element_bytes{4};   // 0E5EEE0: selects exact DWORD copy
};
template<uint32_t N> struct alignas(8) FixedOutput {
    uint64_t reserved0{};
    uint32_t count{};
    uint32_t limit{N};
    uint32_t stride{4};
    uint8_t flags{};             // no reference elements
    uint8_t reserved15[11]{};
    Descriptor* descriptor{};
    uint32_t values[N]{};
};
using Output = FixedOutput<capacity>;
using TagOutput = FixedOutput<160>;
static_assert(sizeof(TagOutput) == 0x28 + 160*4);
static_assert(offsetof(TagOutput, values) == 0x28);
static_assert(offsetof(Descriptor, flags) == 0x6c);
static_assert(offsetof(Descriptor, element_bytes) == 0x70);
static_assert(offsetof(Output, count) == 0x08);
static_assert(offsetof(Output, limit) == 0x0c);
static_assert(offsetof(Output, stride) == 0x10);
static_assert(offsetof(Output, flags) == 0x14);
static_assert(offsetof(Output, descriptor) == 0x20);
static_assert(offsetof(Output, values) == 0x28);
static_assert(sizeof(Output) == 0x28 + 44*4);
template<uint32_t N>
inline bool validLayout(const FixedOutput<N>& out, const Descriptor& desc, const FixedOutput<N>* slot) {
    return slot == &out && out.count <= N && out.limit == N && out.stride == 4 &&
        out.flags == 0 && out.descriptor == &desc && desc.flags == 1 && desc.element_bytes == 4;
}
inline bool valid(const Output& out, const Descriptor& desc, const Output* slot) {
    if (!validLayout(out, desc, slot)) return false;
    for (uint32_t i=0;i<out.count;++i) {
        if (out.values[i]>=capacity || (i && out.values[i]<=out.values[i-1])) return false;
    }
    return true;
}
}
