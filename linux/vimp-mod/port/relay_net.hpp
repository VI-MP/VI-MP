// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>

#include "pengvin_mod.h"

// Gives the relay transport what only the mod entry has: PengVIn's programs API (copied there, the host table is
// valid only during the entry call), the helper to start and a folder it may write its settings in.
void relayNetConfigure(const pengvin_programs_api_t &programs, const std::string &helper_path,
                       const std::string &data_dir);
