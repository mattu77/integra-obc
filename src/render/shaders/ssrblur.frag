#version 440
// The SSR denoise (v4/postfx-v4.md R4P§2, DENOISE) [I]: one direction of a
// separable Gaussian over the reflection, σ half the pixel's own blur radius
// (ssr.frag alpha: the cone of the ray roughness over the hit distance), only
// over REFLECTIVE pixels of a similar depth. Misses (radiance 0) take part, so
// the edges of a rough reflection soften like the inside. The SSR weight (the
// second target) is averaged alike; the last pass (dir.w) leaves it in the
// reflection's alpha (the Invisible catcher's coverage, plugins/im.md PIM§6.3).

layout(location = 0) out vec4 fragColor;
layout(location = 1) out vec4 fragWeight;

layout(std140, binding = 0) uniform Blur {
    vec4 dir;    // xy the direction (one axis), z DENOISE_STRENGTH / 3, w 1 in the last pass
    vec4 size;   // xy pre-pass size, zw this target's size
} b;

layout(binding = 1) uniform sampler2D src;
layout(binding = 2) uniform sampler2D material;
layout(binding = 3) uniform sampler2D normalDepth;
layout(binding = 4) uniform sampler2D srcWeight;

// The radius across and along the view (× 1 / N·V), fitted to ssaossr_ssr_r05 / r07 [I].
const float Across = 0.5, AlongView = 0.5;

void main()
{
    ivec2 tc = ivec2(gl_FragCoord.xy);
    vec4 c = texelFetch(src, tc, 0);
    float w0 = texelFetch(srcWeight, tc, 0).r;
    fragWeight = vec4(w0);
    vec2 scale = b.size.xy / b.size.zw; // pre-pass pixels per target pixel
    float radius = c.a / scale.x * b.dir.z;
    if (b.dir.w > 0.5)
        c.a = w0; // the last pass: the weight replaces the radius
    if (radius < 0.75) {
        fragColor = c;
        return;
    }
    ivec2 fullMax = ivec2(b.size.xy) - 1;
    ivec2 outMax = ivec2(b.size.zw) - 1;
    vec4 nd0 = texelFetch(normalDepth, min(ivec2(vec2(tc) * scale), fullMax), 0);
    float d0 = nd0.w;
    // The glossy lobe seen on a surface stretches along the screen's vertical
    // by 1 / N·V (V ≈ the view axis) [I].
    radius *= b.dir.y > 0.5 ? AlongView / clamp(abs(nd0.z), 0.25, 1.0) : Across;
    if (radius < 0.75) {
        fragColor = c;
        return;
    }
    const int N = 10;
    float stepPx = max(1.0, radius / float(N));
    float sigma = 0.5 * radius;
    vec3 sum = vec3(0.0);
    float wsum = 0.0, wSum = 0.0;
    for (int k = -N; k <= N; ++k) {
        float o = float(k) * stepPx;
        ivec2 p = clamp(tc + ivec2(round(b.dir.xy * o)), ivec2(0), outMax);
        ivec2 fp = min(ivec2(vec2(p) * scale), fullMax);
        if (texelFetch(material, fp, 0).g < 0.5)
            continue;
        float d = texelFetch(normalDepth, fp, 0).w;
        float w = exp(-0.5 * o * o / (sigma * sigma)) * (abs(d - d0) < 0.1 * d0 ? 1.0 : 0.0);
        sum += texelFetch(src, p, 0).rgb * w;
        wsum += w;
        wSum += texelFetch(srcWeight, p, 0).r * w;
    }
    float wOut = wsum > 0.0 ? wSum / wsum : w0;
    fragWeight = vec4(wOut);
    fragColor = vec4(wsum > 0.0 ? sum / wsum : c.rgb, b.dir.w > 0.5 ? wOut : c.a);
}
