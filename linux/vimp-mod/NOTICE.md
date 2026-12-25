# Notice

`src/` (Rust) and `compat/` (C++) are PengVIn's ViceHook shim ("vhshim"), copied from
`mods/kerosene/` of the PengVIn source tree (GPL-3.0-or-later, see `LICENSE.pengvin-GPL3`). Only the
entry symbol was renamed (`kerosene_start` to `vimp_start`) and the doc line that names it.

`sdk/vicehook/` is ViceHook's plugin SDK (MIT, copyright Ethan Aldrich; its `LICENSE` and
`NOTICE.md` stay with it). `sdk/vicehook/inc/natives.h` is adapted from the GTA VI NativeDB of
ScriptHook VI (https://github.com/modpapi/scripthook-vi), licensed CC BY 4.0, as that header says.

The shim was written for Kerosene (MIT, ACDevkit, `LICENSE.kerosene-MIT`). VI:MP is
GPL-3.0-or-later; these entries are in `THIRD_PARTY.md`.

`vendor/pengvin-mod/` is PengVIn's `crates/pengvin-mod` (GPL-3.0-or-later), unchanged apart from its
manifest. `port/ghost_spawner.cpp` adapts Kerosene's `vspawn::ped` (`upstream/src/spawn.cpp`, MIT, ACDevkit; the
create sequence is ViceHook's): it is in `THIRD_PARTY.md` too.
