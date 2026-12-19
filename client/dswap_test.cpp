// dswap_test: a streamed `.dswap` file (dswap.h): its header, and which of the game's reads it answers, no game.
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "dswap.h"

static int g_checks = 0, g_failed = 0;
#define CHECK(c)                                                       \
    do {                                                               \
        ++g_checks;                                                    \
        if (!(c)) {                                                    \
            ++g_failed;                                                \
            std::printf("FAILED line %d: %s\n", __LINE__, #c);         \
        }                                                              \
    } while (0)

static void put(std::vector<uint8_t>& b, uint64_t v, int bytes) {
    for (int i = 0; i < bytes; ++i) b.push_back(uint8_t(v >> (8 * i)));
}

// A file as the docs describe it: magic, archive name, offset, stored size, size, options, then `size` bytes.
static std::vector<uint8_t> file(const std::string& archive, uint64_t offset, uint32_t stored, uint32_t size,
                                 uint64_t options, size_t dataBytes) {
    std::vector<uint8_t> b(dswap::kMagic, dswap::kMagic + 8);
    put(b, archive.size(), 2);
    b.insert(b.end(), archive.begin(), archive.end());
    put(b, offset, 8);
    put(b, stored, 4);
    put(b, size, 4);
    put(b, options, 8);
    for (size_t i = 0; i < dataBytes; ++i) b.push_back(uint8_t(i * 7));
    return b;
}

int main() {
    using dswap::Block;
    {  // A good file: every field read back, the block starts after the header.
        auto f = file("packs.rpf", 0x9AE6010, 6607610, 4096, 1, 4096);
        Block b;
        std::string why;
        CHECK(dswap::parse(f.data(), f.size(), b, &why));
        CHECK(b.archive == "packs.rpf" && b.offset == 0x9AE6010 && b.stored == 6607610 && b.size == 4096 && b.options == 1);
        CHECK(b.dataAt == f.size() - 4096);
        CHECK(f[b.dataAt + 1] == 7);
    }
    {  // Refused, each with a reason: wrong magic, a cut file, a block of another length, odd archive names.
        Block b;
        std::string why;
        auto f = file("packs.rpf", 16, 10, 64, 1, 64);
        f[0] = 'X';
        CHECK(!dswap::parse(f.data(), f.size(), b, &why) && !why.empty());
        f = file("packs.rpf", 16, 10, 64, 1, 63);
        CHECK(!dswap::parse(f.data(), f.size(), b, &why));
        f = file("packs.rpf", 16, 10, 64, 1, 65);
        CHECK(!dswap::parse(f.data(), f.size(), b, &why));
        f = file("packs.rpf", 16, 10, 64, 1, 64);
        CHECK(!dswap::parse(f.data(), 20, b, &why));
        CHECK(!dswap::parse(f.data(), 0, b, &why));
        for (const char* bad : {"", "..\\packs.rpf", "a/packs.rpf", "pa cks.rpf", "packs.rpf\n"}) {
            f = file(bad, 16, 10, 64, 1, 64);
            CHECK(!dswap::parse(f.data(), f.size(), b, &why));
        }
        f = file(std::string(65, 'a'), 16, 10, 64, 1, 64);
        CHECK(!dswap::parse(f.data(), f.size(), b, &why));
    }
    {  // Sizes: none empty, the block at most kMaxSize, and never a read the game already makes from memory.
        Block b;
        std::string why;
        auto f = file("packs.rpf", 16, 0, 64, 1, 64);
        CHECK(!dswap::parse(f.data(), f.size(), b, &why));
        f = file("packs.rpf", 16, 10, 0, 1, 0);
        CHECK(!dswap::parse(f.data(), f.size(), b, &why));
        std::vector<uint8_t> big = file("packs.rpf", 16, 10, 0, 1, 0);
        big[8 + 2 + 9 + 8 + 4 + 3] = 0x40;  // size 0x40000000, over the limit (the length is checked after)
        CHECK(!dswap::parse(big.data(), big.size(), b, &why));
        f = file("packs.rpf", 16, 10, 64, 1 | dswap::kMemorySource, 64);
        CHECK(!dswap::parse(f.data(), f.size(), b, &why));
        f = file("packs.rpf", 16, 10, 64, 0x101, 64);  // more than a compression format: not guessed at
        CHECK(!dswap::parse(f.data(), f.size(), b, &why));
        f = file("packs.rpf", 16, 10, 64, 0, 64);  // stored as it is: taken
        CHECK(dswap::parse(f.data(), f.size(), b, &why));
    }
    {  // Which reads it answers: that archive (by file name, any folder, any case) and all four numbers.
        Block b;
        b.archive = "packs.rpf";
        b.offset = 0x9AE6010;
        b.stored = 6607610;
        b.size = 16252928;
        b.options = 1;
        CHECK(dswap::matches(b, L"G:\\packs.rpf", 0x9AE6010, 6607610, 16252928, 1));
        CHECK(dswap::matches(b, L"G:/x/PACKS.RPF", 0x9AE6010, 6607610, 16252928, 1));
        CHECK(dswap::matches(b, L"packs.rpf", 0x9AE6010, 6607610, 16252928, 1));
        CHECK(!dswap::matches(b, L"G:\\xpacks.rpf", 0x9AE6010, 6607610, 16252928, 1));
        CHECK(!dswap::matches(b, L"G:\\packs.rpf.bak", 0x9AE6010, 6607610, 16252928, 1));
        CHECK(!dswap::matches(b, L"G:\\common.rpf", 0x9AE6010, 6607610, 16252928, 1));
        CHECK(!dswap::matches(b, L"G:\\packs.rpf", 0x9AE6020, 6607610, 16252928, 1));
        CHECK(!dswap::matches(b, L"G:\\packs.rpf", 0x9AE6010, 6607611, 16252928, 1));
        CHECK(!dswap::matches(b, L"G:\\packs.rpf", 0x9AE6010, 6607610, 16252929, 1));
        CHECK(!dswap::matches(b, L"G:\\packs.rpf", 0x9AE6010, 6607610, 16252928, 0));
        CHECK(!dswap::matches(b, L"", 0x9AE6010, 6607610, 16252928, 1));
        CHECK(dswap::namesArchive(L"G:\\packs.rpf", "packs.rpf") && !dswap::namesArchive(L"G:\\common.rpf", "packs.rpf"));
    }
    std::printf("dswap_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
