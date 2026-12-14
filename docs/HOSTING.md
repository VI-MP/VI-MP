# Host your own VI:MP server

This guide takes you from nothing to a server other people can join, and optionally to the launcher's **Public**
tab. Every setting the server reads is in [packaging/server.cfg.example](../packaging/server.cfg.example); this page
is the path through them.
The same guide is on [vimp.app/host](https://vimp.app/host).

- [What you need](#what-you-need)
- [1. Start a server](#1-start-a-server)
- [2. Let players in: ports, firewall, router](#2-let-players-in-ports-firewall-router)
- [3. server.cfg](#3-servercfg)
- [4. Password, admins, kick and ban](#4-password-admins-kick-and-ban)
- [5. Show it in the Public tab](#5-show-it-in-the-public-tab)
- [6. Resources and resources.key](#6-resources-and-resourceskey)
- [7. Versions and updates](#7-versions-and-updates)
- [Pterodactyl and Linux](#pterodactyl-and-linux)
- [Backups](#backups)
- [When something goes wrong](#when-something-goes-wrong)

## What you need

- **Windows 10 or 11, 64-bit**, with the VI:MP release (the installer or the zip from
  [GitHub Releases](https://github.com/bcortezf/VI-MP/releases)): it has `vimp-server.exe`. The server does **not**
  need the game: a PC or VPS without GTA VI can host. To play on the same PC you host on, you need the game as usual.
- **Or Linux**, building `vimp-server` from source (Rust and `g++`), as the [Pterodactyl egg](#pterodactyl-and-linux)
  does. `curl` must be installed for the Public tab.
- **One port**, 7788 by default, open for **UDP and TCP** (below).
- Very little machine: the running server uses a few MB of RAM and little CPU. Upload bandwidth grows with the
  number of players near each other; a home connection is fine for a group of friends.

## 1. Start a server

### From the launcher (easiest)

Open VI:MP, go to **Host server**, fill in the name, port, who can join, max players, password, spawn and the
resources to start, and press **Save & start**. It writes a FiveM-style `server.cfg` in `%APPDATA%\ViMP\server\`
(with its `resources\` folder and `server.log`) and runs `vimp-server` while the window is open. The tab shows a
green mark while it runs.

Pick **Who can join: Network and internet** for anyone but you to see it. **This PC** listens on `127.0.0.1` only:
good for testing, invisible to everyone else.

### From a terminal (dedicated, always on)

The zip has a ready example in `server\` (a `server.cfg` with the default resources):

```
vimp-server --cfg server\server.cfg --bind 0.0.0.0:7788
```

or `vimp host --cfg <file>` to run the launcher's file without the window. Flags win over the cfg:

```text
  vimp-server [--bind 127.0.0.1:7788] [--max 32] [--range 300] [--hz 20] [--name VI:MP]
              [--spawn x,y,z[,heading]] [--password P] [--cfg server.cfg] [--resources dir]
```

Without `--bind` (or `endpoint_add_udp` in the cfg) it listens on this PC only. The console prints
`VI:MP server "<name>" ... on 0.0.0.0:7788` once it runs, and takes commands (below). To keep it running after you
log off, run it as a service or a scheduled task, or under a panel such as Pterodactyl.

## 2. Let players in: ports, firewall, router

The server uses **one port number for two protocols**:

| Protocol | Port | What for |
|---|---|---|
| UDP | 7788 | The game itself, voice chat, and the launcher's ping and player count |
| TCP | 7788 (the same number) | FiveM-style `info.json`, `players.json` and `dynamic.json`, the resources' client files the launcher downloads before joining (`/vimp/files.json`, `/vimp/file/<sha256>`), and the masterlist's check that the server is reachable |

Open **both**. With only UDP, players can still join, but the launcher cannot download the resources ahead (the
game then gets them over the game connection, which is slower) and the server never appears in the Public tab.

1. **Firewall.** The first time `vimp-server.exe` listens on `0.0.0.0`, Windows asks to allow it: allow it on
   private and public networks. If you missed the prompt, add an inbound rule for UDP and TCP 7788 in Windows
   Defender Firewall. On a VPS, open the port in the provider's firewall (security group) too.
2. **Router (home connection).** Forward UDP 7788 and TCP 7788 to the LAN address of the PC that hosts. If your
   provider uses CGNAT (your router's WAN address is not your public address), forwarding will not work: use a
   VPS, or a VPN such as Tailscale, ZeroTier or Radmin VPN and give players its address.
3. **Check it.** From another network, a friend types your public address in **Direct connect** (`IP:7788`, or just
   the IP for 7788). On your own network, the launcher's **Local** tab finds it by itself.

A different port works the same way: `endpoint_add_udp "0.0.0.0:30120"` (and `endpoint_add_tcp` with the same
number), and players add `:30120` to the address.

## 3. server.cfg

Same syntax as FiveM's: `set`/`setr`/`sets`, `ensure`/`start`, `exec`, `sv_hostname`, `sv_maxclients`,
`sv_password`, `endpoint_add_udp`/`endpoint_add_tcp`. A good start:

```
endpoint_add_udp "0.0.0.0:7788"
endpoint_add_tcp "0.0.0.0:7788"

set sv_hostname "My VI:MP server"
set sv_maxclients 32
sets tags "freeroam, english"

set vimp_pvp "opt-in"

ensure sessionmanager
ensure spawnmanager
ensure hardcap
ensure playerblips
ensure admin
```

The settings most servers touch (all of them, with defaults, are in
[server.cfg.example](../packaging/server.cfg.example) and the README's
[convar table](../README.md#servercfg)):

| Convar | Default | What it does |
|---|---|---|
| `sv_hostname` | `VI:MP` | The name in server lists |
| `sv_maxclients` | `32` | Most players at once (1 to 255) |
| `load_server_icon` | none | `load_server_icon icon.png`: a square PNG (96x96 is the usual; 16 to 256 a side, 64 KiB at most) the launcher shows before the name in its list. The path is relative to the cfg |
| `sets tags` | none | Shown next to the name in the list. `roleplay` (or `rp`), `racing` or `freeroam` among them sets the mode the launcher shows and filters by |
| `sets gametype` | none | The mode the launcher shows, when it is not one of those three: shown as written (for example `Survival`). A server that says neither is listed as freeroam |
| `vimp_pvp` | `on` | `on`, `opt-in` (`/pvp`), `teams` (`/team N`) or `off` |
| `vimp_world_mode` | `empty` | `empty`: players only; `local`: each game keeps its own people and traffic |
| `vimp_spawn` | the game's start | Where players start: `x,y,z[,heading]` |
| `vimp_range` | `300` | Metres within which players see each other (50 to 1000) |
| `vimp_tick_hz` | `20` | Snapshots a second (10 to 60) |
| `vimp_min_client_version` | `server` | The oldest game version let in ([below](#7-versions-and-updates)) |
| `vimp_server_log` | `off` | Keep the console in `server-logs/`, one file per start |
| `vimp_db` | `vimp.db` | Where resources keep their data (SQLite) |

VI:MP itself gives players no commands to make cars or teleport, and the `empty` world has no traffic: a freeroam
server that wants them adds a resource (`CreateVehicle`, `SetEntityCoords`), for example the trainer, `vimp-trainer`.
The default `admin` resource has `/tp` and `/bring`, for admins only.

Your own resources read their own convars: `set` is server-only, `setr` also reaches the players' games, `sets` is
also shown in the server list.

The console takes `start`/`stop`/`restart`/`ensure <resource>`, `refresh`, `say <text>`, `players`, and the kick
and ban commands below.

## 4. Password, admins, kick and ban

**Password.** `set sv_password "secret"` (or the launcher's Password field, or `--password`). Players type it when
they connect, the list shows the server as locked, and the resources' files are only handed out with it. The
password itself is never sent to the masterlist.

**Admins.** Give commands to a group and put players in it by license:

```
add_ace group.admin command allow
add_principal identifier.license:<their license> group.admin
```

To see a license, type `players` in the console while that player is in the game. The default `admin` resource
adds `/players`, `/tp`, `/bring` and `/announce`; each needs `command.<name>`, so you can also give them one by one
(`add_ace group.admin command.kick allow`).

**What resources take.** `resmon` in the server's console lists each resource with the milliseconds its Lua took in
the last second and its memory. Admins see the same in the game: F8, then `resmon` (it needs `command.resmon`, which
`command allow` above covers).

**Kick and ban.** In the console, or in the chat with a slash for players who have the ACE:
`kick <id> [reason]`, `ban <id|identifier> [minutes] [reason]` (no minutes or 0: for good),
`unban <identifier|#n>`, `banlist`. A ban covers the player's install (`license:`) and network address (`ip:`).
Bans are kept in `bans.json` beside `server.cfg`.

**Event limits.** Players' `TriggerServerEvent` calls are rate-limited as in FiveM (`rateLimiter_netEvent_*`,
`rateLimiter_netEventFlood_*`, `rateLimiter_netEventSize_*`). Raise them only if one of your resources really sends
that much: see the README's [Event limits](../README.md#event-limits).

## 5. Show it in the Public tab

Listing is **off by default**, so a private server never shows up by accident. To turn it on, add to `server.cfg`
(in the launcher: a convar `sv_master` with the value `1` under Convars):

```
set sv_master 1
```

The server then sends a small heartbeat to `masterlist.vimp.app` at start and about once a minute: its name, port,
player count, max players, version and whether it has a password. Nothing else. See
[MASTERLIST.md](MASTERLIST.md) for the exact contents.

The masterlist lists a server **only if it can reach it back on the TCP port**. So the server must listen on
`0.0.0.0` and TCP 7788 must be open from the internet, not only UDP. The console says what happened, one line when
it changes:

```
masterlist: listed (verified)
masterlist: heartbeat failed: ...
```

If it is listed but not verified, the TCP port is closed: check the firewall and the router. A server drops off the
list about two minutes after its last heartbeat. The list is also on [vimp.app](https://vimp.app/#servidores).

## 6. Resources and resources.key

Resources are FiveM-style folders (an `fxmanifest.lua` and Lua scripts) in `resources\` beside `server.cfg`,
started with `ensure <name>`. The default ones and how to write your own are in [RESOURCES.md](RESOURCES.md). The
launcher's **Resources** tab installs reviewed ones from [resources.vimp.app](https://resources.vimp.app) into your
Host server folder in one click.

**Players download them before the game starts.** When a player presses Connect, the launcher fetches the
resources' client files from your server's TCP port and keeps them in a cache, so the next join only downloads
what changed. That is one more reason the TCP port must be open.

**resources.key.** The files are sealed (encrypted) for that download and for the players' cache with a key the
server makes the first time it runs: `resources.key`, beside `server.cfg`. Only a player who joined gets the key,
so the cache folder and the HTTP port do not give your scripts away.

- **Back it up**, and copy it along when you move the server to another machine.
- **Keep it private**: whoever has it can open the sealed files. Do not put it in a public repository.
- **Losing or replacing it is not fatal**, but every player's cache for your server becomes useless and they
  download everything again.

A player who joined can still read the client scripts from the game's memory, as in any game that runs server
scripts: keep secrets in server scripts, which never leave your machine.

## 7. Versions and updates

**Release channels.** VI:MP has two: **Stable** (normal releases, `v0.2.9`) and **Beta** (pre-releases,
`v0.3.0-beta.2`). A server and its players should be on the same channel. Run the stable `vimp-server` for a public
server; run a beta one only if your players use the Beta channel (Settings > Updates > Channel). See
[UPDATES.md](UPDATES.md).

**Updating the server.** The launcher updates itself (and the `vimp-server.exe` beside it) but never replaces your
`server.cfg`, resources or anything else in the `server` folder. A dedicated server you run from a terminal: stop
it, put the new release's files in place, start it. Under Pterodactyl the egg updates by itself.

**Oldest game version let in.** `vimp_min_client_version` decides which players' games may join:

| Value | Who can join |
|---|---|
| `server` (default) | Games of this server's version or newer |
| `off` | Any version |
| a version, such as `0.2.9` | That version or newer |

A player with an older game is refused with a message to update. The launcher's "Play vX.Y.Z" in a server's
details lets them switch to the server's version.

## Pterodactyl and Linux

[examples/pterodactyl/](../examples/pterodactyl/) has an egg that builds `vimp-server` from source on the node and
follows a branch, the stable releases or the betas, plus a node updater that restarts servers (warning the players
first) when there is something new. One allocation is enough: the game uses its UDP port and the TCP port of the
same number. Give it 1 GB of RAM and 2 GB of disk for the build.

To build it by hand on Linux: install Rust and `g++`, then

```
git clone https://github.com/bcortezf/VI-MP.git
cd VI-MP
cargo build --release --locked -p vimp-server
./target/release/vimp-server --cfg /path/to/server.cfg --bind 0.0.0.0:7788
```

Check out a release tag (`git checkout v0.2.9`) for the version your players have.

## Backups

Everything that matters is beside `server.cfg`:

| File | What |
|---|---|
| `server.cfg` | Your settings |
| `resources\` | Your resources |
| `resources.key` | The key your resources are sealed with (private) |
| `bans.json` | Bans |
| `vimp.db` | What resources saved (KVP, database) |

## When something goes wrong

| Symptom | Look at |
|---|---|
| Friends cannot connect | The server listens on `0.0.0.0` (not "This PC"), the firewall rule, the router forward for **UDP**, and the address they type |
| "Downloading resources" is skipped and joining is slow | **TCP** 7788 is closed |
| Not in the Public tab | `sv_master 1`, and the `masterlist:` line in the console: "not verified" means TCP is closed from the internet |
| "Update" message when joining | The player's game is older than `vimp_min_client_version`: they update, or switch to the server's version |
| Everyone downloads all resources again | `resources.key` changed or was lost |
| A resource misbehaves | The console; `set vimp_server_log on` keeps it in files. `set vimp_client_logs on` keeps the players' game logs (they are told) |

Help: the [Discord](https://discord.gg/PAAVfqVw6M).
