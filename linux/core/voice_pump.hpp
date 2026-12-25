// SPDX-License-Identifier: GPL-3.0-or-later
// One 20 ms turn of voice on Linux: a microphone frame (when there is one) into the Core, the Core's mix out to the
// speakers. No devices here, so a test can drive it with fakes.
#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>

#include "voice.h"

namespace voice {

struct Sink {
    std::function<size_t()> queued;                         // samples (interleaved floats) waiting to be played
    std::function<void(const float *, size_t)> write;       // interleaved stereo floats
};

constexpr size_t kMaxQueuedSamples = 20 * kFrame * 2;  // 400 ms: past this the speakers are far behind and a frame is dropped

// mic: a 20 ms mono frame, or null when there is no microphone this turn. Returns false when the frame for the
// speakers was dropped because they were already far behind.
inline bool pump(Core &core, const int16_t *mic, uint64_t now, const Sink &sink) {
    if (mic) core.capture(mic, now);
    int16_t stereo[kFrame * 2];
    core.mix(stereo, now);
    if (sink.queued() > kMaxQueuedSamples) return false;
    float out[kFrame * 2];
    for (int i = 0; i < kFrame * 2; ++i) out[i] = stereo[i] / 32768.0f;
    sink.write(out, kFrame * 2);
    return true;
}

}  // namespace voice
