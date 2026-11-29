// FrameMask stage (PB4G§2.6) [V]: a screen-space alpha mask; per side d = the distance of the
// fragment from that side of the region in % of the region's width (left / right) or height
// (top / bottom), a = smoothstep(Edge − Gradient, Edge, d) (Gradient 0: a hard step at Edge);
// alpha *= the product. The region is the frame or the centred box of aspect v[2].x (outside: 0).
float b4g_side(float d, float edge, float gradient)
{
    return gradient > 0.0 ? smoothstep(edge - gradient, edge, d) : step(edge, d);
}

vec4 obc_stage(ObcStageIn i)
{
    vec2 size = i.frame_size;
    vec2 lo = vec2(0.0), box = size;
    float aspect = obc_stage_u.v[2].x;
    if (aspect > 0.0) {
        box = vec2(min(size.x, size.y * aspect), min(size.y, size.x / aspect));
        lo = 0.5 * (size - box);
    }
    vec2 q = (i.frag_coord - lo) / box * 100.0; // % of the region, origin top-left
    if (any(lessThan(q, vec2(0.0))) || any(greaterThan(q, vec2(100.0))))
        return vec4(i.color.rgb, 0.0);
    vec4 e = obc_stage_u.v[0], f = obc_stage_u.v[1];
    float a = b4g_side(q.x, e.x, e.y) * b4g_side(100.0 - q.x, e.z, e.w) * b4g_side(q.y, f.x, f.y) * b4g_side(100.0 - q.y, f.z, f.w);
    return vec4(i.color.rgb, i.color.a * a);
}
