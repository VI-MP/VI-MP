// SPDX-License-Identifier: GPL-3.0-or-later
#include "voice_pump.hpp"

#include <cmath>
#include <cstdio>
#include <vector>

namespace {
int g_failed = 0;
#define CHECK(c)                                          \
    do {                                                  \
        if (c) std::printf("ok    %s\n", #c);             \
        else { std::printf("FAIL  %s\n", #c); g_failed = 1; } \
    } while (0)
}  // namespace

int main() {
    voice::Core core;
    size_t queued = 0;
    std::vector<float> got;
    int sent = 0;
    core.send = [&](const std::vector<uint8_t> &) { ++sent; };
    voice::Sink sink{[&] { return queued; }, [&](const float *s, size_t n) { got.insert(got.end(), s, s + n); queued += n; }};

    int16_t mic[voice::kFrame];
    for (int i = 0; i < voice::kFrame; ++i) mic[i] = static_cast<int16_t>(9000 * std::sin(i * 0.2));
    core.transmitFor(0, 1u << 30);
    CHECK(voice::pump(core, mic, 1000, sink));
    CHECK(sent == 1 && got.size() == voice::kFrame * 2);
    CHECK(voice::pump(core, nullptr, 1020, sink));
    CHECK(sent == 1);

    core.monitor = true;
    got.clear();
    voice::pump(core, mic, 1040, sink);
    float peak = 0;
    for (float f : got) peak = std::fmax(peak, std::fabs(f));
    CHECK(peak > 0.1f && peak <= 1.0f);

    queued = voice::kMaxQueuedSamples + 1;
    got.clear();
    CHECK(!voice::pump(core, mic, 1060, sink) && got.empty());
    queued = voice::kMaxQueuedSamples;
    CHECK(voice::pump(core, mic, 1080, sink) && got.size() == voice::kFrame * 2);

    std::printf(g_failed ? "FAILED\n" : "voice pump unit OK\n");
    return g_failed;
}
