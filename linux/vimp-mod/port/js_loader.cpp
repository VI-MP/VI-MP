// SPDX-License-Identifier: GPL-3.0-or-later
#include <dlfcn.h>

#include <algorithm>
#include <filesystem>

#include "js_abi.h"

namespace js {
namespace {
const VimpJsApi* g_api = nullptr;
const char* const kNotLoaded = "JavaScript is not loaded (the V8 files are missing)";
}  // namespace

bool init(const std::string& dir, const Env& env, std::string& why) {
    if (g_api) return g_api->init(dir, env, why);
    std::string folder = dir;
    std::replace(folder.begin(), folder.end(), '\\', '/');
    if (!folder.empty() && folder.back() != '/') folder += '/';
    const std::string path = folder + "libvimp_js.so";
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        why = "libvimp_js.so is not in " + folder + ": install the V8 files (the release's Linux runtimes pack) there";
        return false;
    }
    void* lib = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!lib) {
        const char* e = dlerror();
        why = "cannot load " + path + ": " + (e ? e : "unknown error");
        return false;
    }
    auto entry = reinterpret_cast<const VimpJsApi* (*)()>(dlsym(lib, "vimp_js_api"));
    const VimpJsApi* api = entry ? entry() : nullptr;
    if (!api || api->abi != kVimpJsAbi) {
        why = path + " is not the library this client needs (wrong version)";
        dlclose(lib);
        return false;
    }
    g_api = api;
    return g_api->init(folder, env, why);
}

bool ready() { return g_api && g_api->ready(); }
std::string version() { return g_api ? g_api->version() : std::string(); }
std::string start(const std::string& res) { return g_api ? g_api->start(res) : kNotLoaded; }
std::string run(const std::string& res, const std::string& file, const std::string& src) {
    return g_api ? g_api->run(res, file, src) : kNotLoaded;
}
void stop(const std::string& res) {
    if (g_api) g_api->stop(res);
}
bool ref(const std::string& res, const std::string& id, const std::string& src, const std::string& payload, std::string& out) {
    if (!g_api) {
        out = kNotLoaded;
        return false;
    }
    return g_api->ref(res, id, src, payload, out);
}
void tick(const std::string& res) {
    if (g_api) g_api->tick(res);
}

}  // namespace js
