// VI:MP Linux Stage 0 proof.
//
// Loads as a native PengVIn mod (ABI v1.4), performs one real game native invocation through the
// host's native dispatcher, and paints a small status panel in the PengVIn overlay. The script and
// overlay callback are deliberately separated so the log proves both host callbacks ran.

#include "pengvin_shim.hpp"

#include <atomic>
#include <cstdint>

namespace {

std::atomic<bool> g_native_done{false};
std::atomic<bool> g_native_ok{false};
std::atomic<uint32_t> g_timer{0};
std::atomic<uint32_t> g_script_frames{0};
std::atomic<uint32_t> g_overlay_frames{0};
std::atomic<bool> g_logged_overlay{false};

void script_main() {
    // MISC::GET_GAME_TIMER is a side-effect-free native that exists in the 1.0.2.1 catalog.
    uint64_t out[4] = {};
    const bool ok = vimp_shim::invoke_native("MISC::GET_GAME_TIMER", nullptr, 0, out);
    g_timer.store(static_cast<uint32_t>(out[0]), std::memory_order_relaxed);
    g_native_ok.store(ok, std::memory_order_release);
    g_native_done.store(true, std::memory_order_release);
    if (ok)
        vimp_shim::logf("native invoke OK: MISC::GET_GAME_TIMER() -> %u (out[0]=0x%llX)",
                        static_cast<uint32_t>(out[0]), static_cast<unsigned long long>(out[0]));
    else
        vimp_shim::logf("native invoke FAILED: MISC::GET_GAME_TIMER");

    uint32_t frames = 0;
    for (;;) {
        g_script_frames.store(++frames, std::memory_order_relaxed);
        if (!pengvin::wait(0)) {
            vimp_shim::logf("script wait() ended after %u frames", frames);
            return;
        }
    }
}

void overlay_main(uintptr_t, const pengvin_overlay_t* surface) {
    if (!surface || surface->width <= 0.0f || surface->height <= 0.0f)
        return;
    const uint32_t overlay_frame = g_overlay_frames.fetch_add(1, std::memory_order_relaxed) + 1;
    if (!g_logged_overlay.exchange(true, std::memory_order_acq_rel))
        vimp_shim::logf("overlay callback OK: surface %.0fx%.0f", surface->width, surface->height);

    vimp_shim::rect(surface, 0.018f, 0.025f, 0.405f, 0.086f, 0x101820E6, 6.0f);
    vimp_shim::rect(surface, 0.018f, 0.025f, 0.004f, 0.086f, 0xFF55C2FF);
    vimp_shim::text(surface, "VI:MP LINUX SPIKE  /  PengVIn native mod", 0.031f, 0.032f, 0.029f,
                    0xFFFAFFFF);

    char status[160];
    if (!g_native_done.load(std::memory_order_acquire)) {
        std::snprintf(status, sizeof(status), "waiting for script thread   overlay #%u", overlay_frame);
    } else if (g_native_ok.load(std::memory_order_acquire)) {
        std::snprintf(status, sizeof(status), "native OK  timer %u   frame %u   overlay #%u",
                      g_timer.load(std::memory_order_relaxed),
                      g_script_frames.load(std::memory_order_relaxed), overlay_frame);
    } else {
        std::snprintf(status, sizeof(status), "native FAILED   frame %u   overlay #%u",
                      g_script_frames.load(std::memory_order_relaxed), overlay_frame);
    }
    vimp_shim::text(surface, status, 0.031f, 0.067f, 0.022f, 0xFF9FD4F5);
}

}  // namespace

extern "C" PENGVIN_MOD_EXPORT bool pengvin_mod_entry(const pengvin_host_api_t* host,
                                                      pengvin_mod_callbacks_t* callbacks) {
    if (!host || !callbacks)
        return false;
    callbacks->overlay = overlay_main;
    if (!pengvin::start_script(host, callbacks, script_main))
        return false;
    vimp_shim::logf("entry OK: abi=%u header_minor=%u size=%u mod=%.*s title_base=0x%llX timestamp=%u",
                    host->abi_version, PENGVIN_MOD_ABI_MINOR, host->size,
                    static_cast<int>(host->mod_id.len), reinterpret_cast<const char*>(host->mod_id.data),
                    static_cast<unsigned long long>(host->title_base), host->title_timestamp);
    return true;
}
