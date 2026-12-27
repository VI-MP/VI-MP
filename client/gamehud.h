#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace gamehud {

enum class Pack : uint8_t { Hud, Navigation, Notifications, Progress, Controls, None };
constexpr int kPackCount = 5;
constexpr const char* kPackConvar[kPackCount] = {
    "vimp_game_hud", "vimp_game_navigation", "vimp_game_notifications", "vimp_game_progress", "vimp_game_controls",
};

constexpr uint32_t kBuild = 1794606036u;
constexpr uintptr_t kProfileHolder = 0x0AAD3CE0;
constexpr uintptr_t kSettingsGetter = 0x05073A10;
constexpr size_t kGetterSlot = 9;
constexpr uintptr_t kSettingsAt = 0x848;
constexpr size_t kSettingsSize = 0x800;
constexpr uint8_t kMaxValue = 3;
constexpr uint8_t kNo = 0xFF;  // the setting has no such value

struct Setting {
    uint16_t at;
    uint8_t off;       // kNo: it cannot be turned off
    Pack pack;         // None: only a script changes it (SetGameInterfaceOption)
    const char* name;  // for SetGameInterfaceOption
    uint8_t on = 1;    // kNo: "on" says nothing (a size, a shape)
    uint8_t last = 1;  // the highest value it has
};
constexpr Setting kSettings[] = {
    {0x318, 0, Pack::Hud, "vitals"},                                       // Player & vehicle status: player vitals
    {0x319, 0, Pack::Hud, "wanted_stars"},                                 // Player & vehicle status: wanted stars
    {0x31A, 0, Pack::Hud, "alerts"},                                       // Player & vehicle status: alert indicators
    {0x31B, 0, Pack::Hud, "money"},                                        // Player & vehicle status: money
    {0x31C, 0, Pack::Hud, "vehicle_info"},                                 // Player & vehicle status: vehicle name and state
    {0x36C, 0, Pack::Hud, "weapon_preview"},                               // Combat: weapon preview
    {0x36D, 0, Pack::Hud, "ammo"},                                         // Combat: ammo
    {0x36E, 0, Pack::Hud, "threats"},                                      // Combat: threat indicators
    {0x36F, 0, Pack::Hud, "damage_zones"},                                 // Combat: damage zone highlights
    {0x330, 2, Pack::Navigation, "minimap", 0, 2},                         // Navigation: minimap
    {0x334, 2, Pack::Navigation, "compass", 0, 2},                         // Navigation: compass
    {0x340, 2, Pack::Navigation, "gps_next_turn", 0, 2},                   // Navigation: GPS direction indicators
    {0x348, 1, Pack::Navigation, "world_markers", 0, 2},                   // Navigation: in-world markers
    {0x3F4, 2, Pack::Navigation, "door_markers", 0, 2},                    // Navigation: door indicators
    {0x3FC, 0, Pack::Navigation, "interaction_markers"},                   // Navigation: interaction indicators
    {0x371, 0, Pack::Notifications, "area_discovery"},                     // HUD notifications: area discovery
    {0x372, 0, Pack::Notifications, "area_name"},                          // HUD notifications: area name
    {0x373, 0, Pack::Notifications, "street_names"},                       // HUD notifications: street names
    {0x374, 0, Pack::Notifications, "news_feed"},                          // HUD notifications: news feed
    {0x375, 0, Pack::Notifications, "criminal_profile"},                   // HUD notifications: criminal profile
    {0x376, 0, Pack::Notifications, "relationship"},                       // HUD notifications: relationship
    {0x377, 0, Pack::Notifications, "help_messages"},                      // HUD notifications: help messages
    {0x378, 0, Pack::Notifications, "tips"},                               // HUD notifications: tips and reminders
    {0x379, 0, Pack::Notifications, "objective"},                          // HUD notifications: objective
    {0x37A, 0, Pack::Notifications, "mission_updates"},                    // HUD notifications: mission updates
    {0x37B, 0, Pack::Notifications, "phone_notifications"},                // HUD notifications: phone notifications
    {0x37C, 0, Pack::Progress, "progress"},                                // Progression notifications, with all of its sub-options
    {0x3D8, 0, Pack::Progress, "activity_scoreboard"},                     // Activities: mini scoreboard
    {0x3D9, 0, Pack::Progress, "activity_messages"},                       // Activities: center messages
    {0x3DA, 0, Pack::Progress, "activity_timer"},                          // Activities: timer and activity stats
    {0x3F1, 0, Pack::Controls, "controls"},                                // Controls: in-game controls
    {0x3F0, 0, Pack::Controls, "minigame_interface"},                      // Controls: mini-game interface
    {0x3F2, 0, Pack::Controls, "corner_interactions"},                     // Controls: bottom-right interactions
    {0x3FD, 0, Pack::Controls, "persistent_controls"},                     // Controls: persistent controls
    {0x33C, kNo, Pack::None, "minimap_size", kNo},                         // Navigation: minimap size, 0 default, 1 large
    {0x338, 0, Pack::None, "gps_route"},                                   // Navigation: GPS route
    {0x344, 0, Pack::None, "altimeter"},                                   // Navigation: altimeter
    {0x385, 0, Pack::None, "center_dot"},                                  // Reticle: dot always in the middle
    {0x388, kNo, Pack::None, "reticle_shape", kNo, 3},                     // Reticle: shape, in the menu's order
    {0x38C, kNo, Pack::None, "reticle_size", kNo},                         // Reticle: size, 0 default, 1 large
    {0x398, 0, Pack::None, "hit_markers"},                                 // Reticle: hit markers
    {0x399, 0, Pack::None, "aim_messages"},                                // Reticle: aiming messages
    {0x3A0, 3, Pack::None, "trajectory", kNo, 3},                          // Reticle: trajectory, in the menu's order
};
// On or off and nothing else: a script reads it as a boolean, any other as the game's number.
constexpr bool isSwitch(const Setting& s) { return s.off == 0 && s.last == 1; }
constexpr size_t kCount = sizeof(kSettings) / sizeof(kSettings[0]);

constexpr uint8_t bit(Pack p) { return p == Pack::None ? 0 : static_cast<uint8_t>(1u << static_cast<int>(p)); }

inline size_t countOff(uint8_t packsOff) {
    size_t n = 0;
    for (const Setting& s : kSettings)
        if (packsOff & bit(s.pack)) ++n;
    return n;
}

// What scripts ask of single settings (SetGameInterfaceOption): the latest resource to ask wins, and what it asked goes
// when it stops.
struct Asks {
    struct One {
        std::string owner;
        size_t setting;
        uint8_t value;
    };
    std::vector<One> all;

    static size_t find(const std::string& name) {
        for (size_t i = 0; i < kCount; ++i)
            if (name == kSettings[i].name) return i;
        return kCount;
    }
    static bool allowed(size_t i, long long value) { return i < kCount && value >= 0 && value <= kSettings[i].last; }

    void drop(const std::string& owner, size_t setting) {
        for (size_t i = all.size(); i-- > 0;)
            if (all[i].owner == owner && all[i].setting == setting) all.erase(all.begin() + static_cast<std::ptrdiff_t>(i));
    }
    void set(const std::string& owner, size_t setting, uint8_t value) {
        drop(owner, setting);
        all.push_back({owner, setting, value});
    }
    void ownerStopped(const std::string& owner) {
        for (size_t i = all.size(); i-- > 0;)
            if (all[i].owner == owner) all.erase(all.begin() + static_cast<std::ptrdiff_t>(i));
    }
};

// What each setting is held at: kNo, the player's own. A script's ask comes before the server's packs.
struct Want {
    uint8_t value[kCount];

    explicit Want(uint8_t packsOff = 0, const Asks* asks = nullptr) {
        for (size_t i = 0; i < kCount; ++i) value[i] = (packsOff & bit(kSettings[i].pack)) ? kSettings[i].off : kNo;
        if (asks)
            for (const Asks::One& a : asks->all) value[a.setting] = a.value;
    }
    bool any() const {
        for (uint8_t v : value)
            if (v != kNo) return true;
        return false;
    }
};

struct Hold {
    bool held[kCount] = {};
    uint8_t before[kCount] = {};
    uint8_t at[kCount] = {};  // the value held

    bool any() const {
        for (bool h : held)
            if (h) return true;
        return false;
    }

    bool apply(uint8_t* settings, const Want& want) {
        for (const Setting& s : kSettings)
            if (settings[s.at] > kMaxValue) return false;
        for (size_t i = 0; i < kCount; ++i) {
            uint8_t& v = settings[kSettings[i].at];
            if (want.value[i] != kNo) {
                if (!held[i]) {
                    before[i] = v;
                    held[i] = true;
                }
                at[i] = want.value[i];
                if (v != at[i]) v = at[i];
            } else if (held[i]) {
                v = before[i];
                held[i] = false;
            }
        }
        return true;
    }
    bool apply(uint8_t* settings, uint8_t packsOff) { return apply(settings, Want(packsOff)); }

    // What a setting is at now, and the player's own choice behind it. false: not a value of the game's.
    bool read(const uint8_t* settings, size_t i, uint8_t& now, uint8_t& own) const {
        if (i >= kCount || settings[kSettings[i].at] > kMaxValue) return false;
        now = settings[kSettings[i].at];
        own = held[i] ? before[i] : now;
        return true;
    }
};

// The player's own values, kept in a file from the moment a server changes a setting. The game may save its profile while
// we hold them (it does once the player changes any setting on such a server), and then the next start reads ours as the
// player's own. A value is dropped once a start finds the setting saved as the player had it, or once the player changes
// it while no server holds it.
struct Own {
    bool has[kCount] = {};
    uint8_t value[kCount] = {};
    uint8_t ours[kCount] = {};  // bit v: held at v at some time since the value was noted

    bool any() const {
        for (bool h : has)
            if (h) return true;
        return false;
    }

    // One "<offset> <value> <ours>" line each, in hex.
    std::string text() const {
        std::string out;
        char line[24];
        for (size_t i = 0; i < kCount; ++i) {
            if (!has[i]) continue;
            std::snprintf(line, sizeof line, "%03X %X %X\n", static_cast<unsigned>(kSettings[i].at), static_cast<unsigned>(value[i]),
                          static_cast<unsigned>(ours[i]));
            out += line;
        }
        return out;
    }

    // Lines that are not a setting of ours, or whose value it cannot have, are skipped.
    void read(const std::string& from) {
        *this = Own{};
        for (size_t p = 0; p < from.size();) {
            size_t e = from.find('\n', p);
            if (e == std::string::npos) e = from.size();
            const std::string line = from.substr(p, e - p);
            p = e + 1;
            unsigned offset = 0, v = 0, held = 0;
            const int n = std::sscanf(line.c_str(), "%x %x %x", &offset, &v, &held);
            if (n < 2 || v > kMaxValue || held > 0xF) continue;
            for (size_t i = 0; i < kCount; ++i) {
                if (kSettings[i].at != offset) continue;
                if (n == 2 && kSettings[i].off != kNo) held = 1u << kSettings[i].off;  // only the packs' Off then
                held &= ~(1u << v);
                if (held) {
                    has[i] = true;
                    value[i] = static_cast<uint8_t>(v);
                    ours[i] = static_cast<uint8_t>(held);
                }
            }
        }
    }

    // Once, before the first Hold::apply of a game: a setting saved as we held it gets the player's value again. How many did.
    size_t giveBack(uint8_t* settings) {
        size_t n = 0;
        for (const Setting& s : kSettings)
            if (settings[s.at] > kMaxValue) return 0;
        for (size_t i = 0; i < kCount; ++i) {
            if (!has[i]) continue;
            uint8_t& v = settings[kSettings[i].at];
            if (ours[i] & (1u << v)) {
                v = value[i];
                ++n;
            } else {
                has[i] = false;  // the game did not save ours
            }
        }
        return n;
    }

    // After every Hold::apply.
    void follow(const uint8_t* settings, const Hold& hold) {
        for (size_t i = 0; i < kCount; ++i) {
            if (hold.held[i]) {
                if (!has[i] || value[i] != hold.before[i]) {
                    value[i] = hold.before[i];
                    ours[i] = 0;
                }
                if (hold.at[i] != value[i]) ours[i] = static_cast<uint8_t>(ours[i] | (1u << hold.at[i]));
                has[i] = ours[i] != 0;
            } else if (has[i] && settings[kSettings[i].at] != value[i]) {
                has[i] = false;  // changed by the player
            }
        }
    }
};

}
