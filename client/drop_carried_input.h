#pragma once
#include <array>
#include <cstdint>
#include <cstring>
namespace drop_carried_input {
// Exact 1.0.2.1 simple carried-entity input. All other optional lists, field
// selectors, offsets and flags are intentionally zero/absent. No script address.
constexpr bool matches(uint64_t a, uint64_t b, uint64_t x, uint64_t y) {
    return a != 0 && a == x && b == y;
}
struct alignas(16) Record {
    std::array<uint8_t,128> bytes{};
    constexpr Record(uint64_t a, uint64_t b) {
        for (unsigned i = 0; i < 8; ++i) {
            bytes[4+i] = static_cast<uint8_t>(a >> (8*i));
            bytes[12+i] = static_cast<uint8_t>(b >> (8*i));
        }
    }
    void* data() { return bytes.data(); }
};
static_assert(sizeof(Record)==128 && alignof(Record)>=16);
}
