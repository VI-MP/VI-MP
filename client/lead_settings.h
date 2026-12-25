#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
namespace task_lead_settings {
// Five float32 values followed by one option byte at +0x14, then zero padding.
struct Settings {
    std::array<uint64_t,3> cells{};
    bool prepare(const std::array<double,5>& fields, bool option) {
        cells.fill(0);
        float values[5]{};
        for (unsigned i=0; i<5; ++i) {
            if (!std::isfinite(fields[i]) || std::fabs(fields[i]) > (std::numeric_limits<float>::max)()) return false;
            values[i]=static_cast<float>(fields[i]);
        }
        std::memcpy(cells.data(),values,sizeof(values));
        if (option) cells[2] |= uint64_t{1} << 32;
        return true;
    }
};
static_assert(sizeof(Settings)==24 && sizeof(float)==4);
}
