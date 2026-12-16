# VI:MP protocol, version 2

UDP. One datagram is one message. Each one starts with the magic `VM` (2 bytes) and a type byte.
Numbers are little-endian; floats are IEEE f32 and must be finite. A string is a length byte (at most 32)
and that many UTF-8 bytes; *data* is a length byte (at most 200) and that many bytes.

- Reference implementation: `proto/src/lib.rs`, with the client side in `proto/src/client.rs`.
- The game client's C++ copy: `client/wire.h`.
- Design: `docs/SYNC-V2.md`.

A v1 client (HELLO with version 1) is answered REFUSE "protocol 1, server speaks 2: update vimp.asi".

## Concepts

- **Entity**: anything the network knows. It has a network id (`net`, u16) and an owner (the player whose
  game drives it). A player's own entity has the player's id as its `net`. A client gets more entities
  (its car, later) with a CLAIM.
- **Shared clock**: the server's milliseconds since it started (u32 on the wire, wrapping). Each client
  estimates it from PING/PONG. Of the last 8 answers it keeps the one with the quickest round trip,
  and assumes the way there took half of it. Every pose and event carries the moment it happened on
  this clock. A receiver plays them all on one timeline, `delay_ms` (120) behind; the game client goes further
  behind for a sender whose poses come later than that (`adaptive_delay`, below).
- **Pose**: 37 bytes. Position x, y, z (f32, game metres); heading (f32, degrees); velocity x, y, z
  (f32, m/s); flags (u8); pitch and roll (f32, degrees: a vehicle on a slope, 0 for a ped). Flags bits 0-1 are the gait: 0 still, 1 walk, 2 run, 3 sprint. The other
  bits: 2 jumping, 3 falling or ragdoll, 4 ducking, 5 in a vehicle, 6 swimming, 7 climbing.
- **Spin**: 6 bytes, a vehicle's only and not part of the pose's 37: how fast its pitch, roll and heading turn, as
  three i16 in thousandths of a radian a second (at most ±32.767 rad/s). Its owner measures it from its last two
  poses, as it does its velocity. It rides after the epoch of the vehicle's MOVE, and in a SNAPSHOT's tail (below).
  A receiver draws the angles between two poses on a curve with the spins as tangents, turns a car on at its spin past
  its newest pose, and gives the copy the spin as its angular velocity (`car_spin`). A pose without one (a ped, an
  older client, an older server) is drawn as before.
- **Reliable lane**: REL carries one *item* with a sequence number (from 1, one counter per direction
  and per client). The receiver hands items over once each and in order, and answers ACK. The sender
  sends again until an ACK covers the item: after twice the round trip the ACKs measure plus 30 ms, 60 to 200 ms (200
  before the first measure; it was always 200 ms before 0.2.7-beta.5).
  The number is given when an item first goes out, not when it is queued; the wire format is the same. Two things
  follow for the sender, neither needs the receiver's help: a NODE still waiting to go out is replaced by a newer
  version of the same (entity, node) (newest wins; one already on the wire is never rewritten, only resent as the
  newest version waiting), and the pieces of a big blob (a resource's files, a long event, 2 kB and up) go at
  `vimp_bulk_kbps`, so entities, nodes and events queued meanwhile are numbered ahead of the rest of it. Blobs keep
  their order and their pieces stay together, as the receiver's assembler requires (it starts over on a change of kind).

## Messages

| Type | Name | Body | Direction, when |
|---|---|---|---|
| 1 | HELLO | u16 version (2), string name; then (each optional, in this order) u8 + install key, u8 + password, u64 session number, u8 + client version, u8 + per-server key ([below](#per-server-keys)) | client: every 1 s until WELCOME or REFUSE |
| 16 | CONNECTING | u64 the HELLO's session number (0: it had none), u16 + text (UTF-8, at most 512 bytes) | server: not let in yet (below); an older client ignores it |
| 2 | MOVE | u16 net, u32 seq, u32 t, pose | client: 20 Hz, for each entity it owns; the server drops a seq not newer than the last |
| 3 | BYE | (none) | client, on leaving |
| 4 | PING | u64 client time (ms) | client: every 1 s (from its own thread: also keeps it alive) |
| 5 | PONG | u64 the PING's time, u64 server ms | server, answer to PING |
| 10 | WELCOME | u16 player id, u16 tick rate, u64 server ms; u64 session number, when the HELLO had one | server, answer to HELLO (again if HELLO repeats) |
| 11 | REFUSE | string reason; then, optionally, u16 + the whole reason (UTF-8, at most 512 bytes) | server: wrong version, server full, banned, kicked |
| 12 | SNAPSHOT | u32 tick, u8 count, count × (u16 net, u32 t, pose); then, when any entry has a spin, a tail: u8 1 (SNAP_SPIN), u8 n, n × (u8 entry index, spin) | server: 20 Hz, the entities in your range, at most 27 per datagram and at most 1,200 bytes (fewer entries when spins ride along). An older client reads the entries and stops before the tail. An entity may come more than once: the poses that arrived since the last tick (at most 3), oldest first, then its newest. With `vimp_relay instant` (default) each MOVE also goes on at once to the players who see it, and the tick leaves out a pose that already went: a player is sent such a SNAPSHOT at most once in `vimp_relay_batch_ms` (10), the poses that came meanwhile together; reliable items go as soon as they are queued |
| 25 | GLOBAL_BLIPS | u32 snapshot sequence, u8 part index, u8 part count, u8 player count, count × (u16 player id, f32 x, f32 y, f32 z) | server: once a second, only to clients that sent HELLO_GLOBAL_BLIPS, while `vimp_global_blips` and the `playerblips` resource are enabled. Full snapshots are split into at most 8 parts of at most 32 players (255 total); coordinates are finite game metres. Players without a pose newer than 2 s and dead players are omitted. Clients apply only complete, newer snapshots and expire them after 3 s. This deliberately reveals every live player's position server-wide; it does not change proximity replication. |
| 6 | INFO | u64 asker's time | anyone, no HELLO needed: the server list (`vimp servers`) and freeroam |
| 13 | INFO_REPLY | u64 the INFO's time, u16 version, string server name, u8 players, u8 max, u8 has spawn, then if 1: f32 x, y, z, heading | server, answer to INFO |
| 7 | VOICE | u16 seq, u8 flags (1: proximity), f32 range m, u8 n + n i32 channels, u8 m + m u16 players, data (one 20 ms Opus frame) | client, unreliable: see [VOICE.md](VOICE.md) |
| 8 | VOICE_STATE | i32 channel (0: none), u8 n + n i32 listened channels | client, on change and every second |
| 14 | VOICE_FROM | u16 speaker, u16 seq, f32 range, data | server, a VOICE passed on to one listener |
| 15 | VOICE_ACK | u16 seq, u16 heard by (players the frame went to), u8 flags (1: muted by a server script) | server, to the speaker, at most every 250 ms while frames arrive |
| 20 | REL | u32 seq, item | both ways |
| 21 | ACK | u32 upto, u32 mask | both ways: every item ≤ upto arrived; bit i of mask: item upto + 2 + i arrived |

## Items (inside REL)

| Kind | Name | Body | Meaning |
|---|---|---|---|
| 1 | ENTITY | u16 net, u16 owner, u8 kind, u16 local | server: this entity is in your range (kind 1 player, 2 vehicle, 3 ped). `local` echoes the owner's CLAIM, only to the owner |
| 2 | GONE | u16 net | server: it left, or is out of your range. Client: I drop this entity of mine |
| 3 | NODE | u16 net, u8 node, u16 version, data | a state node of the entity (below). The server keeps the newest version of each and gives them all to whoever starts to see the entity |
| 4 | EVENT | u16 net, u32 t, u8 event, data | something that happened at `t`: 1 jump, 2 enter vehicle, 3 leave vehicle, 4 shoot, 5 melee |
| 5 | CLAIM | u16 local, u8 kind | client: give me a network id for an entity of mine |
| 6 | BLOB | u8 kind, u8 more, data | a piece of a blob (below); `more` 1: further pieces follow |

Nodes:

| Node | Name | Data | Sent by |
|---|---|---|---|
| 1 | IDENTITY | the name (UTF-8) | the server, from HELLO (a client cannot change it) |
| 2 | APPEARANCE | u64 model key, u64 outfit (0: unknown) | the owner, when it changes |
| 3 | WEAPON | u64 weapon (0: unarmed), u8 flags (bit 0 aiming); while aiming also f32 x, y, z (where it aims) | the owner, when it changes; the weapon is the game's item hash (low 32 bits; `weapon_give` maps an info hash back to its item and sends empty hands as 0) |
| 4 | VEHICLE | u16 vehicle net (0: on foot), i8 seat (-1 driver) | the owner, when it changes |
| 5 | HEALTH | i16 health, u8 dead | the owner, when it changes (at most 4 times a second; a death or a respawn at once) |
| 6 | MOTION | u8 motion, u8 bits, u16 vehicle net, i8 seat; then (0.2.8) u32 t | the owner, when it changes (at most 10 times a second) |
| 7 | CONTROLS | i8 steering (-127..127), u8 throttle, u8 brake, u8 handbrake (0..255) | a vehicle's owner while driving it, when they change (at most 10 times a second) and once a second besides; versioned per vehicle (`car_controls_send`; what a receiver does with them: `car_controls`) |
| 8 | VEHSTATE | u8 doors open, u8 doors broken, u8 tyres burst, u8 windows gone (bit = index), u8 body health x 250, u8 engine health x 250, u8 flags (see below), u32 preset (0: not known) | a vehicle's owner, when it changes (`veh_state`) |
| 9, 10, 11 | OUTFIT | u8 format (1 or 2), u8 parts (1 to 3), u8 items in all (at most 64), u8 0 or item byte size (12 for format 2), u32 fold; then items: format 1 — up to 24× (u32 hash, u32 variant); format 2 — up to 15× (hash, variant, u32 MetaPed category) per part | a player, about itself, when what it wears changes (`outfit_sync`); see below |
| 13 | OUTFIT_REF | u8 format (1), u8 n (1 to 6), u16 0, f32 the capture's float, then n × 12-byte outfit asset references | a shared person's owner, when they change (see "The game's own people") |
| 21 | LOADOUT | u8 format (1), u8 n (0 to 48), u16 0, then n × u32 item hash (sorted, no repeats) | a player, about itself, when the weapons it carries change (`loadout_sync`; below) |
| 22 | GADGET | u32 the item in hand, u8 flags (bit 0 flashlight lit), u32 item interaction state (0: none) | a player, about itself, when what it does with a gadget changes (`gadget_sync`; below) |
| 23 | POINT | u8 1 pointing / 0 not; while pointing f32 x, y, z (where) | a player, about itself, at a start and a stop, and while pointing at most 5 times a second when the spot moves 0.5 m (`point_sync`; below) |
| 24 | LOOK | u8 1 looking / 0 not; while looking f32 x, y, z (a spot 60 m along its camera) | a player, about itself, on foot and not aiming, while the spot is within 100 degrees of where it faces: at a start and a stop, and at most 5 times a second when the spot moves 2.5 m, and every 3 s (`look_sync`; the copy's head turns to it with `SET_IK_TARGET`, client/look.h). An older client ignores it |

Event data: JUMP none; ENTER_VEHICLE u16 vehicle net, i8 seat; LEAVE_VEHICLE u16 vehicle net;
SHOOT f32 x, y, z (where the shot went: the copy fires a bullet of 0 damage there, `shot_sync`, and keeps its weapon up at it for a moment, `aim_sync`; damage goes as HIT and HURT, see PvP); MELEE u8 phase (1 fights or changes
target, 0 stops), u16 the target's net id (0: no one), u64 weapon, f32 x, y, z (where the fighter is).

MOTION (animation sync, client/anim.h) is one state, beside the pose flags (which stay as they were): 0 idle,
1 walk, 2 run, 3 sprint, 4 jump, 5 fall, 6 swim, 7 climb, 8 ragdoll, 9 cover (this build has no native for it:
never sent yet), 10 in a vehicle, 11 dead. Bits: 0 ducking, 1 getting into vehicle `net` (0: one without an id),
seat `seat`. A copy walks into that vehicle with the animation when it is near (`enter_anim`).
Since 0.2.8 the node ends with `t`, the shared-clock time of the pose it was sent with. A receiver with
`motion_timeline=1` (default) keeps each MOTION until its timeline reaches `t` and only then lets the stances act on it
(down, ducking, climbing), so a copy goes down or ducks where its player did, not where it is drawn when the node comes
(up to the whole playback delay before); getting into a vehicle still acts on the node as it comes. For a node with no
`t` (an older sender) the newest pose's time when it came stands in; one that waited over 1.5 s is played anyway. An
older client reads the first 5 bytes, and the server passes the node on as it is.
Nodes 6-7 and event 5 are new in 0.2.5: the server passes every node and event kind on as it is, and an older
client ignores the kinds it does not know, so 0.2.x servers and clients keep working with them.

VEHSTATE (client/vehsync.h) is a vehicle's look and state, from whoever drives it: the others' copies take it, and
the server keeps the newest one for whoever starts to see the vehicle, as any node. The preset is the game's hash of
a vehicle's variant, paint and fitted parts; a car handed over keeps the one it came with. Its versions count per
vehicle: the next one sent is the last one seen plus 1, so a new owner's is newer than the old one's. Longer data
is read as far as it is known. A 0.2.x client ignores the node and a 0.2.x server passes it on.
The owner reads the car it is in, and its own cars within 30 m, four times a second, and sends when something
changes (health only by 8 or more), and again every 15 s while the car is not whole. A copy applies only what
differs from what it last applied; a broken part that is whole again is the game's own repair; its doors are left
alone while someone gets in or out and for 3 s after.

A copy is given the weapon in WEAPON (`weapon_give`, client/weaponsync.h): into its inventory with 120 rounds, drawn once it is
there (or given up after 5 s), and put away for 0 or WEAPON_UNARMED; a weapon the receiver's game does not define is
logged and left alone. When the inventory refuses it or it does not show up, `weapon_give_internal` gives it once more
with the inner steps of the game's give-weapon function (the same item hash: joaat of its `WEAPONSPEC_*` name). Nothing changes on the wire: an older client still only calls SET_CURRENT_PED_WEAPON with it.

OUTFIT (client/outfit.h, client/outfitsync.h) is what a player wears: the item and variant pairs of the game's outfit
capture of its ped, read once a second and sent when they change. A node holds 200 bytes, so the list goes in up to
three nodes, each a part with the same header; the fold (FNV-1a of the count and the pairs) ties the parts of one list
together. A receiver takes a list once part 0 and every part it names carry the same fold and add up to the count; a
part of an older, longer list that is still stored (a shorter list sends fewer parts) has another fold and is set
apart. The server keeps each part as any node and gives them to whoever starts to see the player, so a later joiner
gets the list; nothing on the server changed for it, and a 0.2.x server passes and keeps the parts the same way. A
0.2.x client ignores the nodes. A copy is dressed in the list only if its model is its player's (a copy made as
`fallback_model` is not), one copy at a time: an outfit is made, given the copy's own body and filled with the items
that have a slot (`outfit_body`), their bodies added to the game's list of allowed bodies (`outfit_allow`), requested,
applied once
loaded (given up after 10 s, 3 attempts 2 s apart), kept 8 s and released; 1.5 s after the apply what the copy wears
is read back and the copy is dressed again while items are missing and each pass helps (at most 4 passes).

VEHSTATE flags: bit 0 burnout, bit 1 headlights on, bit 2 high beams, bit 3 siren (`veh_siren`), bits 4 and 5 left and
right indicators (reserved), bit 6 the sender could read the lights, bit 7 paint items follow (u32 PAINT1 item, u32 PAINT2 item).
Without bit 6 bits 1 and 2 say nothing and a copy's lights are left alone. A copy compares them with its own reading and sets what differs (`veh_lights`).
After all of that (11 bytes, or 19 with paint) one more byte may follow, flags2, sent only when it is not 0 (an
older reader stops before it): bit 0 the vehicle blew up (IS_ENTITY_DEAD in its driver's game, `veh_wreck`). Its
copies are blown up too (EXPLODE_VEHICLE; quietly for a copy made of a wreck) and then left as they are.

What a player carries and does with their hands (client/gear.h, client/gearsync.h; each on by default after 0.3.3-beta.6;
`=0` in vimp.ini turns it off, and a server turns it off for everyone with `set vimp_loadout_sync off`,
`vimp_gadget_sync off` or `vimp_point_sync off`). LOADOUT is every weapon the player carries, read from its inventory every 2 s and sent when the set
changes; a copy is given the ones it lacks with the inventory's own add (none put in its hand: that is WEAPON's) and,
with `body_weapons`, the body attach points are shown so carried weapons sit on its back and hips. GADGET says what
the player does with the fishing rod, binoculars or flashlight in hand: the copy's flashlight is lit, and its rod's
item interaction stage set while it runs one. Binoculars at the eyes are not in GADGET: they go as aiming in WEAPON,
so a copy raises them as it raises a gun. POINT is the player pointing (point_key held on foot): the copy plays the
game's own pointing gesture, upper body only, its arm turned to the spot. All three are nodes on the player: the
server keeps and passes them as any node (nothing changed there), and an older client ignores them.

Explosions (0.3.0, `explosion_sync`): EVENT 7 EXPLOSION on the player's own entity, data f32 x, y, z, i32 the game's
explosion type (-1 not known), u8 flags (bit 0 one of the sender's vehicles was there). A game asks each frame
whether an explosion is within 250 m (IS_EXPLOSION_IN_SPHERE), finds where by halving boxes (IS_EXPLOSION_IN_AREA)
down to 2 m, asks its type there, and tells it once (the same spot again within 1.5 s is the same one; one it made
itself for someone else's, or a copy it blew up, is not told). The server takes it from the entity's owner only,
within 400 m of the sender, at most 8 a second (burst 16), and drops one within 4 m of one it told less than 1.5 s
before (two games that both had it). A receiver shows it at once with ADD_EXPLOSION, with its damage scaled by
`explosion_damage` (0 by default: fire, sound and shake; hits between players already go as HIT/HURT). An older
server passes the event on as any other; an older client ignores it.

The world's clock and weather (0.3.0; on by default: the server's `vimp_world`, the client's `world_sync`). The clock (`vimp_time`) is a time of day that runs at `vimp_time_scale` real ms a game minute (2000,
the game's own; 0 stands still), the real time (`real`: the server's UTC clock plus `vimp_time_utc_offset` hours; sent
as 60000 ms a minute), or none (`off`, flags bit 1). Changing the scale while the clock is `real` or `off` retains that
mode and stores the scale for a later fixed clock. The weather (`vimp_weather`) is one id, a list that changes
every `vimp_weather_cycle` minutes ("am_sunny:30, am_clouds:10, am_rain": id and weight; in order, or at random by
weight and never the same twice with `vimp_weather_random`), or none. Every one of them may change while the server
runs (SetConvar), and the console commands worldtime HH:MM, worldweather <id|none|auto> (a hand pick stops the
cycle; auto starts it again) and worldscale <ms> change them too (not `time` and `weather`: vimp-timeweather
registers those). A client that sends HELLO_WORLD (39) is sent WORLD (40) at once, every 30 s and on each change.
Once a second it sets its clock when it is 2 minutes or more off (or stands still) and says the weather again; a new
weather comes in over `vimp_weather_blend` seconds (SET_CURR_WEATHER_STATE each frame; 0, or a 10-byte WORLD from an
earlier server: at once). A resource that sets the time or weather itself (vimp-timeweather, a trainer:
SetClockTime, PauseClock, SetWeatherType and the like) wins: while one did in the last 10 s the client sets nothing.

Vehicles: the player who drives a vehicle of its own game CLAIMs it, sends its APPEARANCE (model) and
its MOVE while it keeps it (near it), and GONE when it leaves it behind. A passenger of someone
else's vehicle only says so in its VEHICLE node.

Vehicles handed over (the idea comes from SixM's server-side vehicle owner and seats; no code was taken).
A client that sends blob HELLO_VEHICLES (10) after WELCOME, to a server that answers it with the same
blob, takes part; an older client or server ignores the blob and everything stays as above.
- The server decides whose game drives (simulates and reports) each vehicle: whoever sits at the wheel;
  when the driver gets out, the nearest player within 150 m; when the owner leaves, the nearest, else the
  server keeps it still (owner 0) for up to 5 minutes. An older client keeps its own vehicles and is
  handed none.
- Each hand-over raises the vehicle's epoch and is told with blob OWNER (11): u16 vehicle, u16 owner (0:
  the server), u16 epoch, u8 reason (1 new driver, 2 nearest after the driver got out, 3 owner left,
  4 the last owner sent no pose, 5 its owner left it parked, 6 a player stayed near it while its owner was far (owner proximity; a client that does not know a reason only logs it); 0 the state as it is, when the vehicle comes into range). A client that
  takes part puts the epoch after the pose of its vehicle MOVEs (u16; an older server does not read it),
  then the vehicle's spin (6 bytes, above; a server that does not know it does not read past the epoch),
  and the server drops a MOVE with another epoch. A new owner that sends no pose of it within 2 s loses
  it to the next nearest, or to the server.
- Seats: SEAT_REQUEST (12, client): u16 vehicle, i8 seat, u8 1 take / 0 leave / 2 jack (take it from the
  player in it). SEAT (13, server): u16
  vehicle, i8 seat, u16 player (0: free), u8 result: 0 the seat's state (to everyone who takes part and
  sees the vehicle), or to the asker alone 1 taken (by player), 2 too far (over 12 m), 3 no such vehicle;
  4 jacked, to the player pulled out alone (player: who took it; their game gets them out).
  A jack is given when the server's `vimp_jacking` is on (default) and the asker is within 12 m; else it is
  refused as a take would be (an older server reads 2 as a take). For 6 s after, the VEHICLE node of the
  player pulled out naming that seat does not take it back.
  A seat asked for is held 10 s for the player's VEHICLE node to say they sit there; the VEHICLE node
  also fills and frees seats. Asking for the wheel of a vehicle with no driver hands it over.
  A VEHICLE node that names a seat the player was not given by a request is believed only within 12 m of the vehicle's
  last pose; the wheel is never handed over from farther than that.
- Joining again (a new session, a new id): the game's client asks for each of its vehicles back under its
  old entity (the wheel, when the server keeps it; it is the same car: same model, within 25 m) and claims
  one anew only if that entity does not come back within 4 s (an older server) or is refused. If someone
  else drives it by then, it is theirs: the car in our game becomes their copy and we get out of it.
- Parked cars (0.3.0, `car_park=1`, the default): a car of ours left 30 s behind (150 m away) used to be let go with GONE, so
  it went from every other game while it stayed in ours. To a server that says it takes PARK, the client sends
  PARK (38) instead: the server hands it to the nearest other player within 150 m, else keeps it (owner 0, reason
  5) where it stands, so it stays in everyone's game and anyone can take its wheel. Our car becomes a copy
  (as for any hand-over). A PARK while someone sits at the wheel, or of a vehicle not the sender's, is ignored;
  no OWNER within 5 s and the client sends GONE as before. A vehicle the server keeps goes after
  `vimp_vehicle_keep` minutes (30 by default; 0 until the server stops; before 0.3.0: 5 minutes), and the server
  keeps 256 at most (past that the one kept longest goes).

Blobs (`proto/src/blob.rs`) carry what does not fit in one item: resource files and script events.
The lane is in order, so the receiver appends pieces until one has `more` 0. Strings inside a blob are a
u16 length and UTF-8. A blob over 4 MB is dropped. Kinds:

The experimental `vimp_fast_respawn` policy uses the existing replicated CONVAR (7), sent only after
HELLO_SCRIPTS. `death` permits locally opted-in clients to try recovery at the death location; absent, `off`
or invalid values do not. Older clients ignore this setting and cannot be controlled by it. Disconnect clears
the policy. No new message, client request or destination is added.

| Kind | Name | Body | Direction |
|---|---|---|---|
| 1 | HELLO_SCRIPTS | (none) | client: I run scripts. Until then the server sends this client no BLOB, so an older vimp.asi never gets an item it cannot read |
| 2 | EVENT | string name, msgpack arguments | both ways: TriggerServerEvent / TriggerClientEvent |
| 3 | FILE | string resource, string path, bytes | server: a client file of a started resource |
| 4 | START | string resource, then its client scripts in run order (strings) | server: every file of it was sent; start it. A START of a resource that already runs replaces it |
| 5 | STOP | resource name, the whole body (no length) | server: stop it and forget its files. A restart is STOP, the new FILEs, START |
| 7 | CONVAR | string name, string value | server: replicated convar, after HELLO_SCRIPTS; cleared on disconnect |
| 8 | CHAT | client: the line (UTF-8). Server: u16 sender's player id (0: the server), string name, string line | both ways: text chat (below) |
| 9 | HELLO_CHAT | (none) | client: I show chat. Until then the server sends this client no CHAT |
| 10 | HELLO_VEHICLES | client: (none). Server: (none), or (0.3.0) u8 flags, bit 0 it takes PARK | both ways: I take part in vehicles handed over (below) |
| 11 | OWNER | u16 vehicle, u16 owner, u16 epoch, u8 reason | server |
| 12 | SEAT_REQUEST | u16 vehicle, i8 seat, u8 take (0 leave, 1 take, 2 jack) | client |
| 13 | SEAT | u16 vehicle, i8 seat, u16 player, u8 result | server |
| 14 | HELLO_LATENT | (none) | both ways: I put latent events back together (below) |
| 15 | LATENT | u32 transfer number, u32 total, u32 offset, bytes | both ways: a piece of a latent event |
| 16 | HELLO_COMBAT | client: (none). Server: u8 PvP rule (0 off, 1 opt-in, 2 on, 3 teams) | both ways: I report hits and take hurts (PvP, below) |
| 17 | HIT | u16 player hit, u16 damage, u64 weapon | client: our shot or blow took that much health from their copy here |
| 18 | HURT | u16 player who did it, u16 damage, u64 weapon | server: take that much health off your own player |
| 19 | SYNC_REPORT | u8 version (1), u32 own SHOOT events sent, u16 count, then per other player: u16 id, u16 its shots arrived, u16 shown, u16 not shown, u32 the weapon its copy holds, u8 flags (1 copy exists, 2 hand compared, 4 weapon could not be given, 8 its player aims, 16 copy has an aim order, 32 copy was not aiming with an order), u8 aim orders refused | client, every 5 s: counts since its last report. The server compares them with what it relayed and with each player's WEAPON node and writes what does not match to its console as `sync:` lines (a shot lost on the way, a shot that arrived and was not shown, a copy holding another weapon than its player, a copy not aiming while its player does), and a count per shooter once a minute. An older server ignores it; a client that sends none is listed as such |
| 20 | HELLO_DROPS | (none) | both ways: I take part in weapons on the ground (below); the server then sends a DROPPED for each |
| 21 | DROP | u64 weapon, u16 ammo (0: the game's default), f32 x, y, z | client: we dropped this weapon here |
| 22 | DROPPED | u32 drop id, u16 player who dropped it, then a DROP's body | server: a weapon lies here |
| 23 | PICKUP | u32 drop id | client: give us this one |
| 24 | PICKED | u32 drop id, u16 player who got it (0: gone, nobody) | server: it is no longer on the ground |
| 25 | HELLO_LOGS | (none) | both ways: client, I can send my log (`log_upload=1`); server, keep sending it (`vimp_client_logs on`) |
| 26 | LOG | the next whole lines of the client's log, UTF-8, at most 1024 bytes | client: appended to its file on the server (below) |
| 27 | HELLO_NPCS | client: (none). Server: u8 the most people one player may share, u8 flags (1: hits on people are passed, `vimp_npc_damage`) | both ways: I share the game's own people (below); the server answers only with `vimp_npc_sync` on |
| 28 | NPC_HIT | u16 the person's entity, u16 damage, u64 weapon (as HIT) | client: our shot, blow or car took that much health from the copy of someone's person |
| 29 | NPC_HURT | u16 the person's entity, u16 player who did it, u16 damage, u64 weapon | server, to the person's owner: hurt it |
| 30 | HELLO_PLAYERS | (none) | client: I list every player in the server, not only the ones in my range. The server answers with PLAYERS at once. An older server ignores it |
| 31 | PLAYERS | u16 count, count × (u16 player id, string name) | server, to whoever sent HELLO_PLAYERS: every player that joined (the receiver too), lowest id first; the whole list again whenever someone joins or leaves. The in-game player list shows the ones out of range as far |
| 32 | HELLO_CACHE | empty | client, before HELLO_SCRIPTS: it keeps resource files on disk by their SHA-256. It is then sent FILE_REF in place of FILE. An older server ignores it and sends the files whole. |
| 33 | FILE_REF | string resource, string path, 32-byte SHA-256, u32 size | server, to a client that sent HELLO_CACHE: a resource file by its hash. The client takes it from its cache (`%LOCALAPPDATA%\ViMP\cache\files`, filled by the launcher from `/vimp/files.json` and `/vimp/file/<sha256>` over HTTP) or asks with FILE_WANT; it starts the resource once all its files are there. |
| 34 | FILE_WANT | string resource, string path, 32-byte SHA-256 | client: send me this file whole (a FILE). Only a file it was offered, once each. |
| 35 | FILE_KEY | 32 bytes | server, to a client that sent HELLO_CACHE, before its first FILE_REF: the key the files are sealed with for the cache and `/vimp/file/` (ChaCha20, proto/src/seal.rs; kept in resources.key beside server.cfg). FILE_REF hashes are those of the sealed files; the client opens them in memory, and seals a FILE it asked for before keeping it. |
| 36 | RESMON_ASK | empty | client, from the F8 console's `resmon` once a second while it shows: what do your resources use? An older server ignores it. |
| 37 | RESMON | u8 status (0 ok, 1 denied: no `command.resmon`, 2 no scripts), u16 count, then per resource: string name, f32 ms of the last second, f32 its longest call (ms), u32 KiB of its Lua | server, the answer to RESMON_ASK. |
| 38 | PARK | u16 vehicle | client, to a server whose HELLO_VEHICLES answer has bit 0: I leave this vehicle of mine behind (below) |
| 39 | HELLO_WORLD | (none) | client: I take the server's clock and weather; a server with `vimp_world` on answers with WORLD |
| 40 | WORLD | u8 hour, u8 minute, u8 second, u8 flags (bit 0 the clock stands still, bit 1 no clock: each game keeps its own), u16 real ms a game minute lasts (60000: real time), u32 weather (joaat of its id; 0 each game keeps its own), u16 seconds a change of weather takes | server: on HELLO_WORLD, every 30 s and on each change (below) |
| 52 | HELLO_GLOBAL_BLIPS | (none) | client: I can show server-wide player positions on the map. The server echoes this capability only when `vimp_global_blips` is enabled; older servers ignore it. The client sends no position data. |

Chat: the server cleans each line (control characters and new lines become spaces, runs of spaces fold, at most
150 characters), lets a player send at most 5 lines in 5 s (past that it answers that player alone with a server
line), and hands every line to every player that sent HELLO_CHAT, the sender included: that copy is how the
sender sees its line went through. Its own lines (from 0, no name) say who joined, left or lost connection, and
say <text> typed into the server's console sends one.

Latent events (`TriggerLatentClientEvent`, `TriggerLatentServerEvent`; `proto/src/latent.rs`,
`client/latent.h`): a client sends HELLO_LATENT after WELCOME (before HELLO_SCRIPTS) and the server answers
with the same. Between peers that said so, the EVENT body goes in LATENT pieces of at most 1000 bytes, at the
bytes a second the script gave (25 000 when it gave none); the receiver appends them and treats the whole as
an EVENT. No piece is queued while 128 reliable items wait to be acked, so later events and chat are not held
back. A sender works on 8 transfers at once (8 MB between them) and keeps at most 32 MB waiting per peer; one
event is at most 4 MB. A piece that does not follow the one before drops its transfer. A peer that never said
HELLO_LATENT (0.2.x) gets the event as an ordinary EVENT at once, as it did before.

## The game's own people (NPCs)

A client that sends blob HELLO_NPCS and is answered shares the people its game made near it (`client/npcsync.h`):
the nearest on foot within `npc_radius`, at most the number in the answer (`vimp_npc_max`, 24 by default; apart from
the 16 vehicles a player may claim). Each is an ENTITY_PED (kind 3) the client CLAIMs (its local numbers start at
0x1000); it sends its APPEARANCE (model key, outfit 0), its MOVE (`npc_rate` a second, no epoch) and a HEALTH node
when it dies, and GONE when its game removes it or it is left behind. The server passes them on as any entity: to
whoever is in range, and away (GONE) when their owner leaves. The others make a copy with that model and drive it as
a player's copy (no name tag, no blip). Before the answer, or from an older server, a CLAIM of kind 3 is not taken
and the client keeps its people to itself, as before.

Damage: with flag 1 in the answer (and `npc_damage=1`) the copies can be hurt. A drop of a copy's health that is ours
(as for a player's copy: `damage_by_me`) is sent as NPC_HIT and the copy's health put back. The server passes it to
the owner as NPC_HURT when the hitter said HELLO_NPCS, sees the person, is within the hit range and within the hit
rate (the same as player hits), and is not its owner; damage over 250 is capped. The owner's game hurts the person
(APPLY_DAMAGE_TO_PED, from the copy of who did it; set if the game did not take it) and sends its HEALTH node (on
each change, at most 4 times a second, a death at once), which every copy follows. The console's `combat:` line
counts them (`on people N dropped M`).

Clothes: the owner sends what a person wears in the OUTFIT nodes (9 to 11) of the person's entity, as a player does
of itself (`npc_outfit`); the server keeps and passes them as any node, and a copy is dressed in them as a player's
copy is.
Its outfit assets (0.3.0+): the owner also sends, in node 13 (OUTFIT_REF) of the person's entity, the outfit assets the
game dressed it from, as the game's capture keeps them beside the items: u8 format (1), u8 n (1 to 6), u16 0, f32 the
capture's float, then n × 12 bytes (each a reference: its third word has 0xFF on top and 4 in its low nibble; others are
not sent). With `npc_outfit_ref=1` a copy is dressed from the first of them the way the game dresses a new ped (streamed,
loaded, applied) and the items are not put on after it (2: they are; 0, for now the default: the items alone, as
before); an asset that does not load in 15 s leaves the copy to the items. ReVIved-MP measured 22 of 23 copies exactly
like their original this way, against about half from the items. Older clients ignore the node; the server passes it
as any node.

## PvP

Damage between players is decided by the shooter (ReVIved-MP's model; `server/src/combat.rs`, `server/src/pvp.rs`,
`client/combat.h`, `client/combatsync.h`). A client sends HELLO_COMBAT after WELCOME; the server answers with its
rule, and from then on takes this client's HITs and sends it HURTs. An older client or server ignores the three
blobs: shots stay shown, nothing is hurt. Health and damage are in the game's own points (a player has about 200).

- The shooter's game sees its bullet or blow take health from another player's copy, puts the copy's health back
  (a copy only dies when its player does) and sends HIT: who, how much, the weapon (as NODE_WEAPON has it). Which
  drops are its own is the shooter's `damage_by_me` (default 1: a drop of 2 or more that the game's damage record puts
  on its ped or car, or that one of its shots passed by; elaaabozak's VI-MP filter; since 0.2.7, with `melee_blame=1`,
  also one on a copy within reach while its ped fights in melee). A blow with bare fists goes with the unarmed hash
  0xA2719263 (not 0), so the victim's game takes it as a blow (`melee_react`: a cry and a small push).
- The server drops a HIT on oneself, on a player that did not say HELLO_COMBAT, with damage 0, between players
  more than 1000 m apart, or past 20 a second (burst 30); damage over 250 is cut to 250. Then the PvP rule: with
  `vimp_pvp off` no hit goes; a passive player can't hurt or be hurt; on a `teams` server teammates can't. With
  resources running, the scripts' `weaponDamageEvent` (source the attacker; arguments the sender and a table with
  `hitGlobalId`, `hitGlobalIds`, `weaponType`, `weaponDamage`, `damageType` 3 and `willKill` false) can cancel
  it with CancelEvent. What is left goes to the victim alone as HURT, and its game takes the health off its player.
- When a player's HEALTH node says they died, the server tells its scripts (`playerDied`) and the default `chat` resource says so in the chat to everyone: "A killed B" for the last player whose hit reached them within 10 s, "A ran over B" when that hit came with no weapon (a car), else "B died".
- The victim's HEALTH node then tells everyone; a copy whose player is dead is killed and stays down until its
  player is alive again, and is then made again where they are (`death_sync`). A copy that died here of something
  else while its player lives is made again too.
- SHOOT events of a player's own ped are relayed only within 20 a second (burst 30), with a finite target no
  farther than 1500 m from the shooter.

The rule is the convar `vimp_pvp` in server.cfg: `on` (the default: everyone can hurt everyone), `opt-in` (players
start passive), `teams` (as on, and `/team N`, 1 to 8, 0 for none, protects teammates) or `off`. Chat commands
(answered by the server, not relayed): `/passive` (refused for 2 minutes after hurting a player), `/pvp` (back to
PvP after 30 s, passive until then), `/pvp status`, `/team N`. A player's state is kept by its license (its name
when it has none), so leaving and coming back does not clear the 2 minutes.

## Weapons on the ground

Weapons dropped by players (`server/src/drops.rs`, `client/drops.h`). A client sends HELLO_DROPS after WELCOME;
a server with `vimp_weapon_drops on` (the default) answers the same and sends a DROPPED for each weapon on the
ground, so a player who joins late sees them. An older client or server ignores the five blobs.

- A client sends DROP when its player dies with a weapon (`weapon_drop_on_death`) or lets one go
  (`weapon_drop_key`). The server keeps it (a finite place within 10 m of the player's last pose; 2 a second,
  burst 4; at most 8 per player, the oldest goes; at most 128 in all) and tells everyone who said HELLO_DROPS:
  DROPPED, and PICKED with 0 for one that made room.
- PICKUP: the server gives the weapon to the first who asks within 4 m of it by their last pose (4 a
  second, burst 8), and sends PICKED with their id to everyone; the taker's game adds it. Asking for one that is
  gone gets a PICKED with 0. A weapon nobody takes goes after 5 minutes (PICKED with 0); a player's drops stay
  when they leave.
- The server writes `drops:` lines (each drop and pick-up, and a count once a minute while any lie).

## Client logs

A server's owner can keep its players' logs to find what went wrong in their games (`client/logup.h`,
`Core::take_client_logs` and `ClientLogs` in `server/src/main.rs`). Off by default.

- After WELCOME a client with `log_upload=1` (the default) sends HELLO_LOGS. A server with `vimp_client_logs on`
  answers the same, says in the chat to that player alone that it keeps their log, and writes a `client log:` line.
  The client then sends its log (`vimp.log`, or the file `log=` names) from its first line, and each line written
  after, as LOG pieces of whole lines (a line over 1024 bytes is cut), about 16 KB a second and only while little
  waits on its reliable channel. A server that keeps none never answers, and nothing is sent.
- The server appends them to `<vimp_client_logs_dir>/<UTC date>/<UTC time>-<name>-id<id>.log` (default
  `client-logs` beside `server.cfg`), one file per visit, which starts with a `#` line: the player's name, id,
  `license:` identifier, and the server's name and version. In a name only letters, digits, `-` and `_` stay.
- Limits: 32 KB a second from one player (past that it is dropped, and the file says how much),
  `vimp_client_log_max_mb` a file (50) and `vimp_client_logs_total_mb` for the folder (2000; past that nothing is
  written and the console says so once). Control characters but tab, new line and carriage return become `?`.
- The client's log holds no password or key. Old files are not removed by the server.
- The last session first: at every start a client keeps its last log as `vimp-<name>-anterior.log`. When that
  session did not close cleanly (its `vimp-<name>-sesion.txt` was still there: a crash, a hang ended by hand) and
  `log_upload_previous=1` (the default), the end of that log (`log_previous_kb`, 256) goes first, between two
  `-----` lines, once a game. Nothing new on the wire: it is part of the same LOG stream. With `crash_log=1` and
  `hang_log_ms` (`client/crashwatch.h`) that log ends with the `crash:` or `hang:` lines that say what happened.
- The server's own console: `vimp_server_log on` (off by default) writes it to
  `<vimp_server_log_dir>/<UTC date>_<UTC time>.log` (default `server-logs`), one file per start, the lines before
  the cfg was read included; `vimp_server_log_total_mb` (500) for the folder.

## Limits on a client's events

As FiveM's server (`server/src/ratelimit.rs`): each EVENT takes one token of `netEvent` (50 a second, burst 200);
past it the event is ignored and takes one of `netEventFlood` (75, 300), past which the client is put out with
"Reliable network event overflow.". Then its name and arguments take that many bytes of `netEventSize`
(128 KB a second, burst 384 KB): past it, "Reliable network event size overflow: <name>". A latent event counts
only once it is whole, against `netEvent` and `netEventFlood` ("Unreliable network event overflow.", FiveM's
words). Convars `rateLimiter_<name>_rate` and `_burst` set them.

## Waiting to be let in

A server with resources asks them about every new player (`playerConnecting`, `server/src/deferral.rs`) before it
answers WELCOME. Meanwhile the player is *connecting*: no entity, no slot, a temporary id from 65000. While the
resources defer, the server sends CONNECTING (a line `resource: message` for each one still at work), at once and
again for each repeated HELLO. It ends with WELCOME or with REFUSE and the reason. A connecting player is given
up after 20 s without a HELLO, and refused ("connection timed out") after `vimp_deferral_timeout` seconds (120).
At most 32 connect at once, 4 from one address; past that a HELLO is not answered yet. "server full" is said
only once the resources have let the player in, so that they can keep a queue.

## Putting players out

A player kicked or banned (`kick`, `ban`, DropPlayer, TempBanPlayer) is sent REFUSE and dropped; for 30 s its
PINGs, and a HELLO of the same session, are answered with that REFUSE again, in case the first was lost. A banned
client's HELLO is answered with REFUSE. A client refused sends no more HELLOs. The short reason fits what an
older client reads (32 bytes); the whole one follows it. A chat line that starts with `/kick`, `/ban`, `/unban`,
`/banlist`, `/license_links`, `/license_link`, `/license_unlink` or the name of a command a server script registered (`RegisterCommand`) is a command, not chat: it is
not shown to anyone, and needs ACE `command.<name>` unless the command is not restricted.

The optional chat mute drops ordinary incoming chat for the current connection, using existing messages without
changing their layout or capabilities. Commands, voice and custom resource messages are outside this mute.

## Per-server keys

[SERVER-KEYS.md](SERVER-KEYS.md) explains this for server owners. A game with `server_keys` on (the default since 0.3.1-beta.5) ends its HELLO, after
the client version, with `u8 length + server key`: 16 to 64 letters and digits (the game sends the first 40 hex
digits of `HMAC-SHA256(secret, "vimp-server-key:" + address in lower case)`, from a secret that never leaves the PC).
The install key field keeps its place:

- **A server new to that PC:** the install key field holds the server key too, so the install key is never sent there,
  and an older server makes the player's license of the server key.
- **A server that PC played on before** (the launcher's `--known-server`, or `license-servers.txt`): the install key
  field holds the install key, as before.

A server that does not know per-server keys stops reading before the field; nothing else changes for it.

A server that knows them (`vimp_server_keys`, on by default; `server/src/keys.rs`) takes the license as follows:

- A server key it has linked: the license it is linked to.
- The install key with a server key not linked yet: the install key's license, and the two are linked (kept in
  `server-keys.txt`).
- A linked license with no server key, or with another server key: REFUSE, "Server key needed (server_keys)".
- A server key alone: a license of its own.

After WELCOME it sends `HELLO_KEYS` (blob 49, below), and only to a game whose HELLO had a server key. A game that
gets no `HELLO_KEYS` is on an older server or one with `vimp_server_keys 0`. It changes nothing for that game: the
choice of key was made before HELLO.

## Rules

- Distance rates (after 0.3.3-beta.3; always on, vehicles too): with `vimp_relay instant` the server passes a
  player every pose of what is within 50 m of it, and of what is farther one every 50 ms of the poses' own times to
  150 m, every 100 ms to 300 m and every 200 ms past it (`entities::rate_interval_ms`, `rate_due`: on average, so 30
  a second thinned to 20 sends two of three), and every pose of what it aims at (its WEAPON node aims within 12 m of
  the entity). A pose held back goes at no tick either.
  Nothing changes on the wire: a receiver measures each sender's interval itself (`adaptive_delay`). A game sends its
  pose 30 times a second, near or far, on foot or driving (fixed since 0.3.3; 0.3.3-beta.3 to beta.11 sent 30 near
  another player on foot and `vimp_pose_hz` otherwise).
- Corrections (after 0.3.3-beta.6, client/blend.h): a person's copy is carried past its newest pose for at most
  `vimp_ped_run_on_ms` (150; 250 before, as a car still is), and a step of the point it follows that its own motion
  does not explain (a late pose, the end of a pause) is eased out over `vimp_error_blend_ms` (200; 0: followed at
  once, as before) instead of followed at once. A step past `teleport_m` (8 m) is not eased. Nothing changes on the
  wire.
- Range: an entity enters your view within 300 m and leaves beyond 350 m (`--range`). A player with
  no pose yet sees every entity that has one. Entering sends ENTITY and then every node; leaving
  sends GONE.
- A player who sends nothing for 20 s is dropped, with all its entities. A client that hears nothing
  from the server for 8 s joins again. A client that gets no pose of an entity for 5 s removes it.
- Session number: a random u64 per start of the client (it starts over when it joins again: its reliable lanes
  begin at 1 again), after the password in HELLO; the key and the password fields then always go, empty when
  there is none (the server takes an empty password as none). The server repeats it in WELCOME. A HELLO from
  a player's address with the same number (a lost WELCOME, a repeated or late HELLO) gets the WELCOME again; with
  another number the old session goes ("reconnecting") and a new one begins. The server remembers the last 4 numbers an
  address replaced: a HELLO with one of them (a late copy from an earlier start) is ignored, with no WELCOME and
  no drop. A client takes no WELCOME that
  repeats another number (one for an earlier start, late). An older client sends none and is answered as
  before; an older server reads the key and the password where they always were and nothing after them (a
  client with no password then hears "wrong password" from an older locked server, not "needs a password").
  A HELLO with the same install key and name from another address drops the old session too.
- Playback (the game client, `client/jitter.h`): it stamps and draws with a millisecond clock from the performance
  counter (GetTickCount64 moves in 15.6 ms steps), and with the shared clock's offset reached a little at a time
  (0.05 ms a ms; past 250 ms off at once), so a new PING/PONG estimate does not make every remote jump. Each sender's
  newest poses are measured as they come (the shared clock then minus their time); a remote is drawn behind by the
  90th percentile of the last 60 of them plus one pose interval (50 ms) and 10 ms, never under `delay_ms` nor over
  `delay_max_ms` (400), moving toward it at 0.15 ms a ms up and 0.03 down. A vehicle goes with its owner's.
  The interval in that target is each sender's own (the median gap of its last ~20 pose times, 20..100 ms). With
  `adaptive_delay=0` a sender whose poses come further apart than ours (a person shared at `npc_rate` 10, every
  100 ms) is drawn that much further behind than `delay_ms` (the median of its last 15 gaps, less ours, at most
  200 ms), or its timeline runs past its newest pose between two of them (carried forward, then pulled back: it shook).
- A remote with no pose for 5 s (the network stopped, then came back before the client joined again) loses its copy
  but not its record: the server still counts it in range and sends no ENTITY again, so its next pose makes it again.
  It is forgotten after 60 s without news, or at its GONE.
- The server never simulates anything. It keeps the latest pose and the newest nodes of each entity,
  and forwards events.

## Tests

- `cargo test`: round trips; the reliable lane over a simulated network (10 % and 30 % loss, delay,
  jitter, duplicates); the server with simulated clients. The server tests cover the late joiner, the
  newest node, events in order and on time, range, claimed vehicles, and a real recording replayed
  and measured.
- `wire_test.exe`: the C++ side (`client/wire.h`) against a running server, with datagrams dropped
  both ways.

## Protocol Extensions (Sync Plan Phases 0–5, backwards-compatible)

All extensions below are negotiated via capability blobs or added as new node/event/blob kinds and optional trailing fields so 0.2.x and 0.3.0 peers continue working unchanged.

### New Message Types (negotiated via `KIND_HELLO_NET`, blob 41)

| Type | Name | Body | Capability bit |
|---|---|---|---|
| 22 | `REL_BATCH` | `u32 ack_upto`, `u32 ack_mask`, `u8 count`, `count × (u32 seq, item)` | `NET_BATCH` (bit 0) |
| 23 | `TOKEN_WRAP` | `u32 session_token`, then inner message type byte + body | `NET_TOKEN` (bit 3) |
| 24 | `SNAPSHOT_QUANT` | `u32 seq`, `u8 count`, `u8 flags` (bit 0: `u32 ack_upto, u32 ack_mask`; bit 1: `u32 base_seq`, delta snapshots only), then `count × (u16 net, u32 t, u8 mask, quantized fields)` | `NET_QUANT` (bit 1) |

**Range of `SNAPSHOT_QUANT` positions.** An absolute position is three `i24` in millimetres, so a coordinate is exact
within +-8,388.607 m and clamped to it beyond (the entity is drawn at the edge). `testdata/rec-larp1.csv`, the one real recording we have, runs from x -2,182 to -2,154 m and
y -5,722 to -5,648 m: 68 % of the range on its largest axis. No map extent is known that comes near +-8.4 km, so the
format stays; if the map turns out to be larger, a capability bit would switch to 2 mm steps (+-16.7 km), which a
client would announce in `HELLO_NET`, with `SNAPSHOT` (full `f32` poses) as the fallback for any entity out of range.

Optional `SNAPSHOT` tail `SNAP_ACK` (`u8 2`, `u32 upto`, `u32 mask`) rides after `SNAP_SPIN` (if any) when `NET_BATCH` is negotiated. 

**Delta snapshots were removed.** `NET_DELTA` (bit 2 of `HELLO_NET`, N4) used to let the server send `SNAPSHOT_QUANT` entries as deltas against a baseline the client confirmed with a trailing `u32 snap_seq` on `ACK`. It measured worse (upload 19 -> 38 kbps, server CPU +65 %, a small download gain), so the server never sets `NET_DELTA` and never sends the `base_seq` form. A client that still asks for `NET_DELTA` or appends `snap_seq` to its `ACK` is served normally: the server ignores both. The bit stays reserved and the client's decoder for the `base_seq` form stays, so old and new sides keep working.

### New Blobs (41–48)

| Kind | Name | Body | Direction |
|---|---|---|---|
| 41 | `HELLO_NET` | `u8 flags` (`NET_BATCH`, `NET_QUANT`, `NET_DELTA` (reserved: never answered), `NET_TOKEN`), optional `u32 token` (server -> client) | both ways |
| 42 | `HELLO_OBJECTS` | empty | both ways (`vimp_object_sync`, S4) |
| 43 | `OBJ_STATE` | `u32 model`, `f32 x, y, z`, `u8 state` (`OBJ_BROKEN`, `OBJ_LOOTED`, `OBJ_FRAG`), `u8 frag_idx`, `u16 flags` | both ways (S4) |
| 44 | `NPC_RELEASE` | `u16 net` | client -> server (`vimp_npc_handover`, S10) |
| 45 | `HELLO_TRAFFIC` | client: empty; server: `u8 max_traffic`, `u8 max_parked`, `u8 flags` (bit 0 handover, bit 1 parked) | both ways (`vimp_traffic_sync` / `vimp_parked_sync`, S13–S16) |
| 46 | `TRAFFIC_RELEASE` | `u16 net` | client -> server (`vimp_traffic_handover`, S16) |
| 47 | `HELLO_CRIME` | empty | both ways (`vimp_crime_sync`, S17–S21) |
| 48 | `CRIME_EVENT` | `u8 kind` (1..6 robbery/register/safe/alarm), `u32 loc_hash`, `f32 x, y, z`, `u8 state`, `u16 actor_net` | both ways (S17–S21) |
| 49 | `HELLO_KEYS` | `u8 state`: 0 a license of its own here, 1 its license from before, linked now, 2 its license, by the server key linked before | server -> client, after WELCOME, to a game whose HELLO ended with a server key ([Per-server keys](#per-server-keys)) |
| 50 | `HELLO_JS` | empty | client -> server, before HELLO_SCRIPTS: it runs JavaScript client scripts (a vimp.asi built with `VIMP_JS`, `js=1` in its vimp.ini; docs/JAVASCRIPT.md). Its START then lists a resource's `.js` client scripts with the `.lua` ones, in the manifest's order. An older server ignores it and lists only the `.lua` ones |
| 51 | `HELLO_CS` | empty | client -> server, before HELLO_SCRIPTS: it runs C# client scripts (a vimp.asi built with `VIMP_CSHARP`, `cs` on in its vimp.ini for this server; docs/CSHARP.md). Its START then lists a resource's `.net.dll` client scripts too, in the manifest's order. An older server ignores it and lists none of them |

`HELLO_NPCS` (27) server flags byte adds bit 1 (`NPCS_HANDOVER = 2`) when `vimp_npc_handover` is enabled.

### New Nodes (14–20) and Events (8–9)

| Node | Name | Data | Feature |
|---|---|---|---|
| 14 | `ACTIVITY` | `u8 kind` (0 none, 1 scenario, 2 phone, 3 converse), `u32 scenario_hash`, `u16 target_net`, `u8 flags` | S5 (`ped_activity_sync`). A player sends kind 1 while its ped is in a scenario, with the hash of the one a resource asked for (`TaskStartScenarioInPlaceHash`, `TaskStartScenarioAtPosition`), else 0; a receiver plays a non-zero hash on the copy while it lasts and leaves 0 alone |
| 15 | `NPC_REACT` | `u8 reaction` (0..5 flinch/knockdown/hands_up/flee/cower), `u16 actor_net`, `u32 t` | S9 (`npc_reactions`) |
| 16 | `TRAFFIC` | `u8 kind` (0 player, 1 driven, 2 parked), `u16 driver_npc_net` | S13–S16 (`traffic_sync`, `parked_sync`) |
| 17 | `WANTED` | `u8 stars`, `u32 score`, `f32 x, y, z`, `u8 flags` | S17 (`wanted_sync`) |
| 18 | `AIRCRAFT` | `u8 rotor_pct`, `u8 gear_state`, `u8 flags` | S26 (`veh_aircraft`) |
| 19 | `VEH_DAMAGE` | `u32 detached_mask`, `u8 deform_count`, `deform_count × (i8 x, y, z, u8 mag)` | S27 (`veh_damage_sync`) |
| 20 | `PED_PROPS` | `u32 prop_model`, `u16 bone`, `u8 flags`, `u32 hair_hash` | S28 (`ped_props_sync`) |

- `VEHSTATE` (`flags2` trailing byte) adds bits 1 `kHorn`, 2 `kEngineOn`, 3 `kSirenAudio`, 4 `kDoorsLocked`, 5 `kRadioKnown` (followed by `u32 radioStation`).
- `MOTION` adds state 12 (`MOTION_PARACHUTE`, S31), bit 2 (`MB_INJURED`, S29) and, after 0.3.3-beta.6, bit 3 (`MB_CHUTE_OPEN`): with state 12, the chute is open; without it, free fall. A receiver that does not know the bit reads state 12 alone.
- `MOTION` adds, after 0.3.3-beta.10, bit 4 (`MB_LADDER`): the player is on a ladder (`_IS_PED_CLIMBING_LADDER`). A
  receiver that knows it (`ladder_sync=1`, the default) puts the copy on the ladder with `TASK_CLIMB_LADDER`; one that does
  not plays the motion alone.
- `EVENT_RELOAD` (8): `u64 weapon_hash` (S22).
- `EVENT_PROJECTILE` (9): `u32 weapon_hash`, `f32 x, y, z`, `f32 vx, vy, vz` (S30).
- `EVENT_TELEPORT` (10, after 0.3.3-beta.6): `f32 x, y, z`. A player's game (`teleport_mark=1`, the default) sends it
  at the moment of its pose that moved more than 8 m from the one before faster than 60 m/s, or after a pause of a
  second, on foot. A receiver draws no way between the two poses (the one before until that moment, then the one
  after) and places the copy there once its timeline reaches it. A side that does not know it plays it as nothing.
  A server turns it off for everyone with `set vimp_teleport_mark off`.
