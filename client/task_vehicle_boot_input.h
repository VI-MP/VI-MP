#pragma once
#include <array>
#include <cstdint>
#include <cstring>
namespace task_vehicle_boot_input {
constexpr bool entryModeValid(int64_t mode) { return mode==1 || mode==2; }
// Exact build 1.0.2.1 ordinary entity-target form: descriptor starts +0x10;
// inverse constructor writes mode 2 at descriptor +0x24. All selector data zero.
struct alignas(16) Record {
    std::array<uint8_t,96> bytes{};
    Record(uint64_t a,uint64_t b) {
        const uint32_t mode=2;
        std::memcpy(bytes.data()+0x10,&a,8);
        std::memcpy(bytes.data()+0x18,&b,8);
        std::memcpy(bytes.data()+0x34,&mode,4);
    }
    void* data() { return bytes.data(); }
};
static_assert(sizeof(Record)==96 && alignof(Record)>=16);
}
