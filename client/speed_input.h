#pragma once
#include <cmath>
#include <cstdint>
#include <cstddef>
#include <cstring>
namespace task_speed_input {
struct alignas(16) Record {
    uint64_t reserved{};
    float magnitude{};
    int32_t type{1};
    int32_t gait{1};
    uint32_t padding[3]{};
};
static_assert(sizeof(Record)==32 && offsetof(Record,magnitude)==8 &&
              offsetof(Record,type)==12 && offsetof(Record,gait)==16);
inline bool prepare(Record& record, double magnitude, double option, int64_t flags, uint32_t& optionBits) {
    if (!(magnitude >= 0 && magnitude <= 1) ||
        !(option >= -3.4028234663852886e38 && option <= 3.4028234663852886e38) ||
        flags < 0 || flags > 15) return false;
    record.magnitude = static_cast<float>(magnitude);
    const float f = static_cast<float>(option);
    std::memcpy(&optionBits,&f,sizeof(f));
    return true;
}
}
