// LEDPanel stage (PB4G§2.14) [V pattern, I maths]: the object's texture space split into
// 2 · BillboardSize / PixelSize cells per axis [? PB4G-Q8: 20 × 20 at the defaults, as measured];
// in each a round dot of radius PixelRadius (fraction of the cell) with the texture colour at
// the cell centre, quantised to LuminanceSteps, boosted (luminance ×(1 + b), saturation ×(1 + c));
// BurntOutPercent % of the dots off (by the noise image, else a hash); elsewhere the background.
// v[0] = (cells u, v, radius, steps), v[1] = (lum boost, colour boost, burnt, noise), v[2] = background.
float b4g_hash(vec2 p)
{
    return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453);
}

vec4 obc_stage(ObcStageIn i)
{
    vec2 cells = obc_stage_u.v[0].xy;
    vec2 g = i.object_uv * cells;
    vec2 cell = floor(g);
    vec2 centre = (cell + 0.5) / cells;
    float d = length(fract(g) - 0.5);
    float aa = max(fwidth(d), 1e-4);
    float dotMask = 1.0 - smoothstep(obc_stage_u.v[0].z - aa, obc_stage_u.v[0].z + aa, d);
    vec3 c = i.textured > 0.5 ? obc_stage_texture(vec2(centre.x, 1.0 - centre.y)).rgb : vec3(1.0);
    float steps = obc_stage_u.v[0].w;
    if (steps > 0.5)
        c = floor(c * steps + 0.5) / steps;
    c *= 1.0 + obc_stage_u.v[1].x;
    float l = dot(c, vec3(0.299, 0.587, 0.114));
    c = l + (c - l) * (1.0 + obc_stage_u.v[1].y);
    float r = obc_stage_u.v[1].w > 0.5 ? texture(obc_stage_tex0, vec2(centre.x, 1.0 - centre.y)).r : b4g_hash(cell);
    if (r < obc_stage_u.v[1].z)
        dotMask = 0.0;
    vec3 rgb = mix(obc_stage_u.v[2].rgb, clamp(i.lit_color.rgb * c, 0.0, 1.0), dotMask);
    return vec4(rgb, i.color.a);
}
