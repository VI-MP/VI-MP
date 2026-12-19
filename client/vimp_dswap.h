// vimp_dswap.h: the `.dswap` files of a server's stream folder, answered at the game's DirectStorage reads
// (vimp_dswap.cpp; the file format is dswap.h).
#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace vimp_dswap {

using Log = void (*)(const std::string&);

// Finds the `.dswap` files in `dir` (not its subfolders: the launcher lays the server's files out flat); when there is
// one, hooks the game's DirectStorage as it starts (from a thread of its own) and reads them. Each file is said in the
// log, a refused one with why (the game then keeps its own data for that read). Returns how many were found, taken
// or not. Call once, before the game makes its DirectStorage factory.
int start(const std::filesystem::path& dir, Log log);

// The files found at start, taken or refused, for a live change of the server's files (they cannot change under a
// running game).
std::vector<std::filesystem::path> found();

}  // namespace vimp_dswap
