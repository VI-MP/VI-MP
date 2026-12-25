// SPDX-License-Identifier: GPL-3.0-or-later
// The devices voice chat uses on Linux (the Windows ones are in client/voice.cpp). Speakers are PengVIn's: one stereo
// stream of the host's audio table, so whatever sound system the host plays through carries it. The microphone is
// not in the host's API, so it is read here: the PulseAudio API (also served by PipeWire's pulse server) first, ALSA
// second, both loaded when needed, so a machine without either only loses the microphone.
#include <windows.h>
#include <vhshim.h>

#include "voice.h"
#include "voice_linux.hpp"
#include "voice_pump.hpp"

#include <dlfcn.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <thread>

namespace voice {
namespace {

pengvin_audio_api_t g_audio{};
bool g_haveAudio = false;

struct Capture {
    virtual ~Capture() = default;
    virtual std::string name() const = 0;
    virtual bool read(int16_t *frame) = 0;  // kFrame mono samples at 48 kHz, waits for them
};

struct PaSampleSpec {
    int format;
    uint32_t rate;
    uint8_t channels;
};
struct PaBufferAttr {
    uint32_t maxlength, tlength, prebuf, minreq, fragsize;
};

class PulseCapture : public Capture {
public:
    ~PulseCapture() override {
        if (s_ && free_) free_(s_);
        if (lib_) dlclose(lib_);
    }
    bool open(const std::string &device, std::string &why) {
        lib_ = dlopen("libpulse-simple.so.0", RTLD_NOW | RTLD_LOCAL);
        if (!lib_) {
            why = "no libpulse-simple";
            return false;
        }
        auto create = reinterpret_cast<void *(*)(const char *, const char *, int, const char *, const char *, const PaSampleSpec *,
                                                const void *, const PaBufferAttr *, int *)>(dlsym(lib_, "pa_simple_new"));
        read_ = reinterpret_cast<int (*)(void *, void *, size_t, int *)>(dlsym(lib_, "pa_simple_read"));
        free_ = reinterpret_cast<void (*)(void *)>(dlsym(lib_, "pa_simple_free"));
        if (!create || !read_ || !free_) {
            why = "libpulse-simple lacks pa_simple_*";
            return false;
        }
        const PaSampleSpec spec{3 /* PA_SAMPLE_S16LE */, kRate, 1};
        const PaBufferAttr attr{~0u, ~0u, ~0u, ~0u, kFrame * 2};
        int err = 0;
        s_ = create(nullptr, "VI:MP", 2 /* PA_STREAM_RECORD */, device.empty() ? nullptr : device.c_str(), "voice", &spec, nullptr, &attr,
                    &err);
        if (!s_) {
            why = "the sound server refused the microphone (pulse error " + std::to_string(err) + ")";
            return false;
        }
        name_ = device.empty() ? "default (PulseAudio or PipeWire)" : device;
        return true;
    }
    std::string name() const override { return name_; }
    bool read(int16_t *frame) override {
        int err = 0;
        return read_(s_, frame, kFrame * 2, &err) >= 0;
    }

private:
    void *lib_ = nullptr, *s_ = nullptr;
    int (*read_)(void *, void *, size_t, int *) = nullptr;
    void (*free_)(void *) = nullptr;
    std::string name_;
};

class AlsaCapture : public Capture {
public:
    ~AlsaCapture() override {
        if (pcm_ && close_) close_(pcm_);
        if (lib_) dlclose(lib_);
    }
    bool open(std::string &why) {
        lib_ = dlopen("libasound.so.2", RTLD_NOW | RTLD_LOCAL);
        if (!lib_) {
            why = "no libasound";
            return false;
        }
        auto openFn = reinterpret_cast<int (*)(void **, const char *, int, int)>(dlsym(lib_, "snd_pcm_open"));
        auto params = reinterpret_cast<int (*)(void *, int, int, unsigned, unsigned, int, unsigned)>(dlsym(lib_, "snd_pcm_set_params"));
        readi_ = reinterpret_cast<long (*)(void *, void *, unsigned long)>(dlsym(lib_, "snd_pcm_readi"));
        recover_ = reinterpret_cast<int (*)(void *, int, int)>(dlsym(lib_, "snd_pcm_recover"));
        close_ = reinterpret_cast<int (*)(void *)>(dlsym(lib_, "snd_pcm_close"));
        if (!openFn || !params || !readi_ || !recover_ || !close_) {
            why = "libasound lacks snd_pcm_*";
            return false;
        }
        if (openFn(&pcm_, "default", 1 /* SND_PCM_STREAM_CAPTURE */, 0) < 0) {
            pcm_ = nullptr;
            why = "ALSA could not open its default capture device";
            return false;
        }
        if (params(pcm_, 2 /* S16_LE */, 3 /* RW_INTERLEAVED */, 1, kRate, 1, 100000) < 0) {
            why = "ALSA's default capture device would not take 48 kHz mono";
            return false;
        }
        return true;
    }
    std::string name() const override { return "default (ALSA)"; }
    bool read(int16_t *frame) override {
        int got = 0;
        while (got < kFrame) {
            long n = readi_(pcm_, frame + got, static_cast<unsigned long>(kFrame - got));
            if (n < 0) {
                if (recover_(pcm_, static_cast<int>(n), 1) < 0) return false;
                continue;
            }
            got += static_cast<int>(n);
        }
        return true;
    }

private:
    void *lib_ = nullptr, *pcm_ = nullptr;
    long (*readi_)(void *, void *, unsigned long) = nullptr;
    int (*recover_)(void *, int, int) = nullptr;
    int (*close_)(void *) = nullptr;
};

std::unique_ptr<Capture> openCapture(const std::string &device, void (*log)(const char *)) {
    const char *forced = std::getenv("VIMP_VOICE_BACKEND");
    const std::string want = forced ? forced : "auto";
    std::string whyPulse = "skipped", whyAlsa = "skipped";
    if (want == "auto" || want == "pulse") {
        auto p = std::make_unique<PulseCapture>();
        if (p->open(device, whyPulse)) return p;
    }
    if (want == "auto" || want == "alsa") {
        auto a = std::make_unique<AlsaCapture>();
        if (a->open(whyAlsa)) return a;
    }
    char line[400];
    std::snprintf(line, sizeof line, "voice: no microphone backend worked (PulseAudio: %s; ALSA: %s): you can hear, not talk", whyPulse.c_str(),
                  whyAlsa.c_str());
    log(line);
    return nullptr;
}

std::thread g_thread;
std::atomic<bool> g_run{false};
Core *g_core = nullptr;
void (*g_log)(const char *) = nullptr;

// The microphone has its own thread: its reads come in the sound server's chunks, not in 20 ms steps, and the
// speakers must not follow that.
void micLoop(Core *core, Capture *mic, void (*log)(const char *)) {
    int16_t frame[kFrame];
    while (g_run.load()) {
        if (!mic->read(frame)) {
            log("voice: the microphone stopped answering: you can hear, not talk");
            core->micState = -1;
            return;
        }
        core->capture(frame, GetTickCount64());
    }
}

void loop(Core *core, void (*log)(const char *)) {
    const std::string inId = core->deviceIds().first;
    const bool fake = core->fakeMic.load();
    std::unique_ptr<Capture> mic = fake ? nullptr : openCapture(inId, log);
    const uint32_t stream = g_audio.stream_open(g_audio.ctx, kRate, 2, 1.0f);
    {
        const std::string name = mic ? mic->name() : (fake ? "test tone" : "");
        std::lock_guard<std::mutex> lk(core->devMu);
        core->micName = name;
        core->speakerName = stream ? "PengVIn" : "";
    }
    core->micState = (mic || fake) ? 1 : -1;
    core->speakerState = stream ? 1 : -1;
    if (!stream) {
        log("voice: PengVIn gave no audio stream: voice is off");
        g_run = false;
        return;
    }
    char line[300];
    std::snprintf(line, sizeof line, "voice: devices open (48 kHz, 20 ms frames): microphone \"%s\", speakers \"PengVIn\"",
                  mic ? mic->name().c_str() : (fake ? "test tone" : "none"));
    log(line);

    size_t qMin = ~size_t(0), qMax = 0, qNow = 0;
    uint32_t wrote = 0, refused = 0, dropped = 0;
    Sink sink{[&] {
                  qNow = g_audio.stream_queued(g_audio.ctx, stream);
                  qMin = std::min(qMin, qNow);
                  qMax = std::max(qMax, qNow);
                  return qNow;
              },
              [&](const float *s, size_t n) {
                  ++wrote;
                  if (g_audio.stream_write(g_audio.ctx, stream, s, n) < n) ++refused;
              }};
    {
        float silence[kFrame * 2] = {};
        for (int i = 0; i < 3; ++i) g_audio.stream_write(g_audio.ctx, stream, silence, kFrame * 2);
    }
    std::thread micThread;
    if (mic) micThread = std::thread(micLoop, core, mic.get(), log);

    uint32_t fakeT = 0;
    uint64_t statAt = GetTickCount64();
    auto next = std::chrono::steady_clock::now();
    int16_t frame[kFrame];
    while (g_run.load()) {
        next += std::chrono::milliseconds(20);
        std::this_thread::sleep_until(next);
        const uint64_t now = GetTickCount64();
        const int16_t *use = nullptr;
        if (fake) {
            for (int i = 0; i < kFrame; ++i, ++fakeT) {
                const float t = static_cast<float>(fakeT) / kRate;
                const float pitch = (fakeT / (kRate * 2 / 5)) % 2 ? 330.f : 220.f;
                const float env = std::fabs(std::sin(3.14159265f * 3.f * t));
                frame[i] = static_cast<int16_t>(9000.f * env * std::sin(6.2831853f * pitch * t));
            }
            use = frame;
        }
        if (!pump(*core, use, now, sink)) ++dropped;
        if (now - statAt >= 10000) {
            statAt = now;
            std::snprintf(line, sizeof line, "voice: speakers: queue %zu to %zu (now %zu), wrote %u frames, %u short writes, %u dropped",
                          qMin == ~size_t(0) ? 0 : qMin, qMax, qNow, wrote, refused, dropped);
            log(line);
            qMin = ~size_t(0);
            qMax = 0;
        }
    }
    if (micThread.joinable()) micThread.join();
    g_audio.stream_close(g_audio.ctx, stream);
}

std::string run(const char *cmd) {
    std::string out;
    FILE *p = popen(cmd, "r");
    if (!p) return out;
    char buf[512];
    while (std::fgets(buf, sizeof buf, p)) out += buf;
    pclose(p);
    return out;
}

}  // namespace

void voiceLinuxConfigure(const pengvin_audio_api_t &audio, bool present) {
    g_audio = audio;
    g_haveAudio = present && audio.stream_open && audio.stream_write && audio.stream_queued && audio.stream_close;
}

std::vector<Device> devices(bool microphones) {
    std::vector<Device> list;
    if (!microphones) return list;
    std::string def = run("pactl get-default-source 2>/dev/null");
    while (!def.empty() && (def.back() == '\n' || def.back() == '\r')) def.pop_back();
    const std::string all = run("pactl list sources 2>/dev/null");
    Device cur;
    size_t pos = 0;
    while (pos < all.size()) {
        size_t eol = all.find('\n', pos);
        if (eol == std::string::npos) eol = all.size();
        std::string l = all.substr(pos, eol - pos);
        pos = eol + 1;
        const size_t a = l.find_first_not_of(" \t");
        if (a == std::string::npos) continue;
        l = l.substr(a);
        if (l.rfind("Name: ", 0) == 0) {
            if (!cur.id.empty() && cur.id.find(".monitor") == std::string::npos) list.push_back(cur);
            cur = Device{};
            cur.id = l.substr(6);
            cur.name = cur.id;
            cur.isDefault = cur.id == def;
        } else if (l.rfind("Description: ", 0) == 0 && !cur.id.empty()) {
            cur.name = l.substr(13);
        }
    }
    if (!cur.id.empty() && cur.id.find(".monitor") == std::string::npos) list.push_back(cur);
    for (size_t i = 0; i < list.size(); ++i)
        if (list[i].isDefault && i) std::swap(list[0], list[i]);
    return list;
}

bool startDevices(Core &core, void (*log)(const char *)) {
    if (!g_haveAudio) {
        log("voice: this PengVIn has no audio streams: voice is off");
        return false;
    }
    if (g_run.exchange(true)) return true;
    g_core = &core;
    g_log = log;
    g_thread = std::thread(loop, &core, log);
    return true;
}

void stopDevices() {
    if (!g_run.exchange(false) && !g_thread.joinable()) return;
    if (g_thread.joinable()) g_thread.join();
}

void restartDevices() {
    if (!g_core) return;
    stopDevices();
    startDevices(*g_core, g_log);
}

}  // namespace voice
