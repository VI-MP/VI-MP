#include "faceeyes.h"
#include "face_renderer_call.h"
#include <cstdio>
#include <set>
#define CHECK(x)                                                                                                       \
    do {                                                                                                               \
        if (!(x)) {                                                                                                    \
            std::printf("failed at line %d\n", __LINE__);                                                              \
            return 1;                                                                                                  \
        }                                                                                                              \
    } while (0)
int main() {
    using namespace face;
    std::set<std::string_view> names;
    std::set<std::pair<uint32_t, uint32_t>> streams;
    for (bool father : {false, true}) {
        const auto* list = father ? fatherModels : motherModels;
        const int count = father ? fatherCount : motherCount;
        for (int i = 0; i < count; ++i) {
            const auto& model = list[i];
            CHECK(modelId(model.name, father) == i + geometryFirst);
            CHECK(names.insert(model.name).second);
            CHECK(streams.emplace(model.chunk.size, model.chunk.crc).second);
        }
    }
    uint8_t checks[] = {0xc5, 0xf9, 0x7f, 0x34, 0x24, 0x48, 0x85, 0xd2, 0x0f, 0x84, 10,   0,   0,
                        0,    0x4d, 0x85, 0xc0, 0x0f, 0x84, 1,    0,    0,    0,    0x90, 0xc3};
    CHECK(renderer_call::Walk::filled(checks, sizeof checks, true));
    CHECK(!renderer_call::Walk::filled(checks, 4, true));
    checks[3] = 0x32;
    CHECK(!renderer_call::Walk::filled(checks, sizeof checks, true));
    Shape s{};
    Profile p;
    CHECK(!blend(p, s));
    for (int i = geometryFirst; i < geometryFirst + geometryCount; ++i) {
        Profile g{i, i, 50};
        g.extended = true;
        Shape base{};
        CHECK(blend(g,base));
        for (int endpoint : {-100,100}) {
            g.delta.fill(endpoint);
            CHECK(blend(g,s));
            for (int k = 0; k < features; ++k)
                CHECK(std::abs(s[k] - endpoint / 100.f) < 1e-6f);
        }
        g.delta.fill(0);
        CHECK(blend(g,s) && s == base);
        for (int t : {0, 100}) {
            g.similarity = t;
            CHECK(blend(g,s));
            auto other = g;
            (t == 0 ? other.father : other.mother) = i == geometryFirst ? i+1 : i-1;
            Shape alt{};
            CHECK(blend(other,alt) && std::equal(s.begin(),s.end(),alt.begin()));
        }
    }
    for (int a = 1; a <= 8; ++a)
        for (int b = 1; b <= 8; ++b) {
            p = {a, b, 0};
            CHECK(blend(p, s));
            for (int i = 0; i < features; ++i)
                CHECK(s[i] == mothers[a - 1][i] / 100.f);
            p.similarity = 100;
            CHECK(blend(p, s));
            for (int i = 0; i < features; ++i)
                CHECK(s[i] == fathers[b - 1][i] / 100.f);
            for (int mix = 1; mix <= 100; ++mix) {
                Shape prev{}, current{};
                CHECK(blend({a, b, mix - 1}, prev) && blend({a, b, mix}, current));
                for (int i = 0; i < features; ++i) {
                    CHECK(std::abs(current[i]) < .77f);
                    CHECK(std::abs(current[i] - prev[i]) < .035f);
                }
            }
            p = {a, b, 50};
            CHECK(blend(p, s));
            p.delta.fill(10);
            Shape edited{};
            CHECK(blend(p, edited));
            for (int i = 0; i < features; ++i)
                CHECK(std::abs(edited[i] - s[i] - .10f) < 1e-6f);
            p.legacy = true;
            p.delta.fill(0);
            CHECK(blend(p, s));
            for (int i = 0; i < features; ++i) {
                const float mean = (mothers[a - 1][i] + fathers[b - 1][i]) / 200.f;
                CHECK(s[i] == (i < legacyFeatures ? mean : 0.f));
            }
        }
    p.legacy = false;
    p.delta[0] = 101;
    CHECK(!blend(p, s));
    p = {1, 1, 100};
    p.delta[0] = 100;
    CHECK(blend(p, s) && s[0] == 1);
    FmHead h{};
    CHECK(!sculpt(h, s, h.orig));
    h.base[2] = -.12f;
    h.step[0] = h.step[1] = .00000005f;
    h.step[2] = .000004f;
    for (int i = -40; i <= 40; ++i)
        for (int j = -40; j <= 78; ++j)
            h.orig.push_back(fm_encode(h, i * .002, std::abs(i) * .0009 + std::abs(j) * .00045, .6 + j * .002));
    h.n = static_cast<uint32_t>(h.orig.size());
    fm_decode_all(h);
    Words out, again;
    CHECK(sculpt(h, Shape{}, out) && out == h.orig);
    for (int i = 0; i < features; ++i) {
        s = {};
        s[i] = i == FM_NOSE_L ? -1.f : 1.f;
        CHECK(sculpt(h, s, out) && out != h.orig);
        CHECK(sculpt(h, s, again) && out == again);
    }
    CHECK(sculpt(h, Shape{}, out) && out == h.orig);
    FsLm lm{};
    CHECK(measure(h, lm));
    lm.jawRadius = .062f;
    lm.cheekRadius = .068f;
    auto distance = [&](const Words& first, const Words& second) {
        double sum = 0;
        for (size_t j = 0; j < first.size(); ++j) {
            uint32_t z1, y1, x1, z2, y2, x2;
            fm_dec(first[j], z1, y1, x1);
            fm_dec(second[j], z2, y2, x2);
            const double dx = (double(x1) - x2) * h.step[2], dy = (double(y1) - y2) * h.step[1],
                         dz = (double(z1) - z2) * h.step[0];
            sum += dx * dx + dy * dy + dz * dz;
        }
        return std::sqrt(sum / first.size());
    };
    for (bool changeFather : {false, true}) {
        double before = 0, after = 0;
        for (int fixed = 1; fixed <= 8; ++fixed) {
            std::array<Words, 8> linear, mixed;
            for (int j = 0; j < 8; ++j) {
                p = {changeFather ? fixed : j + 1, changeFather ? j + 1 : fixed, 50};
                for (int i = 0; i < features; ++i)
                    s[i] = (mothers[p.mother - 1][i] + fathers[p.father - 1][i]) / 200.f;
                CHECK(sculpt(h, s, linear[j], &lm, true));
                CHECK(blend(p, s) && sculpt(h, s, mixed[j], &lm, true));
                for (int k = 0; k < j; ++k) {
                    before += distance(linear[k], linear[j]);
                    after += distance(mixed[k], mixed[j]);
                }
            }
        }
        CHECK(after > 1.25 * before);
    }
    auto sample = [](float radius) {
        FmHead src{};
        src.P = {0, 0, .60, 0, .02, .52};
        for (int mm = -80; mm <= 24; ++mm) {
            for (int j = 0; j < 12; ++j) {
                const double r = (mm < -26 ? radius : .068f) - j * .001;
                for (int sign : {-1, 1})
                    src.P.insert(src.P.end(), {sign * r, .070, .60 + .001 * mm});
            }
        }
        src.P.insert(src.P.end(), {.082, .07, .55});
        src.n = uint32_t(src.P.size() / 3);
        return src;
    };
    FsLm broad{}, narrow{};
    CHECK(measure(sample(.065f), broad) && measure(sample(.056f), narrow));
    CHECK(std::abs(broad.jawRadius - .065f) < 1e-6f && std::abs(narrow.jawRadius - .056f) < 1e-6f);
    CHECK(std::abs(broad.cheekRadius - .068f) < 1e-6f);
    auto fitted = [](const Shape& shape, const FsLm& lm) {
        float pt[] = {lm.jawRadius, lm.tipY + .070f, lm.mZ + .37f * (lm.tipZ - lm.mZ)}, move[3]{};
        lower(shape, jawTravel(shape, lm, true), pt, lm, move);
        return pt[0] + move[0];
    };
    for (int id : {3, 6}) {
        CHECK(blend({1, id, 100}, s));
        CHECK(fitted(s, broad) < broad.jawRadius && fitted(s, narrow) > narrow.jawRadius);
        CHECK(std::abs(fitted(s, broad) - fitted(s, narrow)) < .0035f);
        CHECK(jawTravel(s, broad, false) == jawTravel(s, narrow, false));
    }
    for (int i = 0; i < 64; ++i)
        for (int mix : {0, 25, 50, 75, 100}) {
            p = {1 + i / 8, 1 + i % 8, mix};
            if (i < 2 && mix == 50) p.delta.fill(i ? 100 : -100);
            CHECK(blend(p, s));
            for (auto lm : {narrow, broad}) {
                float width = jawTravel(s, lm, true);
                for (float x : {.022f, .040f, .055f, .065f}) {
                    float last[3]{};
                    for (int mm = -80; mm <= 25; ++mm) {
                        float point[] = {x, lm.tipY + .020f + 14 * x * x, lm.tipZ + .001f * mm}, r[3]{}, l[3]{};
                        lower(s, width, point, lm, r);
                        point[0] = -x;
                        lower(s, width, point, lm, l);
                        CHECK(r[0] == -l[0] && r[1] == l[1] && r[2] == l[2]);
                        CHECK(std::abs(r[0]) < .009f);
                        if (mm > -80) {
                            CHECK(std::abs(r[0] - last[0]) < .00050f);
                            CHECK(std::abs(r[2] - last[2]) < .00055f);
                        }
                        std::copy_n(r, 3, last);
                    }
                }
            }
        }
    for (int parent = 1; parent <= 8; ++parent) {
        p = {parent, 1, 0};
        p.delta[FM_NOSE_W] = -3;
        p.delta[FM_NOSE_L] = 100;
        p.delta[FM_NOSE_U] = -40;
        p.delta[FM_NOSE_B] = -100;
        CHECK(blend(p, s) && sculpt(h, s, out));
        auto depth = [&](int side, int height) {
            uint32_t a, b, c;
            fm_dec(out[(side + 40) * 119 + height + 40], a, b, c);
            return b;
        };
        CHECK(depth(0, 0) == 0);
        for (int i = 1; i <= 5; ++i) {
            CHECK(depth(i, 0) > depth(i - 1, 0));
            CHECK(depth(i, 0) == depth(-i, 0));
            CHECK(depth(0, i) > depth(0, i - 1));
        }
    }
    h.base[1] = -.012f;
    for (auto& word : h.orig) {
        uint32_t a, b, c;
        fm_dec(word, a, b, c);
        word = fm_enc(a, b + 240000, c);
    }
    fm_decode_all(h);
    s = {};
    s[FM_NOSE_L] = 1;
    CHECK(sculpt(h, s, out));
    uint32_t a, b, c;
    fm_dec(out[40 * 119 + 40], a, b, c);
    CHECK(b > 130000 && b < 150000);
    bonepreview::Scan rig{};
    rig.count = rig.slots = 6;
    rig.tagCount = 4;
    for (int i = 0; i < 4; ++i) {
        rig.indices[i] = i + 1;
        rig.bones[i + 1].slot = i + 1;
        rig.bones[i + 1].parent = 3;
        rig.bones[i + 1].rotation[3] = 1;
    }
    rig.bones[1].position[0] = rig.bones[2].position[0] = .07f;
    rig.bones[1].position[1] = .032f;
    rig.bones[2].position[1] = -.032f;
    rig.bones[4].position[2] = -.08f;
    bonepreview::Batch edits{};
    EyeOffset shift = {.002f, .003f, .001f, .06f};
    CHECK(eyeBatch(rig, shift, edits) && edits.count == 2);
    CHECK(edits.rows[0].delta[1] == .002f && edits.rows[1].delta[1] == -.002f);
    CHECK(edits.rows[0].delta[0] == .001f && edits.rows[0].delta[2] == .003f);
    CHECK(edits.rows[1].scale[2] == 1.f + shift.scale);
    rig.bones[3].rotation[2] = rig.bones[3].rotation[3] = std::sqrt(.5f);
    CHECK(eyeBatch(rig, shift, edits) && std::abs(edits.rows[0].delta[0] - .002f) < 1e-6f);
    rig.tagCount = rigTagsCount;
    rig.count = rig.slots = rigTagsCount + 1;
    for (int i = 4; i < rigTagsCount; ++i) {
        rig.indices[i] = i + 1;
        auto& b = rig.bones[i + 1];
        b.parent = 3;
        b.slot = i + 1;
        b.rotation[3] = 1;
    }
    rig.bones[3].rotation[2] = 0;
    rig.bones[3].rotation[3] = 1;
    p = {1, 2, 50};
    p.extended = true;
    p.rig.fill(100);
    CHECK(blend(p, s) && eyeBatch(rig, shift, edits, &s));
    CHECK(edits.count == 18 && edits.rows[2].delta[1] > 0);
    CHECK(edits.rows[2].delta[1] == -edits.rows[9].delta[1]);
    CHECK(edits.rows[2].delta[2] > 0 && edits.rows[2].delta[0] > 0 && edits.rows[2].scale[0] > 1);
    rig.indices[4] = -1;
    CHECK(eyeBatch(rig, shift, edits, &s) && edits.count == 17);
    p.rig[0] = 101;
    CHECK(!blend(p, s));
    rig.indices[0] = -1;
    CHECK(!eyeBatch(rig, shift, edits));
    puts("64 pairs, midpoint contrast, jaw fit and contours, legacy, 36 mesh and 15 rig controls, nose limits, eye "
         "alignment and "
         "reset passed");
}
