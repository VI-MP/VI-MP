// SPDX-License-Identifier: GPL-3.0-or-later
// client/integrity.h on Linux: the report names the client's own files with their SHA-256, in the wire layout the
// server reads (proto/src/blob.rs), and a file that is not there is left out.
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

#include "integrity.h"

namespace {
int g_failed = 0;
void check(bool ok, const char *what) {
    std::printf("%s %s\n", ok ? "ok   " : "FAIL ", what);
    if (!ok) ++g_failed;
}
std::string hex(const filecache::Hash &h) {
    static const char d[] = "0123456789abcdef";
    std::string s;
    for (uint8_t b : h) {
        s.push_back(d[b >> 4]);
        s.push_back(d[b & 15]);
    }
    return s;
}
}  // namespace

int main() {
    char tmpl[] = "/tmp/integrity-linux-XXXXXX";
    const std::string dir = mkdtemp(tmpl);
    std::ofstream(dir + "/Libvimp_Mod.so") << "abc";
    std::ofstream(dir + "/mod.toml") << "";
    const std::string missing = dir + "/libvimp_js.so";

    const auto files = integrity::scanClientFiles({dir + "/mod.toml", dir + "/Libvimp_Mod.so", missing});
    check(files.size() == 2, "a file that is not there is left out");
    const integrity::File *mod = nullptr, *toml = nullptr;
    for (const auto &f : files) (f.name == "libvimp_mod.so" ? mod : toml) = &f;
    check(mod && toml, "the names are lower case, without the folder");
    check(mod && hex(mod->sha) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "SHA-256 of 'abc'");
    check(toml && hex(toml->sha) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", "SHA-256 of an empty file");
    check(mod && mod->place == integrity::kPlaceMods && (mod->flags & integrity::kLoaded), "the mod is in mods and loaded");
    check(toml && toml->flags == 0, "mod.toml is not a loaded file");

    const auto body = integrity::encode(files);
    check(body.size() == 3 + (1 + 1 + 32 + 1 + 8) + (1 + 1 + 32 + 1 + 14), "the report has the wire layout: header, then place, flags, hash, name length, name");
    check(body[0] == 1 && body[1] == 2 && body[2] == 0, "format 1, two files");

    std::ofstream(dir + "/mod.toml") << "changed";
    const auto again = integrity::scanClientFiles({dir + "/mod.toml"});
    check(again.size() == 1 && again[0].sha != toml->sha, "a changed file has another hash");

    std::remove((dir + "/Libvimp_Mod.so").c_str());
    std::remove((dir + "/mod.toml").c_str());
    std::remove(dir.c_str());
    std::printf(g_failed ? "integrity linux unit FAILED\n" : "integrity linux unit OK\n");
    return g_failed ? 1 : 0;
}
