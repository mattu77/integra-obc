// MultiTextureBlend stage (PB4G§2.12, render/multitexture.md MTX§6.1), stage template 4: texture
// units 1 and 2 of the drawing, both read at unit 1's coordinates (unit 2's own mapping, the
// environments and units 3 / 4 are not used), f = fBlend / 100 (v[0].x):
//   colour = Cf · ((1 − f)·T2 + f·T1), alpha = Af · ((1 − f)·A2 + f·A1);
// with unit 2 empty unit 1's texel unchanged (no material); an empty unit 1 is a white texel
// (MTX-Q2). Without a texture the colour stays.
vec4 obc_stage(ObcStageIn i)
{
    if (i.textured < 0.5)
        return i.color;
    float f = obc_stage_u.v[0].x;
    float pending = max(obc_stage_material_alpha_pending(), 1e-6);
    vec4 t1 = obc_stage_unit_texture(1, i.texture_st);
    if (!obc_stage_unit_present(2))
        return vec4(t1.rgb, t1.a / pending);
    vec4 t = mix(obc_stage_unit_texture(2, i.texture_st), t1, f);
    return vec4(i.lit_color.rgb * t.rgb, i.lit_color.a * t.a * obc_stage_material_alpha() / pending);
}
