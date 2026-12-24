// native_snow: the game's own snow on the ground and falling, which build 1.0.2.1 has but never turns on.
// Numbers of the game's snow renderer and weather are set while a resource asks for snow, and the game's own come back
// after. Five of the game's pixel shaders are swapped in memory for ones rebuilt from them (snow_shader.h) when the game
// makes its pipelines: without snow they draw as the game's do. Two functions of the game are hooked, from the first tracks
// on: the one that gives the snow pass its picture of the ground near the camera, and the one that closes a frame.
#pragma once

#include "snow_cabin.h"

#include <cstdint>
#include <vector>

namespace native_snow {

// From DllMain, before the game makes its device and pipelines: where the shaders are swapped. Never logs.
void early(uintptr_t image, uint32_t build);
// The game's own device calls again (the client is unloaded while the game goes on).
void unhook();
// `log` takes one line. nullptr when ready, or why snow is not available on this game.
const char* init(uintptr_t image, uint32_t build, void (*log)(const char*));
// What there is to be from now on: `falling` from 0 (none) to 1 (a blizzard); `light`: how bright the snow is by day, 0.3
// to 1 (the game's own, all but white), anything else: as it is. False when not available.
bool set(bool ground, float falling, float light = 0.f);
// Game script thread, every frame: works twice a second.
void step(uint64_t now);
// Game script thread, every frame after step: where wheels roll the snow is pressed down, and with time it fills up.
void tracks(uint64_t now);
// Whether there are tracks to leave now, and around which place.
bool tracksOn(float (&camera)[3]);
// A foot came down between these places, at the height z.
void print(float ax, float ay, float bx, float by, float half, float z);
// The insides of the nearest vehicles that have a roof: no snow is drawn there. Snow lies on all else of a vehicle that
// looks up. Until this was called for the first time it lies on lacquered paint only.
struct Cabin { uintptr_t entity; uint32_t id; snow_cabin::Cabin cabin; };
constexpr size_t kCabins = 8;
void cabins(const std::vector<Cabin>& all);
// 1: the snow pass was told of them, -1: that does not work here, 0: not yet.
int cabinsTold();
// The vehicles about, with the box of each: the wind of a drive takes their snow.
struct Vehicle { uintptr_t entity; uint32_t id; snow_cabin::Box box; };
void vehicles(const std::vector<Vehicle>& all);
// The grip of a vehicle's tyres, each wheel's own number: pointers to them, up to 16. 0: not to be had. Whether there is snow
// or not; read again for each use, as a wheel may be gone.
int grips(uintptr_t entity, uint32_t id, float* (&at)[16]);
// Those that lose snow now, the nearest first, and how much of it is to be seen (0 to 1).
struct Losing { uintptr_t entity; uint32_t id; snow_cabin::Box box; float speed[2]; float strong; };
std::vector<Losing> losing();
// Everything as the game had it, at once (a resource stopped, the client is unloaded).
void off();
// Whether the game has built the ground's cover (some seconds after it was asked for).
bool built();
// Whether the game draws the flakes with our light, and the ground's snow with that on vehicles.
bool flakesLit();
bool carsCovered();

}  // namespace native_snow
