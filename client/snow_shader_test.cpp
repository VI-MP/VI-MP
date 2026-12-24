// The rebuilt snow shaders (snow_shader.h) on containers made here: no game, no Windows.
// snow_shader_test <container> <program> <out> <patch>: rebuilds a container made elsewhere (to compare with the original).
#include "snow_shader.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>

using namespace snow_shader;

static int g_bad = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); ++g_bad; } } while (0)

static Bytes file(const char* name) {
    std::ifstream f(name, std::ios::binary);
    return Bytes(std::istreambuf_iterator<char>(f), {});
}

// A container as the game's are: three parts, the DXIL one with two blobs, the second with the pixel program.
static Bytes container(const Bytes& program) {
    Bytes fssm(16 + 0x200 + program.size());
    std::memcpy(fssm.data(), "FSSM", 4);
    wr64(&fssm[8], fssm.size() - 16);
    wr64(&fssm[16 + 0x30], 0x100);
    wr64(&fssm[16 + 0x100], 0x200);
    wr64(&fssm[16 + 0x108], program.size());
    wr32(&fssm[16 + 0x150], 0xABC00000u | 12);
    std::memcpy(&fssm[16 + 0x200], program.data(), program.size());
    const Bytes z = storedZlib(fssm);
    Bytes dxil(0x3c + 41);
    std::memcpy(&dxil[0x18], "XDAT", 4);
    wr32(&dxil[0x1c], 2);
    const uint32_t two[6] = {1, 0x3c, 41, 0x0d, 0x3c + 44, static_cast<uint32_t>(24 + z.size())};
    std::memcpy(&dxil[0x24], two, sizeof two);
    wr32(&dxil[0x10], 0x3c + 5 - 8);
    dxil[0x3c + 5] = 0xBC;
    dxil.resize(0x3c + 44 + 24);
    std::memcpy(&dxil[0x3c + 44], "XBCH", 4);
    wr32(&dxil[0x3c + 48], 3);
    wr64(&dxil[0x3c + 52], z.size());
    wr64(&dxil[0x3c + 60], fssm.size());
    dxil.insert(dxil.end(), z.begin(), z.end());
    Bytes hash(20, 7), other(9, 1), out(32 + 12);
    std::memcpy(out.data(), "DXBC", 4);
    wr32(&out[20], 1);
    wr32(&out[28], 3);
    const Bytes* parts[3] = {&hash, &dxil, &other};
    const char* tags[3] = {"HASH", "DXIL", "OTHR"};
    for (int i = 0; i < 3; ++i) {
        wr32(&out[32 + 4 * i], static_cast<uint32_t>(out.size()));
        const size_t at = out.size();
        out.resize(at + 8);
        std::memcpy(&out[at], tags[i], 4);
        wr32(&out[at + 4], static_cast<uint32_t>(parts[i]->size()));
        out.insert(out.end(), parts[i]->begin(), parts[i]->end());
    }
    wr32(&out[24], static_cast<uint32_t>(out.size()));
    return out;
}

int main(int argc, char** argv) {
    if (argc == 5) {
        const Bytes src = file(argv[1]), program = file(argv[2]);
        Patch p = *kPatches[std::atoi(argv[4])];
        p.codeHash = fnv1a(program.data(), program.size());
        Bytes out;
        const char* why = build(p, src.data(), src.size(), out);
        if (why) { std::printf("%s\n", why); return 1; }
        std::ofstream(argv[3], std::ios::binary).write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
        return 0;
    }
    // Packed by zlib: one fixed block ("snow snow snow snow") and one with codes of its own.
    const uint8_t fixed[] = {0x78, 0xda, 0x2b, 0xce, 0xcb, 0x2f, 0x57, 0x28, 0x46, 0x21, 0x00, 0x4a, 0xd1, 0x07, 0x7d};
    Bytes u;
    CHECK(Inflate(fixed, sizeof fixed).zlib(u, 19) && !std::memcmp(u.data(), "snow snow snow snow", 19));
    CHECK(!Inflate(fixed, sizeof fixed).zlib(u, 18) && !Inflate(fixed, sizeof fixed).zlib(u, 20));
    for (size_t n = 0; n < 9; ++n) CHECK(!Inflate(fixed, n).zlib(u, 19));
    Bytes big(200000);
    for (size_t i = 0; i < big.size(); ++i) big[i] = static_cast<uint8_t>(i * i >> 7);
    const Bytes z = storedZlib(big);
    CHECK(Inflate(z.data(), z.size()).zlib(u, big.size()) && u == big);

    for (const Patch* p : kPatches) {
        // Every jump leads into the tail and one of the tail's leads back behind it, with what it covered.
        auto target = [](size_t at, const uint8_t* b) {
            const uint32_t w = rd32(b);
            return w >> 16 == 0xBF82 ? at + 4 + static_cast<ptrdiff_t>(static_cast<int16_t>(w)) * 4 : size_t(0);
        };
        for (size_t i = 0; i < p->editCount; ++i) {
            const Edit& e = p->edits[i];
            const size_t to = target(e.at, e.bytes);
            CHECK(e.at + e.size <= p->codeSize && to >= p->codeSize && to < p->codeSize + p->tailSize);
            bool back = false, moved = false;
            for (size_t t = 0; t + 4 <= p->tailSize; t += 4) back |= target(p->codeSize + t, p->tail + t) == e.at + e.size;
            for (size_t m = 0; m < p->movedCount; ++m) moved |= p->moved[m].code == e.at && p->moved[m].size <= e.size;
            CHECK(back && moved);
        }
        for (size_t m = 0; m < p->movedCount; ++m) CHECK(p->moved[m].tail + p->moved[m].size <= p->tailSize);

        Bytes program(p->codeSize);
        for (size_t i = 0; i < program.size(); ++i) program[i] = static_cast<uint8_t>(i * 7 + (i >> 8));
        Patch mine = *p;
        mine.codeHash = fnv1a(program.data(), program.size());
        const Bytes src = container(program);
        Bytes out, again;
        CHECK(build(mine, src.data(), src.size(), out) == nullptr);
        CHECK(out.size() > src.size() && rd32(&out[24]) == out.size());
        uint8_t sum[16];
        checksum(out, sum);
        CHECK(!std::memcmp(sum, &out[4], 16));
        CHECK(!std::strcmp(build(*p, src.data(), src.size(), again), "pixel code differs"));
        // Cut short anywhere or with any byte changed: refused or rebuilt, never read past the end.
        for (size_t n = 0; n < src.size(); n += 37) {
            Bytes cut(src.begin(), src.begin() + n);
            CHECK(build(mine, cut.data(), cut.size(), again) != nullptr);
        }
        for (size_t i = 24; i < 400 && i < src.size(); ++i)
            for (uint8_t v : {0x00, 0x7F, 0xFF}) {
                Bytes bad = src;
                bad[i] = v;
                build(mine, bad.data(), bad.size(), again);
            }
        CHECK(patchFor(src.data(), src.size()) == nullptr);
    }
    std::printf(g_bad ? "snow_shader_test: %d FAILED\n" : "snow_shader_test: ok\n", g_bad);
    return g_bad ? 1 : 0;
}
