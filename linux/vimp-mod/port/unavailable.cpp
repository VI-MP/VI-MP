// SPDX-License-Identifier: GPL-3.0-or-later
// What client/vimp.cpp calls that the Linux client does not have yet: the screenshots for resources
// (client/nui_frame.h). Each says so in the log the first time it is used, and answers "nothing there": no shot
// is taken. PARITY.md G9 names what is missing and what replaces it. These are not meant to stay.
#include <windows.h>
#include <main.h>
#include <vhshim.h>

#include "nui.h"
#include "frame_capture.h"
#include "map_categories.h"
#include "map_tooltip.h"
#include "native_blip_names.h"
#include "nui_frame.h"
#include "page_texture.h"

#include <cstdio>

namespace {
void unavailable(bool &said, const char *what, const char *gap) {
    if (said) return;
    said = true;
    char line[200];
    std::snprintf(line, sizeof line, "vimp: %s is not available on Linux yet (%s in PARITY.md)", what, gap);
    logLine(line);
}
}  // namespace

namespace capture {
namespace {
bool g_said = false;
}  // namespace

uint32_t request(uint32_t, float, std::string) {
    unavailable(g_said, "screenshots for resources: none is taken", "G9");
    return 0;
}
void cancel(uint32_t) {}
std::vector<Result> takeResults() { return {}; }
bool pending() { return false; }
void submit(ID3D12Device*, ID3D12CommandQueue*, ID3D12Resource*, uint32_t) {}
bool beforeResize(uint32_t) { return true; }
}  // namespace capture

namespace nuisurf {
bool ensureFrame(std::string& why) {
    why = "screenshots are not available on Linux yet (G9)";
    return false;
}
keyheld::MotionFrame sampleMovement(unsigned) { return {}; }
}  // namespace nuisurf

namespace pagetex {
bool set(int, const Ask&, std::string& why) {
    why = "page textures are not available on Linux yet";
    return false;
}
void setRate(int, uint32_t) {}
void clear(int) {}
void clear() {}
void pause(int, bool) {}
void pause(bool) {}
uint32_t copies(int) { return 0; }
std::string info() { return "page textures are not available on Linux yet"; }
}  // namespace pagetex

namespace nuiframe {
void startProfile(unsigned) {}
void stopProfile() {}
std::string profileJson() { return "{}"; }
std::string gpuDiagnosticCommand(const std::string&) { return "not available on Linux"; }
}  // namespace nuiframe


