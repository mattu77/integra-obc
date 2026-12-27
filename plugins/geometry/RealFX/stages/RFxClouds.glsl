// RFxClouds stage (specs/plugins/particles.md PRT§1.5, look [I], PRT-Q15): a plume texture that changes
// per particle over time. n = fBm(uv · scale · 4 + 17ρ, time · speed) in [0, 1]; a soft disc
// m = smoothstep(1, 0.6, |2uv − 1|); rgb × n · Brightness, alpha × n · m.
// v[0] = (Brightness, TurbScaleX, TurbScaleY, TurbSpeed) / 100.
float rfx_hash(vec3 p)
{
    p = fract(p * 0.3183099 + vec3(0.71, 0.113, 0.419));
    p *= 17.0;
    return fract(p.x * p.y * p.z * (p.x + p.y + p.z));
}
float rfx_noise(vec3 x)
{
    vec3 i = floor(x), f = fract(x);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(mix(rfx_hash(i), rfx_hash(i + vec3(1, 0, 0)), f.x), mix(rfx_hash(i + vec3(0, 1, 0)), rfx_hash(i + vec3(1, 1, 0)), f.x), f.y),
               mix(mix(rfx_hash(i + vec3(0, 0, 1)), rfx_hash(i + vec3(1, 0, 1)), f.x), mix(rfx_hash(i + vec3(0, 1, 1)), rfx_hash(i + vec3(1, 1, 1)), f.x), f.y),
               f.z);
}
float rfx_fbm(vec3 x)
{
    float s = 0.0, a = 0.5;
    for (int k = 0; k < 4; ++k) {
        s += a * rfx_noise(x);
        x = x * 2.03 + vec3(1.7, 9.2, 3.1);
        a *= 0.5;
    }
    return s / 0.9375;
}

vec4 obc_stage(ObcStageIn i)
{
    vec4 u = obc_stage_u.v[0];
    float rho = i.particle.x;
    vec2 p = i.object_uv * u.yz * 4.0 + vec2(17.0 * rho, 31.0 * rho);
    float n = clamp(rfx_fbm(vec3(p, i.time * u.w + 7.0 * rho)), 0.0, 1.0);
    float m = smoothstep(1.0, 0.6, length(2.0 * i.object_uv - 1.0));
    return vec4(clamp(i.color.rgb * n * u.x, 0.0, 1.0), i.color.a * n * m);
}
