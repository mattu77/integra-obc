// Light 1 as a local (point) light [D]: by its position; an infinite light by its direction.
vec3 b4g_light1(vec3 p)
{
    if (obc_stage_light_count() < 1)
        return vec3(0.0, 0.0, 1.0);
    vec4 lp = obc_stage_light_position(0);
    return int(lp.w + 0.5) == 3 ? normalize(-obc_stage_light_direction(0)) : normalize(lp.xyz - p);
}

// Gooch stage (PB4G§2.9) [I, standard Gooch]: t = (1 + N·L)/2, c = mix(cool/2 + surface/2,
// warm/2 + surface/2, t), + a white highlight pow(max(R·V, 0), Highlight) × HighlightAlpha,
// then mix(c, c · texture, TextureAlpha). Light 1 local, the material ignored.
vec4 obc_stage(ObcStageIn i)
{
    vec3 N = i.normal;
    if (dot(N, i.view_dir) < 0.0)
        N = -N;
    vec3 L = b4g_light1(i.world_pos);
    float t = 0.5 * (1.0 + dot(N, L));
    vec3 s = obc_stage_u.v[0].rgb;
    vec3 c = mix(0.5 * (obc_stage_u.v[1].rgb + s), 0.5 * (obc_stage_u.v[2].rgb + s), t);
    vec4 h = obc_stage_u.v[3];
    c += vec3(pow(max(dot(reflect(-L, N), i.view_dir), 0.0), max(h.x, 1.0)) * h.y);
    vec4 tx = i.textured > 0.5 ? obc_stage_texture(i.texture_st) : vec4(1.0);
    c = mix(c, c * tx.rgb, h.z);
    return vec4(clamp(c, 0.0, 1.0), i.color.a);
}
