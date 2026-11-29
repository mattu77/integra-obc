// Light k of the classic lights as seen from p: the unit direction to it (local lights by
// position, infinite ones by direction).
vec3 b4g_light_dir(int k, vec3 p)
{
    vec4 lp = obc_stage_light_position(k);
    return int(lp.w + 0.5) == 3 ? normalize(-obc_stage_light_direction(k)) : normalize(lp.xyz - p);
}

// BumpMap stage (PB4G§2.7) [I]: per-pixel Blinn-Phong with the container's classic material and
// the scene light LightSource, the normal from the normal map (rgb → 2·c − 1; no map: the white
// default texel, as the original's empty texture darkens the object [V]) at uv · Scale + Pos,
// Toggle* flip x / y; tangent space from the screen derivatives (needs no stored tangents). Texture × lighting.
// v[0] = (pos u, v, scale u, v), v[1] = (toggle x, toggle y, tangent space, light index).
vec4 obc_stage(ObcStageIn i)
{
    vec2 uv = i.object_uv * obc_stage_u.v[0].zw + obc_stage_u.v[0].xy;
    vec3 m = texture(obc_stage_tex0, vec2(uv.x, 1.0 - uv.y)).rgb * 2.0 - 1.0;
    if (obc_stage_u.v[1].x > 0.5) m.x = -m.x;
    if (obc_stage_u.v[1].y > 0.5) m.y = -m.y;
    vec3 n = i.normal;
    vec3 dpx = dFdx(i.world_pos), dpy = dFdy(i.world_pos);
    vec2 dux = dFdx(i.object_uv), duy = dFdy(i.object_uv);
    vec3 t = dpx * duy.y - dpy * dux.y, b = dpy * dux.x - dpx * duy.x;
    float s = inversesqrt(max(max(dot(t, t), dot(b, b)), 1e-20));
    if (obc_stage_u.v[1].z > 0.5)
        n = normalize(t * s * m.x + b * s * m.y + n * m.z);  // tangent space (BumpMap)
    else
        n = normalize(n + t * s * m.x + b * s * m.y);        // object space: perturb the normal (SimpleBumpMap)
    vec3 col = obc_stage_material(3).rgb + 0.2 * obc_stage_material(0).rgb;
    int k = int(obc_stage_u.v[1].w + 0.5);
    if (k < obc_stage_light_count()) {
        vec3 L = b4g_light_dir(k, i.world_pos);
        float nl = dot(n, L);
        if (nl > 0.0) {
            float sh = obc_stage_shininess();
            float nh = max(dot(n, normalize(L + i.view_dir)), 0.0);
            col += obc_stage_light_color(k) * (obc_stage_material(1).rgb * nl + obc_stage_material(2).rgb * (sh > 0.0 ? pow(nh, sh) : 1.0));
        }
    }
    vec4 tx = i.textured > 0.5 ? obc_stage_texture(i.texture_st) : vec4(1.0);
    return vec4(clamp(col, 0.0, 1.0) * tx.rgb, i.color.a);
}
