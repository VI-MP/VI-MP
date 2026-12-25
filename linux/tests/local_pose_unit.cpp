// LocalPose: the pacing, velocity and model node rules of client/vimp.cpp's "our pose" block.
#include "local_pose.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>

using vimp_linux::LocalPose;
using vimp_linux::LocalSample;

static void check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        std::exit(1);
    }
}

int main() {
    {  // 60 fps for 5 s: about 20 poses a second on average, never one a frame
        LocalPose lp;
        LocalSample s;
        wire::Pose p;
        int sent = 0;
        for (uint64_t t = 1000; t < 6000; t += 16) sent += lp.due(t, s, p) ? 1 : 0;
        check(sent >= 95 && sent <= 105, "about 20 Hz at 60 fps");
    }
    {  // walking east at 3 m/s: velocity comes from the poses sent
        LocalPose lp;
        LocalSample s;
        wire::Pose p;
        float last_vx = 0;
        for (uint64_t t = 1000; t < 3000; t += 16) {
            s.pos[0] = 3.0f * static_cast<float>(t - 1000) / 1000.0f;
            if (lp.due(t, s, p)) last_vx = p.vel[0];
        }
        check(std::fabs(last_vx - 3.0f) < 0.1f, "velocity 3 m/s east");
    }
    {  // a teleport is not a speed
        LocalPose lp;
        LocalSample s;
        wire::Pose p;
        check(lp.due(1000, s, p), "first pose");
        s.pos[0] = 5000.0f;
        check(lp.due(1050, s, p), "second pose");
        check(p.vel[0] == 0 && p.vel[1] == 0, "teleport zeroes velocity");
    }
    {  // after a pause of over a second there is no speed from that far back
        LocalPose lp;
        LocalSample s;
        wire::Pose p;
        check(lp.due(1000, s, p), "first pose");
        s.pos[0] = 10.0f;
        check(lp.due(4000, s, p), "pose after a pause");
        check(p.vel[0] == 0, "no velocity across a pause");
    }
    {  // the model node: once, again only when it changes or after forgetModel
        LocalPose lp;
        uint16_t v = 0;
        std::vector<uint8_t> d;
        check(!lp.modelNode(0, v, d), "no node for an unknown model");
        check(lp.modelNode(0x32EDCFD0174003E8ull, v, d) && v == 1 && d.size() == 16, "first node, 16 bytes");
        uint64_t key = 0;
        std::memcpy(&key, d.data(), 8);
        check(key == 0x32EDCFD0174003E8ull && d[8] == 0 && d[15] == 0, "model key then zeros");
        check(!lp.modelNode(0x32EDCFD0174003E8ull, v, d), "same model is not said again");
        check(lp.modelNode(0x1111ull, v, d) && v == 2, "a new model is version 2");
        lp.forgetModel();
        check(lp.modelNode(0x1111ull, v, d) && v == 3, "said again after a new session");
    }
    std::printf("local pose unit tests OK\n");
    return 0;
}
