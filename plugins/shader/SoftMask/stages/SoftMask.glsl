// SoftMask stage (PSH§2): a straight soft edge in screen space [I].
// v[0] = (centre x, centre y, direction x, direction y) in % of the frame,
// v[1] = (progress, gradient width, blank, aspect), v[2] = (invert, mirror).
// Moved from scene.frag (SKM§3.5).
vec4 obc_stage(ObcStageIn i)
{
    vec4 c = i.color;
    // Fragment position in % of the frame, origin bottom-left [I].
    vec2 frag = vec2(i.frag_coord.x, i.frame_size.y - i.frag_coord.y);
    vec2 p = frag / i.frame_size * 100.0;
    vec2 d = p - obc_stage_u.v[0].xy;
    d.x *= obc_stage_u.v[1].w; // KeepAspect: x measured in the square space
    float s = dot(d, obc_stage_u.v[0].zw) - obc_stage_u.v[1].x;
    s = obc_stage_u.v[2].y > 0.5 ? abs(s) - obc_stage_u.v[1].z : s - obc_stage_u.v[1].z;
    float a = clamp(0.5 - s / max(obc_stage_u.v[1].y, 1e-4), 0.0, 1.0);
    if (obc_stage_u.v[2].x > 0.5)
        a = 1.0 - a;
    return vec4(c.rgb, c.a * a);
}
