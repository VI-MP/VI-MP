// The game's sound while the loading screen stands over the game's own start and loading screens (early.h): this process
// plays nothing. The page window is a process of its own, so a loading screen with music is still heard.
//
// Not through Windows' volume mixer: it remembers a program's mute, so a game that crashed while loading would stay
// silent at its next start. What this process hands to Windows is emptied instead, and the game's own sound engine runs
// on as it would. Two ways out:
// - ISpatialAudioClient, the game's own: the buffer of every audio object of a pass is noted as the game asks for it
//   (ISpatialAudioObjectBase::GetBuffer) and zeroed as the pass ends (EndUpdatingAudioObjects).
// - IAudioClient, everything else (XAudio2, waveOut): each buffer is marked as silence (ReleaseBuffer).
#pragma once
#include <windows.h>

#include <audioclient.h>
#include <mmdeviceapi.h>
#include <spatialaudioclient.h>

#include <atomic>
#include <cstring>

namespace quiet {

inline std::atomic<bool> g_on{false};
inline std::atomic<long> g_plain{0}, g_spatial{0};  // buffers silenced, by way out

// One method of a COM class of Windows', which all of this process's objects of that class share.
struct Method {
    void** at = nullptr;
    std::atomic<void*> real{nullptr};
    void* ours = nullptr;

    void found(IUnknown* object, int slot, void* fn) {
        at = *reinterpret_cast<void***>(object) + slot;
        ours = fn;
        real.store(*at, std::memory_order_release);
    }
    bool point(void* fn) {
        DWORD old = 0;
        if (!at || !VirtualProtect(at, sizeof *at, PAGE_READWRITE, &old)) return false;
        InterlockedExchangePointer(at, fn);
        VirtualProtect(at, sizeof *at, old, &old);
        return true;
    }
    bool take() { return point(ours); }
    void giveBack() {
        if (at && *at == ours) point(real.load(std::memory_order_acquire));
    }
};
inline Method g_release, g_object, g_end;

inline HRESULT STDMETHODCALLTYPE releaseBuffer(IAudioRenderClient* self, UINT32 frames, DWORD flags) {
    if (g_on.load(std::memory_order_relaxed)) {
        flags |= AUDCLNT_BUFFERFLAGS_SILENT;
        g_plain.fetch_add(1, std::memory_order_relaxed);
    }
    return reinterpret_cast<HRESULT(STDMETHODCALLTYPE*)(IAudioRenderClient*, UINT32, DWORD)>(
        g_release.real.load(std::memory_order_acquire))(self, frames, flags);
}

// A pass runs on one thread of the game: begin, each object's buffer, end. The buffers are Windows' until the end.
struct Pass {
    struct { BYTE* data; UINT32 bytes; } buffers[512];
    int n;
};
inline thread_local Pass t_pass;

inline HRESULT STDMETHODCALLTYPE objectBuffer(ISpatialAudioObjectBase* self, BYTE** data, UINT32* bytes) {
    const HRESULT hr = reinterpret_cast<HRESULT(STDMETHODCALLTYPE*)(ISpatialAudioObjectBase*, BYTE**, UINT32*)>(
        g_object.real.load(std::memory_order_acquire))(self, data, bytes);
    if (SUCCEEDED(hr) && g_on.load(std::memory_order_relaxed) && t_pass.n < static_cast<int>(ARRAYSIZE(t_pass.buffers)))
        t_pass.buffers[t_pass.n++] = {*data, *bytes};
    return hr;
}

inline HRESULT STDMETHODCALLTYPE endUpdating(ISpatialAudioObjectRenderStreamBase* self) {
    if (g_on.load(std::memory_order_relaxed)) {
        for (int i = 0; i < t_pass.n; ++i) std::memset(t_pass.buffers[i].data, 0, t_pass.buffers[i].bytes);
        g_spatial.fetch_add(t_pass.n, std::memory_order_relaxed);
    }
    t_pass.n = 0;
    return reinterpret_cast<HRESULT(STDMETHODCALLTYPE*)(ISpatialAudioObjectRenderStreamBase*)>(
        g_end.real.load(std::memory_order_acquire))(self);
}

template <class T>
void drop(T*& p) {
    if (p) p->Release();
    p = nullptr;
}

// The classes, from streams of our own that play nothing.
inline void findPlain(IMMDevice* device) {
    IAudioClient* client = nullptr;
    IAudioRenderClient* render = nullptr;
    WAVEFORMATEX* format = nullptr;
    if (SUCCEEDED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client))) &&
        SUCCEEDED(client->GetMixFormat(&format)) &&
        SUCCEEDED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, 1000000, 0, format, nullptr)) &&
        SUCCEEDED(client->GetService(__uuidof(IAudioRenderClient), reinterpret_cast<void**>(&render))))
        g_release.found(render, 4, reinterpret_cast<void*>(&releaseBuffer));  // IUnknown's three, GetBuffer, ReleaseBuffer
    drop(render);
    if (format) CoTaskMemFree(format);
    drop(client);
}

inline void findSpatial(IMMDevice* device) {
    ISpatialAudioClient* client = nullptr;
    IAudioFormatEnumerator* formats = nullptr;
    ISpatialAudioObjectRenderStream* stream = nullptr;
    ISpatialAudioObject* object = nullptr;
    WAVEFORMATEX* format = nullptr;  // the enumerator's own
    HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (SUCCEEDED(device->Activate(__uuidof(ISpatialAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client))) &&
        SUCCEEDED(client->GetSupportedAudioObjectFormatEnumerator(&formats)) && SUCCEEDED(formats->GetFormat(0, &format))) {
        SpatialAudioObjectRenderStreamActivationParams p{};
        p.ObjectFormat = format;
        p.StaticObjectTypeMask = AudioObjectType_FrontLeft;
        p.Category = AudioCategory_GameEffects;
        p.EventHandle = event;
        PROPVARIANT v;
        PropVariantInit(&v);
        v.vt = VT_BLOB;
        v.blob.cbSize = sizeof p;
        v.blob.pBlobData = reinterpret_cast<BYTE*>(&p);
        UINT32 dynamic = 0, frames = 0;
        if (SUCCEEDED(client->ActivateSpatialAudioStream(&v, __uuidof(ISpatialAudioObjectRenderStream), reinterpret_cast<void**>(&stream))) &&
            SUCCEEDED(stream->Start())) {
            WaitForSingleObject(event, 200);
            if (SUCCEEDED(stream->BeginUpdatingAudioObjects(&dynamic, &frames))) {
                if (SUCCEEDED(stream->ActivateSpatialAudioObject(AudioObjectType_FrontLeft, &object))) {
                    g_object.found(object, 3, reinterpret_cast<void*>(&objectBuffer));  // IUnknown's three, GetBuffer
                    // IUnknown's three, GetAvailableDynamicObjectCount, GetService, Start, Stop, Reset, Begin, End
                    g_end.found(stream, 9, reinterpret_cast<void*>(&endUpdating));
                }
                stream->EndUpdatingAudioObjects();
            }
            stream->Stop();
        }
    }
    drop(object);
    drop(stream);
    drop(formats);
    drop(client);
    if (event) CloseHandle(event);
}

inline void find() {
    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IMMDeviceEnumerator* all = nullptr;
    IMMDevice* device = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                                   reinterpret_cast<void**>(&all))) &&
        SUCCEEDED(all->GetDefaultAudioEndpoint(eRender, eConsole, &device))) {
        findPlain(device);
        findSpatial(device);
    }
    drop(device);
    drop(all);
    if (SUCCEEDED(co)) CoUninitialize();
}

// What is silent now: neither (no sound device), one of the two ways out, or both.
struct Ways {
    bool plain = false, spatial = false;
};

inline Ways on() {
    if (!g_release.at && !g_object.at) find();
    Ways w;
    g_on.store(true, std::memory_order_relaxed);
    w.plain = g_release.take();
    w.spatial = g_object.take() && g_end.take();
    return w;
}

// The sound is back; false when it was not off. Takes no lock and allocates nothing (DllMain calls it too).
inline bool off() {
    if (!g_on.exchange(false, std::memory_order_relaxed)) return false;
    g_release.giveBack();
    g_object.giveBack();
    g_end.giveBack();
    return true;
}

}  // namespace quiet
