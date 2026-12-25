// SPDX-License-Identifier: GPL-3.0-or-later
// How linux/core/cs_linux.cpp starts a program: PengVIn's programs API in the mod (port/nui_linux.cpp), posix_spawn in
// the box's test.
#pragma once
#include <string>
#include <vector>

namespace cs {

// The program's pipes (our ends: its input, output and errors) and its process id.
struct Spawned {
    int in = -1, out = -1, err = -1, pid = -1;
};

// argv[0] is found on PATH. False: `why` says why not.
bool spawn(const std::vector<std::string> &argv, Spawned &child, std::string &why);

}  // namespace cs
