// Included inside vimp.cpp's anonymous namespace. See docs/ENGINE-ADDRESSES.md.
// Resolve the panel anew on the script thread. The HUD can be replaced during a session.
#pragma once

namespace minimap_offset {

template<class T> T field(uintptr_t object, size_t offset) {
    return *reinterpret_cast<const T*>(object + offset);
}

uintptr_t resolve(uintptr_t base) {
    const auto manager = field<uintptr_t>(base, 0x74FC260);
    if (!manager) return 0;
    const auto binding = field<uintptr_t>(manager, 0x4E0);
    if (!binding || field<uintptr_t>(binding, 0) != binding - 0x40 ||
        field<uintptr_t>(binding - 0x40, 0) != base + 0x61B6DF0) return 0;
    const auto handle = field<uintptr_t>(binding - 0x40, 0x30);
    if (!handle) return 0;
    const auto panel = field<uintptr_t>(handle, 0x10);
    if (!panel || field<uintptr_t>(panel, 0x78) != handle) return 0;

    // Case-sensitive names from the HUD, up to SFZ_ContentArea.
    constexpr struct { uintptr_t type; uint32_t name; } path[] = {
        {0x6310470, 0xAA6D871E}, // PAN_MinimapContainer
        {0x631AD00, 0x26269827}, // STACK_BottomLeftCorner
        {0x6310470, 0xA9066DF6}, // PAN_BottomLeftCorner
        {0x6312440, 0xFE95B939}, // VB_BottomLeftCorner
        {0x61A16D0, 0x8A596BB3}, // SFZ_ContentArea
    };
    auto node = panel;
    for (const auto& item : path) {
        if (!node || field<uintptr_t>(node, 0) != base + item.type ||
            field<uint32_t>(node, 0x134) != item.name) return 0;
        node = field<uintptr_t>(node, 0x70);
    }
    return panel;
}

// Track each margin independently so a partial write can also be restored.
struct Margin {
    uintptr_t previous = 0;
    float written = 0;

    bool update(uintptr_t base, uintptr_t panel, size_t offset, int delta) {
        if (!delta && !previous) return true;
        constexpr float stock = -80.f;
        const float current = field<float>(panel, offset);
        if (current != stock && (panel != previous || current != written)) return false;
        const float target = stock + delta;
        if (current != target) {
            if (resolve(base) != panel) return false;
            LONG before, after;
            memcpy(&before, &current, sizeof before);
            memcpy(&after, &target, sizeof after);
            if (InterlockedCompareExchange(reinterpret_cast<volatile LONG*>(panel + offset), after, before) != before)
                return false;
        }
        previous = delta ? panel : 0;
        written = target;
        return true;
    }
};

Margin left, bottom;

bool apply(uintptr_t base, map_layout::Offset amount) {
    __try {
        const auto panel = resolve(base);
        if (!panel) return false;
        const bool x = left.update(base, panel, 0x30, amount.x);
        const bool y = bottom.update(base, panel, 0x3C, amount.y);
        return x && y;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void frame(uint64_t now) {
    static uint64_t next = 0;
    static map_layout::Offset applied;
    if (now < next) return;
    next = now + 250;
    const auto amount = map_layout::minimapOffset();
    if (!amount.x && !amount.y && !left.previous && !bottom.previous) return;
    if (::vimp::gamehost::runtime_info().game_build_stamp() != 1794606036u) return;
    const auto base = reinterpret_cast<uintptr_t>(vimp::host::gameBase());
    if (base && apply(base, amount) && !(applied == amount)) {
        applied = amount;
        logf("minimap: offset (%d, %d)", amount.x, amount.y);
    }
}

}  // namespace minimap_offset
