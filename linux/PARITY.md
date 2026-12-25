# Parity inventory: the Windows client against the Linux client (VI:MP 0.3.5)

Goal: a Linux player does everything a Windows player does, to the server and to other players, 1 to 1.
Built from `client/` and the docs at tag v0.3.5, and from a few measurements made on 2026-12-19. Nothing here was
checked against a running Windows client, so every "Windows behaviour" below is what the code says it does.

## What was measured

- `client/` is 59,660 lines in 197 files. `vimp.cpp` alone is 9,975 lines, `scripts.cpp` 3,082.
- Of 114 headers, 60 compile on Linux with plain g++ and no game code (interp, follow, gait, blend, crouch, combat,
  anim, arm, outfit, npcowner, integrity, personal, serverlist and others). Most of the other 54 only fail on
  missing includes or on the game and Windows.
- Of 57 unit tests in `client/`, 45 build and pass on Linux today (run from the repo root, some read
  `testdata/rec-larp1.csv`). 12 do not build: wire_test, roster, voice, scripts, script_guard, trace, shot, pads,
  mouseblock, syscursor, nui_surface, crashwatch (they need `windows.h`, `winsock2.h` and the like).
- `vimp.cpp` compiled against our shim headers stops at 7 missing Windows headers (winsock2, ws2tcpip, objidl,
  gdiplus, io, intrin, psapi). With those stubbed, 2,046 errors remain, from about 200 Win32 names.
  The big groups:
  - SEH `__try/__except`: 33 blocks (our shim has `PV_TRY` for these).
  - Sockets: 9 direct calls (`sendto`, `recvfrom`, `WSAStartup`...). The helper owns the socket on Linux, so these
    must move out of the game side.
  - Input: `GetAsyncKeyState`, `GetKeyState`, raw input, `SendInput`.
  - Files, processes, clipboard, modules, PE parsing, `CreateProcess`, pipes (integrity, logging, script hosts).
  - GDI+ (`ui_kit.h`, `ui_preview.cpp`): the overlay UI.
- Direct reuse is possible for the logic headers. The game-facing code in `vimp.cpp` needs the Win32 names
  shimmed or replaced, the sockets moved to the helper, and the overlay UI redone on PengVIn's draw API.
  The first slice (below) shows `vimp.cpp` itself within about 30 syntax errors of compiling through the shim.

## First slice: vimp.cpp through the shim (syntax check only, nothing linked or run)

Command: `g++ -std=c++17 -fsyntax-only -DPENGVIN_NATIVE=1 -include <a header of empty stand-ins>` with our shim's
include folders, the 7 missing Windows headers stubbed empty, run on `client/vimp.cpp`. The stand-in header
(74 lines, kept out of the repository) maps SEH to C++ `try`, Winsock to BSD sockets, and gives the file, time, environment and
input names a thin body.

| Step | Errors in all files | In `vimp.cpp` itself |
|---|---|---|
| 7 headers stubbed, nothing else | 2,046 | most |
| + sockets, SEH, files, input | 510 | about 70 |
| + environment, time, ini | 478 | 54 |
| + files, random, SendInput, WSAIoctl | 449 | 29 |

What this says:

- **`vimp.cpp` itself is close.** 29 errors remain in its 9,975 lines. Three are type slips in my stand-ins. About 20
  are one function, `streamlive::runFetch`, that starts `vimp.exe` through `CreateProcess` and pipes to download
  streamed files (Linux needs the helper or another route for that). Three are `integrity::ask` and
  `integrity::stop`, which live in the `#ifdef _WIN32` half of `integrity.h`: the Windows file scan. That is exactly
  the piece the Linux report replaces.
- **The other 420 errors sit in nine headers that are Windows UI and OS plumbing, not game logic:** `ui_kit.h` 158
  (GDI+ drawing for the overlay UI), `lobby.h` 53, `syscursor.h` 46 (system mouse cursor), `phone.h` 38 (uses
  `_ReturnAddress`, hooking), `crashwatch.h` 38 (SEH crash filter), `mouseblock.h` 29, `ui.h` 26, `pads.h` 16,
  `settings.h` 10. These are replaced on Linux, not shimmed: the overlay on PengVIn's draw API, input and cursor
  through the host, crash logging through our own.
- **So the "port the real code" route looks workable** for the game-facing code in `vimp.cpp`: the game natives
  already resolve through the shim (zero native-name errors). The cost is in the UI and OS layer, and in moving the
  socket code to the helper (the 9 socket calls compile here only because they are mapped to BSD sockets, which the
  game side cannot use under PengVIn).
- **Not proven:** this is a syntax check. Nothing was linked or run, behaviour is untested, and the stand-ins hide
  real work (the file and cursor calls must do something sensible, not return 0).

## Step 1 done: the sockets are behind a seam, and a relay in the helper carries them

- **Seam:** `client/net_seam.h` declares `netOpen`, `netIsOpen`, `netSend`, `netRecv`, `netClose` and `netHttpGet`.
  `vimp.cpp` and `ui.h` no longer name a socket outside the `#ifndef VIMP_RELAY_TRANSPORT` block, where the Winsock
  code now lives, moved as it was. The UDP calls were 9 in `vimp.cpp` (open, 3 sends, the BYE sends, receive, close);
  the TCP query in `ui.h` was a tenth place the first grep missed.
- **Relay:** `vimp-linux-helper --relay <ini>` holds one UDP socket and carries each datagram as a frame
  (2 bytes of length, then the datagram) over its stdin and stdout. It parses nothing, so the protocol stays in
  `vimp.cpp`. `core/relay_endpoint.hpp` is the game's end; `vimp-mod/port/relay_net.cpp` defines the seam over it,
  starting the helper through PengVIn's programs API. It is built into the mod but not yet called by the mod's script.
- **Tests (9 of 9 pass against a 0.3.5 server):** `relay_unit` (framing, partial reads, broken streams, a full pipe
  drops instead of blocking) and `relay_integration` (a stand-in for the game's network code does HELLO, WELCOME,
  PING, PONG, BYE through the relay against the real server, the PONG echoes our number, the server logs the join and
  leave, the helper exits 0 when the game's end closes).
- **Syntax probe:** the relay build (`-DVIMP_RELAY_TRANSPORT`) of `vimp.cpp` with no socket names defined at all has
  zero socket errors; its errors are unchanged (28 in `vimp.cpp`). The Windows path with BSD stand-ins gives the
  same 449 / 29 as before the change, so the moved code parses as it did. It was not compiled with MSVC.
- **Not carried yet:** `netHttpGet` (the `GET /info.json` for the server version and chat commands) returns false in
  the relay build, so that query is skipped there. A TCP request needs its own channel or a short-lived helper.
- **Still to look at:** `nui.cpp` opens a loopback listening socket for the resource-page renderer (the launcher
  window on Windows). Loopback inside the game's own namespace is possible, but the renderer would have to be in it.
  `runFetch` in `vimp.cpp` starts `vimp.exe` to download streamed files. Neither is in this step.

## Step 2 done: vimp.cpp's own Win32 calls have real Linux bodies

- **Result:** with the relay build (`-DVIMP_RELAY_TRANSPORT -DVIMP_COMMIT=...`) and only our real compat headers (no
  probe header), `client/vimp.cpp` itself has **0 syntax errors**. The 346 that remain are all in 11 Windows UI and OS
  headers (`ui_kit.h` 145, `syscursor.h` 36, `crashwatch.h` 32, `phone.h` 29, `lobby.h` 27, `ui.h` 26, `mouseblock.h`
  22, `pads.h` 16, `settings.h` 9, `gamewindow.h` 3, `freeroam.h` 1). That is the next step, and it is the overlay
  and input layer, not game logic.
- **Where:** `vimp-mod/compat/include/winapi_more.h` (included by the compat `windows.h`) and
  `vimp-mod/compat/win32_more.cpp` (libc only). `tests/win32_compat_unit.cpp` builds it alone: 34 checks pass.
- **Real bodies:** environment variables, `GetLocalTime`, `[section] key=value` ini reading, folders and file
  attributes and times, move and delete, `GetComputerNameA`, random bytes (`getrandom`), thread id, pipes with
  `ReadFile` and `CloseHandle`, an exclusive lock, and `TerminateProcess` on the current process (the server's
  `ExecuteCommand('quit')`) as `_exit`.
- **Structured exceptions:** `__try`/`__except` map onto PengVIn's fault guard (`PV_TRY`/`PV_EXCEPT`), so the 33
  blocks in `vimp.cpp` keep their meaning: the handler runs when the body faults. libstdc++ uses `__try` too, so the
  header reads every standard header before it defines the macro.
- **Not here, said so:** `CreateProcessA` fails (a mod cannot start a program; only the host's programs API can),
  `SendInput` injects nothing (only the test mode uses it), and the integrity scan is off: on Linux `integrity::take`
  returns nothing, so no report is sent and a server that asks hears nothing (what it logs today). The Linux report is
  still to be designed with the team.
- **Keys:** see G5: `GetAsyncKeyState` and `GetKeyState` now read the host's key state (step 4).
- **Paths:** `loadSettings` splits on both `/` and `\`, so `g_dir` works from the mod's own path. `vimp.ini` is read from
  that folder.
- **The stand-in header used for that measurement** is now only a measuring tool for the headers; `vimp.cpp` no longer needs it.

## Step 3 done: five small headers compile (settings, lobby, pads, gamewindow, freeroam)

`vimp.cpp` still has 0 syntax errors; the headers' errors fell from 346 to 290. Six UI and OS headers are left
(`ui_kit.h` 145, `syscursor.h` 36, `crashwatch.h` 32, `phone.h` 29, `ui.h` 26, `mouseblock.h` 22). New tests:
`pads_logic_unit` (14 checks) and 8 more in `win32_compat_unit` (42). All 11 tests pass.

## Step 4: the overlay, slices 1 to 3 (rasteriser, text, ui_kit.h)

`client/ui_kit.h` draws its text and slanted shapes with GDI+ into PNG textures that ViceHook loads; only about 250 of
its lines are GDI+, the views on top are plain `drawRect` and `drawImage`. The Linux side replaces the GDI+ part only,
so the views and the Windows code stay as they are.

- **Slice 1** (`core/raster.*`): anti-aliased polygon fill, coverage-mask operations (dilate, shift) for the text
  shadow, source-over compositing, and a PNG encoder (stored deflate). No dependencies.
- **Slice 2** (`core/text.*`, `third_party/stb/stb_truetype.h` v1.28 unmodified): UTF-8, widths with letter-spacing as
  ui_kit's `layout`, glyph outlines into a mask. Chosen over FreeType for the same output on every machine (FreeType
  does load in the game: checked in a run, 2.15.0). stb_truetype must only read fonts that ship in the mod.
- **Calibration:** the baseline sits at 0.96 of the size (`text::kBaseline`), taken from ui_kit.h's own comment on where
  the capitals sit on Windows; the font's metrics say 1.00. No kerning (stb reads only the `kern` table, Barlow uses
  GPOS), so spacing can differ slightly from GDI+. Not compared with a Windows rendering.
- **Slice 3** (`core/ui_render.*`, `port/ui_fonts.*`, `client/ui_kit.h`): the pictures ui_kit draws with GDI+ (text with
  its shadow, the parallelogram and plate end, the wordmark), the four Barlow Condensed files embedded in the mod with
  `.incbin`, and Linux twins in `ui_kit.h` for the includes, the state, `wide`/`narrow`/`upper`, `init`, `publish`,
  `layout`, and the middle of `textTex`, `shapeTex` and `logo`. Every addition is inside `#ifdef _WIN32 ... #else ...
  #endif`: removing the Linux halves gives back the original file byte for byte (checked), so the Windows build is
  unchanged. Textures are written as PNG into `<data folder>/vimp-ui/<pid>-<tick>/` and loaded with the existing
  `createTexture`; folders of games that are no longer running are removed at start, as on Windows. `ui_kit_linux_unit`
  includes the real header and checks it with the ViceHook calls faked: 22 checks.
- **Seen in the game (12-19, a probe mod drawing the interface for two minutes; the user captured the window):** both
  wordmarks with the flamingo and aqua colon, all four fonts with shadow and tracking, `Ana María · Dómasosoy €` with
  accents and the euro sign, the plate with its slanted end, the stripe, dots, slanted bar, right-aligned and centred
  text. First frame 21 ms for 18 textures. Not compared with a Windows capture. Two differences found: G13 and G14, both since fixed.
- **Chat text width** is G12.
- **Not covered by slices 1 to 3:** glyphs the font lacks (Cyrillic, Greek, CJK, Arabic) draw as the font's missing
  glyph; GDI+'s behaviour there is unchecked.

## Step 5: the in-game interface's input (`ui.h`, `console.h`), in progress

`ui.h` now compiles on Linux (it was 26 of the 146 errors in `vimp.cpp`); `mouseblock.h`, `syscursor.h` and `crashwatch.h` too. **`vimp.cpp` now has 0 header errors in the compile probe
(syntax only, not linked, not run).** Each change is a Windows block and a Linux twin, the Windows
side byte for byte as it was:

- **Typing** (G11): `takeTyped` and `console::typed`, fed by two new shim exports, `pv_want_text` and `pv_drain_typed`
  (the host's `set_want_text` and `drain_typed`; whole characters only, tested).
- **Clipboard** (G15): `core/clipboard.{hpp,cpp}`, 8 checks with fake tools.
- **Dead keys**: `compose` is not needed on Linux; see G11.
- **Mouse** (G16): `mouseblock.h` drives the host's mouse capture; 9 checks with a fake host.
- **Crash and hang log** (G10, crash part done): `crashwatch.h` on Linux logs a SIGSEGV, SIGBUS, SIGILL, SIGFPE or SIGABRT with
  the signal, where (module+offset), what was touched, the thread, our step and the stack, then runs the handler that was
  there. The shim's fault guard calls it through `vhshim_fault_hook` only for faults it does not take, so a recovered
  `PV_TRY` fault is never logged as a crash. The hang watch asks the script thread for its stack with a signal of its own.
  15 checks that crash and hang real child processes. Not seen in the game; the stack is raw `module+offset` (no
  symbols), as on Windows.
- **Keys for the game** (G17): `phone.h`'s key filter uses the host's `block_key` and `inject_key` (shim exports `pv_block_key`, `pv_inject_key`). Glue not tested.
- **Cursor** (G18): `syscursor.h` is four do-nothing functions on Linux until NUI exists (G9).
- Not run in the game: `vimp.cpp` does not link yet, so none of the typing or clipboard code has been used there.

## Gap register

Rule: no behaviour is dropped quietly. Every place the Linux build does less than Windows is listed here with what a
player would lose and what replaces it. A gap that says "fails loudly" shows its reason in the game or the log.

| # | Windows does | Linux today | Player loses | Replacement needed |
|---|---|---|---|---|
| G1 | Sends an integrity report (names + SHA-256 of mod files) when a server asks | **Done and seen 12-20:** reports `mod.toml`, `libvimp_mod.so`, `vimp-linux-helper` and `vimp-linux-nui` (commit 6e149f5). VI:MP's official public server (0.3.5) said "this server checks its players' game files", took the report (3 files, 147 bytes) and let a Linux client play | A server that enforces its lists could still refuse a build it does not know: only the team can add the Linux hashes to the official lists. Not seen: a server that refuses | A Linux report of `mod.toml`, `libvimp_mod.so`, `vimp-linux-helper` with the team's agreement (note, option a) |
| G2 | `runFetch` starts `vimp.exe stream-fetch` to download a server's streamed files and custom maps | **Built 12-20:** `vimp-linux-helper --stream-fetch` (`core/stream_fetch.hpp`) downloads the files into the same cache as `vimp stream-fetch`, and `stream/stream_pengvin.cpp` with `stream_hook.cpp` gives them to the game; both have unit tests | **Not seen with a real server that ships files:** the official public server ships none and `server-data` has no model files. A server with streamed files or custom maps may still not load them | Fetch the files through the helper (HTTP and download in `vimp-linux-helper`, written to the mod's data folder). 12-20: the hook is built; the official public server ships no streamed files or custom maps, so a real server with them is still to be found |

**G2, 12-20 (hook built, game half not seen yet):** `vimp play` downloads the streamed files for the PengVIn family and gives the game `VIMP_STREAM_DIR`. The mod runs `vimp_stream_start` from its entry (before the title's first file) and puts the VISE hook on `RegisterStreamingFile` through PengVIn's `install_detour`; `stream_hook.cpp` is the Windows file built with `VIMP_PENGVIN`. `stream_hook_unit` checks the fingerprint and prologue gates, the detour target, the Win64 pass-through and a refused detour against a fake title image. Not seen: the hook running in the real game, a streamed model or map loading, the RawStreamer check at the first mount, and whether PengVIn calls `RegisterStreamingFile` at all. Seen in the real game 12-20 (4th run): the hook goes in at mod start; the game then calls `RegisterStreamingFile` about 1.15 million times while it starts; RawStreamer verifies (vtable `base + 0x0631CDD0`); a 4 KB placeholder `.ztd` is bound (`rawIdx=12 typeId=5`) and registered as an add-on (`strIdx=241223`), `sync: 0 bound, 1 added, 0 failed`, the server logs `has this server's streamed files`, no crash. Three runs before found two PengVIn facts: its title heap is in `/dmabuf:` mappings, which `process_vm_readv` refuses (EFAULT) while the game and the mod read them directly, so reads go through a pipe `write()` (`pengvin_platform.hpp`); and `ptrace_scope` 1 keeps another process from reading the game's memory. Not seen: a real model or map loading and drawing (the file is junk bytes and nothing asks for it), a mount-time override of an existing game file, the live-change path (`vimp_stream_add`).
| G3 | Lobby: reads the server list from `vimp.exe servers`, and restarts the game on a pick (`vimp play`) | **Done and seen in the game 12-20:** F2 shows the saved and public servers with players and ping (`vimp servers --public --tsv`), and two Enters on a server closes the game and starts it again on that server (`vimp play <addr> --larp <pengvin> --after-pid <pid>`). Both run through PengVIn's programs API with the network (`netRunProgram`, `netStartDetached`; needs `nui_host` in the mod data folder's vimp.ini, which `vimp install` and `vimp play` write). The restart program must start in its own session (`setsid -f`): PengVIn ends the game with a process-group kill, and the first try without it died with the game. Other scripts draw through a system font (Noto Sans CJK, else DejaVu, else Liberation, mapped read-only; seen in the game: a Chinese server name reads correctly); colour emoji are left out (the renderer takes outlines only) | Colour emoji | None needed |
| G4 | `pad=` shows each game one XInput slot (two games on one PC) | **Done 12-20:** `pad=` (or `VIMP_PAD`) none or 1 to 4 goes to the host as `vimp_pad_choice`; the gamepad callback blanks every other slot and the mod reads only the chosen one. Slot N is the host's slot N-1 (not XInput order) | Two games on one PC share every controller | Filter through the host's input API, if it has per-pad routing; else document |
| G5 | `GetAsyncKeyState` and `GetKeyState` read the real keyboard and mouse | **Done and seen in the game (3 runs, 12-19):** letters, F-keys, Caps Lock (toggle on then off), Shift, Ctrl and Alt (either side), the "pressed since last call" bit, and the left, right and middle mouse buttons (from `on_mouse`: bit 0 left, 1 right, 2 middle, measured by clicking in that order). Held reads as up while the window has no focus (checked with Super+Left) | Nothing known. Not tested: the side mouse buttons (bits 3 and 4, not mapped), a mouse with swapped buttons,. Right Alt reads as Alt only (Windows on a UK layout also reports Ctrl for AltGr); that matters only to code asking for Ctrl directly, and typed characters are G11. The mouse wheel arrives as `on_mouse` wheel notches (+1 up, -1 down) and nothing reads it yet | Map the wheel and side buttons when a client feature needs them; check how the host maps punctuation keys on a UK layout (the console key, `VK_OEM_3`) |
| G6 | `SendInput` and `MapVirtualKeyA` drive the autotest modes | Inject nothing | Only the built-in autotest modes (dev tools) | None needed for play; use the scene runner for tests |
| G7 | `TerminateProcess(GetCurrentProcess())` quits on `ExecuteCommand('quit')` | **Seen in the game 12-20:** `quit` in the F8 console closes the game and leaves no helper, nui or game process behind; it ends the process with `_exit(code)` | Nothing; but it skips the host's shutdown | Ask the host to close the title if the mod API has it |
| G8 | `gamewindow::find()` finds the game's window by class and style | The shim's window calls find nothing | Pages and the HUD cannot size to the window | Use the host's frame size once the overlay is built (with `ui_kit.h`) |
| G9 | `nui.cpp` opens a loopback listener and a page window for resource pages | **Stages 1 to 3 done and seen in the game (12-20):** `vimp-linux-nui` (`nui/`) runs the pages in WebKitGTK off screen and the mod draws what it returns; `SendNUIMessage`, callbacks, the window's size, and `SetNuiFocus` input (mouse, wheel, keys, typed text) work. Not done: the player's own pages, links out, DevTools, `SetCursorLocation`, `SetNuiFocusKeepInput` untested | Resource pages (in-game web pages) | Stage 3 |
| G10 | Voice (`voice.h`), `scripts.cpp` Lua host pieces, `crashwatch.h` crash log | **Crash log done 12-19** (see Step 5, tested with real crashing child processes, not seen in the game). **Voice done and seen in the game 12-20** (the bullet below). The Lua, JavaScript and C# hosts run in the game (see the scripts sections) | Voice chat, some script features. A crash of the game is logged; the Windows line about Event Viewer is not written on Linux | Per the inventory sections above. Check once in the game that a real crash inside the title leaves the lines, and that PengVIn's own handling still runs after ours |
| G11 | Chat and console typing: `ui.h` `keyChars` builds a keyboard state and calls `ToUnicodeEx` with the layout (AltGr is Ctrl+Alt there) | **Seen in the game 12-20:** typing in the chat and in the F8 console works (`quit` typed in the console closed the game). Written 12-19: on Linux `keyChars` gives nothing and `ui::takeTyped` (once a frame, from `drawChat`) turns the host's text feed on while the chat or console is open (`pv_want_text`), drains it (`pv_drain_typed`) and inserts the characters into the chat line or `console::typed`. Ctrl+letter is dropped there so a shortcut never types its letter. Dead-key composition (`compose`) does no work on Linux: the feed should give the finished character, but a dead-key layout was not tried. The feed itself, tried in the game on a UK layout (12-19): working for letters (`a`, `A`), **wrong for digits and punctuation**: the `#` key gave `\`, Shift+`'` gave `"` (UK: `@`), Shift+`3` gave `#` (UK: `£`). Cause, read in PengVIn's source: `char_for` in `crates/pengvin-win32/src/window.rs` is a fixed US table for every non-letter key; only letters go through the real layout (`Layout::character`, xkb). The desktop itself is GB (Shift+`'` in a terminal gives `@`). `€` and `é` (AltGr+4, AltGr+E) are not in that table and not tested. Also unknown: whether the character of the key that opens the chat (Enter by default, so none) reaches the line | Typing in chat and the console on any non-US layout gives the wrong characters for digits and punctuation, and AltGr characters probably cannot be typed. Letters are seen working in the real chat; digits, punctuation and AltGr were not tried again on a non-US layout | Fix in PengVIn, not here: build typed text from `Layout::character` for every key, with the layout's AltGr level. **Decision 12-20: wait for PengVIn; no workaround in the mod** (the typed text would have to come from the system layout through libxkbcommon, which PengVIn should do for every mod). Until then US punctuation is what types. Re-run the probe (`a`, `A`, `#`, Shift+`'`, Shift+`3`, AltGr+4, AltGr+E) after a PengVIn change, and again once the client links |
| G12 | Chat text width: `kit::plainMeasure` measures with Segoe UI Semibold through GDI+, the face ViceHook draws chat in, so lines wrap and cut at the right place | **Closed and seen in the game (12-19):** Linux measures with the same chat face it draws (Selawik Semibold, Open Sans SemiBold for what Selawik lacks) through `core/text`, so measure and picture agree: in the game every dark plate ends within a few pixels of its text, and the real chat wrapped English, Russian and Greek lines between words, split a 90-letter word, and wrapped a `/me` line, all inside the chat width. Selawik's widths match Segoe UI Semibold's on the sample sentence (20.770 em against 20.764); other text is not measured against Segoe, which is not on this machine, and there is no kerning in either Selawik or `stb_truetype` | Lines may wrap a pixel or two differently from Windows on some text | Compare with a Windows capture of the same chat when one is available |
| G13 | Chat and other text from players drawn with ViceHook's own face (`kit::plain`, `plainWarm`): Segoe UI Semibold, full Unicode on Windows | **Fixed and seen in the game for Latin, Greek and Cyrillic (12-19; Hebrew and Vietnamese are in the fonts but were not drawn in the game):** `kit::plain` draws a picture made by `uirender::plain` with Selawik Semibold (Microsoft's open Segoe UI stand-in, same widths) and Open Sans SemiBold for the letters Selawik lacks, scaled by 0.97 to the same widths. Same dark edge one pixel down. The game's own chat showed `¿qué tal? café €5 ñandú`, Russian, Greek, `Çà bientôt, naïve façade, Über ß` and the entry bar's `línea` and `€` correct, next to ViceHook's old text, which gave `que`, `cafe ?5`, `nandu`. Pictures are cached by text, size and colour and evicted like the rest (G14). `plainWarm` still draws ViceHook text to warm its face, which costs nothing here | CJK, Arabic, Thai and Hangul are not covered: they draw as blank space, where Windows falls back to another system font. The HUD font's `?` folding still applies to anything `kit::plain` cannot draw as a picture (before `init`, or past the texture budget) | Bundle a CJK font (several MB) or ask PengVIn for a HUD font with more glyphs; decide with the team, since it grows the release |
| G14 | Texture budget: `ui_kit.h` makes one picture per string, size and colour and never frees one (`kMaxTextures` is 6000) | **Fixed and seen in the game (12-19, a stress probe drawing 7 new strings a frame for 75 s: 15,974 pictures made, 135 to 177 alive, none refused, files on disk equal to the live count, the capture at frame 1705 shows every line crisp; the frame rate fell from about 65 to about 22 a second after 15 s; a control with the same panel and fixed strings, 14 pictures in all, fell the same way and settled at about 20 a second, so the drop is the game world and the eviction costs nothing measurable, our own work being 1 ms a frame in the control):** the shim frees textures (`pv_release_texture`: the id is reused only after the next commit, so a frame already queued never draws the wrong picture, and the overlay's copy is released at the next render) and counts commits since a texture was last drawn (`pv_texture_idle`). The Linux half of `ui_kit.h` evicts at the start of a frame: past 176 live pictures it releases the ones idle for 3 frames or more, longest first, down to 128, and deletes their PNGs. At most 232 pictures can be in use at once; past that a new string falls back to ViceHook's own text (G13 applies) and a line is logged | Nothing visible unless 232 different pictures are on screen in the same moment | Watch the log for `ui: a texture was refused` in a real session. If 232 in use is ever too few, raise the shim's 256 after checking the overlay's memory |
| G15 | Clipboard (`ui::clipboardText`, `ui::setClipboard`: chat and console copy, cut and paste, `/copy`-style commands): Windows' own clipboard | `core/clipboard.cpp` runs `wl-paste` / `wl-copy` (Wayland) or `xclip` (X11) through a pipe with fixed commands; tested with fake tools on a private PATH, so the real clipboard is never touched. Not tried in the game: the game's own environment may lack `WAYLAND_DISPLAY` or `DISPLAY` | Without wl-clipboard or xclip installed, copy does nothing (one log line) and paste gives an empty line. Text over 4096 bytes is cut. A call waits for the tool, up to 1 s for a read | **Known gap on PengVIn's side, accepted for now (decision 12-19):** the mod API has no clipboard, so copy and paste lean on wl-clipboard or xclip being installed. Nothing is added to the install notes yet. When PengVIn is asked for things, ask for a clipboard (read and write text) in the mod API, and then delete `core/clipboard` |
| G16 | Keeping the mouse from the game while a page holds the cursor or a resource asks (`mouseblock.h`: Windows repoints `GetRawInputData` and `GetRawInputBuffer` imports and hides button polls) | **Used in the game 12-20 with the NUI test pages (mouse reached the page, links clicked); camera-stays-still and wheel not checked separately.** Written 12-19: on Linux `step` follows the same reasons and calls the shim's `pv_capture_mouse` every frame while the mouse is the page's, once to give it back, with the same kind of log lines. The host then blocks the title's mouse (`block_title(BLOCK_MOUSE)`) whatever the game reads it with, only while the window has the focus. `hideButton` hides nothing: the game's reads are not ours. The raw-input filters and the 'what was held back' counts are Windows only | Nothing in the game has been seen to stop turning the camera: the capture is the old runtime's and its effect on this title is untested. Who holds a page's cursor (`nui::cursorTaken`) is G9, so only `SetGameMouseBlocked` can start it today. No counts of what was held back in the log. The side buttons and the wheel while captured are untested (G5) | Test in the game once something can call it: capture on, move the mouse, check the camera stays still and the wheel goes to `pv_take_wheel`; capture off, check it comes back |
| G17 | Keys the game must not see (`phone_key`, the console key, Esc for a moment) and the phone button pressed for the game (`keyfilter` in `phone.h`: Windows repoints every `GetAsyncKeyState` import of the game and the layer, and answers up or down) | **Seen in the game 12-20 (see the G4, G7, G17 note below): with `VIMP_DISABLE_PHONE=0` the Up arrow and `PressVimpPhoneButton` open the phone; with the default `disable_phone=1` T and the Up arrow do nothing, as intended. Host behaviour also seen with two probes on 12-19. The glue in `phone.h` has no test of its own (it sits inside `vimp.cpp`):** on Linux `keyfilter::step` calls the shim's `pv_block_key` every frame for each hidden key and counts it in `g_kept` when it was down; `press` calls `pv_inject_key` down and `step` sends it up after `kPressMs`. **Seen:** `inject_key` takes the key and the ped walked 3.6 m in 3 s from one call (no repeats needed); an injected key does not come back to our key handler nor show in our `GetAsyncKeyState`, so it cannot feed itself. `block_key` every frame on a key the player really holds: the ped moved 5.5 m without it, 0.00 m with it (twice without, once with, in the order A, B, C), while our own `GetAsyncKeyState` still read the key down in 164 of 175 frames, so our chat still gets what the game does not, as on Windows. `block_key` does not stop an injected key (3.6 m with the block on) | Our key handler got the key-down edge but no repeat events while `W` was held (`repeat 0` in all three phases): the host sends edges only, where Windows repeats. Nothing in the glue needs repeats, but anything that does (a held arrow in a list) would not auto-repeat. In phase A the down edge was not counted because the key was already down when the phase began, not a missing event. `g_kept` counts reads of the compat `GetAsyncKeyState`, not the game's | Test `phone.h` itself once `vimp.cpp` links: hold `T` with the chat closed and see the phone stay put; send `PressVimpPhoneButton` and see it come out. Check whether key repeat matters anywhere in the client |
| G18 | Windows' own cursor for a NUI page while the game hides and pins it (`syscursor.h`: lifts the clip, gives the user's arrow, keeps what the game asked of the cursor and does it when the page lets go) | **Still do-nothing (12-19), but NUI pages are ported now (G9) and the mouse works on them 12-20.** Not looked at: whether the host shows a cursor for a page. The user saw a cursor appear when pushing to talk (N), probably the game's own, not checked. Written 12-19: `init`, `step`, `held` and `restore` exist on Linux and do nothing, because no page can hold the cursor until NUI is ported (G9). The game's window keeps the cursor the host gives it | When NUI pages arrive, they will have no cursor of their own on Linux, or the game's pinned one. Nothing is wrong today because nothing calls it with a page | With G9: find out how the host shows and frees the cursor for the title (the camera is steered by the title's own raw input, as on Windows, so a pinned cursor is likely), then give a page the real cursor the way Windows does, or draw one |

## Constraints that shape everything

1. Network: the game has none (PengVIn), so every packet goes through `vimp-linux-helper`. Anything in `vimp.cpp`
   that talks to the server must talk to the helper instead.
2. One report: the Linux integrity report must list `mod.toml`, `libvimp_mod.so` and `vimp-linux-helper`.
3. The version we send is `cli/Cargo.toml`'s; a 0.3.5 server turns away anything older.
4. Same wire, nothing announced we do not really implement (`HELLO_<feature>` rule).
5. Engine addresses are for game 1.0.2.1 only, checked before use (`docs/ENGINE-ADDRESSES.md`); two are used already.

## Status by area

Updated 2026-12-21. SEEN: a person watched it work in the game, or the log shows it. COMPILED: the shared client code is
in the mod and runs at join, but no run looked at its behaviour. NONE: nothing exists. The "seen" runs used a local
server and `vimp-bot` bots, the official 0.3.5 server for the handshake and the integrity report, and one session with
real players. Nobody on another client has described what they saw of the Linux player.

| Area | Windows files | Linux today | Left |
|---|---|---|---|
| Handshake, REL/ACK, snapshots, clock sync | `wire.h`, proto client | SEEN: the client's own code joins a local server and the official 0.3.5 server | |
| Our pose out, other players as peds | `vimp.cpp`, `interp.h`, `follow.h` | SEEN with two bots (drawn about 115 ms behind) and with real players on a server (user report, 12-21: others were visible) | How a Windows client sees a Linux player is unknown: nobody has said |
| Name tags, player list, blips | `ui.h`, `blips.h` | SEEN: tags with `playernames` running, the F3 list, pause-map blips, tabs, groups and tooltips | Tab tints were installed but not looked at |
| Chat, F8 console, key mappings | `console.h`, HELLO_CHAT, HELLO_KEYS | SEEN: chat, F8, Ctrl+F filter, page console lines. Typed characters come from the host's text feed (G11) | |
| Server list (F2), lobby | `serverui.h`, `lobby.h` | SEEN: list with ping, restart on a pick (G3) | The launcher window for Settings |
| Vehicles | `vehsync.h`, `passenger.h`, `gearsync.h` | SEEN: a script-made car driven, a bot's car followed. Controls match the dump | Seats, lights, damage and gears not checked |
| People (NPCs) and traffic | `npcsync.h`, `trafficsync.h` | COMPILED | Run a session where the server shares both |
| Combat, weapons, aiming | `combatsync.h`, `weaponsync.h`, `aimsync.h` | SEEN in the log: damage from a bot's hit (12-19) | Weapons, aiming, throwing and reloads not checked |
| Animations, outfits, body shape | `animsync.h`, `outfitsync.h`, `bodyshape.h` | SEEN: local bone preview (12-21). The rest COMPILED | Outfits, activities and body shape not checked |
| Health, death, crime and wanted | `crimesync.h`, HELLO_COMBAT | SEEN: death, chat line, server log, respawn. Wanted COMPILED | Wanted level not checked |
| World: time, weather, map reveal, freeroam | `worldsync.h`, `freeroam.h`, `mapreveal.h` | Time and the freeroam script run at every join. Weather, reveal and clear world COMPILED | The join freeze happens at the freeroam script's end (known issue) |
| Objects, drops, global blips | `objsync.h`, `drops.h`, `globalblips.h` | SEEN: map-file props, a script-made object. Drops and global blips COMPILED | |
| HELLO_NET, latent events, logs upload, cache | `wire.h`, `latent.h`, `logup.h` | COMPILED | Not exercised |
| Scripts: Lua, JS, C# | `scripts.cpp`, `js.cpp`, `cs.cpp` | SEEN: Lua and JS run. C# is OFF on Linux since 12-24: upstream only runs a server's C# in a locked process, and Linux has none yet. The in-game host that ran before is in git history (`client/cs.cpp` at `0dc59712`) | A Linux box for C#. The V8 pack needs a published address |
| Resource pages (NUI) | `nui*.cpp`, `nui_surface.cpp` | SEEN: stages 1 to 3, links out, page console lines | DevTools, the player's own pages, `SetNuiFocusKeepInput`, cursor calls (G9, G18) |
| Custom maps, streamed files | `vimp_stream.cpp`, `mapper.h` | Map files SEEN. The stream hook is built and unit-tested | Never run against a server that ships streamed files (G2) |
| Voice chat | `voice.cpp`, `voice.h` | SEEN (G10) | |
| Integrity report | `integrity.h`, HELLO_INTEGRITY | SEEN: the official public server took the report (G1) | The release digests come from the team's CI |
| Crash and hang log | `crashlog.h`, `crashwatch.h` | SEEN: faults and hangs write module, offset, step and stack | |
| Screenshots for resources | `frame_capture.cpp` | NONE: the stub answers "not available" | PengVIn's mod API has no frame call |
| Launcher: install, update, join | `cli/` | `vimp install`, `status`, `remove`, `play`, `servers` run on Linux. Config lives in `~/.config/ViMP/config.ini`, the updater takes the `-linux-x64.tar.gz` asset, and `release.yml` packages the client archive | The window opens and shows Servers (the public list, and the Local tab found a server running on this PC), Settings, Host Server, Resources and News (seen 12-21); it finds PengVIn and the game. Settings saved a voice-mode change both ways into the game's `vimp.ini`. Direct Connect to a local server started the game through `vimp play` and the server saw the player join, and the button moved from starting to in game once the PengVIn process ran (12-21). Not tried: Connect on a listed server, Install on Resources. Host Server's Save & Start and `vimp host` and `vimp bots` look for `vimp-server`, `vimp-bot` beside the launcher (the `.exe` names are Windows only since 12-21) and the Linux client archive ships neither, so a player has to put the server there first. Its "scan for layers" step finds nothing on Linux. The CI job has not run yet |

## What is left, in order

1. Ask a player on Windows how they see a Linux player. The Linux player has seen real players, but no Windows player has
   said what they saw of the Linux one: position, movement, model, name tag, chat, voice.
2. Look at the COMPILED rows in one two-player session: weapons, NPCs and traffic, outfits, wanted level, drops,
   weather, map reveal, latent events.
3. The join freeze, about 1 join in 4 (README, "Known issue, joining"). It needs a report to PengVIn.
4. Screenshots, once PengVIn gives mods a frame.
5. Launcher window: Direct Connect and Connect on a listed server (Ultimate Roleplay, GB, 12-21: joined, voice, other players drawn, 36 to 42 ms) seen working; Resources Install not tried; Host Server's Save & Start needs a `vimp-server` beside `vimp` on Linux (the client archive has no server; the code names it without `.exe` since 12-21, not yet tried with the window). Then a first run of the `linux-client` CI job.
6. Windows game layers under Wine or Proton. Earlier decision: not for now, ask the team and Wine players first.
7. Outfits: after `SetPlayerModel` and `SetPlayerOutfit` our ped can lose body parts (live server, and 3 runs in 4 on a
   local server with a two-call resource, 12-21). Upstream issue 511 holds the log findings: the first apply swaps 5 of
   the ped's own items, and the item body lookup returns 0 for every item tried. Compare with Windows.

## Not yet known

- Whether a Windows client sees a Linux player as it sees a Windows player. The Linux side has seen others, and the other direction has no report.
- Whether a server that ships streamed files or custom maps loads them on Linux.
- Whether other desktops, compositors and GPUs behave like the one these runs used (Wayland, one GPU).
- What causes the rare C# crash and the join freeze. The freeze is traced to the game's thread registry scan. The C# crash is not.

## Step 6: the real client as the mod (12-19, built, linked, and run once against a local server)

`client/vimp.cpp`, `trace.cpp` and `native_prompts.cpp` now build into the mod in place of the old spike script
(`port/start.cpp` keeps the metadata and the start, calls `relayNetConfigure`, and runs the client's own `DllMain`). The
library links, exports one symbol, and is 3.4 MB. **It has not been started in the game.** Found by linking: `ui.h`'s
forward declaration named `ui::console::typed` instead of `console::typed` (typing into the console would have been
dropped), fixed.

`port/unavailable.cpp` answers "nothing there" for what does not exist on Linux yet, and says so once in the log:

- **Resource scripts** (`scripts.cpp`, G10): no server resource runs. The Lua sources are in `third_party/cfxlua`; what
  `js.cpp` and `cs.cpp` need was not checked yet.
- **Voice** (`voice.cpp`, G10): nobody hears or is heard. Checked 12-19: Opus 1.6.1 is installed here, so it is not the
  blocker. PengVIn's mod API (`pengvin_audio_api_t`) has playback (streams, positional voices), so hearing others looks
  possible. No microphone capture was found in `pengvin_mod.h` (searched capture, record, microphone); whether the helper
  process can capture the mic itself is not yet checked.
- **Browser pages** (`nui*.cpp`, G9): no page opens. Checked 12-19, so this is not "impossible":
  - The browser is not in the game. `vimp nui` (`cli/src/nui.rs`, 2,630 lines, plus `nui_surface.rs`, 1,159) is a separate
    helper that shows the pages and talks to the client over a local TCP socket. The client side (`nui.cpp`) only
    starts it and sends frames, so the Linux work is a Linux helper, not a browser inside the game.
  - That helper uses `wry` and `tao`, which have Linux backends (WebKitGTK). WebKitGTK 2.54.5 (`webkit2gtk-4.1`,
    `webkitgtk-6.0`) is installed here. Its code around them is Windows only: WebView2 calls, the DevTools protocol for
    input, shared-memory sections and a picture capture.
  - PengVIn's overlay API has an RGBA canvas (`canvas_create`, `canvas_update`, `canvas_update_rect`, `canvas_draw`),
    which fits showing a page's picture in the game.
  - **Capture, tested 12-19** (a throwaway C test against `webkit2gtk-4.1`, kept out of the repository): a page renders in a
    GTK offscreen window that is never shown, and `webkit_web_view_get_snapshot` returns its picture. Seen: a 1280x720
    page with a transparent background came back as premultiplied BGRA (cairo ARGB32) with alpha 0 outside the page's
    boxes and alpha 128 inside a half-transparent one; 38,500 non-transparent pixels, exactly the two boxes drawn. Paced
    at 60 Hz it gave 57.8 snapshots a second at 0.7 to 1.1 ms per call, and a page animation moved 7 px per snapshot as
    its 16 ms timer should, with an occasional repeated frame. It needed `WEBKIT_DISABLE_DMABUF_RENDERER=1` here (see the GL note under
    "Helper permissions"); that run also set `WEBKIT_DISABLE_COMPOSITING_MODE=1`, which was later found not to matter.
  - **Input, tested 12-19** (a throwaway C test, kept out of the repository): GTK3 events built by hand and sent to the offscreen view with
    `gtk_widget_event` reached the page: a mouse move fired `mouseover`, a left press and release fired `onclick` with
    `event.isTrusted` true, key presses with a keyval typed `hi!` into a text field (the page saw `text:hi!`), Enter
    reached the page's key handler, and a smooth-scroll event scrolled the page (16 to 240 px). The view had to be given
    focus first (a focus-in event to the offscreen window, then `gtk_widget_grab_focus`). Text can come from our own
    typed-text feed (G11) as unicode, so the UK layout is not a problem on this side. Not tested: right and middle
    buttons, modifier keys held, key repeat, IME, drag, touch.
  - **Canvas upload, tested in the game 12-19** (a scratch copy of the mod, no client, kept out of the repository):
    - **Alpha: the canvas wants straight alpha.** A frame uploaded as WebKit gives it (premultiplied, bytes swapped to
      RGBA) drew darker and muddier than the host's own 50% red box; the same frame converted to straight alpha matched
      it (screenshot by the user). The header says "straight RGBA" too. So each frame needs BGRA to RGBA and an
      un-premultiply.
    - **Cost, third run, clean (nobody touched the keyboard or mouse), a control between every upload phase, started
      40 s in (world loaded).** The second run had keys pressed in it and is not used (its controls ran 23 to 31 fps).

      | Phase (6 s each) | Frames per second | Frame interval | Convert (BGRA to straight RGBA) | `canvas_update` |
      |---|---|---|---|---|
      | control, no upload | 51.4 (includes loading) | | | |
      | full 1280x720 every frame | 23.1 | 43.2 ms | 1.9 ms | 0.54 ms |
      | control | 24.2 | 41.3 ms | | |
      | 320x180 rectangle every frame | 24.1 | 41.5 ms | 0.41 ms | 0.06 ms |
      | control | 23.2 | 43.1 ms | | |
      | full 1920x1080 every frame (overlay size) | 21.2 | 47.3 ms | 3.6 ms | 1.8 ms |
      | control | 23.0 | 43.5 ms | | |

      The three controls agree to within a frame rate of 1.2 fps, so the comparison holds. A 1280x720 or 320x180 upload
      every frame cannot be told from the controls. A 1920x1080 upload every frame costs about 4.7 ms of frame time
      (47.3 ms against about 42.6 ms), close to its own 5.4 ms of convert and upload, so the cost is the CPU time in the
      callback and nothing hidden (no GPU stall seen). The game is CPU bound at about 23 fps in this scene, so every
      millisecond in the callback counts. The conversion is plain scalar Rust with an integer divide per pixel, so it is
      a ceiling: it can be moved into the helper process (off the render thread), leaving only the copy into
      `canvas_update`, or done with SIMD or a lookup table. `canvas_draw` stays 4 to 8 us.
  - **Helper permissions, read from PengVIn's source 12-19 (not yet run):** `crates/pengvin-loader/src/mods/programs.rs`
    and `crates/pengvin-linux/src/programs.rs`. A mod starts a program through `pengvin_programs_api_t.run`; a helper
    process (this program run again, started before the card opens) spawns it with a plain `Command`:
    - **Environment inherited.** The title's run removes only graphics-driver variables (`RADV_`, `ACO_`, `MESA_`,
      `AMD_`, `__GL_`, `VK_*`, MangoHud), so `WAYLAND_DISPLAY`, `DISPLAY` and `XDG_RUNTIME_DIR` reach a program.
    - **No filesystem sandbox, no seccomp, no landlock** in that code. The program is found on `PATH` and runs as the
      player.
    - **Network cut by default.** `isolate_loopback_only` puts the program in a new user and network namespace, uid and
      gid mapped to the player's own, loopback only. `PENGVIN_PROGRAM_NETWORK` needs `network = true` in `mod.toml`,
      which this mod already has for the relay. A page that loads a font or image from the internet needs it too.
    - **Descriptors:** only the ones given (its stdin, stdout, stderr and up to 8 extra outputs on fds 3 on).
    - **Run in the game 12-19** (a scratch mod, kept out of the repository, with `network = false`, so the
      helper was started offline): the program ran as uid 1000 with `uid_map: 1000 1000 1`, saw `DISPLAY=:0`,
      `WAYLAND_DISPLAY=wayland-1`, `XDG_RUNTIME_DIR=/run/user/1000`, the Wayland socket and `/tmp/.X11-unix`, and had
      one network interface, `lo`. Through that helper, the WebKitGTK capture test gave the same picture as in a shell
      (38,500 non-transparent pixels, snapshots 0.8 to 1.4 ms) and the input test passed (hover, click with
      `isTrusted` true, typing `hi!`, Enter, wheel). **So a browser helper is allowed and works under PengVIn's
      programs helper, with the network cut.**
    - **The GL failure, looked into 12-19 (this corrects "the machine" written earlier): one switch fixes it, and it is
      not the helper.** Each setting alone, same test: default fails ("not able to create a GL context"; the same
      through the helper); `WEBKIT_DISABLE_DMABUF_RENDERER=1` alone works (Wayland backend, snapshots 0.8 to 0.9 ms);
      `WEBKIT_DISABLE_COMPOSITING_MODE=1` alone still fails; `GDK_BACKEND=x11` alone works with nothing disabled; the
      Wayland backend plus the DMABUF switch works. So GL itself works here (mesa 26.3.2, gtk3 3.24.52, webkit2gtk-4.1
      2.54.5); what fails is the Wayland GTK3 backend with WebKit's DMABUF renderer and an offscreen window. The browser
      helper sets `WEBKIT_DISABLE_DMABUF_RENDERER=1` (the compositing-mode variable used in the earlier runs is not
      needed). Not checked: other compositors, other GPUs or drivers, whether pages are then drawn on the GPU or the
      CPU, and a normal (shown) window on Wayland, which would say whether the offscreen window is the cause.
    - **CPU or GPU rendering, measured 12-19** (a throwaway C test, kept out of the repository, with a deliberately heavy page: 60 animated, blurred
      and shadowed boxes plus a 300-circle canvas redrawn every frame; AMD RX 7800 XT, `amdgpu`, GPU time read from
      `drm-engine-gfx` in each process's fdinfo; 8 s sample after a 3 s warm-up; paced snapshots at 60 Hz):

      | Mode | Size | Tree CPU | GPU busy | Page fps | Snapshots per s | Call latency |
      |---|---|---|---|---|---|---|
      | Wayland backend + `WEBKIT_DISABLE_DMABUF_RENDERER=1` | 1280x720 | 102% of a core | 0.0% | 10 | 10.1 | 84 ms |
      | the same + `WEBKIT_DISABLE_COMPOSITING_MODE=1` + `LIBGL_ALWAYS_SOFTWARE=1` | 1280x720 | 102% | 0.0% | 10 | 10.1 | 84 ms |
      | `GDK_BACKEND=x11` | 1280x720 | 91% | 9.3% | 25 | 14.1 | 55 ms |
      | Wayland backend + DMABUF switch | 1920x1080 | 102% | 0.0% | 5 | 4.9 | 189 ms |
      | the same, forced software | 1920x1080 | 102% | 0.0% | 5 | 5.1 | 184 ms |
      | `GDK_BACKEND=x11` | 1920x1080 | 96% | 11.3% | 25 | 13.0 | 61 ms |

      **The DMABUF switch on the Wayland backend is CPU rendering** (identical to forced software, no GPU time at all).
      The X11 backend (through XWayland) renders on the GPU and was 2.5 to 5 times faster on this page; it also ran inside
      a user and network namespace of the helper's shape (`unshare --user --net --map-current-user`: uid_map
      `1000 1000 1`, only `lo`). The web process is still near one core in every mode (the canvas redraw is script
      work), and the snapshot call itself gets slow on a heavy page (55 to 190 ms against about 1 ms on the light
      page), because a snapshot waits for the page to render. **Not measured:** a typical light HUD page under the X11
      backend; how much GPU time the helper takes from the game (the game was not running); a machine with no
      XWayland (the helper would then have only the CPU path); other GPUs. Reasonable plan until measured otherwise:
      choose `GDK_BACKEND=x11` when `DISPLAY` is set and fall back to Wayland with the DMABUF switch.
    - **A page next to the running game, measured 12-19** (scratch programs, kept out of the repository; the game in the Busy Downtown scene,
      the page program started from the mod through PengVIn's programs helper with the network cut, 1280x720, 10 s per
      phase, a no-helper control between phases, nobody touching the machine; one run). Game frame interval, with the
      helper's own result in the last column:

      | Phase | Game fps | Game frame interval | Page program's own result |
      |---|---|---|---|
      | control | 32.6 | 30.6 ms | |
      | light page, CPU (Wayland, DMABUF off) | 29.7 | 33.6 ms | 52.6 snapshots/s, latency avg 2.6 ms (max 39 ms), page 59 fps |
      | control | 32.3 | 30.9 ms | |
      | light page, GPU (X11 backend) | 29.5 | 33.8 ms | 52.1 snapshots/s, latency avg 2.6 ms (max 11 ms), page 60 fps |
      | control | 31.5 | 31.6 ms | |
      | heavy page, GPU (X11 backend) | 28.9 | 34.5 ms | 6.0 snapshots/s, latency avg 153 ms, page 12 fps |
      | control | 33.1 | 30.1 ms | |
      | heavy page, CPU (Wayland, DMABUF off) | 29.9 | 33.3 ms | 6.3 snapshots/s, latency avg 145 ms, page 6 fps |
      | control | 32.6 | 30.6 ms | |

      - **A running page costs the game about 2.5 to 3.7 ms of frame time (about 8 to 12%, about 3 fps) in every mode,
        light or heavy, CPU or GPU.** The differences between the four helper phases (at most 1.2 ms) are inside the
        controls' own spread (1.5 ms), so this run cannot say that GPU rendering is easier on the game than CPU
        rendering, or the reverse. The helper phases include about 1.3 to 2.2 s of program start-up (the phases ran
        11 to 12 s against 10 s), so the steady-state cost may be lower; start-up and steady state were not separated.
      - **The light page keeps up** next to the game (52 snapshots a second against 59 alone; the call latency rises from
        0.9 to 2.6 ms, in either mode). **The heavy page does not:** 6 snapshots a second (12 page fps on the GPU, 6 on
        the CPU) against 14 (25 page fps) and 10 alone: the game takes about half of what the page had by itself.
      - **So the rendering mode barely matters for a light HUD page here, and the X11 backend matters only for heavy
        pages.** Reasonable default: X11 backend when `DISPLAY` is set, Wayland with the DMABUF switch otherwise.
      - **Tried 12-25, taken out:** with `GDK_BACKEND=x11,wayland` the helper started alone but, started by the game,
        ended on an X Window System error, leaving no resource pages (twice). Cause not found.
      - **Followed up, see the next item:** the controls here ran at 32 fps, the canvas-upload runs earlier the same day
        at 23 fps; the drawing of canvases was the suspect.
    - **What drawing a canvas costs the game, measured 12-19** (a scratch mod, kept out of the repository; the
      same scene, window 946x1032, canvases of 1280x720 uploaded once and then only drawn, 10 s per phase, a control
      after each; one run). Controls: 36.8, 38.3, 35.9, 38.0, 39.1, 37.3 ms (mean 37.6, spread 3.2 ms).

      | Drawn every frame | Game frame interval | Against the controls |
      |---|---|---|
      | one canvas over the whole window, mostly transparent (what a page is) | 49.7 ms (20.0 fps) | **+12.1 ms** |
      | one canvas over the whole window, opaque | 46.6 ms (21.4 fps) | **+9.0 ms** |
      | one native translucent rectangle over the whole window | 39.1 ms | +1.5 ms (noise) |
      | one canvas, 150x60 | 38.9 ms | +1.3 ms (noise) |
      | two canvases, 640x360 each (the earlier runs) | 41.0 ms (24.3 fps) | +3.4 ms |

      **A full-window canvas costs the game 9 to 12 ms a frame (about a third of the frame at this speed), against about
      nothing for a native full-window rectangle and for a small canvas.** The cost grows with the area drawn
      (two quarter-size quads 3.4 ms, the whole window 9 to 12 ms), and it is not about alpha: the opaque canvas costs
      nearly as much. It is far more than a GPU should take to fill a window, so it may come from how the host draws a
      canvas (a streaming texture, possibly in host-visible memory) and not from the fill; not looked into. This
      dwarfs the 2.5 to 3.7 ms of the page program and the 1.5 to 4.8 ms of upload. The game's own rate also moved from
      32 fps (last run) to 26 fps (this one) in the same scene, so only the controls inside one run compare; the earlier
      23 fps in the upload runs fits 26 fps less the two-canvas draw those runs always had.
      **Not tested, and likely to matter:** drawing only the parts of the canvas where the page has content (the host's
      `draw_mesh` takes a canvas id and its own vertices and UVs, so sub-rectangles are possible); a canvas smaller than
      the window drawn stretched (whether the cost follows the output area or the source texels); the whole window as
      one canvas against several small ones; `canvas_draw_add`; a canvas created at the window's own size.
    - **Not checked:** whether WebKit's own bubblewrap sandbox was active in that run (`bwrap` and `xdg-dbus-proxy` are
      installed, but nothing was logged about it); pages that need the network (it was cut); a long-running helper.
  - **Still not checked:** a diff of frames to send only what changed (the snapshot has no damage rectangles); wry's own Linux source (not in the local cargo cache);
    that the helper runs under PengVIn's programs API (permissions, display access) at all.

`spawnPed`, `spawnVehicle` and `spawnObject` are Kerosene's create sequences (MIT) in `port/ghost_spawner.cpp`. They
were first read as "not available" by mistake; the sequences were on disk. None is run in the game yet.

### First run of the real client, 12-19 (one run, a local `vimp-server` 0.3.5 on loopback, nothing public contacted)

Setup: `vimp-server` built from this tree, the mod and `vimp-linux-helper` in a throwaway mods folder, the client
told its server and name with `VIMP_SERVER` and `VIMP_NAME` (the client reads `VIMP_<KEY>` before `vimp.ini`), the same
Busy Downtown scene file as the probes, 60 s.

- **First attempt refused, and the cause was mine.** The server said "client ?, the server wants 0.3.5 or newer":
  `VIMP_VERSION_STR` is defined by the real build and `build.rs` did not define it, so `ui.h` fell back to `"?"`.
  `build.rs` now reads the version from `cli/Cargo.toml`, the same file CMake reads. The user's screenshot of the
  refusal screen also showed the refusal UI, the player list panel and the fonts drawing in the game.
- **Second attempt joined:** `join: LinuxTest (id 1)` on the server, "welcome: we are player 1", net caps negotiated
  (batch, quant, token, player baseline), ping 22 ms through the relay helper, the server's rules (pvp, drops,
  blips, objects, traffic, crime) read, no crash, left cleanly ("leave: LinuxTest (id 1): left"). The game's own
  functions the client needs were found ("11 functions match the dump", car controls, outfit, weapon, veh state and
  lights).
- **Does not match, seen in this log (not yet investigated, cause unknown):**
  - ~~Our own ped's id reads 0~~, **fixed the same day (see "ABI" below)**: ped guard, population and the world sweep
    were off for that reason.
  - ~~Weapons, clothes unreadable~~ **fixed by the same change**. Still off: "veh paint: off: mod-slot natives not in
    this game" (a native is not bound in this title; not looked at).
  - "versions: this client 0.3.5, server (did not say)" and "the server does not list its commands (an older one)":
    the client asks the server's `info.json` over TCP, which is G3 (the HTTP/TCP calls), not built. A 0.3.5 server
    does answer it.
  - "integrity: this server checks its players' game files": G1, we send none. This server let us in anyway
    (`0 allowed, 0 blocked` configured); a server that requires the report would refuse us.
  - The server logged three "suspicious movement" lines (about 5,500 m/s) as our position went between the spawn
    point and the scene's teleport target twice in 3 s. The client logged two "teleport: ours" events and says it told
    the server with EVENT_TELEPORT. The scene's `go` command, not the client, moves the ped; whether it moved twice or
    the client sent a stale pose is not known.
  - Cosmetic: "clock offset -6597941 ms" in the net line (the known rtt/offset display), and the log line "resource
    scripts: no server resource runs is not available on Linux yet" reads badly (my wording in `unavailable.cpp`).
- **Not exercised by this run:** another player, chat typing, the console, clipboard, mouse block, phone keys, spawning
  vehicles or objects, a second client, resource scripts, voice, pages. Nobody touched the keyboard.
- **Side finding:** PengVIn's `config.toml` changed on disk at 20:26:18 during this run (hash differs from the one
  that held through every earlier run; its own `config.toml.lock` has the same time). My code never writes it; it
  looks like PengVIn saving its settings. No diff was possible: no backup matches the earlier hash.

### ABI: the client called the game's functions with the wrong registers (found and fixed 12-19)

The title's code is Win64: arguments in `rcx, rdx, r8, r9`. The client's calls into it (about 55 function-pointer
types, `base + rva` casts) were plain C pointers, which GCC compiles to System V (`rdi, rsi, ...`), so every one of
them read garbage. Checking the theory first: one site (`resolveEntity`) went through PengVIn's `call_win64`, and
"our ped did not resolve" disappeared and the ped id read `0x00460001` instead of 0. All 55 types are now `__fastcall`
(my compat `windows.h` maps it to `ms_abi`; MSVC on x64 accepts and ignores it, and `outfit_metaped.h` already used
it). Second run with that change, same local server and scene:

- ped guard on ("6 lookups match the dump; tasks, clear tasks, give task, give task 2, clothes yes; **damage NO**"),
  "gear: we carry 5 weapons ... sent", no "clothes could not be read", world sweep on, "npcs: we share 24" with clothes
  and assets sent. Left cleanly, no crash.
- **Still wrong or unexplained after the fix:**
  - `damage NO`: the damage lookup at `+0x4F03110` has the right head bytes but gave nothing for our own ped at the
    start. Read in the source (12-19): only `combatsync.h` uses it, `hasDamage(rm.ped)` for other players' copies, never
    for our ped, and the ped guard's "orders" check does not include it. The Windows comment says our ped has every part;
    maybe the damage part of a ped is made on its first hit. Cannot be judged without a second client; open.
  - ~~Undeletable people~~ **normal:** the 60 s summary is "5354 new people deleted ... 31 failed" (0.6%) and
    "deleted 93 people ... 3 failed"; the logged lines were those few. Not a convention fault (the same calls work 5,354
    times). Left as is.
  - ~~Position flipping~~ **not ours (control run 12-19):** a scratch mod with no VI:MP client, only a script
    logging the ped's position once a second under the same scene, shows the same thing: 2 s at the scene's target,
    5 s at the spawn point (-2352.7 -5522.4), 8 s back at the target, then the spawn point for the rest of the 75 s.
    So the scene's `go` and the game's own spawn logic fight; the client only reports it (and the server, which
    saw ~5,500 m/s, flags it). Earlier benchmark runs left no state that could do it (checked PengVIn's data folder).
    Use a scene that waits for the game to settle before `go`, or accept the "suspicious movement" lines in tests.
  - Callbacks from the game into our code: searched the client for hooks, detours, trampolines and callbacks
    (`Delegate`, `installHook`, `MH_`, `detour`, `callback`; not `scripts.cpp`, `voice`, `nui`, `cs.cpp`) and found none:
    the `Delegate`s in `outfit_metaped.h` hold addresses of the game's own functions, not ours. ViceHook's own
    callbacks (keys, mouse, script) are the shim's, tested earlier.
- **Not checked:** the ABI of anything the client calls through ViceHook-style exports other than natives, and
  whether all 55 sites are right (only the ones this run reached are shown working).

### Second player: a scripted bot, and a crash it found in the shim's fibers (12-19)

`tests/scripted_player.cpp` (`vimp-linux-scripted-player <ini> <seconds> <x> <y> <z> <model hex>`, built by the
linux CMake) joins a server through `SpikeClient`, sends the "show chat" blob, walks a 4 m circle at 1.4 m/s and
says one line 12 s after joining. Local server, nothing public.

- **Crash found.** The first run with a bot: the game died with SIGSEGV in the title's `__chkstk` the instant the client
  began making the bot's copy (`entity 58: announced -> creating`). The copy is made on `spawnWorker`, a second script,
  which the shim runs as a `ucontext` fiber. `__chkstk` compares the stack pointer with `StackLimit` in the TEB (`gs:[0x10]`);
  the TEB still held the thread's own stack, so the probe walked unmapped pages between the two stacks. Windows updates
  `StackBase` (+0x08) and `StackLimit` (+0x10) on every fiber switch and the shim did not; PengVIn's own notes
  (`host_thread.rs`) describe this same failure for threads. Fix: `src/fibers.rs` sets both fields to the fiber's stack
  before each turn and restores the thread's after it. The crash log written by the ported `crashwatch.h` named the
  fault (`SIGSEGV ... thread N (not our script thread), our step console`) - the first time it has caught a real one in
  the game. This applies to every fiber (`mapWorker` too), not only spawning.
- **After the fix:** copies are made ("ped 0x32EDCFD0174003E8 created in 344 ms ... visible 1"), with a blip, the pvp
  copy setup and sync lines ("2.6 poses/s"); two bots in range at once both appear; the bots' chat lines are shown by
  the client; the server saw a chat line typed in the game by hand ("chat: sent 5 bytes", Shift seen by the key
  handler), so **typing into chat works in the game (G11)**, once, by hand. The copy goes away ("entity N gone") when
  the scene's teleport throws our ped out of the server's 300 m range and is made again when it comes back.
- **Not checked from these runs:** that a copy walks smoothly and is drawn right (a person looking at the screen); the
  copy's model/outfit/weapon; `damage NO` (needs a bot that shoots or is shot); vehicles; a second real client.

### Follow bot, hit by hand (12-19, 20:59 to 21:02; one run, logs since lost)

`vimp-linux-scripted-player ... follow 3 <model>` circled the real client at 3 m. The run's scratch folder was cleaned
afterwards (the scratchpad was empty at 21:58), so what follows is from the output read during the run, not from
files that can be re-read.

- **The copy followed.** Lines for it every second: "made | off 0.55 to 0.66 m, about 1.05 m above our ground | sent 1.4 m/s
  ... shown 1.7 m/s | 0 of ~28 frames past its newest pose | drawn 95 to 115 ms behind", on screen at 3.5 m from the player.
  The steady 0.6 m "off" and the shown speed 20% over the sent one are the client's interpolation settings (delay 70 ms,
  lead); not compared with Windows. The bot sends gait flags 0 ("still") while moving, so how the copy's legs
  animate is not judged by this run.
- **The user walked into the copy and hit it** (not part of the script): the client logged 8 hits and 147 damage on it
  ("combat: hit player 257 (FollowBot): 32 damage by our blow (damage record named us: no; ...)") and 18 melee moves
  sent. So the melee detection works on Linux. **"damage record named us: no" on every hit** fits the `damage NO`
  lookup (the game's damage record is not read for our ped) and is still open.
- **The server did not deliver them:** its combat summary read "hits delivered 0 dropped 1" at 21:00:18 and "dropped 21"
  at 21:01:18. The rest of the line, which says why, was cut off and is lost. Candidates from `server/src/combat.rs`
  (not checked against this run): too fast, too far, rule off, or the bot's entity being a not-a-real-ped
  (the bot never sends the attack events a client would). Needs a rerun reading the full line.
- **Input blocked at first:** the user said "I'm walking but not moving" in the first minute after joining (the log showed
  the walk gait at 0.0 m/s at a fixed spot). **Cleared by the user (12-19):** the game was still loading resources;
  movement has been fine since and did not recur. Not tested by me; taken on their word.


### Rerun with the combat hello (12-19, 23:23 to 23:27; the logs are in a scratch folder that may be cleaned again)

The bot now sends `KIND_HELLO_COMBAT` (16). The earlier "hits delivered 0 dropped 21" was the bot's doing: `on_hit` in
`server/src/lib.rs` drops a hit unless the target has said that hello.

- **Hits reach the server and are delivered:** the user hit the bot by hand; the client counted 32 hits and 449 damage,
  and the server's summary read "hits delivered 35 dropped 0" (one minute, 23:25:29). No crash, no hang line, both
  clients left cleanly. So melee hits are detected on Linux, sent, accepted and handed on (the bot itself does not read
  its KIND_HURT, so what a victim client does with one is not tested).
- **Still open:** "damage record named us: no" on every hit (the damage part for our ped, see `damage NO`). The first-minute
  "walking but not moving" is cleared (the game was still loading, per the user).

### Hostile bot: the victim side (12-19, 23:30 to 23:33; one run)

`scripted_player ... follow 3 <model> hostile` sends KIND_HIT (10 damage, weapon 0) on the player it follows every 1.5 s
after 20 s next to them. It sent 40 hits.

- **The hurt path works on Linux:** the server delivered them ("hits delivered" counted up, 0 dropped), and the client
  logged "combat: hurt by player 206 (HostileBot): 10 damage, weapon 0x0, health 61 before", then 53, 44, 35, 26 (about
  9 per hit; the extra 1 is not explained), so `APPLY_DAMAGE_TO_PED` on our own ped takes effect. 32+ hurts counted.
- **The player was not killed.** Health went to 9 by the 16th hurt and was 10 before the 32nd, with 10-damage hits still
  arriving. No client code was found that prevents a lethal hurt (searched `combatsync.h` for lethal, floor, invincible,
  never kill). It may be the game, or the scene runner (untested whether it makes the ped invulnerable). So the **death path (death sync, respawn) is not exercised.**
- **No visible attack:** the bot sends hit numbers only, no melee animation, so on screen the copy does not swing; the
  user noticed ("still not hitting me") until shown the health values in the log.
- **Answers the earlier question:** hits the user felt from the bot in the non-hostile runs (when the bot sent none)
  were not network hits; consistent with the game's own reaction of the copy ped. Not proven.

## G10 scoping: resource scripts (12-19, read-only, nothing built)

What a client resource needs and how far each part is. Method: read the sources, then three syntax-only compile probes
with the mod's include paths (the probe files were scratch; no tree files changed).

| Part | Size | Windows-specific | State on Linux |
|---|---|---|---|
| Lua host (`client/scripts.cpp`) | 3,082 lines | Very little: 1 `CreateThread`, 1 `GetProcAddress`, 1 `ShellExecute`, 18 `GetTickCount` | **57 compile errors, all missing Windows definitions** (`WM_*` message codes, `WPARAM`, `HIWORD`, `XBUTTON2`, `VK_NUMLOCK`, `_stricmp`, `VirtualFree`, `MEM_RELEASE`, `SW_SHOWNORMAL`, `ShellExecuteW`, `POINT`), plus `shellapi.h` missing; `nui_surface.h` line 170 and 299 (`POINT`, a `HIWORD` use). No design problem found. |
| Lua engine (CfxLua, `third_party/cfxlua`) | C++, Lua 5.4 + glm | none known | **Syntax probe: 0 errors** with the system glm 1.0.3 and the CMake definitions (**corrected 12-19: this probe used the system glm; the tree vendors glm 0.9.9 in `third_party/cfxlua/libs/glm/glm`, 428 tracked files, and the real build uses that**). The server already builds the same Lua (without the glm binding) here. |
| Preludes | `server/src/prelude*.lua`, `profiler.html`, `js_*.js` | none | CMake `embed_text` makes headers from them; a scratch copy of that step worked. The mod's `build.rs` needs the same step. |
| JavaScript (`js.cpp`, 441 lines, V8) | V8 13 | `windows.h`, V8 | **Not available here:** no V8 headers installed (`node` has V8 inside but no headers; no `rusty_v8` or v8 package found). Default Windows builds leave it OFF (`VIMP_JS`), but releases build it ON and ship V8 in a separate runtimes zip. A Linux gap of its own (own plan: build V8, or a different engine). |
| C# (`cs.cpp`, 344 lines, .NET hostfxr) | .NET 10 | uses `wchar_t` paths and `__cdecl`/`__stdcall`; on Linux hostfxr takes UTF-8 `char` paths | `dotnet` 11.0.1 runtime and SDK **are installed** here, `hostfxr` is present (`/usr/share/dotnet/host/fxr/11.0.1`). Needs real changes to `cs.cpp` (path type, calling convention) and the C# API built with `dotnet build`. Default OFF, releases ON. |
| Cross-module calls from `scripts.cpp` | 33 uses of `nui::`, `voice::`, `shot::`, `native_prompts::` | the headers `nui.h`, `nui_frame.h`, `nui_surface.h`, `shot.h`, `voice.h` are Windows | The `nui::`/`voice::` calls already have named do-nothing twins (`port/unavailable.cpp`); their headers need Linux twins so `scripts.cpp` compiles. A resource that opens a page or uses voice will still be a visible gap (G9, voice). |

**Not needed for scripts:** G2 (streamed files). The client scripts arrive from the server over the connection (the script
blob), and `scripts.cpp` reads them from there; only maps and streamed assets use `vimp.exe stream-fetch`.

**Plan, in order** (each ends with something runnable, no step before the last changes behaviour for a player):
1. Compat definitions for the 57 errors, a Linux `shellapi.h`, and twin headers for `nui*.h`/`shot.h`/`voice.h`:
   syntax probe of `scripts.cpp` reaches 0 errors.
2. Build CfxLua into the mod (`cc` crate, `-fPIC`, the CMake definitions, system glm or a vendored copy), the prelude
   headers generated in `build.rs`; link `scripts.cpp`; delete the `scripts::` twins from `unavailable.cpp`.
3. Test with a local server and a small Lua resource (the `server-data` submodule is empty here, so the resource is
   written for the test): client script prints, registers a command, calls natives, an event round trip.
4. Lua natives by FiveM name go through the same game calls (the Win64 convention fix already applies).
5. Then C# (`cs.cpp` changes) and last JavaScript (V8 source), each its own gap.

**Open questions:** (glm: answered, it is vendored; my first note said the folder was empty because I read a truncated listing, and did not check `git ls-files`); whether a resource's Lua can run
under the fiber stack size (1 MiB, see the TEB fix) for deep scripts; the 18 `GetTickCount` uses assume the compat
millisecond clock matches the shim's.

### G10 step 1 done (12-19): `scripts.cpp` compiles on Linux (syntax only)

- **Result:** the syntax-only probe of `client/scripts.cpp` with the mod's include paths went from 57 errors to **0**.
  Nothing links yet: no CfxLua in the mod, so no script runs (step 2).
- **No twin headers were needed.** `nui_surface.h`'s 47 errors were only missing Windows names; `nui.h`, `nui_frame.h`,
  `shot.h`, `voice.h` already compile. The scoping table said twins might be needed: they are not for compiling. What the
  linked build calls (the `nui::`, `voice::` functions) is a step 2 question.
- **Added to the compat layer** (`winapi_more.h`, `shellapi.h`, `win32.cpp`): `WM_*` mouse/key message codes,
  `XBUTTON1/2`, `VK_NUMLOCK`, `WPARAM`, `POINT`, `HINSTANCE`, `LOWORD`/`HIWORD`, `SW_SHOWNORMAL`, `MEM_RELEASE`,
  `_stricmp`, `VirtualFree`, `ShellExecuteA` (opens a file with `xdg-open`, reaped on a thread).
- **`VirtualAlloc` changed:** it kept no record of what it handed out, so the script string arena's second call
  (commit inside its own reservation) failed and the arena fell back to nothing. It now remembers its allocations: a
  `MEM_COMMIT` inside one changes the protection, `VirtualFree(p, 0, MEM_RELEASE)` frees it, and a commit over memory it
  does not own is still refused as before. Checked with a scratch test of the arena's own call sequence (reserve,
  commit, write both ends, wrong-address and sized frees refused, free, double free refused, foreign page untouched).
  The test file is scratch, not in the repo.
- **One client file edited:** `client/scripts.cpp` line 3024, the profiler "view" command: `#ifdef _WIN32` keeps the
  original `ShellExecuteW`, Linux calls `ShellExecuteA` (a Linux path is `char`, not `wchar_t`). A Windows build is
  unchanged, but **no MSVC build was run**.
- **Mod build:** `cargo build --release --offline --locked` still builds, one export.

### G10 step 2 done (12-19): scripts linked into the mod, not run yet

- **Built in:** `client/scripts.cpp`, `client/script_sandbox.cpp` and CfxLua (`third_party/cfxlua/cfxlua_c.cpp`, with its
  vendored glm 0.9.9 and CMake's definitions, `-fPIC`) are compiled by `vimp-mod/build.rs`; the six preludes
  (`server/src/prelude*.lua`, `profiler.html`, `js_api.js`, `client/js_client.js`) are turned into headers in `OUT_DIR`
  the way CMake's `embed_text` does (one raw string, no 8,000-character pieces: GCC has no limit). The `scripts::`
  stand-ins in `port/unavailable.cpp` are gone: the real functions are linked.
- **Link:** only the NUI functions were undefined (13 in `nui::`, 2 in `nuiframe::`). They are now "nothing there"
  stand-ins like the others: a resource page does not open (said once in the log, G9), a resource screenshot request is
  answered with nothing (said once, G9). The mod builds, links with `-z defs`, one export, 4.9 MB.
- **Not done:** nothing here has run. `scripts::init` is called when the client joins, so the first real check (does the
  Lua state start, do the preludes load, does a resource's client script run) needs a game run: step 3.
- **JS and C# stay off:** `js.h` and `cs.h` give inline "off" answers when `VIMP_JS` / `VIMP_CSHARP` are not defined (they
  are not here), so `scripts::javascript()` and `csharp()` are false. `scripts.cpp` (lines 2398 and 2402) then logs, per
  resource, "its JavaScript files are left out (JavaScript is off here)" or the C# equivalent: loud, not silent. Seen in
  the source only; not yet seen in a run (step 3).

### G10 step 3 (12-19, 23:46 to 23:48): the first Lua resource ran in the game

One run, local server (loopback), no bot, a throwaway resource `linuxcheck` written for the test (a client script, a
server script and a `client.js`; the test resource is in the scratch folder, not in the repo).

**Seen working (from the client and server logs):**
- The scripts host started: "scripts: starting linuxcheck", "started linuxcheck (1 scripts)". CfxLua and both preludes
  (`prelude.lua`, `prelude_compat.lua`) loaded.
- CfxLua syntax and maths: `vector3(1,2,3) + vector3(1,1,1)` printed `vec3(2.000000, 3.000000, 4.000000)`, and `n += 4`
  gave 5 (the compound assignment CfxLua adds).
- Natives by FiveM name, into the game: `PlayerPedId()` gave 1 and `GetEntityCoords` gave
  `vec3(-660.22, -203.39, 3.44)`, near where the scene put the ped. (Whether the value is right was not checked against
  the game by another means.)
- A thread with `Wait` ran (`CreateThread`, `Wait(1500)`, then three rounds 500 ms apart, then "thread done").
- A full event round trip, three times: client `TriggerServerEvent` reached the server script (`ping 1..3 from 1`), the
  server's `TriggerClientEvent` came back and the client's `RegisterNetEvent` handler printed `pong 1..3 HELLO` (the
  server upper-cased the text).
- The server counted "2 client file(s)" and sent the Lua one; the client printed with the resource's name in brackets.

**Not tested:** anything with files or latent events, a script that runs for minutes, the 1 MiB fiber stack under deep scripts, the string arena past its first use, JavaScript, C#. (Drawing, commands, errors, key mappings, state bags, exports and storage were tested in later runs, below.)

**Two things seen that are not failures of the scripts, and one that is a gap:**
1. **A `crash:` line, 250 ms after the scripts started, and the game kept running.** The log says "SIGSEGV at
   pengvin+0x7607550, touching 0x1333FFFD0 (no permission), thread 175852 (not our script thread)". That offset is
   `pengvin_linux_guarded_copy` in the PengVIn binary (disassembled: `movntdqa (%rsi),%xmm0` in a copy loop), PengVIn's
   own "read memory and say if it faults" routine, so the fault was a deliberate guarded probe that PengVIn recovered
   from; the game ran to the end of the scene and left cleanly. Our crash log reports it as a crash because it logs
   before PengVIn's handler recovers. **Not yet known:** who asked for that read (not seen in the runs without scripts, so
   the scripts or the resource start may be the cause) and whether the log should skip faults inside the guarded
   routines. **Control run (12-19, 23:50 to 23:52):** same mod, same scene, the server with no resources: **no `crash:`
   line**, clean leave. So the fault appears only when a resource runs (one run each way, so a strong hint, not proof).
   Split run 1 (12-19, 23:53): a resource with only
   `print`, `vector3` maths and a `CreateThread`/`Wait`, no natives, no events: **no `crash:` line**, so the script
   start alone is not the cause. Split run 2 (23:56): the same plus `PlayerPedId` and
   `GetEntityCoords` (ped 1 at -656.03 -181.98 3.33): **no `crash:` line either**. The event round trip is ruled out by
   the original run's own timing: the fault came 250 ms after the scripts started and the first event left 1.4 s
   later. What the original run had that these two did not: a server script, `client.js` in the manifest (never sent,
   see 2 below), `RegisterNetEvent`, `RegisterCommand`, `n += 4`, and a second client file. It may also be a timing race
   that did not happen to fire in the runs without it: the next check was to repeat the original resource unchanged. **Repeat (12-19, 23:58): no `crash:` line**, all three
   pongs back, clean leave. Tally: 1 run with the fault out of 4 runs with a resource (the first one), 0 of the runs
   without scripts. So it is **not tied to a feature of the resource: a rare timing race, seen once**, a guarded read
   that PengVIn recovered from. Treated as harmless and closed unless it comes back; if it does, note which resource and
   what the game was doing. Separate and still true: the crash log words a recovered guarded read as "the game is
   closing", which is wrong for those and could mislead whoever reads a report. Open.
2. **JavaScript: nothing is said to the player.** The server sends `.js` files only to a client that said
   `KIND_HELLO_JS` (`server/src/lib.rs:666`), so this client is never sent `client.js`, and the client's own "left out
   (JavaScript is off here)" line (`scripts.cpp:2398`) is never reached. The resource looks like it started fine with
   half of itself missing. That is how the protocol works for any client without JS, but on a server that depends on JS
   client scripts this is a visible functional gap and nothing tells the player. G10 stays open for JS and C#.
3. **Correction to the step 2 note:** the "off here" log line exists but is dead code for a server-filtered file.

### G10: commands, errors and the sandbox (12-20, 00:01 to 00:03; one run)

Local server, two throwaway resources: `linuxcheck` (a client script run by itself with `ExecuteCommand`, so nobody
typed anything) and `linuxbroken` (a client script with a syntax error). No `crash:` line this run.

- **Sandbox, from inside a script:** `io` nil, `package` nil, `os.execute` nil, `os.clock` and `debug.traceback` present:
  what `script_sandbox.cpp` promises, on Linux. (Only these five names were checked; not an audit of the sandbox.)
- **Command with arguments:** `ExecuteCommand('linuxcheck one two')` ran the handler: source 0, 2 args
  (`one,two`), raw `linuxcheck one two`. A command typed by a player was not tested (the typing path is G11).
- **Errors are reported with the resource name, file, line and a short traceback, and the host carries on:**
  - a command that raises: `script error: [linuxcheck] linuxcheck/client.lua:9: deliberate command error`; the thread
    that ran it went on ("after the command error");
  - an event handler that raises: `client.lua:13: deliberate handler error`; the next event (pong 2) was handled;
  - a thread that indexes nil: `client.lua:32: attempt to index a nil value (local 't')`; another thread kept running
    ("other thread still alive");
  - a syntax error at load, in a second resource: `linuxbroken/client.lua:2: unexpected symbol near '='`; the first
    resource started and ran as before.
- **One oddity, shared code, not Linux:** for the broken resource the host still logs `started linuxbroken (1 scripts)`
  after the load error. The same source runs on Windows; not changed here.
- **Nothing on screen: expected, not a gap (user saw none, 12-20).** By design (`docs/CLIENT-API.md`, "Script errors") an
  uncaught error goes to `vimp.log` and the F8 console, and triggers `onClientScriptError` in every resource that
  listens; `tellError` itself draws nothing.
- **`onClientScriptError` and the F8 console, checked by hand (12-20, 00:05 to 00:13, two runs, user at the keyboard):**
  - F8 opens the console on Linux (user: "console loads with f8"). Ctrl+L empties it.
  - The listener heard all six errors in both runs, with `runtime` lua, the resource, the message, file, line and
    `count` 1.
  - **`CancelEvent()` works as documented.** Errors "A" were shown in the console; errors "B", cancelled by the
    listener, were not (user: "only saw a"), while all six are in `vimp.log`. In the first run the console was too busy
    to tell (user: "a lot of events"); the second run emptied it with Ctrl+L and used distinct texts.
  - **A command typed in the console reaches the script:** `linuxcheck hello there` printed
    `typed command ran, 2 args (hello,there), raw "linuxcheck hello there"`; the user saw their typed line (aqua) and
    the script's answer in the console. So typing in the console (G11) and a resource's `RegisterCommand` through it
    work in the game. The chat's typing path was seen once earlier.
  - No `crash:` line in either run.

### G10: drawing from scripts (12-20, 00:14 to 00:20; two runs)

`DrawVimpRect` and `DrawVimpText` (`docs/CLIENT-API.md`, "Resource drawing"; `resource_draw.h`) go through the same
`kit::rect` and `kit::plain` the built-in HUD uses, in `vimp.cpp` after `ui::draw`.

- **Seen working on screen (the user's own screenshot, 12-20):** a solid red rectangle with white text "Hello from Lua",
  a green rectangle at alpha 0.5 (the building shows through it), a solid blue one, a 2 px white guide line at x=640,
  yellow text drawn with align 1 centred on that line, cyan text with align 2 ending on it. So rectangles, alpha, text,
  and the three alignments work, and coordinates land about 1:1 with pixels at the default `ui_scale`.
- **The drawing thread was steady:** 1,856 frames of `frame()` through a 95 s run, 0 failed (a `Wait(0)` loop). It ran
  about 30 times a second in this run; not compared with Windows or with nothing drawn, so no conclusion about cost.
- **Limits, from inside a script (`pcall`):** an infinite width: `bad argument #3 to 'DrawVimpRect' (number out of
  range or not finite)`; a 300-byte text: `bad argument #1 to 'DrawVimpText' (text must be at most 256 bytes without
  NUL)`; 300 rect draws in one frame: 256 accepted, 44 refused with `resource drawing frame limit reached`.
- **A script that goes past the frame limit loses its drawing loop, as on Windows (same code):** the first run's
  `while true do frame() Wait(0) end` died with the uncaught limit error when my own test used the budget, and
  nothing was drawn afterwards (the user saw nothing in that run). The fix is in the script (`pcall`, or fewer draws).
- **Testing note: PengVIn's scene `shot` does not include VI:MP's overlay.** With the loop alive (counter above) and the
  user seeing the drawing, the scene's own screenshot of the same run shows the plain game frame. Mod-drawn UI has to be
  checked with a screenshot the user takes, or another capture; the scene's `shot` is only good for the game's image.
- **Not tested:** fonts other than `plain` (the only one the API names), long text and wrapping, `ui_scale` other than
  1, `pause_hide_hud` hiding resource draws, draw order against the chat and the F8 console, text with non-Latin
  characters, and a HUD with many draws each frame for minutes.

### G10: key mappings, state bags, exports and storage (12-20, 00:22 to 00:25; one run, user at the keyboard)

Local server (loopback), two throwaway resources: `linuxprovider` (client exports) and `linuxcheck` (everything else,
with a server script). No `crash:` line this run.

- **Storage (client KVP):** `SetResourceKvp`, `SetResourceKvpInt`, `SetResourceKvpFloat` and the three getters returned
  what was set (`linux`, 1, 3.25); a UTF-8 value (`héllo ✓`) round-tripped; a deleted key read `nil`. The file
  `vimp-kvp-linuxcheck.txt` was written in the client data folder (`mods/.pengvin/data/` here) and holds the three
  kept keys plus the UTF-8 one, not the deleted one. Despite the name it is a length-prefixed binary file (checked with
  `od`). **Survives a game restart (12-20, 00:26, second run):** the first run's file was copied into a
  fresh data folder and a new game process started; the script read `counter` 1 (written by the first process), then
  stored 2; `linux`, 3.25 and the UTF-8 value were intact and the deleted key still read nil. The file changed
  (counter 1 to 2) and keeps the same layout. (Copied to a new folder rather than reused in place; the loading code
  is the same.)
- **Exports between two client resources:** `exports.linuxprovider:add(2,3)` gave 5; `exports['linuxprovider']:greet`
  gave `hello world`; a `vector3` through an export came back doubled (`vec3(2, 4, 6)`); an export with `Wait` inside
  returned its value; a Lua function passed as an argument was called back (`42`); a missing export raised a catchable
  error `No such export fn in resource nothere`. Exports declared in the manifest (`export 'fn'`) and Lua to JS or C#
  were not tested.
- **State bags:**
  - `LocalPlayer.state:set('linux:test', 42, true)` read back 42 on the client, and the server saw 42 in
    `Player(src).state['linux:test']`, so the replicated write reached the server.
  - `GlobalState.linuxflag` set by the server at start read `on` on the client; when the server changed it to
    `changed`, the client's `AddStateBagChangeHandler('linuxflag', ...)` fired with bag `global`, the key, the new
    value and `replicated` true, about a second later.
  - Not tested: entity state bags, a server write to a player's bag reaching the client, the write limits (128-byte key,
    10 writes a second).
- **Key mappings:** `RegisterKeyMapping('+linuxkey', ..., 'keyboard', 'K')` ran `+linuxkey` on press and `-linuxkey` on
  release: a tap read 77 to 165 ms down to up, holds read 1,173 and 1,444 ms. `RegisterRawKeymap` on virtual key `0x4A`
  (J) fired down and up. **While the F8 console was open a K tap did not run the command** (tapping F8, K, F8, K gave
  one `KEY K down` line, the last one) as the docs say it should. Presses were made by the user on a UK keyboard with
  the game window in front.
  - Not tested: the key in the player's settings menu (F2, Keys) and rebinding it, `SetGameKeyboardBlocked`, mappings
    with the chat open or a resource page focused, the game window not in front, pad buttons, other keys than K and J.

### G10: C# resources (12-20, 00:29 to 00:44; four runs)

Built: `client/cs.cpp` has a Linux branch (`#ifdef _WIN32` keeps the Windows code as it was): `dlopen` of `libhostfxr.so` found under `DOTNET_ROOT`, `/usr/share/dotnet`, `/usr/lib/dotnet`, `/opt/dotnet` and the `dotnet` folder, UTF-8 paths, the same managed `Init`/`Dispatch` entry points. The compat layer gained `WaitOnAddress`/`WakeByAddressSingle` (futex) and a few small names. `build.rs` compiles `cs.cpp` with `VIMP_CSHARP` and C++20. The C# API (`dotnet/CitizenFX.Core.Client`) and the `csclient` demo were built in scratch with the retarget `net10.0` to `net11.0`, because only the .NET 11 SDK is installed here (the repo's real target stays `net10.0`, not changed).

Seen working in the game (local server): .NET 11.0.1 starts in the game's process; events both ways between Lua and C#; exports both ways (including `Exports["csclient"].luaDouble`); natives (`PlayerPedId`, `GetEntityCoords`, `Game.PlayerPed`); player count and server id; `LocalPlayer.State`; client KVP; `RegisterCommand`/`ExecuteCommand`, `[Command]` and `[EventHandler]` attributes; `onClientScriptError` for a C# exception, with `CancelEvent`; `Delay`, `Tick` (30 ticks) and `Task` code; event to and answer from the server with a table payload.

Not as on Windows or not checked: `World.CreateVehicle` answers "no vehicle" (the demo allows it; G-vehicle-spawn is a separate gap); the "hidden" error was still written as `[csclient] error:` in the log after `CancelEvent` (the Lua test kept it out of the console only, so this may match, not compared).

Open, real: **one crash in four runs.** About 19 s after the resource ran: `SIGSEGV at 0x0` on a thread that is not ours, stack `libcoreclr.so invoke_previous_action`. The other three runs (one with the diagnostic missing, two with it) ran 90 s clean. Measured cause so far: .NET installs its own SIGSEGV handler on top of ours (before .NET: our crash watcher in `libvimp_mod.so`; after: `libcoreclr.so`, flags 0x1C000004 vs 0x4C000004), so a fault that .NET does not own is passed back to our watcher, which logs it as a closing crash. Not shown: what the faulting access was, or whether the game really died from it (PengVIn's own log said "the title closed before the route ended"). Same family as the guarded-copy line (G10 investigation above): wording and recovery of faults that are not ours. Next: reproduce more often (longer runs), log the faulting thread's name and the fault pc's module, and decide whether to restore PengVIn's handler order after .NET starts.

**12-20 longer runs: 6 more runs of 180 s each, no crash** (C# started in all six, 23 `csclient` lines each, game ran to the end of the scene, clean leave). Total now 1 crash in 10 runs, so it is rare and unexplained. The crash line now also names the faulting thread (`prctl(PR_GET_NAME)`, commit 81970d3), so the next occurrence says whether it is a .NET runtime thread; the module and the touched address were already logged. Not done: restoring PengVIn's handler order after .NET starts (no reproduction to test it against). Not tried: a heavier event load or a resource restart mid-run.

Also found: `build.rs` did not watch the client sources, so a change to `cs.cpp` built nothing. It now watches `client/` and `linux/core/`.

### G10: JavaScript (V8) scoping (12-20, read and compile probe only, nothing run)

Searched: `client/js.cpp` (441 lines), `client/js.h`, `docs/BUILDING.md`, `tools/fetch-v8.ps1`, `docs/JAVASCRIPT.md`, the system for `v8.h`, `libv8*`, `libnode*` (find over `/`, `ldd /usr/bin/node`, `nm -D`).

- The Windows build takes V8 **13.0.245.25** from NuGet (`v8-v143-x64`, checked by SHA-512) and loads `v8.dll` and `v8_libplatform.dll` at run time from the `v8` folder, plus `icudtl.dat`. There is no Linux package in the repo's fetch tooling.
- On this machine: Node 26.15.1 ships V8 **14.6** headers in `/usr/include/node` (with `libplatform`). `/usr/bin/node` exports its V8 symbols (5,347 `v8` entries, `Isolate::New`, `NewDefaultPlatform` among them) but there is no `libnode.so` and no `libv8*` anywhere. The game's process is PengVIn, not node, so the mod cannot link against node's executable. A V8 for the mod has to be a shared library we ship or build.
- Compile probe of `js.cpp` against the 14.6 headers: 9 errors. Windows names (`GetCurrentThreadStackLimits`, `LoadLibraryExW`, `LOAD_WITH_ALTERED_SEARCH_PATH`, `GetLastError`, `ERROR_MOD_NOT_FOUND`) are the easy part (compat layer or `#ifdef`, `dlopen` for the library). The V8 API drift is the other part: `String::Utf8Length`, `WriteUtf8`, `NO_NULL_TERMINATION` and `PropertyCallbackInfo::Holder` are gone in 14.6 (`Utf8LengthV2`, `WriteUtf8V2`, `HolderV2`). Pinning to 13.0 would avoid it; using 14.6 needs guarded code that must still compile for 13.0 on MSVC.
- The remaining Windows calls in `js.cpp` are `Sleep`, `GetTickCount64` and `MultiByteToWideChar` (compat has them).

Options (decision for the user and the team, not taken):
1. Build V8 13.0.245.25 as a shared library for Linux x64 (large, needs the V8 source and depot_tools, hours of build) and ship it in the runtimes zip next to the Windows one. Same API as Windows, least code change.
2. Use a distro `libnode`/V8 14.6 and guard the five API changes. Smaller job, but the runtime then differs from Windows and the guarded code has to be right for MSVC too (not testable here).
3. Leave JS out on Linux and make it loud: a resource with `.js` files is never sent them by the server unless the client said `HELLO_JS` (`server/src/lib.rs:666`), so today a Linux client half-starts such a resource without a word. A client-side line when the server lists `.js` in a resource's manifest would at least say so. The server decides what to send, so the real fix for a visible gap is on the client log side only.

Not tested: all of the above is reading and a syntax probe. No V8 runs on this machine through the mod.

**Decision (user, 12-20): JavaScript goes with option 1** (build V8 13.0.245.25 for Linux x64 as a shared library, same API as Windows). Parked until 12-21, together with the longer C# runs. Not started: no V8 source fetched, nothing built.

**12-20 V8 13.0.245.25 built for Linux x64 (user said go; outside the repo, in `~/v8build`).** depot_tools (metrics opted out) + `gclient sync --no-history` at the pinned tag (3.6 GB), `gn gen` with: component build, `use_custom_libcxx=false`, `use_sysroot=false`, bundled clang, `v8_enable_pointer_compression`, `v8_enable_31bit_smis_on_64bit_arch`, `v8_enable_sandbox` (the three defines `client/CMakeLists.txt` gives `js.cpp`), `v8_use_external_startup_data=false`, ICU data as a file. One source patch was needed: GCC 16's libstdc++ no longer gives `uint8_t` to `src/objects/type-hints.h`, so it gets `#include <cstdint>` (12-line patch saved as `~/v8build/gcc16-cstdint.patch`; gn has no extra-flags argument here). Build: 1017 steps, 0 failures, about 40 min on 12 cores, 309 MB in `out/linux-x64`. **Proof it runs:** a standalone program (system clang++, the three defines) printed `V8 13.0.245.25: 2,4,6 1.1.1970 SS` (script run, ICU de-DE date, `ß` upper-cased). Files to ship: `libv8.so` (41 MB), `libv8_libbase.so`, `libv8_libplatform.so`, `libchrome_zlib.so`, `libicuuc.so`, `libthird_party_icu_icui18n.so`, `libthird_party_abseil-cpp_absl.so`, `icudtl.dat`. **Not done:** `js.cpp` not ported (Windows calls, `dlopen`), not linked into the mod, no JS resource run. Open design point: the mod loads with `BIND_NOW` (rustc's default, seen with `readelf -d`) and is linked with `-z defs`, so a V8 dependency in `libvimp_mod.so` itself would stop the game loading it on a machine without V8; the V8 part probably belongs in a separate library the mod `dlopen`s. Where the built files live for releases is the team's decision.

**12-20 JavaScript runs in the game (commit 143bf12, one run of about 100 s, throwaway local server, `testdata/js`).** Design: `client/js.cpp` (Linux branch: TEB stack limits via `arch_prctl`, clock and sleep stand-ins; Windows lines unchanged) is built by `linux/js/build.sh` into `libvimp_js.so`, which ships in a `v8` folder with the V8 files (`<data>/v8/`, as on Windows `v8\` beside the exe). The mod has no link to V8: `port/js_loader.cpp` implements `js::` by `dlopen` on first use, so a machine without the pack still loads the mod and a JS resource is left out with the reason logged (`libvimp_js.so is not in <folder>: install the V8 files`). Headless test `js_loader_unit` (no pack: clear failure; with `VIMP_JS_PACK`: version, script, ICU, error text). **Seen in the game** (`VIMP_JS=1`): `scripts: JavaScript ready (V8 13.0.245.25)`, `PlayerPedId` and `GetEntityCoords`, ICU date and upper-casing, a local event, an event to the server and back, `RegisterCommand` and `ExecuteCommand`, an async function, `setTimeout`, `setTick`, `setInterval` (8 beats in 100 s), no crash line, clean leave. **Not tested:** longer runs, an error thrown in a script, `exports`, state bags, the 10 s runaway-script kill, drawing, a second JS resource, the unloaded-pack message in the game (only headless), packaging of the pack.

### Licence of the PengVIn parts (12-20, settled)

The vendored PengVIn parts (`vhshim` in `src/` and `compat/`, and `crates/pengvin-mod`) were checked against the source they were copied from: its `LICENSE` is GPL-3.0, the workspace `Cargo.toml` says `GPL-3.0-or-later`, and the files carry SPDX headers to match. The notices name PengVIn and that licence only. The source address and commit are kept out of the repository on purpose (the user's decision, 12-20) and are in a private note.

**Tomorrow (12-21), in this order:** the longer C# runs (log the faulting thread and module), the V8 13.0.245.25 build for Linux (ask before downloads and the long build), then G1, the Linux integrity report (a Linux hash, never a faked clean report; the founder agreed to this).

### G2 and G3 scoping (12-20, read only, nothing run)

Searched: `client/vimp.cpp` (`runFetch`, `netHttpGet`, `askServerVersion`), `client/ui.h`, `client/net_seam.h`, `client/lobby.h`, `client/vimp_stream.cpp`, `linux/vimp-mod/port/relay_net.cpp`, `linux/core/relay_protocol.hpp`, `cli/src/main.rs` (`cmd_stream_fetch`), `cli/src/streamcache.rs`, PARITY.md.

**Two different things hide in "G2/G3":**

1. **The HTTP half (G3, small).** `netHttpGet` is the seam for one blocking HTTP/1.0 GET to the server's own port (`/info.json`, 1.5 s, 32 KB). On Linux it is a stand-in that says once "not carried by the relay yet" and returns false (`relay_net.cpp:135`). Seen in every run: "versions: ... server (did not say)" and "the server does not list its commands". The relay is UDP-only (two-byte length frames), so TCP needs a new route. The simplest one that needs no change to the relay protocol: a one-shot call of `vimp-linux-helper` in an http mode (host, port, path in; the answer on stdout), started the way the helper already is (`helper_link.cpp`). Not built.
2. **The stream download (G2, medium).** `streamlive::runFetch` starts `vimp.exe stream-fetch` through `CreateProcess`. The launcher's side is plain: `GET /vimp/stream.json` (revision, then per file resource, path, SHA-256, size), then `GET /vimp/stream/<sha256>` for each file, checked by hash, kept once by hash in a cache, laid out in folders (`cli/src/streamcache.rs`). A Linux version is the same HTTP calls plus SHA-256 and file writes, in the helper (C++), with the answer line `ready<TAB>folder<TAB>revision` / `none` / `error<TAB>why` that `runFetch` already reads. The server's password (`VIMP_PASSWORD`) goes along as the launcher does it.
3. **The game half (G2, the real risk, not small).** Files on disk do nothing by themselves: `vimp_stream.dll` is an inline hook on `strPackfileManager::RegisterStreamingFile` of game build 1.0.2.1 (VISE's vise-vfs, checked byte for byte), loaded by the game layer before the game's first file. PengVIn is the same game build family, but the hook is a Windows DLL with Windows hooking code. A Linux version needs: PengVIn's mod API to place an inline hook (or the same patch by another means) early enough, the address recorded in `docs/ENGINE-ADDRESSES.md`, and a test with real streamed model files (none here yet). Not checked whether the host API allows it. New models are only read while the game starts, so this may need a start-up hook the mod does not get.

**Order I would take:** (a) the one-shot helper HTTP mode for `info.json` (G3 HTTP half; visible win, small); (b) the same mode for stream download (G2 download; testable against the local server with a test resource that has a `stream/` folder); (c) a feasibility check of the game half (read the host API for hooks), before any build. Nothing of (c) is promised.

**G3 lobby (server list and "restart on a pick") is a third piece:** list = the masterlist over the same HTTP route (HTTPS? `vimp servers --public` reads a public list; whether it is HTTPS is not checked), restart = a PengVIn relaunch with another `title` config (needs a host API check). Not looked at yet beyond `lobby.h`.

### G3 HTTP half done (12-20, 01:05 to 01:07; one run)

Built: `vimp-linux-helper --http <host> <port> <path>` (`core/http_get.hpp`): one HTTP/1.0 GET, 1.5 s to connect, send and read, answer cut at 32 KB, prints `C\n` plus the answer or `N\n`. The mod's `netHttpGet` (`port/relay_net.cpp`) starts it through the programs API (network flag) from the client's worker thread, reads its output (6 s ceiling) and decodes it. Unit test `http_get_unit` (9 checks: request, answer, closed port, silent server, 32 KB cap, reply encoding). Helper run by hand against the real 0.3.5 server: its `/info.json` came back whole.

In the game (local server): `versions: this client 0.3.5, server 0.3.5` and `chat: the server lists 10 commands` (before: "server (did not say)", "does not list its commands"). No crash. This also answers the open question: starting a program from a non-script thread worked in this run (one run; PengVIn's header does not promise it).

Not done: a closed server port in the game (the unit test covers the helper side), the once-a-minute refresh of the chat commands, a run with several asks at once. G2 (stream download) and the lobby list still use the same route but are not built.

### The launcher on Linux (12-20, 01:12 to 01:16; local server only, no game)

Searched: `cli/src/main.rs` (commands, `config_path`), `cli/src/runtime.rs` (custom runtime), `cli/Cargo.toml`, `cli/src/window.rs` (`open_url`, `hub_base`), `client/lobby.h`. Docs say the launcher is Windows only; the code already gates its Windows parts with `cfg(windows)`.

**Result: the real `vimp` launcher builds and runs headless on Linux** with one change: a `#[cfg(not(windows))] mod window` in `cli/src/main.rs` with two small functions the rest of the crate calls (`hub_base`, `open_url` through `xdg-open`). `cargo check` before: 2 errors (both "cannot find `window`"); after: builds (57 dead-code warnings, release build 5 s). Not run: `cargo test -p vimp` on Linux, and the Windows build (the change is under `cfg(not(windows))`, so Windows does not see it; not built here).

Run against my local server only (`VIMP_CONFIG` pointed at a scratch file):
- `vimp info 127.0.0.1:<port> --json`: name, players, max, ping, `compatible: true`.
- `vimp servers add local ...`, `vimp servers --json`, `--tsv` (the in-game list's format): the saved server, online.
- `vimp stream-fetch` (the Rust one) and my C++ `vimp-linux-helper --stream-fetch` against the same server: same server key folder, same revision folder, same `ready` line apart from the cache path. The C++ port matches the original.
- `vimp play 127.0.0.1:1 --dry-run` with `runtime custom`, `runtime_command = <pengvin> run --set title.mods=<dir>`, `runtime_mods = <dir>`: prints exactly the start we do by hand: the PengVIn command line with `VIMP_SERVER`, `VIMP_NAME`, `VIMP_FREEROAM`, `VIMP_KNOWN_SERVER`, `VIMP_CACHE_DIR`, `VIMP_PERSONAL_DIR`, `VIMP_NUI_HOST`. Nothing was installed or started.

**How a player would find and join servers this way:** find: `vimp servers` (saved and on the network), `vimp servers --public --tsv` (the masterlist; not run, it contacts the public list and its servers), `vimp info <host>`. Join: `vimp play <server>` starts PengVIn with the mod and the environment. In the game the F2 list (`lobby.h`) asks the same binary (`VIMP_NUI_HOST`), which on Linux needs the mod to run it through the programs API, as the helper is run (the G3 lobby piece).

**What is still missing for a 1-to-1 launcher on Linux:**
1. `vimp install`/`status` copy `ViceHook.dll` and `vimp.asi`; on PengVIn the payload is `mod.toml`, `libvimp_mod.so` and `vimp-linux-helper` in one folder of the mods directory.
2. Config lives beside the executable on Linux (no `APPDATA`); it should be under `~/.config`. Update must fetch Linux assets (it takes the Windows zip today).
3. Release packaging of a Linux `vimp` (CI job on Ubuntu) and the trusted-repo rule are unchanged.
4. The window (Settings, Host, Hub) is not built at this point (WebView2 on Windows; G9 for pages); it is built since, see the window entry in the status table. Settings only through `vimp config` meanwhile, which the AGENTS rule ("settable in the launcher's Settings") would need the team to accept.
5. Streamed-file servers: `play` downloads them and refuses to start when the game cannot load them (the can_load check); on Linux that stays true until the game half exists (G2).
6. Redundancy: my C++ `--stream-fetch` and the Rust `stream-fetch` do the same. With a Linux `vimp` beside the mod, the mod can run `vimp stream-fetch` (as Windows does) and the C++ copy can go. Decision pending.

### The Linux install payload (12-20, 01:17 to 01:25; scratch folders only, no game)

Built in `cli/src/main.rs` (Windows code kept under `#[cfg(windows)]`, the Linux branches under `#[cfg(not(windows))]`): the client files on Linux are the PengVIn mod's three files, `mod.toml`, `libvimp_mod.so` and `vimp-linux-helper`, found beside the `vimp` binary (or in `mod/`, or by `vimp config mod_toml|mod_lib|mod_helper <file>`) and installed into `<runtime_mods>/vimp/`. `install`, `status` (text and `--json`), `remove` (also removes the folder when empty) and the files `play` guards all go through the same `client_targets`, so `play` installs them before it starts the game. Other-mod handling (`aside_wants`, ViceHook's loader, `vimp.ini`, `nui_host`) is skipped on Linux.

Run in a scratch mods folder with a custom runtime: status before (3 missing, exit 3), install (3 installed), install again (3 up to date), status (3 ready, exit 0, JSON too), the installed `libvimp_mod.so` identical to the built one, remove (3 removed, folder gone), status (missing again). `cargo test -p vimp` on Linux: 94 pass, 1 fails, the same one that failed before this change (`runtime::tests::vimp_data_stays_out_of_a_source_tree`, a Windows path test). The Windows-only install test is now `#[cfg(windows)]`; a Linux counterpart passes. Not built or run on Windows.

Not done: (1) done since: `client_digest::TRACKED` lists the Linux file names, `tools/package-client-linux.sh` writes `client.sha256`, and the release job adds its lines to `SHA256SUMS.txt` as `linux/<path>` for the server's G1 check. (2) `install` ends with "start the game from PengVIn's own launcher and press F2 to pick a server": F2 is the same key on Linux, but a PengVIn player starts the game with `vimp play` or `pengvin run`, so the wording is loose. (3) done since: `vimp play` has run the game (see the next section), and the server list and restart on a pick (G3) work in the game. (4) done since: with `runtime` on auto the CLI finds PengVIn (`pengvin` on the PATH, or under `XDG_DATA_HOME/PengVIn`) and its mods folder from `config.toml`, so `runtime_command` and `runtime_mods` are only for a custom layer.

### `vimp play` ran the game on Linux (12-20, 01:20 to 01:22; one run, local server only)

First attempt ended at "vimp play runs on Windows only": the start of the game was the one Windows-only part of `play` (`cli/src/main.rs`, the spawn with Windows process flags and the guard). Nothing was launched. Fix: a `#[cfg(not(windows))]` branch that splits the runtime command, starts it in its own process group, waits `STARTUP` (3 s) to see it did not die at once, says `started <layer> (pid N), log <file>`, and with `--wait` waits for it. No guard process on Linux (the client files stay installed, which `stays_installed` already says).

Second attempt, with a custom runtime (`runtime_command = <pengvin> run --scene <file> --set title.mods=<scratch mods>`), the three payload files installed by `play` itself ("up to date"): the launcher asked the server (name, 0/32, 1 ms), started PengVIn with the environment, and the client joined: `welcome: we are player 1`, `versions: this client 0.3.5, server 0.3.5`, `chat: the server lists 10 commands`, server `join: LinuxTest (id 1)`. No crash line. The game ended with the scene; no process of mine was left.

So the chain launcher, install, start, join works on Linux with the real launcher code. Not covered: a Linux default for `runtime_command` and `runtime_mods`, the in-game F2 list (the mod running `vimp servers`), `--public` lists, update, and a server with streamed files (`play` would refuse, by design, until the game can load them).

**Parked 12-20 (night). Tomorrow, in this order:** the longer C# runs (log the faulting thread and module); the V8 13.0.245.25 build (ask before downloads and the long build); G1, the Linux integrity report. Then, from the launcher work: the F2 list through the `vimp` binary (mod runs `vimp servers` via the programs API), remove the C++ `--stream-fetch` (the Rust one matches), the release digest for the Linux files, then the game half of streamed files (feasibility read first).

## Launcher on Linux, 12-20 (commits ce3836b, 0c38fb4, 29068c0, 600b704)

PengVIn is a runtime family of the CLI (`Family::PengVin`, a row in `BUILDS`), found the way Windows finds a layer: `detect()` takes the PengVIn data folder or its program (`current/pengvin`), and with nothing configured the CLI looks for `pengvin` on the PATH and under `XDG_DATA_HOME/PengVIn`. The mods folder is `mods` under `[title]` in PengVIn's `config.toml`, else `<data>/PengVIn/mods`. The game is PengVIn's own title folder (`game` at the top of its `config.toml`, holding `game_scarlett_master.exe`); `play` starts `pengvin run --game <folder>`. A Windows layer (larp, VIctory, VIctory Bogdy, Darner) is refused on Linux with the reason, since the native `.so` does nothing in a Wine layer's `mods` folder. Caches and VI:MP data use `XDG_CACHE_HOME` and `XDG_DATA_HOME` where `LOCALAPPDATA` is missing. **Seen working 12-20 (real install, user at the keyboard):** `vimp install` put `mod.toml`, `libvimp_mod.so` and `vimp-linux-helper` into `~/.local/share/PengVIn/mods/vimp/`, `vimp play 127.0.0.1:<port> --name LinuxTest --wait` started PengVIn with no manual runtime config, and the client joined a local server (`welcome: we are player 1`, versions 0.3.5 on both sides, entities synced, no crash line). 99 CLI tests pass without `LOCALAPPDATA`.

**Not done:** the window beyond what 12-21 showed (`vimp` with no command opens it on Linux through `wry` and WebKitGTK; Servers, Settings, Host Server, Resources and News all showed and Settings saved, and it found PengVIn and the game; Direct Connect started the game and joined a local server; Connect on a listed server, Resources Install and Host Save & Start were not tried; Host Save & Start and `vimp host` look for `vimp-server` beside `vimp`, which the Linux client archive does not ship); the `LOCALAPPDATA`-only features (`gamelink.rs` Discord link, `link.rs`, `nui.rs`); running Windows layers under Wine from the Linux launcher (decision: not for now, ask the team and Wine players). Done since this section was written: the F2 list through the `vimp` binary (G3), the config location, the Linux update asset, and the release job. What the mod does when PengVIn starts without `vimp play` (no `VIMP_SERVER`) was not checked.

## Release packaging, 12-20 (commits ee9bec1, 18315b4)

`tools/package-client-linux.sh` makes `VI-MP-client-v<version>-linux-x64.tar.gz`: `vimp`, `mod.toml`, `libvimp_mod.so`, `vimp-linux-helper`, `cs/` (the client C# API), `base-save/` (the save slot of Settings > Start from > Base save), `v8/` (only when the V8 pack is published), `client.sha256` and the licences. The digest list is per platform (`client_digest.rs`): on Linux it tracks the mod, the helper and `v8/libvimp_js.so`, and `vimp status` and `vimp install` refuse a file that no longer matches it (tried on a real package and on a copy with `mod.toml` edited: `not from this release`). The `linux-client` job in `release.yml` builds, packs, checks the libraries and the digest on Debian 12 and Ubuntu 22.04 and 24.04, attests, and the publish job adds the archive to `SHA256SUMS.txt` and the release. **Not run on GitHub**: the steps were run by hand on locally built files (glibc and compiler versions on `ubuntu-22.04` are untested: the mod was built here with GCC 16). The V8 pack is not built in CI (hours, about 30 GB): where it is published is the repository variables `V8_LINUX_URL` and `V8_LINUX_SHA256`; without them the archive has no JavaScript. `vimp update` (the self-updater) does not know the Linux archive yet.

### In-game session, 12-20 (user at the keyboard, throwaway server with chat, playerlist, admin, mapdemo, a streamed placeholder)

Seen working on PengVIn, game 1.0.2.1:
- **Chat opens with Enter and takes typed text.** Typed by hand, seen right: letters, a leading slash, `0-9`, `! ? , . - : ; ( ) /`. Seen wrong: `@` came out as `"` and `#` as `\`, on the user's keyboard (a UK layout, confirmed by the user). PengVIn turns the physical key into a character with a fixed US table (`char_for`, `crates/pengvin-win32/src/window.rs`), so a non-US layout gets the wrong shifted symbols and extra keys; that is PengVIn's, not the mod's, and fixing it means PengVIn reading the real layout (xkb). Paste (Ctrl+V) into chat works and carries every character intact, which is the workaround. Paste was seen working with `Test 123 4567890 !?,.-:;()/@#`. A server only has the built-in chat when it runs the `chat` resource: on a server without it the client says "ui: off on this server: ... chat" and Enter does nothing, which looks like a bug and is not.
- **A map file**: `server-data/resources/mapdemo` (`maps/demo.rmp`, 8 windsocks of a game prop) is read (`maps: ... 8 props, 0 hides`) and the user sees the ring. Props are made as the player comes near and removed when they go away.
- **A script-made object**: `/prop` (`CreateObject` from a client script) puts a windsock 3 m in front of the player.
- **A server command and a client teleport**: a throwaway `/ring` (server command, `admin:teleport` event) moved the player 420 m.
- **The F8 console**: opens, takes typed text, runs `help` (lists help, clear, resmon, profiler, nui_devtools, settings, cmdlist, say, quit), and F8 or Esc closes it. Not asked yet: whether the character moves while typing in it.
- **Other players** (two `vimp-bot` bots, not a real second client): both made, visible, moving, drawn about 115 ms behind with a 0.6 to 2.6 m offset while they wander; F3 lists them; name tags show once the server runs `playernames` (without it the client says so at join and draws none, as chat).
- **A vehicle made by a script and driven**: a throwaway `/car` (`CreateVehicle` with the bot's default car key, 5 m in front of the player) made a car; the user got in and drove it normally. The client read the driving input (steer, throttle, brake, handbrake at +-1.00) and logged `car controls: the 7 functions match the dump`. Not looked at: what another player sees of that car (the bot-watching-you-drive case).
- **Death and respawn**: `/kill` killed the character, chat posted the down line, the server logged `death: LinuxTest died`, and the player came back on foot, standing, at a different place (about 310 m from where it died). Bots stayed alive and visible through it. Not asked: how long the respawn took, or whether the screen faded.
- **A car hitting another player's copy**: a bot's copy was shoved 4.7 m (6.1 m/s shown against 1.3 m/s sent) and put back within a second; it stayed alive and visible. Seen only in the log, not by the user.
- **Another player's car** (`vimp-bot --scenario car`, circle, 5 m/s, 40 s): made, driven by its bot in the seat, drawn with the sent rotation and 0.14 m off the pose at the start. Over the drive: 0 of 1760 frames past the newest pose, one eased step of 0.4 m, nothing put back, newest data at most 67 ms stale. The user saw it as a little stuttery on uneven ground; the log shows the copy up to 6 m off its pose and on all wheels 62% of the time, which fits a bot that drives at a fixed height over uneven ground. Not run on flat ground, so the cause is a reading, not proven.
- **Mouse blocked by a script** (G16, `SetGameMouseBlocked` from a throwaway `/mouse`): the user saw it work as intended (camera and clicks held back while on, back when off); the client logged `mouse: kept from the game` and `back to the game after 9.0 s`. Not seen: a page holding the cursor (needs NUI, G9) and the other routes (raw input reads by another layer). The game rejoined a restarted server on its own, so a new client resource did not need a game restart.
- **A handled fault at every respawn**: each death was followed, right after the respawn teleport, by three SIGSEGVs on the title thread in the same millisecond (`pengvin+0x7607550`, touching `0x1333FFFD0`, `FB0`, `F90`, no permission, one page). PengVIn handled them and the game carried on every time (three deaths, nine faults, no crash). Cause not found; it is PengVIn's side. The crash log used to say "the game is closing" and then drop every later fault; it now says the fault was handled and keeps logging.
- **Spawn protection: no damage until the player first moves** (explains `/kill` doing nothing). After a join or a respawn the game marks the player ped not damageable (`GetEntityCanBeDamaged` false, hp 170) and it stays so while the player stands still, for minutes if need be; the first movement flips it to true (watched with a 100 ms poll: respawn 14:20:23 false, `/kill` ignored at :28, walking began and the flag flipped at :30.18, `/kill` killed at :35; the same on a fresh join after about 4 minutes still). A teleport counts as moving, which is why `/ring` ended it. While it is on, `ApplyDamageToPed` (20 per call, five calls) and `SET_ENTITY_HEALTH(ped, 0, none, TRUE, TRUE)` do nothing; the plain `SET_ENTITY_HEALTH(ped, 0)` still kills. After the flip the same `ApplyDamageToPed` took 20 a call down to dead. So hits from other players do nothing until the player moves; that is the game's rule, not seen to differ from Windows (not run there). Not a Linux bug; `/kill` from upstream stays as it is.
- The server's `--spawn` does not move a Linux player: `vimp play` says "no data folder VI:MP knows, so freeroam starts from your save".
- The client asks the server for its command list as it joins and again on `/help` and about every minute (Windows does the same): a game that rejoins a restarted server keeps the old list until then, so a new command says "no command here" for up to a minute.
- Still no real streamed model: `server-data` has no model files (`mapdemo/stream` is a README) and the team's Windows test files are not in git.
- **Resource pages** (G9, `vimp-linux-nui`; 12-20, the real `vimp-speedometer` and a throwaway input page on the test server):
  - **Stage 1, seen:** the speedometer shows at the right place, follows the car (speed, a gear it works out itself, engine and body bars) and keeps its look in fullscreen; after fixing the canvas to follow the window's size the dial is round and sharp. Not compared with a Windows screenshot. Engine and body bars follow the natives (0 to 1 here, not 0 to 1000): the engine icon in the game was red when the bar was nearly empty; an earlier orange ring against a quarter bar was taken at another moment and was not settled.
  - **Natives found on the way:** `GetEntitySpeedVector` returned (0,0,0) for a whole drive even at 15 m/s, `GetEntityVelocity` did not; the speedometer's R gear needs the velocity along `GetEntityForwardVector` (the resource's `client.lua` reads the speed vector and shows no R here; a patched copy showed it). `GetEntityHeading` printed values between 0 and 6, which looks like radians (not checked further). The page's gear is worked out from speed as a six-speed automatic, so it does not follow a car's own gearing.
  - **Stage 2, seen windowed and fullscreen:** `SetNuiFocus(true, true)` took the mouse and keyboard (the camera did not turn, the OS cursor showed), hover and clicks reached the page as trusted events, the wheel scrolled a list, typing reached a text field (`abc`, and `"` for `@` on a UK layout, which is the host's feed, see G11), Esc and a Close button gave focus back. Two things were wrong first: typed characters were only queued by the host when drained from the overlay callback (the script thread got nothing), and in a windowed game the host reports the pointer in pixels of the 1920x1080 output frame while the overlay covers the whole window, so clicks missed; the pointer is now mapped through the frame's letterbox (`window_point`, unit tested).
  - **Not tested:** `SetNuiFocusKeepInput`, right and middle buttons, Ctrl shortcuts (copy and paste) and key combinations in a page, a controller, several pages at once, IME.
  - **Stage 3, seen in the game:** links out (`invokeNative('openUrl')`, `target="_blank"`, `window.open`) open https, http and discord addresses only, at most one a second, through the desktop's OpenURI portal (a browser started by the helper itself inherited the helper's cut network and showed ERR_INTERNET_DISCONNECTED; `xdg-open` is the fallback); a `file:` link did nothing. `nui_devtools` opens a WebKit inspector window (at game size WebKit asks to dock it in the invisible page window, so the helper hosts the inspector's view in its own window). A personal page from `VIMP_PERSONAL_DIR` showed with the feed. In a scripted run with the helper in its own network namespace a personal page read its own file, could not fetch a resource origin, could not reach its parent, and got the feed.
  - **Not tested in the game:** a personal page installed by a launcher (there is none on Linux, the folder was filled by hand), the server's `vimp_personal 0` and `vimp_nui_devtools off` switches.
- **G4, G7, G17 (12-20, in the game with an official Xbox controller):** with `pad` empty the controller worked; with `VIMP_PAD=none` the log said `pads: on (no controller for this game)` and the controller did nothing. A single slot (`pad=1` to `4`) was tested only by `pad::allowed` in a unit test, and two controllers or two games on one PC were not tried. `quit` in the F8 console closed the game and left no helper, nui or game process behind (it still ends the process with `_exit`: the host API has no quit call, so G7 stays as it is). Phone: T did nothing, the chat still typed a "t", and the Up arrow did not open the phone either (the default `disable_phone=1` disables the phone control every frame, so this is the intended result). Second run with `VIMP_DISABLE_PHONE=0`: the Up arrow opened the phone, and a throwaway resource calling `PressVimpPhoneButton` (`/phone`) returned true and opened it too, with the log noting when our ped took it out and put it away. With the phone enabled T did nothing (the Up arrow is the phone key on this port), and the key the phone shows when a notification arrives (B, as the player read it) worked. Not tried: `disable_phone=2`.
- **Voice (G10, 12-20, in the game):** the microphone opens through the PulseAudio API (PipeWire's pulse server here), push to talk showed TALKING and the playerlist animation, and "hear yourself" played the microphone through PengVIn's stream. Others are heard through one host stream: `client/voice_test.cpp --talk` built on Linux (`tests/winsock_shim`) was a fake second player standing 6 m to either side. The +x side came from the right ear and the -x side from the left. A first version let playback follow the microphone's reads (PipeWire hands them over in 1024-sample chunks), which filled in about 10% of the frames and sounded choppy; a 20 ms steady clock for playback and a thread of its own for the microphone brought that to 2 of 499 frames and sounded clear. One real second player, ALSA, a machine with no sound server and no libopus, and a microphone that stops mid-game were not tried. The F2 row still says "Windows default" for the speakers (the speakers are PengVIn's). The saved `voice=0` from an F2 toggle also turns the speakers off: that is the shared design.

### Launcher window and settings on Linux, 12-20

- **The window** (`vimp` with no command): `cli/src/window.rs` builds on Linux with wry and tao on WebKitGTK. The Windows-only helpers sit in a `#[cfg(windows)]` module and Linux has its own: `zenity` for the pickers, `xdg-open`, `wl-copy` or `xclip` for the clipboard. Seen: the server list (34 public servers), the detail panel, Settings, and a saved name going to `config.ini`. Not seen: dragging, resizing and the window buttons under niri, and Connect from the window. **The Windows side was not compiled here**: only Windows CI can say the moved helpers still build.
- **Settings page on Linux** (the page gets `linux: true`, Windows gets `false` and is unchanged): the Runtime list offers Find it, PengVIn and Custom (the Windows layers are not offered yet: they would need Wine); the larp row reads "PengVIn program or folder"; the quick setup, Discord presence and the update rows are hidden (no Linux version); the microphone and speaker rows are replaced by a note (the pickers and test are in F2); Language, Build, Console profile, Game and Start from have Linux hints.
- **Bug fixed:** the launcher's In game, Keys and Advanced rows wrote `mods/vimp.ini`, a file the game never reads. They now write `mods/.pengvin/data/vimp.ini` (`Runtime::client_ini`, also used by `vimp install`). Seen: Chat lines 7 to 3 landed in the right file. Not seen: a running game taking a change within a second.
- **A save folder for each player:** `vimp play` runs PengVIn with `--set paths.saves=~/.local/share/ViMP/pengvin/<name>/data`, so a freeroam start never touches the user's own PengVIn saves (checked: PengVIn's data_dir and drives point there, the real slots kept their times). The first start copies the profile and settings (17 files, 16 MB) without the save slots. Freeroam is then a new game: the user is Lucia in the open world, no story, pause map locked (as on Windows). `--keep-save` keeps the old behaviour.
- **Base save works under PengVIn:** with `base-save` beside `vimp` and `--base-save`, the shipped Windows slot (`SARC0000`, game 1.0.2.1) was read (`game save: reading story data slot=SARC0000`), the pause map opened, the story is alive, and the user was at Jason's house. The Settings > Start from > Base save choice itself was not clicked. The Linux archive now carries `base-save/`.
- **Console profile** is passed to PengVIn as `--set title.console=series-s|series-x` when the user picks one; Automatic leaves PengVIn's own setting. Checked with `--dry-run`, not in the game.
- **Not built or not tried:** the Windows layers through Wine; Discord presence; the Link and Unlink of the Discord account; AltGr and punctuation on a non-US layout.
- **Updater on Linux, 12-20:** `update.rs` has a `Target` (Windows zip or Linux client archive). The Linux one takes `VI-MP-client-v*-linux-x64.tar.gz` (never the server archive), unpacks it with `tar`, finds `vimp` in it and installs beside the running `vimp` (the old one becomes `vimp.old`, `config.ini` stays, `base-save/` and `cs/` come along). Seen: a local fake release through `VIMP_UPDATE_URL` replaced `vimp`, added `mod.toml`, `base-save/` and `client.sha256`, kept `config.ini`; a wrong checksum was refused with nothing changed. Tests: archive choice, and a real tar.gz unpacked and installed. Not seen: a real GitHub release (none has the Linux archive yet), the window's update banner and Restart under niri, the game files in `.pengvin` refreshed after an update (`vimp play` copies them on the next start).

## Source map, 12-20 (which file does what; made from the code and its leading comments)

Paths are relative to `linux/` unless they start with `client/`, `cli/` or `docs/`. `client/` files marked shared are the Windows client's own and are compiled into the mod.

**The mod (`vimp-mod/`, Rust and C++, one `libvimp_mod.so`)**

| File | What it is |
|---|---|
| `src/lib.rs`, `src/host.rs` | Entry `pengvin_mod_entry` and the ABI v1 bridge: callbacks, script fibers, overlay replay, the input state |
| `src/api.rs`, `src/native.rs` | The ViceHook SDK as PengVIn gives it (script, native calls, `pv_*` extras) |
| `src/fibers.rs` | Cooperative script fibers on `ucontext` with guarded 1 MiB stacks |
| `src/draw.rs`, `src/nuicanvas.rs`, `src/text.rs` | The 2D draw buffer and textures, the resource-page picture, text for the HUD font |
| `src/keyboard.rs`, `src/mouse.rs`, `src/pad.rs` | Key edges, the mouse, pads as XInput (G4, G5) |
| `src/near.rs`, `src/wide.rs` | Memory near the title; UTF-8 wide-character conversion |
| `compat/win32.cpp`, `compat/win32_more.cpp`, `compat/runtime.cpp` | Win32 calls with Linux bodies: `GetAsyncKeyState`, `SendInput`, `TerminateProcess` (G5, G6, G7) and the fault guard and script waits |
| `port/start.cpp` | The `.pengvin.mod` metadata and the start of `client/vimp.cpp` |
| `port/helper_link.cpp`, `port/relay_net.cpp` | Starting `vimp-linux-helper` and carrying the datagrams through it (the game has no network) |
| `port/nui_linux.cpp` | The game side of resource pages (G9) |
| `port/voice_linux.cpp`, `port/opus_runtime.cpp` | Voice: microphone, speakers, the Opus library loaded when voice starts (G10) |
| `port/ghost_spawner.cpp` | Making, moving and deleting the peds that stand for other players |
| `port/js_loader.cpp` | Loading the JS host when the V8 files are there ("JavaScript is not loaded" otherwise) |
| `port/ui_fonts.cpp` | The in-game face (Selawik) for chat text (G12, G13) |
| `port/unavailable.cpp` | What `vimp.cpp` calls that Linux does not have yet (resource screenshots); meant to go |
| `stream/stream_pengvin.cpp` | A server's streamed files given to the game, from the mod's entry (G2) |

**The helpers (`core/`, `nui/`)**

| File | What it is |
|---|---|
| `core/helper_main.cpp` | `vimp-linux-helper`: `--relay`, `--http`, `--stream-fetch` |
| `core/relay*.hpp`, `core/relay.cpp`, `core/udp_socket.hpp` | The relay between the game's pipes and the real socket |
| `core/http_get.hpp` | One HTTP GET, as `netHttpGet` does on Windows |
| `core/stream_fetch.hpp` | `--stream-fetch`: what `vimp stream-fetch` does, for the game that has no network (G2) |
| `core/clipboard.cpp` | Clipboard through `wl-copy` or `xclip` (G15) |
| `core/voice_pump.hpp` | One 20 ms voice turn (G10) |
| `core/raster.cpp`, `core/text.cpp`, `core/ui_render.cpp` | The overlay drawn on the CPU: shapes, text, the interface |
| `core/session*.cpp`, `core/handshake*.cpp`, `core/spike_client*.cpp` | The headless protocol session and the handshake (no game), and the spike client the helper includes |
| `core/local_pose.hpp`, `core/ghost.hpp` | Our own pose as sent, and which ghost peds should exist |
| `nui/nui_helper.cpp`, `nui/nui_core.hpp`, `nui/nui_page.hpp` | `vimp-linux-nui`: a WebKitGTK view drawn off screen; the frame protocol, the files a page is served from, the changed part of the picture (G9) |

**Shared client files the mod compiles** (Windows code, with Linux bodies behind them): `client/vimp.cpp` (the script), `integrity.h` (G1), `lobby.h` (G3), `pads.h` (G4), `gamewindow.h` (G8), `ui_kit.h` (G14), `mouseblock.h` (G16), `phone.h` (G17), `syscursor.h` (G18), `voice.cpp`, `scripts.cpp`, `cs.cpp`, `crashwatch.h`, `nui.cpp` frames, and `client/third_party/vise_vfs/stream_hook.cpp` with `pengvin_platform.hpp` (G2).

**The launcher on Linux (`cli/src/`)**: `main.rs` (commands, `vimp play`), `runtime.rs` (PengVIn: find, saves folder, install), `window.rs` (the launcher window), `update.rs` (the updater), `client_digest.rs` (the client's file list), `streamcache.rs` (stream downloads), `audio_stub.rs` (stand-in for the Windows audio module), `discord.rs` and `link.rs` (Windows only; stubs here).

**Gap rows that had no file named above, and the tests that cover them**

| Row | Files | Test |
|---|---|---|
| G1 | `client/integrity.h`, `cli/src/client_digest.rs` | `tests/integrity_linux_unit.cpp` |
| G2 | `stream/stream_pengvin.cpp`, `core/stream_fetch.hpp` | `tests/stream_hook_unit.cpp`, `tests/stream_fetch_unit.cpp` |
| G3 | `client/lobby.h`, `core/http_get.hpp` | `tests/http_get_unit.cpp` |
| G4 | `client/pads.h`, `src/pad.rs` | `tests/pads_logic_unit.cpp` |
| G5 to G7 | `compat/win32_more.cpp`, `src/keyboard.rs`, `src/mouse.rs` | `tests/win32_compat_unit.cpp` |
| G12, G13 | `port/ui_fonts.cpp`, `core/text.cpp` | `tests/ui_fonts_unit.cpp`, `tests/text_unit.cpp` |

Not mapped here because it was not checked: G8 (`gamewindow.h` is shared, but no Linux file implements `FindWindow`).
- **Windows type-check, 12-20:** `cargo check --target x86_64-pc-windows-msvc` on `cli/` (and with `--tests`) passes on this Linux machine with the Windows standard library added through rustup: the module split in `window.rs`, `main.rs`, `runtime.rs`, `update.rs` and the Linux stubs compile for Windows. Two warnings (the deprecated `fetch_update` at `window.rs` 1657 and 2799) come from release 0.3.5, not from this work. This is a type-check only: nothing was linked or run, and `client/*` (MSVC C++) was not checked. Windows CI and a run of the launcher on Windows are still the proof.
- **One crash, understood as far as the log goes (12-20, 16:58):** the game died once with SIGSEGV at `0x1450B420D` (the title's own program image) touching `0x3FFFE`, on the title thread, with our step `mouse` the last one the client logged; the stack has no frame in `libvimp_mod.so` or the helper, and the game's own handler then aborted. It never came back in the dozen or so runs since, including long sessions on the public server. Treated as a game or PengVIn crash, not a gap of ours; the crash log stays on. Not ruled out: a bad value from an earlier mouse step damaging something the title used later.
- **`vimp status`** (12-20) now reports the client's real `vimp.ini` (`Runtime::client_ini`) instead of `mods/vimp.ini`.

### Waiting on others (12-20)

- **PengVIn: typed text for digits, punctuation and AltGr on a non-US layout** (G11). `char_for` in its `crates/pengvin-win32/src/window.rs` is a fixed US table for every non-letter key. Seen wrong on a UK layout: `#` gives `\`, Shift+`'` gives `"` (should be `@`), Shift+`3` gives `#` (should be `£`). Decision: wait, no workaround here. After a PengVIn change, re-run the probe (`a`, `A`, `#`, Shift+`'`, Shift+`3`, AltGr+4, AltGr+E).
- **The `xone` driver** for the PDP Rematch controller (a newer one is needed; outside our code).
- **The team's speedometer resource** could use velocity along the heading (their repo, not changed).


## Gaps after merging develop, 12-23

New upstream features that the Linux client answers with "unsupported" or does not do yet. None has been ported or tried
in the game.

- Page textures (`page_texture.cpp`, stubbed in `vimp-mod/port/unavailable.cpp`).
- Discord activity set by scripts (`discord_presence.h`): the Linux launcher makes no mailbox.
- Movement taps shorter than a frame (`nuisurf::sampleMovement`): held keys work as before.

Tried in the game on this merge, local server: spawning and driving cars, getting in and out, a pistol, the big map,
the pause-menu map, blips and tooltips, F2 and F8. The freeze at join (freeroam ending a game script) still happens.

Ported 12-23 and tried once each on a local server:

- Vehicle tuning: reading, fitting (4 of 5 slots took the part; one did not, cause unknown) and publishing to the
  server. Restore answered but was not read back. No second player.
- 3D interaction prompts and list menu: adding a list item and hiding by name (a name no prompt has). Setting a
  label or an input was not tried.

Creating vehicles, peds and objects: the script program our fiber runs in may lack the create task type (7 of 18
joins for vehicles). The create is then made and watched in another program's turn. Before the fix those sessions
could not create a vehicle. Vehicles, peds and objects were created through the other turn in game (objects in a test
build that also skipped the client's model wait, VI-MP/VI-MP#642).

The action pool has more slots than it has memory behind it; the walk skips the unreadable ones. Not checked on
Windows.
