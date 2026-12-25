// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "spike_client.hpp"

namespace vimp_linux {

// vimp-linux-helper --relay: holds the UDP socket to the server for the game's own network code and carries its
// datagrams over stdin and stdout as frames (relay_protocol.hpp). Logs go to stderr. Returns the exit code: 0 once
// stdin has closed (the game is gone), 1 if the socket cannot be opened.
int runRelay(const SpikeSettings& settings);

}  // namespace vimp_linux
