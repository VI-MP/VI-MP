// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>

#include "pengvin_mod.h"

// Gives the resource pages what only the mod entry has: PengVIn's programs API (copied there) and the page helper
// to start. The helper itself starts the first time a resource has a page.
void nuiLinuxConfigure(const pengvin_programs_api_t &programs, const std::string &helper_path);
