#version 440
// A copy of the display pass's picture: its values are already encoded for
// the swapchain (docs/view.spec.md sections 2 and 9), so nothing is changed
// here but the sampling (nearest at and above 1:1, trilinear below) and the
// guides (section 11), drawn in device pixels: a port of core/guides.cpp.
// 10 Dec 2026: and a display dither on an integer swapchain (8-bit SDR, 10-bit HDR10): the
// picture is float until here, and rounding it straight to 8 bits drew contours a pushed
// exposure made visible (07V's sky at -3 EV) that the 10-bit master does not have. A fixed
// triangular pattern per device pixel, +-1 output code; off (0) on float swapchains and on a
// frame being grabbed, so grabs stay bit-exact with the reference (Gate B, tests).

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 frag;

layout(std140, binding = 0) uniform Blit {
    mat4 clip_corr;
    vec4 rect;      // left, top, right, bottom in window pixels
    vec4 window;    // width, height, 1 when the framebuffer's y points up, the SDR white encoded
    vec4 guides;    // x action safe, y title safe, z centre (0 or 1), w aspect (0 none)
    vec4 dither;    // x one output code (1/255, 1/1023), 0 off; y 1: a float swapchain (scRGB): dither in sRGB codes
};

layout(binding = 1) uniform sampler2D picture;

const float kLine = 46.0 / 255.0;
const float kMask = 0.6;
const int kDash = 3;

bool dashOn(int k) { return ((k / kDash) % 2) == 0; }

// A 32-bit integer hash (lowbias32): the same pixel, the same value, every frame (no shimmer).
uint hash32(uint x) {
    x ^= x >> 16; x *= 0x7feb352du;
    x ^= x >> 15; x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

float toSrgb(float x) { x = clamp(x, 0.0, 1.0); return x > 0.0031308 ? 1.055 * pow(x, 1.0 / 2.4) - 0.055 : 12.92 * x; }
float fromSrgb(float c) { c = clamp(c, 0.0, 1.0); return c > 0.04045 ? pow((c + 0.055) / 1.055, 2.4) : c / 12.92; }

// Triangular noise in -1..+1 at device pixel (px, py).
float tpdf(int px, int py) {
    uint k = uint(px) * 0x9E3779B1u ^ uint(py) * 0x85EBCA77u;
    float a = float(hash32(k) >> 8) / 16777216.0;
    float b = float(hash32(k ^ 0x68E31DA4u) >> 8) / 16777216.0;
    return a + b - 1.0;
}

bool onBox(float l, float t, float w, float h, float inset, int px, int py) {
    float x0 = l + inset * w, x1 = l + (1.0 - inset) * w;
    float y0 = t + inset * h, y1 = t + (1.0 - inset) * h;
    int c0 = int(floor(x0)), c1 = int(ceil(x1)) - 1;
    int r0 = int(floor(y0)), r1 = int(ceil(y1)) - 1;
    if ((px == c0 || px == c1) && py >= r0 && py <= r1) return dashOn(py - r0);
    if ((py == r0 || py == r1) && px >= c0 && px <= c1) return dashOn(px - c0);
    return false;
}

void main() {
    vec3 c = texture(picture, v_uv).rgb;
    float l = rect.x, t = rect.y, w = rect.z - rect.x, h = rect.w - rect.y;
    int px = int(floor(gl_FragCoord.x));
    int py = int(floor(window.z > 0.5 ? window.y - gl_FragCoord.y : gl_FragCoord.y));
    float mask = 0.0, line = 0.0;
    if (guides.w > 0.0) {
        float cx = float(px) + 0.5, cy = float(py) + 0.5;
        if (guides.w > w / h) {
            float mh = w / guides.w, top = t + (h - mh) / 2.0;
            if (cy < top || cy >= top + mh) mask = kMask;
        } else {
            float mw = h * guides.w, left = l + (w - mw) / 2.0;
            if (cx < left || cx >= left + mw) mask = kMask;
        }
    }
    bool on = (guides.x > 0.5 && onBox(l, t, w, h, 0.05, px, py)) || (guides.y > 0.5 && onBox(l, t, w, h, 0.10, px, py));
    if (guides.z > 0.5) {
        int cc = int(floor(l + w / 2.0)), cr = int(floor(t + h / 2.0));
        int arm = max(8, int(floor(0.02 * min(w, h))));
        if ((px == cc && abs(py - cr) <= arm) || (py == cr && abs(px - cc) <= arm)) on = true;
    }
    if (on) line = kLine;
    c = c * (1.0 - mask);
    c = c * (1.0 - line) + vec3(window.w) * line;
    if (dither.x > 0.0 && dither.y > 0.5) {
        // A float swapchain (scRGB, 1.0 = SDR white): Windows rounds it to 8-bit sRGB on an SDR display (and to
        // 10 bits in HDR), so the dither is one 8-bit sRGB code, applied in sRGB and brought back to light.
        // Values above SDR white are left as they are (they clip on SDR; in HDR they are not 8-bit steps).
        float n = tpdf(px, py) * dither.x;
        vec3 d = vec3(fromSrgb(toSrgb(c.r) + n), fromSrgb(toSrgb(c.g) + n), fromSrgb(toSrgb(c.b) + n));
        c = mix(d, c, step(vec3(1.0), c));
    } else if (dither.x > 0.0) {
        c = max(c + vec3(tpdf(px, py) * dither.x), vec3(0.0));
    }
    frag = vec4(c, 1.0);
}
