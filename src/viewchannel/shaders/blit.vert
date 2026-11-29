#version 440
// A textured quad over the whole target (SV§4: presenting a shared view
// frame, the program monitor's scaling): no vertex buffer, 4 vertices as a
// triangle strip; uv picks the content rectangle of the buffer.
layout(location = 0) out vec2 uv;

layout(std140, binding = 0) uniform Blit {
    vec4 uvRect; // u0 v0 u1 v1 (v0 = top)
    vec4 flags;  // x: NDC y up (GL), y, z: the fragment stage's
};

void main()
{
    vec2 c = vec2(float(gl_VertexIndex & 1), float((gl_VertexIndex >> 1) & 1)); // 0..1, y = 0 top
    uv = vec2(mix(uvRect.x, uvRect.z, c.x), mix(uvRect.y, uvRect.w, c.y));
    float y = flags.x > 0.5 ? 1.0 - 2.0 * c.y : 2.0 * c.y - 1.0;
    gl_Position = vec4(2.0 * c.x - 1.0, y, 0.0, 1.0);
}
