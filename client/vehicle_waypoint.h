#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
namespace vehicle_waypoint {
using Fields = std::array<uint32_t,18>;
constexpr uint64_t pair(uint32_t low, uint32_t high) {
    return low | (uint64_t{high} << 32);
}
// 4A9A090's 96-byte inline record. No flags or auxiliary data at +3C..53.
// +20/-1 and +24/0 are the flat builder's two overrides.
constexpr std::array<uint64_t,12> advanced(const Fields& v) {
    return {pair(v[0],v[1]), pair(v[2],v[3]), pair(v[4],v[5]),
            pair(v[6] | (v[7]<<8),v[8]), 0xbf800000u, pair(v[9],v[10]),
            pair(v[11],v[12]), 0,0,0, pair(0,v[13]), pair(v[14],v[15])};
}
// 4A95C70 groups native cells 14..16 into a single 24-byte inline value.
// The no-driver form also takes a separate float and Boolean.
constexpr std::array<uint64_t,21> noDriver(const Fields& v) {
    return {v[0],v[4],v[1],v[3],v[2],v[8],v[6],v[16],v[7],v[5],v[9],v[10],
            0,0,0,v[12],v[11],v[17],v[13],v[14],v[15]};
}
inline bool packFloat(double n, uint32_t& out) {
    if (!std::isfinite(n) || std::fabs(n) > (std::numeric_limits<float>::max)()) return false;
    const float f=static_cast<float>(n);
    std::memcpy(&out,&f,4);
    return true;
}
}
