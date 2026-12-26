// native_wallet: the cash in the player's own pocket (the inventory item currency_cash), which the game's shops,
// vending machines and vendors take their money from. The natives only read it.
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

// How much of `amount` can leave a pocket that holds `cash` (0: none). One stays: the game removes the item at 0, and
// Kerosene found nothing to change after that.
constexpr int64_t leaves(int64_t cash, int64_t amount) {
    if (amount < 1 || cash < 2) return 0;
    return amount < cash - 1 ? amount : cash - 1;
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

// Taking cash out writes the amount on the cash item itself (the game has no call for it). Checked on its own: when it is
// not available the calls above still are. nullptr when ready, or the function that did not match.
const char* takeInit();
// Takes up to `amount` out, at once; `taken` is how much, always leaving 1.
const char* take(const void* ped, int64_t amount, int64_t& taken);
// Makes the pocket hold `amount` (kPocketLimit at most): pays in or takes out the difference. `target` is what it will
// hold; paying in is booked by the game a little later.
const char* set(const void* ped, int64_t amount, int64_t& target);

}  // namespace native_wallet
