#version 440
// SSAO (v4/postfx-v4.md R4P§1) [I kernel]: a normal-oriented hemisphere of
// SAMPLES points of radius RANGE (world units) around the view-space position
// of each pixel of the geometry pre-pass, projected back to the screen; a
// point is occluded where the pre-pass depth there lies in front of it. An
// occluder must also rise above the pixel's tangent plane; it counts with
// exp(−CULLING · d / D), d its distance from the pixel in world units, D a
// fixed scale. ao = (1 − strength · occlusion / SAMPLES)^FACTOR. Drawn
// at half resolution; addresses texels by gl_FragCoord (the pre-pass and this
// target share the framebuffer orientation).
// Two layers (R4P§1.1): r the AO of the opaque surface, g that of the nearest
// semi-transparent surface in front of it; occluders of that layer count
// with their alpha.

layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform Ssao {
    mat4 proj;    // view → clip, clip-space corrected
    vec4 size;    // xy pre-pass size, zw this target's size
    vec4 params;  // x RANGE, y CULLING, z FACTOR, w SAMPLES
    vec4 params2; // x occlusion strength, y depth / height bias (× RANGE), z culling distance scale D, w 1: a semi-transparent layer
} s;

layout(binding = 1) uniform sampler2D normalDepth;
layout(binding = 2) uniform sampler2D layerT; // the semi-transparent layer (normal, depth)
layout(binding = 3) uniform sampler2D alphaT; // its alpha (r)

const float AngleBias = 0.2; // sine of the smallest elevation of an occluder above the tangent plane [I]

// The view-space position at uv (the target's [0, 1]², the corrected NDC
// convention) with view depth d: rows x and y of the projection solved for x, y.
vec3 viewPos(vec2 uv, float d)
{
    vec2 ndc = uv * 2.0 - 1.0;
    float z = -d;
    mat4 M = s.proj;
    float a00 = M[0][0] - ndc.x * M[0][3], a01 = M[1][0] - ndc.x * M[1][3];
    float a10 = M[0][1] - ndc.y * M[0][3], a11 = M[1][1] - ndc.y * M[1][3];
    float b0 = ndc.x * (M[2][3] * z + M[3][3]) - M[2][0] * z - M[3][0];
    float b1 = ndc.y * (M[2][3] * z + M[3][3]) - M[2][1] * z - M[3][1];
    float det = a00 * a11 - a01 * a10;
    return vec3((b0 * a11 - a01 * b1) / det, (a00 * b1 - b0 * a10) / det, z);
}

// The occlusion term of one occluder texel st (depth zs) for the sample S around P.
float occluder(vec3 P, vec3 N, vec3 S, ivec2 st, float zs)
{
    if (zs <= 0.0 || zs >= -S.z - s.params2.y * s.params.x)
        return 0.0;
    // The occluder must rise above P's tangent plane (no self-occlusion of
    // curved or faceted surfaces, none at grazing angles).
    vec3 O = viewPos((vec2(st) + 0.5) / s.size.xy, zs) - P;
    if (dot(N, O) <= max(AngleBias * length(O), s.params2.y * s.params.x)) // also P's own texel, depth noise
        return 0.0;
    return exp(-s.params.y * length(O) / s.params2.z);
}

// The ambient occlusion of the surface point (view position P, normal N).
float ambientOcclusion(vec3 P, vec3 N, bool layer)
{
    ivec2 full = ivec2(s.size.xy);
    // A per-pixel rotation of the sample set (interleaved gradient noise), removed by the blur.
    float angle = 6.2831853 * fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    vec3 helper = abs(N.z) < 0.999 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
    vec3 T0 = normalize(cross(helper, N)), B0 = cross(N, T0);
    vec3 T = T0 * cos(angle) + B0 * sin(angle), B = cross(N, T);
    float range = s.params.x;
    int n = int(s.params.w + 0.5);
    float occ = 0.0;
    for (int i = 0; i < n; ++i) {
        // Cosine-weighted directions on a golden-angle spiral; lengths denser near P.
        float t = (float(i) + 0.5) / float(n);
        float phi = float(i) * 2.39996323;
        float r = sqrt(t);
        vec3 h = vec3(r * cos(phi), r * sin(phi), sqrt(1.0 - t));
        float l = fract(float(i) * 0.618034 + 0.31);
        l = mix(0.1, 1.0, l * l);
        vec3 S = P + (T * h.x + B * h.y + N * h.z) * (range * l);
        vec4 c = s.proj * vec4(S, 1.0);
        if (c.w <= 0.0)
            continue;
        vec2 su = c.xy / c.w * 0.5 + 0.5;
        if (any(lessThan(su, vec2(0.0))) || any(greaterThan(su, vec2(1.0))))
            continue;
        ivec2 st = min(ivec2(su * s.size.xy), full - 1);
        float o = occluder(P, N, S, st, texelFetch(normalDepth, st, 0).w);
        if (layer) // semi-transparent occluders occlude by their alpha
            o = max(o, texelFetch(alphaT, st, 0).r * occluder(P, N, S, st, texelFetch(layerT, st, 0).w));
        occ += o;
    }
    float ao = clamp(1.0 - s.params2.x * occ / float(max(n, 1)), 0.0, 1.0);
    return pow(ao, s.params.z);
}

void main()
{
    // The pre-pass texel under this pixel, and positions at texel centres
    // (exact geometry: no half-texel slope errors at grazing angles).
    ivec2 full = ivec2(s.size.xy);
    ivec2 tc = min(ivec2(gl_FragCoord.xy * s.size.xy / s.size.zw), full - 1);
    vec2 uv = (vec2(tc) + 0.5) / s.size.xy;
    bool layer = s.params2.w > 0.5;
    vec4 nd = texelFetch(normalDepth, tc, 0);
    float aoO = nd.w > 0.0 ? ambientOcclusion(viewPos(uv, nd.w), normalize(nd.xyz), layer) : 1.0;
    float aoT = aoO;
    if (layer) {
        vec4 ndT = texelFetch(layerT, tc, 0);
        if (ndT.w > 0.0)
            aoT = ambientOcclusion(viewPos(uv, ndT.w), normalize(ndT.xyz), true);
    }
    fragColor = vec4(aoO, aoT, 1.0, 1.0);
}
