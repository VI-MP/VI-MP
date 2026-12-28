// More places for the objects, people and cars that scripts make (VI:MP).
//
// Every entity a script makes (CREATE_OBJECT, CREATE_PED, CREATE_VEHICLE) gets an extension from a pool of fixed size,
// CScriptEntityExtension. Game build 1.0.2.1 makes it once at start (0x5B49F70) with the size its config gives, 400,
// for every resource of the server together. With none left the next one stops the game: int3 at game+0xCB5A5B, from
// the function that gives an entity its extension (0xCB5900), seen 2026-12-28 with an interior of 607 objects. A
// server with houses, jobs and a few interiors gets there.
//
// The size is the result of one call, `call` the config's lookup (0x50CEF40) by the pool's name. That call becomes
// `mov eax, kSlots`: the same 5 bytes. It is written before the game makes the pool, while the game image is new,
// in one 8-byte compare-exchange (the call starts on an 8-byte boundary), and only if the 19 bytes before it and the
// 8 there are the ones 1.0.2.1 has. A pool already made is left as it is. Each place costs 124 bytes (0x78 and a word
// of flags): 2048 places are 254 KB.
//
// No Windows and no game in here: tests/scriptslotstest.cpp runs it on any system.
#pragma once
#include <cstdint>
#include <cstring>

namespace script_slots {

constexpr uint32_t kSlots = 2048;
constexpr uint32_t kGameSlots = 400;  // 1.0.2.1's config

// Game build 1.0.2.1.
constexpr uint32_t kCallRva = 0x5B49F90;  // `call` the config's lookup; the qword there starts with it
constexpr uint32_t kPoolRva = 0x7BC4FD8;  // the pool, once made: +0x0C how many fit, +0x10 how many are used
// The 19 bytes before the call: `mov r8d, 0xEF7129CB` (the pool's name), `mov r9d, 1` (its default),
// `mov rcx, [rax+8]`, `mov edx, [rax+0x10]`.
constexpr uint8_t kBefore[] = {0x41, 0xB8, 0xCB, 0x29, 0x71, 0xEF, 0x41, 0xB9, 0x01, 0x00,
                               0x00, 0x00, 0x48, 0x8B, 0x48, 0x08, 0x8B, 0x50, 0x10};
// The call itself and the 3 bytes after it (`xor ecx, ecx`, the first byte of `mov dl, 5`).
constexpr uint8_t kCall[] = {0xE8, 0xAB, 0x4F, 0x58, 0xFF, 0x31, 0xC9, 0xB2};

enum class State { Widened, AlreadyWide, Unknown, Late };

// The qword at kCallRva with `mov eax, slots` in place of the call.
inline uint64_t widened(uint32_t slots = kSlots) {
    uint8_t b[8];
    std::memcpy(b, kCall, 8);
    b[0] = 0xB8;
    std::memcpy(b + 1, &slots, 4);
    uint64_t q;
    std::memcpy(&q, b, 8);
    return q;
}
inline uint64_t original() {
    uint64_t q;
    std::memcpy(&q, kCall, 8);
    return q;
}

// What is at the site: the call of 1.0.2.1, our `mov`, or something else. `before` is the 19 bytes before the call,
// `now` the qword at it.
inline State look(const uint8_t* before, uint64_t now, uint32_t slots = kSlots) {
    if (std::memcmp(before, kBefore, sizeof kBefore) != 0) return State::Unknown;
    if (now == widened(slots)) return State::AlreadyWide;
    return now == original() ? State::Widened : State::Unknown;
}

// How many fit in the pool once made; 0: not made yet.
inline uint32_t fit(const uint8_t* pool) {
    if (!pool) return 0;
    uint32_t n;
    std::memcpy(&n, pool + 0x0C, 4);
    return n;
}

}  // namespace script_slots
