#version 440
// The TRIANGLE resolve of the multisampled V4 colour (render/v4/r2h.md
// R4H§7 [D]): a tent of radius one pixel over every sample of the 3 × 3
// neighbourhood, weights normalised. Sample positions: the standard
// multisample patterns (D3D / Vulkan standard sample locations) [I].

layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform Resolve {
    vec4 size; // xy frame size, z sample count
} u;

layout(binding = 1) uniform sampler2DMS src;

// Offsets from the pixel centre in 1/16 pixel.
const vec2 P2[2] = vec2[2](vec2(4, 4), vec2(-4, -4));
const vec2 P4[4] = vec2[4](vec2(-2, -6), vec2(6, -2), vec2(-6, 2), vec2(2, 6));
const vec2 P8[8] = vec2[8](vec2(1, -3), vec2(-1, 3), vec2(5, 1), vec2(-3, -5), vec2(-5, 5), vec2(-7, -1), vec2(3, 7), vec2(7, -7));
const vec2 P16[16] = vec2[16](vec2(1, 1), vec2(-1, -3), vec2(-3, 2), vec2(4, -1), vec2(-5, -2), vec2(2, 5), vec2(5, 3), vec2(3, -5),
                              vec2(-2, 6), vec2(0, -7), vec2(-4, -6), vec2(-6, 4), vec2(-8, 0), vec2(7, -4), vec2(6, 7), vec2(-7, -8));

vec2 samplePos(int n, int i)
{
    if (n == 2)
        return P2[i] / 16.0;
    if (n == 4)
        return P4[i] / 16.0;
    if (n == 8)
        return P8[i] / 16.0;
    if (n == 16)
        return P16[i] / 16.0;
    return vec2(0.0);
}

void main()
{
    ivec2 p = ivec2(gl_FragCoord.xy);
    ivec2 last = ivec2(u.size.xy) - 1;
    int n = int(u.size.z + 0.5);
    vec4 sum = vec4(0.0);
    float wsum = 0.0;
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            ivec2 q = clamp(p + ivec2(dx, dy), ivec2(0), last);
            for (int i = 0; i < n; ++i) {
                vec2 d = vec2(dx, dy) + samplePos(n, i);
                float w = max(1.0 - abs(d.x), 0.0) * max(1.0 - abs(d.y), 0.0);
                if (w > 0.0) {
                    sum += w * texelFetch(src, q, i);
                    wsum += w;
                }
            }
        }
    }
    fragColor = wsum > 0.0 ? sum / wsum : texelFetch(src, p, 0);
}
