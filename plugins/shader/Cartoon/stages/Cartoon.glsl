// Light 1 as a local (point) light [D]: by its position; an infinite light by its direction.
vec3 b4g_light1(vec3 p)
{
    if (obc_stage_light_count() < 1)
        return vec3(0.0, 0.0, 1.0);
    vec4 lp = obc_stage_light_position(0);
    return int(lp.w + 0.5) == 3 ? normalize(-obc_stage_light_direction(0)) : normalize(lp.xyz - p);
}

// Cartoon stage (PB4G§2.8): material and texture ignored, light 1 local. N bands [V]: band
// k = ceil(l · N) of l = max(N·L, 0) has Low + (High − Low) · k/N, the unlit side Low; across a
// band border the level ramps over EdgeWidth/100 of a band [I]; silhouette colour where
// N·V < SiluetteWidth/100 · 0.5 [I]. v[0] = (N, edge, silhouette), v[1] silhouette, v[2] high, v[3] low.
vec4 obc_stage(ObcStageIn i)
{
    float n = obc_stage_u.v[0].x;
    vec3 N = i.normal;
    if (dot(N, i.view_dir) < 0.0)
        N = -N; // two-sided
    float x = max(dot(N, b4g_light1(i.world_pos)), 0.0) * n;
    float k = ceil(x);
    float level = 0.0;
    if (k > 0.0) {
        float w = obc_stage_u.v[0].y;
        float f = x - (k - 1.0);
        level = k - 1.0 + (w > 0.0 ? smoothstep(0.0, w, f) : 1.0);
    }
    vec3 c = mix(obc_stage_u.v[3].rgb, obc_stage_u.v[2].rgb, level / n);
    if (dot(N, i.view_dir) < obc_stage_u.v[0].z * 0.5)
        c = obc_stage_u.v[1].rgb;
    return vec4(c, i.color.a);
}
