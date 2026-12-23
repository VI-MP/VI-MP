// native_wallet: the cash in the player's own pocket (the inventory item currency_cash), which the game's shops,
// vending machines and vendors take their money from. The natives read it and take from it; none puts money in.
#pragma once

#include <cstdint>

namespace native_wallet {

// The game keeps at most this much in a pocket: above it its shops refuse the purchase (Kerosene, kWalletCap).
constexpr int64_t kPocketLimit = 20000;
// The game books a payment some time after it is asked for (more than 2 s seen right after a spawn). Until the cash
// moves, or this long, no other is made: both would go in.
constexpr uint64_t kBookingMs = 10000;

// How much of `amount` fits in a pocket that holds `cash` (0: none).
constexpr int64_t fits(int64_t cash, int64_t amount) {
    if (amount < 1 || cash < 0 || cash >= kPocketLimit) return 0;
    return amount < kPocketLimit - cash ? amount : kPocketLimit - cash;
}

// Whether the payment made at `paidAt` with `before` in the pocket is still to be booked.
constexpr bool booking(uint64_t paidAt, int64_t before, uint64_t now, int64_t cash) {
    return paidAt && now - paidAt < kBookingMs && cash <= before;
}

// Checks the game build and the first bytes of every function used; nullptr when ready, or the one that failed.
const char* init(uintptr_t image, uint32_t build);

// Game script thread only. `ped` is the player's own ped, as PLAYER_PED_ID returns it (16 bytes).
// Both return nullptr on success, or a short reason.
const char* cash(const void* ped, int64_t& amount);
// Pays up to `amount` in, as the game does when a job pays; `paid` is how much of it fits.
const char* add(const void* ped, int64_t amount, int64_t& paid);

}  // namespace native_wallet
