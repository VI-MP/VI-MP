// Bounded storage for the 64-byte GET_ITEM_INTERACTION_TARGET_DATA output.
// Keep game addresses private; copy only the known fields. The unused tail
// is a guard and is deliberately larger than the known layout.
#pragma once
#include <array>
#include <algorithm>
#include <cstdint>
#include <cstring>
namespace item_target_output {
constexpr std::size_t kLayoutSize = 64;
constexpr std::size_t kBufferSize = 4096;
constexpr uint8_t kGuard = 0xA5;
struct Fields {
    uint64_t entityA = 0, entityB = 0;
    uint32_t word16 = 0, word20 = 0;
    float vector32[3]{}, vector48[3]{};
};
struct alignas(16) Output {
    std::array<uint8_t, kBufferSize> bytes{};
    Output() { std::fill(bytes.begin() + kLayoutSize, bytes.end(), kGuard); }
    void* data() { return bytes.data(); }
    bool guardIntact() const { return std::all_of(bytes.begin() + kLayoutSize, bytes.end(), [](uint8_t b) { return b == kGuard; }); }
    bool decode(bool success, Fields& f) const {
        f = {};
        if (!success || !guardIntact()) return false;
        std::memcpy(&f.entityA, bytes.data(), 8);
        std::memcpy(&f.entityB, bytes.data() + 8, 8);
        std::memcpy(&f.word16, bytes.data() + 16, 4);
        std::memcpy(&f.word20, bytes.data() + 20, 4);
        std::memcpy(f.vector32, bytes.data() + 32, 12);
        std::memcpy(f.vector48, bytes.data() + 48, 12);
        return true;
    }
};
static_assert(alignof(Output) >= 16, "native output requires 16-byte alignment");
}
