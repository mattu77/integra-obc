// ImageMask stage (PSH§3): an image as an alpha mask [I]. v[0] = (position x,
// y, scale x, y) as fractions, v[1] = (blend, invert, alpha only, fit object);
// texture 0 is the mask. Moved from scene.frag (SKM§3.5).
vec4 obc_stage(ObcStageIn i)
{
    vec4 c = i.color;
    // Fragment position in % of the frame, origin bottom-left [I].
    vec2 frag = vec2(i.frag_coord.x, i.frame_size.y - i.frag_coord.y);
    vec2 p = frag / i.frame_size * 100.0;
    vec2 uv = obc_stage_u.v[1].w > 0.5 ? i.object_uv : p / 100.0;
    uv = (uv - obc_stage_u.v[0].xy) / obc_stage_u.v[0].zw;
    vec4 m4 = texture(obc_stage_tex0, vec2(uv.x, 1.0 - uv.y));
    float m = obc_stage_u.v[1].z > 0.5 ? m4.a : dot(m4.rgb, vec3(0.299, 0.587, 0.114));
    if (obc_stage_u.v[1].y > 0.5)
        m = 1.0 - m;
    return vec4(c.rgb, c.a * mix(1.0, m, obc_stage_u.v[1].x));
}
