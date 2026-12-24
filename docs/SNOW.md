# Snow

GTA VI (build 1.0.2.1) has its own renderer for snow on the ground and a particle that can fall as snow, but no weather of
the game ever turns either on. The client can, for a resource. Nothing changes on a server whose resources do not ask.

- [What a player sees](#what-a-player-sees)
- [Use it in a resource](#use-it-in-a-resource)
- [Functions](#functions)
- [How it works](#how-it-works)
- [What it costs](#what-it-costs)
- [Limits](#limits)
- [Working on it](#working-on-it)

## What a player sees

| Part | What it does |
|---|---|
| Ground | Snow on roads, grass, roofs, trees and rocks. It builds up in a few seconds, and is a little less than white by day so that its relief shows |
| Falling | Flakes in place of the rain, from a few slow ones to a blizzard, lit at dusk and at night too |
| Tracks | Wheels and feet press the snow down, with the tyre's pattern in it. New snow fills them in minutes, faster the harder it falls |
| Vehicles | Snow gathers on every vehicle in about four minutes of snowfall. A drive blows it off, with a cloud behind it. Closed cars stay clean inside, open ones get snow on their seats |
| People | The people of the street can be given coats, hats and long trousers |
| Roads | A resource can lower the grip of the tyres |

## Use it in a resource

`fxmanifest.lua`:

```lua
fx_version 'cerulean'
game 'common'
client_script 'client.lua'
```

`client.lua`, snow for everybody who has the resource, with moderate snowfall:

```lua
local FALLING = 0.4

if type(SetWorldSnow) ~= 'function' then return end  -- an older client: it keeps its weather

local ok, why = SetWorldSnow(true, FALLING)
if not ok then return print('no snow: ' .. tostring(why)) end
SetRain(FALLING)  -- the flakes are the game's rain: without rain nothing falls

-- Slippery roads for the vehicle we drive ourselves.
CreateThread(function()
    local held
    while true do
        local ped = PlayerPedId()
        local vehicle = GetVehiclePedIsIn(ped, false)
        if vehicle == 0 or GetPedInVehicleSeat(vehicle, -1) ~= ped then vehicle = nil end
        if held ~= vehicle then
            if held and DoesEntityExist(held) then SetVehicleTyreGrip(held, 1.0) end
            held = vehicle and SetVehicleTyreGrip(vehicle, 0.75) and vehicle or nil
        end
        Wait(1000)
    end
end)
```

- **Rain.** Falling snow is the game's rain drawn as snow. Use a dry weather (for example `vimp_weather am_overcast`) and
  set the rain yourself with `SetRain`, as above, or use a rainy weather and leave `SetRain` out. `SetRain(-1.0)` gives
  the rain back to the weather.
- **The same for all players.** The functions are local to each game. To change the snowfall for everybody, keep it in a
  state bag (`GlobalState.snowfall = 0.8` on the server) and call `SetWorldSnow` when it changes. How much snow lies on a
  vehicle, and where the tracks are, each game works out by itself.
- **Fade it.** Changing `falling` in small steps (0.02 a second) looks better than a jump.
- **Turn it off** with `SetWorldSnow(false, false)`, or by stopping the resource: every value goes back to the game's.
  Snow already in the air takes some seconds to land.

## Functions

The full signatures are in [CLIENT-API.md](CLIENT-API.md#vimp-game-helpers-gta-vi-wrappers--extensions). They are Lua only.

| Function | Use |
|---|---|
| `SetWorldSnow(ground, falling [, light])` | Snow on the ground, how hard it falls (0.0 to 1.0) and how bright it is by day (0.3 to 1.0) |
| `GetWorldSnow()` | What is on now, whether the cover is built, and whether this game draws lit flakes and snow on vehicles |
| `SetStreetClothes(female, place, items)` | Garments for the people of the street: `'outer'`, `'hat'` or `'legs'` |
| `GetStreetClothesCount()` | How many garments this client has put on |
| `SetVehicleTyreGrip(vehicle, grip)` | The grip of a vehicle's tyres, as a part of its own |

### Winter clothes

```lua
SetStreetClothes(false, 'outer', { 0xF5F369F0, 0xA0BB0395 })  -- two warm tops
SetStreetClothes(false, 'outer', {})  -- none any more
```

- `items` are the hashes `SetPlayerOutfitPiece` takes; `GetPlayerOutfit` and `GetSharedNpcOutfit` show those of a ped.
- Who gets which garment goes by the person's id on the server, so all players see the same person in the same clothes.
- Left alone: players and their copies, peds of resources and missions, animals, whoever wears a coat or a hat already,
  and whoever wears the gear of a uniform. Whoever has shorts on gets one of `'legs'` in their place.
- One resource at a time. What people already wear stays on when it stops; new people come as the game makes them.

## How it works

`client/native_snow.cpp` sets the numbers the game's snow renderer and weather read. The game's own are kept and put back.
Method and numbers come from [Dynamic Weather & Seasons](https://github.com/kGierek/dynamic-weather-seasons) by
lagman-kgierek (GPL-3.0-or-later), ported to C++ and changed; each file says what.

| File | What is in it |
|---|---|
| `native_snow.h/.cpp` | The switches, the falling flakes, the two pictures of tracks, the hooks |
| `snow_shader.h` | Rebuilds five of the game's pixel shaders in memory |
| `snow_tracks.h` | The pictures of the tracks: a near one with the shape of each dent, and a simpler one for farther off |
| `snow_coats.h` | How much snow a vehicle has, and its pattern, which goes along with it |
| `snow_cabin.h` | Which part of a vehicle is under its roof |
| `snow_cars.h` | The vehicles near the camera, the cloud behind them, the grip |
| `snow_people.h` | Footprints, and clothes for the people of the street |

**Shaders.** The game's flakes are black without the sun, its snow pass leaves vehicles out, and grass and fields far off
stay green. When the game creates its pipelines, the client swaps those five shaders for ones rebuilt from the bytes the
game hands over. Each is known by its size, digest and a hash of its program; any other is left alone, and one the driver
refuses is asked for again as the game has it. No code or asset of the game is in the repository, only the added
instructions. Without snow the rebuilt shaders draw what the game's do.

**Tracks.** Near the camera (full up to 35 m, gone at 50 m) a 1024 x 1024 picture says where the snow is pressed and how a
tyre lay. It is handed over up to 33 times a second while something rolls, and 10 times otherwise, only when it changed.

**Vehicles.** Snow is laid on whatever of a vehicle looks up, any paint. A vehicle's inside is what lies below its
windscreen, roof and rear window: 41 probes from above find those once for each model. Whatever is not clearly open counts
as closed. Between two frames a car moves, so the nearest ones are read where the game closes a frame.

**Hooks and addresses.** Two entries of the D3D12 device's table and two functions of the game. All addresses, and how each
is checked, are in [ENGINE-ADDRESSES.md](ENGINE-ADDRESSES.md#snow). On any other game build `SetWorldSnow` answers
`false, "unsupported"` and nothing is hooked.

## What it costs

Measured outside the game, on one core of a Linux machine: moving the near picture on takes 0.3 ms, the far one 0.8 ms,
each only every few metres; drawing one step of a wheel 0.001 ms; putting twelve vehicles into the picture 0.24 ms. Each
picture handed over is a 2 MB texture. In the game, on one PC, it took 1 to 5
frames a second at most, depending on the area. Other graphics cards have not been tried.

## Limits

- Build 1.0.2.1 only.
- Glass gets no snow, and there is no snow inside buildings.
- Tracks are seen up to about 60 m, and are not kept once the camera is farther away.
- Raindrops cannot fall while there is snow: all rain falls as snow.
- Snow does not change how people or vehicles move. For vehicles there is `SetVehicleTyreGrip`.
- How a vehicle's snow looks is not synced. Two players may see a little more or less of it on the same car.

## Working on it

`snow_shader_test` and `snow_tracks_test` need no game and no Windows; `tools/test-client.sh` runs them. In the game,
`vimp.log` says what happened:

| Line | Meaning |
|---|---|
| `snow: ready` / `snow: unavailable, check ...` | Whether this game is the known one |
| `snow: the ground's cover is built` | The renderer has built its cover |
| `snow: the ground snow shader is ours in 1 pipelines, refused 0` | The swapped shaders are in use |
| `snow: pressed tracks lie near the camera` | The near picture is in use |
| `snow on vehicles: the roofs of 6 models seen, 1 taken as usual` | How many cabins were measured, and how many guessed |
| `tyre grip: 0.75 of its own 1.00 on 4 wheels` | `SetVehicleTyreGrip` found the wheels |
