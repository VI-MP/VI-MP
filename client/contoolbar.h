// Local F8 toolbar state and geometry, independent of Win32 and the game.
#pragma once
#include <algorithm>

namespace contoolbar {

struct Item { const char* label; const char* command; };
struct Menu { const char* label; const Item* items; int count; };
inline constexpr Item quit[] = {{"Quit game...", nullptr}};
inline constexpr Item confirm[] = {{"Cancel", nullptr}, {"Quit game", "quit"}};
inline constexpr Item debug[] = {{"NUI DevTools", "nui_devtools"}, {"Debug overlay", "debug"},
                                 {"Prompt logging", "prompt_debug"}, {"Show client log", "console_log toggle"}};
inline constexpr Item tools[] = {{"Resource monitor", "resmon"}, {"Open client log", "open_log"},
                                 {"NUI performance trace", "nui_profile"},
                                 {"Clear console", "clear"}, {"List commands", "cmdlist"}};
inline constexpr Item overlays[] = {{"FPS counter", "fps"}, {"Performance strip", "cl_drawperf"},
                                    {"Performance graphs", "perfgraph"}, {"Network graphs", "netgraph"},
                                    {"Network latency", "ping"}};
inline constexpr Menu menus[] = {{"Quit", quit, 1}, {"Debug", debug, 4}, {"Tools", tools, 5}, {"Overlays", overlays, 5}};
inline constexpr int menuCount = static_cast<int>(sizeof(menus) / sizeof(menus[0]));

struct Bounds {
    float x = 0, y = 0, w = 0, h = 0;
    bool has(float px, float py) const { return px >= x && py >= y && px < x + w && py < y + h; }
};

struct Layout {
    float x, y, width, row, tab, popup;
    Layout(float x_, float y_, float w, float row_, float tab_, float popup_)
        : x(x_), y(y_), width(w), row(row_), tab(std::min(tab_, w / menuCount)), popup(std::min(w, popup_)) {}
    Bounds header(int i) const { return {x + i * tab, y, tab, row}; }
    Bounds entry(int m, int i) const {
        return {std::min(header(m).x, x + width - popup), y + row * (i + 1), popup, row};
    }
};

// Where the toolbar's pointer is, in pixels of the game's client area. Windows' cursor while the game shows it. A game
// that steers the camera hides it and may hold it in place: then the raw motion kept from the game moves ours, or, when
// none comes that way, the steps Windows' cursor makes.
struct Pointer {
    float x = 0, y = 0;
    int osX = 0, osY = 0;
    bool placed = false, raw = false;
    void reset() { placed = raw = false; }
    void step(int ox, int oy, bool visible, int dx, int dy, float w, float h) {
        const bool osMoved = placed && (ox != osX || oy != osY), rawMoved = dx || dy;
        if (!placed || (visible && (osMoved || !rawMoved))) {
            x = static_cast<float>(ox);
            y = static_cast<float>(oy);
        } else if (rawMoved) {
            raw = true;
            x += dx;
            y += dy;
        } else if (!raw && osMoved) {
            x += ox - osX;
            y += oy - osY;
        }
        if (!visible) {  // ours cannot leave the game; Windows' can
            x = std::clamp(x, 0.0f, std::max(0.0f, w - 1));
            y = std::clamp(y, 0.0f, std::max(0.0f, h - 1));
        }
        osX = ox;
        osY = oy;
        placed = true;
    }
};

struct State {
    int menu = -1;
    int row = 0;
    bool confirming = false;
    int pressed = -1;
    bool wasDown = false;

    int count() const { return menu < 0 ? 0 : confirming ? 2 : menus[menu].count; }
    const Item& item(int i) const { return confirming ? confirm[i] : menus[menu].items[i]; }

    void select(int i) { menu = i; row = 0; confirming = false; pressed = -1; }
    void hide() { select(-1); pressed = -1; }
    void reset() { hide(); wasDown = true; } // Opening while held cannot activate a menu item.
    void nextMenu(int step) {
        select(menu < 0 ? (step < 0 ? menuCount - 1 : 0) : (menu + step + menuCount) % menuCount);
    }
    void nextRow(int step) {
        const int n = count();
        if (n) row = (row + step + n) % n;
    }
    const char* activate() {
        if (menu < 0) return nullptr;
        if (menu == 0 && !confirming) {
            confirming = true;
            row = 0;  // Keyboard Enter again defaults to Cancel.
            return nullptr;
        }
        const char* command = item(row).command;
        hide();
        return command;
    }
    int hit(const Layout& l, float x, float y) const {
        for (int i = 0; i < menuCount; ++i)
            if (l.header(i).has(x, y)) return i;
        for (int i = 0; i < count(); ++i)
            if (l.entry(menu, i).has(x, y)) return menuCount + i;
        return -1;
    }
    const char* pointer(const Layout& l, float x, float y, bool down, bool valid) {
        if (!valid) { pressed = -1; wasDown = down; return nullptr; }
        const int over = hit(l, x, y);
        if (down && !wasDown) pressed = over;
        const bool released = !down && wasDown && pressed >= 0 && pressed == over;
        if (!down) pressed = -1;
        wasDown = down;
        if (!released) return nullptr;
        if (over < menuCount) {
            select(menu == over ? -1 : over);
            return nullptr;
        }
        row = over - menuCount;
        return activate();
    }
};

}  // namespace contoolbar
