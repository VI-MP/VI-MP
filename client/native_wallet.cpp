// Pays cash into the player's pocket through the game's own transaction call, so that it can be spent in the game's
// shops, vending machines and vendors, and takes it out again.
//
// Adapted from Kerosene, src/wallet.cpp (cashOf, credit and what they call), https://github.com/ACDevkit/Kerosene,
// Copyright (c) 2026 ACDevkit and the Kerosene contributors, MIT (third_party/licenses/Kerosene-LICENSE.txt). As that
// file says: the method (paying an inventory through its transaction query) is worldsmith's, and woxa99 found the
// addresses in 1.0.2.1. Changed: only the player's own pocket, no waiting (a second payment is refused while the
// first is being booked), VI:MP's error strings. Taking cash out follows its `apply`: the walk to the cash item, the
// checks before the write and the HUD message, which are KillianG's gta6-mod-sdk's and letilav0's VISE's (both MIT).
#include "native_wallet.h"

#include <windows.h>
#include <cstddef>
#include <cstring>

namespace native_wallet {
namespace {

constexpr uint32_t kBuild = 1794606036u;
constexpr uintptr_t kPedEntity     = 0x0526E340;  // entity* (const 16-byte ped reference*)
constexpr uintptr_t kFromHandle    = 0x050AB0D0;  // inventory* (uint32 entity handle)
constexpr uintptr_t kReady         = 0x00129270;  // uint32 (uint32 id, uint64 storage)
constexpr uintptr_t kInventoryCash = 0x00B7CA10;  // int64 (inventory*)
constexpr uintptr_t kPay           = 0x011FC930;  // void (query*, uint32* transaction, uint32 item, int64 amount, uint32 reason, const uint8* flags)
constexpr uintptr_t kNoTransaction = 0x0AB3CD80;  // uint32: the id the game uses for "none"

constexpr uintptr_t kEntityHandle = 0x9C;         // entity -> its handle
constexpr uintptr_t kInventoryId = 0x0C, kInventoryStorage = 0x10, kInventoryQuery = 0x198;

constexpr uint32_t kCashItem = 0x7C407083u;       // joaat("currency_cash")
constexpr uint32_t kPayReason = 0xBC9403C8u;      // what the game files a cash credit under
constexpr int64_t kMostCash = 2000000000LL;       // more than this is not a pocket: we read the wrong thing

uintptr_t g_base = 0;  // 0: off (another build, or a call faulted)
uint64_t g_paidAt = 0;
int64_t g_paidBefore = 0;

struct Signature {
    const char* name;
    uintptr_t rva;
    uint8_t bytes[12];
};
const Signature kSignatures[] = {
    {"ped_entity", kPedEntity, {0x56, 0x48, 0x83, 0xEC, 0x20, 0xE8, 0x86, 0x8F, 0x1C, 0xFB, 0x48, 0x85}},
    {"from_handle", kFromHandle, {0x48, 0x83, 0xEC, 0x28, 0xE8, 0x17, 0x00, 0x00, 0x00, 0x48, 0x85, 0xC0}},
    {"inventory_ready", kReady, {0x48, 0x89, 0xD0, 0x48, 0x85, 0xD2, 0x74, 0x0A, 0x89, 0xCA, 0x48, 0x89}},
    {"inventory_cash", kInventoryCash, {0x48, 0x85, 0xC9, 0x74, 0x10, 0xBA, 0x83, 0x70, 0x40, 0x7C, 0x41, 0xB8}},
    {"pay", kPay, {0x4D, 0x85, 0xC9, 0x0F, 0x8F, 0xA7, 0x7E, 0xCC, 0x01, 0x8B, 0x05, 0x41}},
};

struct Pocket {
    uintptr_t inventory, query;
    uint64_t storage;
    uint32_t id;
};

bool matches(uintptr_t at, const uint8_t (&bytes)[12]) {
    __try {
        return !std::memcmp(reinterpret_cast<const void*>(at), bytes, sizeof bytes);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

const char* faulted() {
    g_base = 0;
    return "game_fault";
}

// The player's inventory and the cash in it. No C++ objects live in the functions with __try.
const char* readRaw(const void* ped, Pocket& out, int64_t& amount) {
    using PedEntity = uintptr_t(*)(const void*);
    using FromHandle = uintptr_t(*)(uint32_t);
    using Ready = uint32_t(*)(uint32_t, uint64_t);
    using Cash = int64_t(*)(uintptr_t);
    alignas(16) uint8_t ref[16];
    __try {
        std::memcpy(ref, ped, sizeof ref);
        const uintptr_t entity = reinterpret_cast<PedEntity>(g_base + kPedEntity)(ref);
        if (!entity) return "no_player";
        const uint32_t handle = *reinterpret_cast<const uint32_t*>(entity + kEntityHandle);
        if (!handle) return "no_player";
        out.inventory = reinterpret_cast<FromHandle>(g_base + kFromHandle)(handle);
        if (!out.inventory) return "no_wallet";
        out.id = *reinterpret_cast<const uint32_t*>(out.inventory + kInventoryId);
        out.storage = *reinterpret_cast<const uint64_t*>(out.inventory + kInventoryStorage);
        out.query = *reinterpret_cast<const uintptr_t*>(out.inventory + kInventoryQuery);
        if (!out.query) return "no_wallet";
        if (!reinterpret_cast<Ready>(g_base + kReady)(out.id, out.storage)) return "not_ready";
        amount = reinterpret_cast<Cash>(g_base + kInventoryCash)(out.inventory);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return faulted();
    }
    return amount < 0 || amount > kMostCash ? "no_wallet" : nullptr;
}

const char* payRaw(const Pocket& pocket, int64_t amount) {
    using Pay = void (*)(uintptr_t, uint32_t*, uint32_t, int64_t, uint32_t, const uint8_t*);
    __try {
        const uint32_t none = *reinterpret_cast<const uint32_t*>(g_base + kNoTransaction);
        uint32_t transaction = none;
        const uint8_t flags = 0;
        reinterpret_cast<Pay>(g_base + kPay)(pocket.query, &transaction, kCashItem, amount, kPayReason, &flags);
        return transaction == none ? "refused" : nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return faulted();
    }
}

// Taking out: the cash item found by the game's own walk over the inventory, and its quantity written.
constexpr uintptr_t kCurrencyDef = 0x03338D40;  // void* (uint32 currency)
constexpr uintptr_t kForEach     = 0x02EB7360;  // void (inventory*, currency definition, callback*)
constexpr uintptr_t kItemLookup  = 0x02EB6CA0;  // item* (items, uint16 count, uint32 type, uint32 variant)
constexpr uintptr_t kCopy16 = 0x008D04C0, kNoop = 0x00004380;  // the callback's copy and destroy
constexpr uintptr_t kHud = 0x00B7CA60;          // void (int64 total, cash, stash, bank): the HUD's "wallet updated"
constexpr uintptr_t kBank = 0x00B7C910, kStash = 0x00B7C990, kCash = 0x00B7C9E0, kTotal = 0x00B7CA30;  // int64 ()
constexpr uint32_t kWalletBucket = 0x96F2DE61u;
constexpr uintptr_t kItemQuantity = 0x18, kItemDef = 0x38, kDefType = 0x08;

const Signature kTakeSignatures[] = {
    {"currency_def", kCurrencyDef, {0x56, 0x48, 0x8B, 0x05, 0x58, 0xE8, 0x87, 0x07, 0x48, 0x85, 0xC0, 0x74}},
    {"for_each", kForEach, {0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x81, 0xEC, 0xF8, 0x00, 0x00, 0x00}},
    {"item_lookup", kItemLookup, {0x56, 0x57, 0x66, 0x85, 0xD2, 0x74, 0x6D, 0x0F, 0xB7, 0xD2, 0xC1, 0xE2}},
    {"copy16", kCopy16, {0x48, 0x85, 0xC9, 0x74, 0x08, 0xC5, 0xF8, 0x10, 0x02, 0xC5, 0xF8, 0x11}},
    {"noop", kNoop, {0xC3, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC}},
    {"hud", kHud, {0x48, 0x83, 0xEC, 0x48, 0x48, 0x8D, 0x44, 0x24, 0x40, 0x4C, 0x8D, 0x5C}},
    {"bank", kBank, {0x48, 0x83, 0xEC, 0x28, 0x48, 0x8B, 0x05, 0x1D, 0xA5, 0xFD, 0x09, 0x48}},
    {"stash", kStash, {0x48, 0x83, 0xEC, 0x28, 0x48, 0x8B, 0x05, 0x9D, 0xA4, 0xFD, 0x09, 0x48}},
    {"cash", kCash, {0x48, 0x83, 0xEC, 0x28, 0x48, 0x8B, 0x05, 0x4D, 0xA4, 0xFD, 0x09, 0x48}},
    {"total", kTotal, {0x48, 0x83, 0xEC, 0x28, 0x48, 0x8B, 0x05, 0xFD, 0xA3, 0xFD, 0x09, 0x48}},
};
bool g_take = false;

using ItemLookup = uintptr_t(*)(uintptr_t, uint16_t, uint32_t, uint32_t);
struct Scan {
    ItemLookup lookup;
    uint32_t count;
    uintptr_t items[8];
};
// The game's callback object: a 0x50-byte payload, then invoke, copy and destroy.
struct alignas(16) Callback {
    void* payload[10];
    void* invoke;
    void* copy;
    void* destroy;
};
static_assert(offsetof(Callback, invoke) == 0x50 && offsetof(Callback, destroy) == 0x60, "callback layout");

uint32_t collectCash(void* payload, uintptr_t element, uint32_t variant) {
    Scan* scan = *static_cast<Scan**>(payload);
    const uintptr_t list = *reinterpret_cast<const uintptr_t*>(element + 0x08);
    const uint16_t count = *reinterpret_cast<const uint16_t*>(element + 0x10);
    const uintptr_t item = scan->lookup(list, count, kCashItem, variant);
    if (item && scan->count < 8) scan->items[scan->count++] = item;
    return 1;
}

// `part` out of a pocket that holds `before`. Nothing is written unless there is one stack of cash and it holds exactly
// what the game says the pocket does.
const char* takeRaw(const Pocket& pocket, int64_t before, int64_t part) {
    using CurrencyDef = void* (*)(uint32_t);
    using ForEach = void (*)(uintptr_t, void*, void*);
    using Cash = int64_t(*)(uintptr_t);
    using Balance = int64_t(*)();
    using Hud = void (*)(int64_t, int64_t, int64_t, int64_t);
    __try {
        void* def = reinterpret_cast<CurrencyDef>(g_base + kCurrencyDef)(kWalletBucket);
        if (!def) return "not_ready";
        Scan scan{};
        scan.lookup = reinterpret_cast<ItemLookup>(g_base + kItemLookup);
        Callback callback{};
        callback.payload[0] = &scan;
        callback.invoke = reinterpret_cast<void*>(&collectCash);
        callback.copy = reinterpret_cast<void*>(g_base + kCopy16);
        callback.destroy = reinterpret_cast<void*>(g_base + kNoop);
        reinterpret_cast<ForEach>(g_base + kForEach)(pocket.inventory, def, &callback);
        if (scan.count != 1) return "no_wallet";
        const uintptr_t item = scan.items[0];
        const uintptr_t itemDef = *reinterpret_cast<const uintptr_t*>(item + kItemDef);
        if (!itemDef || *reinterpret_cast<const uint32_t*>(itemDef + kDefType) != kCashItem) return "no_wallet";
        volatile int64_t* quantity = reinterpret_cast<volatile int64_t*>(item + kItemQuantity);
        if (*quantity != before) return "refused";
        *quantity = before - part;
        if (reinterpret_cast<Cash>(g_base + kInventoryCash)(pocket.inventory) != before - part) {
            *quantity = before;
            return "refused";
        }
        // The number on the screen: only when the game's own balance is this pocket's.
        const int64_t shown = reinterpret_cast<Balance>(g_base + kCash)();
        if (shown == before - part)
            reinterpret_cast<Hud>(g_base + kHud)(reinterpret_cast<Balance>(g_base + kTotal)(), shown,
                                                reinterpret_cast<Balance>(g_base + kStash)(), reinterpret_cast<Balance>(g_base + kBank)());
        return nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_take = false;
        return faulted();
    }
}

}  // namespace

const char* init(uintptr_t image, uint32_t build) {
    g_base = 0;
    if (!image || build != kBuild) return "game_build";
    for (const Signature& s : kSignatures)
        if (!matches(image + s.rva, s.bytes)) return s.name;
    g_base = image;
    return nullptr;
}

const char* cash(const void* ped, int64_t& amount) {
    if (!g_base) return "unsupported";
    Pocket pocket{};
    return readRaw(ped, pocket, amount);
}

const char* add(const void* ped, int64_t amount, int64_t& paid) {
    paid = 0;
    if (amount < 1) return "invalid_amount";
    if (!g_base) return "unsupported";
    Pocket pocket{};
    int64_t before = 0;
    if (const char* error = readRaw(ped, pocket, before)) return error;
    const uint64_t now = GetTickCount64();
    if (booking(g_paidAt, g_paidBefore, now, before)) return "busy";
    const int64_t part = fits(before, amount);
    if (!part) return "wallet_full";
    if (const char* error = payRaw(pocket, part)) return error;
    g_paidAt = now;
    g_paidBefore = before;
    paid = part;
    return nullptr;
}

const char* takeInit() {
    g_take = false;
    if (!g_base) return "game_build";
    for (const Signature& s : kTakeSignatures)
        if (!matches(g_base + s.rva, s.bytes)) return s.name;
    g_take = true;
    return nullptr;
}

const char* take(const void* ped, int64_t amount, int64_t& taken) {
    taken = 0;
    if (amount < 1) return "invalid_amount";
    if (!g_base || !g_take) return "unsupported";
    Pocket pocket{};
    int64_t before = 0;
    if (const char* error = readRaw(ped, pocket, before)) return error;
    if (booking(g_paidAt, g_paidBefore, GetTickCount64(), before)) return "busy";
    const int64_t part = leaves(before, amount);
    if (!part) return "wallet_empty";
    if (const char* error = takeRaw(pocket, before, part)) return error;
    g_paidAt = 0;  // booked: less cash than before that payment is our doing, not a payment on its way
    taken = part;
    return nullptr;
}

const char* set(const void* ped, int64_t amount, int64_t& target) {
    target = 0;
    if (amount < 0) return "invalid_amount";
    int64_t now = 0, moved = 0;
    if (const char* error = cash(ped, now)) return error;
    const int64_t wanted = amount > kPocketLimit ? kPocketLimit : amount;
    if (wanted > now) {
        if (const char* error = add(ped, wanted - now, moved)) return error;
        target = now + moved;
        return nullptr;
    }
    if (booking(g_paidAt, g_paidBefore, GetTickCount64(), now)) return "busy";
    if (leaves(now, now - wanted))
        if (const char* error = take(ped, now - wanted, moved)) return error;
    target = now - moved;
    return nullptr;
}
}  // namespace native_wallet
