// ChromaKeyer stage (PB4G§2.13): the key mask m of the video (1 = keep) is 0 without a video
// input, which OBC does not have yet [V behaviour without video]; m' = Invert ? 1 − m : m;
// alpha *= m' · Blend/100. v[0] = (blend, invert).
vec4 obc_stage(ObcStageIn i)
{
    float m = 0.0;
    if (obc_stage_u.v[0].y > 0.5)
        m = 1.0 - m;
    return vec4(i.color.rgb, i.color.a * m * obc_stage_u.v[0].x);
}
