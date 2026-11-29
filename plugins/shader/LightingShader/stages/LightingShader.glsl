// Light k of the classic lights as seen from p: the unit direction to it (local lights by
// position, infinite ones by direction).
vec3 b4g_light_dir(int k, vec3 p)
{
    vec4 lp = obc_stage_light_position(k);
    return int(lp.w + 0.5) == 3 ? normalize(-obc_stage_light_direction(k)) : normalize(lp.xyz - p);
}

// LightingShader stage (PB4G§2.10) [I]: the classic lighting of the container's material per
// fragment over every scene light: emission + 0.2 · ambient + Σ light · (diffuse · N·L + specular
// · s), s by specular_type: Static and Blinn = pow(N·H, shininess), Phong = pow(R·V, shininess),
// Lambert = 0; times the texture. v[0].x = the type.
vec4 obc_stage(ObcStageIn i)
{
    vec3 N = i.normal;
    if (dot(N, i.view_dir) < 0.0)
        N = -N;
    int type = int(obc_stage_u.v[0].x + 0.5);
    float sh = obc_stage_shininess();
    vec3 col = obc_stage_material(3).rgb + 0.2 * obc_stage_material(0).rgb;
    for (int k = 0; k < obc_stage_light_count(); ++k) {
        vec3 L = b4g_light_dir(k, i.world_pos);
        float nl = dot(N, L);
        if (nl <= 0.0)
            continue;
        float x = type == 1 ? max(dot(reflect(-L, N), i.view_dir), 0.0) : max(dot(N, normalize(L + i.view_dir)), 0.0);
        float s = type == 3 ? 0.0 : (sh > 0.0 ? pow(x, sh) : 1.0);
        col += obc_stage_light_color(k) * (obc_stage_material(1).rgb * nl + obc_stage_material(2).rgb * s);
    }
    vec4 tx = i.textured > 0.5 ? obc_stage_texture(i.texture_st) : vec4(1.0);
    return vec4(clamp(col, 0.0, 1.0) * tx.rgb, i.color.a);
}
