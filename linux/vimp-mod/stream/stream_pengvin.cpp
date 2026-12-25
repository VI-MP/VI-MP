// SPDX-License-Identifier: GPL-3.0-or-later
// A server's streamed files (the stream/ folders of its resources) given to the game as if they were in its own
// archives, on PengVIn. client/vimp_stream.cpp does this on Windows as a DLL the game layer loads before the game's
// first file; here the mod does it from its entry, which PengVIn runs before the title starts, so the hook is in
// before the game reads anything. `vimp play` downloads the files first and says where they are (VIMP_STREAM_DIR).
//
// The work is VISE's vise-vfs Layer 2 (client/third_party/vise_vfs, MIT): an inline hook on
// strPackfileManager::RegisterStreamingFile of game build 1.0.2.1, checked byte for byte before it is written.
#include <atomic>
#include <chrono>
#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>

#include "pengvin_mod.h"
#include "pengvin_platform.hpp"
#include "stream_hook.hpp"
#include "stream_index.hpp"

namespace {

vise_vfs::StreamIndex* g_index = nullptr;
vise_vfs::StreamHook* g_hook = nullptr;
std::atomic<int> g_state{0};  // 0 nothing to do, 2 hooked, -1 failed
std::atomic<uint64_t> g_frames{0};
std::mutex g_logLock;
std::string g_logPath;
char g_last[512] = {};

void logLine(const std::string& s) {
    std::lock_guard<std::mutex> l(g_logLock);
    std::snprintf(g_last, sizeof g_last, "%s", s.c_str());
    if (g_logPath.empty()) return;
    FILE* f = std::fopen(g_logPath.c_str(), "a");
    if (!f) return;
    const std::time_t now = std::time(nullptr);
    std::tm t{};
    localtime_r(&now, &t);
    std::fprintf(f, "%02d:%02d:%02d %s\n", t.tm_hour, t.tm_min, t.tm_sec, s.c_str());
    std::fclose(f);
}

void onEvent(vise_vfs::StreamEventKind kind, const char* name, const char* detail, void*) noexcept {
    static std::atomic<int> bound{0};
    if (kind == vise_vfs::StreamEventKind::Bound && bound.fetch_add(1) >= 20) return;
    try {
        logLine(std::string("stream: ") + vise_vfs::stream_event_kind_name(kind) + " " + (name ? name : "") +
                (detail && *detail ? std::string(": ") + detail : std::string()));
    } catch (...) {
    }
}

bool sameBytes(const std::filesystem::path& a, const std::filesystem::path& b) {
    std::error_code ec;
    if (std::filesystem::equivalent(a, b, ec)) return true;
    const auto na = std::filesystem::file_size(a, ec);
    if (ec) return false;
    const auto nb = std::filesystem::file_size(b, ec);
    if (ec || na != nb) return false;
    std::ifstream fa(a, std::ios::binary), fb(b, std::ios::binary);
    if (!fa || !fb) return false;
    static char ba[1 << 16], bb[1 << 16];
    while (fa && fb) {
        fa.read(ba, sizeof ba);
        fb.read(bb, sizeof bb);
        if (fa.gcount() != fb.gcount() || std::memcmp(ba, bb, static_cast<size_t>(fa.gcount())) != 0) return false;
        if (fa.gcount() < static_cast<std::streamsize>(sizeof ba)) break;
    }
    return true;
}

void addTo(std::string& list, const std::string& name) {
    if (list.size() > 300) return;
    list += (list.empty() ? "" : ", ") + name;
}

}  // namespace

extern "C" void vimp_stream_start(const pengvin_host_api_t* api) {
    {
        auto& host = vise_vfs::pengvin::host();
        host.base = api->title_base;
        host.image_size = api->title_image_size;
        host.timestamp = api->title_timestamp;
        host.ctx = api->hooks.ctx;
        host.install_detour = api->hooks.install_detour;
        host.remove_detour = api->hooks.remove_detour;
        host.alloc_near_stub = api->hooks.alloc_near_stub;
        host.ext_ctx = api->memory_ext.ctx;
        host.register_script_observer = api->memory_ext.register_script_observer;
    }
    const char* env = std::getenv("VIMP_STREAM_DIR");
    if (!env || !*env) return;
    try {
        const std::filesystem::path root(env);
        std::error_code ec;
        g_logPath = (root.parent_path().parent_path().parent_path() / "vimp_stream.log").string();
        if (!std::filesystem::is_directory(root, ec)) {
            logLine("stream: VIMP_STREAM_DIR is not a folder");
            return;
        }
        g_index = new vise_vfs::StreamIndex();
        g_hook = new vise_vfs::StreamHook();
        const auto st = g_index->scan(root);
        logLine("stream: " + std::to_string(st.file_count) + " files (" + std::to_string(st.total_bytes / 1024) + " KB) in " +
                root.string() + (st.skipped_long_paths ? ", " + std::to_string(st.skipped_long_paths) + " with too long a path left out" : "") +
                (st.skipped_symlinks ? ", " + std::to_string(st.skipped_symlinks) + " links left out" : ""));
        if (!st.file_count) return;

        g_hook->register_addons_at_next_mount();
        std::string detail;
        const auto r = g_hook->install(g_index, &onEvent, nullptr, &detail);
        if (r == vise_vfs::StreamHookInstallResult::Installed || r == vise_vfs::StreamHookInstallResult::AlreadyInstalled) {
            logLine("stream: hooked at mod start: " + detail);
            g_state = 2;
        } else {
            logLine(std::string("stream: off (") + vise_vfs::stream_hook_result_name(r) + "): " + detail +
                    "; the server's own models will be missing");
            g_state = -1;
        }
    } catch (...) {
        g_state = -1;
        logLine("stream: could not start");
    }
}

namespace {
std::string mapsLine(uintptr_t addr) {
    FILE* f = std::fopen("/proc/self/maps", "r");
    if (!f) return "no maps";
    char line[512];
    std::string found = "in no mapping";
    while (std::fgets(line, sizeof line, f)) {
        unsigned long lo = 0, hi = 0;
        if (std::sscanf(line, "%lx-%lx", &lo, &hi) == 2 && addr >= lo && addr < hi) {
            found = line;
            while (!found.empty() && found.back() == '\n') found.pop_back();
            break;
        }
    }
    std::fclose(f);
    return found;
}

void probe() {
    const auto& h = vise_vfs::pengvin::host();
    uintptr_t inst = 0, vt = 0, slot = 0;
    errno = 0;
    const bool haveInst = vise_vfs::pengvin::read_self(h.base + 0x07BC7FC0u, &inst, sizeof inst);
    const int e1 = errno;
    errno = 0;
    const bool haveVt = haveInst && inst && vise_vfs::pengvin::read_self(inst, &vt, sizeof vt);
    const int e2 = errno;
    const bool haveSlot = vise_vfs::pengvin::read_self(h.base + 0x0631CDD0u, &slot, sizeof slot);
    char b[700];
    std::snprintf(b, sizeof b,
                  "stream: probe: detour calls %llu (%llu packfile); global read %s (errno %d) = 0x%llx; object read %s (errno %d) first word 0x%llx; "
                  "expected vtable slot readable %s 0x%llx",
                  static_cast<unsigned long long>(h.calls.load()), static_cast<unsigned long long>(h.packfile_calls.load()),
                  haveInst ? "ok" : "failed", e1, static_cast<unsigned long long>(inst), haveVt ? "ok" : "failed", e2,
                  static_cast<unsigned long long>(vt), haveSlot ? "yes" : "no", static_cast<unsigned long long>(slot));
    logLine(b);
    if (inst) logLine("stream: probe: the object is at " + mapsLine(inst));
}
}  // namespace

extern "C" int vimp_stream_sync() {
    const int s = g_state.load();
    if (s != 2) return s;
    const uint64_t f = g_frames.fetch_add(1) + 1;
    if (f == 1 || f % 600 == 0) probe();
    if (f == 1 || f % 60 == 0) {
        const auto c = g_index->state_counts();
        if (c.pending > 0 || c.bound_to_raw > 0) {
            const auto r = g_hook->sync_pending_on_main_thread();
            static size_t lastKept = 0;
            const bool keptChanged = r.skipped_loaded != lastKept;
            lastKept = r.skipped_loaded;
            if (r.bound_now || r.addons_registered || r.late_replacements || keptChanged || r.failures)
                logLine("stream: sync: " + std::to_string(r.bound_now) + " bound, " + std::to_string(r.addons_registered) + " added, " +
                        std::to_string(r.late_replacements) + " replaced late, " + std::to_string(r.skipped_loaded) +
                        " already loaded (kept the game's), " + std::to_string(r.failures) + " failed");
        }
    }
    return 2;
}

extern "C" int vimp_stream_add(const char* dir, char* out, int outLen) {
    if (out && outLen > 0) out[0] = 0;
    if (g_state.load() != 2 || !g_index || !dir) return -1;
    try {
        const std::filesystem::path root(dir);
        std::error_code ec;
        if (!std::filesystem::is_directory(root, ec)) return -1;
        const auto have = g_index->snapshot_entries();
        int added = 0, changed = 0, removed = 0;
        std::string addedNames, rejoinNames;
        std::vector<std::string> seen;
        for (std::filesystem::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
            if (!it->is_regular_file(ec)) continue;
            const auto rel = it->path().filename();
            std::string stem, ext;
            if (!vise_vfs::parse_stream_relative_path(rel, stem, ext) || vise_vfs::is_ignored_stream_file(stem, ext)) continue;
            const std::string name = stem + "." + ext;
            seen.push_back(name);
            const vise_vfs::StreamEntry* old = nullptr;
            for (const auto& e : have)
                if (e.stem == stem && e.ext == ext) old = &e;
            if (old) {
                if (!sameBytes(std::filesystem::path(old->local_utf8_path), it->path())) {
                    ++changed;
                    addTo(rejoinNames, name);
                }
                continue;
            }
            if (g_index->add_entry(it->path().string(), stem, ext, it->file_size(ec))) {
                ++added;
                addTo(addedNames, name);
            }
        }
        for (const auto& e : have) {
            const std::string name = e.stem + "." + e.ext;
            bool still = false;
            for (const auto& n : seen) still = still || n == name;
            if (!still) {
                ++removed;
                addTo(rejoinNames, name);
            }
        }
        logLine("stream: live change from " + root.string() + ": " + std::to_string(added) + " new (" + addedNames + "), " +
                std::to_string(changed) + " changed and " + std::to_string(removed) + " gone wait for the next join" +
                (rejoinNames.empty() ? "" : " (" + rejoinNames + ")"));
        if (out && outLen > 0)
            std::snprintf(out, static_cast<size_t>(outLen), "%d\t%d\t%d\t%s\t%s", added, changed, removed, addedNames.c_str(), rejoinNames.c_str());
        return added;
    } catch (...) {
        logLine("stream: live change: could not read the new files");
        return -1;
    }
}

extern "C" int vimp_stream_state() { return g_state.load(); }

extern "C" const char* vimp_stream_status() { return g_last; }
