# Client Reference (API, Natives, NUI, Voice, Console & `vimp.ini`)

Complete reference for client-side Lua scripting, GTA VI natives, NUI web pages, voice chat, the F8 developer console, and `vimp.ini` settings in `vimp.asi`.

Interactive searchable reference for all client APIs and 6,829 GTA VI game natives: **[vimp.app/natives](https://vimp.app/natives)**.
For server-side scripting, events, console commands, and `server.cfg`, see [SERVER-API.md](SERVER-API.md) and [NATIVES.md](NATIVES.md).

## Contents

- [Client scripting runtime & security sandbox](#client-scripting-runtime--security-sandbox)
- [Calling GTA VI game natives](#calling-gta-vi-game-natives)
- [Client Lua API](#client-lua-api)
- [Native UI prompts (`UiPrompt*`)](#native-ui-prompts-uiprompt)
- [NUI resource web pages (WebView2)](#nui-resource-web-pages-webview2)
- [Voice chat (Mumble-compatible Opus)](#voice-chat-mumble-compatible-opus)
- [Input, key mappings & reserved keys](#input-key-mappings--reserved-keys)
- [Client events](#client-events)
- [Developer tools: F8 console, `resmon` & chat commands](#developer-tools-f8-console-resmon--chat-commands)
- [Client settings (`vimp.ini`)](#client-settings-vimpini)

---

## Client scripting runtime & security sandbox

Client scripts are downloaded from whichever server a player joins, so `vimp.asi` runs each resource in an isolated, sandboxed **CfxLua (Lua 5.4 + LuaGLM)** state:

- **Allowed standard libraries:** base, `coroutine`, `table`, `string`, `math`, `utf8`; `os` (`clock`, `date`, `time`, `difftime` only); `debug` (`traceback` only).
- **Blocked:** `io`, `package`, `require`, `dofile`, `loadfile`, `string.dump`, FFI, and binary Lua bytecode chunks (`load` enforces text mode `'t'`).
- **Path & name guards:** resource names must be 1–64 chars of `A-Z a-z 0-9 _ -` (no Windows device names); resource file paths must be relative `/`-separated with no `..`, `\`, or `:`.
- **Client KVP isolation:** `SetResourceKvp*` writes strictly inside the client data folder as `vimp-kvp-<resource>.txt`.
- **Opt-out switch:** setting `scripts=0` in `vimp.ini` disables downloading and running all server scripts.
- **Native call safety:** `Citizen.InvokeNative` only allows native IDs present in `client/natives_fivem.inc`; untyped (`any`) numeric arguments are truncated to 32 bits and rejected if they address committed process memory; strings are copied into a guarded 4 MB arena.

All shared APIs from [SERVER-API.md](SERVER-API.md) (`CreateThread`, `Wait`, `SetTimeout`, `ClearTimeout`, `promise.new`, `Citizen.Await`, `AddEventHandler`, `RemoveEventHandler`, `RegisterNetEvent`, `TriggerEvent`, `exports`, `GlobalState`, `Player`, `Entity`, `AddStateBagChangeHandler`, `GetConvar*`, `AddConvarChangeListener`, `RegisterCommand`, `ExecuteCommand`, `LoadResourceFile`, `GetCurrentResourceName`, `IsDuplicityVersion`, `IsVimp`, `GetGameName`, `GetGameTimer`, `GetHashKey`/`joaat`, `vector2/3/4`/`quat`, `msgpack`, `json`) are also available on the client.

---

## Calling GTA VI game natives

`vimp.asi` exposes **6,829** GTA VI natives (Xbox Series build `1.0.2.1`) via ViceHook:

```lua
local ped = PlayerPedId()
local pos = GetEntityCoords(ped, true, false) -- vector3 in meters
local heading = GetEntityHeading(ped)         -- degrees (0..360)
print(('pos=(%.2f, %.2f, %.2f) h=%.1f'):format(pos.x, pos.y, pos.z, heading))
```

- **Exact GTA VI signatures:** Named natives are exposed in FiveM PascalCase (`GET_ENTITY_COORDS` → `GetEntityCoords`), unnamed natives as `N_0x<16-hex-id>(...)`. GTA VI argument counts and semantics are kept as-is (no fake GTA V aliases).
- **Entity handles:** GTA VI's 128-bit entity GUIDs are translated transparently to integer handles (`0` = invalid).
- **Vectors:** Pass either a `vector3(x, y, z)`, `{x, y, z}`, or three floats `x, y, z`.
- **64-bit model & item keys:** Pass `'0x'` + 16 hex digits (e.g. `'0x32EDCFD0174003E8'`) or a 64-bit integer.
- **Direct invocation & pointers:**
  - `Citizen.InvokeNative(hash, ...)`
  - Output pointer markers (up to 8 per call; written values are returned as extra Lua results):
    `Citizen.PointerValueInt()`, `Citizen.PointerValueIntInitialized(v)`, `Citizen.PointerValueFloat()`, `Citizen.PointerValueFloatInitialized(v)`, `Citizen.PointerValueVector()`.
  - Untyped return markers: `Citizen.ResultAsString()`, `Citizen.ResultAsInteger()`, `Citizen.ResultAsFloat()`, `Citizen.ResultAsVector()`, `Citizen.ResultAsLong()`, `Citizen.ReturnResultAnyway()`.

See [NATIVES.md](NATIVES.md) or browse all 6,829 entries interactively at **[vimp.app/natives](https://vimp.app/natives)**.

---

## Client Lua API

### Network events (client -> server)

| Function | Arguments & units | Notes |
|---|---|---|
| `TriggerServerEvent(name, ...)` | `name: string`, `...: any` | Reliable network event to server (must be registered with `RegisterNetEvent` on server). |
| `TriggerServerEventInternal(name, payload, len)` | `name`, `payload: string`, `len: integer` (**bytes**) | Pre-packed msgpack payload. |
| `TriggerLatentServerEvent(name, bps, ...)` | `name`, `bps: integer` (**bytes/sec**, `0` = 25,000), `...: any` | Rate-limited chunked upload for large payloads. |
| `TriggerLatentServerEventInternal(name, payload, len, bps)` | `name`, `payload`, `len` (**bytes**), `bps` (**bytes/sec**) | Pre-packed latent upload. |

### Players & state

| Function | Arguments & units | Returns | Notes |
|---|---|---|---|
| `PlayerId()` | — | `integer` | Local player index (`GET_PLAYER_INDEX`). Remote players use `1000 + serverId`. |
| `PlayerPedId()` | — | `entity` | Local player's ped handle. |
| `LocalPlayer.state` | — | state bag | Shorthand for `Player(-1).state`. `LocalPlayer.state:set(k, v, true)` replicates to server (only your own `player:<id>` bag is accepted; a key over 128 bytes, a value over 4096 bytes packed, or more than 10 writes a second (burst 20) is dropped by the server). |
| `GetActivePlayers()` | — | `integer[]` | Local player index + all remote players currently in scope (`vimp_range`, default 300 m). |
| `GetPlayerServerId(playerIdx)` | `playerIdx: integer` (`-1` or `PlayerId()` for self) | `integer` | Server ID of that player, or `0`. |
| `GetPlayerFromServerId(serverId)` | `serverId: integer` | `integer` | Client player index, or `-1` if unknown/out of scope. |
| `GetPlayerPed(playerIdx)` | `playerIdx: integer` | `entity` | Ped handle (`0` if remote player is out of scope). |
| `GetPlayerName(playerIdx)` | `playerIdx: integer` | `string \| nil` | Display name. |
| `NetworkIsPlayerActive(playerIdx)` / `NetworkIsPlayerConnected` | `playerIdx: integer` | `boolean` | True if local player or active remote player. |
| `NetworkIsSessionStarted()` | — | `boolean` | Always `true` once client scripts start. |
| `IsPlayerDead(playerIdx)` | `playerIdx: integer` | `boolean` | Checks local player death (`IsEntityDead(GetPlayerPed(p))` for remote peds). |
| `IsPauseMenuActive()` | — | `boolean` | **VI:MP wrapper:** detects Escape pause menu (GTA VI has no native for this). |

### VI:MP game helpers (GTA VI wrappers & extensions)

| Function | Arguments & units | Returns | Notes |
|---|---|---|---|
| `CreateVehicle(model, x, y, z [, heading])` | `model: int\|string` (**64-bit model key**), coords (**meters**, or `vector3`), `heading` (**degrees**, default `0`) | `entity` (`0` on fail) | **Must be called inside a thread** — yields until GTA VI finishes async vehicle creation. |
| `GiveWeaponToPed(ped, weapon [, ammo])` | `ped` (must be `PlayerPedId()`), `weapon` (`'WEAPONSPEC_...'` name or joaat hash), `ammo` (default `120`) | `ok: bool, reason?: string` | Adds a GTA VI inventory weapon item. |
| `SetPlayerModel(player, model)` | `player`, `model` (**64-bit hex key** `'0x...'` or int) | `started: boolean` | **On foot only.** Spawns target ped and transfers control over several frames. Poll with `GetPlayerModelChangeState()`. |
| `GetPlayerModelChangeState()` | — | `integer` | **VI:MP extension:** `0` idle, `1` in progress, `2` done, `-1` failed (check `vimp.log`). |
| `SetPlayerOutfitPiece(hash, variant?, remove?)` | nonzero uint32 item, uint32 variant (default 0), boolean remove (default false) | `ok, reason?` | Experimental local player only. Enable `outfit_edit=1`, `outfit_piece=1`, `outfit_sync=1` and `outfit_body=1`. True means accepted. Check GetPlayerOutfit after streaming. A second request can return busy. Removal requires one worn match by hash. |
| `SetPlayerOutfitItem(hash, variant?)` | unsigned 32-bit integers, variant defaults to zero | `ok: bool, reason?: string` | Experimental. Enable `outfit_edit=1` in the client's vimp.ini with outfit sync and body support enabled. Replaces one occupied non-body slot inferred from the item. Captures the current body and keeps unrelated item variants. True means the game accepted a build request. Check the appearance after streaming. Wait at least 1.5 seconds between requests. Disabled by default. |
| `SetPlayerOutfit(items)` | `items: (int\|string)[]` (max **64** MetaPed item hashes) | `ok: bool, reason?: string` | **VI:MP extension:** dresses local ped in GTA VI MetaPed items (unlisted items come off) and syncs to others within 1–2 s. |
| `GetPlayerOutfit()` | — | `{hash, variant, category}[]` | **VI:MP extension:** last read MetaPed items worn by local ped (updated 1 Hz). |
| `DeleteEntity(e)` / `DeleteVehicle` / `DeletePed` / `DeleteObject` | `e: entity` | — | Marks entity as mission entity and deletes it by value. |
| `GetEntityModel(e)` | `e: entity` | `integer` (**64-bit key**) | Returns full 64-bit GTA VI model key (raw native keeps 32 bits). |
| `GetEntityModelNameHash(e)` | `e: entity` | `integer` (joaat, 32 bits) or `nil` | The joaat of the model's **name**, which the game keeps beside the 64-bit key (e.g. `GetHashKey('dinghy')`). Lets a script match a 64-bit key with a model name list. Read-only. |
| `GetLoadedVehicleModels()` | — | `{ { key, nameHash, count }, ... }` | Every vehicle model in the game's vehicle pool now, once each: 64-bit `key`, name joaat `nameHash`, `count` vehicles using it. Read-only. |
| `GetGroundZFor_3dCoord(x, y, z)` / `GetGroundZFor3dCoord` | `x, y, z` (**meters**, or `vector3`; `z` default `1000.0`) | `found: bool, groundZ: number` (**meters**) | Probes ground elevation below `(x, y, z)`. |
| `GetVehiclePedIsIn(ped [, last])` | `ped: entity`, `last?: boolean` | `entity` (`0` if none) | Current vehicle or local player's last vehicle. |

### Resource drawing

Client Lua can draw text and rectangles over the game (the `voice` resource's HUD uses it). Always on; it does
not run with `scripts=0`.

| Function | Arguments | Returns |
|---|---|---|
| `DrawVimpText(text, x, y, size, font, colour, alpha, align)` | UTF-8 text, position, size, `"plain"`, RGB, opacity, alignment | — |
| `MeasureVimpText(text, size, font)` | Same text, size and font as above | Width in design pixels |
| `DrawVimpRect(x, y, width, height, colour, alpha)` | Top-left position, dimensions, RGB, opacity | — |

Coordinates and dimensions are 1080p design pixels from the top left; the core applies the current `ui_scale`
and window height. Positions may be -8192 to 8192; dimensions 0 to 8192; text size 6 to 200. Colour is an
integer `0xRRGGBB`, alpha is 0–1, and text alignment is 0 (left), 1 (centred), or 2 (right). Text is at most
256 bytes and cannot contain NUL; `"plain"` is the only supported font. Text uses the same Segoe UI path as
chat, not a texture per string; measurement is an approximation of its width.

All three calls share a limit of 256 per frame across resources; exceeding it or passing invalid arguments raises
a Lua error. Draws are submitted in call order after the built-in HUD and voice UI, before settings and the F8
console. They are hidden with the HUD when `pause_hide_hud` applies. Draw again each frame: queued draws are
discarded when the resource stops, the session resets, or the next frame begins.

```lua
CreateThread(function()
    while true do
        DrawVimpRect(24, 24, 260, 42, 0x1C1730, 0.9)
        DrawVimpText("Hello, VI:MP", 36, 31, 20, "plain", 0xFFF3E4, 1, 0)
        Wait(0)
    end
end)
```

### Client KVP storage

`SetResourceKvp(k, v)` (`SetResourceKvpNoSync`), `SetResourceKvpInt(k, v)`, `SetResourceKvpFloat(k, v)`, `GetResourceKvpString(k)`, `GetResourceKvpInt(k)`, `GetResourceKvpFloat(k)`, `DeleteResourceKvp(k)`. Stored locally per resource in `vimp-kvp-<resource>.txt`.

### Resource settings in F2

Client Lua can add personal preferences to the existing F2 menu:

```lua
local showPanel = true
if RegisterVimpSetting and GetVimpSetting then
    RegisterVimpSetting("show_panel", "Show panel", "boolean", showPanel)
    showPanel = GetVimpSetting("show_panel")
    AddEventHandler("onVimpSettingChanged", function(name, value)
        if name == "show_panel" then showPanel = value end
    end)
end
```

`RegisterVimpSetting(name, label, kind, default)` registers a row owned by the calling resource. Currently
`kind` must be `"boolean"` and `default` a Lua boolean. Names are 1–48 ASCII letters, digits, `_` or `-`;
labels are 1–64 bytes of valid UTF-8 without control characters. Duplicate names in one resource, invalid
arguments, and more than 16 settings per resource or 128 overall raise a Lua error. The same name in different
resources is independent. `GetVimpSetting(name)` returns a boolean and raises an error if not registered.

The saved value, if present, takes precedence over the default. The `onVimpSettingChanged(name, value)` local
event is delivered only to the owning resource on the script tick after a player changes the row; it is not
sent on registration. Resources can also read the current value at any time with `GetVimpSetting`. Changes use
the resource's local KVP storage, not `vimp.ini`, and are saved on the regular KVP flush or resource stop.
Keys beginning `__vimp_setting:` are reserved for these settings and cannot be accessed through the KVP API.
Resources already using that prefix must migrate their keys to another prefix before updating clients.
Guard the functions as in the example when supporting older clients that do not provide this API.
Rows and pending changes disappear when a resource stops or the client disconnects; restarting the resource
registers its rows again and restores the saved values. They are unavailable with `scripts=0`, and do not appear
in the launcher. Settings are preferences, not an authorization or trust boundary.

---

## Native UI prompts (`UiPrompt*`)

GTA VI renders bottom-right interaction prompts only if their group is added to the prompt manager every frame. `vimp.asi` automatically places every prompt registered by a client script into VI:MP's group, draws it each frame, and deletes a resource's prompts when that resource stops:

```lua
local prompt = UiPromptRegisterBegin()
UiPromptSetControlAction(prompt, `INPUT_ENTER`) -- returns slot 0..3 (4 = refused)
UiPromptSetText(prompt, 'Open the shop')        -- VI:MP extension: plain string or game label hash
UiPromptSetStandardMode(prompt, 1)
UiPromptRegisterEnd(prompt)

CreateThread(function()
    while true do
        Wait(0)
        if UiPromptIsJustPressed(prompt) then
            TriggerServerEvent('shop:open')
        end
    end
end)

AddEventHandler('onResourceStop', function(res)
    if res == GetCurrentResourceName() then UiPromptDelete(prompt) end
end)
```

Set `prompt_debug=1` in `vimp.ini` (or type `prompt_debug 1` in the F8 console) to log prompt draw states and nearby game label hashes to `vimp.log`.

---

## NUI resource web pages (WebView2)

Declare `ui_page 'web/index.html'` and `files { 'web/**/*' }` in `fxmanifest.lua`. Each resource renders inside its own isolated cross-origin iframe at **`https://cfx-nui-<resource>/<file>`** (`nui://<resource>/<file>` URLs are rewritten automatically in HTML, CSS, and runtime calls). Works in windowed and borderless modes (not exclusive fullscreen).

### Lua NUI functions

| Function | Arguments & units | Returns | Notes |
|---|---|---|---|
| `SendNUIMessage(tbl)` / `SendNuiMessage(strOrTbl)` | Lua table (JSON-encoded) or raw JSON string | — | Delivered as `window.addEventListener('message', e => ...)` (queued until page loads). |
| `RegisterNUICallback(name, fn)` / `RegisterNuiCallback` | `name: string`, `fn(data, cb)` | — | Handles `fetch('https://<resource>/<name>', ...)` or `https://cfx-nui-<resource>/<name>` (non-GET). Always call `cb(responseTable)`. |
| `RegisterNuiCallbackType(name)` | `name: string` | — | Dispatches local event `__cfx_nui:<name>(data, cb)`. |
| `SetNuiFocus(keyboard, cursor)` | `keyboard: boolean`, `cursor: boolean` | — | Gives keyboard and/or mouse input to the NUI overlay. |
| `SetNuiFocusKeepInput(keep)` | `keep: boolean` | — | Cursor-only (`SetNuiFocus(false, true)`) keeps full raw game keyboard movement; keyboard focus keeps `RegisterKeyMapping` and voice PTT active. |
| `IsNuiFocused()` | — | `boolean` | True if any NUI page holds focus. |
| `IsNuiFocusKeepingInput()` | — | `boolean` | True if keep-input is active. |
| `GetNuiCursorPosition()` | — | `x: int, y: int` (**px**) | Cursor position in game client-area pixels. |
| `SetCursorLocation(x, y)` | `x, y: number` (**normalized `0.0..1.0`**) | `boolean` | Moves cursor while game or NUI is foreground. |

### JavaScript globals injected into every NUI page

- `GetParentResourceName()` → current resource name string.
- `window.invokeNative('openUrl', url)` / `window.open(url)` → opens `https:`, `http:`, or `discord:` links in Windows (rate-limited to 1/s, max 2048 chars).
- Runtime JS errors are forwarded (rate-limited) to `vimp.log` and the F8 console.
- Type `nui_devtools` in the **F8 console** to inspect your live NUI DOM, network callbacks, and console in WebView2 DevTools.

---

## Voice chat (Mumble-compatible Opus)

VI:MP carries 48 kHz Opus voice over UDP; the voice chat itself is a resource that drives it through the Mumble API (the default `voice` resource, or FiveM ones such as **pma-voice**). The microphone opens only once a client script calls one of these natives ([VOICE.md](VOICE.md)). `GetVimpVoiceState()` returns the player's voice state for a HUD (`nil` while off):

| Functions | Arguments & units | Behavior |
|---|---|---|
| `MumbleIsConnected()` | — | Returns `true` (`mumbleConnected` fires 500 ms after resource start). |
| `MumbleSetVoiceChannel(ch)` / `NetworkSetVoiceChannel(ch)` / `NetworkClearVoiceChannel()` | `ch: integer` (`0` = none) | Sets active voice channel. |
| `MumbleGetVoiceChannelFromServerId(id)` | `id: integer` | Local channel or `Player(id).state.assignedChannel`. |
| `MumbleAddVoiceChannelListen(ch)` / `MumbleRemoveVoiceChannelListen(ch)` | `ch: integer` | Listen to audio sent to channel `ch`. |
| `MumbleSetVoiceTarget(t)` / `MumbleClearVoiceTarget(t)` | `t: integer` (`0` = plain proximity) | Selects outgoing voice target (overrides plain proximity once set). |
| `MumbleAddVoiceTargetChannel(t, ch)` / `MumbleRemoveVoiceTargetChannel(t, ch)` / `MumbleClearVoiceTargetChannels(t)` | `t`, `ch` | Manages target channel list. |
| `MumbleAddVoiceTargetPlayerByServerId(t, id)` / `MumbleRemoveVoiceTargetPlayerByServerId(t, id)` / `MumbleAddVoiceTargetPlayer(t, idx)` / `MumbleClearVoiceTargetPlayers(t)` | `t`, `id`/`idx` | Manages target player list. |
| `MumbleSetTalkerProximity(dist)` / `MumbleGetTalkerProximity()` / `NetworkSetTalkerProximity` / `NetworkGetTalkerProximity` | `dist: number` (**meters**, server cap **100 m**) | Proximity talk radius and distance attenuation. |
| `MumbleIsPlayerTalking(idx)` / `NetworkIsPlayerTalking(idx)` | `idx: integer` | True while transmitting or voice arrived in the last **250 ms**. |
| `MumbleSetVolumeOverrideByServerId(id, vol)` / `MumbleSetVolumeOverride(idx, vol)` | `vol: number` (`0.0..1.0`, `-1` resets) | Flat volume playback (no 3D falloff). |
| `CreateAudioSubmix(name)` & `MumbleSetSubmixForServerId(id, submix)` | `submix: integer` (`-1` clears) | Applies band-limited radio voice filter to speaker. |
| `MumbleSetActive(active)` / `NetworkSetVoiceActive(active)` | `active: boolean` | Enables/mutes outgoing microphone. |
| `SetControlNormal(0, 249, 1.0)` | control `249` (`INPUT_PUSH_TO_TALK`) | Triggers push-to-talk for the current frame (used by pma-voice radio). |

---

## Input, key mappings & reserved keys

- **`RegisterKeyMapping(cmd, desc, 'keyboard', key)`:** binds a keyboard key to a `RegisterCommand` command. Prefix `+` (e.g. `'+radio'`) runs `+radio` on press and `-radio` on release.
- **`RegisterRawKeymap(name, onDown, onUp, vkCode)`:** binds direct press/release callbacks on a Windows virtual-key code (e.g. `0x4B` for `K`).
- **`SetGameKeyboardBlocked(on)`** (VI:MP): while `true` the game reads no keyboard (and not the pad's d-pad, A and B), every frame until `false` or the resource stops; keys bound with `RegisterKeyMapping` / `RegisterRawKeymap` still work. For a page that takes only the cursor (`SetNuiFocusKeepInput(true)` + `SetNuiFocus(false, true)`, so the game window stays in front and nothing hitches) but must not let the player walk or shoot while it is up. The mouse still turns the camera: ViceHook blocks the keyboard only.

### Keys reserved by ViceHook / game layers (avoid binding these in resources)

| Key | Used by |
|---|---|
| `F4` | ViceHook menu |
| `F5` – `F10` | Game layer (larp / VODKA modes, cursor lock, camera, performance panel, settings) |
| `INSERT` / `` ` `` (`OEM_3`) | ViceHook plugin reload & native console |
| `F2`, `F3`, `F8`, `F11`, `T`, `N` | Default VI:MP keys (configurable in `vimp.ini`; `F8` is hidden from the game layer) |

---

## Client events

| Event | Arguments | When it fires |
|---|---|---|
| `onClientResourceStart` / `onResourceStart` | `(resourceName: string)` | Right after a client resource finishes loading its scripts. |
| `onClientResourceStop` / `onResourceStop` | `(resourceName: string)` | Right before a client resource is torn down (also clears its commands, key mappings, NUI page, and prompts). |
| `mumbleConnected` | `('vimp', false)` | 500 ms after each client resource starts. |
| `__cfx_nui:<name>` | `(data: table, cb: function)` | When a resource's NUI page POSTs to a callback registered via `RegisterNuiCallbackType(name)`. |
| `chat:addMessage` | `(msg: string \| table)` | Triggered from server via `TriggerClientEvent('chat:addMessage', target, msg)` to display a line in built-in chat. |

---

## Developer tools: F8 console, `resmon` & chat commands

Press **F8** (configurable via `console_key` in `vimp.ini`) to open the live log & command console (`Tab` completes commands, `Up`/`Down` recalls history, `PgUp`/`PgDn` scrolls, `Ctrl+L` clears, `F8`/`Esc` closes).

### F8 console built-in commands

| Command | Arguments | What it does |
|---|---|---|
| `help [command]` | optional command | Lists all console commands or shows detailed usage for one. |
| `clear` | — | Clears the console log view. |
| `resmon [0 \| 1]` | optional toggle | Toggles the live resource profiler overlay (**ms/frame**, peak **ms**, memory for client resources; **ms/s** & memory for server resources if you hold ACE `command.resmon`). |
| `nui_devtools` | — | Opens WebView2 DevTools for active NUI pages. |
| `settings` | — | Lists all live-tunable client settings and their current values. |
| `cmdlist` | — | Lists console, chat, client resource, and server commands. |
| `say <text>` | text or `/cmd` | Sends a chat message or `/command` to the server. |
| `quit` | — | Closes the game cleanly. |

### Live settings in F8 console (last until game exit; persist in `vimp.ini`)

| Setting | Units / range | Description |
|---|---|---|
| `debug [0\|1]` | bool | Toggles F11 debug panel, world pose markers, and debug test commands. |
| `prompt_debug [0\|1]` | bool | Logs prompt draw state and nearby game label hashes to `vimp.log`. |
| `fps [0\|1]` | bool | Shows/hides the FPS counter. |
| `tag_range <m>` | **meters** (`10..2000`) | Max distance to render overhead name tags. |
| `ui_scale <n>` | scale (`0.5..3.0`) | Scales VI:MP's built-in overlay UI. |

### Debug test commands (require `debug 1`)

`ents` (dump remote players/vehicles + draw markers), `mark <text>` (timestamped + world-coords marker in `vimp.log`), `clearworld [peds | cars]` (remove local ambient peds/cars within 150 m), `tasks` (log local ped tasks), `scripts [kill <name>]` (list or terminate running game script threads), `controls` (log active control IDs for 15 s).

### In-game chat commands (`T` to open chat)

| Command | What it does |
|---|---|
| `/help [command]` | Lists local and server commands (from `/info.json`). |
| `/clear` | Clears your local chat window. |
| `/me <action>` | Sends a roleplay action line (`* Name <action>`). |
| `/players` | Lists players with IDs and distances in meters. |
| `/id` | Prints your current server ID and name. |
| `/pos` | Prints your coordinates & heading and copies them to the clipboard. |
| `/time [HH[:MM] \| day \| night \| dawn \| dusk]` | Prints or sets your local clock. |
| `/kill` | Kills your character to respawn. |
| `/ping` | Shows your round-trip latency (**ms**) to the server. |
| `/fps` | Prints FPS; run again to toggle the on-screen FPS counter. |

*(Any server command with the same name takes priority over a built-in local chat command.)*

---

## Client settings (`vimp.ini`)

Located in `<game-layer>\mods\vimp.ini` beside `vimp.asi` (see `client/vimp.ini.example` for the full annotated list). Most settings can also be changed live in-game via **F2** or the launcher's Settings tab:

### Connection, scripts & UI

| Key | Default | Units / values | Description |
|---|---|---|---|
| `server` | `127.0.0.1:7788` | `host:port` | Target `vimp-server` address. |
| `name` | *(PC name)* | string | Player display name. |
| `scripts` | `1` | `0` \| `1` | `0` refuses all server-sent client Lua scripts and NUI pages. |
| `js` | `0` | `0` \| `1` | `1` runs the resources' client JavaScript, in V8, from the release's runtimes zip ([JAVASCRIPT.md](JAVASCRIPT.md#the-runtimes-zip)). |
| `cs` | `0` | `0` \| `1` \| servers | The servers whose client C# runs here: `1` every server's, or their addresses, comma separated. Runs in .NET 10, from the release's runtimes zip ([JAVASCRIPT.md](JAVASCRIPT.md#the-runtimes-zip)). C# is not sandboxed: only for servers you trust ([CSHARP.md](CSHARP.md)). |
| `personal_pages` | `1` | `0` \| `1` | Enable/disable personal HUD pages from `resources.vimp.app`. |
| `theme` | *(last installed)* | name \| `none` | Active personal UI color theme. |
| `console` / `console_key` | `1` / `F8` | bool / key | Enable/key for the F8 developer console. |
| `menu_key` | `F2` | key | In-game VI:MP settings menu key. |
| `players_key` | `F3` | key | Player list key (the list is on while the server runs `playerlist`). |
| `debug` / `debug_key` | `0` / `F11` | bool / key | Debug panel & test commands toggle/key. |
| `prompt_debug` | `0` | `0` \| `1` | Log native prompt diagnostics and label hashes. |
| `tags` / `tag_range` / `tag_height` | `1` / `150` / `1.0` | bool / **m** / **m** | Overhead name tag visibility, range, and height offset. |
| `ui_scale` | `1` | `0.5..3.0` | Built-in and resource drawing UI scale factor. |
| `notices` | `1` | `0` \| `1` | Top-left connection/drop notices. |
| `conn_lost_after` / `conn_lost_countdown` / `conn_lost_quit` | `3` / `15` / `0` | **s** / **s** / bool | Disconnect banner timing and auto-exit behavior. |

### Voice chat

| Key | Default | Units / values | Description |
|---|---|---|---|
| `voice` | `1` | `0` \| `1` | The player's own voice switch. Voice runs only on a server with the `voice` resource (docs/VOICE.md). |
| `voice_key` | `N` | key / VK code | Push-to-talk key. |
| `voice_mode` | `ptt` | `ptt` \| `open` | Push-to-talk or voice-activity detection. |
| `voice_vad` | `0.02` | RMS (`0..1`) | Activation threshold in `open` mode. |
| `voice_volume` / `mic_gain` | `1` / `1` | multiplier | Playback and microphone gain. |

### Sync, world & gameplay toggles

| Key | Default | Units / values | Description |
|---|---|---|---|
| `delay_ms` / `delay_max_ms` / `adaptive_delay` | `70` / `400` / `1` | **ms** / **ms** / bool | Remote player interpolation buffer bounds. |
| `interp` | `hermite` | `hermite` \| `linear` | Curve vs linear position interpolation. |
| `teleport_m` | `8` | **meters** | Distance threshold to snap a lagging remote ped. |
| `players_only` / `empty_world` | `1` / `1` | bool | Suppress local single-player ambient peds/traffic/generators. |
| `world_sweep` / `world_sweep_radius` | `2` / `300` | **s** / **meters** | Periodic cleanup of stray local entities when `players_only=1`. |
| `pause_block` / `pause_keep_running` / `pause_world_runs` | `1` / `1` / `1` | bool | Keep multiplayer world & sync running while Escape pause menu is open. |
| `world_sync` | `1` | `0` \| `1` | Accept server-synced clock and weather (`vimp_world`). |
| `sync_log` / `sync_stats` | `1` / `0` | bool | Periodic sync telemetry lines in `vimp.log`. |
