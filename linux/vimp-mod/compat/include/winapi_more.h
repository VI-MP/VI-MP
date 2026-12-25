#pragma once
// SPDX-License-Identifier: GPL-3.0-or-later
// More Win32 for client/vimp.cpp on PengVIn: the names its own code calls, with real bodies where Linux has a
// meaning for them (compat/win32_more.cpp, libc only) and a plain "not here" where it has none. Included by
// windows.h. See linux/PARITY.md.
#include <cstdint>
#include <cstdio>

#define NTAPI

// libstdc++ defines __try and __catch for its own templates. Every standard header is read first, so that the
// definition below does not reach them (a header first read after it would expand its __try to PV_TRY).
#include <cstddef>
#include <cerrno>
#if defined(__GLIBCXX__)
#include <bits/stdc++.h>
#endif
#undef __try
#undef __catch
// Structured exceptions are PengVIn's fault guard: __try { ... } __except (...) { ... } runs the handler when the body
// faults (an access violation), as EXCEPTION_EXECUTE_HANDLER did. Every __except in client/ asks for exactly that.
#define __try PV_TRY
#define __except(filter) PV_EXCEPT()
inline void SecureZeroMemory(void *p, size_t n) {
    volatile unsigned char *v = static_cast<volatile unsigned char *>(p);
    while (n--) *v++ = 0;
}
#ifndef WAIT_TIMEOUT
#define WAIT_TIMEOUT 258
#endif
inline DWORD GetLastError() { return static_cast<DWORD>(errno); }
#define EXCEPTION_EXECUTE_HANDLER 1
#define EXCEPTION_CONTINUE_SEARCH 0
typedef void *PVOID;
typedef unsigned long ULONG;
typedef unsigned int UINT;
typedef int INT;
typedef unsigned char BOOLEAN;
typedef unsigned long ULONG_PTR;

#define VK_MBUTTON 0x04
#define VK_XBUTTON1 0x05
#define VK_XBUTTON2 0x06
#define VK_F24 0x87
#define FILE_ATTRIBUTE_NORMAL 0x80
#ifndef INFINITE
#define INFINITE 0xFFFFFFFFu
#endif
#define WAIT_OBJECT_0 0
#define WAIT_FAILED 0xFFFFFFFFu

// ---- environment, time, text files --------------------------------------------------------------------------
DWORD GetEnvironmentVariableA(const char *name, char *buf, DWORD size);
DWORD GetEnvironmentVariableW(const wchar_t *name, wchar_t *buf, DWORD size);
struct SYSTEMTIME {
    WORD wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds;
};
void GetLocalTime(SYSTEMTIME *t);
// [section] key=value files. Not the "section == null" forms (a list of names): nothing here asks for them.
DWORD GetPrivateProfileStringA(const char *section, const char *key, const char *def, char *out, DWORD size,
                               const char *file);

// ---- files and names ----------------------------------------------------------------------------------------
BOOL CreateDirectoryA(const char *path, void *security);
DWORD GetFileAttributesA(const char *path);
BOOL GetFileAttributesExA(const char *path, GET_FILEEX_INFO_LEVELS level, void *data);
BOOL MoveFileExA(const char *from, const char *to, DWORD flags);
BOOL DeleteFileA(const char *path);
DWORD GetModuleFileNameA(HMODULE module, char *buf, DWORD size);
HMODULE GetModuleHandleA(const char *name);
BOOL GetComputerNameA(char *buf, DWORD *size);
DWORD GetCurrentThreadId();
extern "C" BOOLEAN SystemFunction036(PVOID buf, ULONG len);  // RtlGenRandom

// _fsopen and the 64-bit stdio names (the sharing flag means nothing here).
#define _SH_DENYWR 0x20
#define _SH_DENYNO 0x40
inline FILE *_fsopen(const char *path, const char *mode, int) { return fopen(path, mode); }
#define _fileno fileno
#define _fseeki64 fseeko
#define _ftelli64 ftello

// ---- keys -----------------------------------------------------------------------------------------------------
// GetAsyncKeyState: bit 0x8000 is "held now" (the host's is_key_down, false while the game window has no focus), bit 1
// is "went down since the last call" (a latch set by key-down edges). GetKeyState: 0x8000 held, bit 1 the toggle of
// Caps Lock, Num Lock and Scroll Lock. The mod hands the host's functions to pv_input_configure and feeds every key
// event it is given to pv_key_event; with no host function the events alone decide what is held (tests, headless).
struct PvInput {
    bool (*is_key_down)(uint8_t vk);
    bool (*window_focused)(void);
};
void pv_input_configure(const PvInput *input);
void pv_key_event(int vk, bool down);
// The host's mouse buttons (on_mouse): bit 0 left, bit 1 right, bit 2 middle, measured in the game. They read as
// VK_LBUTTON, VK_RBUTTON and VK_MBUTTON; the host's is_key_down does not answer for them. Other bits are ignored.
void pv_mouse_buttons(uint8_t buttons);
SHORT GetAsyncKeyState(int vk);
SHORT GetKeyState(int vk);
// SendInput injects keys and mouse moves for the test mode (autotest); nothing is injected here: it returns 0.
#define INPUT_MOUSE 0
#define INPUT_KEYBOARD 1
#define KEYEVENTF_KEYUP 0x0002
#define KEYEVENTF_SCANCODE 0x0008
#define MOUSEEVENTF_MOVE 0x0001
#define MAPVK_VK_TO_VSC 0
struct INPUT {
    DWORD type;
    union {
        struct {
            LONG dx, dy;
            DWORD mouseData, dwFlags, time;
            ULONG_PTR dwExtraInfo;
        } mi;
        struct {
            WORD wVk, wScan;
            DWORD dwFlags, time;
            ULONG_PTR dwExtraInfo;
        } ki;
    };
};
UINT SendInput(UINT count, INPUT *inputs, int size);
UINT MapVirtualKeyA(UINT code, UINT type);

// ---- locks ----------------------------------------------------------------------------------------------------
struct SRWLOCK {
    volatile int state;
};
#define SRWLOCK_INIT {0}
void AcquireSRWLockExclusive(SRWLOCK *lock);
void ReleaseSRWLockExclusive(SRWLOCK *lock);
BOOLEAN TryAcquireSRWLockExclusive(SRWLOCK *lock);

// ---- processes and pipes ------------------------------------------------------------------------------------
// A mod cannot start a program itself on PengVIn (only through the host's programs API, and only the helper). So
// CreateProcessA fails, and what vimp.cpp does when a program will not start is what happens. Pipes and handles
// are real file descriptors (the handle is the descriptor plus one).
struct SECURITY_ATTRIBUTES {
    DWORD nLength;
    void *lpSecurityDescriptor;
    BOOL bInheritHandle;
};
struct STARTUPINFOA {
    DWORD cb;
    char *lpReserved, *lpDesktop, *lpTitle;
    DWORD dwX, dwY, dwXSize, dwYSize, dwXCountChars, dwYCountChars, dwFillAttribute, dwFlags;
    WORD wShowWindow, cbReserved2;
    BYTE *lpReserved2;
    HANDLE hStdInput, hStdOutput, hStdError;
};
struct PROCESS_INFORMATION {
    HANDLE hProcess, hThread;
    DWORD dwProcessId, dwThreadId;
};
#define HANDLE_FLAG_INHERIT 1
#define STARTF_USESTDHANDLES 0x100
#define STD_INPUT_HANDLE ((DWORD)-10)
#define CREATE_NO_WINDOW 0x08000000
BOOL CreatePipe(HANDLE *read, HANDLE *write, SECURITY_ATTRIBUTES *security, DWORD size);
BOOL SetHandleInformation(HANDLE handle, DWORD mask, DWORD flags);
HANDLE GetStdHandle(DWORD which);
BOOL CreateProcessA(const char *app, char *cmd, void *pa, void *ta, BOOL inherit, DWORD flags, void *env,
                    const char *dir, STARTUPINFOA *si, PROCESS_INFORMATION *pi);
BOOL CloseHandle(HANDLE handle);
BOOL ReadFile(HANDLE handle, void *buf, DWORD size, DWORD *got, void *overlapped);
DWORD WaitForSingleObject(HANDLE handle, DWORD ms);
// TerminateProcess(GetCurrentProcess(), code) ends the game; any other process is not ours to end.
BOOL TerminateProcess(HANDLE process, UINT code);

// ---- constants the smaller UI headers use (Windows values) ----------------------------------------------------
#define VK_GAMEPAD_A 0xC3
#define VK_GAMEPAD_B 0xC4
#define VK_GAMEPAD_RIGHT_SHOULDER 0xC7
#define VK_GAMEPAD_LEFT_SHOULDER 0xC8
#define VK_GAMEPAD_DPAD_UP 0xCB
#define VK_GAMEPAD_DPAD_DOWN 0xCC
#define VK_GAMEPAD_DPAD_LEFT 0xCD
#define VK_GAMEPAD_DPAD_RIGHT 0xCE
#define GWL_EXSTYLE (-20)
#define WS_EX_TOOLWINDOW 0x00000080L
#define WS_EX_NOACTIVATE 0x08000000L
typedef unsigned long SIZE_T;

// _InterlockedAnd returns the old value, as the MSVC intrinsic does.
inline long _InterlockedAnd(volatile long *target, long mask) { return __atomic_fetch_and(target, mask, __ATOMIC_SEQ_CST); }

// ---- starting programs (lobby.h) ------------------------------------------------------------------------------
// vimp.exe does not exist on Linux and a mod cannot start a program itself, so CreateProcessW fails with ENOSYS and
// lobby.h shows its own "did not start" text. The server list and "restart on this server" need their own Linux
// design: see "Gaps" in PARITY.md.
struct STARTUPINFOW {
    DWORD cb;
    wchar_t *lpReserved, *lpDesktop, *lpTitle;
    DWORD dwX, dwY, dwXSize, dwYSize, dwXCountChars, dwYCountChars, dwFillAttribute, dwFlags;
    WORD wShowWindow, cbReserved2;
    BYTE *lpReserved2;
    HANDLE hStdInput, hStdOutput, hStdError;
};
typedef void *LPPROC_THREAD_ATTRIBUTE_LIST;
struct STARTUPINFOEXW {
    STARTUPINFOW StartupInfo;
    LPPROC_THREAD_ATTRIBUTE_LIST lpAttributeList;
};
#define PROC_THREAD_ATTRIBUTE_HANDLE_LIST 0x00020002
#define EXTENDED_STARTUPINFO_PRESENT 0x00080000
#define CREATE_NEW_PROCESS_GROUP 0x00000200
#define CREATE_BREAKAWAY_FROM_JOB 0x01000000
#define CREATE_ALWAYS 2
#define GENERIC_WRITE 0x40000000
#define FILE_SHARE_READ 1
#define FILE_SHARE_WRITE 2
BOOL CreateProcessW(const wchar_t *app, wchar_t *cmd, void *pa, void *ta, BOOL inherit, DWORD flags, void *env,
                    const wchar_t *dir, STARTUPINFOW *si, PROCESS_INFORMATION *pi);
BOOL PeekNamedPipe(HANDLE pipe, void *buf, DWORD size, DWORD *got, DWORD *avail, DWORD *left);
BOOL GetExitCodeProcess(HANDLE process, DWORD *code);
BOOL InitializeProcThreadAttributeList(LPPROC_THREAD_ATTRIBUTE_LIST list, DWORD count, DWORD flags, SIZE_T *size);
BOOL UpdateProcThreadAttribute(LPPROC_THREAD_ATTRIBUTE_LIST list, DWORD flags, ULONG_PTR attribute, void *value,
                               SIZE_T size, void *previous, SIZE_T *returned);
void DeleteProcThreadAttributeList(LPPROC_THREAD_ATTRIBUTE_LIST list);
HANDLE CreateFileA(const char *path, DWORD access, DWORD share, SECURITY_ATTRIBUTES *sa, DWORD disposition,
                   DWORD flags, HANDLE templ);
#define CP_ACP 0  // the shim converts everything as UTF-8 whatever the code page: right for Linux paths
#include <strings.h>
typedef uintptr_t WPARAM;
typedef struct tagPOINT {
    LONG x, y;
} POINT;
using HINSTANCE = void *;
#define WM_KEYDOWN 0x0100
#define WM_KEYUP 0x0101
#define WM_CHAR 0x0102
#define WM_DEADCHAR 0x0103
#define WM_SYSKEYDOWN 0x0104
#define WM_SYSKEYUP 0x0105
#define WM_SYSCHAR 0x0106
#define WM_SYSDEADCHAR 0x0107
// The window frame (nui_surface.h, FrameLoop).
#define WM_NCLBUTTONDOWN 0x00A1
#define WM_NCLBUTTONDBLCLK 0x00A3
#define WM_NCRBUTTONDOWN 0x00A4
#define MK_LBUTTON 0x0001
#define MK_RBUTTON 0x0002
#define WM_MOUSEMOVE 0x0200
#define WM_LBUTTONDOWN 0x0201
#define WM_LBUTTONUP 0x0202
#define WM_LBUTTONDBLCLK 0x0203
#define WM_RBUTTONDOWN 0x0204
#define WM_RBUTTONUP 0x0205
#define WM_RBUTTONDBLCLK 0x0206
#define WM_MBUTTONDOWN 0x0207
#define WM_MBUTTONUP 0x0208
#define WM_MBUTTONDBLCLK 0x0209
#define WM_MOUSEWHEEL 0x020A
#define WM_XBUTTONDOWN 0x020B
#define WM_XBUTTONUP 0x020C
#define WM_XBUTTONDBLCLK 0x020D
#define WM_MOUSEHWHEEL 0x020E
#define XBUTTON1 0x0001
#define XBUTTON2 0x0002
#define VK_NUMLOCK 0x90
#define LOWORD(l) (static_cast<uint16_t>(static_cast<uintptr_t>(l) & 0xFFFF))
#define HIWORD(l) (static_cast<uint16_t>((static_cast<uintptr_t>(l) >> 16) & 0xFFFF))
#define SW_SHOWNORMAL 1
#define MEM_RELEASE 0x8000
inline int _stricmp(const char *a, const char *b) { return strcasecmp(a, b); }
BOOL VirtualFree(void *address, size_t size, DWORD type);
HINSTANCE ShellExecuteA(HWND, const char *operation, const char *file, const char *params, const char *dir,
                        int show);
#ifndef __stdcall
#define __stdcall
#endif
typedef uint64_t ULONGLONG;
#define YieldProcessor() __builtin_ia32_pause()
inline LONG InterlockedExchange(volatile LONG *target, LONG value) {
    return __atomic_exchange_n(target, value, __ATOMIC_SEQ_CST);
}
BOOL WaitOnAddress(volatile void *address, void *undesired, size_t size, DWORD milliseconds);
void WakeByAddressSingle(void *address);

