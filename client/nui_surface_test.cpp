// nui_surface_test: in-game pages without the game or the helper (nui_surface.h): the picture's triple buffer and
// changed rectangles, the input ring, which messages a page with the focus takes, and the page's cursor; and the
// drawing into the game's frame without Direct3D (nui_frame.h): the changed rectangle's upload, premultiplied
// blending, where the quads go, the back buffer formats, finding the game's queue, falling back.
#include "nui_surface.h"
#include "nui_frame.h"

#include <cmath>

#include <cstdio>
#include <vector>

static int g_failed = 0, g_checks = 0;
static void check(bool ok, const char* what) {
    ++g_checks;
    if (!ok) {
        ++g_failed;
        std::printf("FAILED: %s\n", what);
    }
}

using namespace nuisurf;

// The helper's side of the triple buffer (cli/src/nui_surface.rs, Publisher), to drive take() with.
struct Writer {
    uint32_t back = 0;
    Rect carried;
    static Rect unite(Rect a, Rect b) {
        if (a.empty()) return b;
        if (b.empty()) return a;
        return Rect{std::min(a.left, b.left), std::min(a.top, b.top), std::max(a.right, b.right), std::max(a.bottom, b.bottom)};
    }
    void publish(std::atomic<uint32_t>& middle, Rect changed, Rect* dirty) {
        const bool pending = (middle.load() & kFresh) != 0;
        const Rect r = pending ? unite(carried, changed) : changed;
        dirty[back] = r;
        const uint32_t prev = middle.exchange(back | kFresh);
        carried = r;
        back = prev & 3;
    }
};

int main() {
    {
        // The section's layout is the helper's.
        check(surfaceBytes(1920, 1080) == 4096 + 3ull * 1920 * 1080 * 4, "three slots after a 4 KB header");
        check(slotOffset(2, 1280, 720) == 4096 + 2ull * 1280 * 720 * 4, "slot 2's offset");
        check(slotOffset(1, 7, 3) % 4 == 0, "a slot starts on a DWORD (CreateDIBSection's offset)");
    }
    {
        std::atomic<uint32_t> middle{1};
        uint32_t front = 2;
        Writer w;
        Rect dirty[3];
        check(take(middle, front) == -1, "nothing published: nothing to show");
        w.publish(middle, Rect{0, 0, 10, 10}, dirty);
        const int s1 = take(middle, front);
        check(s1 == 0, "the first picture is in slot 0");
        check(take(middle, front) == -1, "taken once: nothing new");
        // Two pictures before the reader looks: it gets the newest, with both changes.
        w.publish(middle, Rect{100, 100, 110, 110}, dirty);
        w.publish(middle, Rect{200, 5, 201, 6}, dirty);
        const int s2 = take(middle, front);
        check(s2 >= 0 && s2 != static_cast<int>(w.back), "never the slot being written");
        check(s2 >= 0 && dirty[s2].left == 100 && dirty[s2].top == 5 && dirty[s2].right == 201 && dirty[s2].bottom == 110,
              "a skipped picture's change is in the next one's rectangle");
        // Many rounds: the three slots stay three.
        bool ok = true;
        for (int i = 0; i < 100; ++i) {
            w.publish(middle, Rect{i, i, i + 1, i + 1}, dirty);
            if (i % 3) {
                const int s = take(middle, front);
                const uint32_t m = middle.load() & 3;
                ok &= s >= 0 && static_cast<uint32_t>(s) != w.back && m != w.back && static_cast<uint32_t>(s) != m;
            }
        }
        check(ok, "reader, writer and middle always hold three different slots");
    }
    {
        Rect r = clampDirty(Rect{-5, 10, 5000, 20}, 1920, 1080);
        check(r.left == 0 && r.right == 1920 && r.top == 10 && r.bottom == 20, "a rectangle is cut to the picture");
        r = clampDirty(Rect{50, 50, 10, 10}, 640, 480);
        check(r.left == 0 && r.right == 640 && r.bottom == 480, "a broken rectangle means the whole picture");
    }
    {
        // The ring: 4 events, wrapping, full.
        std::vector<uint8_t> ring(kInOffEvents + 4 * kEventBytes);
        const uint32_t cap = 4;
        std::memcpy(ring.data() + kInOffCapacity, &cap, 4);
        const uint32_t start = 0xFFFFFFFEu;  // about to wrap
        std::memcpy(ring.data() + kInOffHead, &start, 4);
        std::memcpy(ring.data() + kInOffTail, &start, 4);
        Event e;
        e.kind = EV_CHAR;
        bool all = true;
        for (uint32_t i = 0; i < 4; ++i) e.a = 'a' + i, all &= push(ring.data(), e);
        check(all, "four events fit");
        e.a = 'z';
        check(!push(ring.data(), e), "the fifth does not");
        uint32_t dropped = 0, head = 0;
        std::memcpy(&dropped, ring.data() + kInOffDropped, 4);
        std::memcpy(&head, ring.data() + kInOffHead, 4);
        check(dropped == 1 && head == 2, "dropped counted; the head wrapped");
        Event got;
        std::memcpy(&got, ring.data() + kInOffEvents + (0xFFFFFFFFu & 3) * kEventBytes, kEventBytes);
        check(got.a == 'b', "the second event sits at slot (start + 1) & 3");
        // The event's bytes are the helper's: u8 kind, u8 flags, u16 mods, u32 a, i32 x, i32 y.
        Event k;
        k.kind = EV_WHEEL;
        k.flags = 1;
        k.mods = 0x0102;
        k.a = static_cast<uint32_t>(-240);
        k.x = -5;
        k.y = 1080;
        uint8_t b[16];
        std::memcpy(b, &k, 16);
        const uint8_t want[16] = {7, 1, 0x02, 0x01, 0x10, 0xFF, 0xFF, 0xFF, 0xFB, 0xFF, 0xFF, 0xFF, 0x38, 0x04, 0, 0};
        check(std::memcmp(b, want, 16) == 0, "event bytes as cli/src/nui_surface.rs reads them");
        // A ring with a broken capacity takes nothing.
        std::vector<uint8_t> bad(kInOffEvents + 64);
        const uint32_t three = 3;
        std::memcpy(bad.data() + kInOffCapacity, &three, 4);
        check(!push(bad.data(), e), "a capacity that is not a power of two: nothing written");
    }
    {
        const Focus none{}, kb{true, false, false}, kbKeep{true, false, true}, cursor{false, true, false}, both{true, true, false};
        check(route(WM_KEYDOWN, 'A', none, false) == Route::Pass, "no focus: keys are the game's");
        check(route(WM_KEYDOWN, 'A', kb, false) == Route::Take, "keyboard focus: the page takes keys");
        check(route(WM_KEYDOWN, 'A', kbKeep, false) == Route::Take, "keepInput: still the page's (the game reads its own)");
        check(route(WM_SYSKEYDOWN, VK_F4, kb, false) == Route::Pass, "Alt+F4 still reaches the game's window");
        check(route(WM_KEYUP, 'A', none, true) == Route::Forward, "a key the page saw go down: its up goes there too");
        check(route(WM_KEYUP, 'A', none, false) == Route::Pass, "an up of a key the page never saw: the game's");
        check(route(WM_CHAR, 'a', kb, false) == Route::Take, "characters go to the page");
        check(route(WM_DEADCHAR, '^', kb, false) == Route::Drop, "a dead key's half goes nowhere");
        check(route(WM_SYSCHAR, 'f', kb, false) == Route::Drop, "Alt+key's character is not text");
        check(route(WM_CHAR, 'a', cursor, false) == Route::Pass, "cursor-only focus: characters stay the game's");
        check(route(WM_MOUSEMOVE, 0, kb, false) == Route::Pass, "keyboard-only focus: the mouse stays the game's");
        check(route(WM_LBUTTONDOWN, 0, cursor, false) == Route::Take, "cursor focus: the page takes clicks");
        check(route(WM_MOUSEWHEEL, 0, both, false) == Route::Take, "and the wheel");
        check(route(WM_XBUTTONUP, 0, cursor, false) == Route::Take, "and the side buttons");
        check(route(WM_TIMER, 0, both, false) == Route::Pass, "other messages are never touched");
        check(takeRaw(true, cursor) && !takeRaw(true, Focus{false, true, true}), "raw mouse: held back unless keepInput");
        check(takeRaw(false, kb) && !takeRaw(false, kbKeep) && !takeRaw(false, cursor), "raw keyboard: only with the keyboard");
    }
    {
        // WM_KEYDOWN's lParam: repeat count 1, scan 0x1E, extended, previous state down.
        const LPARAM lp = 1 | (0x1E << 16) | (1 << 24) | (1 << 30);
        check(keyBits('A', lp) == (0x41u | 0x1Eu << 8 | 1u << 16 | 1u << 17), "vk, scan, extended and repeat");
        check(buttonOf(WM_RBUTTONDBLCLK, 0) == 1 && buttonOf(WM_MBUTTONUP, 0) == 2, "right and middle");
        check(buttonOf(WM_XBUTTONDOWN, MAKEWPARAM(0, XBUTTON2)) == 4 && buttonOf(WM_XBUTTONDOWN, MAKEWPARAM(0, XBUTTON1)) == 3,
              "back and forward");
        check(isButtonDown(WM_LBUTTONDBLCLK) && isButtonUp(WM_XBUTTONUP) && !isButtonDown(WM_MOUSEWHEEL), "down, up");
    }
    {
        Cursor c;
        c.size(1920, 1080);
        c.absolute(100, 200);
        check(c.x == 100 && c.y == 200, "absolute: Windows' cursor");
        check(!c.step(10, 10) && c.x == 100, "absolute: raw steps do not move it");
        c.absolute(5000, -3);
        check(c.x == 1919 && c.y == 0, "kept inside the client area");
        c.relative = true;
        c.center();
        check(c.x == 960 && c.y == 540, "relative starts in the middle");
        c.absolute(0, 0);
        check(c.x == 960, "relative: a pinned Windows cursor is ignored");
        check(c.step(-1000, 25) && c.x == 0 && c.y == 565, "relative: raw steps, clamped");
        c.place(0.5f, 1.0f);
        check(c.x == 960 && c.y == 1079, "SetCursorLocation's 0..1");
        c.size(800, 600);
        check(c.x == 799 && c.y == 599, "a smaller window pulls it in");
    }
    {
        StepSource s;
        check(s.hookCounts(1000), "no raw mouse ever (SDL 3 reads it elsewhere): the mouse hook moves the cursor");
        s.raw(1000);
        check(!s.hookCounts(1000) && !s.hookCounts(1499), "raw steps come: the hook does not count them twice");
        check(s.hookCounts(1500), "they stopped coming: the hook again");
    }
    {
        std::vector<uint32_t> px(32 * 32);
        drawArrow(px.data(), 32, 32);
        check(px[0] == 0xFF000000u && px[2 * 32 + 1] == 0xFFFFFFFFu && px[31] == 0 && px[31 * 32 + 31] == 0,
              "the arrow: black edge, white fill, clear around");
    }

    // ---- nui_frame.h ---------------------------------------------------------------------------------------
    {
        using namespace nuiframe;
        // A changed rectangle of a 1920-wide picture: rows padded to 256 bytes in the upload buffer.
        const Upload u = uploadFor(Rect{10, 20, 110, 25}, 1920 * 4);
        check(u.x == 10 && u.y == 20 && u.w == 100 && u.h == 5, "upload: the rectangle");
        check(u.rowBytes == 400 && u.pitch == 512, "upload: 400 bytes a row, pitch 512 (256-aligned)");
        check(u.bytes == 512ull * 4 + 400, "upload: the last row unpadded");
        check(u.srcOffset == 20ull * 1920 * 4 + 10 * 4, "upload: where it starts in the slot");
        const Upload whole = uploadFor(Rect{0, 0, 1920, 1080}, 1920 * 4);
        check(whole.pitch == 7680 && whole.bytes == 7680ull * 1080, "upload: a whole 1080p picture, no padding (7680 = 30 x 256)");
        const Upload odd = uploadFor(Rect{0, 0, 1366, 1}, 1366 * 4);
        check(odd.pitch == 5632 && odd.bytes == 5464, "upload: 1366 wide pads to 5632");
        check(uploadFor(Rect{5, 5, 5, 9}, 64).empty() && uploadFor(Rect{}, 64).empty(), "upload: nothing for an empty rectangle");
        check(alignUp(0, 512) == 0 && alignUp(1, 512) == 512 && alignUp(512, 512) == 512 && alignUp(513, 512) == 1024, "alignUp");

        // copyRows: only the rectangle, at the pitch.
        const uint32_t W = 70, H = 9, stride = W * 4;
        std::vector<uint8_t> slot(stride * H);
        for (size_t i = 0; i < slot.size(); ++i) slot[i] = static_cast<uint8_t>(i * 7 + 3);
        const Upload c = uploadFor(clampDirty(Rect{3, 2, 68, 7}, W, H), stride);
        std::vector<uint8_t> up(c.bytes, 0xEE);
        copyRows(slot.data(), stride, up.data(), c);
        bool same = true;
        for (uint32_t y = 0; y < c.h; ++y)
            same = same && std::memcmp(&up[y * c.pitch], &slot[(2 + y) * stride + 3 * 4], c.rowBytes) == 0;
        check(same, "copyRows: each row of the rectangle lands at its pitch");
        check(c.pitch == 512 && up[c.rowBytes] == 0xEE, "copyRows: the padding is left alone");
        // A broken rectangle from the section becomes the whole picture (clampDirty), never a copy outside it.
        const Upload b = uploadFor(clampDirty(Rect{-50, 3, 9999, 2}, W, H), stride);
        check(b.x == 0 && b.y == 0 && b.w == W && b.h == H, "a broken rectangle uploads the whole picture");
        const Upload b2 = uploadFor(clampDirty(Rect{60, 0, 9999, 9999}, W, H), stride);
        check(b2.x == 60 && b2.w == 10 && b2.h == H && b2.srcOffset + (b2.h - 1ull) * stride + b2.rowBytes <= slot.size(),
              "a rectangle past the edge is cut to the picture");

        // Premultiplied colour: the blend ONE / INV_SRC_ALPHA.
        check(premultiply(0x80FF0000u) == 0x80800000u, "premultiply: half-alpha red");
        check(premultiply(0xFF123456u) == 0xFF123456u && premultiply(0x00FFFFFFu) == 0, "premultiply: opaque unchanged, clear to 0");
        check(premultipliedOk(0x80800000u) && !premultipliedOk(0x80FF0000u), "a premultiplied pixel has no colour above alpha");
        check(over(0xFF00FF00u, 0x00000000u) == 0xFF00FF00u, "over: a clear page leaves the game as it is");
        check(over(0xFF00FF00u, 0xFFFF0000u) == 0xFFFF0000u, "over: an opaque page covers it");
        const uint32_t mixed = over(0xFF0000FFu, premultiply(0x80FF0000u));
        check(((mixed >> 16) & 0xFF) == 0x80 && (mixed & 0xFF) == 0x7F && (mixed >> 24) == 0xFF, "over: half red on blue");
        bool arrowOk = true;
        std::vector<uint32_t> ar(32 * 32);
        drawArrow(ar.data(), 32, 32);
        for (uint32_t v : ar) arrowOk = arrowOk && premultipliedOk(v);
        check(arrowOk, "the cursor's arrow is premultiplied");

        // Quads in clip space.
        const Quad f = full();
        check(f.x0 == -1 && f.y0 == 1 && f.x1 == 1 && f.y1 == -1, "the page covers the back buffer");
        const Quad q = clip(0, 0, 960, 540, 1920, 1080);
        check(q.x0 == -1 && q.y0 == 1 && q.x1 == 0 && q.y1 == 0, "clip: the top-left quarter");
        const Quad cq = cursorQuad(960, 540, 1920, 1080, 3840, 2160, 32);
        check(std::fabs(cq.x0 - 0) < 1e-6 && std::fabs(cq.y0 - 0) < 1e-6 && std::fabs(cq.x1 - 64.0f / 3840 * 2) < 1e-6,
              "the cursor: client pixels scaled to a bigger back buffer");
        const Quad cz = cursorQuad(0, 0, 0, 0, 0, 0, 32);
        check(std::isfinite(cz.x0) && std::isfinite(cz.y1), "the cursor: no division by zero on an empty size");

        // Back buffer formats.
        check(targetOf(FMT_B8G8R8A8_UNORM, CS_UNKNOWN) == Target::Sdr && targetOf(FMT_R8G8B8A8_UNORM, CS_SRGB) == Target::Sdr, "8-bit: as it is");
        check(targetOf(FMT_R10G10B10A2_UNORM, CS_UNKNOWN) == Target::Sdr, "10-bit, colour space not seen: SDR");
        check(targetOf(FMT_R10G10B10A2_UNORM, CS_HDR10) == Target::Hdr10, "10-bit HDR10: not drawn");
        check(targetOf(FMT_R16G16B16A16_FLOAT, CS_SCRGB) == Target::Linear, "FP16: linearised");
        check(targetOf(2 /* R32G32B32A32_FLOAT */, CS_UNKNOWN) == Target::Unsupported && targetOf(91 /* B8G8R8A8_SRGB */, 0) == Target::Unsupported,
              "anything else: not drawn");

        // Finding the game's queue.
        const uintptr_t devA = 0xA000, devB = 0xB000;
        Candidate cs[3] = {{0x1000, devA, 8000}, {0x2000, devA, 9900}, {0x3000, devB, 9950}};
        uintptr_t words[4] = {0x55, 0x2008, 0x77, 0};
        uintptr_t got = 0;
        check(pickQueue(cs, 3, devA, words, 4, Candidate{}, 10000, got) == Found::InSwapChain && got == 0x2000,
              "queue: the one the swap chain holds (another interface of it, 8 bytes on)");
        uintptr_t words2[2] = {0x3000, 0};
        check(pickQueue(cs, 3, devA, words2, 2, Candidate{}, 10000, got) == Found::OnlyOne && got == 0x2000,
              "queue: one of another device in the chain does not count; the only recent one of ours does");
        check(pickQueue(cs, 3, devA, words2, 2, Candidate{0x1000, devA, 9990}, 10000, got) == Found::ThisThread && got == 0x1000,
              "queue: the presenting thread's last one");
        check(pickQueue(cs, 3, devA, words2, 2, Candidate{0x1000, devA, 5000}, 10000, got) == Found::OnlyOne && got == 0x2000,
              "queue: the thread's last one, but stale: the only recent one");
        Candidate two[2] = {{0x1000, devA, 9900}, {0x2000, devA, 9900}};
        check(pickQueue(two, 2, devA, nullptr, 0, Candidate{}, 10000, got) == Found::None && got == 0, "queue: two recent ones and no other sign: none");
        check(pickQueue(cs, 0, devA, nullptr, 0, Candidate{}, 10000, got) == Found::None, "queue: nothing seen yet");

        // Falling back.
        std::string why;
        check(initialMode(true, false, why) == Draw::Frame && why.empty(), "start: in the frame");
        check(initialMode(false, false, why) == Draw::Overlay, "start: overlay asked for");
        check(initialMode(true, true, why) == Draw::Overlay && !why.empty(), "start: a trial file left by a session that died: overlay");

        Fallback fb;
        Fallback::In in;
        in.now = 1000;
        check(!fb.step(in, why) && fb.mode == Draw::Frame, "nothing shown: stays");
        in.now = 100000;
        check(!fb.step(in, why) && fb.mode == Draw::Frame, "a long time with nothing shown does not count");
        in.want = true;
        in.now = 200000;
        check(!fb.step(in, why), "a page wants showing: the clock starts");
        in.now = 200000 + kNotReadyMs;
        check(!fb.step(in, why), "5 s exactly: still waiting");
        in.lastReady = 204000;
        in.now = 208000;
        check(!fb.step(in, why) && fb.mode == Draw::Frame, "ready lately: fine");
        in.now = 204000 + kNotReadyMs + 1;
        check(fb.step(in, why) && fb.mode == Draw::Overlay && why.find("stopped") != std::string::npos, "ready, then no frame for over 5 s: overlay");

        Fallback never;
        Fallback::In n2;
        n2.want = true;
        n2.now = 50;
        never.step(n2, why);
        n2.now = 50 + kNotReadyMs + 1;
        check(never.step(n2, why) && never.mode == Draw::Overlay && why.find("no frame") != std::string::npos, "never ready in 5 s: overlay");

        Fallback broke;
        Fallback::In n3;
        n3.frameFailed = true;
        why = "the game's swap chain is not Direct3D 12";
        check(broke.step(n3, why) && broke.mode == Draw::Overlay && why == "the game's swap chain is not Direct3D 12",
              "the drawing failed: overlay, with its own reason");
        n3.frameFailed = false;
        check(!broke.step(n3, why) && broke.mode == Draw::Overlay, "the overlay stays while it works");
        n3.overlayFailed = true;
        check(broke.step(n3, why) && broke.mode == Draw::Window, "the overlay failed too: the window mode");
        n3.overlayFailed = false;
        n3.frameFailed = true;
        check(!broke.step(n3, why) && broke.mode == Draw::Window, "never back up from the window mode");
    }

    // ---- world anchors: nui_anchor.h -----------------------------------------------------------------------
    {
        using namespace nuianchor;
        using Vec = std::vector<std::string>;
        Layout l;
        check(parseLayout({"1920", "1080", "1920", "1080", "1.0000"}, l) && l.viewH == 1080 && l.sheets.empty(), "layout: no sheet");
        check(parseLayout({"1920", "1397", "1920", "1080", "1.2500", "a", "0", "1088", "1920", "200", "b", "0", "1296", "300", "101"}, l) &&
                  l.sheets.size() == 2 && l.scale == 1.25f && l.of("b") && l.of("b")->y == 1296 && !l.of("c"),
              "layout: two sheets, as cli/src/nui_sheets.rs writes them");
        const Vec bad[] = {{},
                           {"1920", "1080", "1920", "1080"},
                           {"1920", "1080", "1920", "1081", "1"},
                           {"1920", "1080", "0", "1080", "1"},
                           {"1920", "-1", "1920", "1080", "1"},
                           {"1920", "1080", "1920", "1080", "nan"},
                           {"1920", "1080", "1920", "1080", "0"},
                           {"99999", "1080", "1920", "1080", "1"},
                           {"1920", "1300", "1920", "1080", "1", "a", "0", "1088", "1920"},
                           {"1920", "1300", "1920", "1080", "1", "a", "0", "1088", "1920", "213"},
                           {"1920", "1300", "1920", "1080", "1", "a", "0", "900", "1920", "100"},
                           {"1920", "1300", "1920", "1080", "1", "a", "0", "1088", "0", "100"},
                           {"1920", "1300", "1920", "1080", "1", "", "0", "1088", "10", "100"}};
        bool refused = true;
        for (const Vec& f : bad) {
            Layout x;
            x.w = 7;
            refused = refused && !parseLayout(f, x) && x.w == 7;
        }
        check(refused, "layout: one that makes no sense is refused and changes nothing");

        Layouts ls;
        check(!ls.newest() && !ls.forPicture(1920, 1080), "layouts: none yet");
        for (uint32_t i = 0; i < 12; ++i) {
            Layout x;
            x.w = 100 + i;
            x.h = 50;
            x.viewW = x.w;
            x.viewH = i;
            ls.add(x);
        }
        check(!ls.forPicture(103, 50) && ls.forPicture(104, 50) && ls.newest()->w == 111, "layouts: the last eight are kept");
        Layout again = *ls.newest();
        again.viewH = 33;
        ls.add(again);
        check(ls.forPicture(111, 50)->viewH == 33, "layouts: the newest of a size");
    }
    {
        using namespace nuianchor;
        Anchor ok;
        ok.sw = 100;
        ok.sh = 20;
        check(!nuianchor::check(ok), "anchor: the defaults with a sprite are fine");
        auto refused = [&](auto&& change) {
            Anchor a = ok;
            change(a);
            return nuianchor::check(a) != nullptr;
        };
        check(refused([](Anchor& a) { a.at.x = NAN; }) && refused([](Anchor& a) { a.at.z = INFINITY; }) && refused([](Anchor& a) { a.at.y = 2e5f; }),
              "anchor: a position that is not a place");
        check(refused([](Anchor& a) { a.sw = 0; }) && refused([](Anchor& a) { a.sx = -1; }) && refused([](Anchor& a) { a.sh = NAN; }) &&
                  refused([](Anchor& a) { a.sw = 1e9f; }),
              "anchor: a sprite that is no rectangle");
        check(refused([](Anchor& a) { a.maxDistance = 0; }) && refused([](Anchor& a) { a.maxDistance = 1001; }) && refused([](Anchor& a) { a.maxDistance = NAN; }),
              "anchor: maxDistance");
        check(refused([](Anchor& a) { a.scaleNear = 0; }) && refused([](Anchor& a) { a.scaleFar = 5; }) && refused([](Anchor& a) { a.scaleFar = NAN; }) &&
                  refused([](Anchor& a) { a.opacity = 1.1f; }) && refused([](Anchor& a) { a.fadeFrom = NAN; }) && refused([](Anchor& a) { a.pivotX = NAN; }),
              "anchor: scale, opacity, fadeFrom, pivot");
        check(refused([](Anchor& a) { a.bone = 5; }) && refused([](Anchor& a) { a.relative = true; }) &&
                  refused([](Anchor& a) { a.entity = 1, a.bone = 5, a.relative = true; }) && !refused([](Anchor& a) { a.entity = 1, a.bone = 5; }),
              "anchor: bone and relative need an entity, and not each other");
    }
    {
        using namespace nuianchor;
        Layout l;
        l.w = 1920, l.h = 1300, l.viewW = 1920, l.viewH = 1080;
        l.sheets.push_back({"r", 0, 1088, 400, 200});
        const nuianchor::Sheet& sh = l.sheets[0];
        Anchor a;
        a.sx = 10, a.sy = 20, a.sw = 100, a.sh = 30;
        a.maxDistance = 20;
        const Projected mid{Projected::Inside, 0.5f, 0.5f};
        Sprite s;
        check(place(a, mid, 5, l, sh, s) && s.sx == 10 && s.sy == 1108 && s.sw == 100 && s.sh == 30, "place: the piece, inside the sheet's strip");
        check(s.x == 910 && s.y == 510 && s.w == 100 && s.h == 30 && s.opacity == 1, "place: its bottom middle on the point");
        check(!place(a, mid, 20.01f, l, sh, s) && place(a, mid, 20, l, sh, s) && !place(a, mid, NAN, l, sh, s), "place: maxDistance");
        check(!place(a, {Projected::Behind, 0.5f, 0.5f}, 5, l, sh, s), "place: behind the camera");
        check(!place(a, {Projected::Inside, NAN, 0.5f}, 5, l, sh, s), "place: a projection that is not a number");
        check(!place(a, {Projected::Outside, 1.01f, 0.5f}, 5, l, sh, s), "place: outside the picture is hidden");
        Anchor edge = a;
        edge.keepOnScreen = true;
        check(place(edge, {Projected::Outside, 3.0f, -2.0f}, 5, l, sh, s) && s.x == 1820 && s.y == 0, "place: 'edge' keeps all of it at the edge");
        check(!place(edge, {Projected::Behind, 0.5f, 0.5f}, 5, l, sh, s), "place: 'edge' is never for a point behind the camera");
        check(place(a, {Projected::Inside, 0.0f, 0.5f}, 5, l, sh, s) && s.x == -50, "place: half outside is drawn, cut by the screen");

        Anchor f = a;
        f.fadeFrom = 10;
        f.opacity = 0.5f;
        check(opacityAt(f, 10) == 0.5f && std::fabs(opacityAt(f, 15) - 0.25f) < 1e-6f && opacityAt(f, 20) == 0, "opacity: fades from fadeFrom to maxDistance");
        check(!place(f, mid, 20, l, sh, s), "place: faded out is not drawn");
        f.fadeFrom = 25;
        check(opacityAt(f, 19) == 0.5f, "opacity: fadeFrom past maxDistance: no fading, no division by zero");
        Anchor z = a;
        z.scaleNear = 1;
        z.scaleFar = 0.5f;
        check(place(z, mid, 10, l, sh, s) && std::fabs(s.w - 75) < 1e-4f && std::fabs(s.x - (960 - 37.5f)) < 1e-3f, "place: scaled half way");

        Anchor past = a;
        past.sx = 350;
        check(place(past, mid, 5, l, sh, s) && s.sx == 350 && s.sw == 50, "place: cut to the sheet, never into the next one");
        past.sx = 400;
        check(!place(past, mid, 5, l, sh, s), "place: a piece outside the sheet is not drawn");
        l.scale = 1.5f;
        check(place(a, mid, 5, l, sh, s) && s.sx == 15 && s.sy == 1088 + 30 && s.sw == 150 && s.sh == 45, "place: CSS pixels times the page's scale");
        l.scale = 1;
        check(place(a, {Projected::Inside, 0.50013f, 0.50021f}, 5, l, sh, s) && s.x == std::round(s.x) && s.y == std::round(s.y), "place: whole pixels at its own size");
    }
    {
        using namespace nuianchor;
        Registry r;
        Anchor a;
        a.sw = 10, a.sh = 10;
        Anchor nan = a;
        nan.at.x = NAN;
        check(r.empty() && !r.set("r", "one", a) && r.count("r") == 1 && !r.set("r", "one", a) && r.count("r") == 1, "registry: an id is kept once");
        check(r.set("r", "one", nan) && r.count("r") == 1 && r.set("r", "", a) && r.set("r", std::string(65, 'x'), a) && !r.set("r", std::string(64, 'x'), a),
              "registry: a bad anchor or id is refused, the old one stays");
        while (r.count("r") < kMaxPerResource) r.set("r", std::to_string(r.count("r")), a);
        check(r.set("r", "more", a) != nullptr && !r.set("r", "one", a) && !r.set("q", "more", a), "registry: the limit is per resource; replacing still works");
        check(r.remove("r", "one") && !r.remove("r", "one") && !r.remove("nobody", "one") && !r.set("r", "more", a), "registry: remove makes room");
        r.drop("r");
        check(r.count("r") == 0 && r.count("q") == 1 && !r.empty(), "registry: a stopped resource's go, others' stay");
        check(r.remove("q", "more") && r.empty(), "registry: empty again after the last one");

        Layout l;
        l.w = 1000, l.h = 700, l.viewW = 1000, l.viewH = 500;
        l.sheets.push_back({"r", 0, 508, 100, 100});
        std::vector<Sprite> out;
        int asked = 0, projected = 0;
        auto where = [&](const Anchor& x, Vec3& at) {
            ++asked;
            at = x.at;
            return x.entity != 99;  // 99: an entity that is gone
        };
        auto project = [&](const Vec3&) {
            ++projected;
            return Projected{Projected::Inside, 0.5f, 0.5f};
        };
        r.set("nosheet", "a", a);
        r.sprites(l, {}, where, project, out);
        check(out.empty() && asked == 0, "sprites: a resource with no sheet in the picture costs nothing");
        a.at = {30, 0, 0};
        r.set("r", "far", a);
        a.at = {3, 0, 0};
        r.set("r", "near", a);
        a.at = {500, 0, 0};
        r.set("r", "toofar", a);
        a.entity = 99;
        a.at = {};
        r.set("r", "gone", a);
        r.sprites(l, {}, where, project, out);
        check(out.size() == 2 && out[0].distance == 30 && out[1].distance == 3, "sprites: the furthest first");
        check(projected == 2, "sprites: no projection for one too far away or gone");

        std::vector<Sprite> many(kMaxSprites + 10);
        for (size_t i = 0; i < many.size(); ++i) many[i].distance = static_cast<float>(i);
        order(many);
        check(many.size() == kMaxSprites && many.back().distance == 0 && many.front().distance == static_cast<float>(kMaxSprites - 1), "order: past the limit the nearest stay");
    }
    {
        using namespace nuiframe;
        const Uv whole = viewUv(1080, 1080), part = viewUv(1080, 1350), none = viewUv(0, 1080);
        check(whole.v1 == 1 && none.v1 == 1 && std::fabs(part.v1 - 0.8f) < 1e-6f && part.u1 == 1, "uv: the page shows the view's rows only");
        nuianchor::Sprite s;
        s.sx = 100, s.sy = 1100, s.sw = 50, s.sh = 25;
        Uv u;
        check(spriteUv(s, 1000, 1250, u) && std::fabs(u.u0 - 0.1f) < 1e-6f && std::fabs(u.v0 - 0.88f) < 1e-6f && std::fabs(u.u1 - 0.15f) < 1e-6f && std::fabs(u.v1 - 0.9f) < 1e-6f,
              "uv: a sprite's piece");
        check(!spriteUv(s, 1000, 1120, u) && !spriteUv(s, 120, 1250, u) && !spriteUv(nuianchor::Sprite{}, 10, 10, u), "uv: one outside the picture is not drawn");
        check(inView(Rect{0, 1000, 50, 1200}, 1080).bottom == 1080 && inView(Rect{0, 1090, 50, 1200}, 1080).empty() && inView(Rect{1, 2, 3, 4}, 1080).right == 3,
              "the overlay window copies the view's rows only");
    }
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
