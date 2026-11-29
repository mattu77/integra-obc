#version 440
// Bloom and light-glare downsample (v4/postfx-v4.md R4P§3, §5) [I]: the
// 13-tap filter (four 2 × 2 boxes around the centre, the centre box and the
// four edge boxes, weights 1/8, 1/8, 1/16, 1/32) of the next half-resolution
// level. The first level reads the full frame texel by texel and applies the
// threshold with its quadratic soft knee to each texel before filtering.

layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform Down {
    vec4 size;   // xy source size, zw this target's size
    vec4 params; // x 1: prefilter (first level), y threshold, z knee (threshold × soft threshold), w input scale
} u;

layout(binding = 1) uniform sampler2D src;

vec3 prefilter(vec3 c)
{
    float x = max(c.r, max(c.g, c.b));
    float k = u.params.z + 1e-5;
    float soft = clamp(x - u.params.y + k, 0.0, 2.0 * k);
    soft = soft * soft / (4.0 * k);
    return c * (max(soft, x - u.params.y) / max(x, 1e-5));
}

vec3 combine(vec3 a, vec3 b, vec3 c, vec3 d, vec3 e, vec3 f, vec3 g, vec3 h, vec3 i, vec3 j, vec3 k, vec3 l, vec3 m)
{
    // a b c / d e / f g h / i j / k l m (rows top to bottom of the 5 × 5 tap grid)
    return (d + e + i + j) * 0.125 + (a + c + k + m) * 0.03125 + (b + f + h + l) * 0.0625 + g * 0.125;
}

void main()
{
    if (u.params.x > 0.5) {
        // The 6 × 6 source texels under the taps; each tap is a 2 × 2 box at a texel corner.
        ivec2 o = ivec2(gl_FragCoord.xy) * 2 - 2;
        ivec2 mx = ivec2(u.size.xy) - 1;
        vec3 t[36];
        for (int y = 0; y < 6; ++y)
            for (int x = 0; x < 6; ++x)
                t[y * 6 + x] = prefilter(max(texelFetch(src, clamp(o + ivec2(x, y), ivec2(0), mx), 0).rgb, vec3(0.0)) * u.params.w);
        vec3 bx[25];
        for (int y = 0; y < 5; ++y)
            for (int x = 0; x < 5; ++x)
                bx[y * 5 + x] = 0.25 * (t[y * 6 + x] + t[y * 6 + x + 1] + t[y * 6 + x + 6] + t[y * 6 + x + 7]);
        fragColor = vec4(combine(bx[0], bx[2], bx[4], bx[6], bx[8], bx[10], bx[12], bx[14], bx[16], bx[18], bx[20], bx[22],
                                 bx[24]),
                         1.0);
        return;
    }
    vec2 texel = 1.0 / u.size.xy;
    vec2 c = gl_FragCoord.xy * (u.size.xy / u.size.zw) * texel; // the target pixel's centre in source uv
    vec3 a = texture(src, c + vec2(-2.0, -2.0) * texel).rgb;
    vec3 b = texture(src, c + vec2(0.0, -2.0) * texel).rgb;
    vec3 cc = texture(src, c + vec2(2.0, -2.0) * texel).rgb;
    vec3 d = texture(src, c + vec2(-1.0, -1.0) * texel).rgb;
    vec3 e = texture(src, c + vec2(1.0, -1.0) * texel).rgb;
    vec3 f = texture(src, c + vec2(-2.0, 0.0) * texel).rgb;
    vec3 g = texture(src, c).rgb;
    vec3 h = texture(src, c + vec2(2.0, 0.0) * texel).rgb;
    vec3 i = texture(src, c + vec2(-1.0, 1.0) * texel).rgb;
    vec3 j = texture(src, c + vec2(1.0, 1.0) * texel).rgb;
    vec3 k = texture(src, c + vec2(-2.0, 2.0) * texel).rgb;
    vec3 l = texture(src, c + vec2(0.0, 2.0) * texel).rgb;
    vec3 m = texture(src, c + vec2(2.0, 2.0) * texel).rgb;
    fragColor = vec4(combine(a, b, cc, d, e, f, g, h, i, j, k, l, m), 1.0);
}
