#include "rudra/core/source_curve.hpp"
#include "rudra/core/hdr10.hpp"
#include <cstdio>
#include <cmath>
using namespace rudra;
float srgb_to_linear_ref(float v){ return v <= 0.04045f ? v/12.92f : std::pow((v+0.055f)/1.055f, 2.4f); }
int main() {
    // video code c -> "read" light (BT.709 inverse OETF) -> each curve's inverse (scene linear, white 1.0)
    printf("code,bt1886,shoulder,reinhard,aces2\n");
    for (int c = 0; c <= 255; ++c) {
        float v = c / 255.0f;
        float read = v < 0.081f ? v / 4.5f : std::pow((v + 0.099f) / 1.099f, 1.0f / 0.45f);
        printf("%d,%.9g,%.9g,%.9g,%.9g\n", c, source_curve_inverse(SourceCurve::Bt1886, read),
               source_curve_inverse(SourceCurve::Bt1886Shoulder, read), source_curve_inverse(SourceCurve::Reinhard, srgb_to_linear_ref(v)),
               source_curve_inverse(SourceCurve::Aces2Sdr, read));
    }
    // PQ / HLG reference points
    for (float n : {0.0f, 0.005f, 0.1f, 1.0f, 100.0f, 203.0f, 1000.0f, 4000.0f, 10000.0f})
        fprintf(stderr, "pq_oetf(%g)=%.7f  eotf(back)=%.5f  pq12=%d\n", n, pq_oetf(n), pq_eotf(pq_oetf(n)), pq12(n));
    for (double s : {0.0, 1.0/12.0, 0.25, 0.5, 1.0}) fprintf(stderr, "hlg_oetf(%g)=%.7f\n", s, hlg_oetf(s));
    return 0;
}
