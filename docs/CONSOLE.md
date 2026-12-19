# The F8 console

VI:MP has a console in the game, like FiveM's. Press **F8** to open it and F8 or Esc to close it. While it is open,
the game gets no keys. `console_key` (the launcher's Settings, Keys, or F2) picks another key; `console=0` turns it off.

F8 is also VODKA's vehicle camera under larp. The console hides its key from the game layer, so F8 only opens the
console.

## What it shows

Every line of vimp.log as it is written: errors in red, warnings in amber. The lines you type are in aqua, and the
console's answers in white. PgUp and PgDn scroll, Ctrl+L empties it. The one exception is a script error that a
resource hid with `CancelEvent()` ([CLIENT-API.md](CLIENT-API.md#script-errors)): it is only in vimp.log.

Each line has its time. A long line goes on over several rows, and an error shows its whole stack. A line can have up
to 16,384 characters here, and vimp.log keeps the first 4,096.

What a resource prints (`[resource] ...`) takes its colour from how it starts: `error` is red and `warning` amber, so a
line that only talks about an error stays plain. `^1` makes it red and `^3` amber; the console does not show the
`^0` to `^9` codes. In JavaScript and in a page, `console.error` is red and `console.warn` amber. The `console` of the
pages is shown too, as `nui: [resource] ...`: at most 20 lines and 20 errors every 2 seconds per page.

## Filtering and copying

| Key | What it does |
|---|---|
| Ctrl+F | filters while you type: only the lines with all these words, in any case. Enter keeps the filter and goes back to the commands, Esc takes it away |
| Ctrl+E | only the errors, then the errors and the warnings, then every line |
| Ctrl+Up, Ctrl+Down | picks a line, or a value of an open object |
| Enter | opens or closes the object picked, when you have typed nothing |
| Ctrl+C | copies the line or the value picked, whole (or the text selected in the line you type) |

The top of the console says what it filters and how many lines match. `filter` does the same as a command:
`filter errors shop` shows the errors with "shop", and `filter` alone shows every line.

## Objects and arrays

A line with an object or an array has an arrow. It shows a short version until you open it: Ctrl+Up to pick the line,
Enter to open it, Ctrl+Down to go into it, and Enter again on a value with an arrow of its own.

| In | How to print one |
|---|---|
| Lua | `print('Test object:', json.encode(t))` |
| JavaScript, and a page | `console.log('Test object:', object)` |

The console reads the text of the line, so any line with JSON works, from C# too. A very large object stops after about
12,000 characters and says how many entries are left out.

## Commands

Type `help` for the list and `help <command>` for one. Tab completes a command; Up and Down bring back the lines you
typed.

| Command | What it does |
|---|---|
| `help [command]` | the commands and how to use them |
| `clear` | empties the console |
| `filter [errors \| warnings] [text]` | only the lines with these words; alone, every line (see above) |
| `resmon [0 \| 1]` | shows or hides what each resource takes (see below) |
| `profiler record <frames>` | records what each resource's scripts run, frame by frame; `profiler view` opens it (see below) |
| `nui_devtools` | opens WebView2 DevTools for active resource pages (NUI). On a server with `setr vimp_nui_devtools off`, only for a player its access lists allow `vimp.nui_devtools` |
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

## profiler

`resmon` says which resource is slow; `profiler` says what in it. It records every call into a resource's scripts with
FiveM's commands, in the game (F8) and in the server's own console, where a frame is a server tick:

| Command | What it does |
|---|---|
| `profiler record <frames>` | records so many frames and stops by itself. 200 to 500 is a good start |
| `profiler record start`, `profiler record stop` | records until you stop it |
| `profiler resource <name> [frames]` | records only what that resource runs |
| `profiler status` | whether it records, and how much it holds |
| `profiler view [name]` | shows the recording, or a saved one, as a page: in the game it opens in your browser, the server writes the file and says where |
| `profiler save <name>` (or `saveJSON`) | keeps it as `<name>.json` |

Files go to `%LOCALAPPDATA%\ViMP\profiles` in the game and to `profiles` beside `server.cfg` on the server. The page
works without a network: the script time of each frame, the calls of the frame you pick, and the resources, threads
and handlers that took the most. The `.json` is Chrome's trace format, which <https://ui.perfetto.dev> and
`chrome://tracing` open too.

What a recording shows:

- **Calls**, with the resource in brackets: `tick (chat)`, `event [chat:addMessage] (chat)`, `command [car] (admin)`,
  `NUI callback [close] (menu)`, `export [pay] from shop (bank)`, `load [client.lua] (shop)`.
- **Threads and handlers** inside them, by where their function was written: `shop/client.lua:12`.
- **Scopes of your own**, in Lua, JavaScript or C#: `ProfilerEnterScope('find the nearest shop')` before the work and
  `ProfilerExitScope()` after it. A scope still open when its thread waits ends there. `ProfilerIsRecording()` tells
  whether one is being recorded.

A resource that calls another one waits for it, so both have that time. It does not show each Lua function: use scopes
to look closer. JavaScript and C# show as the call into them, not their own functions. On the server, what a JavaScript
resource does in its own timers (`setTimeout`) is not in it; `resmon` counts that. A recording ends by itself at 300,000
calls. It holds resource, file, event and command names, never what was sent.
