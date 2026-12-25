// Minimal PengVIn ABI v1.4 adapter for the VI:MP Linux spike.
//
// This is the seed of the compatibility layer the full port needs: native calls and overlay drawing
// go through this header instead of the Windows ViceHook SDK. It deliberately contains no game
// hooks or sync code yet; Stage 0 only proves that a native Linux module can load, invoke a native,
// and paint through the host overlay.

#pragma once

#include <pengvin_mod.hpp>

#include <cstdarg>
#include <cstdint>
#include <cstdio>

namespace vimp_shim {

inline bool logf(const char* fmt, ...) {
    if (!pengvin::host || !fmt)
        return false;
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    const int n = std::vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (n <= 0)
        return false;
    const size_t len = static_cast<size_t>(n) < sizeof(line) ? static_cast<size_t>(n) : sizeof(line) - 1;
    const pengvin_utf8_t msg{reinterpret_cast<const uint8_t*>(line), len};
    pengvin::host->log(pengvin::host->ctx, PENGVIN_LOG_INFO, msg);
    return true;
}

// Calls a native by its "NAMESPACE::NAME" hash. Returns false when resolution or invocation fails.
inline bool invoke_native(const char* name, const uint64_t* args, size_t arg_count, uint64_t out[4]) {
    if (!pengvin::host || !name || !out)
        return false;
    out[0] = out[1] = out[2] = out[3] = 0;
    const uint64_t hash = pengvin::host->natives.resolve(pengvin::utf8(name));
    if (!hash)
        return false;
    return pengvin::host->natives.invoke(hash, args, arg_count, out, 4);
}

inline void rgba(uint32_t color, float& r, float& g, float& b, float& a) {
    r = static_cast<float>((color >> 24) & 0xFF) / 255.0f;
    g = static_cast<float>((color >> 16) & 0xFF) / 255.0f;
    b = static_cast<float>((color >> 8) & 0xFF) / 255.0f;
    a = static_cast<float>(color & 0xFF) / 255.0f;
}

// Fractional-coordinate rectangle, using the overlay's RGBA and optional corner radius.
inline void rect(const pengvin_overlay_t* surface, float x, float y, float w, float h, uint32_t color,
                 float radius = 0.0f) {
    if (!surface || !surface->rect)
        return;
    float r, g, b, a;
    rgba(color, r, g, b, a);
    surface->rect(surface->ctx, x * surface->width, y * surface->height, w * surface->width,
                  h * surface->height, r, g, b, a, radius);
}

// Fractional-coordinate text. `size` is a fraction of the view height, as in PengVIn examples.
inline void text(const pengvin_overlay_t* surface, const char* value, float x, float y, float size,
                 uint32_t color, int align = 0) {
    if (!surface || !surface->text || !value)
        return;
    float r, g, b, a;
    rgba(color, r, g, b, a);
    const pengvin_utf8_t line{reinterpret_cast<const uint8_t*>(value), strlen(value)};
    const float scale = pengvin::detail::text_scale(surface, size);
    surface->text(surface->ctx, x * surface->width, y * surface->height, line, scale, r, g, b, a, align);
}

}  // namespace vimp_shim
