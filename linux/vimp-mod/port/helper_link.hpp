// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>
#include <vector>

#include "helper_protocol.hpp"
#include "pengvin_mod.h"

// The mod's link to vimp-linux-helper, the program that holds the network session (the game is cut off from the
// network). Script thread only. Every call returns at once: the pipes are non-blocking.
class HelperLink {
public:
    ~HelperLink();
    // Starts the helper through PengVIn's programs API, with the network. false: `error` says why.
    bool start(const pengvin_programs_api_t &programs, const std::string &helper_path, const std::string &ini_path,
               std::string *error);
    // Our player this frame, to the helper. A frame the pipe has no room for is dropped: the next one replaces it.
    void sendLocal(const vimp_linux::LocalSample &sample);
    // Reads what the helper sent. `wants` gets the newest complete frame when `got` is true. Its stderr lines go to
    // the mod log. false once the helper has ended.
    bool poll(std::vector<vimp_linux::GhostWant> *wants, bool *got);
    void stop();

private:
    int in_ = -1, out_ = -1, err_ = -1;
    unsigned pid_ = 0;
    vimp_linux::FrameReader frames_;
    std::string err_line_;
};
