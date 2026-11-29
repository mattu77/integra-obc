// The FilterBlur kernel [I] (PB4G§2.1, Q1): offset d in texture coordinates; Low = centre + 4
// taps (±x, ±y), Normal = centre + 8 (+ diagonals), High = the 3 × 3 box + a ring of 4 at d/2.
vec4 b4g_blur(vec2 st, vec2 d, float quality)
{
    vec4 s = obc_stage_texture(st);
    s += obc_stage_texture(st + vec2(d.x, 0.0)) + obc_stage_texture(st - vec2(d.x, 0.0));
    s += obc_stage_texture(st + vec2(0.0, d.y)) + obc_stage_texture(st - vec2(0.0, d.y));
    float n = 5.0;
    if (quality > 0.5) {
        s += obc_stage_texture(st + d) + obc_stage_texture(st - d);
        s += obc_stage_texture(st + vec2(d.x, -d.y)) + obc_stage_texture(st + vec2(-d.x, d.y));
        n = 9.0;
    }
    if (quality > 1.5) {
        vec2 h = 0.5 * d;
        s += obc_stage_texture(st + vec2(h.x, 0.0)) + obc_stage_texture(st - vec2(h.x, 0.0));
        s += obc_stage_texture(st + vec2(0.0, h.y)) + obc_stage_texture(st - vec2(0.0, h.y));
        n = 13.0;
    }
    return s / n;
}

// FilterBlur stage (PB4G§2.1) [V weak effect, I kernel]: the container's texture averaged around
// the fragment's texture coordinate; offset = Range/100 · 0.5 texel. The blurred texel replaces
// the texel in the modulated colour (colour + lit · (blur − texel)). v[0] = (texels, quality).
vec4 obc_stage(ObcStageIn i)
{
    if (i.textured < 0.5 || obc_stage_u.v[0].x <= 0.0)
        return i.color;
    vec2 d = obc_stage_u.v[0].x / max(obc_stage_texture_size(), vec2(1.0));
    vec4 t0 = obc_stage_texture(i.texture_st);
    vec4 b = b4g_blur(i.texture_st, d, obc_stage_u.v[0].y);
    return clamp(i.color + i.lit_color * (b - t0), 0.0, 1.0);
}
