// FilterRadialBlur stage (PB4G§2.2) [V shape, I maths]: unchanged inside the disc of radius
// InnerRange/200 around the centre (object texture space); outside, N taps along the line toward
// the centre over the fraction Scale/100 plus (r − inner)/r. v[0] = (cx, cy, inner, scale), v[1].x = N.
vec4 obc_stage(ObcStageIn i)
{
    if (i.textured < 0.5)
        return i.color;
    vec2 c = obc_stage_u.v[0].xy;
    vec2 uv = i.object_uv;
    float r = length(uv - c);
    float inner = obc_stage_u.v[0].z;
    if (r <= inner)
        return i.color;
    float len = min(1.0, obc_stage_u.v[0].w + (r - inner) / max(r, 1e-6));
    int n = int(obc_stage_u.v[1].x + 0.5);
    vec2 toward = vec2(c.x - uv.x, uv.y - c.y); // t runs up: st = (u, 1 − v)
    vec4 s = vec4(0.0);
    for (int k = 0; k < 32; ++k) {
        if (k >= n)
            break;
        s += obc_stage_texture(i.texture_st + toward * (len * (float(k) + 0.5) / float(n)));
    }
    vec4 t0 = obc_stage_texture(i.texture_st);
    return clamp(i.color + i.lit_color * (s / float(max(n, 1)) - t0), 0.0, 1.0);
}
