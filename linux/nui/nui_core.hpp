// SPDX-License-Identifier: GPL-3.0-or-later
// The parts of the Linux page helper (nui_helper.cpp) that need neither GTK nor WebKit, so they can be tested alone:
// the frames the game and the helper exchange (client/nui.cpp has the Windows side of the same protocol), the files
// a page is served from, and the changed part of the picture.
#pragma once

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace vimp_nui {

// Frame kinds: client/nui.cpp. FROM_PIXELS is the Linux helper's own: the pictures travel in the same pipe as
// everything else, where the Windows helper hands them over in shared memory.
enum : uint8_t {
    TO_FILE = 1,
    TO_PAGE = 2,
    TO_DROP = 3,
    TO_MESSAGE = 4,
    TO_FOCUS = 5,
    TO_REPLY = 6,
    TO_PFILE = 7,  // the player's own pages: name, path, bytes
    TO_PPAGE = 8,  // name, path
    TO_PDROP = 9,  // name
    TO_PMESSAGE = 12,  // name, json
    TO_DEVTOOLS = 14,
    TO_MOUSE = 19,  // fields: "m" x y (moved), "d" x y button, "u" x y button (1 left, 2 right, 3 middle), "w" x y notches
    TO_KEY = 20,    // fields: a Windows virtual key and "1" (down) or "0" (up): the keys that are not text
    TO_TEXT = 21,   // fields: what was typed, UTF-8
    TO_SIZE = 18,  // fields: width and height as decimal text; the picture is drawn again at that size
    FROM_CALL = 10,
    FROM_HELLO = 11,
    FROM_LOG = 13,
    FROM_CONSOLE = 22,  // fields: the resource, the level ("0" log, "1" warn, "2" error), the text. 17 is FROM_PIXELS here.
    FROM_PIXELS = 17,  // fields: a rectangle (x, y, w, h as four u32), then w*h*4 bytes of straight RGBA
};

constexpr uint32_t kMaxFrameBytes = 64u * 1024u * 1024u;

struct Frame {
    uint8_t kind = 0;
    std::vector<std::string> fields;
};

inline void putU32(std::string &out, uint32_t v) { out.append(reinterpret_cast<const char *>(&v), 4); }

// u32 length, then the body: u8 kind, then each field as a u32 length and its bytes.
inline std::string encode(uint8_t kind, const std::vector<std::string_view> &fields) {
    size_t body = 1;
    for (const auto &f : fields) body += 4 + f.size();
    std::string out;
    out.reserve(4 + body);
    putU32(out, static_cast<uint32_t>(body));
    out.push_back(static_cast<char>(kind));
    for (const auto &f : fields) {
        putU32(out, static_cast<uint32_t>(f.size()));
        out.append(f.data(), f.size());
    }
    return out;
}

class FrameReader {
public:
    void feed(const char *data, size_t n) { buf_.append(data, n); }
    bool bad() const { return bad_; }
    // The next whole frame, or false when more bytes are needed (or the stream is bad).
    bool take(Frame *out) {
        if (bad_ || buf_.size() - off_ < 4) return false;
        uint32_t len;
        std::memcpy(&len, buf_.data() + off_, 4);
        if (len > kMaxFrameBytes) {
            bad_ = true;
            return false;
        }
        if (buf_.size() - off_ - 4 < len) return false;
        const char *p = buf_.data() + off_ + 4;
        size_t n = len;
        out->fields.clear();
        out->kind = n ? static_cast<uint8_t>(*p) : 0;
        if (n) {
            ++p;
            --n;
        }
        while (n >= 4) {
            uint32_t fl;
            std::memcpy(&fl, p, 4);
            p += 4;
            n -= 4;
            if (fl > n) {
                bad_ = true;
                return false;
            }
            out->fields.emplace_back(p, fl);
            p += fl;
            n -= fl;
        }
        off_ += 4 + len;
        if (off_ >= 65536 && off_ * 2 >= buf_.size()) {
            buf_.erase(0, off_);
            off_ = 0;
        } else if (off_ == buf_.size()) {
            buf_.clear();
            off_ = 0;
        }
        return true;
    }

private:
    std::string buf_;
    size_t off_ = 0;
    bool bad_ = false;
};

inline std::string lower(std::string s) {
    for (char &c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// The file a page asks for as it is kept: no query, no fragment, percent-decoded, lower case, no leading slash.
// Empty when it would leave the resource's folder.
inline std::string normalizePath(std::string_view url_path) {
    std::string p(url_path);
    p = p.substr(0, p.find_first_of("?#"));
    std::string d;
    for (size_t i = 0; i < p.size(); ++i) {
        if (p[i] == '%' && i + 2 < p.size() && std::isxdigit(static_cast<unsigned char>(p[i + 1])) &&
            std::isxdigit(static_cast<unsigned char>(p[i + 2]))) {
            d.push_back(static_cast<char>(std::stoi(p.substr(i + 1, 2), nullptr, 16)));
            i += 2;
        } else {
            d.push_back(p[i]);
        }
    }
    for (char &c : d)
        if (c == '\\') c = '/';
    size_t start = 0;
    while (start < d.size() && d[start] == '/') ++start;
    d = lower(d.substr(start));
    size_t at = 0;
    while (at <= d.size()) {
        size_t next = d.find('/', at);
        const std::string part = d.substr(at, next == std::string::npos ? std::string::npos : next - at);
        if (part == "..") return "";
        if (next == std::string::npos) break;
        at = next + 1;
    }
    return d;
}

inline const char *mimeFor(const std::string &path) {
    const size_t dot = path.rfind('.');
    const std::string ext = dot == std::string::npos ? "" : lower(path.substr(dot + 1));
    static const std::map<std::string, const char *> m = {
        {"html", "text/html; charset=utf-8"}, {"htm", "text/html; charset=utf-8"},
        {"css", "text/css; charset=utf-8"},   {"js", "text/javascript; charset=utf-8"},
        {"mjs", "text/javascript; charset=utf-8"}, {"json", "application/json; charset=utf-8"},
        {"png", "image/png"},   {"jpg", "image/jpeg"}, {"jpeg", "image/jpeg"}, {"gif", "image/gif"},
        {"webp", "image/webp"}, {"svg", "image/svg+xml"}, {"ico", "image/x-icon"},
        {"ttf", "font/ttf"},    {"otf", "font/otf"},   {"woff", "font/woff"}, {"woff2", "font/woff2"},
        {"mp3", "audio/mpeg"},  {"ogg", "audio/ogg"},  {"wav", "audio/wav"},  {"mp4", "video/mp4"},
        {"webm", "video/webm"}, {"txt", "text/plain; charset=utf-8"}, {"wasm", "application/wasm"},
    };
    auto it = m.find(ext);
    return it == m.end() ? "application/octet-stream" : it->second;
}

// `nui://<resource>/` becomes the page address of that resource's own files (vnui://cfx-nui-<resource>/), in HTML and
// CSS. A host that is not a resource name (letters, digits, - and _) is left alone.
inline std::string rewriteNuiUrls(const std::string &text) {
    std::string lowered = lower(text);
    if (lowered.find("nui://") == std::string::npos) return text;
    std::string out;
    out.reserve(text.size() + 32);
    size_t i = 0;
    while (i < text.size()) {
        if (i + 6 <= text.size() && lowered.compare(i, 6, "nui://") == 0) {
            size_t j = i + 6;
            while (j < text.size() && (std::isalnum(static_cast<unsigned char>(text[j])) || text[j] == '-' || text[j] == '_')) ++j;
            if (j > i + 6 && j < text.size() && text[j] == '/') {
                out += "vnui://cfx-nui-";
                out += lower(text.substr(i + 6, j - i - 6));
                i = j;
                continue;
            }
        }
        out.push_back(text[i++]);
    }
    return out;
}

// The shim goes first inside the page's <head> (or after <html>, or in front of everything when there is neither).
inline std::string injectShim(const std::string &html, const std::string &shim_script) {
    const std::string tag = "<script>" + shim_script + "</script>";
    const std::string low = lower(html);
    size_t at = low.find("<head");
    if (at != std::string::npos && (low.size() <= at + 5 || low[at + 5] == '>' || std::isspace(static_cast<unsigned char>(low[at + 5])))) {
        const size_t close = low.find('>', at);
        if (close != std::string::npos) return html.substr(0, close + 1) + tag + html.substr(close + 1);
    }
    at = low.find("<html");
    if (at != std::string::npos) {
        const size_t close = low.find('>', at);
        if (close != std::string::npos) return html.substr(0, close + 1) + tag + html.substr(close + 1);
    }
    return tag + html;
}

// A JavaScript string literal for `s` (a resource name, a path, a text).
inline std::string jsString(const std::string &s) {
    std::string o = "\"";
    for (unsigned char c : s) {
        switch (c) {
        case '"': o += "\\\""; break;
        case '\\': o += "\\\\"; break;
        case '\n': o += "\\n"; break;
        case '\r': o += "\\r"; break;
        case '\t': o += "\\t"; break;
        default:
            if (c < 0x20) {
                char b[8];
                std::snprintf(b, sizeof b, "\\u%04x", c);
                o += b;
            } else {
                o.push_back(static_cast<char>(c));
            }
        }
    }
    return o + "\"";
}

struct Rect {
    int x = 0, y = 0, w = 0, h = 0;
    bool empty() const { return w <= 0 || h <= 0; }
};

// The smallest rectangle holding every pixel that differs between two w*h pictures of 4 bytes a pixel.
inline Rect diffBox(const uint8_t *prev, const uint8_t *cur, int w, int h) {
    int top = -1, bottom = -1, left = w, right = -1;
    const size_t stride = static_cast<size_t>(w) * 4;
    for (int y = 0; y < h; ++y) {
        const uint8_t *a = prev + y * stride, *b = cur + y * stride;
        if (std::memcmp(a, b, stride) == 0) continue;
        if (top < 0) top = y;
        bottom = y;
        int x0 = 0;
        while (x0 < w && std::memcmp(a + x0 * 4, b + x0 * 4, 4) == 0) ++x0;
        int x1 = w - 1;
        while (x1 > x0 && std::memcmp(a + x1 * 4, b + x1 * 4, 4) == 0) --x1;
        left = std::min(left, x0);
        right = std::max(right, x1);
    }
    if (top < 0) return {};
    return {left, top, right - left + 1, bottom - top + 1};
}

// Cairo's ARGB32 (premultiplied, bytes B G R A) of the rectangle `r` to what the host's canvas takes: straight RGBA.
inline void toStraightRgba(const uint8_t *src, size_t stride, const Rect &r, uint8_t *out) {
    for (int y = 0; y < r.h; ++y) {
        const uint8_t *s = src + (static_cast<size_t>(r.y) + y) * stride + static_cast<size_t>(r.x) * 4;
        uint8_t *o = out + static_cast<size_t>(y) * r.w * 4;
        for (int x = 0; x < r.w; ++x, s += 4, o += 4) {
            const uint32_t a = s[3];
            if (a == 0 || a == 255) {
                o[0] = s[2];
                o[1] = s[1];
                o[2] = s[0];
            } else {
                o[0] = static_cast<uint8_t>(std::min<uint32_t>(255, (s[2] * 255u + a / 2) / a));
                o[1] = static_cast<uint8_t>(std::min<uint32_t>(255, (s[1] * 255u + a / 2) / a));
                o[2] = static_cast<uint8_t>(std::min<uint32_t>(255, (s[0] * 255u + a / 2) / a));
            }
            o[3] = static_cast<uint8_t>(a);
        }
    }
}

// The name of one of the player's own pages: 2 to 48 of a-z, 0-9, - and _, not starting with - or _.
inline bool validPersonalName(const std::string &s) {
    if (s.size() < 2 || s.size() > 48) return false;
    if (!(std::islower(static_cast<unsigned char>(s[0])) || std::isdigit(static_cast<unsigned char>(s[0])))) return false;
    for (unsigned char c : s)
        if (!(std::islower(c) || std::isdigit(c) || c == '-' || c == '_')) return false;
    return true;
}

// A file path inside a page's folder: relative, forward slashes, no empty, . or .. parts and nothing a file name
// cannot hold.
inline bool validFilePath(const std::string &s) {
    if (s.empty() || s.size() > 260 || s[0] == '/') return false;
    size_t at = 0;
    for (;;) {
        const size_t next = s.find('/', at);
        const std::string part = s.substr(at, next == std::string::npos ? std::string::npos : next - at);
        if (part.empty() || part == "." || part == "..") return false;
        for (unsigned char c : part)
            if (c < 0x20 || c == 0x7f || std::strchr("\\:*?\"<>|", c)) return false;
        if (next == std::string::npos) return true;
        at = next + 1;
    }
}

// What a page may ask the player's system to open: an https, http or discord address, no spaces or shell-ish
// characters, at most 2048 bytes.
inline bool externalLinkAllowed(const std::string &url) {
    if (url.empty() || url.size() > 2048) return false;
    for (unsigned char c : url)
        if (c < 0x20 || c == 0x7f || c == ' ' || std::strchr("\"<>\\^`|", c)) return false;
    const size_t colon = url.find(':');
    if (colon == std::string::npos) return false;
    const std::string scheme = lower(url.substr(0, colon)), rest = url.substr(colon + 1);
    if (scheme == "https" || scheme == "http") {
        if (rest.rfind("//", 0) != 0) return false;
        const size_t end = rest.find_first_of("/?#", 2);
        return (end == std::string::npos ? rest.size() : end) > 2;
    }
    return scheme == "discord" && !rest.empty();
}

// The policy a player's page is served with: its own files and nothing else, nothing sent anywhere.
inline std::string personalCsp(const std::string &name) {
    const std::string own = "vnui://personal/" + name + "/";
    return "default-src " + own + "; script-src " + own + " 'unsafe-inline' 'unsafe-eval'; style-src " + own +
           " 'unsafe-inline'; img-src " + own + " data: blob:; font-src " + own + " data:; media-src " + own +
           " data: blob:; connect-src " + own + "; worker-src 'none'; child-src 'none'; frame-src 'none'; "
           "object-src 'none'; form-action 'none'; base-uri 'none'";
}

// Which page holds the keyboard and the cursor, by the Windows rule (client/nui.cpp): one page, the latest to ask.
// keepInput is remembered per resource.
struct FocusState {
    std::string res;  // "" none
    bool kb = false, cursor = false;
    std::map<std::string, bool> keep;

    bool kept(const std::string &r) const {
        const auto it = keep.find(r);
        return it != keep.end() && it->second;
    }
    // False: a release by a page that held nothing, to be ignored.
    bool set(const std::string &r, bool keyboard, bool mouse) {
        if (!keyboard && !mouse && res != r) return false;
        res = keyboard || mouse ? r : std::string();
        kb = keyboard;
        cursor = mouse;
        return true;
    }
    void drop(const std::string &r) {
        keep.erase(r);
        if (res == r) set(r, false, false);
    }
    bool focused() const { return !res.empty(); }
    bool keyboardTaken() const { return focused() && kb && !kept(res); }
    bool cursorTaken() const { return focused() && cursor && !kept(res); }
    bool keepingInput() const { return focused() && kept(res); }
};

}  // namespace vimp_nui
