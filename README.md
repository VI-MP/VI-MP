<p align="center">
  <img src="design/screenshots/banner.png" alt="VI:MP multiplayer: dedicated servers, FiveM-style resources" width="820">
</p>

<p align="center">
  <b>Multiplayer for GTA VI, in the spirit of FiveM and alt:V.</b><br>
  <a href="https://github.com/VI-MP/VI-MP/releases">Download</a> &middot;
  <a href="https://vimp.app">vimp.app</a> &middot;
  <a href="https://discord.gg/PAAVfqVw6M">Discord</a> &middot;
  <a href="https://fluxer.gg/d1mOVKb1">Fluxer</a> &middot;
  <a href="docs/">Docs</a>
</p>

```text
+------------------------------------------------------------------------------+
|  VI:MP  ::  dedicated servers  ::  FiveM-style resources  ::  free software  |
+--------------------+---------------------------------------------------------+
|  Stable            |  0.2.8   (from main, for everyone)                      |
|  Beta              |  pre-releases from develop (0.2.8-beta.1 ... beta.8)    |
|  Game              |  GTA VI, Xbox Series 1.0.2.1, under larp (or a fork)    |
|  Runs on           |  Windows 10 / 11, 64-bit                                |
|  License           |  GPL-3.0-or-later                                       |
+--------------------+---------------------------------------------------------+
```

VI:MP is a multiplayer mode for GTA VI (Xbox Series 1.0.2.1) running under larp: a dedicated server that holds
the players, and a client plugin in each game. The goal is to run FiveM resources (`fxmanifest.lua`,
`server.cfg`, Lua client and server scripts, events, exports, state bags) with as few changes as possible;
[docs/FIVEM-COMPAT.md](docs/FIVEM-COMPAT.md) says what works today and what does not.

This is a fan project. It is not affiliated with, endorsed by or connected to Rockstar Games or Take-Two
Interactive. It contains no game files and no game code: you need your own copy of the game. Screenshots show the
mod's own interface.

**Contents:** [Status](#status) | [Screenshots](#screenshots) | [How it fits together](#how-it-fits-together) |
[Install and play](#install-and-play) | [Host a server](#host-a-server) | [Build from source](#build-from-source) |
[Repository layout](#repository-layout) | [Community](#community) | [License](#license)

## Status

**Early and experimental.** Expect bugs, and back up your saves.

The current release is **0.2.8**, on both channels. It came out of eight betas (`0.2.8-beta.1` to `0.2.8-beta.8`)
tested on the Beta channel; the notes of every release are in [docs/releases/](docs/releases/).

```text
  [x] Other players, or bots, walk, drive, aim and shoot in your game
  [x] Name tags, the player list (F3, every player in the server), a connection badge
  [x] Text chat (T) and voice chat (N to talk, or an open microphone)
  [x] Vehicles: drive, get in as a passenger (G), cars made by resources (CreateVehicle)
  [x] PvP rules (on, opt-in, teams, off), weapons dropped for everyone, death messages
  [x] Shared people (NPCs): the same pedestrians, hits and deaths for everyone near
  [x] The pause menu keeps the world and the other players running
  [x] Lua resources on the server and the client, FiveM-style server.cfg, ACE, kick and ban
  [x] The launcher: public, saved and local servers, Connect, Host server, self-update
  [ ] Most of FiveM's natives and resources: see docs/FIVEM-COMPAT.md
```

Older 0.2.x clients and servers still connect to each other; the newest features need 0.2.8 on every side that
uses them ([docs/releases/v0.2.8.md](docs/releases/v0.2.8.md)).

## Screenshots

<p align="center">
  <img width="900" alt="Captura de pantalla 2026-12-13 005515" src="https://github.com/user-attachments/assets/15e8d19f-82b7-4bf4-97cb-a4964eeacc14"><br>
  <sub>A capture from a running game (13 December 2026).</sub>
</p>

<p align="center">
  <img src="design/screenshots/ingame.png" alt="In the game: other players with their name tags, the player list and the connection badge" width="900"><br>
  <sub>In the game: other players with their name tags (distance, armed or aiming), the player list (F3) and the
  connection badge in the corner.</sub>
</p>

<p align="center">
  <img src="design/screenshots/launcher.png" alt="The VI:MP launcher: server list, filters and the selected server's details with Connect" width="900"><br>
  <sub>The launcher: the server list with its filters, and the selected server's details with Connect. Shown with
  the sample servers the launcher carries for design work (<code>launcher/app.js</code>), not live ones.</sub>
</p>

Captures still wanted: real ones, from a running game or launcher, never renders or generated images. Send them in a
pull request to `design/screenshots/`.

```text
  [ ] the 0.2.8 launcher on the live public list (Public / Added / Local tabs, Host server)
  [ ] a car with a driver and a passenger, seen from another player's game
  [ ] the chat and the voice indicator in a game with several players
  [ ] the join overlay while a server's resources load
```

The in-game interface, element by element, is in [docs/UI.md](docs/UI.md); the identity (logo, palette, typefaces)
in [docs/IDENTITY.md](docs/IDENTITY.md).

## How it fits together

```text
             PLAYER'S PC                                   HOST  (a PC, a VPS or a panel)

 +--------------------------------+                  +--------------------------------+
 | vimp.exe    launcher + CLI     |    TCP 7788      | vimp-server    (Rust)          |
 |   server list, Connect         |----------------->|   players, culling by range    |
 |   Host server                  |   server info    |   snapshots, 20 Hz by default  |
 |   installs the client          |                  |   Lua resources (mlua)         |
 |   updates itself from GitHub   |                  |   server.cfg, ACE, bans        |
 +---------------+----------------+                  +--------------------------------+
                 |                                       ^                |
                 | copies the client into mods\          |                | sv_master 1:
                 | and starts the game connected         |                | heartbeat
                 v                                       |                v
 +--------------------------------+    UDP 7788          |   +--------------------------------+
 | GTA VI under larp              |<=====================+   | masterlist.vimp.app            |
 |   mods\ViceHook.dll            |   poses, events,         |   Cloudflare Worker            |
 |   mods\vimp.asi   (C++ client) |   chat, voice            |   feeds the launcher's Public  |
 |   mods\vimp.ini   (settings)   |                          |   tab                          |
 +--------------------------------+                          +--------------------------------+
```

| Part | What it is |
|---|---|
| `client/` | `vimp.asi`: the client, a ViceHook plugin (C++), loaded by the game from the layer's `mods\` folder. |
| `server/` | `vimp-server`: the dedicated server (Rust; Lua resources through mlua). Players, culling by distance, 20 Hz snapshots by default. |
| `proto/` | The wire protocol, shared by both ([docs/PROTOCOL.md](docs/PROTOCOL.md)). |
| `cli/` | `vimp.exe`: the launcher window (the `launcher/` page in WebView2) and the `vimp` command line: install the client, list servers, host, start the game connected (`vimp help`). |
| `launcher/` | The launcher's page (HTML, CSS, JS) that `vimp.exe` shows. Opened in a browser on its own, it fills itself with sample data for design work. |
| `bot/` | `vimp-bot`: fake players that walk in circles, for testing on one PC. |

The vimp.app website and the masterlist live in their own repositories: [VI-MP/web](https://github.com/VI-MP/web) and [VI-MP/masterlist](https://github.com/VI-MP/masterlist).

## Install and play

### What you need

- Windows 10 or 11, 64-bit, with the Microsoft Edge WebView2 Runtime (already part of Windows 10/11).
- A game layer that already starts GTA VI 1.0.2.1 on your PC: larp (larpcity/larp) or a fork of it (larp-amd,
  GIMZZY's...), VIctory or a fork of it (Raptor...), or Darner. larp is the one VI:MP is tested on; the others
  should work, untested. See [docs/RUNTIMES.md](docs/RUNTIMES.md). VI:MP includes none of them, nor the game.

### With the launcher

```text
  download the zip --> unzip anywhere --> vimp.exe --> quick setup -----> pick a server --> Connect
  (Releases)           C:\Games\VI-MP     (window)     layer, folder,     Public, Added     Enter or
                                                       game exe, name     or Local tab      double click
```

1. Download the latest `VI-MP-v<version>-windows-x64.zip` from
   [Releases](https://github.com/VI-MP/VI-MP/releases) and unzip it anywhere, for example `C:\Games\VI-MP`.
   Keep the files together.
2. Double-click `vimp.exe`. The first time, a quick setup asks which build you play with (larp, VIctory or Darner),
   its folder, the game exe if the build does not know it, and your player name. Later: Settings > Run quick setup.
3. The window puts `ViceHook.dll` and `vimp.asi` (the ones beside it) into the layer's `mods\` folder, and
   `vimp.ini` the first time; it does it again before each Connect when they are missing or another version. The
   footer shows their state. If it cannot (the files are not beside it, or an open game holds an older copy), it
   says why before the game starts.
4. Pick a server in the list (public servers from the masterlist, the ones you added, the ones on this PC and on
   your local network, with players and ping), or type `IP:port` in "Direct connect". If it is locked, type its
   password. Press Connect (or Enter, or double click): you land in freeroam.

By default you start in online freeroam from a new game with its prologue ended: no story, so no texts, calls or
objectives, the same for everyone, at the server's spawn point (the prologue locks the pause map, though). VI:MP uses
a data folder of its own (`<larp>\vimp\<name>\data`), cleared of saves before each start, so your story save is never
touched. Settings > "Start from" > Base save (or `--base-save`) starts from VI:MP's base save instead (`base-save`
beside `vimp.exe`, past the prologue: the map opens, but the story's texts and objectives come with it). A server
can separately opt in to a server-provided save with
`set vimp_base_save "base-save"`; this requires a valid HTTPS endpoint at the server's public hostname and game port
(the server's built-in HTTP listener does not provide TLS). To receive one, enable **Server base save** in Settings,
or pass `--server-base-save` to `vimp play` (equivalently, set `server_base_save on` in the launcher config).
This is off by default, preserving connections to existing servers. When enabled, the launcher requires HTTPS,
validates any advertised save, and installs it into the isolated VI:MP data folder before launch; failures block
launch without HTTP fallback. `--save` continues from your own save and `--new-game` starts a new game; both bypass
server-save preflight even when enabled. An advertised server save takes precedence over the local Base save setting.
The world has only players by default; `players_only=0` in `vimp.ini` brings back the game's own people and
traffic.

### In the game

```text
  +--------+--------------------------------------------------------------+
  |  F2    |  settings menu: interface, chat, voice (saved to vimp.ini)   |
  |  F3    |  show / hide the player list                                 |
  |  T     |  text chat (Enter sends, Esc closes)                         |
  |  N     |  hold to talk (or "Open microphone" in F2)                   |
  |  G     |  get in a car as a passenger                                 |
  |  F11   |  debug panel, once "Debug panel" is on in F2                 |
  |  /help |  the chat commands: yours and the server's                  |
  +--------+--------------------------------------------------------------+
```

Client settings live in `<larp>\mods\vimp.ini` (also in the window's Settings, which a running game picks up).
Every option, with its default and what it does, is in [client/vimp.ini.example](client/vimp.ini.example).

### Stable and Beta

```text
  feature branches ---> develop ---(pre-release vX.Y.Z-beta.N)---> Beta channel, testers
                           |
                           +---(merged when it is good)---> main ---(release vX.Y.Z)---> Stable, everyone
```

| Channel | Built from | GitHub release | Who gets it |
|---|---|---|---|
| Stable (default) | `main` | a normal release, `v0.2.8` | everyone |
| Beta | `develop` | a pre-release, `v0.2.8-beta.1`, `-beta.2`... | testers who pick Beta |

A release of VI:MP updates itself from this repo's [GitHub releases](https://github.com/VI-MP/VI-MP/releases).
When the window opens it asks for the latest release of its channel; if it is newer, it downloads its
`*-windows-x64.zip` (checking its SHA-256 against GitHub's digest and the release's `SHA256SUMS.txt`), puts the new
files beside `vimp.exe` and restarts. Your `config.ini`, the client's `vimp.ini` and the files already in the
`server` folder (`server.cfg`, resources) are never replaced.

- **Channel:** Settings > Updates > Channel, or `vimp config update_channel beta` (`stable` to go back);
  `vimp update --beta` / `--stable` uses a channel for one run. Changing the channel alone does not downgrade: you
  stay on the beta until a newer stable release is out.
- **Mode:** `vimp config auto_update auto|notify|off` installs on its own, only tells you, or never checks.
  "Check for updates" in the footer asks at any time; `vimp update --check` and `vimp update` do the same from a
  terminal.
- **Version to play:** to join a server that runs another version, or to leave a beta at once: Settings > Updates >
  Version to play (or press the version in the footer), "Play vX.Y.Z" in a server's details, or
  `vimp update --list` and `vimp update --to stable|staging|X.Y.Z`.

A `vimp.exe` built from the repo (`target\release`) does not update itself. It downloads with Windows' own
`curl.exe` (HTTPS, only from this repo's releases) and unzips with `tar.exe`; it checks the SHA-256 itself and
installs nothing that does not match. More in [docs/UPDATES.md](docs/UPDATES.md).

### Play from a terminal with `vimp`

```
vimp config larp C:\larp
vimp config name YourName
vimp servers add Home 192.168.1.10
vimp servers                       (name, players and ping of each)
vimp play Home
vimp play 203.0.113.10:7788 --password P
```

`vimp play` copies the client into `<larp>\mods` when it changed, then starts larp with the
server, your name and freeroam. Graphics and controls are larp's own (its F10 menu and settings.ini): VI:MP does
not set them. Intro movies are always skipped (the game's own `-skipToIIS`). The client is there only while that game runs: when it closes, a small
`vimp mods-guard` takes `ViceHook.dll` and `vimp.asi` out again (and puts back another mod's `ViceHook.dll` it set
aside), so larp or VODKA opened on their own start without VI:MP. `vimp.ini`, your in-game settings, stays.
Freeroam ends the prologue and puts you at the server's spawn point. `--save` starts freeroam from your save,
`--story` plays your save as it is. A launcher can call it with `--wait` and its own `LARP_*` variables, which are
kept. If larp has no `game-dir.txt`, tell it where the game is: `vimp config game <game_scarlett_master.exe>`.
`vimp remove` takes the client out of the layer.

### Security and trust

What VI:MP does on your PC (files, network, processes, how it loads into the game, updates), what it never does (no
administrator rights, drivers, registry changes or telemetry), why SmartScreen or an antivirus may warn, how to check
a download (`SHA256SUMS.txt`, `gh attestation verify`) and how to report a vulnerability:
[docs/SECURITY.md](docs/SECURITY.md).

## Host a server

**Step by step, from the first start to the Public tab: [docs/HOSTING.md](docs/HOSTING.md)** (ports, firewall and
router, `server.cfg`, password and admins, the public list, resources and `resources.key`, versions, Pterodactyl,
backups). This section is the short reference.

### From the launcher

"Host server" sets up a server (name, port, who can join, max players, password, spawn, resources to start,
convars; under Advanced, the tick rate and the streaming range), saves it as a FiveM-style `server.cfg` and runs it
on this PC for as long as the window is open. `vimp host --cfg <file>` runs the same file.

### From a terminal

```
vimp host --lan --name "My server"
vimp-server --bind 0.0.0.0:7788 --name "My server" --cfg server.cfg
```

```text
  vimp-server [--bind 127.0.0.1:7788] [--max 32] [--range 300] [--hz 20] [--name VI:MP]
              [--spawn x,y,z[,heading]] [--password P] [--cfg server.cfg] [--resources dir]

  Flags win over the cfg. Without --bind (or endpoint_add_udp) it listens on this PC only.
```

The server uses port **7788**, both **UDP** (the game and voice) and **TCP** on the same number (server info, the
resources' download, the public list's check). Open both in the firewall and, for players outside your network, on
your router: [docs/HOSTING.md](docs/HOSTING.md#2-let-players-in-ports-firewall-router). On a hosting panel, see
[examples/](examples/) (a Pterodactyl egg and a node updater so far).

### server.cfg

Copy [packaging/server.cfg.example](packaging/server.cfg.example) (in the release zip, beside `vimp-server.exe`) to
`server.cfg`: it lists every setting the server reads, with its default, commented. Same syntax as FiveM's
(`ensure`/`start`, `set`/`setr`/`sets`, `exec`, `sv_hostname`, `sv_maxclients`, `sv_password`,
`endpoint_add_udp`). A small one:

```
endpoint_add_udp "0.0.0.0:7788"
endpoint_add_tcp "0.0.0.0:7788"

set sv_hostname "My VI:MP server"
set sv_maxclients 32
sets tags "freeroam, english"
# Show it in everyone's Public tab (off by default).
set sv_master 1

set vimp_pvp "opt-in"

ensure sessionmanager
ensure spawnmanager
ensure hardcap
ensure chat
ensure playerlist
ensure playernames
ensure playerblips
ensure pvp
ensure admin
```

The main `vimp_*` convars (`set` in `server.cfg`; the `setr` ones are also sent to the clients):

| Convar | Default | What it does |
|---|---|---|
| `vimp_pvp` | `on` | Who may hurt whom: `on`, `opt-in` (players who typed `/pvp`), `teams` (`/team N`, no friendly fire) or `off`. |
| `vimp_jacking` | `on` | A player may pull another out of a car seat; off: sent to a free seat. |
| `vimp_weapon_drops` | `on` | Dropped weapons lie on the ground for everyone; the first to pick one up gets it. |
| `vimp_world_mode` | `empty` | `empty`: players only; `local`: each game keeps its own people and traffic. |
| `vimp_npc_sync` | `on` | Share the people (NPCs) near each player, so everyone near sees the same ones. |
| `vimp_npc_max` | `24` | The most people one player shares at once (1 to 64). |
| `vimp_npc_damage` | `on` | Hits on a shared person go to its owner; off: copies cannot be hurt. |
| `vimp_spawn` | the game's start | Where freeroam players start: `x,y,z` or `x,y,z,heading`. |
| `vimp_range` | `300` | Metres within which players see each other (50 to 1000). |
| `vimp_tick_hz` | `20` | Snapshots a second the server sends (10 to 128). With `vimp_relay instant` poses do not wait for it. |
| `vimp_relay` | `instant` | Poses and events go on as they come (`instant`) or with the next snapshot (`tick`). |
| `vimp_relay_batch_ms` | `10` | With `instant`: poses within this many ms go on together (0 to 50). |
| `vimp_sync_hz` (`setr`) | none | Sets every rate below that has no convar of its own, each within its range: `setr vimp_sync_hz 60`. See [docs/SERVER-API.md](docs/SERVER-API.md#sync-rates). |
| `vimp_pose_hz` (`setr`) | `20` | Poses a second each client sends (10 to 128); the car it drives goes with it. The server decides, its players follow; never more than one a frame (a game at 60 fps sends 60), and clients before 0.3.1 stop at 60. Above 60, lower `vimp_delay_ms` too, or the copies are drawn as late as before. |
| `vimp_npc_rate` (`setr`) | the client's `npc_rate` (10) | Poses a second of each person (NPC) a player shares (1 to 60). |
| `vimp_traffic_hz` (`setr`) | `10` | Poses a second of each moving traffic car a player shares (1 to 60). |
| `vimp_aim_hz` / `vimp_controls_hz` / `vimp_motion_hz` (`setr`) | `5` / `10` / `10` | The aim point while aiming, a car's steering and throttle, and changes of motion (jump, climb, getting in), a second (1 to 60). |
| `vimp_delay_ms` (`setr`) | the client's `delay_ms` | The least interpolation delay on this server (30 to 400 ms). |
| `vimp_builtin_ui` (`setr`) | `on` | `off`: VI:MP's own name tags, player list, notices, chat, voice chip and badge are not drawn for this server's players. Each has its own: `vimp_ui_tags`, `vimp_ui_players`, `vimp_ui_notices`, `vimp_ui_chat`, `vimp_ui_voice`, `vimp_ui_badge`. |
| `vimp_personal` (`setr`) | `on` | `0`: the players' own pages from resources.vimp.app are not shown on this server (their themes still are). See docs/RESOURCES.md. |
| `vimp_resources` | `resources` | The resources folder, next to `server.cfg`. |
| `vimp_base_save` | off | Opt in to serving a bounded base save from a folder beside `server.cfg`; clients require a valid HTTPS endpoint at the public server hostname and game port. See [docs/HOSTING.md](docs/HOSTING.md#server-provided-base-save). |
| `vimp_autoreload` | `0` | `1` restarts a resource when its files change (for development). |
| `vimp_deferral_timeout` | `120` | Seconds a `playerConnecting` handler has to let a player in. |
| `vimp_client_logs` | `off` | Keep the players' `vimp.log`, sent while they play (each is told so in the chat). |
| `vimp_server_log` | `off` | Keep this console in a file too, one per start (`server-logs/`). |

The masterlist (`sv_master`, `sv_masterUrl`) is described in [docs/MASTERLIST.md](docs/MASTERLIST.md); resources,
scripts and the default ones (`sessionmanager`, `spawnmanager`, `hardcap`, `chat`, `playerlist`, `playernames`, `playerblips`, `pvp`, `admin`) in
[docs/RESOURCES.md](docs/RESOURCES.md); resource pages (NUI) in [docs/NUI.md](docs/NUI.md); voice in
[docs/VOICE.md](docs/VOICE.md). The console takes `start`/`stop`/`restart`/`ensure <resource>`, `refresh` and
`say <text>`.

### Event limits

A client's events (`TriggerServerEvent`) are limited as in FiveM: `netEvent` (50 a second, 200 at once: past it an
event is thrown away), `netEventFlood` (75, 300: past it the player is put out) and `netEventSize` (128 KB a second,
384 KB at once: past it the player is put out). Change them in `server.cfg`:

```
set rateLimiter_netEvent_rate 100
set rateLimiter_netEvent_burst 400
```

### Kick and ban

In the server's console: `kick <id> [reason]`, `ban <id|identifier> [minutes] [reason]` (no minutes, or 0: for
good), `unban <identifier|#n>` and `banlist`. A player with ACE `command.kick`, `command.ban`... types the same in
the chat with a slash. Give it in `server.cfg`:

```
add_ace group.admin command.kick allow
add_ace group.admin command.ban allow
add_principal identifier.license:<their license> group.admin
```

To see a license, type `players` in the server console while that player is in the game. The default resource
`admin` ([docs/RESOURCES.md](docs/RESOURCES.md)) adds `/players`, `/tp <id|name>`, `/bring <id|name>` and
`/announce <text>`, each with its own ACE `command.<name>`.

Players' launchers download the resources' client files before the game starts (`/vimp/files.json` and
`/vimp/file/<sha256>` on the game's TCP port; with `sv_password`, only with the password). The files are sealed with
the key in `resources.key` beside `server.cfg`, made the first time: only a player who joined gets it, so the
download and the players' cache cannot be read without joining. Keep the file (a new key makes everyone download
again) and keep it private. A player who joined can still read the scripts from the game's memory. The console says
which: `resources: made a new key in <path>; keep this file ...` the first time, `resources: client files sealed with
<path>` on later starts, and `resources: WARNING: no key from <path> ...` when the file cannot be read or written
(the files then go out unsealed).

Bans are kept in `bans.json` beside `server.cfg` (without `--cfg`, until the server stops). `ban <id>` bans the
player's install (`license:`) and network address (`ip:`, but never the server's own computer), so others behind
the same address are kept out too. A player put out sees why on their screen; after a kick, they come back by
starting the game again. A resource that registers `kick` or `ban` of its own takes the place of these.

### Resources download and resources.key

Players' launchers download the resources' client files before the game starts (`/vimp/files.json` and
`/vimp/file/<sha256>` on the game's TCP port; with `sv_password`, only with the password), sealed with the key in
`resources.key` beside `server.cfg`, made the first time. Back it up and keep it private: a new key makes every
player download again. More in [docs/HOSTING.md](docs/HOSTING.md#6-resources-and-resourceskey).

## Build from source

### Needs

- Rust (cargo) and Visual Studio 2022 Build Tools with CMake (MSVC).
- ViceHook from the `larp-support` branch of [ACDevkit/vicehook](https://github.com/ACDevkit/vicehook) (MIT).
  `tools\fetch-vicehook.ps1` gets it the way a release does (the commit `release.yml` pins, with
  `third_party\vicehook-patches` applied) and builds it in `vicehook` beside this repo (or `-Dest <folder>`).
- libopus for the voice chat: `tools\fetch-opus.ps1`.
- The example server, a submodule (`server-data`, from [VI-MP/server-data](https://github.com/VI-MP/server-data)):
  clone with `--recurse-submodules`, or run `git submodule update --init` once. The server's tests and
  `tools\package-release.ps1` read it.
- Only for client JavaScript (`-DVIMP_JS=ON`, as the release builds it): V8, with `tools\fetch-v8.ps1`
  ([docs/JAVASCRIPT.md](docs/JAVASCRIPT.md)).
- Only for C# (`-DVIMP_CSHARP=ON`, as the release builds it): the .NET 10 SDK. `tools\build.cmd` then builds the
  server's C# host into `target\release\cs`, and a client built with C# gets its API in a `cs` folder
  ([docs/CSHARP.md](docs/CSHARP.md)).
- For a release: Node.js and the .NET runtime, with `tools\fetch-node.ps1` and `tools\fetch-dotnet.ps1`. They and
  V8 go into the release's runtimes zip (`VI-MP-runtimes-v<version>-x64.zip`), apart from the main zip, so updates
  stay small; whoever turns JavaScript or C# on extracts it once into the VI:MP folder.

### Build and install

```
powershell -ExecutionPolicy Bypass -File tools\fetch-vicehook.ps1 -Dest C:\vicehook
powershell -ExecutionPolicy Bypass -File tools\fetch-opus.ps1
tools\build.cmd C:\vicehook
tools\install.cmd C:\larp C:\vicehook
```

```text
  tools\build.cmd <ViceHook folder>
     |
     +-- cargo build --release ........ target\release\vimp.exe, vimp-server.exe, vimp-bot.exe
     +-- cargo test --release
     +-- cmake client\ (x64) .......... build\client\Release\vimp.asi
```

`install.cmd` copies `ViceHook.dll`, `vimp.asi` and `vimp.ini` into `<larp>\mods\`. To take VI:MP out, delete those
three files. A `vimp.exe` built from the repo does the same by itself when its window opens
(`target\release\vimp.exe`: double click, or `vimp window` from a terminal).

The release zip is built by `.github/workflows/release.yml` on GitHub; the same zip can be built by hand with
`tools\package-release.ps1 -Version <version> -ViceHook <ViceHook folder>` (it lands in `dist\`). See
[docs/UPDATES.md](docs/UPDATES.md).

### Test on one PC

```
tools\test-bots.cmd
```

starts `vimp-server` on 127.0.0.1:7788 and three bots that wait for you, then walk in circles a few metres from where
you stand. Start the game; the badge in the corner turns green and the player list (F3) shows them once they are
there. `<larp>\mods\vimp.log` says what the client did; the server window prints joins, leaves and traffic.

## Repository layout

```text
VI-MP/
|-- client/         vimp.asi, the in-game client (C++, a ViceHook plugin), vimp.ini.example
|-- server/         vimp-server, the dedicated server (Rust; Lua resources through mlua)
|-- proto/          the wire protocol both sides share
|-- cli/            vimp.exe: the launcher window and the `vimp` command line
|-- launcher/       the launcher's page (HTML, CSS, JS)
|-- bot/            vimp-bot, test players
|-- packaging/      what the release zip adds: server.cfg.example, README-RELEASE.txt
|-- examples/       other ways to run the server (Pterodactyl)
|-- tools/          build, install, fetch ViceHook, libopus and V8, package a release, test scripts
|-- server-data/    the example server and its default resources (submodule: VI-MP/server-data)
|-- testdata/       test configs and recordings
|-- docs/           hosting, protocol, resources, FiveM compatibility, UI, voice, security, updates, releases
|-- design/         identity sources and screenshots
|-- assets/fonts/   Barlow, Barlow Condensed, Mr Dafoe
`-- third_party/    CfxLua, mlua-sys, ViceHook patches, licences
```

| Document | About |
|---|---|
| [docs/NATIVES.md](docs/NATIVES.md) | GTA VI natives & CFX/VI:MP API reference ([vimp.app/natives](https://vimp.app/natives)) |
| [docs/SERVER-API.md](docs/SERVER-API.md) | Server API, events, console & chat commands, ACE and `server.cfg` convars |
| [docs/CLIENT-API.md](docs/CLIENT-API.md) | Client API, game helpers, NUI, voice, F8 console and `vimp.ini` settings |
| [docs/CONSOLE.md](docs/CONSOLE.md) | The in-game F8 console and `resmon` profiler |
| [docs/FIVEM-COMPAT.md](docs/FIVEM-COMPAT.md), [docs/FIVEM-NATIVES.md](docs/FIVEM-NATIVES.md) | What of FiveM works, counted from the code |
| [docs/RESOURCES.md](docs/RESOURCES.md), [docs/NUI.md](docs/NUI.md) | Resources, scripts and their pages |
| [docs/JAVASCRIPT.md](docs/JAVASCRIPT.md) | JavaScript: server in Node.js (`vimp_js`), client in V8 (`VIMP_JS`); both off by default |
| [docs/CSHARP.md](docs/CSHARP.md) | C# in .NET: server (`vimp_csharp`), client (`VIMP_CSHARP`, `cs`); both off by default |
| [docs/PROTOCOL.md](docs/PROTOCOL.md) | The wire protocol |
| [docs/RUNTIMES.md](docs/RUNTIMES.md) | The game layers ("builds") VI:MP runs under |
| [docs/UI.md](docs/UI.md), [docs/IDENTITY.md](docs/IDENTITY.md) | The in-game interface and the identity |
| [docs/VOICE.md](docs/VOICE.md) | Voice chat |
| [docs/HOSTING.md](docs/HOSTING.md) | Hosting a server, step by step |
| [docs/MASTERLIST.md](docs/MASTERLIST.md) | The public server list |
| [docs/UPDATES.md](docs/UPDATES.md) | Updates, channels, how a release is made |
| [docs/SECURITY.md](docs/SECURITY.md) | Security and trust |
| [docs/TRANSLATING.md](docs/TRANSLATING.md) | The launcher in your language: add or fix a translation |
| [docs/releases/](docs/releases/) | The notes of every release |

## Community

```text
  Discord ....... https://discord.gg/PAAVfqVw6M
  Fluxer ........ https://fluxer.gg/d1mOVKb1
  GitHub ........ https://github.com/VI-MP/VI-MP
  Website ....... https://vimp.app
```

The same links are in the launcher's footer. Bugs and ideas go to
[GitHub issues](https://github.com/VI-MP/VI-MP/issues); security problems as
[docs/SECURITY.md](docs/SECURITY.md) says, not in a public issue.

The launcher speaks English, Español, Português (Brasil), Français and Deutsch. Another language is one JSON file:
[docs/TRANSLATING.md](docs/TRANSLATING.md) shows how.

## License

Copyright (C) 2026 VI:MP contributors.

VI:MP is free software: you can redistribute it and/or modify it under the terms of the GNU General Public License as
published by the Free Software Foundation, either version 3 of the License, or (at your option) any later version. It
comes with no warranty; see [LICENSE](LICENSE) for the full text. Releases published before this change were under
the MIT license and stay under it.

What it builds on (full notices in [THIRD_PARTY.md](THIRD_PARTY.md)):

- ViceHook, MIT (Ethan Aldrich; `larp-support` branch by ACDevkit). Not included: build it yourself.
- CfxLua (Lua 5.4 with FiveM's syntax, from citizenfx/lua) and GLM, MIT, in `third_party/cfxlua`.
- Native names and ids: the GTA VI NativeDB of ScriptHook VI, CC BY 4.0, via ViceHook (`client/natives_fivem.inc`).
- SixM, MIT: the ban list (`server/src/bans.rs`) is adapted from it.
- Barlow, Barlow Condensed and Mr Dafoe typefaces, SIL Open Font License 1.1 (`assets/fonts`).
- FiveM (LGPL v2, taken as GPL): the limits on events from clients (`server/src/ratelimit.rs`) are ported from it.
- vimp (gecko-vimp), GPL-3.0-or-later: the vehicle table guard, one controller per game, how PvP hits are judged,
  carried weapons on a copy's body, gadget use, pointing, and the default resources `playerblips`, `hardcap`,
  `sessionmanager` and `spawnmanager` are ported from it.
- ReVIved-MP, GPL-3.0-or-later: the sync of a car's look and state, weapons and clothes on copies, and the PvP
  rules and shots are ported from it.
- viper, GPL-3.0-or-later: giving a copy its weapon and clothes is ported from it.
- Other ideas, not code, come from FiveM/OneSync, alt:V and gta6-coop (MIT).

No game files are included. Grand Theft Auto and Rockstar Games are trademarks of Take-Two Interactive.

## Credits

VI:MP is made by its community. Thanks to everyone who has sent code, tests and ideas:

- [@bcortezf](https://github.com/bcortezf): started VI:MP and leads it; most of the core, the sync, the server and
  the releases.
- [@Atomik0](https://github.com/Atomik0): the launcher and its design, the resource hub (resources.vimp.app),
  vimp.app, the website's guides, the release process and much of the sync work.
- [@ultimateroleplayragemp](https://github.com/ultimateroleplayragemp): script events and natives for servers
  (`chatMessage`, `SetPlayerModel`, `SetPlayerDisplayName`, weapons, deaths), turning off the built-in interface,
  server icons, banners, regions and long names in the list, outfit fixes, the full map in freeroam.
- [@marquezlale-creator](https://github.com/marquezlale-creator): smoother remote players on foot, sync settings from
  the server, pages that behave like a game's interface, opening links from pages, the passenger key.
- [@CardoneZ](https://github.com/CardoneZ): the Windows installer, `vimp://` links, the OFFICIAL badge, Favorites and
  Recent tabs, the launcher at small window sizes.
- [@zGxgTa](https://github.com/zGxgTa): JavaScript and C# for resources.
- [@SirKingg](https://github.com/SirKingg): chat moderation, ACE permission fixes, safe UTF-8 in the SQL layer.
- [@BIGxMIGS](https://github.com/BIGxMIGS): `SetPlayerOutfitItem`, changing one piece of the player's clothes.
- [@T0YY](https://github.com/T0YY): a fix to how the game's outfit functions are called.

Want to be on this list? See [AGENTS.md](AGENTS.md) for how a change gets in: branch from `develop` and open a pull
request.
