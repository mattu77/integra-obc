// FilterSepia stage (PB2E§4) [I]: L = Rec.601 luma; duo = mix(dark, light, L);
// toned = mix(c, duo, tone); out = mix(c, toned, desaturation); alpha unchanged.
// v[0] = (desaturation, tone, 0, 0) as fractions, v[1] = light colour, v[2] = dark colour.
vec4 obc_stage(ObcStageIn i)
{
    vec4 c = i.color;
    float l = dot(c.rgb, vec3(0.299, 0.587, 0.114));
    vec3 duo = mix(obc_stage_u.v[2].rgb, obc_stage_u.v[1].rgb, l);
    vec3 toned = mix(c.rgb, duo, obc_stage_u.v[0].y);
    return vec4(clamp(mix(c.rgb, toned, obc_stage_u.v[0].x), 0.0, 1.0), c.a);
}
