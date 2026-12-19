// vimp_dswap.cpp: the `.dswap` files of a server's stream folder (dswap.h), answered at the game's own DirectStorage
// reads, inside vimp_stream.dll (loaded from the game layer's mods folder before the game reads its first file).
//
// The game asks for its DirectStorage factory through its import of DStorageGetFactory. That import's slot is hooked
// (an RVA of build 1.0.2.1, checked first, once the layer has bound it: docs/ENGINE-ADDRESSES.md), and on the game's
// own first call the factory's
// OpenFile and CreateQueue are hooked, then its first queue's EnqueueRequest (the game's queues share one vtable).
// OpenFile says which file object is which archive. A request whose archive, offset, stored size, size and options
// are a `.dswap` file's is copied, pointed at that file's block in memory (DirectStorage's memory source, no
// compression) and given to the queue in place of the game's; every other request goes on untouched. Nothing is
// called on the game's behalf, and nothing on disk changes. The blocks stay in memory while the game runs.
//
// The technique (the factory and queue vtable slots, the request's layout and its memory source) is VISE's
// vise-textures (MIT, letilav0/VISE, THIRD_PARTY.md); the code is ours. docs/ENGINE-ADDRESSES.md, "DirectStorage".
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "dswap.h"
#include "vimp_dswap.h"

namespace vimp_dswap {
namespace {

// A DirectStorage request as the game's layer takes it (the Xbox API, 0x48 bytes).
struct Request {
    uint64_t options;
    void* destination;
    uint64_t pageOffset;
    uint32_t destinationSize;
    uint32_t pad0;
    const void* source;  // the file object, or the bytes with the memory source
    uint64_t offset;
    uint32_t sourceSize;
    uint32_t intermediateSize;
    uint64_t tag;
    const char* name;
};
static_assert(sizeof(Request) == 0x48, "DirectStorage request layout");

constexpr int kOpenFileSlot = 4;
constexpr int kCreateQueueSlot = 10;
constexpr int kEnqueueSlot = 3;

using GetFactoryFn = HRESULT (*)(const GUID*, void**);
using OpenFileFn = HRESULT (*)(void*, const wchar_t*, const GUID*, void**);
using CreateQueueFn = HRESULT (*)(void*, const void*, const GUID*, void**);
using EnqueueFn = void (*)(void*, const Request*);

struct Taken {
    dswap::Block block;
    std::vector<uint8_t> bytes;  // the whole file; the block is at block.dataAt
    std::filesystem::path path;
    std::string name;
    std::atomic<int> served{0};
};

// Published once the files are read (the import hook goes in first); never changed after. Until then every read goes on.
std::atomic<std::vector<std::unique_ptr<Taken>>*> g_taken{nullptr};
// Every .dswap file found at start, taken or refused, for a live change of the server's files.
std::vector<std::filesystem::path>* g_found = nullptr;
Log g_log = nullptr;

std::atomic<GetFactoryFn> g_getFactory{nullptr};
std::atomic<OpenFileFn> g_openFile{nullptr};
std::atomic<CreateQueueFn> g_createQueue{nullptr};
std::atomic<EnqueueFn> g_enqueue{nullptr};
std::atomic<bool> g_factoryHooked{false}, g_queueHooked{false};

std::mutex g_filesLock;
std::unordered_map<const void*, std::wstring>* g_files = nullptr;  // file object -> path, archives named by a block

void say(const std::string& s) {
    if (g_log) g_log("stream: data: " + s);
}

bool readable(const void* p, size_t n, bool exec) {
    MEMORY_BASIC_INFORMATION mbi{};
    if (!p || !VirtualQuery(p, &mbi, sizeof mbi) || mbi.State != MEM_COMMIT) return false;
    const DWORD ok = exec ? (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)
                          : (PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE |
                             PAGE_EXECUTE_WRITECOPY);
    if (!(mbi.Protect & ok) || (mbi.Protect & PAGE_GUARD)) return false;
    return static_cast<const char*>(p) + n <= static_cast<const char*>(mbi.BaseAddress) + mbi.RegionSize;
}

bool sehStore(void** slot, void* fn) {
    __try {
        InterlockedExchangePointer(slot, fn);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Writes one pointer slot. Its page's protection is put back only if nobody changed it meanwhile.
bool patchSlot(void** slot, void* fn) {
    DWORD old = 0;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_EXECUTE_READWRITE, &old)) return false;
    const bool ok = sehStore(slot, fn);
    MEMORY_BASIC_INFORMATION mbi{};
    if (old != PAGE_EXECUTE_READWRITE && VirtualQuery(slot, &mbi, sizeof mbi) && mbi.Protect == PAGE_EXECUTE_READWRITE) {
        DWORD ignored = 0;
        VirtualProtect(slot, sizeof(void*), old, &ignored);
    }
    return ok;
}

// The game's own calls are passed on as they are: a fault in them is the game's, as without the hook.

bool sehCopyRequest(const Request* r, Request* out) {
    __try {
        *out = *r;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool namedByABlock(const wchar_t* path) {
    const auto* taken = g_taken.load();
    if (!taken) return false;
    for (const auto& t : *taken)
        if (dswap::namesArchive(path, t->block.archive)) return true;
    return false;
}

HRESULT hkOpenFile(void* factory, const wchar_t* path, const GUID* iid, void** obj) {
    const HRESULT hr = g_openFile.load()(factory, path, iid, obj);
    if (SUCCEEDED(hr) && obj && *obj && path && readable(path, sizeof(wchar_t), false)) {
        try {
            // A file object's address can be used again for another file: the entry follows the latest one.
            const bool named = namedByABlock(path);
            std::lock_guard<std::mutex> l(g_filesLock);
            if (named)
                (*g_files)[*obj] = path;
            else
                g_files->erase(*obj);
        } catch (...) {
        }
    }
    return hr;
}

// The block a request is for, if it is one (copied into `mine`).
Taken* blockFor(const Request* r, Request* mine) {
    const auto* taken = g_taken.load();
    if (!taken || !r || !sehCopyRequest(r, mine) || (mine->options & dswap::kMemorySource)) return nullptr;
    for (const auto& t : *taken) {
        const auto& b = t->block;
        if (mine->offset != b.offset || mine->sourceSize != b.stored || mine->destinationSize != b.size ||
            mine->options != b.options)
            continue;
        std::wstring path;
        {
            std::lock_guard<std::mutex> l(g_filesLock);
            const auto it = g_files->find(mine->source);
            if (it == g_files->end()) return nullptr;
            path = it->second;
        }
        if (dswap::matches(b, path, mine->offset, mine->sourceSize, mine->destinationSize, mine->options)) return t.get();
    }
    return nullptr;
}

void hkEnqueue(void* queue, const Request* r) {
    const EnqueueFn original = g_enqueue.load();
    Request mine{};
    Taken* t = nullptr;
    try {
        t = blockFor(r, &mine);
    } catch (...) {
        t = nullptr;
    }
    if (!t) {
        original(queue, r);
        return;
    }
    mine.options = dswap::kMemorySource;  // uncompressed, from memory
    mine.source = t->bytes.data() + t->block.dataAt;
    mine.offset = 0;
    mine.sourceSize = t->block.size;
    mine.intermediateSize = 0;
    original(queue, &mine);
    if (t->served.fetch_add(1) == 0) {
        try {
            say(t->name + " given at the game's read of " + t->block.archive + " (" + std::to_string(t->block.size) +
                " bytes)");
        } catch (...) {
        }
    }
}

HRESULT hkCreateQueue(void* factory, const void* desc, const GUID* iid, void** obj) {
    const HRESULT hr = g_createQueue.load()(factory, desc, iid, obj);
    if (SUCCEEDED(hr) && obj && readable(*obj, sizeof(void*), false) && !g_queueHooked.exchange(true)) {
        auto** vt = *static_cast<void***>(*obj);
        if (readable(vt, sizeof(void*) * (kEnqueueSlot + 1), false) && readable(vt[kEnqueueSlot], 1, true)) {
            g_enqueue.store(reinterpret_cast<EnqueueFn>(vt[kEnqueueSlot]));
            const bool ok = patchSlot(&vt[kEnqueueSlot], reinterpret_cast<void*>(&hkEnqueue));
            try {
                say(ok ? "the game's DirectStorage queue hooked" : "could not hook the game's DirectStorage queue: off");
            } catch (...) {
            }
        }
    }
    return hr;
}

HRESULT hkGetFactory(const GUID* iid, void** obj) {
    const HRESULT hr = g_getFactory.load()(iid, obj);
    if (SUCCEEDED(hr) && obj && readable(*obj, sizeof(void*), false) && !g_factoryHooked.exchange(true)) {
        auto** vt = *static_cast<void***>(*obj);
        if (readable(vt, sizeof(void*) * (kCreateQueueSlot + 1), false) && readable(vt[kOpenFileSlot], 1, true) &&
            readable(vt[kCreateQueueSlot], 1, true)) {
            g_openFile.store(reinterpret_cast<OpenFileFn>(vt[kOpenFileSlot]));
            g_createQueue.store(reinterpret_cast<CreateQueueFn>(vt[kCreateQueueSlot]));
            const bool ok = patchSlot(&vt[kOpenFileSlot], reinterpret_cast<void*>(&hkOpenFile)) &&
                            patchSlot(&vt[kCreateQueueSlot], reinterpret_cast<void*>(&hkCreateQueue));
            try {
                say(ok ? "the game's DirectStorage factory hooked" : "could not hook the game's DirectStorage factory: off");
            } catch (...) {
            }
        }
    }
    return hr;
}

// ---- the game's import of DStorageGetFactory ----
// The game's layer binds the game's imports itself and leaves no names in its import table, and it exports no
// DStorageGetFactory to look up: the import is the slot at a fixed RVA of build 1.0.2.1, used only after the checks of
// docs/ENGINE-ADDRESSES.md, "DirectStorage" (the build, the slot inside the image's import address table, a bound
// function outside the image).
constexpr DWORD kImageSize = 0x0B06D000u;
constexpr DWORD kTimestamp = 0x6AF783D4u;
constexpr uintptr_t kRvaGetFactorySlot = 0x06793FB8u;

// The game image of build 1.0.2.1 among the loaded modules (the layer maps it as one), or 0; its import address
// table's RVA and size in `iat`.
uintptr_t sehFindGame(HMODULE* mods, DWORD count, IMAGE_DATA_DIRECTORY* iat) {
    __try {
        for (DWORD i = 0; i < count; ++i) {
            const auto* base = reinterpret_cast<const uint8_t*>(mods[i]);
            const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
            if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0 || dos->e_lfanew > 0x4000) continue;
            const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
            if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) continue;
            if (nt->OptionalHeader.SizeOfImage != kImageSize || nt->FileHeader.TimeDateStamp != kTimestamp) continue;
            *iat = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IAT];
            return reinterpret_cast<uintptr_t>(base);
        }
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

enum class Hook { NotYet, Ready, Off };

// One look at the game's import. Ready: the slot is bound, in `slot`, to `target`. NotYet: no game image yet, or the
// layer has not bound the slot yet.
Hook findGameSlot(void*** slot, void** target, std::string* why) {
    HMODULE mods[1024];
    DWORD need = 0;
    if (!EnumProcessModules(GetCurrentProcess(), mods, sizeof mods, &need)) return Hook::NotYet;
    IMAGE_DATA_DIRECTORY iat{};
    const uintptr_t game = sehFindGame(mods, need / sizeof(HMODULE) < 1024 ? need / sizeof(HMODULE) : 1024, &iat);
    if (!game) return Hook::NotYet;
    if (kRvaGetFactorySlot < iat.VirtualAddress || kRvaGetFactorySlot + sizeof(void*) > uintptr_t(iat.VirtualAddress) + iat.Size) {
        *why = "the DStorageGetFactory slot is not in the game's import table (another build?)";
        return Hook::Off;
    }
    auto** s = reinterpret_cast<void**>(game + kRvaGetFactorySlot);
    if (!readable(s, sizeof(void*), false)) return Hook::NotYet;
    void* t = *s;
    if (!t || !readable(t, 1, true)) return Hook::NotYet;  // not bound yet
    const auto at = reinterpret_cast<uintptr_t>(t);
    if (at >= game && at < game + kImageSize) {
        *why = "the DStorageGetFactory slot points into the game itself, not at its layer";
        return Hook::Off;
    }
    *slot = s;
    *target = t;
    return Hook::Ready;
}

void watcher() {
    using namespace std::chrono;
    const auto t0 = steady_clock::now();
    std::string why;
    void** slot = nullptr;
    void* target = nullptr;
    void* before = nullptr;
    int steady = 0;
    // The layer binds the game's imports as it maps it, and the game asks for its factory seconds later: the slot is
    // written once it has held the same function for 20 looks (100 ms), so the layer is done with that table.
    for (;;) {
        const Hook h = findGameSlot(&slot, &target, &why);
        if (h == Hook::Off) {
            say(why + ": nothing swapped");
            return;
        }
        steady = (h == Hook::Ready && target == before) ? steady + 1 : 0;
        before = h == Hook::Ready ? target : nullptr;
        if (steady >= 20) break;
        if (steady_clock::now() - t0 > minutes(2)) {
            say("no game of build 1.0.2.1 with its DirectStorage bound in 2 minutes: nothing swapped");
            return;
        }
        Sleep(5);
    }
    g_getFactory.store(reinterpret_cast<GetFactoryFn>(target));
    if (!patchSlot(slot, reinterpret_cast<void*>(&hkGetFactory))) {
        say("could not write the game's DStorageGetFactory slot: nothing swapped");
        return;
    }
    say("hooked the game's DStorageGetFactory " + std::to_string(duration_cast<milliseconds>(steady_clock::now() - t0).count()) +
        " ms after load");
    // A factory never asked for means the game had asked before the hook; a block never read, that the game reads
    // it elsewhere (numbers made wrong).
    std::this_thread::sleep_for(minutes(5));
    if (!g_factoryHooked.load()) say("the game never asked for its DirectStorage factory after the hook: nothing swapped");
    if (const auto* taken = g_taken.load())
        for (const auto& t : *taken)
            if (t->served.load() == 0) say(t->name + " was not read by the game in 5 minutes (numbers made wrong?)");
}

}  // namespace

int start(const std::filesystem::path& dir, Log log) {
    g_log = log;
    auto* found = new std::vector<std::filesystem::path>();
    std::error_code ec;
    for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code fe;
        if (!it->is_regular_file(fe)) continue;
        std::wstring ext = it->path().extension().wstring();
        for (auto& c : ext) c = towlower(c);
        if (ext == L".dswap") found->push_back(it->path());
    }
    if (found->empty()) {
        delete found;
        return 0;
    }
    g_found = found;
    g_files = new std::unordered_map<const void*, std::wstring>();
    // The import hook first: reading the blocks takes a moment, and the game asks for DirectStorage in its first
    // seconds. Reads go on untouched until the blocks are published.
    std::thread(watcher).detach();

    auto* taken = new std::vector<std::unique_ptr<Taken>>();
    for (const auto& path : *found) {
        auto t = std::make_unique<Taken>();
        t->path = path;
        const auto u8 = path.filename().u8string();
        t->name.assign(reinterpret_cast<const char*>(u8.data()), u8.size());
        std::error_code fe;
        const auto size = std::filesystem::file_size(path, fe);
        if (fe || size > dswap::kMaxSize + 4096u) {
            say(t->name + ": refused (" + (fe ? "could not be read" : "too large") + "); the game keeps its own data");
            continue;
        }
        t->bytes.resize(size_t(size));
        FILE* f = _wfopen(path.c_str(), L"rb");
        const size_t got = f ? fread(t->bytes.data(), 1, t->bytes.size(), f) : 0;
        if (f) fclose(f);
        std::string why;
        if (got != t->bytes.size() || !dswap::parse(t->bytes.data(), t->bytes.size(), t->block, &why)) {
            say(t->name + ": refused (" + (got != t->bytes.size() ? std::string("could not be read") : why) +
                "); the game keeps its own data");
            continue;
        }
        bool twice = false;
        for (const auto& o : *taken)
            twice = twice || (o->block.offset == t->block.offset && o->block.stored == t->block.stored &&
                              o->block.size == t->block.size && o->block.options == t->block.options &&
                              _stricmp(o->block.archive.c_str(), t->block.archive.c_str()) == 0);
        if (twice) {
            say(t->name + ": refused (another file names the same read)");
            continue;
        }
        say(t->name + ": " + std::to_string(t->block.size) + " bytes for the read of " + t->block.archive + " at 0x" +
            [](uint64_t v) {
                char b[24];
                snprintf(b, sizeof b, "%llX", static_cast<unsigned long long>(v));
                return std::string(b);
            }(t->block.offset));
        taken->push_back(std::move(t));
    }
    g_taken.store(taken);
    return int(found->size());
}

std::vector<std::filesystem::path> found() { return g_found ? *g_found : std::vector<std::filesystem::path>(); }

}  // namespace vimp_dswap
