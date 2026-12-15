# VI:MP — install and play

**Multiplayer for GTA VI, in the spirit of FiveM and alt:V.** A dedicated server holds the players, and a client
plugin (`vimp.asi`) runs in each game: shared world, vehicles, chat, voice, and FiveM-style Lua resources
(`fxmanifest.lua`, `server.cfg`, events, exports, state bags).

This page is the install guide. Everything else lives in [docs/](docs/): [hosting a server](docs/HOSTING.md),
the [wire protocol](docs/PROTOCOL.md), the [F8 console](docs/CONSOLE.md), [voice](docs/VOICE.md),
[game layers](docs/RUNTIMES.md), [security](docs/SECURITY.md) and the [release notes](docs/releases/).

```text
  Game:   GTA VI, Xbox Series 1.0.2.1 (game_scarlett_master.exe), under a layer: larp, VODKA, VIctory or Darner
  System: Windows 10 / 11, 64-bit
  Ports:  7788 TCP + UDP (the server and the game)
  Files:  ViceHook.dll, vimp.asi, vimp.ini  ->  the layer's mods folder
```

VI:MP is a fan project. It is not affiliated with, endorsed by or connected to Rockstar Games or Take-Two
Interactive. It contains no game files and no game code: you need your own copy of the game and a layer that
starts it (larp is the one VI:MP is tested on; the others should work, untested — see [docs/RUNTIMES.md](docs/RUNTIMES.md)).

## 1. Install with the launcher (the easy way)

1. Download the latest `VI-MP-v<version>-windows-x64.zip` from
   [Releases](https://github.com/VI-MP/VI-MP/releases) and unzip it anywhere, for example `C:\Games\VI-MP`.
   Keep the files together.
2. Double-click `vimp.exe`. The first time, a quick setup asks which build you play with (larp, VODKA, VIctory
   or Darner), its folder, the game exe if the build does not know it, and your player name.
3. The window puts `ViceHook.dll` and `vimp.asi` (the ones beside it) into the layer's `mods\` folder, and
   `vimp.ini` the first time; it does it again before each Connect when they are missing or another version.
4. Pick a server in the list (public servers from the masterlist, the ones you added, the ones on this PC and on
   your local network), or type `IP:port` in "Direct connect". Press **Connect** (or Enter): you land in
   freeroam.

**Host server** in the same window sets up a server on this PC (name, port, password, max players, resources)
and runs it while the window is open. For a server players can reach, see [docs/HOSTING.md](docs/HOSTING.md).

### From a terminal

```
vimp config larp C:\larp          the layer's folder
vimp config name YourName
vimp config game C:\larp\game_scarlett_master.exe   (only if the build does not know it)
vimp servers add Home 192.168.1.10
vimp play Home                    copies the client in, starts the game connected
```

`vimp help` lists everything. A `vimp.exe` built from the repo (`target\release`) works the same; it does not
update itself (the released one does, from this repo's [releases](https://github.com/VI-MP/VI-MP/releases)).

## 2. Install by hand (from a build)

If you built the files yourself (section 4) or keep them somewhere else, the game needs three files in the
layer's `mods\` folder — for larp that is `<larp>\mods`, beside `bin`:

| File | What it is | From |
|---|---|---|
| `ViceHook.dll` | the script hook and `.asi` loader | the ViceHook build ([docs/RUNTIMES.md](docs/RUNTIMES.md)) |
| `vimp.asi` | the VI:MP client plugin | `build\client\Release\vimp.asi` |
| `vimp.ini` | the client's settings (created on first start) | `client\vimp.ini.example` |

`tools\install.cmd <larp root> <ViceHook folder>` copies the three files for you.

**A layer that loads no mods folder** (an older larp, some VIctory forks): put ViceHook's loader
`xinput1_4.dll` beside the layer's program instead — the release zip carries it in `loader\`. Windows takes the
copy beside the program first; the loader hands XInput on to the system's and loads `mods\ViceHook.dll`.
Never overwrite another mod's `xinput1_4.dll`. Details in [docs/RUNTIMES.md](docs/RUNTIMES.md).

## 3. In the game

```text
  +--------+--------------------------------------------------------------+
  |  F2    |  settings menu: interface, chat, voice (saved to vimp.ini)   |
  |  F3    |  show / hide the player list                                 |
  |  M     |  the quick-join menu: pick another server in place           |
  |  T     |  text chat (Enter sends, Esc closes)                         |
  |  N     |  hold to talk (or "Open microphone" in F2)                   |
  |  G     |  get in a car as a passenger                                 |
  |  /help |  the chat commands: yours and the server's                   |
  +--------+--------------------------------------------------------------+
```

Freeroam starts from a new game with its prologue ended, at the server's spawn point; VI:MP uses a data folder
of its own (`<larp>\vimp\<name>\data`), cleared of saves before each start, so your story save is never touched.
Every `vimp.ini` option is in [client/vimp.ini.example](client/vimp.ini.example).

**If something does not work**, look at the logs before anything else:

| Log | Where | Says |
|---|---|---|
| `vimp.log` | `<larp>\mods\vimp.log` | what the client did: connection, resources, errors |
| `ViceHook.log` | beside `ViceHook.dll` | what the hook did: the game it found, plugins loaded, overlay |
| the server console | the `vimp-server` window | joins, leaves, resource errors |

## 4. Build from source

Needs: Rust (cargo), Visual Studio 2022 Build Tools with CMake (MSVC), and Windows.

```
powershell -ExecutionPolicy Bypass -File tools\fetch-vicehook.ps1 -Dest C:\vicehook
powershell -ExecutionPolicy Bypass -File tools\fetch-opus.ps1
tools\build.cmd C:\vicehook          cargo build + cargo test + cmake client
tools\install.cmd C:\larp C:\vicehook
```

```text
  tools\build.cmd <ViceHook folder>
     +-- cargo build --release ...... target\release\vimp.exe, vimp-server.exe, vimp-bot.exe
     +-- cargo test --release
     +-- cmake client\ (x64) ........ build\client\Release\vimp.asi
```

ViceHook comes from the `larp-support` branch of [ACDevkit/vicehook](https://github.com/ACDevkit/vicehook) (MIT);
`tools\fetch-vicehook.ps1` gets the pinned commit with the patches from `third_party\vicehook-patches` applied.
The Rust crates also build and test on Linux; the client and the launcher need Windows.

### Test on one PC

```
tools\test-bots.cmd
```

starts `vimp-server` on 127.0.0.1:7788 and three bots that wait for you, then walk in circles a few metres from
where you stand. Start the game: the badge in the corner turns green and the player list (F3) shows them once
they are there.

## 5. Host a server

`vimp-server` is the dedicated server (Rust; Lua resources through mlua). The short version — ports, firewall,
`server.cfg`, passwords, ACE, the public list, Pterodactyl — is [docs/HOSTING.md](docs/HOSTING.md), step by
step. A minimal `server.cfg` (copy `packaging\server.cfg.example`):

```
endpoint_add_udp "0.0.0.0:7788"
endpoint_add_tcp "0.0.0.0:7788"

set sv_hostname "My VI:MP server"
set sv_maxclients 32

ensure sessionmanager
ensure spawnmanager
ensure hardcap
ensure chat
ensure playerlist
ensure playernames
ensure playerblips
```

```
vimp-server --bind 0.0.0.0:7788 --name "My VI:MP server" --cfg server.cfg
```

Without `--bind` it listens on this PC only. Players' launchers download the resources' client files from the
server before the game starts; the resources themselves are FiveM-style folders beside `server.cfg`
([docs/RESOURCES.md](docs/RESOURCES.md)).

## Repository layout

```text
VI-MP/
|-- client/         vimp.asi, the in-game client (C++, a ViceHook plugin), vimp.ini.example
|-- server/         vimp-server, the dedicated server (Rust; Lua resources through mlua)
|-- proto/          the wire protocol both sides share
|-- cli/            vimp.exe: the launcher window and the `vimp` command line
|-- launcher/       the launcher's page (HTML, CSS, JS)
|-- bot/            vimp-bot, test players
|-- server-data/    the example server: server.cfg and the default resources (a submodule)
|-- packaging/      what the release zip adds: server.cfg.example, README-RELEASE.txt
|-- tools/          build, install, fetch ViceHook and libopus, package a release, test scripts
|-- docs/           hosting, protocol, resources, FiveM compatibility, UI, voice, security, updates
`-- third_party/    CfxLua, mlua-sys, ViceHook patches, licences
```

## License

Copyright (C) 2026 VI:MP contributors.

VI:MP is free software: you can redistribute it and/or modify it under the terms of the GNU General Public
License as published by the Free Software Foundation, either version 3 of the License, or (at your option) any
later version. It comes with no warranty; see [LICENSE](LICENSE) for the full text.

What it builds on: ViceHook (MIT), CfxLua and GLM (MIT), the GTA VI NativeDB via ViceHook (CC BY 4.0), and
portions of SixM, vimp (gecko-vimp), ReVIved-MP and viper (GPL-3.0-or-later) — full notices in
[THIRD_PARTY.md](THIRD_PARTY.md). No game files are included. Grand Theft Auto and Rockstar Games are
trademarks of Take-Two Interactive.

## Community

Discord: <https://discord.gg/PAAVfqVw6M> · Fluxer: <https://fluxer.gg/d1mOVKb1> ·
GitHub: <https://github.com/VI-MP/VI-MP> · Website: <https://vimp.app>

Bugs and ideas go to [GitHub issues](https://github.com/VI-MP/VI-MP/issues); security problems as
[docs/SECURITY.md](docs/SECURITY.md) says, not in a public issue.
