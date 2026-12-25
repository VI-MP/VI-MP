// SPDX-License-Identifier: GPL-3.0-or-later
// The Opus calls voice.cpp makes, forwarded to libopus.so.0 when the mod first needs it. Linking libopus directly
// would stop the whole mod loading on a machine without it; this way only voice is off ("no Opus library").
#include <opus.h>

#include <dlfcn.h>

#include <cstdarg>

namespace {
void *library() {
    static void *h = dlopen("libopus.so.0", RTLD_NOW | RTLD_LOCAL);
    return h;
}
template <class F>
F symbol(const char *name) {
    void *h = library();
    return h ? reinterpret_cast<F>(dlsym(h, name)) : nullptr;
}
}  // namespace

extern "C" {

OpusEncoder *opus_encoder_create(opus_int32 fs, int channels, int application, int *error) {
    static auto f = symbol<OpusEncoder *(*)(opus_int32, int, int, int *)>("opus_encoder_create");
    if (!f) {
        if (error) *error = OPUS_ALLOC_FAIL;
        return nullptr;
    }
    return f(fs, channels, application, error);
}

void opus_encoder_destroy(OpusEncoder *st) {
    static auto f = symbol<void (*)(OpusEncoder *)>("opus_encoder_destroy");
    if (f && st) f(st);
}

int opus_encoder_ctl(OpusEncoder *st, int request, ...) {
    static auto f = symbol<int (*)(OpusEncoder *, int, ...)>("opus_encoder_ctl");
    va_list ap;
    va_start(ap, request);
    const opus_int32 value = va_arg(ap, opus_int32);
    va_end(ap);
    return f ? f(st, request, value) : OPUS_ALLOC_FAIL;
}

opus_int32 opus_encode(OpusEncoder *st, const opus_int16 *pcm, int frame_size, unsigned char *data, opus_int32 max_data_bytes) {
    static auto f = symbol<opus_int32 (*)(OpusEncoder *, const opus_int16 *, int, unsigned char *, opus_int32)>("opus_encode");
    return f ? f(st, pcm, frame_size, data, max_data_bytes) : OPUS_ALLOC_FAIL;
}

OpusDecoder *opus_decoder_create(opus_int32 fs, int channels, int *error) {
    static auto f = symbol<OpusDecoder *(*)(opus_int32, int, int *)>("opus_decoder_create");
    if (!f) {
        if (error) *error = OPUS_ALLOC_FAIL;
        return nullptr;
    }
    return f(fs, channels, error);
}

void opus_decoder_destroy(OpusDecoder *st) {
    static auto f = symbol<void (*)(OpusDecoder *)>("opus_decoder_destroy");
    if (f && st) f(st);
}

int opus_decode_float(OpusDecoder *st, const unsigned char *data, opus_int32 len, float *pcm, int frame_size, int decode_fec) {
    static auto f = symbol<int (*)(OpusDecoder *, const unsigned char *, opus_int32, float *, int, int)>("opus_decode_float");
    return f ? f(st, data, len, pcm, frame_size, decode_fec) : OPUS_ALLOC_FAIL;
}

}  // extern "C"
