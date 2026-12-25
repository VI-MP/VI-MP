#pragma once
#include <array>
#include <cstdint>
namespace task_lead_update {
// Exact 128-byte route input for loaded waypoint recording mode 2.
// The low word is a preset lookup key, zero leaves the lookup absent;
// the high word is the separate route discriminator.
constexpr std::array<uint64_t,16> route(uint32_t recording) {
    std::array<uint64_t,16> r{};
    r[0] = uint64_t(2) << 32;
    r[4] = recording;
    // Converter copies +0x70 to destination +0x204, whose exact ctor default
    // is 0x471c4000 (40000.0f). Preserve that default rather than zero it.
    r[14] = 0x471c4000u;
    return r;
}
constexpr std::array<uint64_t,19> frame(uint64_t pedA, uint64_t pedB, uint32_t recording, bool option) {
    std::array<uint64_t,19> f{};
    f[0]=pedA; f[1]=pedB;
    auto r=route(recording);
    for (unsigned i=0;i<16;++i) f[i+2]=r[i];
    f[18]=option?1:0;
    return f;
}
constexpr std::array<uint64_t,26> startFrame(uint64_t pedA, uint64_t pedB, uint64_t otherA, uint64_t otherB,
                                                uint32_t recording, bool option) {
    std::array<uint64_t,26> f{};
    f[0]=pedA; f[1]=pedB; f[2]=otherA; f[3]=otherB;
    auto r=route(recording);
    for (unsigned i=0;i<16;++i) f[i+4]=r[i];
    f[20]=option?1:0;
    // Negative float is the engine's explicit "use default" path in 4B789F0.
    for (unsigned i=21;i<26;++i) f[i]=0xbf800000u;
    return f;
}
}
