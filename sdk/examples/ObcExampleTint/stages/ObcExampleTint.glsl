// ObcExampleTint stage: mix towards the tint, alpha times the mask (SKA§10.2).
vec4 obc_stage(ObcStageIn i)
{
    vec3 rgb = mix(i.color.rgb, obc_stage_u.v[0].rgb, obc_stage_u.v[0].a);
    float a = i.color.a;
    if (obc_stage_u.v[1].x > 0.5)
        a *= texture(obc_stage_tex0, vec2(i.object_uv.x, 1.0 - i.object_uv.y)).a;
    return vec4(rgb, a);
}
