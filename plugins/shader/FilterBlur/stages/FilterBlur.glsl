// FilterBlur stage (PB4G§2.1, measured [V]): a texel hook (stage template 3, SKA§30). The
// container's image texture is read at st + (i, j) · d with the texture's own wrap and filter
// modes; d = Range / 10000 of the image on both axes. Low: the four diagonal taps; Normal: the
// eight taps of the 3 × 3 ring (neither has a centre tap); High: 5 × 5 with the / 273 table.
// Straight rgba is averaged, alpha included; the lit / material colour multiplies the result.
// Nothing changes without an image texture (also under a text's glyph atlas) and at Range 0.
// v[0] = (d, quality).
#define OBC_STAGE_TEXEL 1
vec4 obc_stage_texel(ObcStageTexel t)
{
    float d = obc_stage_u.v[0].x;
    if (t.image < 0.5 || d <= 0.0)
        return t.texel;
    float q = obc_stage_u.v[0].y;
    vec2 st = t.st;
    vec4 s = obc_stage_texture(st + vec2(-d, -d)) + obc_stage_texture(st + vec2(d, -d))
           + obc_stage_texture(st + vec2(-d, d)) + obc_stage_texture(st + vec2(d, d));
    if (q < 0.5)
        return s * 0.25;
    vec4 e = obc_stage_texture(st + vec2(d, 0.0)) + obc_stage_texture(st + vec2(-d, 0.0))
           + obc_stage_texture(st + vec2(0.0, d)) + obc_stage_texture(st + vec2(0.0, -d));
    if (q < 1.5)
        return (s + e) * 0.125;
    // High: [1 4 7 4 1; 4 16 26 16 4; 7 26 41 26 7; 4 16 26 16 4; 1 4 7 4 1] / 273.
    float d2 = 2.0 * d;
    vec4 sum = 16.0 * s + 26.0 * e + 41.0 * t.texel;
    sum += 7.0 * (obc_stage_texture(st + vec2(d2, 0.0)) + obc_stage_texture(st + vec2(-d2, 0.0))
                + obc_stage_texture(st + vec2(0.0, d2)) + obc_stage_texture(st + vec2(0.0, -d2)));
    sum += 4.0 * (obc_stage_texture(st + vec2(d2, d)) + obc_stage_texture(st + vec2(d2, -d))
                + obc_stage_texture(st + vec2(-d2, d)) + obc_stage_texture(st + vec2(-d2, -d))
                + obc_stage_texture(st + vec2(d, d2)) + obc_stage_texture(st + vec2(-d, d2))
                + obc_stage_texture(st + vec2(d, -d2)) + obc_stage_texture(st + vec2(-d, -d2)));
    sum += obc_stage_texture(st + vec2(d2, d2)) + obc_stage_texture(st + vec2(-d2, d2))
         + obc_stage_texture(st + vec2(d2, -d2)) + obc_stage_texture(st + vec2(-d2, -d2));
    return sum / 273.0;
}

vec4 obc_stage(ObcStageIn i)
{
    return i.color;
}
