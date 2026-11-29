#version 440
// The SSAO blur (v4/postfx-v4.md R4P§1, BLUR_KERNEL) [I]: one separable
// Gaussian direction over `radius` texels of the half-resolution AO,
// weighted down across depth discontinuities of the pre-pass so the darkening
// does not bleed onto distant surfaces.

layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform Blur {
    vec4 dir;    // xy texel step in uv, z radius (texels), w σ
    vec4 params; // x depth tolerance (view units, relative to the depth), y size of this target (x), z (y), w 1: blur g on the semi-transparent layer
} b;

layout(binding = 1) uniform sampler2D aoTex;
layout(binding = 2) uniform sampler2D normalDepth;
layout(binding = 3) uniform sampler2D layerT; // the semi-transparent layer (R4P§1.1): its edges for g

// Edge-aware Gaussian of channel c (0 r, 1 g) along dir with the depths of `layer`.
float blur(int c, bool useT)
{
    vec2 uv = gl_FragCoord.xy / b.params.yz;
    float d0 = useT ? textureLod(layerT, uv, 0.0).w : textureLod(normalDepth, uv, 0.0).w;
    int r = int(b.dir.z + 0.5);
    float sum = 0.0, wsum = 0.0;
    for (int k = -r; k <= r; ++k) {
        vec2 su = uv + b.dir.xy * float(k);
        float w = exp(-float(k * k) / (2.0 * b.dir.w * b.dir.w));
        float d = useT ? textureLod(layerT, su, 0.0).w : textureLod(normalDepth, su, 0.0).w;
        if (d0 > 0.0)
            w *= d > 0.0 ? exp(-abs(d - d0) / (b.params.x * d0)) : 0.0;
        vec4 a = textureLod(aoTex, su, 0.0);
        sum += w * (c == 0 ? a.r : a.g);
        wsum += w;
    }
    return wsum > 0.0 ? sum / wsum : 1.0;
}

void main()
{
    float r = blur(0, false);
    float g = b.params.w > 0.5 ? blur(1, true) : r;
    fragColor = vec4(r, g, 1.0, 1.0);
}
