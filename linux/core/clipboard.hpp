// SPDX-License-Identifier: GPL-3.0-or-later
// The clipboard for the Linux client: PengVIn's mod API has none, so this runs wl-clipboard (Wayland) or xclip (X11),
// whichever is installed. The commands are fixed; the text goes in and out through a pipe, never on a command line.
#pragma once

#include <string>

namespace vimp_linux::clip {

// The clipboard as UTF-8, at most 4096 bytes and never ending inside a character; "" when it is empty, is not text,
// or no tool is installed.
std::string read();

// Puts `text` on the clipboard. False when it is empty or no tool took it.
bool write(const std::string &text);

}  // namespace vimp_linux::clip
