// SPDX-License-Identifier: GPL-3.0-or-later
// The mod <-> helper lines: round trips, split reads, junk, and size limits.
#include "helper_protocol.hpp"

#include <cstdio>
#include <cstdlib>

using namespace vimp_linux;

static void check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        std::exit(1);
    }
}

int main() {
    {  // a local sample survives the trip
        LocalSample s;
        s.pos[0] = -652.875f;
        s.pos[1] = -182.82f;
        s.pos[2] = 3.4f;
        s.heading = 271.5f;
        s.flags = 0x1A;
        s.model = 0x32EDCFD0174003E8ull;
        LocalSample r;
        std::string line = encodeLocal(s);
        check(line.back() == '\n', "ends in a newline");
        line.pop_back();
        check(decodeLocal(line, &r), "decodes");
        check(std::fabs(r.pos[0] - s.pos[0]) < 0.001f && std::fabs(r.pos[2] - s.pos[2]) < 0.001f &&
                  std::fabs(r.heading - s.heading) < 0.01f && r.flags == s.flags && r.model == s.model,
              "values kept");
        check(!decodeLocal("L 0 nan 0 0 0 0", &r), "nan refused");
        check(!decodeLocal("L 0 1 2 3 4 999", &r), "flags over 255 refused");
        check(!decodeLocal("L 0 1 2 3", &r) && !decodeLocal("hello", &r) && !decodeLocal("", &r), "short and junk refused");
    }
    {  // a frame, delivered in awkward pieces
        std::vector<GhostWant> in(2);
        in[0].net = 2;
        in[0].model = 0xABCDEFull;
        in[0].at.pos[0] = 10.5f;
        in[0].at.heading = 90;
        in[1].net = 65535;
        in[1].model = 0x1ull;
        in[1].at.pos[2] = -3.25f;
        const std::string wire = encodeFrame(in);
        FrameReader r;
        std::vector<GhostWant> out;
        for (char c : wire) {
            check(!r.take(&out), "nothing until the frame ends");
            r.feed(&c, 1);
            if (c != '\n') continue;
        }
        check(r.take(&out) && out.size() == 2, "the frame arrives whole");
        check(out[0].net == 2 && out[0].model == 0xABCDEFull && std::fabs(out[0].at.pos[0] - 10.5f) < 0.001f &&
                  out[1].net == 65535 && std::fabs(out[1].at.pos[2] + 3.25f) < 0.001f,
              "ghost values kept");
        check(!r.take(&out), "taken once");
    }
    {  // two frames at once: the newest; and an empty frame means no ghosts
        FrameReader r;
        std::vector<GhostWant> out;
        const std::string two = "G 1 5 0 0 0 0\nE\nG 2 6 0 0 0 0\nG 3 7 0 0 0 0\nE\n";
        r.feed(two.data(), two.size());
        check(r.take(&out) && out.size() == 2 && out[0].net == 2, "the newest frame wins");
        r.feed("E\n", 2);
        check(r.take(&out) && out.empty(), "an empty frame is no ghosts");
    }
    {  // junk costs a line, not the stream
        FrameReader r;
        std::vector<GhostWant> out;
        const std::string junk = "garbage\nG x\nG 1 0 0 0 0 0\nG 70000 5 0 0 0 0\nG 4 9 1 2 3 4\n\xff\xfe\nE\n";
        r.feed(junk.data(), junk.size());
        check(r.take(&out) && out.size() == 1 && out[0].net == 4 && out[0].model == 9, "only the good line is kept");
    }
    {  // limits: an endless line is dropped whole; too many ghosts are cut
        FrameReader r;
        std::vector<GhostWant> out;
        std::string big(5000, 'x');
        big += "\nG 1 5 0 0 0 0\nE\n";
        r.feed(big.data(), big.size());
        check(r.take(&out) && out.size() == 1, "a long line is dropped, the next one kept");
        std::string many;
        for (int i = 0; i < 400; ++i) many += "G 1 5 0 0 0 0\n";
        many += "E\n";
        r.feed(many.data(), many.size());
        check(r.take(&out) && out.size() == kMaxGhosts, "ghosts per frame are capped");
    }
    std::printf("helper protocol unit tests OK\n");
    return 0;
}
