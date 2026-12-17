// FilterColorBalance stage (PSH§1.2, measured [V]): a texel hook (stage template 3, SKA§30).
// The container's texture sample (white without an image texture and under a text's glyph atlas)
// goes through one affine map; the lit / material colour multiplies the result afterwards and the
// pipeline clamps once. v[0] … v[2] = the rows of the matrix acting on (r, g, b, a): the 3 × 3
// colour matrix and, in the alpha column, the contrast translation (Mode 0), or the transposed
// matrix with no translation (Mode 1). Alpha is never changed.
#define OBC_STAGE_TEXEL 1
vec4 obc_stage_texel(ObcStageTexel t)
{
    vec4 x = t.texel;
    return vec4(dot(obc_stage_u.v[0], x), dot(obc_stage_u.v[1], x), dot(obc_stage_u.v[2], x), x.a);
}

vec4 obc_stage(ObcStageIn i)
{
    return i.color;
}
