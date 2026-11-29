#version 440
// The V4 output pass (v4/tonemapping.md R4T§5–7): a full-screen triangle; the
// fragment stage addresses texels by gl_FragCoord.
void main()
{
    const vec2 p[3] = vec2[3](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
    gl_Position = vec4(p[gl_VertexIndex], 0.0, 1.0);
}
