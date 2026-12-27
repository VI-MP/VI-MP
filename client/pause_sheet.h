// A resource's own pages of the pause menu (SetPauseMenuPage), in the look of the game's Settings: its background and
// list on the left, and on the right, for the entry in focus, either keys with what they do (as Settings > Control
// schemes) or a text (as Settings describes an option), with a picture of the resource if it gives one. The game draws
// them from its own styles: pausemenu.h hands it the layout, and pm::Page::finish calls finish() on each page.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "third_party/modsdk/rbf.h"

namespace pause_sheet {

// What fits on the screen: nothing on the right scrolls.
constexpr size_t kMostGroups = 10, kMostKeys = 22, kMostText = 96, kMostWords = 2000, kMostSheets = 4;
constexpr long kMostRows = 24;

struct Picture {
    std::string name;  // the texture's and its dictionary's (map_picture::addWhole)
    uint32_t width = 0, height = 0;
};
struct Key {
    std::string cap, text;
    Picture picture;  // of the key; the cap's words in a plain one when empty
};
struct Group {
    std::string label;    // in the list
    std::string title;    // over the keys; the label when empty
    Picture picture;      // between the two columns of keys, where the game's page has the controller
    std::vector<Key> keys;
    std::string text;  // instead of keys; '\n' starts a new line
};
struct Sheet {
    std::string title;    // the menu's entry, and the page's header
    std::string heading;  // over the list; none when empty
    std::string icon;     // of the game's pausemenu_textures; Settings' own when empty
    std::vector<Group> groups;
};

// One page per resource and id. Null on success, or the reason. The menu shows it the next time it opens.
const char* set(const void* owner, std::string_view id, Sheet sheet);
void remove(const void* owner, std::string_view id);
void release(const void* owner);
std::vector<Sheet> all();

// Turns a page made from Game's subscreen (`page`, called `name`, its entries PREFAB_List_Item_Vimp_<n>) into the sheet.
bool finish(modsdk::rbf::Node& page, const std::string& name, const Sheet& sheet, std::string* error);

}  // namespace pause_sheet
