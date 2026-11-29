#version 440
// The SSR frame-to-frame accumulation (v4/postfx-v4.md R4P§2, MAX_HISTORY) [I]:
// the traced reflection of this frame (ssr.frag: radiance × weight and the
// denoise radius; the weight) blended with the accumulated one of the previous
// frame at the surface's position there. The ray noise changes every frame, so
// the blend averages it out. No history where the surface was off screen or at
// another depth in the previous frame (perspective views; the accumulated
// weight target keeps the view depth in g).

layout(location = 0) out vec4 fragColor;
layout(location = 1) out vec4 fragWeight;

layout(std140, binding = 0) uniform Temporal {
    mat4 proj;    // view → clip, clip-space corrected
    mat4 reproj;  // view → the previous frame's clip, clip-space corrected
    vec4 size;    // xy pre-pass size, zw this target's size
    vec4 params;  // x this frame's share, y 1 with an accumulated history
} t;

layout(binding = 1) uniform sampler2D cur;
layout(binding = 2) uniform sampler2D curWeight;
layout(binding = 3) uniform sampler2D acc;
layout(binding = 4) uniform sampler2D accWeight;
layout(binding = 5) uniform sampler2D normalDepth;

vec3 viewPos(vec2 uv, float d)
{
    vec2 ndc = uv * 2.0 - 1.0;
    float z = -d;
    mat4 M = t.proj;
    float a00 = M[0][0] - ndc.x * M[0][3], a01 = M[1][0] - ndc.x * M[1][3];
    float a10 = M[0][1] - ndc.y * M[0][3], a11 = M[1][1] - ndc.y * M[1][3];
    float b0 = ndc.x * (M[2][3] * z + M[3][3]) - M[2][0] * z - M[3][0];
    float b1 = ndc.y * (M[2][3] * z + M[3][3]) - M[2][1] * z - M[3][1];
    float det = a00 * a11 - a01 * a10;
    return vec3((b0 * a11 - a01 * b1) / det, (a00 * b1 - b0 * a10) / det, z);
}

void main()
{
    ivec2 tc = ivec2(gl_FragCoord.xy);
    vec4 c = texelFetch(cur, tc, 0);
    float w = texelFetch(curWeight, tc, 0).r;
    vec2 full = t.size.xy;
    ivec2 ft = min(ivec2(gl_FragCoord.xy * full / t.size.zw), ivec2(full) - 1);
    float depth = texelFetch(normalDepth, ft, 0).w;
    fragColor = c;
    fragWeight = vec4(w, depth, 0.0, 0.0);
    if (t.params.y < 0.5 || depth <= 0.0)
        return;
    vec3 P = viewPos((vec2(ft) + 0.5) / full, depth);
    vec4 pc = t.reproj * vec4(P, 1.0);
    if (pc.w <= 0.0)
        return;
    vec2 puv = pc.xy / pc.w * 0.5 + 0.5;
    if (any(lessThan(puv, vec2(0.0))) || any(greaterThan(puv, vec2(1.0))))
        return;
    vec4 hw = texture(accWeight, puv);
    bool ortho = abs(t.proj[2][3]) < 0.5;
    if (!ortho && abs(hw.g - pc.w) > 0.1 * pc.w)
        return;
    vec4 h = texture(acc, puv);
    fragColor = mix(h, c, t.params.x);
    fragWeight.r = mix(hw.r, w, t.params.x);
}
