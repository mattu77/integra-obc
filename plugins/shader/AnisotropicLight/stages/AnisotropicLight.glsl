// Light 1 as a local (point) light [D]: by its position; an infinite light by its direction.
vec3 b4g_light1(vec3 p)
{
    if (obc_stage_light_count() < 1)
        return vec3(0.0, 0.0, 1.0);
    vec4 lp = obc_stage_light_position(0);
    return int(lp.w + 0.5) == 3 ? normalize(-obc_stage_light_direction(0)) : normalize(lp.xyz - p);
}

// AnisotropicLight stage (PB4G§2.11) [I]: Heidrich-Seidel anisotropic specular with the tangent
// along the texture u direction, all properties from the classic material, light 1 local:
// s = pow(sqrt(1 − (L·T)²) · sqrt(1 − (V·T)²) − (L·T)(V·T), shininess); times the texture.
vec4 obc_stage(ObcStageIn i)
{
    vec3 N = i.normal;
    if (dot(N, i.view_dir) < 0.0)
        N = -N;
    vec3 dpx = dFdx(i.world_pos), dpy = dFdy(i.world_pos);
    vec2 dux = dFdx(i.object_uv), duy = dFdy(i.object_uv);
    vec3 T = dpx * duy.y - dpy * dux.y;
    T = dot(T, T) > 1e-20 ? normalize(T - N * dot(N, T)) : normalize(cross(N, vec3(0.0, 0.0, 1.0)) + vec3(1e-4));
    vec3 L = b4g_light1(i.world_pos), V = i.view_dir;
    float lt = dot(L, T), vt = dot(V, T);
    float a = sqrt(max(1.0 - lt * lt, 0.0)) * sqrt(max(1.0 - vt * vt, 0.0)) - lt * vt;
    float sh = obc_stage_shininess() > 0.0 ? obc_stage_shininess() : 32.0;
    vec3 col = obc_stage_material(3).rgb + 0.2 * obc_stage_material(0).rgb;
    float nl = max(dot(N, L), 0.0);
    vec3 lc = obc_stage_light_count() > 0 ? obc_stage_light_color(0) : vec3(1.0);
    col += lc * (obc_stage_material(1).rgb * nl + obc_stage_material(2).rgb * pow(max(a, 0.0), sh) * step(0.0, dot(N, L)));
    vec4 tx = i.textured > 0.5 ? obc_stage_texture(i.texture_st) : vec4(1.0);
    return vec4(clamp(col, 0.0, 1.0) * tx.rgb, i.color.a);
}
