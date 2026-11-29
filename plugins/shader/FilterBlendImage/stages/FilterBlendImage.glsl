// FilterBlendImage stage (PB2E§5) [D modes, I formulas]: the image (texture 0) sampled at
// uv' = (object uv − position) / scale, blended over the colour with the separable mode
// v[1].x; out.rgb = mix(a, f(a, b), blend · (multiply alpha ? b.a : 1)).
// v[0] = (position x, y, scale x, y) as fractions, v[1] = (mode, blend, multiply alpha, 0).
float obc_soft_light(float a, float b)
{
    float d = a <= 0.25 ? ((16.0 * a - 12.0) * a + 4.0) * a : sqrt(a);
    return b <= 0.5 ? a - (1.0 - 2.0 * b) * a * (1.0 - a) : a + (2.0 * b - 1.0) * (d - a);
}
vec3 obc_blend_mode(vec3 a, vec3 b, int m)
{
    vec3 one = vec3(1.0);
    if (m == 1) return min(a, b);
    if (m == 2) return max(a, b);
    if (m == 3) return a * b;
    if (m == 4) return one - (one - a) * (one - b);
    if (m == 5) return one - min(one, (one - a) / max(b, vec3(1e-5)));
    if (m == 6) return min(one, a / max(one - b, vec3(1e-5)));
    if (m == 7) return mix(2.0 * a * b, one - 2.0 * (one - a) * (one - b), step(0.5, a));
    if (m == 8) return vec3(obc_soft_light(a.r, b.r), obc_soft_light(a.g, b.g), obc_soft_light(a.b, b.b));
    if (m == 9) return mix(2.0 * a * b, one - 2.0 * (one - a) * (one - b), step(0.5, b));
    if (m == 10) return min(one, a + b);
    if (m == 11) return max(vec3(0.0), a - b);
    if (m == 12) return max(vec3(0.0), b - a);
    if (m == 13) return abs(a - b);
    if (m == 14) return one - abs(a - b);
    if (m == 15) return a + b - 2.0 * a * b;
    return b;
}
vec4 obc_stage(ObcStageIn i)
{
    vec4 c = i.color;
    vec2 uv = (i.object_uv - obc_stage_u.v[0].xy) / obc_stage_u.v[0].zw;
    vec4 b = texture(obc_stage_tex0, vec2(uv.x, 1.0 - uv.y));
    vec3 f = obc_blend_mode(c.rgb, b.rgb, int(obc_stage_u.v[1].x + 0.5));
    float k = obc_stage_u.v[1].y * (obc_stage_u.v[1].z > 0.5 ? b.a : 1.0);
    return vec4(clamp(mix(c.rgb, f, k), 0.0, 1.0), c.a);
}
