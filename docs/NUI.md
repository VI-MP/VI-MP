# Resource pages (NUI)

VI:MP shows a resource's `ui_page` with FiveM's NUI functions, so a resource can bring its own HTML menu or HUD.

The trainer (`vimp-trainer`, an F1 menu for vehicles, teleports, weapons and the server's time and weather) is a
resource of its own, kept and shipped apart from VI:MP: it is not in this repository, the example `server.cfg` or the
release. A server adds it like any resource (copy it into `resources` and `ensure vimp-trainer`).

The player's own pages from resources.vimp.app (kind `page`, no Lua) are shown by the same window, sandboxed apart
from the resources' pages: see RESOURCES.md, "Your own pages and theme".

## How resource pages work

FiveM draws every resource's `ui_page` with a Chromium inside the game. VI:MP uses the WebView2 that Windows already
has, in a window of its own over the game (decision of 2026-12-10, see FIVEM-COMPAT.md section 7):

1. The server sends a resource's client files, and its `ui_page` path as one more file (`__vimp_ui_page`). An older
   client keeps that as a file nobody reads.
2. When such a resource starts, vimp.asi (`client/nui.cpp`) starts `vimp.exe nui` once: the `vimp.exe` that started
   the game says where it is (`VIMP_NUI_HOST`; `nui_host` in `vimp.ini` also works). It listens on a free local
   port and hands it over with the game's window.
3. `vimp nui` (`cli/src/nui.rs`) opens a borderless, transparent, topmost window over the game's client area,
   which it follows at ~30 Hz. The window has no owner (issue #83): owned by the game's window from another
   process, it tied the two programs' input together and the game could hang as "not responding". It is shown only
   while the game is the program in use (not minimized, and the game or a focused page is the foreground window),
   hidden on alt-tab to anything else, and raised back to the top only when another program's topmost window
   covers it. Each change is logged (`window shown: ...` / `window hidden: ...`). Each resource's page runs as a
   cross-origin iframe of one root page (`http://nui.localhost/`), served from memory at its own FiveM-compatible origin
   `https://cfx-nui-<resource>/<file>` via WebView2's `WebResourceRequested` interceptor (with `http://nui.localhost/<resource>/<file>`
   kept as a fallback). This gives each resource isolated `localStorage`/`sessionStorage`/`IndexedDB`,
   root-relative paths (`/assets/...`), HTTP Range requests (`206 Partial Content`) for `<audio>`/`<video>`,
   and prevents one resource from touching the root page or another resource's DOM. `nui://<resource>/<file>`
   URLs are rewritten to `https://cfx-nui-<resource>/<file>` in HTML, CSS, and at runtime by the shim.
4. Into every HTML file goes a small script right after `<head ...>` (never before `<!DOCTYPE html>`):
   `GetParentResourceName()`, `invokeNative('openUrl', url)`, `nui://` URL rewriting, rate-limited JS error
   forwarding to the client log, and `fetch`/`XMLHttpRequest` (also jQuery's `$.post`) callback interception for
   `https://<resource>/<name>` (any method) and `https://cfx-nui-<resource>/<name>` (non-`GET`/`HEAD`/`OPTIONS`).
   `XMLHttpRequest` honors `responseType` (`json`, `text`, `arraybuffer`, `blob`). Calls go over verified
   `postMessage` to the root page, which assigns collision-free IDs and forwards JSON IPC to `vimp nui` and the
   game. The answer comes back as the response body (JSON).
5. `SendNUIMessage(table)` encodes a Lua table as JSON and `SendNuiMessage(jsonString)` sends a raw JSON string
   directly (or encodes a table). Messages reach the page as a `message` event (`window.addEventListener('message')`).
   Messages sent before the page loads wait for it.
6. While no page has the focus the window lets the mouse through and never takes the keyboard. `SetNuiFocus(true,
   true)` brings it to the front (vimp.asi allows it to take the foreground) and gives the page both; the game does
   not get keys meanwhile, and key mappings (`RegisterKeyMapping`) wait. `SetNuiFocus(false, false)` gives the game
   the foreground back.
7. `SetNuiFocusKeepInput(true)`: with cursor-only focus (`SetNuiFocus(false, true)`), the NUI window takes mouse
   clicks using `WS_EX_NOACTIVATE` without stealing foreground keyboard focus from the game. With keyboard focus
   (`SetNuiFocus(true, ...)`), `vimp nui` takes foreground for typing while `RegisterKeyMapping` and voice PTT
   remain active. `GetNuiCursorPosition()` returns client-area pixel coordinates and `SetCursorLocation(x, y)`
   moves the cursor within normalized `[0..1]` bounds while the game or NUI window is in front.
8. `RegisterNuiCallback` is aliased to `RegisterNUICallback`, and `RegisterNuiCallbackType(name)` dispatches
   `__cfx_nui:<name>` local events. Callback errors are caught with `xpcall`, logged, and answered with `{}` so
   pending page promises never hang.

The frames on the socket are `u32 length`, then `u8 kind` and its fields (each `u32 length` and bytes):

| Kind | Way | Fields |
|---|---|---|
| 1 file | to the window | resource, path, bytes |
| 2 page | to the window | resource, ui_page path |
| 3 drop | to the window | resource |
| 4 message | to the window | resource, JSON |
| 5 focus | to the window | resource, keyboard `1`/`0`, cursor `1`/`0`, optional keepInput `1`/`0` |
| 6 reply | to the window | call id, text |
| 10 call | to the game | resource, callback name, body, call id |
| 11 hello | to the game | (none) |
| 13 log | to the game | resource, message (JS errors, rate-limited, max 512 chars) |
| 14 devtools | to the window | (none; opens WebView2 DevTools from the F8 console command `nui_devtools`) |
| 15 surface | to the game | in-game mode only: picture section, width, height, frame event, input section, input event |
| 16 surface off | to the window | in-game mode only: vimp.asi cannot show the pictures; back to the window over the game (none) |
| 17 sheet | to the window | in-game mode only, world anchors: resource, path (empty: none any more), width, height (CSS pixels) |
| 18 layout | to the game | in-game mode only: picture width, height, shown width, height, page scale, then per sheet: resource, x, y, width, height (pixels). Sent before a picture of that size |

### Links out of a page

A page cannot open a browser window of its own. `window.open(url)`, a link with `target="_blank"`, or
`window.invokeNative('openUrl', url)` hands the address to Windows instead (as the launcher's links do), so a
Discord invite opens the Discord app, or the default browser if Discord is not installed:

```js
window.open('https://discord.gg/your-invite'); // the Discord app, or the browser
```

- Only `https:`, `http:` and `discord:` addresses go out (no spaces or quotes, at most 2048 characters); `file:`,
  `ms-settings:` and every other scheme are dropped. At most one address a second.
- A page that tries to navigate the whole window away (`target="_top"`, `top.location = ...`) is stopped, and an
  allowed address goes to Windows the same way. A plain link inside a page's own iframe is not caught: use
  `window.open` or `target="_blank"`.
- The player's own pages are sandboxed without popups, so they cannot open links.

Limits, for now:

- The window mode does not work with the game in exclusive fullscreen (a window cannot be drawn over it). Larp's
  windowed and borderless modes are fine. The in-game mode below draws the pages into the game's own frame, which
  exclusive fullscreen shows.
- No DUI (pages drawn on textures in the world) and no loading screens (`SendLoadingScreenMessage`).
- With `SetNuiFocus(true, ...)` + `SetNuiFocusKeepInput(true)`, Windows delivers raw keyboard events to only one
  foreground window at a time; `RegisterKeyMapping` and voice PTT keep working, while full raw movement requires
  cursor-only focus (`SetNuiFocus(false, true)`).
- A page that holds the focus also covers the game's own cursor; the mouse is the page's until it lets go.

## In-game mode (always on)

The pages are drawn into the game's own frame, FiveM-style, instead of in a
window over it, and the game keeps the foreground the whole time: no hitch when a page takes or gives back the keyboard, and every
key reaches the page from the game's own message queue (nothing is polled). There is no switch: the window mode above
is what it falls back to. Resources change nothing: `SetNuiFocus`, `SetNuiFocusKeepInput`, `GetNuiCursorPosition` and
`SetCursorLocation` keep their meaning.

WebView2 cannot render off-screen the way CEF's OSR does, so:

1. vimp.asi starts `vimp nui ... --surface`. The helper keeps its WebView2 window off every monitor, never active,
   with Chromium's occlusion throttling off (an off-screen window would otherwise stop drawing), at the scale of the
   game's monitor (`cli/src/nui_surface.rs`).
2. It captures that window with Windows.Graphics.Capture (a D3D11 texture per new picture; nothing when the page
   does not change; at most one each 4 ms, so a page's animation keeps up with the game instead of Windows' default
   of about 60 a second), copies it into a shared section of three slots (`Local\vimp-nui-surface-<pid>-<n>`, a new
   one per size) and announces it with frame 15. The slots are a lock-free triple buffer: the game always takes a
   whole, newest picture, with the rectangle that changed since the one it holds.
3. vimp.asi draws it into the game's frame (`client/nui_frame.cpp`). Neither
   ViceHook (its `drawImage` is a layered Direct2D window of its own) nor GTA VI's natives (no `DRAW_SPRITE`, no
   runtime texture dictionary) can put a picture inside the game's frame, so vimp.asi hooks the game's Direct3D 12
   swap chain the way FiveM's and ReShade's overlays do: the vtable slots of `IDXGISwapChain::Present` / `Present1`,
   `ResizeBuffers` / `ResizeBuffers1` and `SetColorSpace1`, and `ID3D12CommandQueue::ExecuteCommandLists` (to learn
   the game's queue), read from a swap chain and a queue of its own made on a hidden window and released at once. At
   each Present of the swap chain on the game's window it records one command list on the game's queue: the
   rectangle of the picture that changed goes into a texture of its own through an upload buffer (only that
   rectangle, copied straight from the slot), then a quad draws the texture over the back buffer with premultiplied
   alpha (`ONE` / `INV_SRC_ALPHA`), and the page's cursor when VI:MP draws it. Shaders are compiled into vimp.asi
   (`client/nui_frame.hlsl`, `nui_frame_shaders.h`). The render thread never waits for the helper and waits at most
   100 ms for the GPU (then that frame goes without the page); back buffer sizes, a new swap chain and a resize are
   followed. 8-bit and 10-bit SDR back buffers are drawn as they are, FP16 (scRGB) gets the page linearised; an HDR10
   output is not drawn on (the overlay is used).
   When the frame drawing falls back, `client/nui_surface.cpp` shows the picture with
   `UpdateLayeredWindowIndirect` in a layered, click-through, never-activated window on the game's client area, kept
   right above the game in the window order (as ViceHook's overlay keeps itself), straight from the slot (a DIB
   section on the shared section: no copy) and only the changed rectangle, from a thread of its own woken by the
   helper's frame event.
4. Input: a `WH_GETMESSAGE` hook on the game window's thread takes the messages a page with the focus should get
   out of the game's queue: keys and characters while it has the keyboard (the hook runs `TranslateMessage`, so dead
   keys and the keyboard layout work), mouse messages while it has the cursor. They go into a second shared section
   (`Local\vimp-nui-input-<pid>`, a ring) and the helper gives them to the page with the DevTools protocol
   (`Input.dispatchKeyEvent` / `Input.dispatchMouseEvent`, with `Emulation.setFocusEmulationEnabled` so the page
   acts focused). While a page has the keyboard without `SetNuiFocusKeepInput`, the game's own keys are blocked
   every frame (as `SetGameKeyboardBlocked`), key mappings and voice PTT wait, and the chat, console and settings
   menu ignore keys; raw mouse input (`WM_INPUT`) is held back from the game while a page has the cursor.
5. The cursor: while the game shows Windows' cursor, it is the page's. While the game hides it (it
   steers the camera), VI:MP draws an arrow of its own that the raw mouse moves: in the game's frame with the
   pages, or in a small layered window in the overlay. A game that reads the mouse on a thread of its own (SDL 3, as
   larp does) leaves its window without `WM_INPUT`: the steps then come from a low-level mouse hook, set only while
   VI:MP's own cursor is the page's.

Falling back, frame -> overlay -> window, never back up within a session, each step with one line in vimp.log
saying why. The frame drawing gives way to the overlay window when:

- the game has not loaded Direct3D 12 (`d3d12.dll`, `dxgi.dll`), or the probe swap chain / queue cannot be made or
  their vtables cannot be written;
- the game's swap chain is not Direct3D 12 or not flip-model, its queue is not found in 600 frames, a Direct3D call
  of ours fails, the back buffer has a format we do not draw on or the output is HDR10;
- a page wants showing and no Present of the game was ready for us for 5 s (a swap chain of a kind the hook does not
  see);
- the device is removed, or anything of ours throws (an access violation included) while drawing: caught on the
  render thread, the hooks then pass everything through;
- the last session that tried it never confirmed it: before hooking, vimp.asi leaves `vimp-nui-frame-trial.txt`
  beside itself and deletes it after 600 frames drawn with a page (or when it gives up cleanly). If the game crashed,
  froze or was killed before that, the file is still there at the next start and the pages go to the overlay
  window until it is deleted (vimp.log says so).

The vtables are put back when it gives way and when vimp.asi unloads. The in-game mode gives way to the window mode
for the rest of the session whenever a step of its own fails:

- the capture cannot start, or gives no picture within 10 s of a page being shown: the helper goes back to the
  window over the game; vimp.asi has not heard frame 15, so it is still in the window mode too;
- vimp.asi cannot open a section or the frame event's picture, make its window or bitmaps, start its thread or hook
  the game window's thread: its thread removes the hook and ends, vimp.asi sends frame 16 and the focus held again,
  and the helper shows its window over the game as in the window mode;
- an older vimp.exe never sends frame 15, and an older vimp.asi never asks for `--surface`.

If the helper ends, the pages end with it, as in the window mode (the hook stays but routes nothing).

Where it shows:

- Windowed and borderless windowed (the usual "fullscreen" of a modern game): yes, on whichever monitor the game
  is, following it when it moves or changes size, at that monitor's scale.
- **Exclusive fullscreen: yes in the frame drawing**: the pages are part of the game's own picture. Larp and
  VIctory present borderless anyway, so this matters for a layer or a setting that does not.
- **Recordings, OBS Game Capture, Discord / NVIDIA capture: they see the pages in the frame drawing** (the overlay
  window is only seen by a display or window capture).
- In the overlay (the fallback): exclusive fullscreen shows nothing (a layered window over a
  game in exclusive fullscreen is not drawn), while a page with the focus still takes its input; the window mode
  has the same limit. Play borderless then.
- Alt+Tab: in the frame the pages simply stay in the game's picture. In the overlay they stay right above the game
  in the window order, under the program in front, and VI:MP's own cursor is hidden while another program is in
  front.

Not tried in a game yet: whether larp lets raw mouse input be held back this way (if the camera still turns under a
menu, a resource can disable the look controls itself; a game that reads raw input with `GetRawInputBuffer` is not
held back), whether Windows.Graphics.Capture gives pictures of a window kept off every monitor on every driver
(the 10 s fallback covers it if not), and how the capture's cost (one GPU-to-CPU copy and compare per change, in
the helper, and one `UpdateLayeredWindow` of the changed rectangle in the game) feels on a busy HUD. It assumes a
game that is DPI-aware (its client area in real pixels).

Not checked anywhere, as nobody can run the game here (vimp.asi is not even built without the ViceHook SDK): that
larp's and VIctory's output is a DXGI flip-model swap chain on Direct3D 12 at all (nothing in ViceHook or VI:MP
touched the renderer before); that making a probe device and swap chain in the game's process does not upset the
layer (one that hooks DXGI's factory for its own swap chain sees ours too); that the game's queue is found (the
three ways are in `nui_frame.h`); how it behaves with frame generation (DLSS FG presents frames of its own, from
its own thread; such frames may go without the page); HDR (a 10-bit swap chain whose `SetColorSpace1` happened
before the hook is taken for SDR; the pages would look washed out); and how it lives next
to other Present hooks (RTSS, Steam, Discord, NVIDIA overlays: hooks by inline patch keep working with a vtable hook
and the other way round). Every one of these ends, at worst, in the overlay window with a line in vimp.log, except
a crash or a hang inside the driver, which the trial file turns into the overlay at the next start.

## World anchors: UI pinned to places and entities

A name tag placed by the page trails the camera: the script works out where it is, sends a message, the page moves it
in a frame of its own, and the picture is captured and copied. Each step waits for the next one's turn, so the
tag shows where the camera was some frames ago, however fast each step is. With world anchors the page draws the tag
**once**, at a fixed place, and vimp.asi draws that piece of the page's picture where it belongs in every frame of the
game. Only a change of what the tag shows goes through the page.

```lua
-- client.lua; sheet.html is listed in fxmanifest.lua's files, next to the resource's normal ui_page
if SetNuiAnchor then                                   -- an older client does not have it
    SetNuiAnchorSheet('ui/sheet.html', 800, 200)       -- CSS pixels
    SetNuiAnchor('shop', {
        pos = vector3(100.0, 200.0, 11.0),
        sprite = { x = 0, y = 0, w = 220, h = 60 },    -- the piece of the sheet
        maxDistance = 25.0, fadeFrom = 20.0,
    })
end

-- each frame, for a script that can also do it the old way
local ready, width, height = GetNuiAnchorView()
if not ready then --[[ place it with GetScreenCoordFromWorldCoord and SendNUIMessage, as before ]] end
```

The **sheet** is a second page of the resource, loaded beside its `ui_page` (which it needs, even an empty one). It is
never on the screen itself. It has a transparent background, gets the same `SendNUIMessage` messages, can call
callbacks with `fetch`, and never gets input. Its width is at most the screen's and the sheets of all resources
together are at most as tall as the screen (one that does not fit is left out, and `ready` stays false). Every pixel of it makes
the picture that is captured and copied bigger, so keep it as small as what is drawn on it, and still: something that
moves all the time on the sheet costs as much as it does on a page. Leave a pixel or two between its pieces. Place them with
CSS, or with sizes the script sends: `window.innerWidth` can still be 0 when the sheet's own script first runs, with no
`resize` event after.

`SetNuiAnchor(id, options)` makes an anchor or replaces the one with that `id`; it returns `true`, or `false` and why.
Call it again only when something changes, not every frame.

| Option | Default | |
|---|---|---|
| `pos` | | a place: `vector3`, `{ x =, y =, z = }` or `{ x, y, z }`. Or: |
| `entity` | | an entity's handle; the anchor follows it and is not drawn while it does not exist here |
| `offset` | `0, 0, 0` | with `entity`: added to its position, along the world's axes |
| `relative` | `false` | `offset` turns with the entity (x right, y forward, z up) |
| `bone` | | a ped's bone id: `offset` is added to the bone's position |
| `sprite` | | `{ x =, y =, w =, h = }` or `{ x, y, w, h }`: CSS pixels of the sheet; cut to the sheet |
| `pivot` | `{ 0.5, 1.0 }` | the point of the piece put on the place, 0..1 of it (the middle of its bottom edge) |
| `maxDistance` | `50.0` | metres from the player's ped, at most 1000; further away it is not drawn |
| `fadeFrom` | none | from this distance to `maxDistance` it fades out |
| `scaleNear`, `scaleFar` | `1.0` | its size at 0 m and at `maxDistance`, up to 4; in between, in between |
| `opacity` | `1.0` | 0..1 |
| `offscreen` | `'hide'` | `'edge'`: in front of the camera but outside the picture, it stays at the edge. Behind the camera it is never drawn |

`RemoveNuiAnchor(id)` takes one away, `RemoveNuiAnchor()` all of the resource's; a resource that stops loses its
anchors and its sheet. At most 128 anchors a resource; the nearest 256 of all resources are drawn in a frame, near ones over
far ones, all of them under the pages. They are not hidden behind walls (a script that wants that tests the line of
sight and sets `opacity` or removes the anchor), and a click goes to the page, not to a sprite.

How it works: the helper makes its window taller than the game's and puts the sheets in the strip below what the
screen shows (`cli/src/nui_sheets.rs`), and tells vimp.asi where (frame 18). Every script tick, after the scripts, vimp.asi works out each
anchor's place with the same projection as `GetScreenCoordFromWorldCoord` (`client/nui_anchor.h`) and hands the list to the
render thread, which draws the pieces from the texture it already has, then the pages. Nothing is done while no resource has
a sheet and an anchor. They need the frame drawing: in the overlay window and in the window mode `ready` is false.

Not tried in a game: the chain from a Lua script to the pixels was checked with a software Direct3D device and a
made-up camera, where each sprite was at the place of the same frame's camera. In the game the projection uses the
camera the game last rendered, as `GetScreenCoordFromWorldCoord` does, so an anchor may still be a frame off the
picture it is drawn on.

## Functions added with it

Added for the first menu built on NUI (a trainer), and open to any resource:

| Function | Notes |
|---|---|
| `SendNUIMessage`, `SendNuiMessage`, `RegisterNUICallback`, `RegisterNuiCallback`, `RegisterNuiCallbackType`, `SetNuiFocus`, `SetNuiFocusKeepInput`, `IsNuiFocused`, `IsNuiFocusKeepingInput`, `GetNuiCursorPosition`, `SetCursorLocation`, `GetParentResourceName`, `invokeNative('openUrl', url)` | See NUI above |
| `CreateVehicle(model, x, y, z, heading)` | GTA VI makes vehicles over a few frames: the script's thread waits (call it from a thread or a callback). Returns 0 if the game would not make it |
| `DeleteEntity`, `DeleteVehicle` | The native takes a pointer; this hides it, as FiveM does |
| `GetGroundZFor_3dCoord(x, y, z)` | Returns `found, z`, as in FiveM |
| `GetVehiclePedIsIn(ped, last)` | On top of `GET_VEHICLE_PED_IS_USING` |
| `GetEntityModel(e)` | The whole 64-bit key (the plain native keeps 32 bits) |
| `SetPlayerModel(player, model)` | GTA VI's own `SET_PLAYER_MODEL` does nothing in free roam. The client makes a ped of `model` (64-bit key: `"0x"` + 16 hex digits) where the player stands and moves the player's control into it; the body the game gave is kept hidden and comes back when its own model is asked for. Takes a few frames; on foot only. Returns true once asked. `GetPlayerModelChangeState()`: 0 none asked yet, 1 being made, 2 done, -1 the last one failed (the client log says why) |
| `GiveWeaponToPed(ped, weapon, ammo)` | GTA VI keeps weapons as inventory items: `weapon` is the item's hash (joaat of its `WEAPONSPEC_*` name, or that name), not a GTA V weapon hash. Only the player's own ped; needs `weapon_give=1` (the default). Returns `true`, or `false` and why |
| `SetPlayerOutfit(items)`, `GetPlayerOutfit()` | What the player's own ped wears, as items of the game's item database (clothes, hair, beards). `SetPlayerOutfit({0x..., ...})` puts the whole list on (at most 64 item hashes; the rest comes off) and returns true, or false and why. `GetPlayerOutfit()` returns `{ { hash, variant, category }, ... }` as last read. The others see the change as any change of clothes. Compile-checked, not yet tried in a game. |

Natives GTA VI does not have, so resources must do without: `SetPedArmour` (no armour), ammo by weapon, `NetworkOverrideClockTime` (keep the clock on the server and set it in each game).
