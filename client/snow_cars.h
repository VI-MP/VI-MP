// The vehicles near the camera, for the snow on them (native_snow): which have a roof over their seats, and where, so that
// none is laid in there; which are about, as the wind of a drive takes their snow; the snow that is seen to fly off; and
// the grip of a vehicle's tyres. Included by vimp.cpp after clearworld.h.
//
// Whatever is not clearly open counts as closed. Where its cabin is, probes from above say, once for each model.
//
// The cloud of snow is ported from Dynamic Weather & Seasons, src/snow/shed.rs, commit de89393,
// https://github.com/kGierek/dynamic-weather-seasons, by lagman-kgierek, GPL-3.0-or-later.
#pragma once

namespace snowcars {

constexpr float kCabinsNear = 45.f, kNear = 80.f;  // m from the camera
constexpr uint64_t kRoofState = 0xB0FD0B996326BA85ull;    // GET_CONVERTIBLE_ROOF_STATE: 0 up, 2 down (vehsync.h)
constexpr uint64_t kConvertible = 0x4393C2F18484220Cull;  // IS_VEHICLE_A_CONVERTIBLE (vehicle, FALSE)
constexpr uint64_t kHaveRoof = 0x1D786AA96BCE2FAFull;     // DOES_VEHICLE_HAVE_ROOF (vehicle)
constexpr int kTries = 4;

struct Model { bool settled = false, seen = false; int tries = 0; uint64_t next = 0; snow_cabin::Cabin cabin{}; };
std::unordered_map<uintptr_t, Model> g_models;  // by the game's record of the model
struct Roof { uint32_t id = 0; bool asked = false, down = false, has = true; uint64_t next = 0; };
std::unordered_map<uintptr_t, Roof> g_roofs;
int g_seen = 0, g_usual = 0;

bool axes(uintptr_t e, float (&m)[3][3]) {
    for (int i = 0; i < 3; ++i)
        for (int k = 0; k < 3; ++k)
            if (!readF32(e + 0x40 + i * 16 + k * 4, m[i][k]) || !(std::fabs(m[i][k]) < 1.1f)) return false;
    return true;
}

// The box of the model about its middle.
bool boxOf(uintptr_t record, snow_cabin::Box& b) {
    for (int k = 0; k < 3; ++k)
        if (!readF32(record + 0x30 + k * 4, b.lo[k]) || !readF32(record + 0x40 + k * 4, b.hi[k])) return false;
    const float wide = b.hi[0] - b.lo[0], lng = b.hi[1] - b.lo[1], high = b.hi[2] - b.lo[2];
    return wide > 0.3f && wide < 12.f && lng > 1.f && lng < 30.f && high > 0.4f && high < 8.f;
}

// How high it is at each probe. The number of those that hit it.
int measure(const float (&at)[3], const float (&m)[3][3], const snow_cabin::Box& b, float (&top)[snow_cabin::kProbes]) {
    int hits = 0;
    const float x = (b.lo[0] + b.hi[0]) / 2 - (b.hi[0] - b.lo[0]) * 0.12f;  // beside the middle: no mirror, no aerial
    for (int i = 0; i < snow_cabin::kProbes; ++i) {
        top[i] = snow_cabin::kNothing;
        const float y = snow_cabin::along(b, i);
        const auto place = [&](float z) {
            return vec(at[0] + m[0][0] * x + m[1][0] * y + m[2][0] * z, at[1] + m[0][1] * x + m[1][1] * y + m[2][1] * z, at[2] + m[0][2] * x + m[1][2] * y + m[2][2] * z);
        };
        const int probe = SHAPETEST::START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE(place(b.hi[2] + 0.6f), place(b.lo[2]), 2, PLAYER::PLAYER_PED_ID(), 7);
        if (!probe) continue;
        alignas(16) uint8_t hit[32] = {}, end[32] = {}, normal[32] = {}, ent[32] = {};
        const int state = static_cast<int>(vh::invoke<uint64_t>(0xAEF704E212175383ull, probe, (uint64_t)(uintptr_t)hit, (uint64_t)(uintptr_t)end,
                                                                (uint64_t)(uintptr_t)normal, (uint64_t)(uintptr_t)ent, 0ull));
        if (state != 2 || !hit[0]) continue;
        float p[3];
        std::memcpy(p, end, sizeof p);
        const float z = (p[0] - at[0]) * m[2][0] + (p[1] - at[1]) * m[2][1] + (p[2] - at[2]) * m[2][2];
        if (!(z > b.lo[2] - 0.1f && z < b.hi[2] + 0.5f)) continue;
        top[i] = z;
        ++hits;
    }
    return hits;
}

// ---- the snow that flies off

constexpr uint64_t kSpray = 0xC4881C2F, kCore = 0xC27BFEA1;  // the effect, and the asset that is always loaded (joaat)
constexpr float kThick = 0.6f * 0.15f, kSize = 0.2f;
// What drives it (joaat of the name), and what that is from the least snow lost to the most.
struct Driven { uint64_t name; float least, most; };
constexpr Driven kDriven[] = {{0x0F3805B5, 0.5f, 0.5f}, {0xD27AC355, 0.3f, 0.3f}, {0x96BEECA0, 0.6f, 1.f}, {0x89A858E5, 0.3f, 1.f},
                              {0xBCA972D6, 0.3f, 1.f},  {0xF997622B, 0.3f, 1.f},  {0xE3FD54C5, 0.2f, 0.8f}, {0x6CE0A51A, 0.2f, 0.8f}};
struct Cloud { uintptr_t entity; uint32_t id; int spot, handle; uint32_t owner; float strong, told; Vector3 at; };
std::vector<Cloud> g_clouds;
// The game stops an effect only for the script it was started in, and ours runs in one of the game's, not always the same.
// One that is to stop meanwhile is sent far under the ground, and stopped when ours is in its script again.
struct Away { int handle; uint32_t owner; Vector3 at; uint64_t since; bool removed; };
std::vector<Away> g_away;
int g_cloudsFailed = 0, g_cloudsMade = 0;
uint64_t g_cloudNext = 0;

void cloudAt(int handle, Vector3 at, float turn) { vh::invoke<void>(0x36B017C42C5B56A0ull, handle, at, vec(0, 0, turn)); }
void letGo(const Cloud& c, uint32_t here, uint64_t now) {
    if (c.owner == here) return vh::invoke<void>(0xF774ECC4DD68F0C5ull, c.handle, FALSE);
    const Vector3 at = vec(c.at.x, c.at.y, c.at.z - 300.f);
    cloudAt(c.handle, at, 0);
    vh::invoke<void>(0xDCB08FAB77879189ull, c.handle, 0.f);
    g_away.push_back({c.handle, c.owner, at, now, false});
}

void clouds(uint64_t now) {
    static uint64_t then = 0, lookAt = 0;
    const float passed = then && now - then < 100 ? (now - then) / 1000.f : 0.f;
    then = now;
    std::vector<native_snow::Losing> all;
    if (g_cloudsFailed < 4) all = native_snow::losing();
    if (all.empty() && g_clouds.empty() && g_away.empty()) return;
    const uint32_t here = vh::invoke<uint32_t>(0x9410969FAAADA3CBull);
    if (!here) return;
    const bool look = now - lookAt >= 500;
    if (look) lookAt = now;
    for (size_t i = 0; i < g_away.size();) {
        Away& a = g_away[i];
        bool done = a.owner == here;
        if (done) vh::invoke<void>(0xF774ECC4DD68F0C5ull, a.handle, FALSE);
        else if (!a.removed && now - a.since > 5000) vh::invoke<void>(0x359DC497784A6FA1ull, a.at, 2.f), a.removed = true;
        else if (look && !vh::invoke<BOOL>(0x9E1770D5622A500Aull, a.handle)) done = true;
        if (done) g_away.erase(g_away.begin() + static_cast<ptrdiff_t>(i));
        else ++i;
    }
    if (vh::invoke<BOOL>(0x5729033625EDA6F2ull) || vh::invoke<BOOL>(0x6F9A64F38E2B40A7ull) || vh::invoke<BOOL>(0x20D007B80AB8D37Full)) all.clear();
    struct Wanted { uintptr_t entity; uint32_t id; int spot; Vector3 at; float turn, scale, strong; };
    std::vector<Wanted> to;
    for (size_t n = 0; n < all.size(); ++n) {
        const auto& l = all[n];
        float at[3], m[3][3];
        uint32_t id = 0;
        const float v = std::hypot(l.speed[0], l.speed[1]);
        if (!readU32(l.entity + 0x9C, id) || id != l.id || !cellPos(l.entity, at[0], at[1], at[2]) || !axes(l.entity, m) || m[2][2] < 0.4f || !(v > 1.f)) continue;
        // From the roof, and of the two nearest from the hood as well.
        const float spots[2][2] = {{0.45f, 0.95f}, {0.8f, 0.65f}};
        for (int s = 0; s < (n < 2 ? 2 : 1); ++s) {
            const float x = (l.box.lo[0] + l.box.hi[0]) / 2, y = l.box.lo[1] + (l.box.hi[1] - l.box.lo[1]) * spots[s][0], z = l.box.lo[2] + (l.box.hi[2] - l.box.lo[2]) * spots[s][1];
            to.push_back({l.entity, l.id, s, vec(at[0] + m[0][0] * x + m[1][0] * y + m[2][0] * z, at[1] + m[0][1] * x + m[1][1] * y + m[2][1] * z, at[2] + m[0][2] * x + m[1][2] * y + m[2][2] * z),
                          std::atan2(-l.speed[0], l.speed[1]), kSize * std::clamp((l.box.hi[0] - l.box.lo[0]) / 1.9f, 0.5f, 1.4f), l.strong});
        }
    }
    const auto tell = [](Cloud& c) {
        if (std::fabs(c.strong - c.told) < 0.004f) return;
        c.told = c.strong;
        vh::invoke<void>(0xDCB08FAB77879189ull, c.handle, kThick * c.strong);
        for (const Driven& d : kDriven) vh::invoke<void>(0x4F05327FC98B0C76ull, c.handle, d.name, d.least + (d.most - d.least) * c.strong, FALSE);
    };
    std::vector<Cloud> kept;
    for (Cloud& c : g_clouds) {
        const Wanted* w = nullptr;
        for (const Wanted& t : to) if (t.entity == c.entity && t.id == c.id && t.spot == c.spot && t.strong >= 0.06f) w = &t;
        if (!w || (look && !vh::invoke<BOOL>(0x9E1770D5622A500Aull, c.handle))) {
            letGo(c, here, now);
            continue;
        }
        cloudAt(c.handle, w->at, w->turn);
        c.at = w->at;
        c.strong += std::clamp(w->strong - c.strong, -0.6f * passed, 0.6f * passed);  // little by little, or it flickers
        tell(c);
        kept.push_back(c);
    }
    g_clouds.swap(kept);
    if (now < g_cloudNext || g_away.size() >= 24) return;
    for (const Wanted& w : to) {
        bool runs = w.strong < 0.12f;
        for (const Cloud& c : g_clouds) runs |= c.entity == w.entity && c.id == w.id && c.spot == w.spot;
        if (runs) continue;
        vh::invoke<void>(0x3DCB22ED5EF24F80ull, kCore);
        const int handle = vh::invoke<int>(0x98DF1D7AC33CD18Cull, kSpray, w.at, vec(0, 0, w.turn), w.scale, FALSE, FALSE, FALSE, FALSE, 0);
        if (handle <= 0) {
            ++g_cloudsFailed;
            g_cloudNext = now + 1000;
            if (g_cloudsFailed == 4) logf("snow off vehicles: the effect does not start: none is seen to fly");
            return;
        }
        g_cloudsFailed = 0;
        if (!g_cloudsMade++) logf("snow off vehicles: the first cloud runs");
        vh::invoke<void>(0x9E39EF33DC678603ull, handle, 1.f, 1.f, 1.f, FALSE);
        Cloud c{w.entity, w.id, w.spot, handle, here, 0.f, -1.f, w.at};
        tell(c);
        g_clouds.push_back(c);
        return;  // one a frame
    }
}

// ---- grip

// A vehicle whose tyres hold less: what each wheel had, and what it is to have. Written again each frame, as the game may put
// its own back; given back when nobody asks for less any more.
struct Grip { uintptr_t entity; uint32_t id; float part; int count; float own[16]; };
std::vector<Grip> g_grips;

bool applyGrip(Grip& g, float part) {
    float* at[16];
    if (native_snow::grips(g.entity, g.id, at) != g.count) return false;
    for (int i = 0; i < g.count; ++i) *at[i] = g.own[i] * part;
    return true;
}

bool setGrip(Entity v, float part) {
    const uintptr_t entity = resolveEntity(&v);
    uint32_t id = 0;
    if (!entity || !readU32(entity + 0x9C, id)) return false;
    auto it = std::find_if(g_grips.begin(), g_grips.end(), [&](const Grip& g) { return g.entity == entity && g.id == id; });
    if (it == g_grips.end()) {
        if (part >= 1.f) return true;
        Grip g{entity, id, part, 0, {}};
        float* at[16];
        g.count = native_snow::grips(entity, id, at);
        if (!g.count) {
            static bool told = false;
            if (!told) logf("tyre grip: the wheels are not to be read");
            told = true;
            return false;
        }
        for (int i = 0; i < g.count; ++i) g.own[i] = *at[i];
        logf("tyre grip: %.2f of its own %.2f on %d wheels", part, g.own[0], g.count);
        g_grips.push_back(g);
        it = g_grips.end() - 1;
    }
    it->part = part;
    const bool ok = applyGrip(*it, part);
    if (part >= 1.f || !ok) g_grips.erase(it);
    return ok;
}

// Every vehicle its own back.
void gripsBack() {
    for (Grip& g : g_grips) applyGrip(g, 1.f);
    g_grips.clear();
}

// ----

void step(uint64_t now) {
    static uint64_t lookAt = 0, saidAt = 0;
    static int said = -1;
    float camera[3];
    const bool on = native_snow::tracksOn(camera) && native_snow::carsCovered();
    clouds(now);
    for (size_t i = 0; i < g_grips.size();) {
        if (applyGrip(g_grips[i], g_grips[i].part)) ++i;
        else g_grips.erase(g_grips.begin() + static_cast<ptrdiff_t>(i));  // the vehicle or a wheel is gone
    }
    if (!on || now - lookAt < 100) return;
    lookAt = now;
    struct Car { uintptr_t ptr, record; uint32_t id; float off; snow_cabin::Box box; };
    std::vector<Car> cars;
    for (uintptr_t ptr : poolEntries(2, 8192)) {
        Car c{ptr, 0, 0, 0, {}};
        float x, y, z;
        uint64_t record = 0;
        if (!cellPos(ptr, x, y, z)) continue;
        c.off = std::hypot(std::hypot(x - camera[0], y - camera[1]), z - camera[2]);
        if (!(c.off < kNear) || !readU32(ptr + 0x9C, c.id) || !readU64(ptr + 0x20, record) || !record || !boxOf(record, c.box)) continue;
        c.record = record;
        cars.push_back(c);
    }
    std::sort(cars.begin(), cars.end(), [](const Car& a, const Car& b) { return a.off < b.off; });
    std::vector<native_snow::Vehicle> about;
    for (const Car& c : cars) if (about.size() < 48) about.push_back({c.ptr, c.id, c.box});
    native_snow::vehicles(about);
    std::vector<native_snow::Cabin> cabins;
    bool measured = false;
    int asked = 0;
    for (const Car& car : cars) {
        if (cabins.size() >= native_snow::kCabins || car.off > kCabinsNear) break;
        const snow_cabin::Box& b = car.box;
        if (b.hi[0] - b.lo[0] < 1.1f || b.hi[2] - b.lo[2] < 0.9f) continue;  // a bike, a kart
        Roof& roof = g_roofs[car.ptr];
        if (roof.id != car.id) roof = Roof{car.id};
        if (now >= roof.next && asked < 2) {
            ++asked;
            Entity e;
            if (clearworld::refOf(car.ptr, e, refbudget::For::Client)) {
                roof.down = vh::invoke<BOOL>(kConvertible, e, FALSE) && vh::invoke<int>(kRoofState, e) != 0;
                roof.has = vh::invoke<BOOL>(kHaveRoof, e) != FALSE;
                roof.asked = true;
            }
            roof.next = now + 1500 + car.ptr / 64 % 500;
        }
        Model& model = g_models[car.record];
        if (roof.down) continue;
        if (!model.settled && !measured && now >= model.next) {
            float at[3], m[3][3], top[snow_cabin::kProbes];
            if (cellPos(car.ptr, at[0], at[1], at[2]) && axes(car.ptr, m) && m[2][2] > 0.7f) {
                measured = true;
                model.next = now + 700;
                const bool enough = measure(at, m, b, top) >= snow_cabin::kProbes / 2;
                model.seen = enough && snow_cabin::cabinOf(b, top, model.cabin);
                model.settled = model.seen || ++model.tries >= kTries;
                if (model.settled) {
                    if (!model.seen) model.cabin = snow_cabin::usual(b);
                    ++(model.seen ? g_seen : g_usual);
                }
            }
        }
        // Open only when neither the probes nor the game know of a roof.
        if (model.settled && !model.seen && roof.asked && !roof.has) continue;
        cabins.push_back({car.ptr, car.id, model.settled ? model.cabin : snow_cabin::usual(b)});
    }
    native_snow::cabins(cabins);
    if (g_roofs.size() > 512) g_roofs.clear();
    const int all = g_seen + g_usual * 100 + native_snow::cabinsTold() * 10000;
    if (all != said && now - saidAt > 15000) {
        saidAt = now;
        said = all;
        logf("snow on vehicles: the roofs of %d models seen, %d taken as usual; the pass %s of them", g_seen, g_usual,
             native_snow::cabinsTold() > 0 ? "is told" : native_snow::cabinsTold() < 0 ? "cannot be told" : "was not told yet");
    }
}

}  // namespace snowcars
