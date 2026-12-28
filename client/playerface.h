#pragma once
namespace playerface {
uintptr_t base = 0;
constexpr uintptr_t ML_RVA_FILL0 = 0x9B1CC0;
constexpr uintptr_t ML_RVA_WIN_A = 0x9E1DAC0, ML_RVA_WIN_SIZE = 0x9E1DAC8, ML_RVA_WIN_B = 0x9E1DAD0;
namespace face_display {
using Refresh = uint32_t(__stdcall*)(size_t, size_t);
using Contract = uint32_t(__stdcall*)();
static Refresh api = nullptr;
static bool checked = false;
static bool fault = false;
static int contract(Contract query) {
    __try {
        return query() == 1 ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}
static int refresh(Refresh fn, uintptr_t ptr, size_t n) {
    __try {
        return fn(ptr, n) ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}
static bool local(uintptr_t a, size_t n, bool code) {
    MEMORY_BASIC_INFORMATION m{};
    if (!VirtualQuery(reinterpret_cast<void*>(a), &m, sizeof m) || m.AllocationBase != GetModuleHandleW(nullptr) ||
        m.State != MEM_COMMIT || m.Type != MEM_IMAGE || (m.Protect & (PAGE_NOACCESS | PAGE_GUARD)))
        return false;
    const DWORD access = m.Protect & 0xff;
    const bool executable = access == PAGE_EXECUTE_READ || access == PAGE_EXECUTE || access == PAGE_EXECUTE_WRITECOPY ||
                            access == PAGE_EXECUTE_READWRITE;
    return executable == code && n <= m.RegionSize &&
           a - reinterpret_cast<uintptr_t>(m.BaseAddress) <= m.RegionSize - n;
}
static bool follow(uintptr_t hook, renderer_call::Found& f) {
    using namespace renderer_call;
    uint8_t code[0x100]{}, start[0x80]{};
    if (!local(hook, sizeof code, true) || !readBytes(hook, code, sizeof code)) return false;
    const auto slot = [](uintptr_t at) {
        uint64_t to = 0;
        if (!local(at, 8, false) || !readBytes(at, &to, 8)) return Name::Unknown;
        return to == base + ML_RVA_WIN_A      ? Name::SlotA
               : to == base + ML_RVA_WIN_SIZE ? Name::SlotSize
               : to == base + ML_RVA_WIN_B    ? Name::SlotB
                                              : Name::Unknown;
    };
    if (!Walk::callback(code, sizeof code, hook, slot, f) || (f.note && !local(f.note, 16, true))) return false;
    return local(f.filled, sizeof start, true) && readBytes(f.filled, start, sizeof start) &&
           Walk::filled(start, sizeof start, !f.note);
}
}
struct MlWindows {
    uint64_t cpu, size, gpu;
};
int ml_call_filled(uintptr_t note, uintptr_t fn, const MlWindows* w, uintptr_t mem, size_t len) {
    using Filled = void(__fastcall*)(const void*, uint64_t, uint64_t);
    using Note = void(__fastcall*)(const MlWindows*);
    using Pieces = void(__fastcall*)(uintptr_t, size_t);
    __try {
        if (note) {
            reinterpret_cast<Note>(note)(w);
            reinterpret_cast<Pieces>(fn)(mem, len);
        } else {
            reinterpret_cast<Filled>(fn)(w, mem, len);
        }
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}
renderer_call::Found callback{};
bool ready() {
    using namespace face_display;
    if (fault) return false;
    if (api || callback.filled) return true;
    if (!checked) {
        checked = true;
        auto host = GetModuleHandleW(nullptr);
        auto fn = reinterpret_cast<Refresh>(GetProcAddress(host, "larp_refresh"));
        auto query = reinterpret_cast<Contract>(GetProcAddress(host, "larp_refresh_version"));
        if (fn && query) {
            int ok = contract(query);
            if (ok < 0) {
                fault = true;
                return false;
            }
            if (ok) {
                api = fn;
                return true;
            }
        }
    }
    uint8_t jump[5]{};
    if (!readBytes(base + ML_RVA_FILL0, jump, sizeof jump) || jump[0] != 0xe9) return false;
    int32_t rel;
    memcpy(&rel, jump + 1, 4);
    uintptr_t hook = base + ML_RVA_FILL0 + 5 + intptr_t(rel);
    if (!local(hook, 256, true)) {
        uint8_t relay[14]{};
        if (!readBytes(hook, relay, sizeof relay) || memcmp(relay, "\xff\x25\0\0\0\0", 6)) return false;
        memcpy(&hook, relay + 6, 8);
    }
    renderer_call::Found f{};
    if (!follow(hook, f)) return false;
    callback = f;
    return true;
}
constexpr size_t vertices = 8983, bytes = vertices * 8, headerSize = 0x80;
bool present(uintptr_t at) {
    using namespace face_display;
    if (!ready()) return false;
    MlWindows windows{};
    if (!api && (!readBytes(base + ML_RVA_WIN_A, &windows.cpu, 8) || !readBytes(base + ML_RVA_WIN_B, &windows.gpu, 8) ||
                 !readBytes(base + ML_RVA_WIN_SIZE, &windows.size, 8) || !windows.size))
        return false;
    int result = api ? refresh(api, at, headerSize + bytes)
                     : ml_call_filled(callback.note, callback.filled, &windows, at, headerSize + bytes);
    if (result < 0) fault = true;
    return result == 1;
}
bool supported() {
    if (base) return true;
    uintptr_t b = reinterpret_cast<uintptr_t>(vimp::host::gameBase());
    if (!b || ::vimp::gamehost::runtime_info().game_build_stamp() != 1794606036u) return false;
    constexpr uint8_t entry[] = {0x56, 0x48, 0x83, 0xEC, 0x20, 0xE8, 0x86, 0x8F, 0x1C, 0xFB};
    uint8_t actual[sizeof entry];
    if (!readBytes(b + 0x0526E340, actual, sizeof actual) || memcmp(actual, entry, sizeof entry)) return false;
    base = b;
    return true;
}
uintptr_t actor(Entity e) {
    if (!e.valid()) return 0;
    __try {
        return reinterpret_cast<uintptr_t (*)(const void*)>(base + 0x0526E340)(&e);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}
using Header = std::array<uint32_t, 32>;
constexpr uint64_t signature = 0x03d6c42600004042ull;
bool header(uintptr_t at, Header& h) {
    if (!at || (at & 65535) || !readBytes(at, h.data(), headerSize) || memcmp(h.data(), &signature, 8)) return false;
    size_t end = SIZE_MAX;
    for (size_t i = 1; i < 23; ++i) {
        size_t offset = (h[i] >> 8) * 2;
        if (offset > headerSize) end = std::min(end, offset);
    }
    return end == headerSize + bytes;
}
uintptr_t ptr(uintptr_t p, size_t offset) {
    uintptr_t out = 0;
    return p >= 65536 && p < 0x00007FFFFFFFF000ull && !(p & 7) && readBytes(p + offset, &out, 8) ? out : 0;
}
struct Pieces {
    uintptr_t rows[64][10]{};
    uint32_t count = 0;
    bool get(uintptr_t ped) {
        auto app = ptr(ptr(ped, 0x28), 0x150);
        auto list = ptr(app, 0x30);
        return list && readBytes(app + 0x28, &count, 4) && count && count <= 64 &&
               readBytes(list, rows, count * sizeof rows[0]);
    }
    bool has(uintptr_t model) const {
        for (unsigned i = 0; i < count; ++i)
            for (int j = 0; j < 3; ++j)
                if (rows[i][3 * j] == model) return true;
        return false;
    }
};
struct Mesh {
    uintptr_t ped = 0, model = 0, at = 0;
    Header hdr{};
    face::FmHead data;
    face::FsLm landmarks;
    face::Words last, next;
    bool attached(Entity entity = pedread::local_ped()) const {
        Pieces p;
        return at && actor(entity) == ped && p.get(ped) && p.has(model) && ptr(ptr(model, 0xb0), 0x368) == at;
    }
    bool usedBy(uintptr_t other) const {
        Pieces p;
        if (!p.get(other) || p.has(model)) return true;
        for (unsigned i = 0; i < p.count; ++i)
            for (int j = 0; j < 3; ++j)
                if (ptr(ptr(p.rows[i][3 * j], 0xb0), 0x368) == at) return true;
        return false;
    }
    bool shared(uintptr_t remote = 0) const {
        if (remote && usedBy(actor(pedread::local_ped()))) return true;
        for (auto& pair : g_remotes) {
            if (!pair.second.ped.valid()) continue;
            const auto other = actor(pair.second.ped);
            if (remote && other == remote) continue;
            if (usedBy(other)) return true;
        }
        return false;
    }
    bool acquire(Entity entity = pedread::local_ped()) {
        Pieces p;
        ped = actor(entity);
        if (!ped || !p.get(ped)) return false;
        for (unsigned i = 0; i < p.count; ++i)
            for (int j = 2; j >= 0; --j) {
                auto m = p.rows[i][3 * j], address = ptr(ptr(m, 0xb0), 0x368);
                if (!header(address, hdr)) continue;
                memcpy(data.base, hdr.data() + 24, 12);
                memcpy(data.step, hdr.data() + 28, 12);
                for (int k = 0; k < 3; ++k)
                    if (!std::isfinite(data.base[k]) || std::abs(data.base[k]) > 3 ||
                        !(data.step[k] > 0 && data.step[k] < .0001f))
                        return false;
                data.n = vertices;
                data.orig.resize(vertices);
                if (!readBytes(address + headerSize, data.orig.data(), bytes)) return false;
                face::fm_decode_all(data);
                if (!face::measure(data, landmarks)) return false;
                last = data.orig;
                at = address;
                model = m;
                return true;
            }
        return false;
    }
    bool matches(const face::Words& words) const {
        Header now{};
        if (!header(at, now) || now != hdr || words.size() != vertices) return false;
        __try {
            return memcmp(reinterpret_cast<void*>(at + headerSize), words.data(), bytes) == 0;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }
    bool replace(const face::Words& before, const face::Words& after) const {
        if (!matches(before) || after.size() != vertices) return false;
        __try {
            memcpy(reinterpret_cast<void*>(at + headerSize), after.data(), bytes);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
        return matches(after);
    }
    void release(bool local = true) {
        if (local) playerbones::clearEyes();
        if (at && last != data.orig && replace(last, data.orig)) present(at);
        *this = Mesh{};
    }
};
Mesh mesh;
std::string owner;
uintptr_t ownerPed = 0;
face::Shape desired{};
bool desiredFit = false;
ULONGLONG nextCheck = 0, nextEdit = 0;
const char* applyShape(const face::Shape& shape, bool fitParent) {
    if (!supported()) return "build";
    if (!ready()) return "renderer";
    if (mesh.at && (!mesh.attached() || !mesh.matches(mesh.last))) mesh.release();
    const bool reuse = mesh.at && ownerPed == mesh.ped && !owner.empty() && desiredFit == fitParent &&
                       shape.geometry == desired.geometry &&
                       std::equal(shape.begin(), shape.begin() + face::features, desired.begin());
    if (!mesh.at && !mesh.acquire()) return "head";
    if (mesh.shared()) {
        mesh.release();
        return "shared";
    }
    if (reuse) {
        playerbones::setEyes(mesh.ped, shape);
        return nullptr;
    }
    if (!face::sculptProfile(mesh.data, shape, mesh.next, mesh.landmarks, fitParent))
        return shape.geometry[0] ? "geometry" : "head";
    if (mesh.next == mesh.last) {
        playerbones::setEyes(mesh.ped, shape);
        return nullptr;
    }
    if (!mesh.attached() || !mesh.replace(mesh.last, mesh.next)) return "stale";
    if (!mesh.attached() || !present(mesh.at)) {
        if (mesh.replace(mesh.next, mesh.last)) present(mesh.at);
        return "renderer";
    }
    mesh.last.swap(mesh.next);
    playerbones::setEyes(mesh.ped, shape);
    return nullptr;
}
void clear(const std::string& resource) {
    if (owner == resource) {
        mesh.release();
        owner.clear();
        ownerPed = 0;
        nextEdit = 0;
    }
}
const char* set(const std::string& resource, const face::Profile& profile) {
    if (!owner.empty() && owner != resource) return "busy";
    face::Shape shape;
    if (!face::blend(profile, shape)) return "profile";
    auto now = GetTickCount64();
    if (now < nextEdit) return "busy";
    nextEdit = now + 15;
    auto err = applyShape(shape, !profile.legacy);
    if (err) {
        if (owner.empty()) mesh.release();
        return err;
    }
    desired = shape;
    desiredFit = !profile.legacy;
    owner = resource;
    ownerPed = mesh.ped;
    nextCheck = now + 500;
    return nullptr;
}
void tick() {
    if (owner.empty() || GetTickCount64() < nextCheck) return;
    nextCheck = GetTickCount64() + 500;
    if (mesh.at && mesh.attached() && mesh.matches(mesh.last)) {
        if (mesh.shared()) mesh.release(false);
        playerbones::setEyes(ownerPed, desired);
        return;
    }
    if (actor(pedread::local_ped()) != ownerPed) {
        clear(owner);
        return;
    }
    mesh.release();
    const auto error = applyShape(desired, desiredFit);
    if (error && !strcmp(error, "shared")) playerbones::setEyes(ownerPed, desired);
}
}
