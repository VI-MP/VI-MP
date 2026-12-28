// script_slots.h without the game: g++ -std=c++17 -o scriptslotstest client/host/tests/scriptslotstest.cpp
#include <cstdio>
#include "../script_slots.h"

using namespace script_slots;

namespace {
int g_errors = 0;
void check(bool ok, const char* what) {
    if (!ok) std::printf("FAILED: %s\n", what), ++g_errors;
}
}  // namespace

int main() {
    uint8_t before[sizeof kBefore];
    std::memcpy(before, kBefore, sizeof before);

    // The `mov eax, imm32` keeps the 3 bytes after the call, and is 5 bytes as the call is.
    const uint64_t w = widened();
    uint8_t b[8];
    std::memcpy(b, &w, 8);
    uint32_t n;
    std::memcpy(&n, b + 1, 4);
    check(b[0] == 0xB8 && n == kSlots && std::memcmp(b + 5, kCall + 5, 3) == 0, "mov eax, kSlots in place of the call");
    check(widened(1234) != w, "the number is the one asked for");

    check(look(before, original()) == State::Widened, "the call of 1.0.2.1 is changed");
    check(look(before, w) == State::AlreadyWide, "a second time, nothing");
    check(look(before, w ^ 0xFF00) == State::Unknown, "other bytes at the call: left");
    before[3] ^= 1;  // another pool's name before the call
    check(look(before, original()) == State::Unknown, "other bytes before the call: left");

    uint8_t pool[0x20] = {};
    check(fit(nullptr) == 0, "a pool not made yet");
    const uint32_t made = 400;
    std::memcpy(pool + 0x0C, &made, 4);
    check(fit(pool) == 400, "how many fit");
    check(kSlots > kGameSlots && kSlots * 124u < (1u << 20), "more places, under 1 MB");

    if (g_errors) return 1;
    std::printf("scriptslotstest: OK\n");
    return 0;
}
