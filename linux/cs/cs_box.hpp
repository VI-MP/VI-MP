// SPDX-License-Identifier: GPL-3.0-or-later
// The box a server's C# runs in on Linux: the bwrap command line that starts vimp-linux-cs, and the frames on its
// pipes (linux/nui/nui_core.hpp's format). The game side is linux/core/cs_linux.cpp, the inside is cs_helper.cpp.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace cs_box {

constexpr uint8_t kCall = 1, kReply = 2, kFail = 3;

// Nothing of the player is in it: /usr, the .NET folder and the C# API with the helper (`csDir`), all read only, the
// last two under fixed names so that no path of the player's shows. No network, no display sockets, no environment.
// `hostfxr` is inside `dotnet`. New namespaces are refused by the helper's filter, not by --disable-userns, which
// bubblewrap on Ubuntu 22.04 (0.6.1) does not have.
inline std::vector<std::string> command(const std::string &dotnet, const std::string &hostfxr, const std::string &csDir,
                                        const std::string &mustNotSee) {
    return {"bwrap", "--unshare-all", "--unshare-user", "--die-with-parent", "--new-session",
            "--clearenv", "--cap-drop", "ALL", "--ro-bind", "/usr", "/usr", "--symlink", "usr/lib", "/lib",
            "--symlink", "usr/lib64", "/lib64", "--symlink", "usr/bin", "/bin", "--ro-bind-try", "/etc/ld.so.cache",
            "/etc/ld.so.cache", "--proc", "/proc", "--dev", "/dev", "--setenv", "DOTNET_EnableDiagnostics", "0",
            "--setenv", "DOTNET_GCHeapHardLimit", "0x80000000", "--ro-bind", dotnet, "/dotnet", "--ro-bind", csDir, "/cs",
            // Last, or the folders above could not be made: nothing in the box can be written.
            "--remount-ro", "/dev", "--remount-ro", "/",
            "/cs/vimp-linux-cs", "/dotnet" + hostfxr.substr(dotnet.size()), "/dotnet", "/cs", mustNotSee};
}

}  // namespace cs_box
