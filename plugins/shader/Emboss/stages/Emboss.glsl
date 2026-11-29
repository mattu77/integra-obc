// Emboss stage (PB4G§2.5) [I]: grey relief 0.5 + (lum(st) − lum(st + dir · texel)) · emboss/50,
// times the lit colour; None leaves the texture. v[0] = (dir s, t, strength, on).
vec4 obc_stage(ObcStageIn i)
{
    if (i.textured < 0.5 || obc_stage_u.v[0].w < 0.5)
        return i.color;
    vec2 d = obc_stage_u.v[0].xy / max(obc_stage_texture_size(), vec2(1.0));
    const vec3 w = vec3(0.299, 0.587, 0.114);
    float l0 = dot(obc_stage_texture(i.texture_st).rgb, w);
    float l1 = dot(obc_stage_texture(i.texture_st + d).rgb, w);
    float e = clamp(0.5 + (l0 - l1) * obc_stage_u.v[0].z, 0.0, 1.0);
    return vec4(clamp(i.lit_color.rgb * e, 0.0, 1.0), i.color.a);
}
