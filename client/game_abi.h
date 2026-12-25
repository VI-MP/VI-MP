#pragma once

#ifdef _WIN32
#define VIMP_GAMECALL
#else
#define VIMP_GAMECALL __attribute__((ms_abi))
#endif

#if (defined(_WIN32) && defined(_MSC_VER)) || defined(PENGVIN_NATIVE)
#define VIMP_GAME_MEMORY 1
#endif

#if defined(_MSC_VER) || defined(PENGVIN_NATIVE) || !defined(_WIN32)
#include <windows.h>
namespace vimp {
// Runs body, then cleanup even when body faults. True: it faulted.
template <class Body, class Cleanup>
bool tryFinally(Body&& body, Cleanup&& cleanup) {
#ifdef _MSC_VER
    __try {
        __try {
            body();
        } __finally {
            cleanup();
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return true;
    }
    return false;
#else
    volatile bool faulted = false;
    __try {
        body();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        faulted = true;
    }
    cleanup();
    return faulted;
#endif
}
}  // namespace vimp
#endif
