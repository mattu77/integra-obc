#version 440
// Temporal anti-aliasing (render/v4/r2h.md R4H§7 [I], Karis 2014): the
// history clipped towards the AABB of the current 3 × 3 neighbourhood in
// YCoCg (its half extents scaled by CLIP_BOX_SCALE / 100), then
// out = mix(history, current, CONTRIBUTION / 100). Without a history the
// current frame passes through.

layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform Taa {
    vec4 size;   // xy frame size
    vec4 params; // x contribution (0…1), y clip box scale, z 1 with a history
} u;

layout(binding = 1) uniform sampler2D current;
layout(binding = 2) uniform sampler2D history;

vec4 toYCoCg(vec4 c)
{
    return vec4(0.25 * c.r + 0.5 * c.g + 0.25 * c.b, 0.5 * c.r - 0.5 * c.b, -0.25 * c.r + 0.5 * c.g - 0.25 * c.b, c.a);
}

vec4 fromYCoCg(vec4 c)
{
    return vec4(c.x + c.y - c.z, c.x + c.z, c.x - c.y - c.z, c.a);
}

void main()
{
    ivec2 p = ivec2(gl_FragCoord.xy);
    ivec2 last = ivec2(u.size.xy) - 1;
    vec4 cur = texelFetch(current, p, 0);
    if (u.params.z < 0.5) {
        fragColor = cur;
        return;
    }
    vec4 lo = vec4(1e30), hi = vec4(-1e30);
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx) {
            vec4 c = toYCoCg(texelFetch(current, clamp(p + ivec2(dx, dy), ivec2(0), last), 0));
            lo = min(lo, c);
            hi = max(hi, c);
        }
    vec4 centre = 0.5 * (hi + lo);
    vec4 extent = 0.5 * (hi - lo) * u.params.y + vec4(1e-6);
    vec4 h = toYCoCg(texelFetch(history, p, 0));
    // Clip the history towards the box centre (the segment centre → h leaves the box at t).
    vec4 v = h - centre;
    vec4 r = abs(v) / extent;
    float m = max(max(r.x, r.y), max(r.z, r.w));
    if (m > 1.0)
        h = centre + v / m;
    fragColor = mix(fromYCoCg(h), cur, u.params.x);
}
