#include "facegeometry.h"
#include <windows.h>
#include <shellapi.h>
#include <zlib.h>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <unordered_map>

namespace face {
namespace {
constexpr unsigned vertices = 8983;
constexpr Chunk targets[] = {
    {3343271120, 434594, 1048576, 0xefabe096},
    {3305948368, 440552, 1048576, 0x589b3e6e},
    {2713716080, 427776, 1048576, 0xefc36099},
    {2298262896, 431103, 1048576, 0x9284187c},
};
static_assert(std::size(targets) == std::tuple_size_v<ReferenceBank>);

std::filesystem::path archivePath() {
    int argc = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::filesystem::path path;
    if (args) {
        for (int i = 0; i < argc; ++i) {
            std::filesystem::path exe(args[i]);
            if (exe.is_absolute() && !_wcsicmp(exe.filename().c_str(), L"game_scarlett_master.exe")) {
                path = exe.parent_path() / L"packs.rpf";
                break;
            }
        }
        LocalFree(args);
    }
    return path;
}

struct Source {
    FmHead head;
    std::vector<uint64_t> keys;

    bool read(std::ifstream& file, const Chunk& c) {
        if (c.size < 128 + 8 * vertices || c.size > 1048576 || !c.compressed || c.compressed > 1048576)
            return false;
        std::vector<Bytef> compressed(c.compressed), raw(c.size);
        if (!file.seekg(c.offset).read(reinterpret_cast<char*>(compressed.data()), c.compressed)) return false;
        uLongf bytes = c.size;
        if (uncompress(raw.data(), &bytes, compressed.data(), c.compressed) != Z_OK || bytes != c.size ||
            crc32(0, raw.data(), c.size) != c.crc)
            return false;
        auto word = [&](size_t offset) {
            uint32_t value;
            std::memcpy(&value, raw.data() + offset, sizeof value);
            return value;
        };
        auto stream = [&](int slot) { return (word(4 * slot) >> 8) * 2; };
        if (stream(0) != 128 || stream(2) != 128 + 8 * vertices || (word(12) & 255) != 40 || (word(56) & 255) != 40 ||
            stream(3) + 4 * vertices > bytes || stream(14) + 4 * vertices > bytes)
            return false;
        head.n = vertices;
        std::memcpy(head.base, raw.data() + 96, 12);
        std::memcpy(head.step, raw.data() + 112, 12);
        head.orig.resize(vertices);
        std::memcpy(head.orig.data(), raw.data() + 128, 8 * vertices);
        fm_decode_all(head);
        keys.resize(vertices);
        for (unsigned j = 0; j < vertices; ++j)
            keys[j] = word(stream(3) + 4 * j) | (uint64_t(word(stream(14) + 4 * j)) << 32);
        return true;
    }
};

float weight(const double* p, const FsLm& m) {
    const float x = std::abs(float(p[0])), depth = float(p[1]) - m.tipY, z = float(p[2]);
    float w =
        fs_ss(.137f, .072f, depth) * fs_ss(m.mZ - .020f, m.mZ + .010f, z) * fs_ss(m.eyeZ + .066f, m.eyeZ + .022f, z);
    auto sq = [](float v) { return v * v; };
    const float eye = sq((x - m.halfEyes) / .021f) + sq((z - m.eyeZ) / .012f);
    w *= fs_ss(1.f, 2.65f, std::sqrt(eye));
    const float mouth = sq(x / .045f) + sq((z - m.mouthZ) / .024f);
    w *= 1.f - fs_ss(2.8f, .85f, mouth) * fs_ss(.007f, .040f, depth);
    w *= 1.f -
         .55f * fs_ss(.026f, .009f, x) * fs_ss(.030f, .012f, std::abs(z - m.tipZ + .006f)) * fs_ss(.050f, .022f, depth);
    return w;
}

struct Catalog {
    ReferenceBank bank;
    std::filesystem::path path;
    std::unordered_map<uint64_t, unsigned> index;
    std::array<Points, 2> rest;
    struct Entry {
        Points points;
        uint64_t lastUse = 0;
        int id = -1;
    };
    std::array<Entry, 64> cache{};
    std::array<uint64_t, modelCount> retryAfter{};
    uint64_t generation = 0;

    bool map(const Source& src, Points* points, std::vector<FitPoint>* fit) const {
        if (points) points->resize(index.size());
        if (fit) fit->resize(vertices);
        std::vector<bool> seen(index.size());
        for (unsigned j = 0; j < vertices; ++j) {
            auto it = index.find(src.keys[j]);
            if (it == index.end()) return false;
            const auto key = it->second;
            if (fit) (*fit)[j].key = key;
            if (points) {
                auto& xyz = (*points)[key];
                for (int a = 0; a < 3; ++a) {
                    const float coord = float(src.head.P[j * 3 + a]);
                    if (!std::isfinite(coord) || std::abs(coord) > 2 ||
                        (seen[key] && std::abs(coord - xyz[a]) > .00001f))
                        return false;
                    xyz[a] = coord;
                }
            }
            seen[key] = true;
        }
        return std::find(seen.begin(), seen.end(), false) == seen.end();
    }

    bool load() {
        path = archivePath();
        if (path.empty()) return false;
        std::ifstream file(path, std::ios::binary);
        if (!file) return false;
        index.reserve(vertices);
        for (unsigned i = 0; i < bank.size(); ++i) {
            Source src;
            if (!src.read(file, targets[i])) return false;
            if (i == 0) {
                for (auto k : src.keys)
                    index.emplace(k, static_cast<unsigned>(index.size()));
                if (index.size() != 6925) return false;
            }
            if (!map(src, i >= 2 ? &rest[i - 2] : nullptr, &bank[i].fit)) return false;
            bank[i].target = std::move(src.head);
        }
        for (size_t t = 0; t < bank.size(); ++t) {
            auto& target = bank[t];
            FsLm lm;
            if (!measure(target.target, lm)) return false;
            for (unsigned j = 0; j < vertices; ++j) {
                const auto p = &target.target.P[3 * j];
                auto& point = target.fit[j];
                point.weight = weight(p, lm);
                for (int a = 0; a < 3; ++a)
                    point.neutral[a] = t < 2 ? rest[t % 2][point.key][a] - float(p[a]) : 0.f;
            }
        }
        return true;
    }

    const Points& donor(int id) {
        static const Points empty;
        Entry* oldest = &cache.front();
        for (auto& entry : cache) {
            if (entry.id == id) {
                entry.lastUse = ++generation;
                return entry.points;
            }
            if (entry.lastUse < oldest->lastUse) oldest = &entry;
        }
        const auto now = GetTickCount64();
        if (now < retryAfter[id]) return empty;
        retryAfter[id] = now + 5000;
        const bool father = id >= motherCount;
        const auto& model = father ? fatherModels[id - motherCount] : motherModels[id];
        Source src;
        Points points;
        std::ifstream file(path, std::ios::binary);
        if (!file || !src.read(file, model.chunk) || !map(src, &points, nullptr)) return empty;
        const auto& base = rest[father ? 0 : 1];
        for (size_t k = 0; k < points.size(); ++k)
            for (int a = 0; a < 3; ++a)
                points[k][a] -= base[k][a];
        for (const auto& target : bank)
            for (const auto& p : target.fit)
                for (int a = 0; a < 3; ++a)
                    if (std::abs(p.neutral[a] + points[p.key][a]) > .025f) return empty;
        retryAfter[id] = 0;
        *oldest = {std::move(points), ++generation, id};
        return oldest->points;
    }
};
Catalog& catalog() {
    static Catalog data;
    static uint64_t retryAfter = 0;
    if (data.bank[0].target.n == 0 && GetTickCount64() >= retryAfter) {
        Catalog pending;
        retryAfter = GetTickCount64() + 5000;
        if (pending.load()) data = std::move(pending);
    }
    return data;
}
}

const ReferenceBank& references() { return catalog().bank; }

bool sculptProfile(const FmHead& h, const Shape& s, Words& out, const FsLm& lm, bool fitParent) {
    if (!s.geometry[0]) return sculpt(h, s, out, &lm, fitParent);
    const auto [mother, father, percent] = s.geometry;
    if (!geometryParent(mother, false) || !geometryParent(father, true) || percent < 0 || percent > 100) return false;
    auto& data = catalog();
    for (const auto& ref : data.bank) {
        const auto& target = ref.target;
        if (!target.n || h.n != target.n || std::memcmp(h.base, target.base, sizeof h.base) ||
            std::memcmp(h.step, target.step, sizeof h.step) || h.orig != target.orig)
            continue;
        const int maternal = mother - geometryFirst;
        const int paternal = father - geometryFirst + motherCount;
        const auto& a = data.donor(percent == 100 ? paternal : maternal);
        if (a.empty()) return false;
        const auto& b = percent == 0 || percent == 100 ? a : data.donor(paternal);
        const Surfaces mix{ref.fit, a, b};
        return sculpt(h, s, out, &lm, false, &mix);
    }
    return false;
}
}
