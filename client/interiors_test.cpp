// interiors_test: interiors.cpp without the game. The reading of .interior files, and what the game's functions are
// given for one: a made-up image of the game holds a stand-in for each function at its address, and the lists of files
// they read.
#include "interiors.cpp"

using namespace interiors;

static int g_failed = 0;
static void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_failed;
}

static const std::string kRoom =
    "interior 1\nmap room_map\nname room\nworld 1691811576\nflags 9\noutside 2\nid 17258592727235535\n"
    "near -6341.15 2991.25 -95.88\nfar -6134.85 3197.75 109.06\nlo -6241.15 3091.25 4.12\nhi -6234.85 3097.75 9.06\n"
    "at -6238 3096.4 5.24\nrot 0 0 0 1\ntypes room_types\nsolid room 0 -2.15 -4.15 -0.12 2.15 0.35 2.82\n";

static std::string without(const std::string& line) {
    std::string s = kRoom;
    const size_t i = s.find("\n" + line);
    return s.erase(i, s.find('\n', i + 1) - i);
}
static std::string wrong(const std::string& text) {
    Interior o;
    return parse(text, o);
}

static void reading() {
    Interior o;
    check(parse(kRoom, o).empty(), "a good file is read");
    check(o.map == "room_map" && o.name == "room" && o.id == 17258592727235535ull && o.world == 1691811576u, "its names and numbers");
    check(o.at[1] == 3096.4f && o.rot[3] == 1.f && o.solids.size() == 1 && o.solids[0].box[5] == 2.82f, "its places");
    check(o.types.size() == 1 && o.types[0] == joaat("ROOM_types"), "its types, by the name the game uses");
    Interior types;
    check(parse("interior 1\r\ntypes a b\r\n\r\ntypes c\r\n", types).empty() && types.types.size() == 3 && types.name.empty(), "only types, Windows line ends");

    check(!wrong("").empty(), "an empty file is refused");
    check(!wrong(kRoom.substr(11)).empty(), "one without a version");
    check(!wrong("interior 2\ntypes a\n").empty(), "one of a later version");
    check(!wrong(without("solid")).empty() && !wrong(without("types")).empty() && !wrong(without("map")).empty(), "one without a part");
    check(!wrong(without("rot")).empty(), "one with no rotation");
    check(!wrong(kRoom + "door 1\n").empty(), "one with a word we don't know");
    check(!wrong(kRoom + "at 1 2\n").empty() && !wrong(kRoom + "at 1 2 nan\n").empty() && !wrong(kRoom + "at 1 2 x\n").empty(), "one with a bad number");
    check(!wrong(kRoom + "solid b 256 0 0 0 1 1 1\n").empty(), "one with a collision kind that does not fit");
    std::string many = kRoom;
    for (size_t i = 1; i < kMaxSolids; ++i) many += "solid b 0 0 0 0 1 1 1\n";
    check(wrong(many).empty() && !wrong(many + "solid b 0 0 0 0 1 1 1\n").empty(), "more collisions than fit");
    std::string t = "interior 1\n";
    for (size_t i = 0; i < kMaxTypes; ++i) t += "types a\n";
    check(wrong(t).empty() && !wrong(t + "types a\n").empty(), "more types than fit");
}

// ---- the made-up game ----
static uint8_t* image;
static std::string calls, said;
static uint8_t looseEntries[1024 * 48], typeState[64], mapState[8 * 64];
static struct { void** methods; uint8_t body[0x3000]; } looseFiles;
static bool pinnedWhileMapped, makes = true, faults;
static MapRecord gotMap;
static uint32_t gotType;
static PlacedRecord gotPlaced;
static uint64_t gotSolid;
static uint32_t gotSolidify, gotAway;
static uint32_t oneBucket = 0;
struct Name64 { uint64_t name; uint32_t slot, next; };
struct Name32 { uint32_t name, slot, next; };
static Name64 mapEntry, solidEntry;
static Name32 typeEntry, shapeEntry;

static void fSolidBox(uint64_t n, const float*) { calls += "solidBox "; gotSolid = n; }
static void fSolids(uint64_t, const uint32_t* l) { calls += l[1] == 1 && l[0] == 8 ? "solids " : "solids? "; }
static void fMap(const MapRecord* r, const uint32_t*) {
    calls += "map ";
    gotMap = *r;
    gotType = r->types[0];
    pinnedWhileMapped = typeState[0xC] & 1;
    if (faults) *reinterpret_cast<volatile int*>(8) = 0;
}
static void fPlaced(uint32_t, const PlacedRecord* r) { calls += "placed "; gotPlaced = *r; }
static void fMake() { calls += "make "; }
static bool made;
static void* fProxy(uint32_t) { return (calls.find("make ") != std::string::npos && makes) || made ? image : nullptr; }
static void fSolidify(uint32_t which) { calls += "solidify "; gotSolidify = which; *reinterpret_cast<uint32_t*>(image + 0xA4) = 9; }
static void fStreamBox(void*, uint32_t i, const float* b, const float*) { calls += b[0] > b[4] ? "away " : "box "; gotAway = i; }
static void* fArchive(void*, uint32_t) { return &looseFiles; }
static uint64_t nameOf(void*, uint32_t i) { return *reinterpret_cast<uint64_t*>(looseEntries + 48 * i + 0x20); }
static uint32_t typeOf(void*, uint32_t i) { return looseEntries[48 * i + 0x28]; }
static void* fSlot(void*, uint32_t) { return typeState; }
static void fKeep(uint8_t* done, const uint32_t*, const uint32_t*, const uint16_t*) { calls += "keep "; done[16] = 1; }
static void fRegister(uint32_t* index, uint32_t file) {
    calls += "register" + std::to_string(file) + " ";
    *index = 5;
    Name64& e = looseEntries[48 * file + 0x28] == 73 ? mapEntry : solidEntry;
    e = {nameOf(nullptr, file), 3, ~0u};
}

static void put(uint32_t rva, void* f) {
    uint8_t jump[12] = {0x48, 0xB8};
    memcpy(jump + 2, &f, 8);
    jump[10] = 0xFF;
    jump[11] = 0xE0;
    memcpy(image + rva, jump, 12);
}
template <class E>
static void list(const List& l, E* e) {
    at<void*>(l.buckets) = &oneBucket;
    at<uint32_t>(l.count) = 1;
    at<void*>(l.entries) = e;
}
static void looseFile(int i, uint64_t name, uint8_t type) {
    memcpy(looseEntries + 48 * i + 0x20, &name, 8);
    looseEntries[48 * i + 0x28] = type;
}

// A game that has read the room's archetypes and has its files among the loose ones, but in none of its lists.
static void newGame() {
    calls.clear();
    said.clear();
    made = faults = false;
    makes = true;
    mapEntry = solidEntry = {1, 0, ~0u};
    typeEntry = {joaat("room_types"), 0, ~0u};
    shapeEntry = {joaat("room"), 0, ~0u};
    typeState[0xC] = 5;
    at<uint32_t>(kMapStore + 0x58) = 0;
}

static Interior room() {
    Interior o;
    parse(kRoom, o);
    return o;
}

static void giving() {
    image = static_cast<uint8_t*>(VirtualAlloc(nullptr, 0xB06D000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
    g_game = image;
    g_log = [](const std::string& s) { said += s + "\n"; };
    check(unknownPart() != nullptr, "another build of the game is known as one");
    for (const Fn* f : {&kSolidBox, &kSolids, &kMap, &kPlaced, &kMake, &kArchive, &kProxy, &kStreamBox, &kSolidify, &kSlot, &kKeep})
        memcpy(image + f->at, f->head, sizeof f->head);
    check(unknownPart() && std::string(unknownPart()) == "register", "also when only the registration differs");
    memcpy(image + kRegisterAt + 12, kRegisterRest, sizeof kRegisterRest);
    check(!unknownPart(), "this build is known, with a hook on the registration");

    put(kSolidBox.at, reinterpret_cast<void*>(fSolidBox));
    put(kSolids.at, reinterpret_cast<void*>(fSolids));
    put(kMap.at, reinterpret_cast<void*>(fMap));
    put(kPlaced.at, reinterpret_cast<void*>(fPlaced));
    put(kMake.at, reinterpret_cast<void*>(fMake));
    put(kProxy.at, reinterpret_cast<void*>(fProxy));
    put(kSolidify.at, reinterpret_cast<void*>(fSolidify));
    put(kStreamBox.at, reinterpret_cast<void*>(fStreamBox));
    put(kArchive.at, reinterpret_cast<void*>(fArchive));
    put(kSlot.at, reinterpret_cast<void*>(fSlot));
    put(kKeep.at, reinterpret_cast<void*>(fKeep));
    // The registration: a trap where the hook would be, past it the eight pushes undone and our stand-in.
    memset(image + kRegisterAt, 0xCC, 12);
    const uint8_t undo[4] = {0x48, 0x83, 0xC4, 0x40};
    memcpy(image + kRegisterAt + 12, undo, 4);
    put(kRegisterAt + 16, reinterpret_cast<void*>(fRegister));
    check(openRegister(), "a way into the registration past the hook");

    void** methods = reinterpret_cast<void**>(image + kLooseFiles);
    methods[0x2B8 / 8] = reinterpret_cast<void*>(nameOf);
    methods[0x2C0 / 8] = reinterpret_cast<void*>(typeOf);
    looseFiles.methods = methods;
    *reinterpret_cast<uint8_t**>(reinterpret_cast<uint8_t*>(&looseFiles) + 0x25A8) = looseEntries;
    at<void*>(kArchives) = image;
    list(kMaps, &mapEntry);
    list(kCollisions, &solidEntry);
    list(kTypes, &typeEntry);
    list(kShapes, &shapeEntry);
    at<void*>(kTypeStore + 0x38) = typeState;
    at<uint32_t>(kTypeStore + 0x40) = 64;
    at<void*>(kMapStore + 0x38) = mapState;
    at<uint32_t>(kMapStore + 0x40) = 64;
    const uint64_t map = mapper::name64("room_map"), solid = mapper::name64("room");
    looseFile(70, solid, 11);  // the model's own name, of another type
    looseFile(71, solid, 6);

    newGame();
    Interior o = room();
    check(step(o) && !o.done && calls == "register71 ", "a file that is not there yet is waited for");
    looseFile(73, map, 73);
    calls.clear();
    check(step(o) && o.done, "then the interior goes in");
    check(calls == "register73 solidBox solids map placed make solidify ", "by the game's own calls, in the game's order");
    check(gotMap.name == map && gotMap.flags == 9 && gotMap.world == 1691811576u && gotMap.typeCount == 1 && gotType == joaat("room_types"),
          "the map it is told of");
    check(gotPlaced.map == map && gotPlaced.name == solid && gotPlaced.joaatName == joaat("room") && gotPlaced.id == 17258592727235535ull &&
              gotPlaced.at[2] == 5.24f && gotPlaced.hi[0] == -6234.85f && gotPlaced.rot[3] == 1.f,
          "the interior it is told of");
    check(gotSolid == solid && gotSolidify == ~0u, "its collision");
    check(!pinnedWhileMapped && typeState[0xC] == 5, "the archetypes' mark is off for the map only");

    newGame();
    made = true;
    o = room();
    check(step(o) && o.done && calls.find("make") == std::string::npos, "one the game has already is not made twice");

    newGame();
    makes = false;
    o = room();
    check(step(o) && o.done && calls.find("away ") != std::string::npos && (gotAway & 0x3FFFFF) == 3 && typeState[0xC] == 5,
          "the map of one the game refuses never streams in");

    newGame();
    typeEntry.name = 1;
    o = room();
    check(step(o) && !o.done && calls.empty(), "nothing is called before its archetypes are there");

    newGame();
    at<uint32_t>(kMapStore + 0x58) = 0xFFFFFFFEu;
    o = room();
    check(step(o) && !o.done && calls.find("register73") == std::string::npos, "nothing is entered in a full list");

    newGame();
    faults = true;
    o = room();
    check(!step(o) && typeState[0xC] == 5 && said.find("step map") != std::string::npos, "a fault in the game stops the rest and leaves its marks as they were");

    newGame();
    typeState[0xC] = 4;
    o = {};
    parse("interior 1\ntypes room_types\n", o);
    check(step(o) && o.done && calls == "keep " && typeState[0xC] == 5, "a list of types keeps them loaded");
}

int main() {
    reading();
    giving();
    std::printf(g_failed ? "%d failed\n" : "all good\n", g_failed);
    return g_failed != 0;
}
