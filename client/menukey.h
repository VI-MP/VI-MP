// Which key opens VI:MP in the game: the launcher's page, and with Shift the settings menu (settings.h). No game and no
// Windows here: menukey_test.cpp.
#pragma once

namespace menukey {

constexpr int kDefault = 0x71;  // VK_F2

struct Binding {
    int key = kDefault;
    bool alone = true;  // false: only with Shift, or while a page asks for the microphone, the webcam or the network

    constexpr bool operator==(const Binding& b) const { return key == b.key && alone == b.alone; }
};

// `mine`: menu_key as keyByName reads it. A key of the player's own wins, then the server's vimp_menu_key (`server`: its
// key, 0 when it has none or it is not a key; `none`: it says "none"), then F2. F2 in vimp.ini is not a choice of the
// player's: the launcher writes the default down when it saves. With "none" the key by itself is the resources', and
// Shift with it still opens the menu: what a page may use (nui_media.h) stays the player's to see and take back.
constexpr Binding inForce(int mine, int server, bool none) {
    if (mine && mine != kDefault) return {mine, true};
    if (none) return {kDefault, false};
    return {server ? server : kDefault, true};
}

// Whether a press of the key is for VI:MP.
constexpr bool opens(const Binding& b, bool shift, bool pageAsks) { return b.alone || shift || pageAsks; }

}  // namespace menukey
