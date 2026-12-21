#version 440
// Rec.709 adaptive preview. Match ShadowSmoother::hold_pixels with adaptive_rgb.
// RGB and inferred chroma survive only between consecutive held frames.
layout(location=0) out vec4 held;
layout(location=1) out vec4 state;
layout(location=2) out vec4 codes;
layout(location=3) out vec4 chroma;
layout(std140, binding=0) uniform Hold { vec4 hold; };
layout(binding=1) uniform sampler2D model;
layout(binding=2) uniform sampler2D sdrShadow;
layout(binding=3) uniform sampler2D previous;
layout(binding=4) uniform sampler2D previousCodes;
layout(binding=5) uniform sampler2D previousChroma;

const vec3 l709 = vec3(0.2126, 0.7152, 0.0722);
const vec3 l2020 = vec3(0.2627, 0.6780, 0.0593);
float linear709(float v) {
    v = clamp(v, 0.0, 1.0);
    return v < 0.081 ? v / 4.5 : pow((v + 0.099) / 1.099, 1.0 / 0.45);
}
float largest(vec3 v) { return max(max(v.r, v.g), v.b); }

float signedChange(ivec2 q, float direction) {
    vec3 delta = direction * (texelFetch(sdrShadow, q, 0).rgb - texelFetch(previousCodes, q, 0).rgb);
    return min(delta.r, min(delta.g, delta.b));
}

void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    vec4 m = texelFetch(model, p, 0);
    vec3 s = texelFetch(sdrShadow, p, 0).rgb;
    float peak = largest(s);
    float ys = dot(vec3(linear709(s.r), linear709(s.g), linear709(s.b)), l709);
    float yh = dot(m.rgb, l2020);
    float gain = (yh + 1e-6) / (ys + 1e-4);
    held = m;
    state = vec4(dot(s, l709), peak, gain, yh);
    codes = vec4(s, 1.0);
    chroma = vec4(yh > 1e-6 ? m.rgb / yh : vec3(1.0), 1.0);
    if (hold.y > 0.5 || hold.x <= 0.0) return;

    vec4 prev = texelFetch(previous, p, 0);
    if (min(peak, prev.y) <= 0.02 || yh < 0.0) return;
    bool bright = max(peak, prev.y) >= 0.98;
    vec3 old = texelFetch(previousCodes, p, 0).rgb;
    vec3 low = min(s, old);
    float white = smoothstep(0.95, 0.97, min(min(low.r, low.g), low.b));
    float base = 0.0;
    if (!bright && white < 1.0) {
        float moved = 0.0;
        ivec2 limit = textureSize(model, 0) - 1;
        for (int y = -1; y <= 1; ++y)
            for (int x = -1; x <= 1; ++x) {
                ivec2 q = clamp(p + ivec2(x, y), ivec2(0), limit);
                moved += abs(dot(texelFetch(sdrShadow, q, 0).rgb, l709) - texelFetch(previous, q, 0).x);
            }
        base = 1.0 - smoothstep(1.5, 6.0, moved * (255.0 / 9.0));
    }
    float stable = 0.0;
    float weight = hold.x * base;
    if (bright || white > 0.0) {
        if (yh <= 0.0 || prev.w <= 0.0) return;
        float change = largest(abs(s - old)) * 255.0 - 1.5 * white;
        float jump = abs(log2((yh + 1e-6) / (prev.w + 1e-6)));
        stable = (1.0 - smoothstep(2.5, 6.0, change)) * (1.0 - smoothstep(2.0, 3.0, jump));
        if (!bright) stable *= white;
        weight = hold.x * (stable + (1.0 - white) * base);
        // Same signed 3x3 RGB minimum as ShadowSmoother::hold_pixels.
        if (white > 0.0 && largest(abs(s - old)) * 255.0 > 2.0) {
            float direction = dot(s, l709) >= prev.x ? 1.0 : -1.0;
            ivec2 limit = textureSize(model, 0) - 1;
            // Keep the taps explicit. The nested loop missed partial releases
            // at patch boundaries on both Direct3D backends in the parity probe.
            float commonChange = 1.0;
            commonChange = min(commonChange, signedChange(clamp(p + ivec2(-1, -1), ivec2(0), limit), direction));
            commonChange = min(commonChange, signedChange(clamp(p + ivec2(0, -1), ivec2(0), limit), direction));
            commonChange = min(commonChange, signedChange(clamp(p + ivec2(1, -1), ivec2(0), limit), direction));
            commonChange = min(commonChange, signedChange(clamp(p + ivec2(-1, 0), ivec2(0), limit), direction));
            commonChange = min(commonChange, signedChange(clamp(p + ivec2(0, 0), ivec2(0), limit), direction));
            commonChange = min(commonChange, signedChange(clamp(p + ivec2(1, 0), ivec2(0), limit), direction));
            commonChange = min(commonChange, signedChange(clamp(p + ivec2(-1, 1), ivec2(0), limit), direction));
            commonChange = min(commonChange, signedChange(clamp(p + ivec2(0, 1), ivec2(0), limit), direction));
            commonChange = min(commonChange, signedChange(clamp(p + ivec2(1, 1), ivec2(0), limit), direction));
            float fraction = clamp((commonChange * 255.0 - 2.0) * 4.0, 0.0, 1.0);
            float keep = 1.0 - fraction * fraction * (3.0 - 2.0 * fraction);
            stable *= keep;
            weight *= keep;
        }
    }
    float g = mix(gain, prev.z, weight);
    if (stable > 0.0 && prev.z > 0.0) {
        const float factor = 1.04246576084; // 0.06 stop
        g = mix(g, clamp(g, prev.z / factor, prev.z * factor), stable);
    }
    state.z = g;
    float blend = weight * stable * white;
    if (blend > 0.0) {
        chroma.rgb = mix(chroma.rgb, texelFetch(previousChroma, p, 0).rgb, blend);
        if (yh > 1e-6) held.rgb = chroma.rgb * yh;
    }
    held.rgb *= g / gain;
}
