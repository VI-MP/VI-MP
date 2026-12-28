#pragma once
#include "faceshape.h"
#include "bonepreview.h"
namespace face {
using Vec = std::array<float, 3>;
inline float dot(Vec a, Vec b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline Vec cross(Vec a, Vec b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
inline bool normalize(Vec& a) {
    float length = std::sqrt(dot(a, a));
    if (!(length > .0001f && length < 1.f)) return false;
    for (auto& c : a)
        c /= length;
    return true;
}
inline Vec parentSpace(const float* rotation, Vec v) {
    Vec q = {-rotation[0], -rotation[1], -rotation[2]};
    Vec t = cross(q, v), u = cross(q, t);
    for (int k = 0; k < 3; ++k)
        v[k] += 2 * (rotation[3] * t[k] + u[k]);
    return v;
}
constexpr const char* rigTags[] = {"fb_l_eyeball",   "fb_r_eyeball",   "skel_head",         "skel_neck1",
                                   "earrig_l_canal", "earrig_r_canal", "earrig_l_lobe",     "earrig_r_lobe",
                                   "earrig_l_top",   "earrig_r_top",   "fb_l_iris",         "fb_r_iris",
                                   "fb_l_pupil",     "fb_r_pupil",     "fb_teeth_root_top", "fb_teeth_root_bot",
                                   "bm_occipitalis", "bm_throat2",     "bm_l_mastoid2",     "bm_r_mastoid2"};
constexpr int rigTagsCount = sizeof(rigTags) / sizeof(*rigTags);
inline bool eyeBatch(const bonepreview::Scan& scan, EyeOffset offset, bonepreview::Batch& out,
                     const Shape* traits = nullptr) {
    if ((scan.tagCount != 4 && scan.tagCount != rigTagsCount) || scan.count < 4 || scan.count > bonepreview::maxBones)
        return false;
    for (int i = 0; i < 4; ++i) {
        int id = scan.indices[i];
        if (id <= 0 || id >= scan.count || scan.bones[id].slot < 0) return false;
    }
    const auto& left = scan.bones[scan.indices[0]];
    const auto& right = scan.bones[scan.indices[1]];
    const auto& head = scan.bones[scan.indices[2]];
    const auto& neck = scan.bones[scan.indices[3]];
    Vec side, up, front;
    for (int k = 0; k < 3; ++k) {
        side[k] = left.position[k] - right.position[k];
        up[k] = head.position[k] - neck.position[k];
        front[k] = (left.position[k] + right.position[k]) * .5f - head.position[k];
    }
    if (!normalize(side)) return false;
    float along = dot(side, up);
    for (int k = 0; k < 3; ++k)
        up[k] -= side[k] * along;
    if (!normalize(up)) return false;
    Vec forward = cross(side, up);
    if (dot(forward, front) < 0)
        for (float& c : forward)
            c = -c;
    out.count = 2;
    for (int i = 0; i < 2; ++i) {
        auto& e = out.rows[i];
        e = {};
        e.bone = scan.indices[i];
        int parent = scan.bones[e.bone].parent;
        if (parent < 0 || parent >= scan.count || scan.bones[parent].slot < 0 ||
            !bonepreview::unit(scan.bones[parent].rotation))
            return false;
        Vec world;
        for (int k = 0; k < 3; ++k)
            world[k] =
                side[k] * (i ? -offset.outward : offset.outward) + up[k] * offset.up + forward[k] * offset.forward;
        auto move = parentSpace(scan.bones[parent].rotation, world);
        for (int k = 0; k < 3; ++k) {
            e.delta[k] = move[k];
            e.scale[k] = 1 + offset.scale;
        }
        e.rotation[3] = 1;
    }
    if (traits && scan.tagCount == rigTagsCount) {
        const auto& s = *traits;
        auto move = [&](int tag, float outward, float height, float depth, float scale) {
            if (!outward && !height && !depth && !scale) return;
            int id = scan.indices[tag];
            if (id <= 0 || id >= scan.count || scan.bones[id].slot <= 0) return;
            const auto& b = scan.bones[id];
            if (b.parent < 0 || b.parent >= scan.count || b.parent == id || scan.bones[b.parent].slot < 0 ||
                !bonepreview::unit(scan.bones[b.parent].rotation))
                return;
            for (int i = 0; i < out.count; ++i)
                if (scan.bones[out.rows[i].bone].slot == b.slot) return;
            Vec world;
            for (int k = 0; k < 3; ++k)
                world[k] = side[k] * (tag % 2 ? -outward : outward) + up[k] * height + forward[k] * depth;
            auto displacement = parentSpace(scan.bones[b.parent].rotation, world);
            auto& e = out.rows[out.count++];
            e = {};
            e.bone = id;
            for (int k = 0; k < 3; ++k) {
                e.delta[k] = displacement[k];
                e.scale[k] = 1 + scale;
            }
            e.rotation[3] = 1;
        };
        for (int i = 0; i < 2; ++i) {
            move(4 + i, .006f * s[EarWidth], .006f * s[EarHeight], .005f * s[EarDepth], .17f * s[EarSize]);
            move(6 + i, 0, 0, 0, .24f * s[EarLobe]);
            move(8 + i, .004f * s[EarTopWidth], .005f * s[EarTopHeight], 0, 0);
            move(10 + i, 0, 0, 0, .16f * s[IrisSize]);
            move(12 + i, 0, 0, 0, .26f * s[PupilSize]);
            move(14 + i, 0, .003f * s[TeethHeight], .003f * s[TeethDepth], .06f * s[TeethSize]);
            move(18 + i, .005f * s[NeckWidth], 0, 0, 0);
        }
        move(16, 0, 0, -.006f * s[Occiput], 0);
        move(17, 0, 0, .005f * s[Throat], 0);
    }
    return bonepreview::valid(scan, out);
}
}
