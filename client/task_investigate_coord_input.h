#pragma once
#include "task_interaction_coord_input.h"
namespace task_investigate_coord_input {
constexpr bool valid(double x, double y, double z) {
    // Validate range before narrowing and reject coordinates that narrow to the zero vector.
    return task_interaction_coord_input::finite(x, y, z) &&
           (static_cast<float>(x) != 0.f || static_cast<float>(y) != 0.f || static_cast<float>(z) != 0.f);
}
struct alignas(16) Record {
    uint64_t target[2]{};
    float coords[4];
    uint64_t optionalRefs[4]{};
    uint32_t options[4]{};
    constexpr Record(float x, float y, float z) : coords{x, y, z, 0.f} {}
    void* data() { return this; }
};
static_assert(sizeof(Record) == 80 && alignof(Record) >= 16);
static_assert(offsetof(Record, target) == 0 && offsetof(Record, coords) == 0x10);
static_assert(offsetof(Record, optionalRefs) == 0x20 && offsetof(Record, options) == 0x40);
}
