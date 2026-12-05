#version 440
// Screen-space reflections (v4/postfx-v4.md R4P§2) [I tracing]: for each
// REFLECTIVE pixel of the geometry pre-pass rays — the mirror direction, on
// rough surfaces MIN_RAYS … MAX_RAYS of them (by the roughness) about half
// vectors drawn from the GGX lobe of the ray roughness (ROUGHNESS ×
// ROUGHNESS_SCALE), averaged — are marched through the pre-pass
// depth in screen space (perspective-correct, at most MAX_ITERATIONS steps);
// where it first lies behind the depth a binary refinement finds the entry
// point, a hit when the ray lies behind the surface there by less than the
// thickness, entered from just in front of the same surface, on a face turned
// towards the ray. The hit radiance is the previous frame's colour at the hit
// reprojected into that frame, from a mip level that widens with the lobe's
// cone. Weight: screen-border fade (VIGNETTE), linear distance fade,
// roughness fade towards MAX_ROUGHNESS. Output: radiance × weight (rgb), the
// denoise radius in pre-pass pixels (a) for ssrblur.frag; the lighting adds
// STRENGTH × rgb (scene.frag). The weight alone goes to a second target, which
// the denoise averages like the radiance and leaves in the reflection's alpha:
// an Invisible catcher (plugins/im.md PIM§6.3) uses it as its coverage.
// Without a denoise (params3.z) the weight is written to the alpha directly.

layout(location = 0) out vec4 fragColor;
layout(location = 1) out vec4 fragWeight;

layout(std140, binding = 0) uniform Ssr {
    mat4 proj;     // view → clip, clip-space corrected
    mat4 reproj;   // view → the previous frame's clip, clip-space corrected
    vec4 size;     // xy pre-pass size, zw this target's size
    vec4 params;   // x VIGNETTE, y FADE_DISTANCE, z MAX_THICKNESS, w MAX_ITERATIONS
    vec4 params2;  // x ROUGHNESS_SCALE, y MAX_ROUGHNESS, z blur scale, w history mip levels
    vec4 params3;  // x 1 with a history, y BRDF_BIAS, z 1 without a denoise (alpha: the weight), w the frame's noise seed
    vec4 params4;  // x MIN_RAYS, y MAX_RAYS
} s;

layout(binding = 1) uniform sampler2D normalDepth;
layout(binding = 2) uniform sampler2D material;
layout(binding = 3) uniform sampler2D history;
layout(binding = 4) uniform sampler2D depthTex; // the view depth alone (R32F): the march's reads

// The slope of the linear distance fade over FADE_DISTANCE, fitted to the
// panel reflection of ssaossr_ssr_refl / diel (−3.4 % at ≈ 280 units) [I].
const float DistanceFade = 0.6;
// MAX_THICKNESS × this is the depth a hit may lie behind the surface: with the
// full 30 units the rays passing under the sphere of ssaossr_ssr_* hit its
// lower silhouette, the reference shows the gap of a true mirror image [I].
const float ThicknessScale = 0.1;

// The view-space position at uv with view depth d (as ssao.frag).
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

// The denoise radius (pre-pass pixels): the cone of the lobe over the hit
// distance, at least MinDenoise where the rays are drawn from a lobe (their
// per-pixel noise) [I].
const float MinDenoise = 6.0;
float denoiseRadius(float alpha, float distPx)
{
    float cone = s.params2.z * alpha * distPx;
    return alpha > 1e-3 ? max(cone, MinDenoise) : cone;
}

// A pixel without a hit: no radiance, the denoise radius (or weight 0).
vec4 miss(float cone) { return vec4(0.0, 0.0, 0.0, s.params3.z > 0.5 ? 0.0 : cone); }

// One ray from P along R. Returns 0: nothing to march, 1: a miss (missCone), 2: a hit
// (radiance × weight, the coverage, the hit's distance on screen in pixels).
int trace(vec3 P, vec3 R, float depth0, float rr, float wRough, bool ortho, vec2 full,
          out vec3 rad, out float cover, out float distPx, out float missCone)
{
    rad = vec3(0.0);
    cover = 0.0;
    distPx = 0.0;
    missCone = 0.0;
    // The ray's end: FADE_DISTANCE, kept in front of the camera.
    float len = max(s.params.y, 1.0);
    if (!ortho && R.z > 0.0)
        len = min(len, 0.98 * depth0 / R.z);
    vec3 E = P + R * len;
    vec4 c0 = s.proj * vec4(P, 1.0), c1 = s.proj * vec4(E, 1.0);
    vec2 s0 = (c0.xy / c0.w * 0.5 + 0.5) * full, s1 = (c1.xy / c1.w * 0.5 + 0.5) * full;
    float k0 = 1.0 / c0.w, k1 = 1.0 / c1.w;
    // Clip the segment to the screen.
    float tEnd = 1.0;
    vec2 dS = s1 - s0;
    for (int a = 0; a < 2; ++a) {
        if (s1[a] > full[a])
            tEnd = min(tEnd, (full[a] - s0[a]) / dS[a]);
        if (s1[a] < 0.0)
            tEnd = min(tEnd, -s0[a] / dS[a]);
    }
    float pixels = length(dS) * tEnd;
    if (pixels < 2.0)
        return 0;
    // The blur radius of a miss (the denoise spreads the neighbouring hits over it).
    missCone = denoiseRadius(rr * rr, min(pixels, 0.25 * full.y));
    int steps = int(clamp(min(s.params.w, pixels), 1.0, 256.0));
    float dt = tEnd / float(steps);
    float t0 = min(1.5 / length(dS), dt); // off the start texel
    float thickness = s.params.z * ThicknessScale;
    float prevT = 0.0, prevFree = 0.0, hitT = -1.0;
    bool prevBehind = false;
    for (int i = 0; i < steps; ++i) {
        float t = t0 + float(i) * dt;
        if (t > tEnd)
            break;
        vec2 sp = mix(s0, s1, t);
        float rayDepth = mix(-P.z * k0, -E.z * k1, t) / mix(k0, k1, t);
        float sceneDepth = texelFetch(depthTex, ivec2(sp), 0).r;
        bool behind = sceneDepth > 0.0 && rayDepth > sceneDepth;
        if (behind && !prevBehind) {
            // Behind a surface: the entry point between the last free step and
            // this one (binary refinement). A hit when the ray lies behind the
            // surface there by less than MAX_THICKNESS and, just before, in
            // front of the same surface by as little: a ray that passed under
            // an object and enters its silhouette from behind (the free side
            // a farther surface or the background) is no hit. A ray still
            // behind a surface from the step before is not refined again [I].
            float lo = prevT, hi = t, gap = rayDepth - sceneDepth;
            float freeGap = prevFree;
            for (int j = 0; j < 7; ++j) {
                float m = 0.5 * (lo + hi);
                vec2 mp = mix(s0, s1, m);
                float md = mix(-P.z * k0, -E.z * k1, m) / mix(k0, k1, m);
                float sd = texelFetch(depthTex, ivec2(mp), 0).r;
                if (sd > 0.0 && md > sd) {
                    hi = m;
                    gap = md - sd;
                } else {
                    lo = m;
                    freeGap = sd > 0.0 ? sd - md : 1e30;
                }
            }
            if (gap < thickness && freeGap < thickness) {
                hitT = hi;
                break;
            }
        }
        // in front of the surface here by prevFree; behind one or over the background: no entry from here
        prevFree = sceneDepth > 0.0 && !behind ? sceneDepth - rayDepth : 1e30;
        prevBehind = behind;
        prevT = t;
    }
    if (hitT < 0.0)
        return 1;
    vec2 hs = mix(s0, s1, hitT);
    ivec2 ht = clamp(ivec2(hs), ivec2(0), ivec2(full) - 1);
    vec4 hnd = texelFetch(normalDepth, ht, 0);
    if (dot(normalize(hnd.xyz), R) > 0.2) // the back of a surface
        return 1;
    vec3 H = viewPos((vec2(ht) + 0.5) / full, hnd.w);
    // The hit in the previous frame.
    vec4 pc = s.reproj * vec4(H, 1.0);
    if (pc.w <= 0.0)
        return 1;
    vec2 puv = pc.xy / pc.w * 0.5 + 0.5;
    if (any(lessThan(puv, vec2(0.0))) || any(greaterThan(puv, vec2(1.0))))
        return 1;
    // Weight: the screen border (VIGNETTE), the distance, the roughness.
    vec2 hu = (vec2(ht) + 0.5) / full;
    float border = min(min(hu.x, 1.0 - hu.x), min(hu.y, 1.0 - hu.y));
    float w = wRough;
    if (s.params.x > 0.0)
        w *= clamp(border / (0.2 * s.params.x), 0.0, 1.0);
    float dist = length(H - P);
    w *= clamp(1.0 - DistanceFade * dist / s.params.y, 0.0, 1.0);
    // The blur: the GGX lobe's cone (α = rr²) over the hit distance in pixels.
    distPx = length(hs - s0);
    float conePx = s.params2.z * rr * rr * distPx;
    vec4 radiance;
    if (conePx < 1.0) {
        radiance = textureLod(history, puv, 0.0);
    } else {
        // The mip level a quarter of the cone wide (the ray's own spread);
        // the denoise (ssrblur.frag) averages the neighbouring rays.
        float lod = clamp(log2(conePx) - 2.0, 0.0, s.params2.w - 1.0);
        radiance = textureLod(history, puv, lod);
    }
    // The frame is premultiplied: a faded surface already gave less radiance, and it covers less.
    rad = radiance.rgb * w;
    cover = w * radiance.a;
    return 2;
}

// The rays of a rough pixel: more than this costs more than the accumulation
// over the frames gains [I]. At most FrameRays of them are traced in one frame,
// the rest in the following frames (the accumulation averages them).
const int RayCap = 8, FrameRays = 2;

void main()
{
    fragColor = vec4(0.0);
    fragWeight = vec4(0.0);
    if (s.params3.x < 0.5)
        return;
    vec2 full = s.size.xy;
    ivec2 tc = min(ivec2(gl_FragCoord.xy * full / s.size.zw), ivec2(full) - 1);
    vec4 nd = texelFetch(normalDepth, tc, 0);
    vec4 mat = texelFetch(material, tc, 0);
    if (nd.w <= 0.0 || mat.g < 0.5)
        return;
    float rr = mat.r * s.params2.x; // the ray roughness
    float wRough = 1.0 - smoothstep(0.75 * s.params2.y, s.params2.y, rr);
    if (wRough <= 0.0)
        return;
    vec2 uv = (vec2(tc) + 0.5) / full;
    vec3 P = viewPos(uv, nd.w);
    vec3 N = normalize(nd.xyz);
    bool ortho = abs(s.proj[2][3]) < 0.5;
    vec3 V = ortho ? vec3(0.0, 0.0, 1.0) : normalize(-P);
    vec3 mirror = reflect(-V, N);
    float alpha = rr * rr;
    uvec2 px = uvec2(gl_FragCoord.xy);
    // A mirror: one ray. A rough surface: MIN_RAYS … MAX_RAYS by the roughness
    // (R4P§2), each about a half vector drawn from the GGX lobe (α = rr²), the
    // lobe's tail cut by BRDF_BIAS. The rays are the points of a lattice in the
    // lobe's square, shifted by a white noise per pixel reseeded every cycle of
    // frames (params3.w); one frame traces every cycle-th of them, so a cycle
    // covers the whole set. The accumulation (ssrtemporal.frag) and the
    // denoise (ssrblur.frag) average what is left of the noise.
    int count = 1, cycle = 1;
    if (alpha > 1e-4)
        count = clamp(int(round(mix(s.params4.x, s.params4.y, clamp(rr / s.params2.y, 0.0, 1.0)))), 1, RayCap);
    cycle = (count + FrameRays - 1) / FrameRays;
    uint frame = uint(s.params3.w);
    int phase = int(frame % uint(cycle));
    int rays = (count - phase + cycle - 1) / cycle; // this frame's: phase, phase + cycle, …
    vec2 shift = vec2(0.0);
    if (alpha > 1e-4) {
        uint h = px.x * 1973u + px.y * 9277u + (frame / uint(cycle)) * 26699u;
        h = (h ^ 61u) ^ (h >> 16); h *= 9u; h ^= h >> 4; h *= 0x27d4eb2du; h ^= h >> 15;
        uint h2 = h * 747796405u + 2891336453u;
        h2 = ((h2 >> ((h2 >> 28) + 4u)) ^ h2) * 277803737u; h2 ^= h2 >> 22;
        shift = vec2(float(h >> 8), float(h2 >> 8)) * (1.0 / 16777216.0);
    }
    vec3 helper = abs(N.z) < 0.999 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
    vec3 T = normalize(cross(helper, N)), B = cross(N, T);
    vec3 sum = vec3(0.0);
    float coverSum = 0.0, distSum = 0.0, cone = 0.0;
    int hits = 0, marched = 0;
    for (int r = 0; r < rays; ++r) {
        vec3 R = mirror;
        if (alpha > 1e-4) {
            float k = float(phase + r * cycle);
            vec2 u = fract(vec2((k + 0.5) / float(count), k * 0.618034) + shift);
            u.y *= 1.0 - clamp(s.params3.y, 0.0, 0.99);
            float phi = 6.2831853 * u.x;
            float cosT = sqrt((1.0 - u.y) / (1.0 + (alpha * alpha - 1.0) * u.y));
            float sinT = sqrt(max(1.0 - cosT * cosT, 0.0));
            vec3 Hv = normalize(T * (sinT * cos(phi)) + B * (sinT * sin(phi)) + N * cosT);
            vec3 Rs = reflect(-V, Hv);
            if (dot(Rs, N) > 0.0)
                R = Rs;
        }
        vec3 rad;
        float cover, distPx, missCone;
        int res = trace(P, R, nd.w, rr, wRough, ortho, full, rad, cover, distPx, missCone);
        if (res == 0)
            continue;
        ++marched;
        cone = max(cone, missCone);
        if (res == 2) {
            sum += rad;
            coverSum += cover;
            distSum += distPx;
            ++hits;
        }
    }
    if (marched == 0)
        return;
    if (hits == 0) {
        fragColor = miss(cone);
        return;
    }
    float n = float(rays);
    fragColor = vec4(sum / n, s.params3.z > 0.5 ? coverSum / n : denoiseRadius(alpha, distSum / float(hits)));
    fragWeight = vec4(coverSum / n);
}
