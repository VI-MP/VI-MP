// SPDX-License-Identifier: GPL-3.0-or-later
// VI:MP client as a PengVIn mod (ABI v1) on vhshim: the `.pengvin.mod` metadata and the start the Rust
// export pengvin_mod_entry (src/lib.rs) calls. The script is client/vimp.cpp's own. Shaped after PengVIn's Kerosene port
// (MIT, ACDevkit; GPL-3.0-or-later port files); see NOTICE.md.
#include <windows.h>
#include <main.h>
#include <vhshim.h>

#include "nui_linux.hpp"
#include "voice_linux.hpp"
#include "relay_net.hpp"

#include <cstddef>
#include <string>

// The client's own entry (client/vimp.cpp): it registers its script and starts everything else.
BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID reserved);
extern "C" void vimp_stream_start(const pengvin_host_api_t *api);

namespace {
// Read by PengVIn's launcher without loading the library: JSON, no control characters.
constexpr char kJson[] =
    "{\"name\":\"VI:MP spike\",\"author\":\"VI:MP\",\"version\":\"0.0.1\","
    "\"description\":\"VI:MP client spike on the ViceHook shim.\"}";
struct Metadata {
    char bytes[sizeof kJson - 1];
};
constexpr Metadata metadata() {
    Metadata m{};
    for (size_t i = 0; i + 1 < sizeof kJson; ++i)
        m.bytes[i] = kJson[i];
    return m;
}
__attribute__((used, retain, section(".pengvin.mod"))) const Metadata kMetadata = metadata();

// The HMODULE the plugin sees as its own.
char g_self;

// What the host's tables hold is guaranteed only during the entry call, so what the script needs is copied there.
pengvin_programs_api_t g_programs{};
pengvin_audio_api_t g_audio{};
bool g_haveAudio = false;
std::string g_mod_dir;

int load(void *module) {
    relayNetConfigure(g_programs, g_mod_dir + "/vimp-linux-helper", vhshim_data_dir());
    nuiLinuxConfigure(g_programs, g_mod_dir + "/vimp-linux-nui");
    voice::voiceLinuxConfigure(g_audio, g_haveAudio);
    return DllMain(static_cast<HMODULE>(module), DLL_PROCESS_ATTACH, nullptr);
}

void unload(void *module) {
    DllMain(static_cast<HMODULE>(module), DLL_PROCESS_DETACH, nullptr);
}
}  // namespace

std::string vimpModDir() { return g_mod_dir; }

namespace {
bool (*g_onKey)(uintptr_t user, uint8_t vk, bool down, uint16_t repeats, uint8_t modifiers) = nullptr;
// Every key event also goes to the key state (GetAsyncKeyState's "pressed since" bit, Caps Lock's toggle), then on to
// the shim, which hands it to the plugin's own handlers.
bool keyEvent(uintptr_t user, uint8_t vk, bool down, uint16_t repeats, uint8_t modifiers) {
    pv_key_event(vk, down);
    return g_onKey(user, vk, down, repeats, modifiers);
}
bool (*g_onMouse)(uintptr_t user, uint8_t buttons, int32_t dx, int32_t dy, int32_t wheel) = nullptr;
// The host sends the mouse buttons here, not as keys: they become VK_LBUTTON, VK_RBUTTON and VK_MBUTTON.
bool mouseEvent(uintptr_t user, uint8_t buttons, int32_t dx, int32_t dy, int32_t wheel) {
    pv_mouse_buttons(buttons);
    return g_onMouse(user, buttons, dx, dy, wheel);
}
}  // namespace

extern "C" bool vimp_start(const void *host, void *callbacks) {
    const auto *api = static_cast<const pengvin_host_api_t *>(host);
    if (api->size >= offsetof(pengvin_host_api_t, programs) + sizeof api->programs) g_programs = api->programs;
    g_haveAudio = api->size >= offsetof(pengvin_host_api_t, audio) + sizeof api->audio;
    if (g_haveAudio) g_audio = api->audio;
    if (api->mod_dir.data) g_mod_dir.assign(reinterpret_cast<const char *>(api->mod_dir.data), api->mod_dir.len);
    PvInput input{api->input.is_key_down, api->input.window_focused};
    pv_input_configure(&input);
    if (!vhshim_start(host, callbacks, 1794606036u, &g_self, load, unload)) return false;
    vimp_stream_start(api);
    auto *cb = static_cast<pengvin_mod_callbacks_t *>(callbacks);
    g_onKey = cb->on_key;
    if (g_onKey) cb->on_key = keyEvent;
    g_onMouse = cb->on_mouse;
    if (g_onMouse) cb->on_mouse = mouseEvent;
    return true;
}
