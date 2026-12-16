# The F8 console

VI:MP has a console in the game, like FiveM's. Press **F8** to open it and F8 or Esc to close it. While it is open,
the game gets no keys. `console_key` in vimp.ini picks another key; `console=0` turns it off.

F8 is also VODKA's vehicle camera under larp. The console hides its key from the game layer, so F8 only opens the
console.

## What it shows

Every line of vimp.log as it is written: errors in red, warnings in amber. The lines you type are in aqua, and the
console's answers in white. PgUp and PgDn scroll, Ctrl+L empties it.

## Commands

Type `help` for the list and `help <command>` for one. Tab completes a command; Up and Down bring back the lines you
typed.

| Command | What it does |
|---|---|
| `help [command]` | the commands and how to use them |
| `clear` | empties the console |
| `resmon [0 \| 1]` | shows or hides what each resource takes (see below) |
| `nui_devtools` | opens WebView2 DevTools for active resource pages (NUI) |
| `settings` | the settings you can change here, with their values |
| `cmdlist` | every command: the console's, the chat's, the client resources' and the server's |
| `say <text>` | a chat line; `say /kick 3` is a server command |
| `quit` | closes the game |

**Settings.** `debug`, `prompt_debug`, `fps`, `tag_range`, `ui_scale`. The name
alone says the value, and turns an on/off one over (`debug` turns debug mode on or off). With a value it sets it:
`tag_range 80`. A change lasts until the game closes; vimp.ini keeps the value for the next time.

**Test commands.** `ents`, `mark <text>`, `clearworld [peds | cars]`, `tasks`, `scripts [kill <name>]`, `controls`.
They need debug on (`debug 1`). Until 0.3.0-beta.5 they were chat commands with `/`; the chat now says where they
went.

**The rest.** The chat's own commands (`players`, `id`, `pos`, `tp`, `time`, `kill`, `ping`) work here without the
slash. So do the commands the server's client scripts register (`RegisterCommand`). Anything else goes to the server
as `/<line>`, as if typed in the chat.

## resmon

`resmon` shows a panel on the right, also with the console closed:

- **This game:** each client resource, the milliseconds its Lua takes per frame (average over the last second), its
  longest call in that second, and the memory of its Lua state.
- **Server:** the same per server resource, in milliseconds per second. The server only answers players its access
  lists allow `command.resmon` (`add_ace group.admin command allow` covers it); for others the panel says it is for
  admins. An older server does not answer.

A call from one resource into another (an export, an event) counts for both: the caller waited for it.

The server's own console has `resmon` too.

## Experimental fast respawn

This isolated-test feature is off by default. A server may set `setr vimp_fast_respawn "death"` and each
player must also opt in with **F2 > Respawn > Fast respawn (test)** or the launcher's advanced settings.
Setting the server policy to `off`, an absent or invalid policy, an older server, or `scripts=0` leaves the
normal game sequence alone. The server policy wins over the player's choice and is checked again before the
call. Older experimental clients do not understand this policy. Only the death location is supported:
`vimp_spawn` and custom destinations do not control respawn.

The original VI:MP death panel is not the game's WASTED screen. After consistent life has been observed,
the feature requires coherent death and continuous rest: finite ground height from -0.25 to 1 m and speed
from 0 to 0.5 m/s, no air, falling, ragdoll, water or vehicle. Rest must be confirmed for 500 ms within
eight seconds of panel entry and then maintained for four seconds; the panel also needs four seconds of
continuous submission. Motion resets rest. Water, vehicles, invalid readings and read failures disqualify
the death. These bounds cannot prove safe collision or distinguish every fall. Display blockers, loss of
connection, changed ped/session or a frame gap stop the attempt; chat may close within 500 ms after death.
Any resource or personal NUI page blocks the feature, even unfocused. To use a custom death resource,
disable this feature; replacing only its panel is not supported.

At most one guarded `RESURRECT_PED` call is made per death, without a teleport or retry. A black overlay is
submitted after the call; coherent live signals start one second of black and then a 1.5-second fade. It
clears after at most four seconds from the call, or immediately on a failed guard. Live signals do not prove
that control, camera, collision, saves or multiplayer synchronization are correct. A native exception or
failed observation does not guarantee recovery. Test only with isolated, independently backed-up data and
a rollback client; do not use on production data.
