// dswap.h: a block of game data the game reads once, given in place of its own as it reads it (a `.dswap` file in a
// resource's stream/ folder; docs/MAPS.md, "Data the game reads as it starts").
//
// Some of the game's data cannot be streamed as a file: the game reads it with one DirectStorage request while it
// starts, before anything could be registered, and its start-up code needs it there at once (a streamed copy of the
// emergency vehicles' light programs was taken at mount and the game then crashed in its start-up code, with the
// stock file as well as an edited one). A `.dswap` file names that one read and carries the bytes the game should
// get; vimp_stream.dll answers exactly that read from memory (vimp_dswap.cpp). Nothing on disk changes.
//
// Layout (little endian):
//   8 bytes   "VIMPDSW1"
//   u16       length of the archive's file name, then the name (`packs.rpf`: 1 to 64 of A-Z a-z 0-9 _ - .)
//   u64       offset of the read in that archive
//   u32       bytes read there (as stored: compressed)
//   u32       bytes the game gets (the block's size)
//   u64       the request's options (its compression), as the game makes it
//   size bytes  the block, as the game gets it (decoded)
// The four numbers come from the game's own request (they hold for one game build only: another build reads at
// other offsets, and then nothing is swapped). It can name any read of the archive (docs/SECURITY.md).
//
// Std only (no game), so dswap_test.cpp runs anywhere.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace dswap {

inline constexpr char kMagic[8] = {'V', 'I', 'M', 'P', 'D', 'S', 'W', '1'};
// DirectStorage's "source is memory" option: a read the game already makes from memory is never swapped.
inline constexpr uint64_t kMemorySource = 1ull << 22;
// The largest block taken (the stream folder's own file limit is lower by default).
inline constexpr uint32_t kMaxSize = 256u << 20;
inline constexpr size_t kMaxArchiveName = 64;

struct Block {
    std::string archive;
    uint64_t offset = 0;
    uint32_t stored = 0;
    uint32_t size = 0;
    uint64_t options = 0;
    size_t dataAt = 0;  // where the block starts in the file
};

namespace detail {
inline uint64_t le(const uint8_t* p, int bytes) {
    uint64_t v = 0;
    for (int i = bytes - 1; i >= 0; --i) v = (v << 8) | p[i];
    return v;
}
inline bool nameChar(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
}
inline wchar_t lower(wchar_t c) { return (c >= L'A' && c <= L'Z') ? wchar_t(c - L'A' + L'a') : c; }
}  // namespace detail

// Reads a whole `.dswap` file's header. False (with why) for anything but a file laid out as above whose length is
// the header and exactly `size` bytes.
inline bool parse(const uint8_t* p, size_t n, Block& out, std::string* why) {
    auto fail = [&](const char* w) {
        if (why) *why = w;
        return false;
    };
    if (n < 10 || std::string_view(reinterpret_cast<const char*>(p), 8) != std::string_view(kMagic, 8))
        return fail("not a .dswap file (no VIMPDSW1)");
    const size_t nameLen = size_t(detail::le(p + 8, 2));
    if (nameLen == 0 || nameLen > kMaxArchiveName) return fail("the archive name is empty or too long");
    const size_t head = 10 + nameLen + 8 + 4 + 4 + 8;
    if (n < head) return fail("the file is cut short");
    Block b;
    b.archive.assign(reinterpret_cast<const char*>(p + 10), nameLen);
    for (const char c : b.archive)
        if (!detail::nameChar(c)) return fail("the archive name is not a plain file name");
    if (b.archive == "." || b.archive == "..") return fail("the archive name is not a plain file name");
    const uint8_t* q = p + 10 + nameLen;
    b.offset = detail::le(q, 8);
    b.stored = uint32_t(detail::le(q + 8, 4));
    b.size = uint32_t(detail::le(q + 12, 4));
    b.options = detail::le(q + 16, 8);
    if (b.stored == 0 || b.size == 0) return fail("a size is 0");
    if (b.size > kMaxSize) return fail("the block is larger than 256 MB");
    if (b.options & kMemorySource) return fail("the read it names is one the game makes from memory");
    // Only a compression format (the low byte) has been seen and tried; other options are not guessed at.
    if (b.options > 0xFF) return fail("the read's options are more than a compression format");
    b.dataAt = head;
    if (n - head != b.size) return fail("the block's length is not the size the header gives");
    out = std::move(b);
    return true;
}

// Whether `path` (as the game opened it) is the archive: its file name, in any folder, case not counted.
inline bool namesArchive(std::wstring_view path, std::string_view archive) {
    if (archive.empty() || path.size() < archive.size()) return false;
    const size_t at = path.size() - archive.size();
    if (at > 0 && path[at - 1] != L'\\' && path[at - 1] != L'/') return false;
    for (size_t i = 0; i < archive.size(); ++i)
        if (detail::lower(path[at + i]) != detail::lower(wchar_t(static_cast<unsigned char>(archive[i])))) return false;
    return true;
}

// Whether a request of the game is the one the block names.
inline bool matches(const Block& b, std::wstring_view path, uint64_t offset, uint32_t stored, uint32_t size,
                    uint64_t options) {
    return offset == b.offset && stored == b.stored && size == b.size && options == b.options && namesArchive(path, b.archive);
}

}  // namespace dswap
