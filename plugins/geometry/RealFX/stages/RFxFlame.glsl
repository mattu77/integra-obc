// RFxFlame stage (specs/plugins/particles.md PRT§1.5, look [I], PRT-Q15): a flame texture that changes
// per particle over time. f = fBm(uv ⊙ (3, 1.5) − (0, 1.5·time) + 13ρ), g = 2·f · (1 − uv.y) · disc;
// colour ramp of g: 0 transparent, 0.4 red, 0.7 orange, 1 near-white; rgb = particle colour × ramp,
// alpha × smoothstep(0.2, 0.6, g). No parameters.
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
    float rho = i.particle.x;
    vec2 uv = i.object_uv;
    float f = rfx_fbm(vec3(uv * vec2(3.0, 1.5) - vec2(0.0, 1.5 * i.time) + vec2(13.0 * rho), 3.0 * rho));
    float m = smoothstep(1.0, 0.6, length(2.0 * uv - 1.0));
    float g = clamp(f * (1.0 - uv.y) * m * 2.0, 0.0, 1.0);
    vec3 ramp = g < 0.4 ? mix(vec3(0.0), vec3(1.0, 0.2, 0.0), g / 0.4)
              : g < 0.7 ? mix(vec3(1.0, 0.2, 0.0), vec3(1.0, 0.6, 0.1), (g - 0.4) / 0.3)
                        : mix(vec3(1.0, 0.6, 0.1), vec3(1.0, 1.0, 0.8), (g - 0.7) / 0.3);
    return vec4(i.color.rgb * ramp, i.color.a * smoothstep(0.2, 0.6, g));
}
