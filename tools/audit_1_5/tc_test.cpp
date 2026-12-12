#include "rudra/core/timecode.hpp"
#include <cstdio>
using namespace rudra;
int main() {
    // round trip over a full day at the drop-frame rates
    for (int base : {30, 60}) {
        long long bad = 0, n_day = 0;
        const long long day = 24LL * 3600 * base - (base / 15) * (24LL * 60 - 24 * 6);
        for (long long n = 0; n < day; ++n) {
            auto tc = frames_to_timecode(n, base, true);
            auto back = timecode_to_frames(tc, base);
            if (!back || *back != n) ++bad;
            ++n_day;
        }
        printf("drop-frame base %d: %lld frames in a day, round-trip mismatches %lld\n", base, n_day, bad);
    }
    const char* v[] = {"00:00:59;29", "00:01:00;02", "00:10:00;00", "23:59:59;29"};
    for (auto s : v) { auto tc = parse_timecode(s); auto n = timecode_to_frames(*tc, 30); printf("%s -> frame %lld -> %s\n", s, *n, format_timecode(frames_to_timecode(*n, 30, true)).c_str()); }
    // EXR/DPX packing at 50 and 59.94/60 fps
    for (const char* s : {"01:02:03:29", "01:02:03:39", "01:02:03:45", "01:02:03:59", "01:02:03;45"}) {
        auto tc = parse_timecode(s);
        auto p = exr_timecode(*tc);
        unsigned f = p[0] & 0x3f;
        printf("%s -> timeAndFlags 0x%08x -> frame field decodes as %u%u\n", s, p[0], (f >> 4) & 0x3, f & 0xf);
    }
    return 0;
}
