// SPDX-License-Identifier: GPL-3.0-or-later
// The Win32 names client/vimp.cpp calls, as vimp-mod/compat/win32_more.cpp gives them on Linux (libc only).
#include <windows.h>

#include <unistd.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

// Two shim functions win32_more.cpp calls; the real ones live in the mod's compat/win32.cpp.
DWORD GetModuleFileNameW(HMODULE, wchar_t *buf, DWORD size) {
    const wchar_t *p = L"/opt/vimp/libvimp_mod.so";
    DWORD n = 0;
    for (; p[n] && n + 1 < size; ++n) buf[n] = p[n];
    buf[n] = 0;
    return n;
}
HMODULE GetModuleHandleW(const wchar_t *) { return nullptr; }

static int g_failed = 0;
static void check(bool ok, const char *what) {
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_failed;
}

int main() {
    char dir[] = "/tmp/vimp-win32-test.XXXXXX";
    if (!mkdtemp(dir)) return 2;
    const std::string d = dir;

    setenv("VIMP_TEST_VAR", "Dómasosoy", 1);
    char buf[64];
    check(GetEnvironmentVariableA("VIMP_TEST_VAR", buf, sizeof buf) == 10 && std::strcmp(buf, "Dómasosoy") == 0, "env var read");
    check(GetEnvironmentVariableA("VIMP_TEST_VAR", buf, 4) == 11, "a short buffer gets the size needed, with the NUL");
    check(GetEnvironmentVariableA("VIMP_NO_SUCH_VAR", buf, sizeof buf) == 0, "no such var is 0");
    wchar_t wbuf[32];
    check(GetEnvironmentVariableW(L"VIMP_TEST_VAR", wbuf, 32) == 9 && wbuf[1] == 0xF3, "wide env var is decoded from UTF-8");

    {
        std::ofstream(d + "/vimp.ini") << "; comment\n[other]\nname = no\n[vimp]\nName = \"Ana Maria\"\nserver=1.2.3.4:7788\n  port = 9 \n";
    }
    char out[64];
    DWORD n = GetPrivateProfileStringA("vimp", "name", "dflt", out, sizeof out, (d + "/vimp.ini").c_str());
    check(n == 9 && std::strcmp(out, "Ana Maria") == 0, "ini: section and key without case, quotes dropped");
    GetPrivateProfileStringA("vimp", "server", "dflt", out, sizeof out, (d + "/vimp.ini").c_str());
    check(std::strcmp(out, "1.2.3.4:7788") == 0, "ini: key=value with no spaces");
    GetPrivateProfileStringA("vimp", "port", "dflt", out, sizeof out, (d + "/vimp.ini").c_str());
    check(std::strcmp(out, "9") == 0, "ini: value trimmed");
    GetPrivateProfileStringA("vimp", "missing", "dflt", out, sizeof out, (d + "/vimp.ini").c_str());
    check(std::strcmp(out, "dflt") == 0, "ini: the default for a missing key");
    GetPrivateProfileStringA("vimp", "name", "dflt", out, sizeof out, (d + "/nofile.ini").c_str());
    check(std::strcmp(out, "dflt") == 0, "ini: the default for a missing file");
    n = GetPrivateProfileStringA("vimp", "name", "dflt", out, 4, (d + "/vimp.ini").c_str());
    check(n == 3 && std::strcmp(out, "Ana") == 0, "ini: a short buffer is cut and ends in NUL");

    check(CreateDirectoryA((d + "/sub").c_str(), nullptr), "CreateDirectoryA");
    check(GetFileAttributesA((d + "/sub").c_str()) == FILE_ATTRIBUTE_DIRECTORY, "a folder reads as a directory");
    check(GetFileAttributesA((d + "/vimp.ini").c_str()) == FILE_ATTRIBUTE_NORMAL, "a file reads as normal");
    check(GetFileAttributesA((d + "/nope").c_str()) == INVALID_FILE_ATTRIBUTES, "a missing path reads as invalid");
    WIN32_FILE_ATTRIBUTE_DATA fa{};
    check(GetFileAttributesExA((d + "/vimp.ini").c_str(), GetFileExInfoStandard, &fa) && fa.nFileSizeLow > 20 &&
              fa.ftLastWriteTime.dwHighDateTime > 0x01B00000,
          "GetFileAttributesExA gives a size and a last-write time after 1601");

    std::ofstream(d + "/a.txt") << "a";
    std::ofstream(d + "/b.txt") << "b";
    check(!MoveFileExA((d + "/a.txt").c_str(), (d + "/b.txt").c_str(), 0), "a move onto an existing file fails without the replace flag");
    check(MoveFileExA((d + "/a.txt").c_str(), (d + "/b.txt").c_str(), MOVEFILE_REPLACE_EXISTING) &&
              GetFileAttributesA((d + "/a.txt").c_str()) == INVALID_FILE_ATTRIBUTES, "a move replaces with the flag");
    check(DeleteFileA((d + "/b.txt").c_str()) && !DeleteFileA((d + "/b.txt").c_str()), "DeleteFileA, then again fails");

    SYSTEMTIME t{};
    GetLocalTime(&t);
    check(t.wYear >= 2026 && t.wMonth >= 1 && t.wMonth <= 12 && t.wDay >= 1 && t.wDay <= 31 && t.wHour < 24 && t.wMilliseconds < 1000,
          "GetLocalTime is a plausible date");

    uint8_t r1[32] = {}, r2[32] = {};
    check(SystemFunction036(r1, sizeof r1) && SystemFunction036(r2, sizeof r2) && std::memcmp(r1, r2, 32) != 0, "random bytes differ");

    char pc[64];
    DWORD pcn = sizeof pc;
    check(GetComputerNameA(pc, &pcn) && pcn == std::strlen(pc) && pcn > 0, "GetComputerNameA");
    DWORD tiny = 1;
    check(!GetComputerNameA(pc, &tiny) && tiny > 1, "a short name buffer says what size is needed");

    char path[64];
    check(GetModuleFileNameA(nullptr, path, sizeof path) == 24 && std::strcmp(path, "/opt/vimp/libvimp_mod.so") == 0, "module file name is narrowed from the shim's");

    // Events alone (no host function): held, the "pressed since" latch, the Caps Lock toggle.
    pv_key_event('B', true);
    check(GetAsyncKeyState('B') == static_cast<SHORT>(0x8001) && GetKeyState('B') < 0 && GetAsyncKeyState('C') == 0,
          "events: down reads 0x8000 and the pressed bit once");
    check(GetAsyncKeyState('B') == static_cast<SHORT>(0x8000), "events: the pressed bit is taken by the first call");
    pv_key_event('B', true);
    check(GetAsyncKeyState('B') == static_cast<SHORT>(0x8000), "events: key repeat is not a new press");
    pv_key_event('B', false);
    check(GetAsyncKeyState('B') == 0 && GetAsyncKeyState(-1) == 0 && GetAsyncKeyState(999) == 0, "events: up again, out of range is up");
    pv_key_event('B', true);
    pv_key_event('B', false);
    check(GetAsyncKeyState('B') == 1, "events: a tap between two polls still shows as pressed");
    check((GetKeyState(VK_CAPITAL) & 1) == 0, "caps toggle starts off");
    pv_key_event(VK_CAPITAL, true);
    pv_key_event(VK_CAPITAL, false);
    check((GetKeyState(VK_CAPITAL) & 1) == 1 && (GetKeyState('B') & 1) == 0, "caps toggles on a press; other keys do not toggle");
    pv_key_event(VK_CAPITAL, true);
    pv_key_event(VK_CAPITAL, false);
    check((GetKeyState(VK_CAPITAL) & 1) == 0, "caps toggles back");

    // With the host's functions: they decide what is held; focus loss reads as up.
    static bool hostDown[256] = {};
    static bool focused = true;
    PvInput host{[](uint8_t vk) { return hostDown[vk]; }, [] { return focused; }};
    pv_input_configure(&host);
    hostDown['E'] = true;
    SHORT first = GetAsyncKeyState('E');
    check(first == static_cast<SHORT>(0x8001), "host: held, and pressed the first time it is seen");
    check(GetAsyncKeyState('E') == static_cast<SHORT>(0x8000), "host: still held, no new press");
    focused = false;
    check(GetAsyncKeyState('E') == 0 && GetKeyState('E') == 0, "host: no focus reads as up");
    focused = true;
    check(GetAsyncKeyState('E') == static_cast<SHORT>(0x8001), "host: focus back and still held is a new press");
    hostDown['E'] = false;
    check(GetAsyncKeyState('E') == 0, "host: released");
    hostDown[0xA0] = true;
    check(GetAsyncKeyState(0x10) == static_cast<SHORT>(0x8001) && (GetKeyState(0x10) & 0x8000) != 0, "host: left Shift reads as Shift");
    check(GetAsyncKeyState(0x11) == 0, "host: left Shift is not Control");
    hostDown[0xA0] = false;
    hostDown[0xA3] = true;
    check((GetAsyncKeyState(0x11) & 0x8000) != 0, "host: right Control reads as Control");
    hostDown[0xA3] = false;
    check(GetAsyncKeyState(0x10) == 0 && GetAsyncKeyState(0x11) == 0, "host: both sides up reads as up");
    hostDown[0xA4] = true;
    check((GetAsyncKeyState(0x12) & 0x8000) != 0, "host: left Alt reads as Alt");
    hostDown[0xA4] = false;
    GetAsyncKeyState(0x12);
    hostDown[1] = true;
    check(GetAsyncKeyState(0x01) == 0, "host: is_key_down is not asked for the mouse buttons");
    pv_mouse_buttons(0x01);
    check(GetAsyncKeyState(0x01) == static_cast<SHORT>(0x8001) && GetAsyncKeyState(0x02) == 0, "mouse: bit 0 is the left button");
    pv_mouse_buttons(0x06);
    check(GetAsyncKeyState(0x01) == 0 && (GetAsyncKeyState(0x02) & 0x8000) && (GetAsyncKeyState(0x04) & 0x8000),
          "mouse: bits 1 and 2 are right and middle, and the left is released");
    focused = false;
    check(GetAsyncKeyState(0x02) == 0, "mouse: no focus reads as up");
    focused = true;
    pv_mouse_buttons(0x00);
    check(GetAsyncKeyState(0x02) == 0 && GetAsyncKeyState(0x04) == 0, "mouse: all released");
    pv_input_configure(nullptr);
    pv_key_event(0xA1, true);
    pv_key_event(0xA1, false);
    check(GetAsyncKeyState(0x10) == 1, "events: a right Shift tap is a Shift press");

    INPUT in{};
    in.type = INPUT_KEYBOARD;
    check(SendInput(1, &in, sizeof in) == 0 && MapVirtualKeyA('B', MAPVK_VK_TO_VSC) == 0, "SendInput injects nothing");

    SRWLOCK lock = SRWLOCK_INIT;
    long counter = 0;
    std::vector<std::thread> th;
    for (int i = 0; i < 4; ++i)
        th.emplace_back([&] {
            for (int k = 0; k < 20000; ++k) {
                AcquireSRWLockExclusive(&lock);
                ++counter;
                ReleaseSRWLockExclusive(&lock);
            }
        });
    for (auto &x : th) x.join();
    check(counter == 80000, "the exclusive lock keeps four threads from losing counts");

    HANDLE rd = nullptr, wr = nullptr;
    check(CreatePipe(&rd, &wr, nullptr, 0), "CreatePipe");
    const char msg[] = "hello";
    check(write(static_cast<int>(reinterpret_cast<intptr_t>(wr)) - 1, msg, 5) == 5, "(write to the pipe)");
    char got[16] = {};
    DWORD gotn = 0;
    check(ReadFile(rd, got, sizeof got, &gotn, nullptr) && gotn == 5 && std::memcmp(got, "hello", 5) == 0, "ReadFile reads what was written");
    CloseHandle(wr);
    check(ReadFile(rd, got, sizeof got, &gotn, nullptr) && gotn == 0, "ReadFile at the end of the pipe gives 0 bytes");
    check(CloseHandle(rd) && !CloseHandle(INVALID_HANDLE_VALUE), "CloseHandle");
    STARTUPINFOA si{};
    PROCESS_INFORMATION pi{};
    char cmd[] = "x";
    check(!CreateProcessA(nullptr, cmd, nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi), "a mod cannot start a program: CreateProcessA fails");
    check(!TerminateProcess(reinterpret_cast<HANDLE>(static_cast<intptr_t>(1234)), 0), "another process is not ours to end");

    long mask = 0xFF;
    check(_InterlockedAnd(&mask, ~1L) == 0xFF && mask == 0xFE, "_InterlockedAnd returns the old value and clears the bit");
    check(VK_GAMEPAD_A == 0xC3 && VK_GAMEPAD_DPAD_RIGHT == 0xCE && WS_EX_NOACTIVATE == 0x08000000L && GWL_EXSTYLE == -20,
          "constants carry the Windows values");

    HANDLE prd = nullptr, pwr = nullptr;
    CreatePipe(&prd, &pwr, nullptr, 0);
    DWORD avail = 99;
    check(PeekNamedPipe(prd, nullptr, 0, nullptr, &avail, nullptr) && avail == 0, "PeekNamedPipe: empty pipe has 0 waiting");
    (void)!write(static_cast<int>(reinterpret_cast<intptr_t>(pwr)) - 1, "abc", 3);
    check(PeekNamedPipe(prd, nullptr, 0, nullptr, &avail, nullptr) && avail == 3, "PeekNamedPipe: counts what was written");
    check(ReadFile(prd, got, 2, &gotn, nullptr) && gotn == 2 &&
              PeekNamedPipe(prd, nullptr, 0, nullptr, &avail, nullptr) && avail == 1, "PeekNamedPipe: counts what is left");
    CloseHandle(pwr);
    CloseHandle(prd);

    HANDLE lg = CreateFileA((d + "/log.txt").c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, CREATE_ALWAYS,
                            FILE_ATTRIBUTE_NORMAL, nullptr);
    check(lg != INVALID_HANDLE_VALUE && GetFileAttributesA((d + "/log.txt").c_str()) == FILE_ATTRIBUTE_NORMAL, "CreateFileA makes the file");
    CloseHandle(lg);
    check(CreateFileA((d + "/no/such/log.txt").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr) == INVALID_HANDLE_VALUE,
          "CreateFileA in a missing folder is INVALID_HANDLE_VALUE");
    STARTUPINFOW siw{};
    PROCESS_INFORMATION piw{};
    wchar_t wcmd[] = L"x";
    check(!CreateProcessW(nullptr, wcmd, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &siw, &piw), "CreateProcessW fails, as CreateProcessA does");

    std::string clean = "rm -r " + d;
    (void)!system(clean.c_str());
    std::printf(g_failed ? "FAILED\n" : "win32 compat unit OK\n");
    return g_failed ? 1 : 0;
}
