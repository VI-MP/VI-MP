// Reads a vehicle's engine and gearbox from the game for GetVehicleDrivetrain. Read only: nothing here writes to the
// game. Included by vimp.cpp after animsync.h (the checks are in drivetrain.h). Addresses and layout: docs/ENGINE-ADDRESSES.md.
#pragma once

namespace drivetrainread {
using drivetrain::Raw, drivetrain::Readings, drivetrain::kMaxGears, drivetrain::kMaxEngines;
constexpr uint32_t kBuild = 1794606036u;  // game_scarlett_master.exe 1.0.2.1
// A component of a vehicle by its id (the u32 at the vehicle's +0x9C); 0: it has none.
constexpr GameFn kSimple{0x00575280, {0x89,0xC8,0x25,0x00,0x00,0x3E,0x00,0x3D,0x00,0x00,0x04,0x00,0x75,0x23,0x81,0xE1}, "simple vehicle"};
constexpr GameFn kGearbox{0x05056860, {0x89,0xC8,0x25,0x00,0x00,0x3E,0x00,0x3D,0x00,0x00,0x04,0x00,0x75,0x3A,0x81,0xE1}, "gearbox"};
constexpr GameFn kEngine{0x050572A0, {0x89,0xC8,0x25,0x00,0x00,0x3E,0x00,0x3D,0x00,0x00,0x04,0x00,0x75,0x3A,0x81,0xE1}, "engine"};
constexpr GameFn kHeatRead{0x03CFD7A0, {0xC5,0xFA,0x10,0x42,0x68,0xC3,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC}, "engine temperature"};
constexpr GameFn kSound{0x0506C3D0, {0xE9,0x4B,0x6D,0xD6,0xFF,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC}, "vehicle sound"};
constexpr GameFn kSoundUse{0x0083D711, {0x48,0x8B,0x01,0xFF,0x90,0x60,0x01,0x00,0x00,0x48,0x89,0xC1,0xBA,0x3E,0x9F,0xCB}, "sound parts"};
constexpr GameFn kSoundPart{0x04DD9C70, {0x48,0x83,0xEC,0x28,0xE8,0x17,0x00,0x00,0x00,0x48,0x85,0xC0,0x74,0x08,0x48,0x8B}, "sound part"};
constexpr GameFn kTurboUse{0x00A9F3B5, {0xC5,0xFA,0x10,0x56,0x68,0x48,0x8B,0x4E,0x40,0xBA,0xF8,0x02,0xCF,0x5E,0xE8,0xE8}, "turbo level"};
constexpr uint32_t kTurboType = 0x0662EF90, kTurbo = 0x63CB9F3E;  // joaat("turbo")
constexpr uint32_t kCodeEnd = 0x05F41000;
constexpr size_t kEngineSize = 0x120;

template <typename T> T at(uintptr_t p, size_t offset) { return *reinterpret_cast<const T*>(p + offset); }
inline bool aligned(uintptr_t p) { return p >= 0x10000 && p < 0x800000000000ull && !(p & 7); }
inline uintptr_t part(uintptr_t base, const GameFn& f, uint32_t id) {
    return reinterpret_cast<uintptr_t (__fastcall*)(uint32_t)>(base + f.rva)(id);
}

bool supported(uintptr_t base) {
    static const bool ok = [base] {
        if (::vimp::gamehost::runtime_info().game_build_stamp() != kBuild) return false;
        for (const GameFn* f : {&kSimple, &kGearbox, &kEngine, &kHeatRead})
            if (!headMatches(base, *f)) {
                logf("drivetrain: off: the %s at +0x%X is not what the dump has (%s)", f->what, f->rva, headText(base, f->rva).c_str());
                return false;
            }
        return true;
    }();
    return ok;
}

bool turboSupported(uintptr_t base) {
    static const bool ok = headMatches(base, kSound) && headMatches(base, kSoundUse) && headMatches(base, kSoundPart) &&
                           headMatches(base, kTurboUse);
    return ok;
}

float readTurbo(uintptr_t base, uint32_t id) {
    __try {
        const uintptr_t sound = part(base, kSound, id);
        if (!aligned(sound) || !aligned(at<uintptr_t>(sound, 0))) return -1;
        const uintptr_t getter = at<uintptr_t>(at<uintptr_t>(sound, 0), 0x160);
        if (getter < base + 0x1000 || getter >= base + kCodeEnd) return -1;
        const uintptr_t parts = reinterpret_cast<uintptr_t (__fastcall*)(uintptr_t)>(getter)(sound);
        if (!aligned(parts)) return -1;
        const uintptr_t turbo = reinterpret_cast<uintptr_t (__fastcall*)(uintptr_t, uint32_t)>(base + kSoundPart.rva)(parts, kTurbo);
        if (!aligned(turbo) || at<uintptr_t>(turbo, 0) != base + kTurboType || at<uintptr_t>(turbo, 0x40) != sound) return -1;
        return at<float>(turbo, 0x68);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

const char* sample(uintptr_t base, Entity vehicle, Raw& raw, uint32_t& id) {
    __try {
        const uintptr_t object = carFn<uintptr_t (__fastcall*)(const void*)>(2)(&vehicle);
        if (!object) return "invalid vehicle";
        id = at<uint32_t>(object, 0x9C);
        if ((id & 0x3E0000) != 0x40000) return "not a vehicle";
        if (part(base, kSimple, id)) return "the vehicle is too far away";
        const uintptr_t gearbox = part(base, kGearbox, id), engine = part(base, kEngine, id);
        if (!aligned(gearbox) || !aligned(engine)) return "the vehicle has no engine";
        const uintptr_t box = gearbox + 0x10, ratios = at<uintptr_t>(box, 0x28), engines = at<uintptr_t>(engine, 0xF0);
        if (!aligned(ratios) || !aligned(engines)) return "the vehicle has no engine";
        raw.slots = at<int>(box, 0xD4);
        raw.first = at<int>(box, 0xE8);
        raw.reverse = at<int>(box, 0xE4);
        raw.gear = at<int>(box, 0xC4);
        raw.next = at<int>(box, 0xCC);
        raw.finalDrive = at<float>(box, 0x78);
        raw.clutch = at<float>(box, 0x58);
        for (int i = 0; i < raw.slots && i < kMaxGears; ++i) raw.ratios[i] = at<float>(ratios, i * sizeof(float));
        raw.speed = at<float>(engines, 0x34);
        raw.limit = at<float>(engines, 0x70);
        raw.idle = at<float>(engines, 0x74);
        raw.engines = at<int>(engine, 0xEC);
        for (int i = 0; i < raw.engines && i < kMaxEngines; ++i) {
            const uintptr_t e = engines + kEngineSize * i;
            raw.load += at<float>(e, 0x44);
            raw.heat += at<float>(e, 0x68);
            raw.combustion |= at<uint8_t>(e, 0xED) == 0;
        }
        return nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return "unreadable vehicle";
    }
}

const char* get(Entity vehicle, Readings& out) {
    const auto base = reinterpret_cast<uintptr_t>(vimp::host::gameBase());
    if (!base || !carFnsReady() || !supported(base)) return "unverified game build";
    if (!vehicle.valid()) return "invalid vehicle";
    if (!scriptLock()) return "unreadable vehicle";
    Raw raw;
    uint32_t id = 0;
    const char* error = sample(base, vehicle, raw, id);
    if (!error && turboSupported(base)) raw.turbo = readTurbo(base, id);
    scriptUnlock();
    return error ? error : drivetrain::read(raw, out);
}
}  // namespace drivetrainread
