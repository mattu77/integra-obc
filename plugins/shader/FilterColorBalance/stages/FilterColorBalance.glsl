// FilterColorBalance stage (PSH§1): brightness, contrast about 0.5,
// saturation about the luminance, hue rotation [I]. v[0] = (brightness,
// contrast, saturation, hue in degrees). Moved from scene.frag (SKM§3.5).
vec4 obc_stage(ObcStageIn i)
{
    vec4 c = i.color;
    vec3 c1 = c.rgb * obc_stage_u.v[0].x;
    vec3 c2 = (c1 - 0.5) * obc_stage_u.v[0].y + 0.5;
    float l = dot(c2, vec3(0.299, 0.587, 0.114));
    vec3 c3 = l + (c2 - l) * obc_stage_u.v[0].z;
    // Hue: rotation in the YIQ chroma plane [?].
    float y = dot(c3, vec3(0.299, 0.587, 0.114));
    float iq = dot(c3, vec3(0.596, -0.274, -0.322));
    float q = dot(c3, vec3(0.211, -0.523, 0.312));
    float h = radians(obc_stage_u.v[0].w);
    float i2 = iq * cos(h) - q * sin(h), q2 = iq * sin(h) + q * cos(h);
    vec3 c4 = vec3(y + 0.956 * i2 + 0.621 * q2, y - 0.272 * i2 - 0.647 * q2, y - 1.106 * i2 + 1.703 * q2);
    return vec4(clamp(c4, 0.0, 1.0), c.a);
}
