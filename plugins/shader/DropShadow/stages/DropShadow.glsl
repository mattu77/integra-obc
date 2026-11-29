// DropShadow stage (PB4G§2.4) [D/I]: under the texture, its alpha shifted by the offset
// (ShadowDistance % of the texture, ShadowDirection degrees, 45 = down-right), thresholded at
// ShadowThreshold (soft: smoothstep over ± soft width), coloured ShadowColor.
// v[0] = (offset s, t, threshold, soft), v[1].x = soft width, v[2] = colour.
vec4 obc_stage(ObcStageIn i)
{
    if (i.textured < 0.5)
        return i.color;
    vec4 t = obc_stage_texture(i.texture_st);
    float a = obc_stage_texture(i.texture_st - obc_stage_u.v[0].xy).a;
    float th = obc_stage_u.v[0].z, w = obc_stage_u.v[1].x;
    float s = obc_stage_u.v[0].w > 0.5 && w > 0.0 ? smoothstep(th - w, th + w, a) : step(th, a);
    vec4 sc = obc_stage_u.v[2];
    vec3 rgb = mix(sc.rgb, t.rgb, t.a);
    float alpha = t.a + s * sc.a * (1.0 - t.a);
    return vec4(clamp(i.lit_color.rgb * rgb, 0.0, 1.0), i.lit_color.a * alpha);
}
