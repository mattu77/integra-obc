#version 440
// The environment as the frame's background (v4/ibl.md R4E§1,
// ENVIRONMENT_MAP*RENDER): a full-screen triangle carrying its clip-space
// position, from which the fragment stage derives the pixel's view ray.
layout(location = 0) out vec2 vClip;
void main()
{
    const vec2 p[3] = vec2[3](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
    vClip = p[gl_VertexIndex];
    gl_Position = vec4(vClip, 0.0, 1.0);
}
