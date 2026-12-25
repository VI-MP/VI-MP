// gear_test: what a player carries and does with their hands, between games (gear.h: the loadout, gadget use and
// pointing), no game. See gear.h for where the steps come from.
#include <cstdio>

#include "gear.h"
#include "pointpose.h"

namespace {

int fails = 0;
void check(bool ok, const char* what) {
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok) ++fails;
}

float f32At(const uint8_t* b, size_t off) {
    float v;
    std::memcpy(&v, b + off, 4);
    return v;
}
uint32_t u32At(const uint8_t* b, size_t off) {
    uint32_t v;
    std::memcpy(&v, b + off, 4);
    return v;
}

}  // namespace

int main() {
    using namespace gear;

    // ---- loadout ----
    check(canonical({30, 10, 20, 10, 0}) == std::vector<uint32_t>({10, 20, 30}), "a loadout is sorted, without repeats or zero");
    {
        std::vector<uint32_t> many;
        for (uint32_t i = 1; i <= 60; ++i) many.push_back(i);
        check(canonical(many).size() == kMaxLoadout, "capped at 48 (one node)");
        std::vector<uint8_t> d = writeLoadout(many);
        check(d.size() == 4 + 48 * 4 && d.size() <= 200, "fits a node (200 bytes)");
        std::vector<uint32_t> back;
        check(readLoadout(d, back) && back == canonical(many), "read back as sent");
        std::vector<uint8_t> empty = writeLoadout({});
        check(readLoadout(empty, back) && back.empty(), "carrying nothing is a loadout");
        check(!readLoadout({2, 0, 0, 0}, back) && !readLoadout({1, 3, 0, 0, 1, 2, 3}, back), "another format or a short node is refused");
    }
    {
        Sender s;
        std::vector<uint32_t> a = {20, 10};
        check(s.due(0) && s.read(0, &a), "the first read is sent");
        check(!s.due(1000) && s.due(2000), "read every 2 s");
        std::vector<uint32_t> b = {10, 20};
        check(!s.read(2000, &b), "the same set in another order is not sent again");
        std::vector<uint32_t> c = {10};
        check(s.read(4000, &c) && s.last == c, "one put down: sent");
        check(!s.read(6000, nullptr), "unreadable: nothing sent");
        s.reset();
        check(s.read(6000, &c), "sent again in a new session");
    }
    {
        Stow st;
        std::vector<bool> have(3, false);
        auto has = [&](size_t i) { return static_cast<bool>(have[i]); };
        size_t which = 99;
        check(st.step(0, has, &which) == Stow::NONE, "nothing known yet: nothing to do");
        check(st.set({7, 8, 9}), "a loadout came");
        st.copyIs(1);
        check(st.step(0, has, &which) == Stow::GIVE && which == 0, "the first weapon the copy lacks is given");
        check(st.step(100, has, &which) == Stow::NONE, "one give every 200 ms");
        have[0] = true;
        check(st.step(200, has, &which) == Stow::GIVE && which == 1, "then the next");
        have[1] = true;
        check(st.step(400, has, &which) == Stow::GIVE && which == 2, "and the next");
        // The third never shows up: given 3 times in all, then given up on.
        check(st.step(600, has, &which) == Stow::GIVE && which == 2, "a weapon that did not show up is given again");
        check(st.step(800, has, &which) == Stow::GIVE && which == 2, "up to 3 times");
        check(st.step(1000, has, &which) == Stow::NONE, "then the body waits for the last give to settle");
        check(st.step(2600, has, &which) == Stow::BODY, "the body points are shown 1.5 s after the last give");
        check(st.step(2900, has, &which) == Stow::DONE && st.failed() == 1, "done, one weapon given up on");
        check(st.step(3200, has, &which) == Stow::NONE, "nothing more for this loadout and copy");
        check(!st.set({9, 8, 7}), "the same loadout again changes nothing");
        st.copyIs(2);
        have.assign(3, true);
        check(st.step(3400, has, &which) == Stow::BODY, "a copy made again that has them all: the body only");
        check(st.step(3600, has, &which) == Stow::DONE, "and done");
        have.assign(4, false);
        check(st.set({7, 8, 9, 10}), "a new loadout");
        have[0] = have[1] = have[2] = true;
        check(st.step(3800, has, &which) == Stow::GIVE && which == 3, "only what the copy lacks is given");
    }

    // ---- gadgets ----
    check(isGadget(kRod) && isGadget(kBinoculars) && isGadget(kFlashlight) && !isGadget(0x362C337Eu), "the three gadgets");
    check(joaat("weaponspec_sports_fishingrod_default") == kRod && joaat("weaponspec_tool_binoculars_hightech") == kBinoculars &&
              joaat("weaponspec_tool_flashlight_default") == kFlashlight,
          "their item hashes are joaat of their WEAPONSPEC names, as the WEAPON node has them");
    {
        Use u{kFlashlight, true, 0x45F9C754u};
        Use back;
        check(readGadget(writeGadget(u), back) && back == u, "the GADGET node read back as sent");
        check(sendable(Use{0x362C337Eu, true, 5}) == Use{}, "a gun in hand sends an empty one");
        check(!sendable(Use{kRod, true, 5}).light && sendable(Use{kRod, true, 5}).itemState == 5, "only the flashlight has a light");
    }
    {
        Copy c;
        c.set(Use{kFlashlight, true, 0}, 0);
        check(c.lightToSet(0) == -1, "no weapon object yet (still drawing)");
        check(c.lightToSet(5) == 1, "lit on the object in hand");
        c.lightSet(5, true);
        check(c.lightToSet(5) == -1, "set already");
        check(c.lightToSet(6) == 1, "a new object after a draw: set again");
        c.lightSet(6, true);
        c.set(Use{kFlashlight, false, 0}, 0);
        check(c.lightToSet(6) == 0, "turned off once");
        c.lightSet(6, false);
        check(c.lightToSet(6) == -1, "and left");
        Copy dark;
        dark.set(Use{kFlashlight, false, 0}, 0);
        check(dark.lightToSet(7) == -1, "never lit: nothing to turn off");
        c.set(Use{kFlashlight, true, 0}, 0);
        c.lightSet(6, true);
        check(c.drifted(6, 0), "turned back by the game: set again");
        check(!c.drifted(6, 1) && !c.drifted(6, -1), "as wished, or unread");
        check(!c.drifted(8, 0), "another object: a first set, not a drift");
        Copy bin;
        bin.set(Use{kBinoculars, true, 0}, 0);
        check(bin.lightToSet(7) == -1, "only the flashlight has a light");
    }
    {
        Copy c;
        c.set(Use{kRod, false, 0}, 0);
        check(!c.itemPending(0), "no state wanted");
        c.set(Use{kRod, false, 0x4C217567u}, 0);
        check(c.itemPending(1000), "a state to set");
        check(!c.itemPending(kItemTryMs), "given up until it changes");
        c.set(Use{kRod, false, 0x45F9C754u}, kItemTryMs);
        check(c.itemPending(kItemTryMs), "a new one is tried");
        c.itemApplied = 0x45F9C754u;
        check(!c.itemPending(kItemTryMs), "applied");
    }

    // ---- pointing ----
    {
        static bonepreview::Scan rig{};
        rig.count = rig.slots = 12;
        rig.tagCount = pointpose::capacity;
        pointpose::Chain chain;
        check(!chain.bind(rig), "missing spine leaves the player's pose alone");
        for (int i = 0; i < 3; ++i) {
            rig.indices[i] = 3 + i;
            auto& b = rig.bones[3 + i];
            b.slot = 3 + i;
            b.parent = 2 + i;
            b.rotation[3] = 1;
        }
        rig.bones[2].slot = 2;
        auto* q = rig.bones[4].rotation;
        q[0] = q[3] = std::sqrt(0.5f);
        check(chain.bind(rig) && chain.count == 3, "use the available spine joints on this model");
        bonepreview::Batch edits{};
        chain.pose(0.6f, edits);
        check(bonepreview::valid(rig, edits) && edits.count == 3, "spine edits pass normal preview validation");
        check(std::fabs(edits.rows[0].rotation[2] - std::sin(0.1f)) < .0001f &&
              std::fabs(edits.rows[1].rotation[1] - std::sin(0.1f)) < .0001f, "share yaw in each bone's local frame");
        chain.pose(-0.6f, edits);
        check(edits.rows[1].rotation[1] < 0 && edits.rows[0].delta[0] == 0 && edits.rows[2].scale[1] == 1,
              "turn either way without translating or scaling the spine");
        chain.pose(NAN, edits);
        check(edits.count == 0, "invalid rotation sends no edits");
        rig.bones[4].slot = rig.bones[3].slot;
        check(!chain.bind(rig), "never transform a shared slot twice");
        rig.bones[4].slot = 4;
        rig.bones[5].parent = 1;
        check(!chain.bind(rig), "unrelated joints cannot become a pointing chain");
        chain.pose(.6f, edits);
        check(!edits.count, "discard the previous chain on a failed model change");
    }
    {
        // The wrist is straight ahead (+Y) and the elbow hangs below that axis.
        pointpose::Arm arm{3, 4, 5, 6, 1.f};
        static bonepreview::Scan rig{};
        rig.count = rig.slots = 12;
        for (int i = 3; i <= 6; ++i) {
            rig.bones[i].slot = i;
            rig.bones[i].parent = i == 6 ? 2 : i-1;
        }
        check(arm.bound(rig), "bind an upper arm, elbow and wrist on the same chain");
        rig.bones[2].slot = 2;
        rig.bones[2].parent = 1;
        rig.bones[2].rotation[3] = 1;
        rig.bones[6].parent = 1;
        for (int i = 7; i <= 9; ++i) {
            rig.bones[i].slot = i;
            rig.bones[i].parent = i == 7 ? 5 : i - 1;
        }
        rig.bones[10].slot = 10;
        rig.bones[10].parent = 5;
        rig.bones[10].position[1] = .08f;
        arm.bindExtras(rig, 2, 7, 8, 9, 10);
        check(arm.clavicle == 2 && arm.base == 7 && arm.tip == 9 && arm.knuckle == 10,
              "bind the right collar, index finger and middle knuckle");
        rig.bones[10].position[1] = .018f;
        rig.bones[11].parent = 10;
        rig.bones[11].slot = 11;
        rig.bones[11].position[1] = .092f;
        arm.bindExtras(rig, 2, 7, 8, 9, 10, 11);
        check(arm.knuckle == 11 && arm.indexJoint == 8, "skip the short finger root and measure at the knuckle");
        rig.bones[10].parent = 6;
        arm.bindExtras(rig, 2, 7, 8, 9, 10);
        check(!arm.knuckle && arm.base == 7, "ignore a knuckle attached to the opposite arm");
        rig.bones[6].parent = 2;
        arm.bindExtras(rig, 2, 7, 9, 8);
        check(!arm.clavicle && !arm.base && !arm.tip, "skip shared shoulders and unrelated finger bones");
        rig.bones[5].parent = 6;
        check(!arm.bound(rig), "reject a wrist on the other arm");
        rig.bones[5].parent = -1;
        check(!arm.bound(rig), "reject a missing wrist parent");
        const float shoulder[] = {0, 0, 0, 1, .18f, 0, .4f}, other[] = {0, 0, 0, 1, -.18f, 0, .4f};
        const float wrist[] = {0, 0, 0, 1, .18f, .42f, .4f};
        float elbow[] = {0, 0, 0, 1, .18f, .21f, .23f};
        bonepreview::Edit rotations[3]{};
        const bool ok = arm.solve(shoulder, elbow, wrist, other, rotations);
        const auto* q = rotations[0].rotation;
        const auto* undo = rotations[1].rotation;
        check(ok && rotations[0].bone == 3 && rotations[1].bone == 5 && q[1] * q[3] < 0,
              "swing the bent elbow out to the right");
        check(bonepreview::unit(q) && bonepreview::unit(undo) && std::fabs(q[0]) + std::fabs(q[2]) < .0001f &&
              std::fabs(q[1] + undo[1]) + std::fabs(q[3] - undo[3]) + std::fabs(undo[0]) + std::fabs(undo[2]) < .0001f,
              "rotate about the wrist axis and cancel the rotation at the hand");
        bool rigid = true;
        for (const auto& edit : rotations) if (edit.bone)
            for (int i = 0; i < 3; ++i) rigid = rigid && edit.delta[i] == 0 && edit.scale[i] == 1;
        check(rigid, "elbow swivel preserves limb lengths");
        const float k = std::sqrt(.5f);
        const float turnedShoulder[] = {0, 0, k, k, .18f, 0, .4f};
        const float turnedWrist[] = {0, 0, -k, k, .18f, .42f, .4f};
        check(arm.solve(turnedShoulder, elbow, turnedWrist, other, rotations) &&
              q[0] < 0 && std::fabs(q[1]) < .0001f && std::fabs(q[0] - undo[0]) < .0001f &&
              std::fabs(q[3] - undo[3]) < .0001f, "express the inverse hand correction in the wrist's own axes");
        arm.strength = 0;
        check(!arm.solve(shoulder, elbow, wrist, other, rotations), "no swivel outside the cross-body reach");
        arm.strength = 1;
        elbow[6] = .4f;
        check(!arm.solve(shoulder, elbow, wrist, other, rotations), "leave a straight arm alone");
        elbow[6] = NAN;
        check(!arm.solve(shoulder, elbow, wrist, other, rotations), "reject an invalid elbow position");
    }
    {
        pointpose::Arm arm{3, 4, 5, 6};
        arm.target = {0, 1, 0};
        const float shoulder[] = {0, 0, 0, 1, .18f, 0, .4f}, other[] = {0, 0, 0, 1, -.18f, 0, .4f};
        const float elbow[] = {0, 0, 0, 1, .18f, .21f, .23f}, wrist[] = {0, 0, 0, 1, .18f, .42f, .4f};
        const float base[] = {0, 0, 0, 1, .18f, .50f, .4f}, tip[] = {0, 0, 0, 1, .18f, .54f, .43f};
        const float vertical[] = {0, 0, 0, 1, .18f, .50f, .45f};
        bonepreview::Edit edits[3]{};
        auto rotate = [](pointpose::Vec p, const float* q) {
            const pointpose::Vec v{q[0], q[1], q[2]};
            const auto t = v.cross(p) * 2.f;
            return p + t * q[3] + v.cross(t);
        };
        auto pointsAt = [&](pointpose::Vec start, pointpose::Vec expected) {
            const auto hand = rotate(start, edits[1].rotation);
            const auto error = rotate(hand, edits[0].rotation) - expected;
            return edits[0].bone == arm.shoulder && edits[1].bone == arm.wrist && error.dot(error) < 1e-8f;
        };
        check(arm.solve(shoulder, elbow, wrist, other, edits, base, tip) &&
              pointsAt({0, .8f, .6f}, arm.target), "lower a raised index finger without elbow swivel");
        check(arm.solve(shoulder, elbow, wrist, other, edits, base, vertical) &&
              pointsAt({0, 0, 1}, {0, std::sin(1.f), std::cos(1.f)}), "limit wrist correction to one radian");
        check(!arm.solve(shoulder, elbow, wrist, other, edits, base, base) &&
              !arm.solve(shoulder, elbow, wrist, other, edits, nullptr, nullptr),
              "ignore coincident or missing finger joints");
        arm.strength = .25f;
        check(arm.solve(shoulder, elbow, wrist, other, edits, base, tip) &&
              std::abs(edits[0].rotation[1]) > .1f && pointsAt({0, .8f, .6f}, arm.target),
              "keep the finger on target through an elbow swivel");
    }
    {
        pointpose::Arm arm{3, 4, 5, 6};
        arm.target = {0, .7071068f, -.7071068f};
        const float shoulder[] = {0, 0, 0, 1, .18f, 0, .4f}, other[] = {0, 0, 0, 1, -.18f, 0, .4f};
        const float elbow[] = {0, 0, 0, 1, .18f, .21f, .4f}, wrist[] = {0, 0, 0, 1, .18f, .42f, .4f};
        const float base[] = {0, 0, 0, 1, .18f, .50f, .4f}, tip[] = {0, 0, 0, 1, .18f, .54f, .4f};
        const float knuckle[] = {0, 0, 0, 1, .18f, .50f, .4f};
        bonepreview::Edit edits[3]{};
        const bool ok = arm.solve(shoulder, elbow, wrist, other, edits, base, tip, knuckle);
        auto rotate = [&](int i, pointpose::Vec p) {
            const auto* q = edits[i].rotation;
            const pointpose::Vec v{q[0], q[1], q[2]};
            const auto t = v.cross(p) * 2.f;
            return p + t * q[3] + v.cross(t);
        };
        auto pitch = [](pointpose::Vec p) { return std::atan2(p.z, std::hypot(p.x, p.y)); };
        const pointpose::Vec forward{0, 1, 0};
        const auto follow = rotate(2, forward);
        const auto forearm = rotate(0, follow);
        const auto wristOnly = rotate(0, rotate(1, forward));
        const auto finger = rotate(0, rotate(2, rotate(1, forward)));
        check(ok && edits[0].bone == arm.shoulder && edits[1].bone == arm.wrist &&
              std::abs(pitch(finger) - pitch(forearm)) <= .2101f, "limit wrist bend relative to the forearm");
        check(ok && edits[2].bone == arm.elbow && pitch(follow) < -.01f && pitch(follow) >= -.3801f &&
              finger.dot(arm.target) > wristOnly.dot(arm.target), "let the elbow follow a low target and improve aim");
        bool sweep = true;
        for (int degrees = -73; degrees <= 50; ++degrees) {
            const float tilt = degrees * Reach::rad;
            arm.target = {0, std::cos(tilt), std::sin(tilt)};
            if (!arm.solve(shoulder, elbow, wrist, other, edits, base, tip, knuckle)) {
                sweep = sweep && degrees == 0;
                continue;
            }
            const float handAngle = pitch(rotate(1, forward));
            const float elbowAngle = edits[2].bone ? pitch(rotate(2, forward)) : 0.f;
            sweep = sweep && std::abs(handAngle) <= arm.bendLimit + .0001f &&
                    std::abs(elbowAngle) <= arm.followLimit + .0001f &&
                    std::abs(std::clamp(tilt, -.59f, .59f) - handAngle - elbowAngle) < .001f;
        }
        check(sweep, "the wrist and elbow share the pitch continuously in both directions");
        gear::Reach reach;
        reach.pitch = -1.27f;
        bonepreview::Batch batch{};
        arm.pose(reach, batch);
        check(arm.align == 0 && arm.solve(shoulder, elbow, wrist, other, edits, base, tip, knuckle, base) &&
              !edits[2].bone && std::abs(pitch(rotate(1, forward)) + 1.f) < .0001f,
              "retain the original ground gesture at maximum downward pitch");
    }
    {
        pointpose::Arm arm{3, 4, 5, 6, 0.f, .2f, .18f};
        const float shoulder[] = {0, 0, 0, 1, .18f, 0, .4f}, other[] = {0, 0, 0, 1, -.18f, 0, .4f};
        float elbow[] = {0, 0, 0, 1, .18f, .08f, .16f}, wrist[] = {0, 0, 0, 1, .18f, .16f, -.08f};
        bonepreview::Edit rotations[3]{};
        const bool ok = arm.solve(shoulder, elbow, wrist, other, rotations);
        const auto* q = rotations[0].rotation;
        const auto* undo = rotations[1].rotation;
        // Both joints lie in the shoulder's YZ plane. Check their actual rotated distances.
        auto forward = [&](const float* joint) {
            return (1.f - 2.f * (q[0]*q[0] + q[2]*q[2])) * (joint[5] - shoulder[5]) +
                   2.f * (q[1]*q[2] - q[0]*q[3]) * (joint[6] - shoulder[6]);
        };
        check(ok && forward(elbow) >= .179f && forward(wrist) > forward(elbow),
              "keep a straight downward arm in front of the torso even without swivel");
        check(bonepreview::unit(q) && bonepreview::unit(undo) && std::fabs(q[0] + undo[0]) +
              std::fabs(q[1] + undo[1]) + std::fabs(q[2] + undo[2]) + std::fabs(q[3] - undo[3]) < .0001f,
              "preserve hand orientation when correcting downward reach");
        elbow[5] = .24f; elbow[6] = .32f;
        wrist[5] = .48f; wrist[6] = .24f;
        check(!arm.solve(shoulder, elbow, wrist, other, rotations), "leave an already clear low arm alone");
        // A turned torso faces -X. The elbow is already clear but the hand
        // folds back towards the stomach. Correct the wrist as well.
        const float turned[] = {0, 0, 0, 1, 0, .18f, .4f}, left[] = {0, 0, 0, 1, 0, -.18f, .4f};
        const float folded[] = {0, 0, 0, 1, -.21f, .18f, .25f}, close[] = {0, 0, 0, 1, -.13f, .18f, 0};
        check(arm.solve(turned, folded, close, left, rotations) && q[1] > 0 &&
              .13f * (1.f - 2.f * q[1]*q[1]) + .8f * q[1]*q[3] >= .251f,
              "measure the wrist against the current shoulder line after a turn");
        arm.strength = .55f;
        const float bent[] = {0, 0, 0, 1, .14f, .07f, .15f}, low[] = {0, 0, 0, 1, .13f, .21f, -.06f};
        auto ahead = [&](const float* p) {
            return forward(p) + 2.f * (q[0]*q[1] + q[2]*q[3]) * (p[4] - shoulder[4]);
        };
        check(arm.solve(shoulder, bent, low, other, rotations) && ahead(bent) >= .179f && ahead(low) >= .251f &&
              bonepreview::unit(q) && bonepreview::unit(undo), "combine the swivel and the forward correction");
        elbow[6] = NAN;
        check(!arm.solve(shoulder, elbow, wrist, other, rotations), "a low target still rejects invalid arm coordinates");
    }
    {
        constexpr float pi = 3.14159265f;
        Reach standing;
        standing.face(0, 1, .6f, 0, true);
        check(standing.turn(true) == 0, "minor corrections leave the feet alone");
        standing.face(-1, 0, 0, 0, false);
        check(std::fabs(standing.turn(false) - pi / 3) < 0.001f, "a missing rig uses the shorter arm-only sweep");
        standing.face(1, 0, 2 * pi, 0, true);
        check(standing.turn(true) == 0, "a right angle on the open side does not move the feet");
        standing.face(1, -1, 2 * pi, 0, true);
        check(standing.turn(true) == 0, "a fresh gesture never turns the feet before the shoulder");
        float side[] = {-53.f, 28.f, .43f};
        for (int i = 0; i <= 50; ++i) {
            standing.face(side[0], side[1], 0, i * 16, true);
            standing.aim(side, 0, 0, 0, 0, i * 16, true);
        }
        check(standing.twist > 29.f * Reach::rad && standing.twist < 31.f * Reach::rad &&
              standing.collar > 11.9f * Reach::rad && standing.turn(true) == 0,
              "only the angle beyond shoulder travel passes to the waist");
        check(std::fabs(standing.twist + standing.yaw - standing.facing) < .02f,
              "the hand does not double the spine rotation");
        standing.face(30, -52, 0, 816, true);
        check(standing.turn(true) == 0, "a fast sweep waits for the torso to catch up");
        standing.face(0, 1, 0, 832, true);
        standing.face(-1, -60, 0, 848, true);
        standing.face(1, -60, 0, 864, true);
        check(standing.facing > 0 && standing.turn(true) == 0,
              "keep the chosen side across the rear without skipping ahead to a step");
        standing.face(1, 1, 0, 880, false);
        check(standing.twist == 0, "losing the skeleton clears the compensation immediately");
        float front[] = {0.18f, 60.f, 0.43f}, behind[] = {0.18f, -60.f, 0.43f};
        float left[] = {-60.f, 0, 0.43f}, right[] = {60.f, 0, 0.43f};
        Reach r;
        auto h = r.aim(front, 0, 0, 0, 0, 0);
        check(std::fabs(h.x - 0.18f) < 0.001f && std::fabs(h.y - 0.48f) < 0.001f, "a distant spot leaves room for the elbow");
        r.aim(right, 0, 0, 0, 0, 20);
        check(r.yaw < 0 && r.yaw > -1.f, "the wrist eases into a change of side");
        Reach twice;
        twice.aim(front, 0, 0, 0, 0, 0);
        twice.aim(right, 0, 0, 0, 0, 10);
        twice.aim(right, 0, 0, 0, 0, 20);
        check(std::fabs(twice.yaw - r.yaw) < 0.0001f, "the same turn at two frame rates");
        float justBehind[] = {1.f, -60.f, .43f};
        r.aim(justBehind, 0, 0, 0, 0, 30);
        h = r.aim(behind, 0, 0, 0, 0, 40);
        check(h.y > 0 && r.yaw < 0, "looking behind does not flip the arm across the chest");
        h = r.aim(left, 0, 0, 0, 0, 800);
        check(h.y >= 0.46f && h.x >= -.13f && r.yaw > .7f, "a copy reaches across with room in front of the chest");
        h = r.aim(left, 0, 0, 0, pi / 2, 1300);
        check(std::fabs(h.x + 0.48f) < 0.001f && h.y > 0.15f, "the right shoulder follows a ped facing west");
        bool clear = true;
        for (int angle = -180; angle <= 180; ++angle) {
            float a = angle * pi / 180.f;
            float target[3] = {60.f * std::cos(a), 60.f * std::sin(a), 45.f * std::sin(2 * a)};
            h = r.aim(target, 0, 0, 0, 0, 2000 + (angle + 180) * 16);
            clear = clear && h.y > 0 && h.z > -.27f && h.z < 0.9f;
        }
        check(clear, "wrist stays in front throughout a sweep");
        float up[] = {0.18f, 0, 60.f}, down[] = {0.18f, 0, -60.f};
        auto high = r.aim(up, 0, 0, 0, 0, 8500);
        auto low = r.aim(down, 0, 0, 0, 0, 9000);
        check(high.y > 0 && high.z > 0.7f && low.y > .40f && low.z < -.25f, "extend down and forward for a ground target");
        bool smooth = true, space = true;
        for (int bearing : {-76, 0, 34}) {
            const float a = bearing * Reach::rad;
            Reach::Hand previous{};
            // At exactly 90 degrees the bearing is undefined (tested separately above).
            for (int step = 0; step < 900; ++step) {
                const float tilt = -0.1f * step * Reach::rad;
                float target[] = {.18f - 60 * std::cos(tilt) * std::sin(a), 60 * std::cos(tilt) * std::cos(a),
                                  .43f + 60 * std::sin(tilt)};
                Reach sample;
                const auto next = sample.aim(target, 0, 0, 0, 0, 0, true);
                if (step) {
                    smooth = smooth && std::hypot(previous.x - next.x, previous.y - next.y) < .004f &&
                             std::abs(previous.z - next.z) < .004f;
                }
                if (step >= 550) space = space && next.z < -.25f && next.y >= .17f && next.x > .03f;
                previous = next;
            }
        }
        check(smooth, "blend the level and low poses continuously across a pitch sweep");
        check(space, "a steep reach clears the torso both straight ahead and on either side");
        // Follow one held gesture from 40 degrees left, through the centre,
        // to 60 degrees right. Check the target supplied to arm IK, not the
        // elbow itself, which is solved by the game.
        Reach sweep;
        uint64_t frame = 0;
        auto pointAt = [&](float degrees, float tilt) {
            const float a = degrees * Reach::rad;
            float target[] = {-60.f * std::sin(a), 60.f * std::cos(a), .43f + 60.f * std::tan(tilt)};
            frame += 16;
            sweep.face(target[0], target[1], 0, frame, true);
            return sweep.aim(target, 0, 0, 0, 0, frame, true);
        };
        auto settle = [&](float degrees, float tilt) {
            for (int i = 0; i < 60; ++i) pointAt(degrees, tilt);
            return pointAt(degrees, tilt);
        };
        auto distance = [](Reach::Hand hand) { return std::hypot(hand.x - .18f, hand.y); };
        auto held = settle(40, 0);
        check(distance(held) < .45f && held.y > .38f && held.x > 0 && sweep.turn(true) == 0 &&
              sweep.swivel > .35f && sweep.swivel < .37f && sweep.collar > 11.9f * Reach::rad &&
              std::abs(sweep.twist / Reach::rad - 8.f) < .1f,
              "bend the elbow to the left with the wrist in front");
        bool continuous = true;
        for (int i = 1; i <= 200; ++i) {
            const auto next = pointAt(40.f - .5f * i, 0);
            continuous = continuous && std::hypot(next.x - held.x, next.y - held.y) < .01f && sweep.turn(true) == 0;
            held = next;
        }
        check(continuous, "a lateral sweep stays continuous with the feet planted");
        check(std::fabs(distance(settle(-60, 0)) - .44f) < .001f && std::fabs(distance(settle(0, 0)) - .48f) < .001f,
              "bend slightly to the right while retaining the forward reach");
        settle(1, 0);
        check(std::abs(sweep.twist) < .0001f && sweep.collar == 0,
              "a hand motion below one centimetre leaves the shoulders still");
        settle(2, 0);
        check(sweep.collar > 0 && sweep.collar < Reach::rad && std::abs(sweep.twist) < .0001f,
              "start the shoulder sweep without a jump");
        settle(30, 0);
        check(sweep.collar > 11.f * Reach::rad && std::abs(sweep.twist) < .0001f && sweep.turn(true) == 0,
              "use the shoulder before the waist or feet");
        const auto moderate = settle(40, 0);
        held = settle(85, 0);
        check(sweep.turn(true) == 0 && sweep.twist > 52.f * Reach::rad, "finish the spine turn before taking a step");
        check(distance(held) < distance(moderate) - .03f && sweep.clearance == 0,
              "bend the arm further at the far end of the left sweep");
        held = settle(89, 0);
        check(held.x > 0 && held.y > .34f && sweep.turn(true) > 0, "keep the wrist clear while waiting for the feet");
        pointAt(-135, 0);
        check(sweep.turn(true) == 0, "do not shuffle the feet on a sudden side change");
        settle(-135, 0);
        check(std::fabs(sweep.turn(true) + 41.f * Reach::rad) < .001f, "turn the short way after a full right sweep");
        held = settle(40, -1.05f);
        check(sweep.swivel > .5f && held.y > .55f && std::fabs(held.z - (.31f - .70f * std::sin(1.05f))) < .001f,
              "keep elbow clearance and downward extension when reaching across at ground level");
        held = settle(130, -1.05f);
        check(held.x > .14f && held.y > .55f && sweep.swivel > .5f && sweep.clearance > .18f,
              "keep a low wrist away from the stomach while the feet catch up");
        held = settle(0, -1.45f);
        check(sweep.pitch < -72.f * Reach::rad && held.z < -.35f && held.y > .41f,
              "aim below seventy degrees without pulling the wrist into the body");
        float bad[3] = {NAN, 1, 1}, out[3] = {};
        bool on = false;
        check(!readPoint(writePoint(true, bad), on, out), "invalid coordinates never reach arm IK");
        Pointing p;
        p.reach = r;
        p.step(9100, 1, false);
        check(!p.reach.active, "a new gesture never inherits a previous reach");
        p.reach = r;
        p.on = true;
        p.step(9200, 2, false);
        check(!p.reach.active, "a new ped does not inherit the previous pose");
    }
    {
        uint8_t b[kPointBlock];
        pointParams(b, 0x6CEC3DA5u, 0x12345678u);
        check(u32At(b, 0x08) == 0x6CEC3DA5u && u32At(b, 0x0C) == 0x12345678u, "dictionary and clip");
        check(f32At(b, 0x10) == kPointHoldPhase && f32At(b, 0x14) == 0.0f && f32At(b, 0x18) == 1.0f, "held at the arm-out frame");
        check(u32At(b, 0x1C) == kUpperBody, "upper body filter");
        check(f32At(b, 0x20) == 0.15f && f32At(b, 0x24) == 0.125f, "blends in seconds");
        check(u32At(b, 0x28) == 0xFFFFFFFFu && b[0x38] == 0 && b[0x40] == 1, "no end, not looped, a secondary task (the legs keep walking)");
        uint64_t v;
        std::memcpy(&v, b + 0x48, 8);
        check(v == (1ull << 15) && f32At(b, 0x50) == -1.0f && b[0x89] == 1, "the rest as the scripts fill it, a held pose");
    }
    check(joaat(pointClip(kJason, true).dict) == 0x6CEC3DA5u && joaat(pointClip(kLucia, false).dict) == 0xB3396858u,
          "the story characters' dictionaries, as the scripts have them");
    check(joaat("upperbody_filter") == kUpperBody, "the filter's hash");
    check(std::strcmp(pointClip(1, true).clip, "m_pos_point_frontmid_r_001") == 0 &&
              std::strcmp(pointClip(1, false).clip, "f_cheer_point_fronthigh_r_001") == 0,
          "anyone else: the common male or female gesture");
    {
        float at[3] = {1, 2, 3}, back[3] = {};
        bool on = false;
        check(readPoint(writePoint(true, at), on, back) && on && back[2] == 3, "the POINT node read back as sent");
        check(readPoint(writePoint(false, at), on, back) && !on && writePoint(false, at).size() == 1, "a stop is one byte");
        check(!readPoint({1, 0}, on, back), "a short node is refused");
    }
    {
        PointSender s;
        float a[3] = {0, 0, 0}, b[3] = {0.2f, 0, 0}, c[3] = {1, 0, 0};
        check(!s.due(false, a, 0), "not pointing: nothing to send");
        check(s.due(true, a, 0), "a start at once");
        s.sent(true, a, 0);
        check(!s.due(true, c, 100), "the spot at most every 200 ms");
        check(!s.due(true, b, 300), "and only when it moved 0.5 m");
        check(s.due(true, c, 300), "moved: sent");
        s.sent(true, c, 300);
        check(s.due(false, c, 310), "a stop at once");
    }
    {
        Pointing p;
        check(p.step(0, 1, false) == Pointing::NONE, "not pointing: nothing");
        p.on = true;
        check(p.step(0, 1, false) == Pointing::REQUEST, "the gesture's dictionary is asked for");
        check(p.step(100, 1, false) == Pointing::NONE, "waited for");
        check(p.step(300, 1, true) == Pointing::PLAY && p.started, "played once it is in");
        check(p.step(400, 1, true) == Pointing::NONE, "looked at every 250 ms");
        check(p.step(600, 1, true) == Pointing::REPLAY_CHECK, "then checked (played again if it stopped)");
        check(p.step(700, 2, true) == Pointing::REQUEST, "a copy made again: asked again");
        p.on = false;
        check(p.step(800, 2, true) == Pointing::NONE, "stopped before it started: nothing to stop");
        p.on = true;
        p.step(900, 2, true);
        p.step(1200, 2, true);
        p.on = false;
        check(p.step(1300, 2, true) == Pointing::STOP, "a started gesture is stopped");
        Pointing q;
        q.on = true;
        q.step(0, 1, false);
        check(q.step(kPointLoadMs + 1, 1, false) == Pointing::GIVE_UP && !q.on, "a dictionary that never loads is given up");
    }

    {
        Pointing owner, copy, other;
        const float left[3] = {-18, 8, 2}, right[3] = {18, 8, -8};
        owner.on = true;
        std::memcpy(owner.at, left, sizeof left);
        check(readPoint(writePoint(true, left), copy.on, copy.at) &&
              readPoint(writePoint(true, right), other.on, other.at), "two copies receive independent POINT targets");
        for (auto* p : {&owner, &copy, &other}) {
            const auto id = p == &owner ? 1 : p == &copy ? 2 : 3;
            p->step(0, id, false);
            p->step(300, id, true);
            for (int i = 0; i < 80; ++i) {
                const uint64_t now = 300 + 16 * i;
                p->reach.face(p->at[0], p->at[1], 0, now, true);
                p->reach.aim(p->at, 0, 0, 0, 0, now, true);
            }
        }
        check(owner.reach.twist == copy.reach.twist && owner.reach.swivel == copy.reach.swivel &&
              owner.reach.collar == copy.reach.collar && copy.reach.twist > 0 && other.reach.twist < 0,
              "same pose from the relayed target while another copy points the other way");
        copy.reach = {};  // the ped temporarily cannot take orders
        check(readPoint(writePoint(false, left), copy.on, copy.at) &&
              copy.step(2000, 2, true) == Pointing::STOP && other.started && owner.started,
              "release after a gap stops just that copy's clip");
        check(other.step(2000, 4, true) == Pointing::REQUEST && !other.reach.active && !other.reach.twist,
              "replacement ped never inherits a twist");
        // Carried weapons on a copy's body: the rifle just put away goes first, the one in hand never.
        Body b;
        check(!b.due(5000), "a copy never looked at: nothing to put");
        b.holds(7, 0xA1, 0);
        check(!b.due(999) && b.due(1000) && !b.due(1400) && b.due(1500), "looked at 1 s after its hand changed, then every 0.5 s");
        check(b.order({0xA1, 0xB2}) == std::vector<uint32_t>{0xB2}, "the weapon in its hand is not put on its body");
        b.holds(7, 0, 2000);
        check(!b.due(2900) && b.due(3000), "putting it away starts over");
        check((b.order({0x01, 0xA1, 0xB2}) == std::vector<uint32_t>{0xA1, 0x01, 0xB2}), "what it held last gets its place first");
        check(b.mayTry(0xA1) && b.mayTry(0xA1) && b.mayTry(0xA1) && !b.mayTry(0xA1), "tried 3 times, then left");
        check(b.mayTry(0xB2), "another one has its own tries");
        b.holds(7, 0xB2, 4000);
        check(b.mayTry(0xA1), "its hand changed: tried again");
        b.holds(8, 0, 5000);
        check(b.last == 0 && b.order({0xB2}).size() == 1, "a new copy held nothing before");
        check(b.drawnDue(5000) && !b.drawnDue(5000 + kDrawnLookMs - 1) && b.drawnDue(5000 + kDrawnLookMs), "whether it is drawn: every 100 ms, with no wait");
        for (int p : kBackPoints) check(objectPoint(p), "the back's points can hold an object");
        check(objectPoint(9) && objectPoint(2) && !objectPoint(0) && !objectPoint(1) && !objectPoint(-1) && !objectPoint(14), "hands and points with no object are not the body");
    }

    printf("%s\n", fails ? "FAILED" : "all ok");
    return fails ? 1 : 0;
}
