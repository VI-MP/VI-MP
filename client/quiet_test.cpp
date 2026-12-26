// quiet_test: quiet.h (no sound of this process while the loading screen shows). Plays a very low tone on the default
// device and reads this process's own level from Windows. Without a sound device there is nothing to check.
#include "quiet.h"

#include <audiopolicy.h>
#include <endpointvolume.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

static int g_fail = 0;
static void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++g_fail;
    }
}

struct Tone {
    IAudioClient* client = nullptr;
    IAudioRenderClient* render = nullptr;
    IAudioMeterInformation* meter = nullptr;
    WAVEFORMATEX* format = nullptr;
    UINT32 size = 0;
    double phase = 0;
};

static bool open(Tone& t) {
    IMMDeviceEnumerator* all = nullptr;
    IMMDevice* device = nullptr;
    IAudioSessionControl* session = nullptr;
    return SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&all))) &&
           SUCCEEDED(all->GetDefaultAudioEndpoint(eRender, eConsole, &device)) &&
           SUCCEEDED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&t.client))) &&
           SUCCEEDED(t.client->GetMixFormat(&t.format)) && t.format->wBitsPerSample == 32 &&
           SUCCEEDED(t.client->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, 2000000, 0, t.format, nullptr)) &&
           SUCCEEDED(t.client->GetBufferSize(&t.size)) &&
           SUCCEEDED(t.client->GetService(__uuidof(IAudioRenderClient), reinterpret_cast<void**>(&t.render))) &&
           SUCCEEDED(t.client->GetService(__uuidof(IAudioSessionControl), reinterpret_cast<void**>(&session))) &&
           SUCCEEDED(session->QueryInterface(__uuidof(IAudioMeterInformation), reinterpret_cast<void**>(&t.meter))) &&
           SUCCEEDED(t.client->Start());
}

// Plays for `ms` and gives the loudest level of its second half (the first still holds what was queued before).
static float play(Tone& t, int ms) {
    float loudest = 0;
    for (int at = 0; at < ms; at += 10) {
        UINT32 queued = 0;
        BYTE* out = nullptr;
        t.client->GetCurrentPadding(&queued);
        const UINT32 n = t.size - queued;
        if (n && SUCCEEDED(t.render->GetBuffer(n, &out))) {
            auto* f = reinterpret_cast<float*>(out);
            for (UINT32 i = 0; i < n; ++i, t.phase += 440.0 * 6.283185307 / t.format->nSamplesPerSec)
                for (int c = 0; c < t.format->nChannels; ++c) *f++ = static_cast<float>(std::sin(t.phase) * 0.002);
            t.render->ReleaseBuffer(n, 0);
        }
        float peak = 0;
        if (at > ms / 2 && SUCCEEDED(t.meter->GetPeakValue(&peak)) && peak > loudest) loudest = peak;
        Sleep(10);
    }
    return loudest;
}

// How much of our tone the device plays, whatever else is heard on it: Windows' loopback of the device, at the tone's
// frequency alone. (A spatial stream shows no level in its session.)
constexpr double kHz = 19000;  // next to nothing of a game or of music is up there, and nobody hears it
struct Ear {
    IAudioClient* client = nullptr;
    IAudioCaptureClient* capture = nullptr;
    WAVEFORMATEX* format = nullptr;
    double re = 0, im = 0;
    uint64_t n = 0;

    bool open(IMMDevice* device) {
        return SUCCEEDED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client))) &&
               SUCCEEDED(client->GetMixFormat(&format)) && format->wBitsPerSample == 32 &&
               SUCCEEDED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 2000000, 0, format, nullptr)) &&
               SUCCEEDED(client->GetService(__uuidof(IAudioCaptureClient), reinterpret_cast<void**>(&capture))) &&
               SUCCEEDED(client->Start());
    }
    void listen() {
        BYTE* data = nullptr;
        UINT32 frames = 0;
        DWORD flags = 0;
        while (capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr) == S_OK) {
            const float* f = reinterpret_cast<const float*>(data);
            for (UINT32 i = 0; i < frames; ++i, ++n) {
                const double v = flags & AUDCLNT_BUFFERFLAGS_SILENT ? 0 : f[i * format->nChannels];
                const double at = static_cast<double>(n) * kHz * 6.283185307179586 / format->nSamplesPerSec;
                re += v * std::cos(at);
                im += v * std::sin(at);
            }
            capture->ReleaseBuffer(frames);
        }
    }
    void clear() { re = im = 0, n = 0; }
    float level() const { return n ? static_cast<float>(2 * std::sqrt(re * re + im * im) / static_cast<double>(n)) : 0; }
};

// The same tone through ISpatialAudioClient, as the game plays: one object of the bed.
struct Spatial {
    ISpatialAudioClient* client = nullptr;
    ISpatialAudioObjectRenderStream* stream = nullptr;
    ISpatialAudioObject* object = nullptr;
    HANDLE event = nullptr;
    WAVEFORMATEX* format = nullptr;
    Ear ear;
    double phase = 0;
};

static bool openSpatial(Spatial& s) {
    IMMDeviceEnumerator* all = nullptr;
    IMMDevice* device = nullptr;
    IAudioFormatEnumerator* formats = nullptr;
    s.event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&all))) ||
        FAILED(all->GetDefaultAudioEndpoint(eRender, eConsole, &device)) ||
        !s.ear.open(device) ||
        FAILED(device->Activate(__uuidof(ISpatialAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&s.client))) ||
        FAILED(s.client->GetSupportedAudioObjectFormatEnumerator(&formats)) || FAILED(formats->GetFormat(0, &s.format)))
        return false;
    SpatialAudioObjectRenderStreamActivationParams p{};
    p.ObjectFormat = s.format;
    p.StaticObjectTypeMask = AudioObjectType_FrontLeft;
    p.Category = AudioCategory_GameEffects;
    p.EventHandle = s.event;
    PROPVARIANT v;
    PropVariantInit(&v);
    v.vt = VT_BLOB;
    v.blob.cbSize = sizeof p;
    v.blob.pBlobData = reinterpret_cast<BYTE*>(&p);
    return SUCCEEDED(s.client->ActivateSpatialAudioStream(&v, __uuidof(ISpatialAudioObjectRenderStream), reinterpret_cast<void**>(&s.stream))) &&
           SUCCEEDED(s.stream->Start());
}

static float playSpatial(Spatial& s, int passes) {
    for (int i = 0; i < passes; ++i) {
        if (WaitForSingleObject(s.event, 200) != WAIT_OBJECT_0) break;
        UINT32 dynamic = 0, frames = 0, bytes = 0;
        BYTE* out = nullptr;
        if (FAILED(s.stream->BeginUpdatingAudioObjects(&dynamic, &frames))) break;
        if (!s.object) s.stream->ActivateSpatialAudioObject(AudioObjectType_FrontLeft, &s.object);
        if (s.object && SUCCEEDED(s.object->GetBuffer(&out, &bytes)))
            for (UINT32 f = 0; f < bytes / 4; ++f, s.phase += kHz * 6.283185307 / s.format->nSamplesPerSec)
                reinterpret_cast<float*>(out)[f] = static_cast<float>(std::sin(s.phase) * 0.01);
        s.stream->EndUpdatingAudioObjects();
        s.ear.listen();
        if (i < passes / 2) s.ear.clear();
    }
    return s.ear.level();
}

int main() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    Tone t;
    if (!open(t)) {
        std::printf("quiet_test: no usable sound device, nothing checked\n");
        return 0;
    }
    check(!quiet::off(), "off before on does nothing");
    const float before = play(t, 800);
    quiet::Ways w = quiet::on();
    check(w.plain, "it goes on");
    const float during = play(t, 800);
    check(quiet::off() && quiet::g_plain > 0, "buffers were silenced");
    const float after = play(t, 800);
    std::printf("plain: before %.5f, quiet %.5f, after %.5f\n", before, during, after);
    check(before > 0, "the tone is heard");
    // Not zero: some sound drivers add a trace of their own to silence (6e-10 on a Realtek).
    check(during < before / 1000, "nothing is heard while it is on");
    check(after > 0, "the tone is heard again");
    t.client->Stop();
    Spatial s;
    if (!openSpatial(s)) {
        std::printf("spatial: not on this device, not checked\n");
    } else {
        const float sBefore = playSpatial(s, 120);
        w = quiet::on();
        check(w.spatial, "it goes on for spatial streams");
        const float sDuring = playSpatial(s, 120);
        check(quiet::off() && quiet::g_spatial > 0, "spatial buffers were silenced");
        const float sAfter = playSpatial(s, 120);
        std::printf("spatial: before %.5f, quiet %.5f, after %.5f\n", sBefore, sDuring, sAfter);
        check(sBefore > 0.0005f, "the spatial tone is heard");
        check(sDuring < sBefore / 20, "no spatial tone while it is on");
        check(sAfter > sBefore / 2, "the spatial tone is heard again");
    }
    std::printf(g_fail ? "quiet_test: %d failed\n" : "quiet_test: all checks passed\n", g_fail);
    return g_fail != 0;
}
