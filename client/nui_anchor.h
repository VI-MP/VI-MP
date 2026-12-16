// nui_anchor.h: world anchors, the parts with no game, no window and no Direct3D in them (docs/NUI.md).
//
// A resource page cannot follow the camera: a position a script sends it comes back as a picture some frames later (the
// message, the page's own frame, the capture, the copy). So the page draws a name tag or a prompt ONCE, at a fixed
// place of its sprite sheet (a second page of the resource, in a strip of the captured picture below what the screen
// shows: cli/src/nui_sheets.rs), and the script ties that piece of the sheet to a place in the world. Every frame the
// script thread works out where each anchor is on the screen (place(), the same projection
// GetScreenCoordFromWorldCoord gives scripts) and nui_frame.cpp draws the piece there from the texture it already has.
// Only a change of what the tag shows goes through the browser.
//
// Threads: the registry (Registry) belongs to the script thread; the render thread gets plain Sprites, copied under
// nui_surface.cpp's lock.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <map>
#include <string>
#include <vector>

namespace nuianchor {

// ---- limits -----------------------------------------------------------------------------------------------------
constexpr size_t kMaxPerResource = 128;
constexpr size_t kMaxSprites = 256;  // drawn in one frame, all resources together (the nearest)
constexpr size_t kMaxIdBytes = 64;
constexpr float kMaxDistance = 1000.0f;
constexpr float kMaxSide = 16384.0f;  // CSS pixels or pixels: nui.cpp takes no bigger picture either
constexpr float kMaxScale = 4.0f;
constexpr size_t kMaxSheets = 16;

struct Vec3 {
    float x = 0, y = 0, z = 0;
};

inline bool finite(float v, float limit) { return std::isfinite(v) && std::fabs(v) <= limit; }
inline bool finite(const Vec3& v, float limit) { return finite(v.x, limit) && finite(v.y, limit) && finite(v.z, limit); }

// ---- how the picture is laid out (FROM_LAYOUT, cli/src/nui_sheets.rs) ----------------------------------------------
struct Sheet {
    std::string res;
    int x = 0, y = 0, w = 0, h = 0;  // pixels of the picture
};
struct Layout {
    uint32_t w = 0, h = 0;          // the whole picture
    uint32_t viewW = 0, viewH = 0;  // the part the screen shows, at its top left
    float scale = 1;                // pixels per CSS pixel
    std::vector<Sheet> sheets;
    const Sheet* of(const std::string& res) const {
        for (const Sheet& s : sheets)
            if (s.res == res) return &s;
        return nullptr;
    }
};

// The frame's fields; false if they make no sense (nothing is used of it then).
inline bool parseLayout(const std::vector<std::string>& f, Layout& out) {
    if (f.size() < 5 || (f.size() - 5) % 5 != 0 || (f.size() - 5) / 5 > kMaxSheets) return false;
    auto num = [](const std::string& s, uint32_t& v) {
        if (s.empty() || s.size() > 5 || s.find_first_not_of("0123456789") != std::string::npos) return false;
        v = static_cast<uint32_t>(std::strtoul(s.c_str(), nullptr, 10));
        return v <= static_cast<uint32_t>(kMaxSide);
    };
    Layout l;
    if (!num(f[0], l.w) || !num(f[1], l.h) || !num(f[2], l.viewW) || !num(f[3], l.viewH)) return false;
    if (!l.viewW || !l.viewH || l.viewW > l.w || l.viewH > l.h) return false;
    l.scale = std::strtof(f[4].c_str(), nullptr);
    if (!(l.scale >= 0.25f && l.scale <= 16.0f)) return false;
    for (size_t i = 5; i < f.size(); i += 5) {
        uint32_t x, y, w, h;
        if (f[i].empty() || !num(f[i + 1], x) || !num(f[i + 2], y) || !num(f[i + 3], w) || !num(f[i + 4], h)) return false;
        if (!w || !h || x + w > l.w || y + h > l.h || y < l.viewH) return false;
        l.sheets.push_back(Sheet{f[i], static_cast<int>(x), static_cast<int>(y), static_cast<int>(w), static_cast<int>(h)});
    }
    out = std::move(l);
    return true;
}

// The last layouts heard. The helper says each before a picture of that size can come, and the picture's sections come
// from another thread of it, so the one for a picture is the newest of the picture's size.
class Layouts {
public:
    void add(Layout l) {
        all_.push_back(std::move(l));
        if (all_.size() > 8) all_.pop_front();
    }
    void clear() { all_.clear(); }
    const Layout* newest() const { return all_.empty() ? nullptr : &all_.back(); }
    const Layout* forPicture(uint32_t w, uint32_t h) const {
        for (auto it = all_.rbegin(); it != all_.rend(); ++it)
            if (it->w == w && it->h == h) return &*it;
        return nullptr;
    }

private:
    std::deque<Layout> all_;
};

// ---- an anchor, as a script gives it ------------------------------------------------------------------------------
struct Anchor {
    // Where: a place in the world, or an entity (a script handle; 0: none) and what is added to its position.
    int64_t entity = 0;
    int bone = -1;          // a ped's bone id: `at` is added to the bone's position instead (-1: none)
    bool relative = false;  // `at` turns with the entity (x right, y forward, z up); else along the world's axes
    Vec3 at;
    // What: a piece of the resource's sheet, in CSS pixels of it.
    float sx = 0, sy = 0, sw = 0, sh = 0;
    // The point of the piece that is put on the place: 0..1 of it (the default: the middle of its bottom edge).
    float pivotX = 0.5f, pivotY = 1.0f;
    float maxDistance = 50.0f;           // metres from the player; further away it is not drawn
    float fadeFrom = -1;                 // from here to maxDistance it fades out (-1: no fading)
    float scaleNear = 1, scaleFar = 1;   // its size at 0 m and at maxDistance
    float opacity = 1;
    bool keepOnScreen = false;           // in front but past the picture's edge: at the edge, instead of not drawn
};

// What is wrong with an anchor (nullptr: nothing). Everything a script gives goes through this.
inline const char* check(const Anchor& a) {
    if (!finite(a.at, 100000.0f)) return "the position is not a number or too far away";
    if (a.bone >= 0 && !a.entity) return "a bone needs an entity";
    if (a.relative && !a.entity) return "relative needs an entity";
    if (a.relative && a.bone >= 0) return "relative does not go with a bone";
    if (!finite(a.sx, kMaxSide) || !finite(a.sy, kMaxSide) || !finite(a.sw, kMaxSide) || !finite(a.sh, kMaxSide) || a.sx < 0 || a.sy < 0 ||
        a.sw < 1 || a.sh < 1)
        return "the sprite is not a rectangle of the sheet";
    if (!finite(a.pivotX, 16) || !finite(a.pivotY, 16)) return "the pivot is out of range";
    if (!std::isfinite(a.maxDistance) || a.maxDistance <= 0 || a.maxDistance > kMaxDistance) return "maxDistance is not in 0..1000";
    if (!finite(a.fadeFrom, kMaxDistance)) return "fadeFrom is out of range";
    if (!std::isfinite(a.scaleNear) || !std::isfinite(a.scaleFar) || a.scaleNear <= 0 || a.scaleFar <= 0 || a.scaleNear > kMaxScale || a.scaleFar > kMaxScale)
        return "the scale is not in 0..4";
    if (!std::isfinite(a.opacity) || a.opacity < 0 || a.opacity > 1) return "the opacity is not in 0..1";
    return nullptr;
}

// ---- one frame: from an anchor to a piece of the picture on the screen ------------------------------------------------
// What the projection says of a point.
struct Projected {
    enum Where { Behind, Outside, Inside } where = Behind;
    float x = 0, y = 0;  // 0..1 of the picture's width and height; past them when Outside
};

// For the render thread: a rectangle of the page's picture and where it goes, both in the picture's pixels (the view
// is stretched over the back buffer, as the page itself).
struct Sprite {
    int sx = 0, sy = 0, sw = 0, sh = 0;
    float x = 0, y = 0, w = 0, h = 0;
    float opacity = 1;
    float distance = 0;
};

inline float opacityAt(const Anchor& a, float d) {
    if (a.fadeFrom < 0 || d <= a.fadeFrom || a.fadeFrom >= a.maxDistance) return a.opacity;
    return a.opacity * std::clamp((a.maxDistance - d) / (a.maxDistance - a.fadeFrom), 0.0f, 1.0f);
}
inline float scaleAt(const Anchor& a, float d) {
    return a.scaleNear + (a.scaleFar - a.scaleNear) * std::clamp(d / a.maxDistance, 0.0f, 1.0f);
}

// False: nothing to draw of this anchor in this frame.
inline bool place(const Anchor& a, const Projected& p, float distance, const Layout& l, const Sheet& sheet, Sprite& out) {
    if (!(distance <= a.maxDistance)) return false;  // also when it is not a number
    if (p.where == Projected::Behind || !std::isfinite(p.x) || !std::isfinite(p.y)) return false;
    if (p.where == Projected::Outside && !a.keepOnScreen) return false;
    out.opacity = opacityAt(a, distance);
    if (out.opacity <= 0.004f) return false;  // under half a step of 8 bits
    // The piece, in the picture's pixels, never past its own sheet (another resource's is next to it).
    const int x0 = static_cast<int>(std::lround(a.sx * l.scale)), y0 = static_cast<int>(std::lround(a.sy * l.scale));
    const int x1 = std::min(static_cast<int>(std::lround((a.sx + a.sw) * l.scale)), sheet.w);
    const int y1 = std::min(static_cast<int>(std::lround((a.sy + a.sh) * l.scale)), sheet.h);
    if (x1 <= x0 || y1 <= y0) return false;
    out.sx = sheet.x + x0;
    out.sy = sheet.y + y0;
    out.sw = x1 - x0;
    out.sh = y1 - y0;
    const float scale = scaleAt(a, distance);
    const float vw = static_cast<float>(l.viewW), vh = static_cast<float>(l.viewH);
    out.w = static_cast<float>(out.sw) * scale;
    out.h = static_cast<float>(out.sh) * scale;
    out.x = std::clamp(p.x, -4.0f, 5.0f) * vw - a.pivotX * out.w;
    out.y = std::clamp(p.y, -4.0f, 5.0f) * vh - a.pivotY * out.h;
    if (a.keepOnScreen) {
        out.x = std::clamp(out.x, 0.0f, std::max(0.0f, vw - out.w));
        out.y = std::clamp(out.y, 0.0f, std::max(0.0f, vh - out.h));
    }
    // At its own size a piece lies on whole pixels, so its text is as sharp as on the page.
    if (std::fabs(scale - 1.0f) < 0.001f) {
        out.x = std::round(out.x);
        out.y = std::round(out.y);
    }
    if (out.x >= vw || out.y >= vh || out.x + out.w <= 0 || out.y + out.h <= 0) return false;
    out.distance = distance;
    return true;
}

// The nearest kMaxSprites, the furthest first (a near tag is drawn over a far one).
inline void order(std::vector<Sprite>& s) {
    std::stable_sort(s.begin(), s.end(), [](const Sprite& a, const Sprite& b) { return a.distance > b.distance; });
    if (s.size() > kMaxSprites) s.erase(s.begin(), s.end() - static_cast<std::ptrdiff_t>(kMaxSprites));
}

// ---- what the resources registered (script thread) ----------------------------------------------------------------
class Registry {
public:
    // nullptr: kept (a new one, or in place of the one with that id); else why not, and nothing changed.
    const char* set(const std::string& res, const std::string& id, const Anchor& a) {
        if (id.empty() || id.size() > kMaxIdBytes) return "the id is empty or longer than 64 bytes";
        if (const char* why = check(a)) return why;
        auto& of = all_[res];
        auto it = of.find(id);
        if (it != of.end()) {
            it->second = a;
            return nullptr;
        }
        if (of.size() >= kMaxPerResource) return "the resource has 128 anchors already";
        of.emplace(id, a);
        return nullptr;
    }
    bool remove(const std::string& res, const std::string& id) {
        auto r = all_.find(res);
        if (r == all_.end() || !r->second.erase(id)) return false;
        if (r->second.empty()) all_.erase(r);
        return true;
    }
    // The resource stopped, or takes all of its anchors away.
    void drop(const std::string& res) { all_.erase(res); }
    void clear() { all_.clear(); }
    bool empty() const { return all_.empty(); }
    size_t count(const std::string& res) const {
        auto r = all_.find(res);
        return r == all_.end() ? 0 : r->second.size();
    }

    // This frame's sprites. `where(anchor, Vec3&)`: the anchor's place now (false: its entity is gone or not here).
    // `project(Vec3)`: that point on the screen. `me`: the player's place, which distances are from. The game is
    // asked nothing for a resource with no sheet in the picture, and no projection for an anchor too far away.
    template <class Where, class Project>
    void sprites(const Layout& l, const Vec3& me, Where&& where, Project&& project, std::vector<Sprite>& out) const {
        out.clear();
        for (const auto& [res, of] : all_) {
            const Sheet* sheet = l.of(res);
            if (!sheet) continue;
            for (const auto& [id, a] : of) {
                Vec3 at;
                if (!where(a, at) || !finite(at, 1.0e6f)) continue;
                const float dx = at.x - me.x, dy = at.y - me.y, dz = at.z - me.z;
                const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (!(d <= a.maxDistance)) continue;
                Sprite s;
                if (place(a, project(at), d, l, *sheet, s)) out.push_back(s);
            }
        }
        order(out);
    }

private:
    std::map<std::string, std::map<std::string, Anchor>> all_;
};

}  // namespace nuianchor
