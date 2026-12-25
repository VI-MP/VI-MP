// SPDX-License-Identifier: GPL-3.0-or-later
// The bodies of compat/include/winapi_more.h. libc only, so tests/win32_compat_unit.cpp can build it alone.
#include <windows.h>

#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <sched.h>
#include <time.h>

#include <atomic>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>

namespace {
std::string narrow(const wchar_t *w) {  // wchar_t is UTF-32 here
    std::string s;
    for (; *w; ++w) {
        uint32_t c = static_cast<uint32_t>(*w);
        if (c < 0x80) s.push_back(static_cast<char>(c));
        else if (c < 0x800) { s.push_back(static_cast<char>(0xC0 | (c >> 6))); s.push_back(static_cast<char>(0x80 | (c & 63))); }
        else if (c < 0x10000) { s.push_back(static_cast<char>(0xE0 | (c >> 12))); s.push_back(static_cast<char>(0x80 | ((c >> 6) & 63))); s.push_back(static_cast<char>(0x80 | (c & 63))); }
        else { s.push_back(static_cast<char>(0xF0 | (c >> 18))); s.push_back(static_cast<char>(0x80 | ((c >> 12) & 63))); s.push_back(static_cast<char>(0x80 | ((c >> 6) & 63))); s.push_back(static_cast<char>(0x80 | (c & 63))); }
    }
    return s;
}
std::wstring widen(const char *s) {
    std::wstring w;
    while (*s) {
        unsigned char c = static_cast<unsigned char>(*s);
        uint32_t cp = c;
        int more = 0;
        if (c >= 0xF0) { cp = c & 7; more = 3; } else if (c >= 0xE0) { cp = c & 15; more = 2; } else if (c >= 0xC0) { cp = c & 31; more = 1; }
        ++s;
        for (; more > 0 && (static_cast<unsigned char>(*s) & 0xC0) == 0x80; --more, ++s) cp = (cp << 6) | (static_cast<unsigned char>(*s) & 63);
        w.push_back(static_cast<wchar_t>(cp));
    }
    return w;
}
std::string lower(std::string s) {
    for (char &c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string trim(const std::string &s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}
// Windows epoch (1601) in 100 ns units.
uint64_t fileTime(const struct timespec &t) {
    return (static_cast<uint64_t>(t.tv_sec) + 11644473600ull) * 10000000ull + static_cast<uint64_t>(t.tv_nsec) / 100;
}
std::atomic<uint8_t> g_keys[256];    // held, as the key events said
std::atomic<uint8_t> g_latch[256];   // went down since GetAsyncKeyState last looked
std::atomic<uint8_t> g_toggle[256];  // Caps Lock and friends, flipped on each down edge
std::atomic<uint8_t> g_seen[256];    // held, as a poll last saw it (a press between two events and polls still latches)
PvInput g_input{};
bool g_inputSet = false;
bool toggleKey(int vk) { return vk == VK_CAPITAL || vk == 0x90 || vk == 0x91; }
// Windows reports Shift, Control and Alt (0x10, 0x11, 0x12) as held when either side is, and the host reports only the
// sides (0xA0 to 0xA5).
bool sideHeld(int vk) {
    if (g_inputSet && g_input.is_key_down) {
        if (g_input.window_focused && !g_input.window_focused()) return false;
        if (vk >= 1 && vk <= 6) return g_keys[vk].load(std::memory_order_relaxed) != 0;  // mouse: from on_mouse
        return g_input.is_key_down(static_cast<uint8_t>(vk));
    }
    return g_keys[vk].load(std::memory_order_relaxed) != 0;
}
int genericOf(int vk) { return vk >= 0xA0 && vk <= 0xA5 ? 0x10 + (vk - 0xA0) / 2 : 0; }
bool heldNow(int vk) {
    if (vk >= 0x10 && vk <= 0x12) {
        const int left = 0xA0 + (vk - 0x10) * 2;
        return sideHeld(vk) || sideHeld(left) || sideHeld(left + 1);
    }
    return sideHeld(vk);
}
HANDLE toHandle(int fd) { return reinterpret_cast<HANDLE>(static_cast<intptr_t>(fd) + 1); }
int toFd(HANDLE h) { return static_cast<int>(reinterpret_cast<intptr_t>(h) - 1); }
}  // namespace

DWORD GetEnvironmentVariableA(const char *name, char *buf, DWORD size) {
    const char *v = std::getenv(name);
    if (!v) return 0;
    const size_t n = std::strlen(v);
    if (n + 1 > size) return static_cast<DWORD>(n + 1);
    std::memcpy(buf, v, n + 1);
    return static_cast<DWORD>(n);
}

DWORD GetEnvironmentVariableW(const wchar_t *name, wchar_t *buf, DWORD size) {
    const char *v = std::getenv(narrow(name).c_str());
    if (!v) return 0;
    const std::wstring w = widen(v);
    if (w.size() + 1 > size) return static_cast<DWORD>(w.size() + 1);
    std::wmemcpy(buf, w.c_str(), w.size() + 1);
    return static_cast<DWORD>(w.size());
}

void GetLocalTime(SYSTEMTIME *t) {
    struct timespec now;
    clock_gettime(CLOCK_REALTIME, &now);
    struct tm l;
    localtime_r(&now.tv_sec, &l);
    t->wYear = static_cast<WORD>(l.tm_year + 1900);
    t->wMonth = static_cast<WORD>(l.tm_mon + 1);
    t->wDayOfWeek = static_cast<WORD>(l.tm_wday);
    t->wDay = static_cast<WORD>(l.tm_mday);
    t->wHour = static_cast<WORD>(l.tm_hour);
    t->wMinute = static_cast<WORD>(l.tm_min);
    t->wSecond = static_cast<WORD>(l.tm_sec);
    t->wMilliseconds = static_cast<WORD>(now.tv_nsec / 1000000);
}

DWORD GetPrivateProfileStringA(const char *section, const char *key, const char *def, char *out, DWORD size,
                               const char *file) {
    std::string value = def ? def : "";
    std::ifstream in(file);
    std::string line, current;
    bool found = false;
    while (section && key && in && std::getline(in, line)) {
        line = trim(line);
        if (line.empty() || line[0] == ';') continue;
        if (line[0] == '[') {
            const size_t end = line.find(']');
            current = lower(end == std::string::npos ? line.substr(1) : line.substr(1, end - 1));
            continue;
        }
        if (current != lower(section)) continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos || lower(trim(line.substr(0, eq))) != lower(key)) continue;
        value = trim(line.substr(eq + 1));
        if (value.size() >= 2 && (value.front() == '"' || value.front() == '\'') && value.back() == value.front())
            value = value.substr(1, value.size() - 2);
        found = true;
        break;
    }
    (void)found;
    if (size == 0) return 0;
    const size_t n = value.size() < size - 1 ? value.size() : size - 1;
    std::memcpy(out, value.data(), n);
    out[n] = 0;
    return static_cast<DWORD>(n);
}

BOOL CreateDirectoryA(const char *path, void *) { return mkdir(path, 0777) == 0; }

DWORD GetFileAttributesA(const char *path) {
    struct stat s;
    if (stat(path, &s) != 0) return INVALID_FILE_ATTRIBUTES;
    return S_ISDIR(s.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
}

BOOL GetFileAttributesExA(const char *path, GET_FILEEX_INFO_LEVELS, void *data) {
    struct stat s;
    if (stat(path, &s) != 0) return FALSE;
    auto *d = static_cast<WIN32_FILE_ATTRIBUTE_DATA *>(data);
    d->dwFileAttributes = S_ISDIR(s.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
    const auto put = [](FILETIME &f, const struct timespec &t) {
        const uint64_t v = fileTime(t);
        f.dwLowDateTime = static_cast<DWORD>(v & 0xFFFFFFFFu);
        f.dwHighDateTime = static_cast<DWORD>(v >> 32);
    };
    put(d->ftCreationTime, s.st_ctim);
    put(d->ftLastAccessTime, s.st_atim);
    put(d->ftLastWriteTime, s.st_mtim);
    d->nFileSizeLow = static_cast<DWORD>(static_cast<uint64_t>(s.st_size) & 0xFFFFFFFFu);
    d->nFileSizeHigh = static_cast<DWORD>(static_cast<uint64_t>(s.st_size) >> 32);
    return TRUE;
}

BOOL MoveFileExA(const char *from, const char *to, DWORD flags) {
    if (!(flags & MOVEFILE_REPLACE_EXISTING)) {
        struct stat s;
        if (stat(to, &s) == 0) return FALSE;
    }
    return rename(from, to) == 0;
}

BOOL DeleteFileA(const char *path) { return unlink(path) == 0; }

DWORD GetModuleFileNameA(HMODULE module, char *buf, DWORD size) {
    wchar_t wide[4096];
    const DWORD n = GetModuleFileNameW(module, wide, 4096);
    if (n == 0 || size == 0) return 0;
    const std::string s = narrow(wide);
    const size_t m = s.size() < size - 1 ? s.size() : size - 1;
    std::memcpy(buf, s.data(), m);
    buf[m] = 0;
    return static_cast<DWORD>(m);
}

HMODULE GetModuleHandleA(const char *name) {
    if (!name) return GetModuleHandleW(nullptr);
    return GetModuleHandleW(widen(name).c_str());
}

BOOL GetComputerNameA(char *buf, DWORD *size) {
    char host[256];
    if (gethostname(host, sizeof host) != 0) return FALSE;
    host[sizeof host - 1] = 0;
    const size_t n = std::strlen(host);
    if (n + 1 > *size) {
        *size = static_cast<DWORD>(n + 1);
        return FALSE;
    }
    std::memcpy(buf, host, n + 1);
    *size = static_cast<DWORD>(n);
    return TRUE;
}

DWORD GetCurrentThreadId() { return static_cast<DWORD>(syscall(SYS_gettid)); }

extern "C" BOOLEAN SystemFunction036(PVOID buf, ULONG len) {
    auto *p = static_cast<uint8_t *>(buf);
    while (len > 0) {
        const ssize_t n = getrandom(p, len, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            return 0;
        }
        p += n;
        len -= static_cast<ULONG>(n);
    }
    return 1;
}

void pv_input_configure(const PvInput *input) {
    if (input) g_input = *input;
    g_inputSet = input != nullptr;
}
void pv_key_event(int vk, bool down) {
    if (vk <= 0 || vk >= 256) return;
    const bool was = g_keys[vk].exchange(down ? 1 : 0, std::memory_order_relaxed) != 0;
    if (down && !was) {
        g_latch[vk].store(1, std::memory_order_relaxed);
        if (const int generic = genericOf(vk)) g_latch[generic].store(1, std::memory_order_relaxed);
        if (toggleKey(vk)) g_toggle[vk].fetch_xor(1, std::memory_order_relaxed);
    }
}
void pv_mouse_buttons(uint8_t buttons) {
    static const int vks[] = {0x01, 0x02, 0x04};  // VK_LBUTTON, VK_RBUTTON, VK_MBUTTON
    for (int i = 0; i < 3; ++i) pv_key_event(vks[i], (buttons >> i) & 1);
}
SHORT GetAsyncKeyState(int vk) {
    if (vk <= 0 || vk >= 256) return 0;
    const bool down = heldNow(vk);
    const bool was = g_seen[vk].exchange(down ? 1 : 0, std::memory_order_relaxed) != 0;
    if (down && !was) g_latch[vk].store(1, std::memory_order_relaxed);
    const bool pressed = g_latch[vk].exchange(0, std::memory_order_relaxed) != 0;
    return static_cast<SHORT>((down ? 0x8000 : 0) | (pressed ? 1 : 0));
}
SHORT GetKeyState(int vk) {
    if (vk <= 0 || vk >= 256) return 0;
    return static_cast<SHORT>((heldNow(vk) ? 0x8000 : 0) | (toggleKey(vk) ? g_toggle[vk].load(std::memory_order_relaxed) : 0));
}
UINT SendInput(UINT, INPUT *, int) { return 0; }
UINT MapVirtualKeyA(UINT, UINT) { return 0; }

void AcquireSRWLockExclusive(SRWLOCK *lock) {
    while (__sync_lock_test_and_set(&lock->state, 1)) sched_yield();
}
void ReleaseSRWLockExclusive(SRWLOCK *lock) { __sync_lock_release(&lock->state); }
BOOLEAN TryAcquireSRWLockExclusive(SRWLOCK *lock) { return __sync_lock_test_and_set(&lock->state, 1) == 0; }

BOOL CreatePipe(HANDLE *read, HANDLE *write, SECURITY_ATTRIBUTES *, DWORD) {
    int fds[2];
    if (pipe(fds) != 0) return FALSE;
    *read = toHandle(fds[0]);
    *write = toHandle(fds[1]);
    return TRUE;
}
BOOL SetHandleInformation(HANDLE, DWORD, DWORD) { return TRUE; }
HANDLE GetStdHandle(DWORD) { return toHandle(0); }
BOOL CreateProcessA(const char *, char *, void *, void *, BOOL, DWORD, void *, const char *, STARTUPINFOA *,
                    PROCESS_INFORMATION *) {
    errno = ENOSYS;
    return FALSE;
}
BOOL CloseHandle(HANDLE handle) {
    if (!handle || handle == INVALID_HANDLE_VALUE) return FALSE;
    return close(toFd(handle)) == 0;
}
BOOL ReadFile(HANDLE handle, void *buf, DWORD size, DWORD *got, void *) {
    const ssize_t n = read(toFd(handle), buf, size);
    if (n < 0) return FALSE;
    if (got) *got = static_cast<DWORD>(n);
    return TRUE;
}
DWORD WaitForSingleObject(HANDLE, DWORD) { return WAIT_FAILED; }
BOOL TerminateProcess(HANDLE process, UINT code) {
    if (process != reinterpret_cast<HANDLE>(static_cast<intptr_t>(-1))) return FALSE;  // GetCurrentProcess()
    _exit(static_cast<int>(code));
}

BOOL CreateProcessW(const wchar_t *, wchar_t *, void *, void *, BOOL, DWORD, void *, const wchar_t *, STARTUPINFOW *,
                    PROCESS_INFORMATION *) {
    errno = ENOSYS;
    return FALSE;
}
BOOL PeekNamedPipe(HANDLE pipe, void *, DWORD, DWORD *, DWORD *avail, DWORD *) {
    int n = 0;
    if (ioctl(toFd(pipe), FIONREAD, &n) != 0) return FALSE;
    if (avail) *avail = static_cast<DWORD>(n);
    return TRUE;
}
BOOL GetExitCodeProcess(HANDLE, DWORD *) { return FALSE; }
BOOL InitializeProcThreadAttributeList(LPPROC_THREAD_ATTRIBUTE_LIST, DWORD, DWORD, SIZE_T *size) {
    if (size) *size = 64;
    return TRUE;
}
BOOL UpdateProcThreadAttribute(LPPROC_THREAD_ATTRIBUTE_LIST, DWORD, ULONG_PTR, void *, SIZE_T, void *, SIZE_T *) {
    return TRUE;
}
void DeleteProcThreadAttributeList(LPPROC_THREAD_ATTRIBUTE_LIST) {}
HANDLE CreateFileA(const char *path, DWORD access, DWORD, SECURITY_ATTRIBUTES *, DWORD disposition, DWORD, HANDLE) {
    int flags = (access & GENERIC_WRITE) ? O_WRONLY : O_RDONLY;
    if (disposition == CREATE_ALWAYS) flags |= O_CREAT | O_TRUNC;
    const int fd = open(path, flags | O_CLOEXEC, 0666);
    return fd < 0 ? INVALID_HANDLE_VALUE : toHandle(fd);
}
