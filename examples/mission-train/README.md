# Mission train example

An optional client resource showing how to list loaded GTA VI train configurations (`GetTrainConfigs`), check pool
capacity (`CanCreateMissionTrain`), spawn an on-demand mission train on the nearest rail track (`CreateMissionTrain`),
drive it manually (forward, reverse, brake, doors, whistle), automatically lower approaching railroad drawbridges
(`DoesWorldMechanismExist`, `GetWorldMechanismBool`, `SendWorldMechanismSignal`), and delete the full consist cleanly
(`DeleteMissionTrain`).

## Setup

1. Copy `mission_train/` into your server's `resources/` folder and add `ensure mission_train` to `server.cfg`.
2. If you want **no ambient AI trains** so only player-spawned trains run on the rails, set `set vimp_worldsync off`
   in `server.cfg` (the default on a fresh server).
3. Join the server and use one of the commands below in chat or the client console (F8):

| Command | What it does |
|---|---|
| `/trainconfigs` | Prints all loaded train configurations (`index`, `hash`, `cars`, `model`, `speed`) to the client console. |
| `/spawntrain metro` | Teleports to Vice City Central elevated metro track and spawns a 4-car `metrotrain2` consist. |
| `/spawntrain amloco` | Teleports to Vice City Central ground railway and spawns a 4-car AmLoco (`train` + `traincar2`) consist. |
| `/spawntrain freight` | Teleports to Vice City Central ground railway and spawns a 3-car `freight` + `freightcar` consist. |
| `/spawntrain <index\|0xhash>` | Spawns that specific configuration near your current position (must be close to a rail track). |
| `/deletetrain` | Stops driving and deletes the spawned train consist cleanly (`DeleteMissionTrain`). |

## Controls while driving

- **W / S** (`+mtrain_accel` / `+mtrain_brake`, plus controller throttle/brake): smooth acceleration, service brake to `0 km/h`, and reverse once stopped.
- **Space** (`+mtrain_ebrake`): emergency brake to a stop.
- **Q / E / G** (`mtrain_doors_l` / `mtrain_doors_r` / `mtrain_doors_all`): open / close left, right, or all carriage doors while stopped (includes all 12 sliding leaves on `metrotrain2`).
- **H** (`mtrain_whistle`): sound train whistle (`TriggerTrainWhistle`).
- **F** (`mtrain_seat`): exit onto the platform when stopped (opening the platform-side doors automatically), or board the cab again within 15 m.

Stopping or restarting the resource automatically deletes the active mission train.
