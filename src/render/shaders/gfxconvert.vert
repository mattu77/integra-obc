#version 440
// A GFX channel's frame → its picture (gfx-channels.md GFX§8.2.5): a full-screen triangle; vRow is
// the target position as memory fractions (row 0 first where NDC and the framebuffer agree on y,
// without the clip-space correction), so the picture is stored top row first like an uploaded image.
layout(location = 0) out vec2 vRow;
void main()
{
    const vec2 c[3] = vec2[3](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
    vec2 p = c[gl_VertexIndex];
    vRow = (p + 1.0) * 0.5;
    gl_Position = vec4(p, 0.0, 1.0);
}
