#version 440
// Depth of field (render/v4/r2h.md R4H§6 [I]): thin-lens circle of
// confusion c(z) = K·|z − P|/z in pixels (K = A·F/(P − F) on the sensor,
// scaled to the frame), zero within the in-focus band ±FOCUS_RANGE/2,
// scaled by COC_SCALE_NEAR / FAR; a gather over a Vogel disc of the pixel's
// own radius where a tap counts when its own CoC reaches the pixel (scatter
// as gather). A pixel at the focus distance is unchanged.

layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform Dof {
    vec4 size;   // xy frame size, z taps, w maximum radius (pixels)
    vec4 params; // x P focus distance, y half in-focus band, z K (pixels), w COC_SCALE_NEAR
    vec4 params2; // x COC_SCALE_FAR
} u;

layout(binding = 1) uniform sampler2D src;
layout(binding = 2) uniform sampler2D normalDepth; // w: view depth (0: empty → infinitely far)

float coc(float z)
{
    if (z <= 0.0) // the background: the far limit of K·|z − P|/z
        return min(u.params.z * u.params2.x, u.size.w);
    float d = abs(z - u.params.x) - u.params.y;
    if (d <= 0.0)
        return 0.0;
    float c = u.params.z * d / z * (z < u.params.x ? u.params.w : u.params2.x);
    return min(c, u.size.w);
}

void main()
{
    ivec2 p = ivec2(gl_FragCoord.xy);
    ivec2 last = ivec2(u.size.xy) - 1;
    vec4 centre = texelFetch(src, p, 0);
    float r = coc(texelFetch(normalDepth, p, 0).w);
    if (r < 0.5) {
        fragColor = centre;
        return;
    }
    int n = int(u.size.z + 0.5);
    vec4 sum = centre;
    float wsum = 1.0;
    const float Golden = 2.39996323;
    for (int i = 0; i < n; ++i) {
        float t = sqrt((float(i) + 0.5) / float(n));
        float a = float(i) * Golden;
        vec2 o = r * t * vec2(cos(a), sin(a));
        ivec2 q = clamp(p + ivec2(floor(o + 0.5)), ivec2(0), last);
        float rq = coc(texelFetch(normalDepth, q, 0).w);
        float w = clamp(rq - length(o) + 1.0, 0.0, 1.0);
        sum += w * texelFetch(src, q, 0);
        wsum += w;
    }
    fragColor = sum / wsum;
}
