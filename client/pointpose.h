// Temporary upper-body rotations for pointing. Never move the root, pelvis
// or legs. Bone indices and orientations vary by model.
#pragma once
#include "bonepreview.h"
#include "gear.h"

namespace pointpose {
constexpr const char* names[] = {"skel_spine0", "skel_spine1", "skel_spine2", "skel_spine3", "skel_spine4"};
constexpr int capacity = sizeof names / sizeof names[0];

struct Vec {
    float x, y, z;
    Vec operator+(Vec b) const { return {x + b.x, y + b.y, z + b.z}; }
    Vec operator-(Vec b) const { return {x - b.x, y - b.y, z - b.z}; }
    Vec operator*(float s) const { return {x * s, y * s, z * s}; }
    float dot(Vec b) const { return x * b.x + y * b.y + z * b.z; }
    Vec cross(Vec b) const { return {y * b.z - z * b.y, z * b.x - x * b.z, x * b.y - y * b.x}; }
    Vec rotated(Vec v, float real) const {
        const Vec t = v.cross(*this) * 2.f;
        return *this + t * real + v.cross(t);
    }
    bool normalize(float minimum) {
        const float sq = dot(*this);
        if (!(sq > minimum * minimum && sq < 4.f)) return false;
        *this = *this * (1.f / std::sqrt(sq));
        return true;
    }
    // The preview post-multiplies local rotations. Express the object-space
    // axis in a bone's frame using its inverse rotation.
    Vec local(const float* q) const {
        const Vec v{q[0], q[1], q[2]};
        const Vec t = v.cross(*this) * 2.f;
        return *this - t * q[3] - t.cross(v);
    }
};

struct Arm {
    int shoulder = 0, elbow = 0, wrist = 0, other = 0;
    float strength = 0, drop = .2f, clearance = 0;
    int clavicle = 0, base = 0, indexJoint = 0, tip = 0, knuckle = 0;
    Vec up{}, target{};
    float wristLimit = 1.f, bendLimit = .21f, followLimit = .38f, align = 1.f;

    bool bound(const bonepreview::Scan& rig) const {
        if (rig.count > bonepreview::maxBones || rig.slots > bonepreview::maxSlots) return false;
        auto joint = [&](int id) {
            if (id <= 0 || id >= rig.count) return false;
            const auto& b = rig.bones[id];
            return b.slot > 0 && b.slot < rig.slots && b.parent >= 0 && b.parent < rig.count && b.parent != id;
        };
        auto below = [&](int child, int root) {
            for (int i = 0; i < 8 && joint(child); ++i) {
                child = rig.bones[child].parent;
                if (child == root) return true;
            }
            return false;
        };
        return joint(shoulder) && joint(elbow) && joint(wrist) && joint(other) && other != shoulder &&
               shoulder != elbow && elbow != wrist && shoulder != wrist &&
               below(elbow, shoulder) && below(wrist, elbow);
    }

    // These joints are optional. Only turn the right shoulder's own parent
    // and only measure an index finger attached to this wrist.
    void bindExtras(const bonepreview::Scan& rig, int collar, int first, int middle, int last,
                    int palm = 0, int next = 0) {
        clavicle = base = indexJoint = tip = knuckle = 0;
        if (!bound(rig)) return;
        auto child = [&](int id, int parent) {
            return id > 0 && id < rig.count && rig.bones[id].parent == parent &&
                   rig.bones[id].slot > 0 && rig.bones[id].slot < rig.slots &&
                   rig.bones[id].slot != rig.bones[parent].slot;
        };
        if (collar > 0 && collar < rig.count && child(shoulder, collar) && !child(other, collar) &&
            rig.bones[collar].slot > 0 && rig.bones[collar].slot < rig.slots &&
            rig.bones[collar].parent >= 0 && rig.bones[collar].parent < rig.count &&
            bonepreview::unit(rig.bones[collar].rotation)) {
            up = Vec{0,0,1}.local(rig.bones[collar].rotation);
            if (up.normalize(.9f)) clavicle = collar;
        }
        if (child(first, wrist) && child(middle, first) && child(last, middle) &&
            rig.bones[first].slot != rig.bones[last].slot) {
            base = first;
            indexJoint = middle;
            tip = last;
            // Some models start the middle finger just 18 mm from the wrist.
            // Use the metacarpal's far end for a stable hand direction.
            auto usable = [&](int id) {
                const float* p = rig.bones[id].position;
                const float* w = rig.bones[wrist].position;
                const Vec d{p[0]-w[0], p[1]-w[1], p[2]-w[2]};
                return d.dot(d) > .04f * .04f && d.dot(d) < .15f * .15f;
            };
            if (child(palm, wrist) && rig.bones[palm].slot != rig.bones[first].slot) {
                if (child(next, palm) && usable(next)) knuckle = next;
                else if (usable(palm)) knuckle = palm;
            }
        }
    }

    void pose(const gear::Reach& reach, bonepreview::Batch& batch) {
        strength = shoulder ? reach.swivel : 0;
        drop = reach.drop;
        clearance = shoulder ? reach.clearance : 0;
        // Blend back to the original steep reach as the wrist drops.
        align = 1.f - gear::Reach::smooth((-reach.pitch - .42f) / .46f);
        const float angle = clavicle ? reach.collar : 0;
        if (angle && batch.count && batch.count < bonepreview::maxEdits) {
            const Vec v = up * std::sin(.5f * angle);
            batch.rows[batch.count++] = {clavicle, {}, {1.f,1.f,1.f}, {v.x, v.y, v.z, std::cos(.5f * angle)}};
        }
        const float yaw = reach.yaw - angle;
        const float flat = std::cos(reach.pitch);
        target = {-std::sin(yaw) * flat, std::cos(yaw) * flat, std::sin(reach.pitch)};
    }

    // Swivel the elbow around the game's shoulder-to-wrist axis. For a low
    // target also check the resulting forearm against the shoulder plane.
    bool solve(const float* s, const float* e, const float* w, const float* o, bonepreview::Edit (&edits)[3],
               const float* first = nullptr, const float* last = nullptr, const float* palm = nullptr,
               const float* middle = nullptr) const {
        edits[2] = {};
        if (!(strength >= 0 && strength <= 1 && clearance >= 0 && clearance <= .25f) ||
            !std::isfinite(drop) || !bonepreview::unit(s) || !bonepreview::unit(w)) return false;
        auto offset = [s](const float* p) { return Vec{p[4]-s[4], p[5]-s[5], p[6]-s[6]}; };
        const Vec upper = offset(e), end = offset(w);
        const float sq = upper.dot(upper);
        if (!(sq > .01f && sq < 1.f)) return false;
        Vec axis = end, pole = offset(o) * -1.f;
        if (!axis.normalize(.15f) || !pole.normalize(.10f)) return false;
        Vec right{pole.x, pole.y, 0};
        pole.z -= drop;
        Vec bend = upper - axis * axis.dot(upper);
        pole = pole - axis * axis.dot(pole);
        Vec q{};
        float c = 1.f;
        if (strength > 0 && bend.normalize(.02f) && pole.normalize(.1f)) {
            const float angle = std::atan2(axis.dot(bend.cross(pole)), bend.dot(pole));
            const float half = std::clamp(angle, -2.35f, 2.35f) * .5f * strength;
            q = axis * std::sin(half);
            c = std::cos(half);
        }
        if (clearance > 0 && right.normalize(.1f)) {
            const Vec forward{-right.y, right.x, 0};
            const Vec bent = upper.rotated(q, c);
            // Pitch the entire arm forward just enough to clear both ends
            // of the forearm. This also works when a straight arm cannot swivel.
            auto lift = [&](Vec p, float minimum) {
                const float y = p.dot(forward);
                if (y >= minimum || p.z >= -.03f) return 0.f;
                const float goal = std::asin(std::min(1.f, minimum / std::hypot(y, p.z)));
                return goal - std::atan2(y, -p.z);
            };
            const float angle = std::max(lift(bent, clearance), lift(end, 1.4f * clearance));
            const float half = .5f * std::min(angle, std::min(1.05f, 6.f * clearance));
            const Vec pitch = right * std::sin(half);
            const float scalar = std::cos(half);
            const Vec combined = q * scalar + pitch * c + pitch.cross(q);
            c = c * scalar - pitch.dot(q);
            q = combined;
        }
        // Aim in the corrected arm's frame so the wrist inherits its roll.
        // With no usable finger, retain the game's original hand direction.
        Vec hand = q * -1.f;
        float scalar = c;
        if (first && last && wristLimit > 0) {
            Vec index = offset(last) - offset(first), aim = target.rotated(q * -1.f, c);
            if (index.normalize(.01f) && aim.normalize(.9f)) {
                if (middle && align > 0) {
                    Vec phalanx = offset(last) - offset(middle);
                    if (phalanx.normalize(.01f) && phalanx.dot(index) > 0) {
                        index = index * (1.f - align) + phalanx * align;
                        index.normalize(.1f);
                    }
                }
                Vec swing = index.cross(aim);
                const float dot = index.dot(aim);
                if (dot > -.99f && swing.normalize(.001f)) {
                    const float half = .5f * std::min(wristLimit, std::acos(std::clamp(dot, -1.f, 1.f)));
                    hand = swing * std::sin(half);
                    scalar = std::cos(half);
                } else if (dot > 0) {
                    hand = {};
                    scalar = 1.f;
                }
            }
        }
        auto rotation = [](int id, Vec v, float real) {
            return bonepreview::Edit{id, {}, {1.f,1.f,1.f}, {v.x, v.y, v.z, real}};
        };
        // The middle knuckle tracks the back of the hand. Bound the bend
        // relative to the forearm, independent of the clip's initial pose.
        // Transfer some excess to the elbow without pulling the wrist inside.
        if (palm && align > 0 && bonepreview::unit(e)) {
            const Vec lower = end - upper;
            Vec forearm = lower, back = offset(palm) - end;
            if (back.dot(back) < .04f && back.normalize(.025f) && forearm.normalize(.1f)) {
                const Vec wanted = back.rotated(hand, scalar);
                Vec swing = forearm.cross(wanted);
                const float angle = std::acos(std::clamp(forearm.dot(wanted), -1.f, 1.f));
                if (angle > bendLimit && angle < 2.6f && swing.normalize(.001f)) {
                    const float excess = (angle - bendLimit) * align;
                    const Vec undo = swing * -std::sin(.5f * excess);
                    const float real = std::cos(.5f * excess);
                    const Vec corrected = hand * real + undo * scalar + undo.cross(hand);
                    scalar = real * scalar - undo.dot(hand);
                    hand = corrected;
                    float follow = .5f * std::min(excess, followLimit);
                    if (clearance > 0) {
                        const Vec forward{-right.y, right.x, 0};
                        const Vec moved = lower.rotated(swing * std::sin(follow), std::cos(follow));
                        const float before = end.rotated(q, c).dot(forward);
                        const float after = (upper + moved).rotated(q, c).dot(forward);
                        if (after < before && after < 1.4f * clearance)
                            follow *= std::max(0.f, (before - 1.4f * clearance) / (before - after));
                    }
                    if (follow > 0)
                        edits[2] = rotation(elbow, swing.local(e) * std::sin(follow), std::cos(follow));
                }
            }
        }
        if (!(q.dot(q) > 1e-12f || hand.dot(hand) > 1e-12f || edits[2].bone)) return false;
        edits[0] = rotation(shoulder, q.local(s), c);
        edits[1] = rotation(wrist, hand.local(w), scalar);
        return true;
    }
};

struct Chain {
    struct Joint {
        int index;
        Vec up;
    };
    Joint joints[capacity]{};
    int count = 0;

    bool bind(const bonepreview::Scan& rig) {
        count = 0;
        if (rig.tagCount < capacity || rig.count <= 0 || rig.count > bonepreview::maxBones) return false;
        for (int i = 0; i < capacity; ++i) {
            const int id = rig.indices[i];
            if (id <= 0 || id >= rig.count) continue;
            const auto& b = rig.bones[id];
            if (b.slot <= 0 || b.slot >= rig.slots || b.parent < 0 || b.parent >= rig.count || b.parent == id ||
                rig.bones[b.parent].slot < 0 || !bonepreview::unit(b.rotation)) continue;
            if (count && b.parent != joints[count - 1].index) {
                count = 0;
                return false;
            }
            for (int j = 0; j < count; ++j) {
                if (b.slot != rig.bones[joints[j].index].slot) continue;
                count = 0;
                return false;
            }
            auto& joint = joints[count++];
            joint.index = id;
            joint.up = Vec{0,0,1}.local(b.rotation);
            if (!joint.up.normalize(.9f)) { count = 0; return false; }
        }
        return count >= 2;
    }

    void pose(float yaw, bonepreview::Batch& batch) const {
        batch.count = 0;
        if (count < 2 || !std::isfinite(yaw)) return;
        const float half = std::clamp(yaw, -.95f, .95f) * .5f / count;
        const float s = std::sin(half), c = std::cos(half);
        for (int i = 0; i < count; ++i) {
            const auto& joint = joints[i];
            const Vec v = joint.up * s;
            batch.rows[batch.count++] = {joint.index, {}, {1.f,1.f,1.f}, {v.x, v.y, v.z, c}};
        }
    }
};
}  // namespace pointpose
