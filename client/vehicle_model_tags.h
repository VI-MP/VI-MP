#pragma once
#include <cstddef>
#include <cstdint>

namespace vehicle_model_tags {
constexpr std::size_t max_tags = 64;
struct alignas(8) Input {
    uint64_t reserved0{};
    uint32_t count{};
    uint32_t reservedC{};
    uint32_t stride{8};
    uint8_t reserved14[20]{};
    uint64_t values[max_tags]{};
};
static_assert(offsetof(Input, count) == 0x08);
static_assert(offsetof(Input, stride) == 0x10);
static_assert(offsetof(Input, values) == 0x28);
static_assert(sizeof(Input) == 0x28 + max_tags * 8);
inline bool append(Input& a, int64_t tag) {
    if (a.count >= max_tags || tag < INT32_MIN || tag > static_cast<int64_t>(UINT32_MAX)) return false;
    a.values[a.count++] = static_cast<uint32_t>(tag);
    return true;
}
}
