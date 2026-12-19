# Engine addresses

Some things VI:MP wants from the game have no script native. For those we call the game's own functions and read
its own objects at fixed addresses, the way a native is called by its hash. This file is the list: every address
VI:MP depends on, what it is, how it is checked, and where it came from. Nothing in `client/` may use an address
that is not listed here. (Still to be moved in: the addresses of `client/native_prompts.cpp`, `client/pending.h`
and `client/pendingguard.h`, which carry their own notes today.)

- **Build:** Xbox Series `game_scarlett_master.exe` 1.0.2.1. PE timestamp `0x6AF783D4` (1794606036, the number in
  ViceHook's `natives-1794606036.json`), `SizeOfImage` `0x0B06D000`, preferred base `0x140000000`.
- **RVA:** every address below is relative to the image base of the running game (`GetModuleHandle(nullptr)`).
- **Status column:** *source* = taken from the project named, not yet run by us; *seen* = VI:MP ran it in the game
  (say in which version).

## Rules for using an address

1. **Check before the first call.** A function is used only if the bytes at its RVA equal its signature below, and
   the build's PE timestamp is the one above. A global is used only through an object whose vtable is the one
   listed (where there is one), and every pointer read from it is checked for null first.
2. **One failed check turns the feature off**, with one line in `vimp.log` naming the address, and the feature's
   fallback takes over (for name tags: the overlay tags of `client/ui.h`). No scan for "something similar": most
   signatures hold rip-relative offsets, so they only match this build anyway.
3. **A new build** means finding each address again and adding a column, not editing the old one.
4. Calls into the UI hold the lock the game holds for the same work (named per section). VIper makes them from
   a hook in the game's input job; whether our script thread is as safe is the first thing to confirm in the game.

## Scaleform: a movie of our own in the game's UI

Not used by the client any more: the name tags drawn this way (`native_tags`, a test that stayed off) were removed
with their code (`client/gfx.h`). The addresses stay here for whoever tries it again; git history has the code.

Shows an AS3 SWF/GFX that VI:MP carries as one more movie of the game's interface: the game advances and draws it
every frame inside its own picture (so it is in screenshots, recordings and under the game's post effects that
apply to the HUD). We only call into its ActionScript when something changes.

Source: [VIper](https://github.com/viper-community/viper) (GPL-3.0), `crates/viper-layout/src/game.rs` and
`crates/viper-rt/src/ui.rs`, commit 562e79b; used for name tags by
[ReVIved-MP](https://github.com/ReVIvedMP/ReVIved-MP) (GPL-3.0-or-later), `client/src/game/dedicated.rs`, commit
60ea182. VIper's patcher checks every signature against the executable; ReVIved-MP runs this path in the game on
1.0.2.1 under larp. Status of all rows: *source*.

### Functions

| Name | RVA | Signature and notes | First bytes |
|---|---|---|---|
| `GFX_CREATE_MOVIE` | `0x05A99D30` | `MovieDef* (LoaderImpl*, u32 flags, const char* url)`; takes `memory:$<ptr>,<len>,0:<name>` URLs (uncompressed SWF/GFX) | `4D 85 C0 74 1D 41 80 38 00 74 17 48 85 C9 74 12 89 D0 4C 89 C2 0D 01 00` |
| `MEMORY_URL` | `0x014E7EB0` | `char* (char* out, u32 size, const void* data, i32 len, u8 0, const char* name)`; formats that URL | `41 57 41 56 56 57 55 53 48 83 EC 38 4C 8B BC 24 98 00 00 00 40 8A AC 24` |
| `SCALEFORM_STORE_ADD_SLOT` | `0x0198D1D0` | `u32* (store, u32* outSlot, u32 nameHash, u64 0)`; breaks into the debugger if the store is full | `56 57 53 48 83 EC 20 4C 89 CE 48 89 D7 48 89 CB E8 2B 00 00 00 8B 17 48` |
| `SCALEFORM_STORE_ENTRY` | `0x0003B530` | `Entry* (store, u32 slot)`; the MovieDef goes at `entry + 8` | `81 E2 FF FF 3F 00 41 B8 FF FF FF FF 48 8B 41 60 81 FA FF FF 3F 00 44 0F` |
| `HASH32_NS` | `0x04FC1290` | `u32 (u32 namespace, const char*)`; movie names use namespace 1 | `41 57 41 56 41 55 41 54 56 57 55 53 48 83 EC 68 C5 F9 7F 74 24 50 49 89` |
| `GAME_ALLOC` | `0x04F97130` | `void* (usize size)`, 16-aligned | `BA 10 00 00 00 E9 36 50 E0 FF` |
| `GAME_FREE` | `0x04D9C130` | `void (void*)` | `E9 1B 00 00 00 CC` |
| `SF_MOVIE_VIEW_CTOR` | `0x0059D520` | `View* (View* mem, const {MovieRef*, 0}*, const ViewParams*)` | `56 57 53 48 83 EC 20 48 8D 05 D2 B3 FC 05 48 C7 41 08 FF FF FF FF C7 41` |
| `UI_SCENE_CTOR` | `0x01CBFCD0` | `void (Scene* mem, ctx, const u32* id, u8 kind)`; kind 2 = drawn by the layer passes | `41 56 56 57 53 48 83 EC 38 48 8D 05 F0 F8 64 04 48 C7 41 08 FF FF FF FF` |
| `UI_SCENE_SET_VIEW` | `0x0059CAB0` | `void (scene, view)` | `56 57 48 83 EC 28 48 89 91 28 13 00 00 48 85 D2 74 3D 48 8B 41 08 48 83` |
| `UI_SCENE_ADD` | `0x01B17990` | `bool (mgr, scene)`; added scenes are advanced every frame | `41 57 41 56 41 55 41 54 56 57 55 53 48 83 EC 58 C5 F9 7F 74 24 40 48 8D` |
| `UI_SCENE_FIND` | `0x05A35620` | `Scene* (mgr, u32 id)`; `mgr + 168` when there is none | `56 57 48 83 EC 28 48 89 CF 8B 49 08 41 89 D0 48 8B 77 10 48 89 F2 E8 E5` |
| `UI_SCENE_DESTROY` | `0x04042C90` | `void (u32 id)` | `56 48 83 EC 30 48 8B 35 04 7F 95 05 48 85 F6 75 06` |
| `MOVIE_COMPONENT_CTOR` | `0x019C36E0` | `Component* (Component* mem)`; the 208-byte object the game draws | `56 57 48 83 EC 28 48 89 CE E8 E2 00 00 00 48 8D 05 AB 18 7F 04 48 8D 0D` |
| `MOVIE_DRAW_REGISTER` | `0x0102D7C0` | `void (component, u8 0)`; adds it to the draw list (takes the list's lock) | `41 56 56 57 53 48 83 EC 38 48 89 CE 48 8D 0D B5 9E 4C 06 89 D3 E8 66 73` |
| `MOVIE_DRAW_UNREGISTER` | `0x0102D8E0` | `void (component)` | `56 57 48 83 EC 28 48 89 CE 48 8D 0D 98 9D 4C 06 E8 4B 72 FD FE 8B 3D B1` |
| `GFX_VALUE_RELEASE` | `0x00EAEC00` | `void (Value*, u64 data)`; drops the reference of a managed value read back | `56 57 48 83 EC 28 B8 8F 00 00 00 23 41 18 44 8D 40 F8 41 83 F8 03 0F 83` |
| `LOCK_ENTER` | `0x00004B40` | `void (lock)`; recursive lock | `41 57 41 56 56 57 55 53 48 83 EC 28 8B 69 1C 48 8B 19 65 48 8B 04 25 58` |
| `LOCK_LEAVE` | `0x04D9DAB0` | `void (lock)` | `48 8B 01 FF 49 10 75 2A 49 B8 00 00 00 00 FF FF FF FF 44 8D 48 FF 48 89` |
| `MOVIE_MGR_READ` | `0x0059D4A0` | `MovieMgr* ()`; `mov rax, [rip+X]; ret`, X = `MOVIE_MGR` (only for the game's own movies) | `48 8B 05 01 D7 3F 09 C3` |
| `MOVIE_VIEW_REQUEST` | `0x0059D4B0` | `View* (mgr, const ViewParams*)`; a view of one of the game's own movies (not needed for name tags) | `56 57 48 83 EC 38 48 89 D7 48 8D 54 24 28 49 89 F8 E8 7A 08 00 00 B9 00` |

### Globals and classes

| Name | RVA | What |
|---|---|---|
| `SCALEFORM_STORE` | `0x0AB42F70` | The movie store object (not a pointer). Checked: its first qword is `SCALEFORM_STORE_VTABLE`. |
| `SCALEFORM_STORE_VTABLE` | `0x065689A0` | Slot 29 (`+232`): `void ReleaseSlot(store, u32 slot)` = `0x04033A30`. |
| `UI_SCENE_MGR` | `0x0999ABA0` | Pointer to the UI scene manager; null until the game's UI is up. |
| `MOVIE_MGR` | `0x0999ABA8` | Pointer to the manager of the game's own movie views. |
| `AS3_ROOT_VTABLE` | `0x0663E450` | Class of a movie's ActionScript 3 root. Slots: `+392` SetVariable (`0x01BE5200`), `+400` GetVariable (`0x0124A7B0`), `+456` Invoke (`0x045F7ED0`). |
| `MOVIE_VIEW_VTABLE` | `0x06568900` | Class of a movie view. Slot 0: deleting destructor `(view, 1)` = `0x04039580`. |
| `MOVIE_COMPONENT_VTABLE` | `0x061B4FA0` | Class of a movie component (what the draw list holds). |
| `DRAW_LIST` | `0x074F76A8` | `{u32 capacity, u32 count, Component** items}`, sorted by draw order. |
| `DRAW_LIST_LOCK` | `0x074F7688` | Its recursive lock (`LOCK_ENTER` / `LOCK_LEAVE`). |

### Structures (offsets in bytes, decimal unless `0x`)

**Movie store** (`SCALEFORM_STORE`): `+8` u32 module base of its slots; `+0x58` u32 head of the free-slot list,
`0xFFFFFFFE` when full (never add a slot then: the game stops); `+184` loader, with the loader impl at `loader+8`
and its flags (u32) at `loader+24`. A slot id's index is its low 22 bits (`0x3FFFFF`). Store entry: `+8` MovieDef.
The pool has about a hundred slots and the game keeps most of them.

**Movie reference** (ours, 12 bytes, must outlive the view): `{u32 nameHash, u32 request, u32 6}`, with
`request = 0x50000000 | (moduleBase + slotIndex)`, which reads as "loaded" without streaming.

**View request** (52 bytes, 16-byte aligned: the constructor reads it with `vmovaps`): `+0` f32 pos[4] (zero),
`+16` f32 width, height, `+24` f32 width, height again, `+32` u32 name hash, `+36` u32 flags = `6 | 0x80`, `+40` 0,
`+44` 1, `+48` 1. Width and height are the game's UI resolution (below), not the window's.

**Movie view** (4352 bytes, from `GAME_ALLOC`): `+0xA0` f32 width, height asked for; `+0xB0` movie reference
pointer; `+192` movie, whose `+24` is the ActionScript root; `+208` u32 state, 1 once the movie ran its first
frame (ActionScript can only be called then).

**UI scene** (4944 bytes): `+4900` u32 layer (we use 10, the last of the game's overlay layers); `+0x1328` its
movie view. Kind 2 at construction.

**UI scene manager:** `+0x1C` u32 scene count; `+0x20` scene pointer array; `+168` the "no such scene" sentinel
`UI_SCENE_FIND` returns; `+5112` the context `UI_SCENE_CTOR` takes; `+0x1420` its recursive lock, held around every
ActionScript call. **UI resolution:** the largest `view+0xA0` size among the manager's scenes (3840 x 2160 on the
Series X path, whatever the window is).

**Movie component** (208 bytes): `+88` i32 draw order (the game's menus stay below about 1 000 012; ours
`0x40000000`); `+120` view; `+128` controller (0); `+184` char* name (the game's: "hud", "minimap", ...); `+200` u32
mode = 2; `+205..207` three flag bytes, 0.

**GFx value** (48 bytes): `+0` two qwords of all ones; `+16` object interface (0); `+24` u32 type; `+32` u64 data.
Types: 0 undefined, 1 null, 2 bool, 3 int, 4 uint, 5 number (f64 bits), 6 string (`const char*`); bit `0x40` =
holds a reference (release with `GFX_VALUE_RELEASE`; a managed string's data points at a node whose first field is
the text).

### Sequence

1. Wait for `UI_SCENE_MGR` non-null, a UI resolution, `store+0x58 != 0xFFFFFFFE`, a non-null loader, and no scene
   with our id (`UI_SCENE_FIND`). Every check that can refuse comes before a store slot is taken.
2. `MEMORY_URL` → `GFX_CREATE_MOVIE(loaderImpl, loaderFlags, url)` → MovieDef. The bytes stay alive: the game reads
   them in place.
3. `HASH32_NS(1, name)`; `SCALEFORM_STORE_ADD_SLOT`; `SCALEFORM_STORE_ENTRY`; write the MovieDef at `entry+8`.
4. Build the reference and the view request; `GAME_ALLOC(4352)`; `SF_MOVIE_VIEW_CTOR`.
5. `GAME_ALLOC(4944)`; `UI_SCENE_CTOR(scene, mgr+5112 ctx, &id, 2)`; layer 10; `UI_SCENE_SET_VIEW`; `UI_SCENE_ADD`.
6. When the view's state is 1: `GAME_ALLOC(208)`; `MOVIE_COMPONENT_CTOR`; fill view, mode, order;
   `MOVIE_DRAW_REGISTER(component, 0)`. Now it is on screen.
7. Calls: root = `*(*(view+192)+24)`, checked against `AS3_ROOT_VTABLE`; under the manager's lock,
   `Invoke(root, "root.fn", &result, args, n)` through vtable `+456`.
8. Unload, in steps at least a frame apart: unregister the component and `UI_SCENE_SET_VIEW(scene, 0)`; then
   `UI_SCENE_DESTROY(id)` and free the component; then the view's deleting destructor and the store's
   `ReleaseSlot`.

### Known traps (from the two projects)

- The AS3 root is sealed: every function the mod calls must be a declared field of the root class, or the
  movie's `main` throws and nothing is ever callable.
- The movie must be an uncompressed SWF with no `SetBackgroundColor` tag, carrying the GFx exporter tag (1000)
  and the `GFX` signature.
- A refused load must not keep its store slot: retries filled the store and the next load stopped the game.
- Tearing a movie down in one frame tripped the game's main-thread watchdog.
- Coordinates passed to the movie are in UI-resolution pixels.

## Camera: the frame the picture is drawn with

For projecting a world position to the screen from the camera's own axes, with no guess about which angle of
`GET_FINAL_RENDERED_CAM_ROT` is which (the calibration in `client/vimp.cpp`).

Source: ReVIved-MP, `client/src/game/real.rs` and `docs/findings/a66-player-camera.md`, commit 60ea182 (found
with memory snapshots on 1.0.2.1 under larp; checked there against a screenshot). Status: *source*.

| Name | RVA | What |
|---|---|---|
| `CAM_DOMINANT_DIRECTOR` | `0x098C14E8` | Pointer to the camera director that renders the frame. |
| `CAM_GAMEPLAY_DIRECTOR` | `0x099FECE8` | Pointer to the gameplay director (equal to the dominant one outside cutscenes). |

**Director frame:** `+0x20` right, `+0x30` forward, `+0x40` up (f32 x, y, z, stride 16); `+0x50` position, packed:
f32 x, y, z, then i16 sector x, y at `+0x5C`, `+0x5E` (world = local + 32 m x sector); `+0x70` f32 vertical field
of view in degrees (49.55 in gameplay); `+0x74` near, `+0x78` far clip (0.05, 800). A reading is refused unless
1 <= fov <= 170 and 0 < near < far. The game's picture is always 16:9.

## Licence note

The addresses, signatures and layouts of the Scaleform and camera sections were found by the VIper and ReVIved-MP
projects and are taken from their GPL-3.0 sources; VI:MP is GPL-3.0-or-later. Code ported from them is listed in
`THIRD_PARTY.md`, and each file that holds it says so at its top.

## Screen projection (a native, not an address)

`GET_SCREEN_COORD_FROM_WORLD_COORD` (`0x3374F13934AF2850`, handler at game+`0x3C0C570`) answers in build
1794606036: `BOOL (Vector3 world, float* x, float* y)`, the vector in two cells and one float in the low half
of each out cell. Seen in the game on 2026-12-15 through ViceHook's console: a point 5 m in front of the camera
gives `0.49997, 0.49931`; a point behind it gives false and `-1, -1`. `client/screenproj.h` uses it to place the
name tags and keeps the calibrated camera reading as the fallback.

`GET_HUD_SCREEN_POSITION_FROM_WORLD_POSITION` (`0x710EF4BD4C637E9D`, game+`0x44BE7A0`) has the same arguments and
returns an int: 0 on screen, 1 off screen, and off screen it gives the position held to the edge of the picture
(for arrows to players out of view). Not used yet.

## The full map and its fog (`client/mapreveal.h`, #120)

Off by default (`big_map_key=none`, `map_reveal=0` in `vimp.ini`); a server turns them on for everyone with
`set vimp_big_map_key M` and `set vimp_map_reveal 1` in `server.cfg`. The method was shared in the community
(2026-12-15); status *source*, not seen in a game by VI:MP yet. `mapreveal::checkBuild` checks the build and the first
bytes of each function below before any of them is used; a mismatch keeps both parts off with one `map:` line in
`vimp.log`. Every call and read is also inside an SEH guard that turns its part off on a fault.

| Name | RVA | Signature and notes | First bytes |
|---|---|---|---|
| `UI_APP_INIT` | `0x04EC8B40` | `void ()`; makes sure the UI app system is up (a jump stub) | `E9 1B 00 00 00 CC CC CC CC CC CC CC CC CC CC CC` |
| `IS_MAP_ACTIVE` | `0x04EC8A80` | `bool ()`; whether the "map" UI app is open | `48 83 EC 28 E8 B7 00 00 00 E8 C2 00 00 00 0F B7 50 28 48 8B 48 20 41 B8` |
| `UI_APP_PARAMS_INIT` | `0x02309DB0` | `void (params[32], u32)`; fills the launch parameters | `48 89 C8 C5 F8 57 C0 48 C7 41 10 00 00 00 00 C5 F8 11 01 89 51 18 C3` |
| `LAUNCH_UI_APP` | `0x023098C0` | `int (mgr, u32 app, u32 subApp, params*, bool closeExisting, bool direct)`; app `map` = `0x8646B488` | `56 57 53 48 83 EC 70 89 D0 8A 94 24 B0 00 00 00 8A 9C 24 B8 00 00 00 4D` |
| `CLOSE_UI_APP` | `0x02308A30` | `void (mgr, u32 app, bool, bool)` | `56 57 48 83 EC 38 44 89 C8 4C 8D 4C 24 34 48 89 CF 48 8D 4C 24 20 41 89` |
| `UI_APP_MANAGER` | `0x0999ABD8` | global (`.data`): the UIAppManager pointer; apps at `+0x20` (16-byte entries, hash first), count `u16` at `+0x28`. Checked non-null | — |
| `FOW_VOLUMES_CAP` | `0x0AB5D228` | global (`.data`): capacity of the loaded map-volume table, a power of two | — |
| `FOW_VOLUMES` | `0x0AB5D230` | global (`.data`): the table, 16-byte entries, the volume id at `+0` (0: empty); each id goes to native `0xD914996C71387FF6(id, 0x36548962)` after `_SET_MINIMAP_FOW_SHOULD_UPDATE` (`0x0815AC2C9CD55EF4`) | — |

## The story's missions and their icons (`client/freeroam.h`)

In freeroam the story's missions and the side characters' jobs are turned off, and the story's blips hidden.

Source: the blip pool and the blip's layout are VIper's (`viper-layout`, `game.rs`, GPL-3.0-or-later). The table of
places was found by VI:MP in the running game: the lookup was reached from the natives that read it, and its layout
confirmed by turning entries off. Status: *seen* (2026-12-18, 1.0.2.1 under VODKA, a 100 % save: 237 entries off,
the Story list left with "Explora Leónida" only, 12 blips hidden).

| Name | RVA | What |
|---|---|---|
| blip pool | `0x07BC6828` | Global pointer: storage, `+8` blip size (336), `+12` capacity (3300). Only the part in use is committed memory. |
| blip pool read | `0x00C1C166` | `48 8B 0D BB A6 FA 06`, a read of the pool. Checked, never called. |
| places, groups in the table | `0x09E25070` | u32, a power of two (512 seen). |
| places, groups | `0x09E25078` | Pointer. A group is `0xD10` bytes: 16 control bytes (top bit set: free), then 16 entries of `0xD0`. |
| places lookup | `0x02F04FE0` | Finds an entry by its name's hash. Its reads of the two globals are checked, `0x02F04FE9` `8B 15 81 00 F2 06` and `0x02F04FF6` `48 8B 05 7B 00 F2 06`; never called. |

**Entry:** `+0` name hash, `+0x10` category, `+0x18` flags; bit 0 is on. **Category:** `+0` name hash, `+8` parent.
`BD255B9F` holds the story's missions, `86E92294` the side characters' jobs. A blip's `+200` is its entry's hash.

**Check:** the signatures above; a sane size and capacity; reads under `__try`, and the blip storage only as far as
it is committed. A failed check leaves the missions (or the icons) where they are, with one line in `vimp.log`.

**Not known yet:** whether the game keeps a turned off entry in a save it writes while in freeroam.

## The game's pause menu and settings screen (`client/frontend.h`)

`ActivateFrontendMenu` launches two more UI apps through the same
`UI_APP_INIT`, `UI_APP_PARAMS_INIT` and `LAUNCH_UI_APP` as the map above, after the same build and first-bytes
check (`mapreveal::badSite`), inside an SEH guard that turns it off on a fault:

| App | Hash (joaat) | Opened for |
|---|---|---|
| `pause_menu` | `0x01C46AD2` | any menu but the two below |
| `settings_menu` | `0x72417E17` | `FE_MENU_VERSION_LANDING_MENU`, `FE_MENU_VERSION_LANDING_KEYMAPPING_MENU` |

## Body shape and size (`client/pedbody.h`)

For `SetPedBodyShape` and the functions beside it (`docs/CLIENT-API.md`): the values of a ped's body controls
(numbers of its rig that make a part bigger or smaller) and its size. Nothing in the script natives reads or sets
them.

Source: [Modmee Character Editor](https://github.com/Modmee/modmee-character-editor) (GPL-3.0-or-later),
`source/src/plugin.cpp`, commit a6634d8, which runs this on 1.0.2.1 on the story characters and on people of the
world. The chain to the controls and the setter come from Z-ROX (`bodyshape.rs`): credit **KLVS and Z-ROX**. Status: *checked* against the 1.0.2.1 exe by VI:MP (2026-12-17: the PE timestamp, the three
functions' first bytes and their call targets, the three globals in `.data`); not seen in a game by VI:MP yet.

| Name | RVA | Signature and notes | First bytes |
|---|---|---|---|
| `OBJECT_FROM_REF` | `0x00C51680` | `Entity* (const Entity*)`; the object of a script reference (`resolveEntity`) | `56 48 83 EC 20 E8 46 5C 7E FF 48 85 C0 74 1E 48` |
| `ENTITY_FROM_ID` | `0x04D9FA40` | `void* (u32 id)`; the component object of an entity's id (the u32 at the entity's `+0x9C`) | `48 83 EC 28 E8 17 00 00 00 48 85 C0 74 09 48 8B` |
| `SET_FLOAT_PARAM` | `0x04F95310` | `void (store, u32 control, f32 value)` | `41 57 41 56 41 55 41 54 56 57 55 53 48 83 EC 58` |
| `BODY_TYPE_3` | `0x0ABC3B18` | global u8: the part type that holds the rig's object | - |
| `BODY_TYPE_1` | `0x099A9FE8` | global u8: the part type of that object that holds the stores | - |
| `BODY_TYPE_2` | `0x0A95DF30` | global u8: which store holds the controls | - |

**An object's part of type t:** six u8 slots at `+0x18 + 6t`, the first one that is not `0x1E` counts; the part is the
pointer at `+0xA0 + 8 x slot`. **The store:** part `BODY_TYPE_3` of `ENTITY_FROM_ID(id)`, its `+8` an object; that
object's part `BODY_TYPE_1`, its `+0x18` the stores; their u8 at `+0xC0 + BODY_TYPE_2` is an index (`0xFF`: none) into
the pointers at `+0x10`. **In the store:** `+0x20` the list, `+0x50` u32 its length, `+0x68` the f32 values. A list
entry is 12 bytes: u32 id, u32 type (`0x2DEEFADD` for a body control), u16, u16 place among the values.

**The size** is "size - 1" in the spare slot of the second and of the third row of the ped's matrix (`+0x40`, so
`+0x5C` and `+0x6C`), both the same: 0 for most people, -0.058 for Lucia. The game copies it back from three more
matrices whenever it moves the ped: `+0x160` and `+0x1E0` of the object at the ped's `+0x28`, and `+0x50` of the one at
its `+0x38`.

**Check:** the PE timestamp and the first bytes of the three functions, once; one that fails keeps all of it off
(`unsupported`) with one `body shape:` line in `vimp.log`, and nothing is read or written. On each ped, every frame:
the reference still gives the same object with the same ped id (`id & 0x3E0000 == 0x60000`); part types and the store's
index below 22 (what fits between those tables and the next field); pointers aligned and in user space; the list at
most 50 000 long; the entry written still has its id and type; values finite. A matrix is only written where both
slots hold the same number within 0.3 and it stands within a metre of the ped's own. Reads and calls are inside an SEH
guard; a fault in a call turns it off for the session. When the plugin is unloaded the values go back without a call.

**Not known yet:** whether the game also writes these on the copies of other players when it dresses or moves them in
ways it does not do to the people of its world, and how much a size above about 1.1 bends their knees (the game
keeps the hips at one height whatever the size).

## The move a ped plays in a melee fight (`client/animsync.h`, punches)

There is no native that returns it, only `IS_PED_PERFORMING_MELEE_ACTION(ped, flags, hash)`, which compares it with a
hash it is given. VI:MP reads it the way that native's handler (`0x04BD1300`) and its worker (`0x04BE73C0`) do, and
sends it so the copy can be given the same move (`_SET_PED_MELEE_ACTION`). Source: our disassembly of the dump.
Status: *seen* (2026-12-17, by a test plugin outside VI:MP, on 1.0.2.1: 102 different hashes read during fights, all
in the game's table of 4,362 actions, and the native said yes to each one; between moves the task is gone and the
hash is 0). Not yet run by VI:MP itself.

| Name | RVA | Signature and notes | First bytes |
|---|---|---|---|
| ped tasks part | `0x04DA10F0` | `u64 (u32 pedId)`; the ped's id is the u32 at the ped's `+0x9C`. Also the ped guard's "tasks" lookup | `89 C8 25 00 00 3E 00 3D 00 00 06 00 75 3A 81 E1` |
| melee task finder | `0x052F0240` | `u64 (u64 taskManager)`; a stub: `mov edx, 0x8B; jmp` the task finder, so it returns the task of type `0x8B` (0: none) | `BA 8B 00 00 00 E9 F6 E7 C4 FF CC CC CC CC CC CC` |

Structures: the task manager is the u64 at the tasks part `+0x650`; the melee action is the u64 at the melee task
`+0x128`; its hash is the u32 at the action `+0x10`. The game's table of actions, which `_SET_PED_MELEE_ACTION` looks
a hash up in (not used by VI:MP): `[[0x0ABB6490] + 8]`, entries at `+0xA0`, a u16 count at `+0xA8`, 16 bytes each,
sorted by hash.

## The player's Interface settings (`client/gamehud.h`)

Used by the `vimp_game_*` convars (`docs/RESOURCES.md`, "A server with a HUD of its own"). No script native hides
these displays. The player's own Interface options (Settings > UI) do, so VI:MP sets them while the server asks
and gives the player's own back afterwards. It only changes them in memory, every frame while held, and writes a
byte only when it differs.

Source: the public decompilation [q8j-dev/gta-6-decompile](https://github.com/q8j-dev/gta-6-decompile) of the
1.0.2.1 executable, `frontend_140b83ec0.cpp`: the minimap reads its display mode from `+0x330` and is not drawn
when it is 2. The other offsets were found in the game: VI:MP logged every byte of the settings block that changed
while each Interface option was switched in the game's menu, one at a time, top to bottom. Status: *seen*
(2026-12-15, in the game on 1.0.2.1: every listed option but `+0x3F1` held Off together read Off in the menu
and the displays were gone; a written value applies at once).

| Name | RVA | What |
|---|---|---|
| profile holder | `0x0AAD3CE0` | Global pointer; `+8` is the object that owns the player's settings. |
| settings getter | `0x05073A10` | Slot 9 of that object's vtable; returns `this + 0x848`, the settings block. Checked, never called. |

**Settings:** `gamehud::kSettings` lists each option's offset in the block, its Off value and its pack. The
toggles are bytes, 1 On and 0 Off. Minimap `+0x330`, compass `+0x334`, GPS directions `+0x340`, in-world markers
`+0x348` and doors `+0x3F4` are u32 values from 0 to 2, 0 On; VI:MP writes their low byte. `+0x37C` is the master
switch of the progression notifications: off, the game greys out the options under it.

**Check:** the PE timestamp; the holder and the object not null; slot 9 of the object's vtable equal to
game+`0x05073A10`; every listed byte at most 3. A failed check or a fault turns the feature off for the session,
with one `gamehud:` line in `vimp.log`.

**Not known yet:** whether the game writes the held values into the player's saved profile (for example if they
save their settings while on such a server).

## DirectStorage: data the game reads as it starts (`client/vimp_dswap.cpp`)

Used for the `.dswap` files of a server's stream folders (docs/MAPS.md, "Data the game reads as it starts"). The game
asks for its DirectStorage factory through its import of DStorageGetFactory, which its layer binds itself: the
import table keeps no names and the layer exports no such function, so the slot is found by its RVA. The rest is
the DirectStorage interface the layer gives the game (the Xbox API), not a game address.

Source: VISE's vise-textures (MIT, https://github.com/letilav0/VISE, commit 67ddc83, `plugins/vise-textures/src/runtime.cpp`).
Status: *seen* (2026-12-19, VI:MP 0.3.5 with this change: the slot hooked 417 ms after load, the factory and the
queue hooked as the game made them, the `.dswap` block given at its read).

| Name | RVA | What |
|---|---|---|
| DStorageGetFactory import | `0x06793FB8` | The game's import slot. Its function is wrapped: the original is called, and its factory hooked on the first call. |

**Interface:** the factory's vtable slot 4 is OpenFile and slot 10 CreateQueue; a queue's vtable slot 3 is
EnqueueRequest (the game's queues share one vtable, so the first queue's is hooked). A request is `0x48` bytes:
options `+0x00` (the low byte its compression; `1 << 22` the memory source), destination `+0x08`, destination size
`+0x18`, source `+0x20` (the file object from OpenFile, or the bytes with the memory source), offset `+0x28`, source
size `+0x30`, intermediate size `+0x34`, name `+0x40`.

**Check:** the build's PE timestamp and `SizeOfImage`; the slot inside the image's import address table (its data
directory); the slot bound to readable code outside the image, the same function for 100 ms (the layer is done
binding) before it is written; the factory's and the queue's vtables readable and their slots code. A failed check:
one `stream: data:` line in `vimp_stream.log`, nothing hooked, the game keeps its own data. The game's own calls are
passed on as they are; only VI:MP's reads of a request are guarded. The first factory the game gets is taken as
DirectStorage's (its interface id is not checked).

