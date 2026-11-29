// MultiTextureBlend stage (PB4G§2.12) [D/I]: mix(texture 0, texture 1, fBlend/100). OBC's classic
// containers carry one texture unit, so texture 1 is texture 0 and the stage leaves the colour
// as it is — as the original does with one texture [V]. v[0].x = the blend.
vec4 obc_stage(ObcStageIn i)
{
    return i.color;
}
