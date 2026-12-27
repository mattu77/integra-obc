// RFx2DSphere stage (specs/plugins/particles.md PRT§1.5, look [I], PRT-Q15): each particle sprite drawn as
// a lit sphere. q = (2·uv − 1) / (Radius/100); outside |q| > 1 transparent; the normal faces the viewer
// (q.x, q.y, √(1 − |q|²)) in the sprite's axes, lit with the classic lights and material. ColorMode
// 0 Material: the lit material; 1 Color: the particle colour × the diffuse term; 2 Color-Material: both.
// Blend mixes towards the flat sprite. v[0] = (ColorMode, Radius / 100, Blend / 100, 0).
vec3 rfx_lit(vec3 n, vec3 p, vec3 v, out vec3 diffuse)
{
    vec3 a = obc_stage_material(0).rgb, d = obc_stage_material(1).rgb, s = obc_stage_material(2).rgb, e = obc_stage_material(3).rgb;
    vec3 sum = e + a * 0.2;
    diffuse = vec3(0.0);
    for (int k = 0; k < obc_stage_light_count(); ++k) {
        vec4 lp = obc_stage_light_position(k);
        vec3 l = int(lp.w + 0.5) == 3 ? normalize(-obc_stage_light_direction(k)) : normalize(lp.xyz - p);
        vec3 c = obc_stage_light_color(k);
        float nl = max(dot(n, l), 0.0);
        diffuse += c * nl;
        sum += c * (a + d * nl);
        if (nl > 0.0)
            sum += c * s * pow(max(dot(n, normalize(l + v)), 0.0), max(obc_stage_shininess(), 1.0));
    }
    if (obc_stage_light_count() == 0)
        diffuse = vec3(1.0);
    return clamp(sum, 0.0, 1.0);
}

vec4 obc_stage(ObcStageIn i)
{
    float radius = max(obc_stage_u.v[0].y, 0.01);
    vec2 q = (2.0 * i.object_uv - 1.0) / radius;
    float r2 = dot(q, q);
    float aa = max(fwidth(r2), 1e-4);
    float inside = 1.0 - smoothstep(1.0 - aa, 1.0, r2);
    // The sprite's axes in world space from the screen derivatives of its position and uv.
    vec3 dp1 = dFdx(i.world_pos), dp2 = dFdy(i.world_pos);
    vec2 du1 = dFdx(i.object_uv), du2 = dFdy(i.object_uv);
    vec3 N = i.normal;
    if (dot(N, i.view_dir) < 0.0)
        N = -N;
    // The cotangent frame; the determinant's sign keeps it right-handed whichever way the
    // framebuffer's y runs (OpenGL up, Vulkan down).
    float det = du1.x * du2.y - du1.y * du2.x;
    float sgn = det < 0.0 ? -1.0 : 1.0;
    vec3 t = (dp1 * du2.y - dp2 * du1.y) * sgn, b = (dp2 * du1.x - dp1 * du2.x) * sgn;
    t = length(t) > 1e-12 ? normalize(t - N * dot(N, t)) : vec3(1.0, 0.0, 0.0);
    b = length(b) > 1e-12 ? normalize(b - N * dot(N, b)) : cross(N, t);
    vec3 n = normalize(q.x * t + q.y * b + sqrt(max(1.0 - r2, 0.0)) * N);
    vec3 dFlat, dSphere;
    vec3 flatLit = rfx_lit(N, i.world_pos, i.view_dir, dFlat);
    vec3 sphereLit = rfx_lit(n, i.world_pos, i.view_dir, dSphere);
    // The particle colour × texture: the sprite's colour without the flat lighting.
    vec3 pc = i.color.rgb / max(flatLit, vec3(1e-3));
    int mode = int(obc_stage_u.v[0].x + 0.5);
    vec3 sphere = mode == 0 ? sphereLit : mode == 1 ? pc * dSphere : pc * sphereLit;
    vec3 rgb = mix(sphere, i.color.rgb, clamp(obc_stage_u.v[0].z, 0.0, 1.0));
    return vec4(clamp(rgb, 0.0, 1.0), i.color.a * inside);
}
