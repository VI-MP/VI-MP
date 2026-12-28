#pragma once
#include <algorithm>
#include <cstdint>
#include <iterator>
#include <string_view>

namespace face {
struct Chunk {
    uint64_t offset;
    uint32_t compressed, size, crc;
};
struct FaceModel {
    std::string_view name;
    Chunk chunk;
};
inline constexpr int geometryFirst = 9, geometryCount = 20;
#include "facecatalog.inc"

inline constexpr int motherCount = static_cast<int>(std::size(motherModels));
inline constexpr int fatherCount = static_cast<int>(std::size(fatherModels));
inline constexpr int modelCount = motherCount + fatherCount;

inline constexpr bool geometryParent(int id, bool father, bool named = true) {
    return id >= geometryFirst && id < geometryFirst + (named ? (father ? fatherCount : motherCount) : geometryCount);
}

inline int modelId(std::string_view name, bool father) {
    const auto* first = father ? fatherModels : motherModels;
    const auto* end = first + (father ? fatherCount : motherCount);
    const auto* sorted = first + geometryCount;
    for (auto it = first; it != sorted; ++it)
        if (it->name == name) return geometryFirst + static_cast<int>(it - first);
    const auto it =
        std::lower_bound(sorted, end, name, [](const FaceModel& m, std::string_view n) { return m.name < n; });
    return it != end && it->name == name ? geometryFirst + static_cast<int>(it - first) : 0;
}
}
