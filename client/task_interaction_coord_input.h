#pragma once
#include <cstddef>
#include <cstdint>
#include <limits>
namespace task_interaction_coord_input {
constexpr bool representable(double value) {
    constexpr double limit = (std::numeric_limits<float>::max)();
    return value >= -limit && value <= limit;
}
constexpr bool finite(double x, double y, double z) {
    return representable(x) && representable(y) && representable(z);
}
constexpr bool validSelector(int64_t value) {
    return value > 0 && value <= 0xffffffffLL;
}
// Target mode 1 is xyz. The default wrapper supplies kind and selector itself.
struct alignas(16) Record {
    uint32_t prefix[8]{};
    float coords[4];
    uint32_t reserved = 0;
    uint32_t mode = 1;
    uint32_t tail[10]{};
    constexpr Record(float x, float y, float z) : coords{x, y, z, 0.0f} {}
    constexpr Record(uint32_t selector, float x, float y, float z) : Record(x, y, z) {
        prefix[1] = 2;         // +0x04 interaction kind
        prefix[3] = selector;  // +0x0C selector with +0x08 clear
    }
    void* data() { return this; }
};
static_assert(offsetof(Record, prefix) == 0 && sizeof(uint32_t) == 4);
static_assert(sizeof(Record) == 96 && alignof(Record) >= 16);
static_assert(offsetof(Record, coords) == 0x20 && offsetof(Record, mode) == 0x34);
}
