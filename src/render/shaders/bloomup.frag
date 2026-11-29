#version 440
// Bloom upsample and composite (v4/postfx-v4.md R4P§3, §5) [I]: the base
// texel plus `scale` × a 3 × 3 tent (radius in texels of the lower level) of
// the lower level. Up the bloom chain base is the level's downsample and
// scale 1; the last step adds INTENSITY × the bloom (or the light glares) to
// the frame's HDR colour, whose alpha it keeps (R4§1.1: the light lands in
// alpha-0 pixels too).

layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform Up {
    vec4 size;   // xy lower level size, zw this target's size
    vec4 params; // x scale, y tent radius (lower-level texels), z core weight, w the threshold scale
    vec4 knee;   // x threshold, y knee (the composite's core term)
} u;

layout(binding = 1) uniform sampler2D base;
layout(binding = 2) uniform sampler2D low;

void main()
{
    vec4 b = texelFetch(base, ivec2(gl_FragCoord.xy), 0);
    vec2 uv = gl_FragCoord.xy / u.size.zw;
    vec2 r = u.params.y / u.size.xy;
    vec3 t = texture(low, uv + vec2(-r.x, -r.y)).rgb + 2.0 * texture(low, uv + vec2(0.0, -r.y)).rgb
           + texture(low, uv + vec2(r.x, -r.y)).rgb + 2.0 * texture(low, uv + vec2(-r.x, 0.0)).rgb
           + 4.0 * texture(low, uv).rgb + 2.0 * texture(low, uv + vec2(r.x, 0.0)).rgb
           + texture(low, uv + vec2(-r.x, r.y)).rgb + 2.0 * texture(low, uv + vec2(0.0, r.y)).rgb
           + texture(low, uv + vec2(r.x, r.y)).rgb;
    vec3 core = vec3(0.0);
    if (u.params.z > 0.0) {
        // Level 0 of the bloom: the thresholded frame itself (it lies on the
        // pixels over the threshold, visible through what follows: light glares).
        vec3 c = max(b.rgb, vec3(0.0)) * u.params.w;
        float x = max(c.r, max(c.g, c.b));
        float k = u.knee.y + 1e-5;
        float soft = clamp(x - u.knee.x + k, 0.0, 2.0 * k);
        soft = soft * soft / (4.0 * k);
        core = c * (max(soft, x - u.knee.x) / max(x, 1e-5));
    }
    fragColor = vec4(b.rgb + u.params.x * (t / 16.0 + u.params.z * core), b.a);
}
