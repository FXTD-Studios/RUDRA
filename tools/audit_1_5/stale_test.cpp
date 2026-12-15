#include "rudra/media/sequence.hpp"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <vector>
// Reads the centre pixel of an 8-bit PNG via ffmpeg (keeps this test free of image libraries).
static int centre_green(const std::string& png) {
    std::string cmd = "ffmpeg -v error -i '" + png + "' -vf crop=1:1 -f rawvideo -pix_fmt rgb24 - > /tmp/px.raw";
    if (std::system(cmd.c_str()) != 0) return -1;
    std::ifstream f("/tmp/px.raw", std::ios::binary); unsigned char p[3] = {0, 0, 0}; f.read((char*)p, 3); return p[1];
}
int main() {
    const std::string movie = "shot.mov";
    // version 1 of the shot: green 64
    std::system(("ffmpeg -v error -y -f lavfi -i color=c=0x004000:s=64x64:r=24:d=1 -pix_fmt yuv420p -color_primaries bt709 -color_trc bt709 -colorspace bt709 -c:v libx264 -qp 0 " + movie).c_str());
    auto s1 = rudra::open_sequence(movie);
    if (!s1) { std::printf("open failed: %s\n", s1.error().message.c_str()); return 1; }
    auto f1 = rudra::ensure_frame_file(s1->frames[5]);
    std::printf("v1: %d frames, frame 5 -> %s, green %d\n", s1->count(), f1->string().c_str(), centre_green(f1->string()));
    // the shot is rendered again at the same path: version 2, green 192, and 2 s long
    std::system(("ffmpeg -v error -y -f lavfi -i color=c=0x00C000:s=64x64:r=24:d=2 -pix_fmt yuv420p -color_primaries bt709 -color_trc bt709 -colorspace bt709 -c:v libx264 -qp 0 " + movie).c_str());
    auto s2 = rudra::open_sequence(movie);
    auto a = rudra::ensure_frame_file(s2->frames[5]);
    auto b = rudra::ensure_frame_file(s2->frames[30]);
    std::printf("v2: %d frames, frame 5 green %d (stale if 64), frame 30 green %d (fresh: 192)\n", s2->count(),
                centre_green(a->string()), centre_green(b->string()));
    return 0;
}
