// SPDX-License-Identifier: GPL-3.0-or-later
// `vimp-linux-helper --stream-fetch`: what cli/src/streamcache.rs (`vimp stream-fetch`, the launcher's download of a
// server's streamed files) does, for the Linux client, whose game has no network. Same HTTP calls (the list at
// /vimp/stream.json, each file at /vimp/stream/<sha256>), the same rules for what is taken, the same cache layout:
//   <base>/blobs/<two hex>/<sha256>          each file once, by its hash
//   <base>/servers/<key>/<rev12>/<name>      one folder per revision, files flat under the names the game knows
//   <base>/servers/<key>/<rev12>/.revision   written last: a folder without it is half made
// The answer is one line, as the launcher prints it: `ready<TAB>folder<TAB>revision`, `none`, or `error<TAB>why`.
// Not carried over: the cache trim (the blob store only grows), the old revisions' removal (a running game keeps its
// own, as in the launcher's live mode).
#pragma once

#include <netdb.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "filecache.h"

namespace vimp_linux {
namespace sf {

constexpr uint64_t kMaxFile = 512ull << 20, kMaxTotal = 8ull << 30;
constexpr size_t kMaxFiles = 8192, kMaxPath = 160, kMaxName = 96, kMaxFullPath = 240;
constexpr int kTries = 4;

inline const std::set<std::string>& extensions() {
    static const std::set<std::string> e = {
        "zdr", "zft", "zdd", "ztd", "zbn", "zbdr", "zbdd", "zbft", "zvert", "zcd", "zfid", "ztsl",
        "ztyp", "zmap", "znv", "zcov", "zsp", "zsm", "zhdat", "zmsk", "zpt", "zkit", "zcg", "zcgc", "zcps",
        "zmt", "zdatb", "zldbmt", "zfc", "zlfc",
        "zad", "zas", "zasd", "zascd", "zpm", "zpmd", "zmmd", "zrd", "zjd", "zfd", "zsmam", "mrf", "gfx"};
    return e;
}

inline std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

inline bool deviceName(const std::string& part) {
    const std::string stem = lower(part.substr(0, part.find('.')));
    return stem == "con" || stem == "prn" || stem == "aux" || stem == "nul" ||
           (stem.size() == 4 && (stem.rfind("com", 0) == 0 || stem.rfind("lpt", 0) == 0) && std::isdigit(static_cast<unsigned char>(stem[3])));
}

inline bool okPart(const std::string& s) {
    if (s.empty() || deviceName(s) || s == "." || s == ".." || s.back() == '.') return false;
    for (unsigned char c : s)
        if (!(std::isalnum(c) && c < 128) && !std::strchr("_-.+@^~", c)) return false;
    return true;
}

// proto/src/streamfile.rs path_allowed
inline bool pathAllowed(const std::string& path) {
    if (path.empty() || path.size() > kMaxPath) return false;
    size_t at = 0;
    for (;;) {
        const size_t s = path.find('/', at);
        if (!okPart(path.substr(at, s == std::string::npos ? std::string::npos : s - at))) return false;
        if (s == std::string::npos) break;
        at = s + 1;
    }
    const std::string name = path.substr(path.rfind('/') == std::string::npos ? 0 : path.rfind('/') + 1);
    if (name.size() > kMaxName) return false;
    const size_t dot = name.rfind('.');
    return dot != std::string::npos && dot > 0 && extensions().count(lower(name.substr(dot + 1)));
}

inline std::string assetName(const std::string& path) {
    return lower(path.substr(path.rfind('/') == std::string::npos ? 0 : path.rfind('/') + 1));
}

// ---- a small JSON reader: enough for /vimp/stream.json ----
struct Json {
    enum Kind { Null, Bool, Num, Str, Arr, Obj } kind = Null;
    double num = 0;
    std::string str;
    std::vector<Json> arr;
    std::vector<std::pair<std::string, Json>> obj;
    const Json* get(const std::string& k) const {
        for (const auto& p : obj)
            if (p.first == k) return &p.second;
        return nullptr;
    }
};

class JsonReader {
public:
    explicit JsonReader(const std::string& t) : t_(t) {}
    bool parse(Json* out) {
        ws();
        if (!value(out, 0)) return false;
        ws();
        return i_ == t_.size();
    }

private:
    const std::string& t_;
    size_t i_ = 0;
    void ws() {
        while (i_ < t_.size() && std::isspace(static_cast<unsigned char>(t_[i_]))) ++i_;
    }
    bool lit(const char* w) {
        const size_t n = std::strlen(w);
        if (t_.compare(i_, n, w) != 0) return false;
        i_ += n;
        return true;
    }
    bool string(std::string* s) {
        if (i_ >= t_.size() || t_[i_] != '"') return false;
        ++i_;
        for (; i_ < t_.size(); ++i_) {
            const char c = t_[i_];
            if (c == '"') {
                ++i_;
                return true;
            }
            if (c != '\\') {
                s->push_back(c);
                continue;
            }
            if (++i_ >= t_.size()) return false;
            switch (t_[i_]) {
                case 'n': s->push_back('\n'); break;
                case 't': s->push_back('\t'); break;
                case 'r': s->push_back('\r'); break;
                case 'b': s->push_back('\b'); break;
                case 'f': s->push_back('\f'); break;
                case 'u':
                    if (i_ + 4 >= t_.size()) return false;
                    s->push_back('?');  // paths here are ASCII; an escape that is not one is refused later
                    i_ += 4;
                    break;
                default: s->push_back(t_[i_]);
            }
        }
        return false;
    }
    bool value(Json* o, int depth) {
        if (depth > 16 || i_ >= t_.size()) return false;
        const char c = t_[i_];
        if (c == '{') {
            o->kind = Json::Obj;
            ++i_;
            ws();
            if (i_ < t_.size() && t_[i_] == '}') return ++i_, true;
            for (;;) {
                ws();
                std::string k;
                if (!string(&k)) return false;
                ws();
                if (i_ >= t_.size() || t_[i_++] != ':') return false;
                ws();
                Json v;
                if (!value(&v, depth + 1)) return false;
                o->obj.emplace_back(std::move(k), std::move(v));
                ws();
                if (i_ < t_.size() && t_[i_] == ',') { ++i_; continue; }
                if (i_ < t_.size() && t_[i_] == '}') return ++i_, true;
                return false;
            }
        }
        if (c == '[') {
            o->kind = Json::Arr;
            ++i_;
            ws();
            if (i_ < t_.size() && t_[i_] == ']') return ++i_, true;
            for (;;) {
                ws();
                Json v;
                if (!value(&v, depth + 1)) return false;
                o->arr.push_back(std::move(v));
                ws();
                if (i_ < t_.size() && t_[i_] == ',') { ++i_; continue; }
                if (i_ < t_.size() && t_[i_] == ']') return ++i_, true;
                return false;
            }
        }
        if (c == '"') { o->kind = Json::Str; return string(&o->str); }
        if (lit("true") || lit("false")) { o->kind = Json::Bool; return true; }
        if (lit("null")) return true;
        char* end = nullptr;
        o->num = std::strtod(t_.c_str() + i_, &end);
        if (end == t_.c_str() + i_) return false;
        o->kind = Json::Num;
        i_ = static_cast<size_t>(end - t_.c_str());
        return true;
    }
};

// ---- HTTP: status and body of one GET, the body up to `max` ----
struct Answer {
    int status = 0;
    std::string body, error;
};

inline Answer httpGet(const std::string& host, const std::string& port, const std::string& path, const std::string& password,
                      uint64_t max, int timeoutMs = 15000) {
    Answer a;
    addrinfo hints{}, *res = nullptr;
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host.c_str(), port.c_str(), &hints, &res) != 0 || !res) {
        a.error = "cannot resolve " + host;
        return a;
    }
    const int fd = socket(res->ai_family, SOCK_STREAM, 0);
    if (fd < 0) {
        freeaddrinfo(res);
        a.error = "no socket";
        return a;
    }
    timeval tv{timeoutMs / 1000, (timeoutMs % 1000) * 1000};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    if (connect(fd, res->ai_addr, res->ai_addrlen) != 0) {
        a.error = "cannot connect to " + host + ":" + port;
        close(fd);
        freeaddrinfo(res);
        return a;
    }
    freeaddrinfo(res);
    std::string req = "GET " + path + " HTTP/1.0\r\nHost: vimp\r\nConnection: close\r\n";
    if (!password.empty() && password.find_first_of("\r\n") == std::string::npos) req += "X-VIMP-Password: " + password + "\r\n";
    req += "\r\n";
    if (send(fd, req.data(), req.size(), MSG_NOSIGNAL) != static_cast<ssize_t>(req.size())) {
        a.error = "cannot send the request";
        close(fd);
        return a;
    }
    std::string raw;
    char buf[65536];
    ssize_t n;
    size_t head = std::string::npos;
    while ((n = recv(fd, buf, sizeof buf, 0)) > 0) {
        raw.append(buf, static_cast<size_t>(n));
        if (head == std::string::npos) head = raw.find("\r\n\r\n");
        if (head != std::string::npos && raw.size() - head - 4 > max) {
            a.error = "the answer is bigger than " + std::to_string(max) + " bytes";
            close(fd);
            return a;
        }
    }
    close(fd);
    if (head == std::string::npos || raw.compare(0, 5, "HTTP/") != 0) {
        a.error = "no HTTP answer";
        return a;
    }
    const size_t sp = raw.find(' ');
    a.status = sp == std::string::npos ? 0 : std::atoi(raw.c_str() + sp + 1);
    a.body = raw.substr(head + 4);
    const std::string headers = lower(raw.substr(0, head));
    const size_t cl = headers.find("\r\ncontent-length:");
    if (cl != std::string::npos) {
        const uint64_t want = std::strtoull(headers.c_str() + cl + 17, nullptr, 10);
        if (a.body.size() < want) {
            a.status = 0;
            a.error = "the answer ended early";
        }
    }
    return a;
}

// ---- the fetch ----
struct Listed {
    std::string resource, path;
    filecache::Hash sha{};
    uint64_t size = 0;
};

inline bool fromHex(const std::string& h, filecache::Hash* out) {
    if (h.size() != 64) return false;
    auto nib = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
    for (size_t i = 0; i < 32; ++i) {
        const int a = nib(h[2 * i]), b = nib(h[2 * i + 1]);
        if (a < 0 || b < 0) return false;
        (*out)[i] = static_cast<uint8_t>(a * 16 + b);
    }
    return true;
}

// false: why (cli/src/streamcache.rs parse_list)
inline bool parseList(const std::string& body, filecache::Hash* revision, std::vector<Listed>* files, std::string* why) {
    Json j;
    std::string trimmed = body;
    while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.back()))) trimmed.pop_back();
    size_t lead = 0;
    while (lead < trimmed.size() && std::isspace(static_cast<unsigned char>(trimmed[lead]))) ++lead;
    trimmed.erase(0, lead);
    if (!JsonReader(trimmed).parse(&j) || j.kind != Json::Obj) return *why = "the streamed file list is not readable", false;
    const Json* rev = j.get("revision");
    if (!rev || rev->kind != Json::Str || !fromHex(rev->str, revision)) return *why = "the streamed file list has no revision", false;
    const Json* arr = j.get("files");
    if (!arr || arr->kind != Json::Arr) return *why = "the streamed file list has no files", false;
    if (arr->arr.size() > kMaxFiles) return *why = "it streams more than " + std::to_string(kMaxFiles) + " files", false;
    std::set<std::string> names;
    for (const Json& f : arr->arr) {
        const Json *res = f.get("resource"), *path = f.get("path"), *sha = f.get("sha256"), *size = f.get("size");
        Listed l;
        if (f.kind != Json::Obj || !res || res->kind != Json::Str || !path || path->kind != Json::Str || !sha || sha->kind != Json::Str ||
            !fromHex(sha->str, &l.sha) || !size || size->kind != Json::Num)
            return *why = "an entry of the streamed file list is not readable", false;
        std::string shown;
        for (unsigned char c : path->str.substr(0, 80))
            if (c >= 0x20 && c != 0x7f) shown.push_back(static_cast<char>(c));
        if (!pathAllowed(path->str))
            return *why = "it streams a file this version of VI:MP does not take (" + shown + "): update VI:MP, or tell the server's owner", false;
        if (!(size->num >= 1.0 && size->num <= static_cast<double>(kMaxFile)))
            return *why = "it streams a file of a size VI:MP does not take (" + shown + ")", false;
        if (!names.insert(assetName(path->str)).second) return *why = "it streams two files named " + assetName(path->str), false;
        l.resource = res->str;
        l.path = path->str;
        l.size = static_cast<uint64_t>(size->num);
        files->push_back(std::move(l));
    }
    return true;
}

namespace fs = std::filesystem;

inline fs::path blobPath(const fs::path& base, const filecache::Hash& h) {
    const std::string x = filecache::hex(h);
    return base / "blobs" / x.substr(0, 2) / x;
}

inline bool readAll(const fs::path& p, std::string* out) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    out->assign(std::istreambuf_iterator<char>(f), {});
    return true;
}

inline bool haveBlob(const fs::path& base, const Listed& l) {
    const fs::path p = blobPath(base, l.sha);
    std::error_code ec;
    const auto size = fs::file_size(p, ec);
    if (ec) return false;
    std::string b;
    if (size == l.size && readAll(p, &b) && filecache::sha256(b) == l.sha) return true;
    fs::remove(p, ec);
    return false;
}

inline bool putBlob(const fs::path& base, const Listed& l, const std::string& bytes) {
    const fs::path p = blobPath(base, l.sha);
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    const fs::path tmp = p.string() + ".part";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        if (!f) return false;
    }
    fs::rename(tmp, p, ec);
    return !ec;
}

inline bool laidOut(const fs::path& dir, const filecache::Hash& rev, const std::vector<Listed>& files) {
    std::string r;
    if (!readAll(dir / ".revision", &r) || r != filecache::hex(rev)) return false;
    for (const Listed& l : files) {
        std::error_code ec;
        const fs::path p = dir / assetName(l.path);
        if (!fs::is_regular_file(p, ec) || fs::file_size(p, ec) != l.size) return false;
    }
    return true;
}

inline std::string layOut(const fs::path& base, const fs::path& dir, const filecache::Hash& rev, const std::vector<Listed>& files) {
    std::error_code ec;
    if (laidOut(dir, rev, files)) return {};
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    if (ec) return "cannot make " + dir.string() + ": " + ec.message();
    for (const Listed& l : files) {
        const fs::path to = dir / assetName(l.path);
        if (to.string().size() > kMaxFullPath) return to.string() + " is too long a path for the game";
        fs::create_hard_link(blobPath(base, l.sha), to, ec);
        if (ec) {
            ec.clear();
            fs::copy_file(blobPath(base, l.sha), to, fs::copy_options::none, ec);
            if (ec) return "cannot lay out " + to.string() + ": " + ec.message();
        }
    }
    std::ofstream(dir / ".revision", std::ios::trunc) << filecache::hex(rev);
    return {};
}

inline std::string serverKey(const std::string& server) {
    std::string s = server;
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    size_t lead = 0;
    while (lead < s.size() && std::isspace(static_cast<unsigned char>(s[lead]))) ++lead;
    return filecache::hex(filecache::sha256(lower(s.substr(lead)))).substr(0, 16);
}

// The launcher's answer line.
inline std::string fetch(const std::string& host, const std::string& port, const std::string& server, const std::string& password,
                         const fs::path& base) {
    const Answer list = httpGet(host, port, "/vimp/stream.json", password, 8u << 20);
    if (list.status == 0) return "error\tthe server did not answer (" + list.error + ")";
    if (list.status == 404) return "none";
    if (list.status == 401) return "error\tthe server's password is not right";
    if (list.status != 200) return "error\tthe streamed file list answered " + std::to_string(list.status);
    filecache::Hash rev{};
    std::vector<Listed> files;
    std::string why;
    if (!parseList(list.body, &rev, &files, &why)) return "error\t" + why;
    if (files.empty()) return "none";
    uint64_t all = 0;
    for (const Listed& l : files) all += l.size;
    if (all > kMaxTotal) return "error\tits streamed files are over " + std::to_string(kMaxTotal >> 30) + " GB";
    const fs::path dir = base / "servers" / serverKey(server) / filecache::hex(rev).substr(0, 12);
    if (!laidOut(dir, rev, files)) {
        std::set<std::string> asked;
        for (const Listed& l : files) {
            if (!asked.insert(filecache::hex(l.sha)).second || haveBlob(base, l)) continue;
            const std::string name = l.resource + "/" + l.path;
            std::string last;
            bool got = false;
            for (int k = 0; k < kTries && !got; ++k) {
                if (k) std::this_thread::sleep_for(std::chrono::milliseconds(300 * k));
                const Answer a = httpGet(host, port, "/vimp/stream/" + filecache::hex(l.sha), password, l.size);
                if (a.status == 200 && filecache::sha256(a.body) == l.sha) {
                    if (!putBlob(base, l, a.body)) return "error\tcannot write the stream cache (" + base.string() + ")";
                    got = true;
                } else {
                    last = a.status == 200 ? name + ": the server sent other bytes than it listed"
                           : a.status == 0 ? a.error
                                           : name + ": the server answered " + std::to_string(a.status);
                }
            }
            if (!got) return "error\t" + last;
        }
        const std::string e = layOut(base, dir, rev, files);
        if (!e.empty()) return "error\t" + e;
    }
    return "ready\t" + dir.string() + "\t" + filecache::hex(rev);
}

}  // namespace sf
}  // namespace vimp_linux
