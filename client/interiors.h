// A server's own interiors, loaded as FiveM loads them: interiors.cpp.
#pragma once
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace interiors {

constexpr size_t kMaxSolids = 8;  // collision files of one interior
constexpr size_t kMaxTypes = 31;  // archetype files a map needs: the game keeps the count in 5 bits

struct Solid {
    std::string name;
    uint8_t kind = 0;
    float box[6] = {};
};

// One .interior file (docs/MAPS.md, "Interiors"). One with only `types` has no name: archetype files to keep loaded.
struct Interior {
    std::string map, name;
    uint32_t world = 0, flags = 0, outside = 0;
    uint64_t id = 0;
    float nearest[3] = {}, farthest[3] = {}, lo[3] = {}, hi[3] = {}, at[3] = {}, rot[4] = {};
    std::vector<uint32_t> types;
    std::vector<Solid> solids;
    bool done = false;
};

// Reads the text of a .interior file. Returns what is wrong with it, empty when it is good.
std::string parse(const std::string& text, Interior& out);

using Log = void (*)(const std::string&);

// Reads every .interior file under `dir`. Returns how many there are to add.
size_t load(const std::filesystem::path& dir, Log log);

// Every frame, on the game's script thread, once the game has the streamed files: once a second gives it the interiors
// whose files it knows by now. Does nothing when there are none left.
void tick(uint8_t* game);

}  // namespace interiors
