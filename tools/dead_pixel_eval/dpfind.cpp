// Harness for tools/dead_pixel_eval: RUDRA's DeadPixelFinder (native/core) on raw frames from a file.
// Build: g++ -O2 -std=c++20 -I../../native/core/include dpfind.cpp ../../native/core/src/dead_pixels.cpp -pthread -o dpfind
// usage: dpfind W H FILE [bytes_per_channel=1]   (rgb24 or rgb48le frames back to back)
// prints "x y kind frames r g b mask doubt" a spot, then "#frames N motion M still S"; DP_SHARE, DP_FLOOR, DP_NOISE,
// DP_SPREAD in the environment override the options.
#include <cstdio>
#include <cstdlib>
#include <vector>
#include "rudra/core/dead_pixels.hpp"
using namespace rudra;
int main(int argc, char** argv) {
    if (argc < 4) return 2;
    const int w = std::atoi(argv[1]), h = std::atoi(argv[2]);
    const int bpc = argc > 4 ? std::atoi(argv[4]) : 1;
    FILE* f = std::fopen(argv[3], "rb");
    if (!f) return 3;
    const size_t one = size_t(w) * h * 3 * bpc;
    std::vector<unsigned char> buf(one);
    DeadPixelOptions o;
    if (const char* e = std::getenv("DP_SHARE")) o.share = std::atof(e);
    if (const char* e = std::getenv("DP_FLOOR")) o.floor = float(std::atof(e));
    if (const char* e = std::getenv("DP_NOISE")) o.noise = float(std::atof(e));
    if (const char* e = std::getenv("DP_SPREAD")) o.spread = float(std::atof(e));
    DeadPixelFinder finder(o);
    while (std::fread(buf.data(), 1, one, f) == one) {
        PlanarBuffer b(3, h, w);
        for (int c = 0; c < 3; ++c) {
            float* pl = b.plane(c);
            for (size_t i = 0, n = size_t(w) * h; i < n; ++i)
                pl[i] = bpc == 1 ? buf[i * 3 + c] / 255.f : (buf[(i * 3 + c) * 2] | (buf[(i * 3 + c) * 2 + 1] << 8)) / 65535.f;
        }
        finder.add(b);
    }
    std::fclose(f);
    for (const auto& d : finder.result())
        std::printf("%d %d %d %d %.3f %.3f %.3f %llu %d\n", d.x, d.y, int(d.kind), d.frames, d.r, d.g, d.b, (unsigned long long)d.mask, int(d.doubt));
    std::printf("#frames %d motion %.5f still %d\n", finder.frames(), finder.scene_motion(), int(finder.scene_still()));
}
