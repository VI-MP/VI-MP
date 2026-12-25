VI:MP @VERSION@ - native Linux client for PengVIn
=================================================

This is the VI:MP client for the game running natively on Linux under PengVIn. It is not the Windows client:
players on larp, VIctory or VODKA (Wine or Proton) use the Windows release.

What you need
-------------
- Linux, x86_64, glibc 2.35 or newer (Ubuntu 22.04 or newer, Debian 12 or newer).
- PengVIn, set up and able to start the game (its title folder chosen in its own settings).
- GTK 3 and WebKitGTK 4.1 (Debian and Ubuntu: libgtk-3-0 and libwebkit2gtk-4.1-0), for the pages of server resources
  (HUDs, menus). Without them the game still runs, resource pages do not show.
- For voice chat: libopus (libopus0), and PulseAudio or PipeWire (their pulse server) or ALSA for the microphone.
  Without them the game runs and voice stays off. Others are heard through PengVIn's own audio.
- curl, for the public server list. The .NET runtime and bubblewrap (the bwrap program), only for resources with
  client C#. It runs locked in a box; where that cannot be made (a system that forbids unprivileged user namespaces,
  as Ubuntu 24.04 can), no C# runs and the log says why.
- Optional: Noto Sans CJK or DejaVu Sans installed, for server names in other scripts (otherwise they are left out).

Install and play
----------------
  ./vimp install                  puts the client into PengVIn's mods folder (it finds PengVIn by itself)
  ./vimp play <host[:port]>       starts the game on that server
  ./vimp servers --public         the saved and public servers

The client stays installed. Started from PengVIn on its own, the game is offline: press F2 to pick a server,
Enter twice on one restarts the game on it. `./vimp remove` takes the client out of the mods folder again.

What is in it
-------------
  vimp                the launcher: a window when run with no command, else the command line
  mod.toml, libvimp_mod.so, vimp-linux-helper, vimp-linux-nui
                      the client; `vimp install` copies these four. The helper holds the network for the game;
                      vimp-linux-nui draws resource pages (WebKitGTK) off screen for the mod
  v8/                 JavaScript for resources (libvimp_js.so and V8's libraries); stays beside vimp
  cs/                 the C# API for resources; stays beside vimp
  client.sha256       SHA-256 of the client files, checked before they are copied
  licenses/, LICENSE, THIRD_PARTY.md   licences

Do not move the files in v8/ or cs/ away from vimp. `vimp update` (or the launcher window) takes the newest release's Linux client archive, checks its SHA-256 and replaces the files beside `vimp`; your config.ini is never touched. Not done yet on Linux: streamed files from servers (built, not seen with a real server).
Waiting on PengVIn: in the chat and the console, digits and punctuation come out as on a US keyboard, so on another
layout `@`, `#` and `£` are wrong (letters are right); AltGr characters cannot be typed yet. See linux/PARITY.md.
