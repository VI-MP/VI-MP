# Sync Plan In-Game Test Checklist (S35)

Every new feature in Phases 0–6 ships **OFF by default** in `server.cfg` (and `vimp.ini`) until tested in-game and verified via its 60-second `vimp.log` counter line. Editing **`server.cfg` alone is enough** — all client sync/transport convars below replicate automatically (both `set` and `setr` work) and all `HELLO_*` capabilities are negotiated by the server without touching `vimp.ini`. Once a feature passes its two-player test with zero errors, flip its default to `on` in the next beta.

## Chat moderation

With two players, the `admin` and `chat` resources, and ACE rights for a moderator, verify `/mute` blocks the
target's ordinary chat while commands, voice and another player's chat still work. Verify `/unmute` restores chat.
Reconnect the target and verify its chat mute is gone. Repeat with an older compatible client. Custom resource
communication is not covered.

## Phase 0 — Network Transport & Scheduling (N1–N12)

| Id | `server.cfg` convar | Default | How to test | Pass criteria |
| --- | --- | --- | --- | --- |
| N1 | always on (`NET_BATCH`) | on | Join with 2+ players, inspect `net:` / `vimp-netbench` | Multi-item `REL_BATCH` & piggybacked ACKs; zero stalls |
| N2 | always on (retransmit timer, fast retransmit) | on | Test over lossy internet / `vimp-netbench --profile bad` | Lower event p99 and join time; zero stuck items |
| N3 | always on (`NET_QUANT`) | on | 2+ players driving & walking | ~29% lower `down_kbps`, no position jitter |
| N4 | removed (snapshot delta measured worse, see `docs/NETBENCH-PHASE0.md`) | - | - | - |
| N5 | always on; `set vimp_net_budget_kbps 256` tunes it | `512` | 32–64 bots + NPCs | Bandwidth stays near budget; near players stay smooth |
| N9 | `set vimp_delay_max_ms 700` | `400` | High-jitter/loss client | Lower `past_newest_%` and vehicle error |
| N10 | removed (congestion control measured worse, see `docs/NETBENCH-PHASE0.md`) | - | - | - |
| N11 | `set vimp_max_dgram_bytes 1200` | `1200` | Default MTU | No fragmentation |
| N12 | always on (`NET_TOKEN`) | on | Normal play + spoofed UDP packet | `spoof_dropped` increments on forged packet; normal play unaffected |

## Phase 1 — Cheap & Visible (S1–S8)

| Id | `server.cfg` convar | Default | 60 s log prefix | In-game test |
| --- | --- | --- | --- | --- |
| S1 | `set vimp_npc_outfit_ref 1` | `0` | `npcs:` | Already in develop; verify NPC copies match original clothes |
| S1b | `set vimp_player_outfit_ref 1` (off by default: `0`) | `1` | `outfit:` | Two players on NPC models (`SetPlayerModel`): each sees the other fully dressed, `outfit: player N: dressed from its outfit asset`; change clothes and the copy follows |
| S2/S3 | `set vimp_world on` | `on` | `world:` | Already in develop; verify `worldtime` and `worldweather` sync |
| S4 | `set vimp_object_sync on` | `off` | `objects:` | Break a street object; second player joins late and sees it broken |
| S5 | `set vimp_ped_activity_sync off` to turn it off | `on` (`ped_activity_sync`) | `activity:` | A resource starts a scenario on the player (`TaskStartScenarioInPlaceHash`); the copy plays it where it stands and stops when the player leaves it |
| S6 | `set vimp_veh_horn on`, `set vimp_veh_indicators on`, `set vimp_veh_engine on`, `set vimp_veh_siren on` | `off` | `veh polish:` | Honk, toggle indicators, engine, siren audio on remote car copy |
| S7 | `set vimp_veh_radio on` | `off` | `veh polish:` | Switch radio station as driver; verify station synced |
| S8 | `set vimp_veh_locks on` | `off` | `veh polish:` | Lock/unlock doors, open hood/trunk; verify copy matches |

## Phase 2 — NPC Behavior & Handover (S9–S12)

| Id | `server.cfg` convar | Default | 60 s log prefix | In-game test |
| --- | --- | --- | --- | --- |
| S9 | `set vimp_npc_reactions on` | `off` | `npcs:` | Knock down or scare a shared NPC; remote copy reacts |
| S10 | `set vimp_npc_handover on` | `off` | `npcs:` | Owner walks away or disconnects; nearby player takes over NPC without respawn |
| S11 | `set vimp_npc_dedup on` | `off` | `npcs:` | Two players walk into same crowd; verify no double-spawned identical peds |
| S12 | `set vimp_npc_in_vehicles on` | `off` | `npcs:` | NPC seated in shared vehicle appears seated in remote copy |

## Phase 3 — Shared Traffic (S13–S16)

| Id | `server.cfg` convar | Default | 60 s log prefix | In-game test |
| --- | --- | --- | --- | --- |
| S13 | `set vimp_traffic_sync on` (`set vimp_traffic_max 12`, `set vimp_traffic_radius 150`) | `off` | `traffic:` | Driven ambient traffic shared up to `vimp_traffic_max` (12) |
| S14/S15 | `set vimp_parked_sync on` (`set vimp_parked_max 16`) | `off` | `traffic:` | Parked cars shared up to `vimp_parked_max` (16); entering one matches existing entity |
| S16 | `set vimp_traffic_handover on` | `off` | `traffic:` | Owner drives away; nearby player takes over traffic vehicle |

## Phase 4 — Police & Crime (S17–S21)

| Id | `server.cfg` convar | Default | 60 s log prefix | In-game test |
| --- | --- | --- | --- | --- |
| S17/S20/S21 | `set vimp_crime_sync on` (optional per-item overrides: `vimp_wanted_sync`, `vimp_robbery_sync`, `vimp_alarm_sync`) | `off` | `crime:` | Gain wanted stars (`NODE_WANTED`), trigger car alarm / robbery / register loot; late joiner sees state, double-loot blocked |
| S18/S19 | `set vimp_npc_combat_sync on` | `off` | `npcs:` | Armed/police NPCs show weapon and shots |

## Phase 5 — Player & Vehicle Polish (S22–S31)

| Id | `server.cfg` convar | Default | 60 s log prefix | In-game test |
| --- | --- | --- | --- | --- |
| S22 | `set vimp_reload_sync off` to turn it off | `on` (client default, `reload_sync` in `vimp.ini`) | `polish:` | Reload weapon; remote copy plays reload |
| C7 | `set vimp_melee_guarded on` to try it | `off` (`melee_guarded`) | `melee: guard` | Let another player punch you: you see their copy throw the blows; your health drops only by their real hits; if their copy grabs you it lets go at once (`melee: guard: we are grabbed`) |
| S23 | `set vimp_driveby_sync off` to turn it off | `on` (`driveby_sync`) | `polish:` | Aim from a car; the copy leans out and aims at the same point (`TASK_DRIVE_BY`), stops when the player does, stays seated. Its shots are seen and heard from the car (`shot: ... fires from its car`) |
| L6–L8 | `set vimp_loadout_sync off`, `set vimp_gadget_sync off`, `set vimp_point_sync off` to turn them off | `on` (`loadout_sync`, `gadget_sync`, `point_sync`) | `gear:` | The copy carries the player's weapons on its body; binoculars raised and a lit flashlight show; holding B on foot points |
| L12 | `set vimp_look_sync off` to turn it off | `on` (`look_sync`) | `look:` | Stand still and turn the camera left and right: the copy turns its head that way (not while aiming, in a vehicle, or with the camera behind you) |
| F15 | `set vimp_teleport_mark off` to turn it off | `on` (`teleport_mark`) | `teleport:` | Teleport (script, respawn): the copy appears there without sliding the way |
| F16 | `set vimp_block_slowmo off` to allow it | `on` (`block_slowmo`) | `slowmo:` | Caps Lock (the special ability), Shift or the weapon wheel never slow the game down in a session; the log says which button the game read (`Caps Lock down: ...`) and the keys down when the world slowed |
| S24–S26 | `set vimp_veh_bikes on`, `set vimp_veh_boats on`, `set vimp_veh_aircraft on` | `off` | `polish:` | Ride bike, boat, heli/plane with 2 players |
| F10 | `set vimp_down_sync off` to turn it off | `on` (`down_sync`) | `stance:` | Get knocked down (a car, a fall, a blow): the copy falls too and gets up when you do, where you are (`goes down (ragdoll)`, `is down`, `gets up`) |
| S27 | `set vimp_veh_damage_sync on` | `off` | `polish:` | Crash car; deformation/detached parts synced |
| S28 | `set vimp_ped_props_sync on` | `off` | `polish:` | Held props / hair / overlays synced |
| S29 | `set vimp_injured_walk_sync off` to turn it off | `on` (`injured_walk_sync`) | `polish:` | Drop under 30 % health; the copy walks injured (native unchecked: a fault turns it off and logs it) |
| F17 | `set vimp_ladder_sync off` to turn it off | `on` (`ladder_sync`) | `ladder:` | Climb a ladder up and down: the copy climbs it with the ladder animation, not walking in the air or jumping up it |
| S30 | `set vimp_projectile_sync on` | `off` | `polish:` / `boom:` | Throw grenade; projectile and explosion seen by both |
| S31 | `set vimp_parachute_sync off` to turn it off | `on` (`parachute_sync`) | `polish:` / `stance:` | Jump: the copy free falls (`TASK_SKY_DIVE`); open the chute: it opens its own (`TASK_PARACHUTE`); it lands and walks again |

## Phase 6 — Stability & Diagnostics (S32–S34)

- **S32**: `cargo test -p vimp-server --test sim soak_one_hour_keeps_counters_bounded` passes (1 simulated hour, bounded queues & tables).
- **S33**: 32- and 64-player runs verified in `docs/NETBENCH-PHASE0.md`.
- **S34**: Set `set vimp_sync_scoreboard on` in `server.cfg` and press **F4** in game (`scoreboard_key` in `vimp.ini`, default `F4`) to log a live `scoreboard(F4):` summary of RTT, remotes, vehicles, NPCs, traffic, objects, and crime state.

## Phase 7 — Global Player Map Blips (S35)

Keep the feature off unless the server intentionally shares every live player's position with every participating
client. With two players and `ensure playerblips`, set `vimp_global_blips on`; put the players farther apart than
`vimp_range` and verify each sees a coordinate blip for the other. Walk into and back out of range and verify the
marker changes between the coordinate blip and the nearby-copy blip without duplication. Kill/respawn, disconnect,
and stop/restart `playerblips`; verify dead, stale, departed, and disabled-resource markers disappear. Check
`vimp.log` for the 60-second `blips: global summary` counters and zero errors. Repeat with an older client: it must
not receive `GLOBAL_BLIPS` datagrams. This game-level test remains required before enabling the convar by default.

## Experimental fast respawn

Use isolated, backed-up data and a rollback client. With server policy absent or `off`, or the F2 personal
option off, verify the normal sequence and no resurrection call. Enable `setr vimp_fast_respawn "death"` and
the F2 option, then test repeated deaths on stationary ground, the panel and fade, actual controls, camera
and collision, and delayed game death screens. Repeat with chat, focus, NUI pages, disconnect, policy disable,
water, vehicles, falls and more than one player. Confirm cancellation never issues another call for the same
death. The feature does not place players at the configured server spawn.
