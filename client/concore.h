// concore.h: the F8 console without the game: the lines it shows (vimp.log as it is written), its commands' names,
// the words of a line, on/off values, Tab completion and resmon's numbers as text.
//
// console.h draws it and runs the commands (they need the game); concore_test.cpp checks this part.
#pragma once
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

namespace concore {

inline std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// ---- the lines ------------------------------------------------------------------------------------------
// What a line is, for its colour: plain, a warning, an error, a line we typed (echoed), the console's own answer.
enum Level : uint8_t { INFO, WARN, ERR, TYPED, REPLY };

// A log line's level by its words: "error", "failed", "crash" are errors; "warn", "cannot", "could not", "refused"
// and "denied" warnings.
inline Level levelOf(const std::string& s) {
    const std::string l = lower(s);
    for (const char* w : {"error", "failed", "crash", "exception"})
        if (l.find(w) != std::string::npos) return ERR;
    for (const char* w : {"warn", "cannot", "could not", "refused", "denied", "not found"})
        if (l.find(w) != std::string::npos) return WARN;
    return INFO;
}

// Only explicit console output is visible by default. Everything written by the
// client's file logger is opt-in, regardless of its text or guessed severity.
enum class Source { Console, ClientLog };

struct Line {
    uint64_t seq = 0;
    std::string text;
    Level level = INFO;
};

// The lines, newest last; any thread may push (logf runs on several), the console reads on the game's.
class Log {
public:
    explicit Log(size_t max = 2000) : max_(max) {}

    void push(const std::string& text, Level level, Source source = Source::Console) {
        std::lock_guard<std::mutex> lk(mu_);
        const Line line{next_++, text, level};
        lines_.push_back(line);
        if (lines_.size() > max_) lines_.pop_front();
        // Raw client output must not evict typed commands or their replies.
        if (source == Source::Console) {
            normal_.push_back(line);
            if (normal_.size() > max_) normal_.pop_front();
        }
    }
    void push(const std::string& text) { push(text, levelOf(text)); }
    void pushClientLog(const std::string& text) { push(text, levelOf(text), Source::ClientLog); }

    // Up to `n` lines that end `skip` lines before the newest, oldest first.
    std::vector<Line> tail(size_t n, size_t skip = 0, bool includeClientLog = false) const {
        std::lock_guard<std::mutex> lk(mu_);
        const auto& visible = includeClientLog ? lines_ : normal_;
        std::vector<Line> out;
        if (skip >= visible.size()) return out;
        size_t end = visible.size() - skip, begin = end > n ? end - n : 0;
        out.assign(visible.begin() + static_cast<std::ptrdiff_t>(begin), visible.begin() + static_cast<std::ptrdiff_t>(end));
        return out;
    }
    size_t size(bool includeClientLog = false) const {
        std::lock_guard<std::mutex> lk(mu_);
        return includeClientLog ? lines_.size() : normal_.size();
    }
    // The newest line's number (0: none yet): the console scrolls to the end when it grows.
    uint64_t last() const {
        std::lock_guard<std::mutex> lk(mu_);
        return next_ - 1;
    }
    void clear() {
        std::lock_guard<std::mutex> lk(mu_);
        lines_.clear();
        normal_.clear();
    }

private:
    mutable std::mutex mu_;
    std::deque<Line> lines_, normal_;
    size_t max_;
    uint64_t next_ = 1;
};

// ---- the commands ---------------------------------------------------------------------------------------
enum Kind {
    BUILTIN,  // the console's own
    SETTING,  // a setting of this game: the name alone says its value (an on/off one turns over), with a value sets it
    TEST,     // the test commands that were the chat's: only with debug on
    CHAT,     // the chat's own commands (chatcmd.h): run as if typed there with the "/"
};

struct Spec {
    const char* name;
    const char* args;
    const char* what;
    Kind kind;
};

// The console's own commands and the test ones. The settings and the chat's commands are added by console.h, which
// knows them.
inline const std::vector<Spec>& specs() {
    static const std::vector<Spec> s = {
        {"help", "[command]", "the commands and how to use them", BUILTIN},
        {"clear", "", "empties the console", BUILTIN},
        {"resmon", "[0 | 1]", "what each resource takes: this game's, and the server's for its admins", BUILTIN},
        {"profiler", "record <frames> | view | help", "records what each resource's scripts run here, frame by frame", BUILTIN},
        {"nui_devtools", "", "opens Chromium DevTools for active resource pages (NUI)", BUILTIN},
        {"console_log", "[0 | 1 | toggle]", "shows or hides the client log feed in F8; does not change vimp.log", BUILTIN},
        {"open_log", "", "opens the local client log in the Windows text editor", BUILTIN},
        {"nui_profile", "", "records or stops a 15-second native NUI timing trace", BUILTIN},
        {"settings", "", "the settings you can change here and their values", BUILTIN},
        {"cmdlist", "", "every command: the console's, the chat's, the resources' and the server's", BUILTIN},
        {"say", "<text>", "a chat line, or a server command with /", BUILTIN},
        {"quit", "", "closes the game", BUILTIN},
        {"ents", "", "the remote players and cars, and marks over them", TEST},
        {"mark", "<text>", "a line in vimp.log with the time and where you are", TEST},
        {"clearworld", "[peds | cars]", "the game's own people and cars within 150 m go", TEST},
        {"tasks", "", "the tasks of your character, in the log", TEST},
        {"scripts", "[kill <name>]", "the game scripts that run", TEST},
        {"controls", "", "15 s of control numbers, in the log", TEST},
    };
    return s;
}

inline const Spec* find(const std::string& name) {
    for (const Spec& s : specs())
        if (name == s.name) return &s;
    return nullptr;
}

// The words of a line, split at spaces; "a  b" is two.
inline std::vector<std::string> words(const std::string& line) {
    std::vector<std::string> out;
    std::string w;
    for (char c : line) {
        if (c == ' ' || c == '\t') {
            if (!w.empty()) out.push_back(w), w.clear();
        } else {
            w += c;
        }
    }
    if (!w.empty()) out.push_back(w);
    return out;
}

// What follows the first word and its spaces: "say  hola a todos" -> "hola a todos".
inline std::string rest(const std::string& line) {
    size_t i = 0;
    while (i < line.size() && line[i] == ' ') ++i;
    while (i < line.size() && line[i] != ' ') ++i;
    while (i < line.size() && line[i] == ' ') ++i;
    return line.substr(i);
}

// "1", "on", "true", "yes" -> 1; "0", "off", "false", "no" -> 0; anything else -1.
inline int onOff(const std::string& v) {
    const std::string l = lower(v);
    if (l == "1" || l == "on" || l == "true" || l == "yes") return 1;
    if (l == "0" || l == "off" || l == "false" || l == "no") return 0;
    return -1;
}

// The names in `all` that start with `typed` (case ignored), each once, in order.
inline std::vector<std::string> matches(const std::string& typed, const std::vector<std::string>& all) {
    const std::string t = lower(typed);
    std::vector<std::string> out;
    for (const std::string& n : all)
        if (n.compare(0, t.size(), t) == 0 && std::find(out.begin(), out.end(), n) == out.end()) out.push_back(n);
    std::sort(out.begin(), out.end());
    return out;
}

// What all of `names` start with (Tab with several that fit goes that far).
inline std::string shared(const std::vector<std::string>& names) {
    if (names.empty()) return "";
    std::string p = names[0];
    for (const std::string& n : names) {
        size_t i = 0;
        while (i < p.size() && i < n.size() && p[i] == n[i]) ++i;
        p.resize(i);
    }
    return p;
}

// ---- resmon ---------------------------------------------------------------------------------------------
struct Row {
    std::string name;
    float ms = 0;      // client: ms per frame; server: ms per second
    float peakMs = 0;  // the longest call in the last second
    uint32_t kb = 0;   // the memory of its Lua
};

// The busiest first; the same busy, by name.
inline void sortRows(std::vector<Row>& rows) {
    std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) {
        if (a.ms != b.ms) return a.ms > b.ms;
        return a.name < b.name;
    });
}

// "312 KiB", "1.4 MiB".
inline std::string memText(uint32_t kb) {
    char b[32];
    if (kb < 1024) snprintf(b, sizeof b, "%u KiB", kb);
    else snprintf(b, sizeof b, "%.1f MiB", kb / 1024.0);
    return b;
}

// "0.42 ms", "<0.01 ms", "0 ms" for none at all.
inline std::string msText(float ms) {
    char b[32];
    if (ms <= 0) return "0 ms";
    if (ms < 0.01f) return "<0.01 ms";
    snprintf(b, sizeof b, "%.2f ms", ms);
    return b;
}

// A KIND_RESMON from the server (proto/src/blob.rs `resmon`): u8 status, u16 count, then per resource: u16 length and
// the name, f32 ms per second, f32 peak ms, u32 KiB (little endian). False if it is cut short or has bytes left over.
inline bool readResmon(const uint8_t* b, size_t n, uint8_t& status, std::vector<Row>& rows) {
    rows.clear();
    if (n < 3) return false;
    status = b[0];
    size_t count = b[1] | (b[2] << 8), at = 3;
    auto f32 = [&](size_t o) { float v; std::memcpy(&v, b + o, 4); return v; };
    for (size_t i = 0; i < count; ++i) {
        if (at + 2 > n) return false;
        size_t len = b[at] | (b[at + 1] << 8);
        if (at + 2 + len + 12 > n) return false;
        Row r;
        r.name.assign(reinterpret_cast<const char*>(b + at + 2), len);
        at += 2 + len;
        r.ms = f32(at);
        r.peakMs = f32(at + 4);
        std::memcpy(&r.kb, b + at + 8, 4);
        at += 12;
        rows.push_back(std::move(r));
    }
    return at == n;
}

}  // namespace concore
