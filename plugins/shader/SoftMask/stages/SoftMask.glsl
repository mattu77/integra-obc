// SoftMask stage (PSH§2.2, measured [V]): a straight soft edge fixed to the output frame.
// v[0] = (centre x, centre y from the top, as fractions of the frame; direction cos, sin, y down),
// v[1] = (Progress, GradientWidth, Blank as fractions of the frame width), v[2] = (invert, mirror).
// All lengths are pixels of the frame; the gradient ends at the (moved) centre line and the
// +direction side is opaque. The fragment's alpha is multiplied: the pipeline premultiplies
// afterwards, so all four channels of the output get the factor.
vec4 obc_stage(ObcStageIn i)
{
    vec2 n = obc_stage_u.v[0].zw;
    vec2 size = i.frame_size;
    vec2 centre = obc_stage_u.v[0].xy * size + obc_stage_u.v[1].x * size * n;
    float d = dot(i.frag_coord - centre, n);
    if (obc_stage_u.v[2].y > 0.5)
        d = -abs(d);
    float e = d + obc_stage_u.v[1].z * size.x;
    float w = obc_stage_u.v[1].y * size.x;
    float a;
    if (w > 0.0) {
        float t = clamp(e / w + 1.0, 0.0, 1.0);
        a = t * t * (3.0 - 2.0 * t);
    } else {
        a = e >= 0.0 ? 1.0 : 0.0;
    }
    if (obc_stage_u.v[2].x > 0.5)
        a = 1.0 - a;
    vec4 c = i.color;
    return vec4(c.rgb, c.a * a);
}
