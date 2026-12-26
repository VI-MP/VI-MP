// The start of the game, before its world is up: no script of the game runs yet, so scriptMain (vimp.cpp) does not
// either. From the moment the game has a window until scriptMain begins, a thread of ours (vimp.cpp, earlyMain) shows
// the server's loading screen over the start screen and the game's own loading screens, and presses the button the
// start screen waits for: a player who came with `vimp play` has already said where they are going.
//
// This file is when to press what (early_test.cpp). The key is the game's alone (keyfilter::press): another window in
// front gets nothing, and the start goes on behind it. It stops for good once nothing moved for kGiveUpMs: a game that
// waits for something else then (a sign-in, a warning) is the player's, with the loading screen out of the way. A
// first start that makes its shaders for ten minutes moves all along (loadprogress.h counts them).
#pragma once
#include <cstdint>

namespace early {

constexpr uint64_t kFirstMs = 4000;    // after the window is there: the game is still setting up
constexpr uint64_t kEveryMs = 900;
constexpr uint64_t kGiveUpMs = 180000;

// The layers' keys for the pad's A (larp and VODKA: Shift and Enter), one after the other: a layer asks for Shift as
// either side of the keyboard or as both.
constexpr int kKeys[] = {0x10 /* VK_SHIFT */, 0xA0 /* VK_LSHIFT */, 0x0D /* VK_RETURN */};

// The page is drawn into the game's own frame (nui_frame.h), which needs Direct3D 12 in the process: asked for before,
// it would go to a window over the game for the whole session. A layer without it gets that window after a while.
constexpr uint64_t kNoDirect3dMs = 5000;
inline bool mayShow(bool direct3d, uint64_t windowAt, uint64_t now) { return direct3d || now - windowAt >= kNoDirect3dMs; }

struct Presses {
    uint64_t next = 0;
    int n = 0;
};

// `movedAt`: when the start last got further (the window came, a shader was done, the shaders were all done).
inline bool gaveUp(uint64_t movedAt, uint64_t now) { return now - movedAt >= kGiveUpMs; }

// The key to press now, 0 for none. `windowAt`: when the game's window came.
inline int keyNow(Presses& p, uint64_t windowAt, uint64_t now) {
    if (now - windowAt < kFirstMs || now < p.next) return 0;
    p.next = now + kEveryMs;
    return kKeys[p.n++ % (sizeof kKeys / sizeof kKeys[0])];
}

}  // namespace early
