// People in the winter: the prints of whoever walks near the camera (native_snow.h), and warm clothes for the people of
// the street (SetStreetClothes). Included by vimp.cpp inside its namespace, after npcsync.h and entityPool.
//
// Clothes: a resource gives lists of garments (item hashes) for each sex and place; this picks some for each person,
// loads them and puts them on one by one, the way SetPlayerOutfitPiece does for our own ped (outfitsync.h). The pick
// goes by the person's id on the server, so every player sees the same person in the same clothes. Left as they are:
// players and their copies, peds of resources and missions, animals, whoever wears something warm already, and
// whoever wears a uniform's gear.
#pragma once

namespace snowpeople {

constexpr float kPrintsNear = 45.f, kDressNear = 75.f;
constexpr int kPlaces = 3;                 // outer, hat, legs
enum Place { OUTER, HAT, LEGS };
constexpr size_t kMostItems = 64, kAtOnce = 3;

std::vector<uint32_t> g_items[2][kPlaces];  // [0 male, 1 female]
std::string g_owner;                        // the resource that dresses them
int g_dressed = 0, g_refused = 0;

struct Someone {
    snow_tracks::Walker walk;
    uint64_t seen = 0, asked = 0, firstSeen = 0;
    bool onFoot = false, animal = false;
    bool settled = false;  // dressed, or not to be
};
std::unordered_map<uintptr_t, Someone> g_people;

struct Piece {
    Ped ped{};
    uintptr_t ptr = 0;
    uint32_t item = 0;
    int place = 0;
    alignas(16) uint8_t key[16]{};
    uint64_t started = 0, retry = 0;
};
std::vector<Piece> g_pieces;

bool wants() {
    for (const auto& sex : g_items) for (const auto& place : sex) if (!place.empty()) return true;
    return false;
}

// SetStreetClothes: nullptr, or why not.
const char* setItems(const std::string& resource, bool female, int place, std::vector<uint32_t> items) {
    if (place < 0 || place >= kPlaces) return "unknown place";
    if (items.size() > kMostItems) return "too many items";
    if (!osync::on() || !osync::g_body || !ometa::pieceReady() || !nativeExists(ometa::kWearNative)) return "not available";
    if (!g_owner.empty() && g_owner != resource) return "another resource dresses them";
    outfit::List all;
    for (uint32_t hash : items) all.push_back({hash, 0, 0});
    osync::allow("the street", all, GetTickCount64());
    g_items[female][place] = std::move(items);
    g_owner = wants() ? resource : std::string();
    for (auto& [ptr, one] : g_people) one.settled = false;
    return nullptr;
}

void resourceStopped(const std::string& resource) {
    if (g_owner != resource) return;
    for (auto& sex : g_items) for (auto& place : sex) place.clear();
    g_owner.clear();
    g_pieces.clear();
}

const std::unordered_set<uint32_t>& slotSet(int which) {
    static const auto make = [](std::initializer_list<const char*> names) {
        std::unordered_set<uint32_t> s;
        for (const char* n : names) for (const char* prefix : {"", "alt", "proxy"}) s.insert(joaatName(std::string(prefix) + n));
        return s;
    };
    static const std::unordered_set<uint32_t> sets[4] = {
        make({"sweatshirts", "hoodies", "jackets", "coats", "gilets", "vests"}),
        make({"hats", "helmets", "haircaps"}),
        make({"shorts", "skirts", "cycling"}),
        // Whoever has these on is at work, or in something whole.
        make({"armortorso", "holstersleg", "holstersarm", "holstersshoulder", "patches", "badges", "fullbody", "costume", "dress"}),
    };
    return sets[which];
}

// The person's own number, the same in every game: its id on the server. 0 while it has none.
uint32_t sharedId(uintptr_t ptr, const Ped& ped, bool& copy, bool& player) {
    copy = player = false;
    if (auto it = npcsync::g.byPtr.find(ptr); it != npcsync::g.byPtr.end())
        if (auto m = npcsync::g.mine.find(it->second); m != npcsync::g.mine.end()) return m->second.net;
    for (auto& [id, rm] : g_remotes) {
        if (!rm.spawned || rm.ped.a != ped.a || rm.ped.b != ped.b) continue;
        copy = rm.kind == ENTITY_PED;
        player = !copy;
        return id;
    }
    return 0;
}

uint32_t mix(uint32_t v) {
    v ^= v >> 16;
    v *= 0x7FEB352Du;
    v ^= v >> 15;
    v *= 0x846CA68Bu;
    return v ^ v >> 16;
}

// Looks at one person: true once there is nothing more to decide.
bool dress(uintptr_t ptr, const Ped& ped, uint64_t since, uint64_t now) {
    const Ped me = PLAYER::PLAYER_PED_ID();
    if ((ped.a == me.a && ped.b == me.b) || vh::invoke<bool>(0x73934974EDACB3CBull, ped)) return true;  // ours, or a player's
    bool copy = false, player = false;
    uint32_t id = sharedId(ptr, ped, copy, player);
    if (player) return true;
    // It gets its id from the server a moment after it is there. Without one (nobody shares people) any number does.
    if (!id && npcsync::active() && now - since < 4000) return false;
    if (!id) id = static_cast<uint32_t>(ptr >> 4) ^ 0x5A17u;
    if (!copy && vh::invoke<bool>(0xB24B442EEC7E6F09ull, ped)) return true;              // a resource's or a mission's
    if (copy && now - since < 2500) return false;                                          // dressed as its owner's first
    if (!vh::invoke<bool>(0x566D8862467FF9E2ull, ped) || vh::invoke<bool>(0x18AFB44582A4E077ull, ped)) return true;  // an animal, or dead
    if (!pedOrdersOk(ped) || !osync::hasClothes(ped)) return now - since > 15000;
    outfit::List worn;
    if (!osync::wears(ped, worn)) return now - since > 15000;
    bool has[4] = {};
    for (const outfit::Item& it : worn) {
        const uint32_t slot = osync::nSlot(it.hash);
        for (int k = 0; k < 4; ++k) has[k] |= slotSet(k).count(slot) != 0;
    }
    if (has[3]) return true;
    const bool female = !vh::invoke<bool>(0x8B7745B99260A055ull, ped);
    const uint32_t roll = mix(id * 2654435761u + 77);
    const auto add = [&](int place, uint32_t with) {
        const auto& items = g_items[female][place];
        if (items.empty()) return;
        Piece p;
        p.ped = ped;
        p.ptr = ptr;
        p.item = items[with % items.size()];
        p.place = place;
        if (ometa::anyPieceKey(ped, p.item, outfit::piecePack(0), osync::nSlot(p.item) != 0, p.key)) g_pieces.push_back(p);
        else ++g_refused;
    };
    if (!has[OUTER] && roll % 100 < 88) add(OUTER, roll >> 7);
    if (!has[HAT] && (roll >> 3) % 100 < 45) add(HAT, roll >> 11);
    if (has[LEGS]) add(LEGS, roll >> 15);
    return true;
}

// The garments under way: a few at once, each asked for, and put on when it is loaded.
void stepPieces(uint64_t now) {
    size_t busy = 0;
    for (size_t i = 0; i < g_pieces.size() && busy < kAtOnce;) {
        Piece& p = g_pieces[i];
        bool done = false, on = false;
        if (!ENTITY::DOES_ENTITY_EXIST(p.ped) || resolveEntity(&p.ped) != p.ptr || !pedOrdersOk(p.ped) || !osync::hasClothes(p.ped)) {
            done = true;
        } else if (!p.started) {
            p.started = now;
            done = !ometa::pieceResident(p.key) && !ometa::pieceRequest(p.key);
        } else if (now - p.started > 12000) {
            done = true;
        } else if (now >= p.retry && ometa::pieceResident(p.key)) {
            on = osync::wearLocalPiece(p.ped, p.key);
            done = on || p.retry;
            p.retry = now + 600;
        }
        if (on && p.place == LEGS) {  // long trousers: what was short comes off, now that there is something in its place
            outfit::List worn;
            if (osync::wears(p.ped, worn))
                for (const outfit::Item& it : worn) if (it.hash != p.item && slotSet(LEGS).count(osync::nSlot(it.hash))) osync::removeLocalPiece(p.ped, it.hash);
        }
        if (done) {
            ++(on ? g_dressed : g_refused);
            g_pieces.erase(g_pieces.begin() + static_cast<ptrdiff_t>(i));
        } else {
            ++busy;
            ++i;
        }
    }
}

void step(uint64_t now) {
    static uint64_t lookAt = 0, dressAt = 0, saidAt = 0;
    static int said = 0;
    float camera[3];
    const bool prints = native_snow::tracksOn(camera), clothes = !g_owner.empty();
    if (!prints && !clothes) {
        if (!g_people.empty()) g_people.clear();
        return;
    }
    if (clothes) stepPieces(now);
    if (now - lookAt < 33) return;
    const float passed = lookAt ? (now - lookAt) / 1000.f : 0.f;
    lookAt = now;
    if (!prints) {
        const Vector3 at = ENTITY::GET_ENTITY_COORDS(PLAYER::PLAYER_PED_ID(), FALSE);
        camera[0] = at.x, camera[1] = at.y, camera[2] = at.z;
    }
    bool looked = false;
    for (uintptr_t ptr : poolEntries(3, 8192)) {
        float x, y, z;
        if (!cellPos(ptr, x, y, z)) continue;
        const float off = std::hypot(x - camera[0], y - camera[1]);
        if (!(off < kDressNear) || !(std::fabs(z - camera[2]) < 40.f)) continue;
        Someone& one = g_people[ptr];
        if (now - one.seen > 1000) one = Someone{}, one.firstSeen = now;  // somebody else may have this place by now
        one.seen = now;
        const bool ask = prints && off < kPrintsNear && now >= one.asked;
        const bool look = clothes && !one.settled && !looked && now - dressAt >= 120 && g_pieces.size() < 24 && now - one.firstSeen > 700;
        if (ask || look) {
            Entity e;
            if (!clearworld::refOf(ptr, e, refbudget::For::Client)) {
                one.asked = now + 1000;
                continue;
            }
            if (ask) {
                one.asked = now + 500 + ptr / 64 % 200;
                one.onFoot = !vh::invoke<bool>(0xE2DA35F466854298ull, e, FALSE, FALSE, FALSE) && !vh::invoke<bool>(0xB68DFF497791C813ull, e) &&
                             !vh::invoke<bool>(0x53BB98DC221A3EDAull, e);  // in a vehicle, in the air, in water
                one.animal = !vh::invoke<bool>(0x566D8862467FF9E2ull, e);
            }
            if (look) {
                looked = true;
                dressAt = now;
                one.settled = dress(ptr, e, one.firstSeen, now);
                if (!one.settled) one.firstSeen = std::min(one.firstSeen, now);
            }
        }
        float print[4];
        if (prints && off < kPrintsNear && one.walk.step(x, y, passed, print) && one.onFoot)
            native_snow::print(print[0], print[1], print[2], print[3], one.animal ? 0.055f : 0.06f, one.animal ? z - 0.5f : z - 1.f);
    }
    for (auto it = g_people.begin(); it != g_people.end();) it = now - it->second.seen > 3000 ? g_people.erase(it) : std::next(it);
    if (clothes && now - saidAt > 60000) {
        saidAt = now;
        if (g_dressed + g_refused != said) logf("street clothes: %d garments put on, %d not, %zu waiting, %zu people near", g_dressed, g_refused, g_pieces.size(), g_people.size());
        said = g_dressed + g_refused;
    }
}

}  // namespace snowpeople
