#include <windows.h>
#include <string>
#include <map>
#include <set>
#include <cstdio>
#include "facegeometry.h"
#include "face_renderer_call.h"
struct Entity {
    int value;
    bool valid() const { return value != 0; }
};
constexpr uint16_t kMirrorId = 0xffff;
constexpr int ENTITY_PLAYER = 1;
struct Other {
    Entity ped;
    int kind = ENTITY_PLAYER;
    bool left = false, spawned = true;
};
std::map<int, Other> g_remotes;
namespace vimp {
namespace host {
void* gameBase() { return nullptr; }
}
namespace gamehost {
struct Info {
    unsigned game_build_stamp() { return 0; }
};
Info runtime_info() { return {}; }
}
}
namespace pedread {
Entity local_ped() { return {1}; }
}
bool readBytes(uintptr_t a, void* out, size_t n) {
    if (!a) return false;
    memcpy(out, (void*)a, n);
    return true;
}
auto stream = (uint32_t*)_aligned_malloc(80000, 65536);
uintptr_t pieces[10]{}, app[10]{}, handler[45]{}, ped[8]{}, model[25]{}, obj[120]{};
uintptr_t remotePed[8]{};
uintptr_t resolve(const void* ref) {
    return static_cast<const Entity*>(ref)->value == 3 ? (uintptr_t)&remotePed : (uintptr_t)&ped;
}
unsigned called = 0;
bool acceptFrame = true;
uint32_t __stdcall refresh(size_t at, size_t len) {
    if (at != (uintptr_t)stream || len != 128 + 8983 * 8) abort();
    ++called;
    return acceptFrame ? 1 : 0;
}
namespace playerbones {
constexpr int remoteLimit = 24;
int bound = 0;
bool boundSlots[remoteLimit]{};
bool bindRemote(int slot, Entity, uintptr_t, const face::Shape&) {
    if (!boundSlots[slot]) ++bound;
    boundSlots[slot] = true;
    return true;
}
void detachRemote(int slot) {
    if (boundSlots[slot]) --bound;
    boundSlots[slot] = false;
}
bool aligned = false;
void setEyes(uintptr_t actor, const face::Shape& shape) {
    aligned = actor == reinterpret_cast<uintptr_t>(ped) && face::eyeOffset(shape).scale != 0;
}
void clearEyes() { aligned = false; }
}
#include "playerface.h"
uint32_t joaatName(const std::string&) { return 0; }
#include "playerskin.h"
#include "playeriris.h"
#include "remoteappearance.h"
#define CHECK(x)                                                                                                       \
    do {                                                                                                               \
        if (!(x)) {                                                                                                    \
            printf("failed line %d\n", __LINE__);                                                                      \
            return 1;                                                                                                  \
        }                                                                                                              \
    } while (0)

int testSkin() {
    using namespace playerskin;
    alignas(16) unsigned char memory[0x400]{}, data[5][0x200]{}, native[0x58]{};
    auto slots = reinterpret_cast<uintptr_t*>(memory + 0x220);
    SkBlock bank{};
    View view{};
    view.app = reinterpret_cast<uintptr_t>(memory);
    Stacks result{};
    for (int z : zones) {
        bank.hash[2 * z] = 100 + z;
        bank.hash[2 * z + 1] = 200 + z;
        bank.pre[2 * z + 1] = 0x90000 + z * 0x100;
        slots[z] = view.stacks[z] = 0x40000 + z * 0x100;
        result[z] = reinterpret_cast<uintptr_t>(data[z]);
        *reinterpret_cast<uintptr_t*>(data[z]) = bank.pre[2 * z + 1];
        *reinterpret_cast<int*>(data[z] + 0x1d0) = 1;
        *reinterpret_cast<float*>(data[z] + 8) = 0.3f;
    }
    slots[3] = 123;
    CHECK(hasTone(result, -30, bank) && !hasTone(result, 30, bank) && !hasTone(result, -15, bank));
    slots[4] = 0;
    CHECK(!publish(view, result) && slots[0] == view.stacks[0] && slots[2] == view.stacks[2]);
    slots[4] = view.stacks[4];
    CHECK(publish(view, result) && slots[3] == 123 && slots[4] == result[4]);
    Layers plan{};
    Stacks original{};
    original[1] = result[1];
    original[3] = 123;
    memset(native + 0x18, 0xff, 29);
    *reinterpret_cast<uint32_t*>(native + 0x48) = 999;
    *reinterpret_cast<uintptr_t*>(data[1]) = reinterpret_cast<uintptr_t>(native);
    CHECK(plan.prepare(original, 45, bank) && plan.n == 5 && plan.names[3] == 104 && plan.levels[3] == 45);
    CHECK(plan.names[4] == 999 && plan.levels[4] == 30);
    *reinterpret_cast<int*>(data[1] + 0x1d0) = 30;
    CHECK(!Layers{}.prepare(original, -30, bank));
    CHECK(!set("test", 0) && set("test", 101));
    base = reinterpret_cast<uintptr_t>(&resolve) - 0x0526E340;
    ped[5] = reinterpret_cast<uintptr_t>(handler);
    ped[4] = reinterpret_cast<uintptr_t>(model);
    model[12] = 1;
    handler[42] = view.app;
    memory[0x3a2] = 2;
    CHECK(session.active.get());
    owner = "test";
    session.original = view.stacks;
    session.applied = desired = -30;
    CHECK(set("other", 0) && !session.apply(-30));
    session.cache[70] = result;
    slots[3] = 456;
    playerskin::tick({1});
    CHECK(session.applied == -30 && session.cache[70] == result && slots[3] == 456);
    for (int z : zones)
        CHECK(slots[z] == result[z]);
    slots[2] = 345;
    View changed;
    CHECK(changed.get());
    session.observe(changed);
    CHECK(!session.applied && !session.cache[70][0] && session.original[2] == 345);
    CHECK(slots[0] == result[0] && slots[1] == result[1] && slots[4] == result[4]);
    CHECK(!set("test", 0));
    CHECK(owner.empty() && !desired && slots[2] == 345 && slots[3] == 456);
    CHECK(slots[0] == view.stacks[0] && slots[1] == view.stacks[1] && slots[4] == view.stacks[4]);
    ped[4] = model[12] = handler[42] = 0;
    return 0;
}
int testIris() {
    using namespace playeriris;
    CHECK(privateData(L"D:\\vodka\\vimp\\player\\data"));
    CHECK(privateData(L"C:/Local/ViMP/larp/player/data/"));
    CHECK(!privateData(L"D:\\vodka\\data") && !privateData(L"D:\\vimp\\..\\data"));
    CHECK(!choice(0) && !choice(0xffffffff));
    CHECK(resolve(male) == male && resolve(female) == female);
    const Source* source = nullptr;
    for (const auto& c : colors) {
        State v[2]{};
        v[0].name = worn;
        v[0].drawable = c.stock == male ? 0xe764076cbee4bc35ULL : 0x8b77064d77daeedcULL;
        v[0].diffuse = c.stock == male ? 0x794f6d1c8c269f94ULL : 0x429453b7a2eb9980ULL;
        v[0].normal = 12;
        v[0].material = 84;
        v[1] = v[0];
        v[1].name = 99;
        Record parent{71, 0, 2, 2, reinterpret_cast<uintptr_t>(v), slot};
        Record stock{c.stock == male ? 0x7E8E71E1u : c.stock, 71, 0, 0, 0, slot};
        auto lookup = [&](uint32_t id, Record& out) {
            out = id == 71 ? parent : stock;
            return true;
        };
        Kit kit{};
        CHECK(plain(c.local) == c.stock && choice(c.choice) == &c && prepare(c, kit, lookup, source));
        CHECK(applyTo(c.stock, 0, c.local) == c.local);
        CHECK(applyTo(c.local, c.local, 0) == c.stock);
        const auto other = c.stock == male ? female : male;
        CHECK(applyTo(other, 0, c.local) == other && applyTo(123, 0, c.local) == 123);
        for (const auto& to : colors)
            if (to.stock == c.stock) CHECK(applyTo(c.local, c.local, to.local) == to.local);
        const uint64_t expectedModel = c.stock == male ? 0xe764076cbee4bc35ULL : v[0].drawable;
        CHECK(kit.variants[0].drawable == expectedModel && kit.variants[1].drawable == expectedModel);
        CHECK(kit.variants[0].diffuse == c.diffuse);
        CHECK(c.stock != male || (expectedModel != 0x82d38ac5e3b9aa3dULL && expectedModel != 0xb29b037c20fad147ULL));
        CHECK(kit.variants[1].diffuse == c.diffuse &&
              v[0].diffuse == (c.stock == male ? 0x794f6d1c8c269f94ULL : 0x429453b7a2eb9980ULL));
        CHECK(kit.variants[0].normal == 12 && kit.variants[0].material == 84);
        CHECK(!matches(kit.row, kit));
        Kit game = kit;
        game.row.states = reinterpret_cast<uintptr_t>(game.variants);
        CHECK(matches(game.row, kit));
        game.variants[0].drawable = 0xb29b037c20fad147ULL;
        CHECK(!matches(game.row, kit));
        v[0].drawable = 0xb29b037c20fad147ULL;
        CHECK(!prepare(c, kit, lookup, source));
        parent.count = 100;
        CHECK(!prepare(c, kit, lookup, source));
    }
    for (int available : {0, 1, 2}) {
        const Source* selected = nullptr;
        State state{};
        state.name = worn;
        state.normal = 0x010a3a958f93af6eULL;
        auto lookup = [&](uint32_t id, Record& out) {
            const bool primary = id == 0x7e8e71e1u;
            if (available == 2 || (primary && available == 1) || (!primary && id != 0x9ab7318cu)) return false;
            state.drawable = primary ? 0xe764076cbee4bc35ULL : 0x0752677a234b3987ULL;
            state.diffuse = primary ? 0x794f6d1c8c269f94ULL : 0x242b967b64e4e425ULL;
            out = {id, primary ? 0x173c96beu : 0xc9b36f61u, 1, 1, uintptr_t(&state), slot};
            return true;
        };
        for (const auto& color : colors) {
            if (color.stock != male) continue;
            Kit kit{};
            CHECK(prepare(color, kit, lookup, selected) == (available != 2));
            if (available == 2) {
                CHECK(!selected);
                continue;
            }
            CHECK(selected == &maleSources[available]);
            CHECK(kit.row.count == 1 && kit.row.id == color.local && kit.variants[0].diffuse == color.diffuse);
            CHECK(kit.variants[0].drawable == state.drawable && kit.variants[0].normal == state.normal);
        }
    }
    uintptr_t actor[8]{}, drawable[45]{}, app[8]{}, list[34]{}, rows[10]{};
    uintptr_t meshes[3][3]{}, groups[3][4]{}, tables[3]{}, shaders[3][3]{}, params[3][5]{};
    actor[5] = uintptr_t(drawable);
    drawable[42] = uintptr_t(app);
    app[3] = app[5] = 1ull | (1ull << 32);
    app[4] = uintptr_t(list);
    app[6] = uintptr_t(rows);
    list[2] = colors[5].local;
    for (int i = 0; i < 3; i++) {
        meshes[i][2] = uintptr_t(meshes[i]);
        rows[3 * i] = uintptr_t(meshes[i]);
        rows[3 * i + 1] = uintptr_t(groups[i]);
        groups[i][2] = uintptr_t(&tables[i]);
        groups[i][3] = 1;
        tables[i] = uintptr_t(shaders[i]);
        shaders[i][2] = uintptr_t(params[i]);
        params[i][4] = (1ull << 63) | 12345;
    }
    CHECK(bindings(uintptr_t(actor), colors[5].local, 12345) == Binding::Ready);
    CHECK(bindings(uintptr_t(actor), colors[4].local, 12345) == Binding::Loading);
    params[1][4] = (1ull << 63) | 76543;
    CHECK(bindings(uintptr_t(actor), colors[5].local, 12345) == Binding::Different);
    params[1][4] = 0;
    CHECK(bindings(uintptr_t(actor), colors[5].local, 12345) == Binding::Loading);
    puts("iris fixture passed: 11 mappings, consistent male palette, stock female eyes and three material bindings");
    return 0;
}
int testGeometry(uintptr_t detached) {
    using namespace playerface;
    const auto start = GetTickCount64();
    const auto& bank = face::references();
    printf("reference load %llu ms\n", GetTickCount64() - start);
    constexpr float originY[] = {-.134225f, -.130768f, -.134100f, -.131300f};
    CHECK(bank.size() == std::size(originY));
    for (size_t target = 0; target < bank.size(); ++target) {
        const auto& h = bank[target].target;
        CHECK(h.n == 8983 && h.base[1] == originY[target]);
        printf("target %s %s\n", target < 2 ? "story" : "neutral", target % 2 ? "female" : "male");
        memcpy(stream + 24, h.base, 12);
        memcpy(stream + 28, h.step, 12);
        auto v = reinterpret_cast<uint64_t*>(stream + 32);
        memcpy(v, h.orig.data(), bytes);
        constexpr int count = 20;
        std::vector<face::Words> samples;
        face::Profile candidate{9, 9, 50};
        candidate.extended = true;
        for (int mother = 9; mother < 9 + count; ++mother) {
            for (int father = 9; father < 9 + count; ++father) {
                candidate.mother = mother;
                candidate.father = father;
                nextEdit = 0;
                CHECK(!playerface::set("test", candidate));
                face::Words sample;
                for (unsigned index = 0; index < h.n; index += 41)
                    sample.push_back(v[index]);
                CHECK(std::find(samples.begin(), samples.end(), sample) == samples.end());
                samples.push_back(std::move(sample));
            }
        }
        printf("%zu distinct combinations at 50%%\n", samples.size());
        clear("test");
        CHECK(!memcmp(v, h.orig.data(), bytes));
        face::Words mid[4], mothers[2], fathers[2];
        face::Profile p{9, 9, 50};
        p.extended = true;
        const auto begin = GetTickCount64();
        for (int i = 0; i < 4; ++i) {
            p.mother = 9 + i / 2;
            p.father = 9 + i % 2;
            for (int t = 0; t <= 100; ++t) {
                p.similarity = t;
                nextEdit = 0;
                CHECK(!playerface::set("test", p));
                face::Words result(v, v + h.n);
                CHECK(result != h.orig);
                if (t == 0) {
                    if (i % 2) {
                        CHECK(mothers[i / 2] == result);
                    } else
                        mothers[i / 2] = result;
                }
                if (t == 100) {
                    if (i >= 2) {
                        CHECK(fathers[i % 2] == result);
                    } else
                        fathers[i % 2] = result;
                }
                if (t == 50) mid[i] = result;
            }
        }
        printf("404 edits %llu ms\n", GetTickCount64() - begin);
        for (int i = 0; i < 4; ++i)
            for (int j = i + 1; j < 4; ++j) {
                auto a = h, b = h;
                a.orig = mid[i];
                b.orig = mid[j];
                face::fm_decode_all(a);
                face::fm_decode_all(b);
                double maxDistance = 0;
                unsigned changed = 0;
                for (unsigned k = 0; k < h.n; ++k) {
                    double d = 0;
                    for (unsigned axis = 0; axis < 3; ++axis) {
                        auto q = (a.P[3 * k + axis] - b.P[3 * k + axis]) * 1000;
                        d += q * q;
                    }
                    if (d > 1) ++changed;
                    maxDistance = std::max(maxDistance, std::sqrt(d));
                }
                printf("50%% %d vs %d: %u vertices >1 mm, peak %.2f mm\n", i, j, changed, maxDistance);
                CHECK(changed > 500);
            }
        p.similarity = 50;
        p.delta[face::FM_NOSE_W] = 100;
        nextEdit = 0;
        CHECK(!playerface::set("test", p) && memcmp(v, mid[3].data(), bytes));
        p.delta.fill(0);
        nextEdit = 0;
        CHECK(!playerface::set("test", p) && !memcmp(v, mid[3].data(), bytes));
        clear("test");
        CHECK(!memcmp(v, h.orig.data(), bytes));
        ped[5] = detached;
        g_remotes[7].ped = {3};
        CHECK(remoteappearance::set("test", 7, &p, 0));
        remoteappearance::tick();
        CHECK(!memcmp(v, mid[3].data(), bytes));
        p.mother = 9;
        CHECK(remoteappearance::set("test", 7, &p, 0));
        remoteappearance::tick();
        CHECK(!memcmp(v, mid[1].data(), bytes));
        remoteappearance::clear("test");
        CHECK(!memcmp(v, h.orig.data(), bytes));
        g_remotes.clear();
        ped[5] = (uintptr_t)handler;
        v[0] ^= 1;
        nextEdit = 0;
        const char* reason = playerface::set("test", p);
        CHECK(reason && !strcmp(reason, "geometry") && v[0] == (h.orig[0] ^ 1));
    }
    const auto& neutral = bank[2].target;
    face::FsLm landmarks;
    CHECK(face::measure(neutral, landmarks));
    face::Words result, initial;
    std::set<face::Words> distinct;
    for (int i = 0; i <= face::modelCount; ++i) {
        const int index = i % face::modelCount;
        const bool father = index >= face::motherCount;
        const int slot = father ? index - face::motherCount : index;
        const auto& model = father ? face::fatherModels[slot] : face::motherModels[slot];
        const int id = face::modelId(model.name, father);
        CHECK(id == slot + face::geometryFirst && !face::modelId(model.name, !father));
        face::Profile profile{father ? 9 : id, father ? id : 9, father ? 100 : 0};
        profile.named = profile.extended = true;
        face::Shape shape{};
        CHECK(face::blend(profile, shape) && face::sculptProfile(neutral, shape, result, landmarks, false));
        if (i < face::modelCount) CHECK(distinct.insert(result).second);
        if (i == 0) initial = result;
        if (i == face::modelCount) CHECK(result == initial);
    }
    printf("Verified %d named parents and cache eviction\n", face::modelCount);
    return 0;
}
int main(int argc, char** argv) {
    CHECK(testIris() == 0);
    CHECK(testSkin() == 0);
    using namespace playerface;
    base = (uintptr_t)&resolve - 0x0526E340;
    face_display::api = refresh;
    ped[5] = (uintptr_t)handler;
    handler[42] = (uintptr_t)app;
    app[5] = 1;
    app[6] = (uintptr_t)pieces;
    pieces[6] = (uintptr_t)model;
    model[22] = (uintptr_t)obj;
    obj[109] = (uintptr_t)stream;
    memset(stream, 0, 80000);
    memcpy(stream, &signature, 8);
    stream[2] = ((bytes + 128) / 2) << 8;
    face::FmHead h{};
    h.base[2] = -.12f;
    h.step[0] = h.step[1] = .00000005f;
    h.step[2] = .000004f;
    memcpy(stream + 24, h.base, 12);
    memcpy(stream + 28, h.step, 12);
    auto v = (uint64_t*)(stream + 32);
    for (int k = 0; k < 8983; ++k) {
        int i = k % 81 - 40, j = (k / 81) % 71 - 40;
        v[k] = face::fm_encode(h, i * .002, std::abs(i) * .0009 + std::abs(j) * .00045, .6 + j * .002);
    }
    face::Words original(v, v + 8983);
    face::Profile profile{1, 4, 50};
    CHECK(!playerface::set("test", profile));
    CHECK(playerbones::aligned && called == 1 && memcmp(v, original.data(), bytes));
    auto ears = profile;
    ears.extended = true;
    ears.rig[face::EarHeight - face::features] = 100;
    nextEdit = 0;
    CHECK(!playerface::set("test", ears));
    clear("other");
    CHECK(called == 1);
    clear("test");
    CHECK(!playerbones::aligned && called == 2 && !memcmp(v, original.data(), bytes));
    acceptFrame = false;
    CHECK(playerface::set("test", profile) != nullptr);
    CHECK(!memcmp(v, original.data(), bytes));
    acceptFrame = true;
    nextEdit = 0;
    g_remotes[7].ped = {2};
    CHECK(std::string(playerface::set("test", profile)) == "shared");
    CHECK(!memcmp(v, original.data(), bytes));
    CHECK(!remoteappearance::set("test", 7, &profile, 0));
    g_remotes[7].ped = {3};
    g_remotes[7].left = true;
    CHECK(!remoteappearance::set("test", 7, &profile, 0));
    g_remotes[7].left = false;
    remotePed[5] = ped[5];
    CHECK(remoteappearance::set("test", 7, &profile, 0));
    CHECK(!remoteappearance::set("other", 7, nullptr, 0));
    remoteappearance::tick();
    CHECK(playerbones::bound == 1 && !memcmp(v, original.data(), bytes));
    CHECK(remoteappearance::set("test", 7, &profile, 0));
    CHECK(remoteappearance::active == 1);
    remoteappearance::clear("test");
    CHECK(!playerbones::bound && !remoteappearance::active);
    uintptr_t localHandler[45]{}, localApp[10]{}, localRows[10]{};
    ped[5] = (uintptr_t)localHandler;
    localHandler[42] = (uintptr_t)localApp;
    localApp[5] = 1;
    localApp[6] = (uintptr_t)localRows;
    CHECK(remoteappearance::set("test", 7, &profile, 0));
    remoteappearance::tick();
    CHECK(playerbones::bound == 1 && memcmp(v, original.data(), bytes));
    const auto rendered = called;
    CHECK(remoteappearance::set("test", 7, &profile, 40));
    CHECK(remoteappearance::set("test", 7, &profile, 0));
    remoteappearance::tick();
    CHECK(called == rendered && playerbones::bound == 1 && memcmp(v, original.data(), bytes));
    g_remotes[7].spawned = false;
    remoteappearance::entries[0].due = 0;
    remoteappearance::tick();
    CHECK(!remoteappearance::active && !playerbones::bound && !memcmp(v, original.data(), bytes));
    ped[5] = (uintptr_t)handler;
    g_remotes.clear();
    nextEdit = 0;
    CHECK(!playerface::set("test", ears));
    g_remotes[7].ped = {3};
    nextCheck = 0;
    playerface::tick();
    CHECK(playerbones::aligned && !memcmp(v, original.data(), bytes));
    g_remotes.clear();
    nextCheck = 0;
    playerface::tick();
    CHECK(playerbones::aligned && memcmp(v, original.data(), bytes));
    clear("test");
    CHECK(!playerbones::aligned && !memcmp(v, original.data(), bytes));
    nextEdit = 0;
    CHECK(!playerface::set("test", profile));
    v[0] ^= 1;
    auto saved = v[0];
    clear("test");
    CHECK(v[0] == saved);
    face::Profile g{9, 10, 50};
    face::Shape shape{};
    CHECK(!face::blend(g, shape));
    g.extended = true;
    CHECK(face::blend(g, shape));
    auto other = g;
    other.father = 9;
    face::Shape second{};
    CHECK(face::blend(other, second) && second != shape);
    other.mother = 8;
    CHECK(!face::blend(other, second));
    other.mother = 29;
    CHECK(!face::blend(other, second));
    if (argc == 3 && !strcmp(argv[1], "--geometry")) {
        CHECK(testGeometry((uintptr_t)localHandler) == 0);
    } else {
        nextEdit = 0;
        const char* reason = playerface::set("test", g);
        CHECK(reason && !strcmp(reason, "geometry") && v[0] == saved);
    }
    _aligned_free(stream);
    puts("mesh fixture passed: attach, apply, ownership, restore, declined renderer, shared mesh and stale write");
}