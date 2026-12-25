// SPDX-License-Identifier: GPL-3.0-or-later
// voice::Core on Linux with no devices and no server: one Core's captured tone is handed to another the way
// the server's VOICE_FROM would, and the second Core's mix is read back.
#include "voice.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {
int g_failed = 0;
#define CHECK(c)                                          \
    do {                                                  \
        if (c) std::printf("ok    %s\n", #c);             \
        else { std::printf("FAIL  %s\n", #c); g_failed = 1; } \
    } while (0)

uint16_t rd16(const std::vector<uint8_t> &b, size_t i) { return static_cast<uint16_t>(b[i] | (b[i + 1] << 8)); }

struct Sent {
    std::vector<std::vector<uint8_t>> packets;
};

double phase = 0;
void tone(int16_t *f, double amp) {
    for (int i = 0; i < voice::kFrame; ++i) {
        f[i] = static_cast<int16_t>(amp * std::sin(phase));
        phase += 2 * M_PI * 440.0 / voice::kRate;
    }
}

// Packet: 'V','M',kVoice, seq16, flags, range32, nc, nc*4, np, np*2, len, data.
bool deliver(voice::Core &to, const std::vector<uint8_t> &p, uint16_t from, uint64_t now) {
    if (p.size() < 14 || p[0] != 'V' || p[1] != 'M' || p[2] != voice::kVoice) return false;
    float range;
    std::memcpy(&range, &p[6], 4);
    size_t i = 10;
    const size_t nc = p[i++];
    i += nc * 4;
    const size_t np = p[i++];
    i += np * 2;
    const size_t len = p[i++];
    if (i + len != p.size()) return false;
    to.onFrom(from, rd16(p, 3), range, &p[i], len, now);
    return true;
}

double crossingsPerSecond(const std::vector<int16_t> &left, double seconds) {
    int n = 0;
    for (size_t i = 1; i < left.size(); ++i)
        if ((left[i - 1] < 0) != (left[i] < 0)) ++n;
    return n / 2.0 / seconds;
}

// A talks `frames` x 20 ms, losing every `lossEvery`th packet (0: none); B's left channel is read back.
double run(voice::Core &a, voice::Core &b, int frames, int lossEvery, Sent *sent = nullptr) {
    std::vector<int16_t> heard;
    int16_t in[voice::kFrame], out[voice::kFrame * 2];
    uint64_t now = 1000;
    int count = 0;
    std::vector<std::vector<uint8_t>> pending;
    a.send = [&](const std::vector<uint8_t> &p) {
        if (sent) sent->packets.push_back(p);
        pending.push_back(p);
    };
    for (int f = 0; f < frames + 15; ++f) {
        now += 20;
        if (f < frames) {
            tone(in, 9000);
            a.capture(in, now);
        }
        for (auto &p : pending)
            if (!(lossEvery && ++count % lossEvery == 0)) deliver(b, p, 7, now);
        pending.clear();
        b.mix(out, now);
        if (f >= 15)
            for (int i = 0; i < voice::kFrame; ++i) heard.push_back(out[i * 2]);
    }
    return crossingsPerSecond(heard, heard.size() / static_cast<double>(voice::kRate));
}
}  // namespace

int main() {
    {
        voice::Core a, b;
        Sent sent;
        a.transmitFor(0, 1u << 30);
        double hz = run(a, b, 100, 0, &sent);
        CHECK(hz > 380 && hz < 500);
        CHECK(a.framesSent.load() == 100);
        CHECK(!sent.packets.empty() && sent.packets[0][2] == voice::kVoice && sent.packets[0][5] == voice::kProximity);
        CHECK(rd16(sent.packets[1], 3) == static_cast<uint16_t>(rd16(sent.packets[0], 3) + 1));
        CHECK(b.framesPlayed.load() > 50);
    }
    {
        voice::Core a, b;
        a.transmitFor(0, 1u << 30);
        double hz = run(a, b, 150, 5);
        CHECK(hz > 300 && hz < 520);
    }
    {
        voice::Core a, b;
        Sent sent;
        run(a, b, 50, 0, &sent);
        CHECK(sent.packets.empty());
    }
    {
        voice::Core a, b;
        Sent sent;
        a.transmitFor(0, 1u << 30);
        a.muted = true;
        run(a, b, 50, 0, &sent);
        CHECK(sent.packets.empty());
    }
    {
        voice::Core a, b;
        Sent sent;
        a.openMic = true;
        a.vadLevel = 0.05f;
        run(a, b, 50, 0, &sent);
        CHECK(sent.packets.size() > 40);
        voice::Core quiet, other;
        Sent none;
        int16_t in[voice::kFrame] = {};
        quiet.openMic = true;
        quiet.send = [&](const std::vector<uint8_t> &p) { none.packets.push_back(p); };
        for (int f = 0; f < 50; ++f) quiet.capture(in, 1000 + 20 * f);
        CHECK(none.packets.empty() && quiet.micLevel.load() == 0.f);
    }
    {
        voice::Core a;
        a.monitor = true;
        int16_t in[voice::kFrame], out[voice::kFrame * 2];
        tone(in, 9000);
        a.capture(in, 1000);
        a.mix(out, 1020);
        int loud = 0;
        for (int i = 0; i < voice::kFrame * 2; ++i) loud += out[i] > 1000 || out[i] < -1000;
        CHECK(loud > 100);
    }
    std::printf(g_failed ? "FAILED\n" : "voice core unit OK\n");
    return g_failed;
}
