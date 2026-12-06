#pragma once
// RUDRA 1.5 (5 Dec 2026, Ahmed: "could we make it better to remove full compression?"): the motion-compensated
// temporal clean. A web codec's damage is different in every frame (each is quantised on its own, P and B frames on
// a prediction that moves), while the picture under it is the same picture moved. So each frame is averaged with its
// neighbours (two before, two after) after moving them onto it: block matching on a pyramid of the luma, a half-pixel
// refinement, a smooth vector field between block centres, and a per-pixel weight that drops to nothing where the moved
// neighbour does not match (a new object, an occlusion, a wrong vector). Mosquitoes, crawl, the codec's flat plateaus
// and its 8-bit steps average out; what the picture really holds is kept, because it is in every frame.
//
// Measured on the D:\video 10-bit masters re-encoded as web H.264 (CRF 20, 28) and HEVC (CRF 30), 15 clip/codec pairs
// (docs/COMPRESSION_FULL_CLEAN_2026-12-05.md): closer to the master on all 15, +0.16 dB on average at +0 and +0.18 dB
// lifted +3 stops, chroma +0.23 dB, crawl down. Every spatial filter tried on 02V (spp at qp 6 to 14, nlmeans,
// fftdnoiz, vaguedenoiser) and the 1.5 shadow clean (-0.17 dB, worse on 9 of 15) moved them further away: a spatial
// filter cannot tell a codec's damage from fine detail, time can. What it cannot do is put back the detail the codec threw away.
//
// No Qt, no OpenCV (principle P6). Planes are float, 8-bit code units (0..255, fractional), 4:2:0, 4:2:2 or 4:4:4.
#include <cstdint>
#include <deque>
#include <vector>

namespace rudra {

struct YuvFrame {
    int width = 0, height = 0;    // luma
    int cw = 0, ch = 0;           // chroma planes (equal to luma for 4:4:4)
    std::vector<float> y, u, v;   // 8-bit code units
};

struct MotionCleanOptions {
    int radius = 2;               // frames each side
    float sigma = 3.0f;           // codes: the 5 x 5 mean difference at which a moved neighbour counts 37 %
    float chroma_sigma = 2.0f;    // codes, chroma's own check on top of luma's
    int block = 16;               // block matching: block size and the step between block centres (overlapping)
    int step = 8;
    int search = 6;               // pixels at the coarsest level (a quarter size): +-24 at full size
    float self_weight = 1.0f;     // the frame's own weight (each neighbour weighs 0..1)
    float strength = 1.0f;        // 0 = unchanged, 1 = the weighted mean; in between, a blend
};

// The vectors from frame `cur` to frame `ref` (where each block of cur is found in ref), one per block centre on a
// grid of `step`, in pixels (half-pixel precision). Exposed for the tests.
struct MotionField {
    int cols = 0, rows = 0, step = 8;
    std::vector<float> dx, dy;
    void at(float x, float y, float& vx, float& vy) const;   // bilinear between block centres
    float at_x(float x, float y) const;
    float at_y(float x, float y) const;
};
MotionField estimate_motion(const YuvFrame& cur, const YuvFrame& ref, const MotionCleanOptions& o = {});

// One frame cleaned against its neighbours (any of which may be missing at the ends of the shot).
YuvFrame motion_clean_frame(const YuvFrame& cur, const std::vector<const YuvFrame*>& neighbours,
                            const MotionCleanOptions& o = {});

// A shot frame by frame: push() frames in order, pop() returns cleaned frames in the same order, `radius` behind;
// finish() then pops the rest. A cut (found by motion_clean_cut as frames are pushed, or said with reset()) starts a
// new stretch: frames are never averaged across it.
class MotionClean {
public:
    explicit MotionClean(MotionCleanOptions o = {}) : o_(o) {}
    void push(YuvFrame f);
    bool ready() const;           // a cleaned frame can be popped
    YuvFrame pop();
    void finish();                // no more frames: the last ones become ready
    void reset();                 // a cut: what was pushed is cleaned without the frames after it
    std::size_t pending() const { return window_.size() - next_; }

private:
    MotionCleanOptions o_;
    std::deque<YuvFrame> window_;   // the frames still needed
    std::size_t next_ = 0;          // index in window_ of the next frame to clean
    std::vector<std::size_t> cut_at_;   // indices in window_ where a new stretch starts (after a cut)
    bool done_ = false;
};

// Whether two frames are a cut apart: their 8 x 8 block means of luma correlate under 0.4 (flat frames: their levels
// differ by more than 30 codes).
bool motion_clean_cut(const YuvFrame& a, const YuvFrame& b);

}  // namespace rudra
