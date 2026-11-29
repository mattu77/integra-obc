#version 440
// The scene frame drawn into the view (specs/native/view.md NV§1): a quad
// over the frame rectangle, in GL clip space corrected by the QRhi matrix.
layout(location = 0) in vec2 corner; // 0..1, origin top-left
layout(location = 0) out vec2 uv;

layout(std140, binding = 0) uniform Composite {
    mat4 corr;
    vec4 rect;  // x0 y0 x1 y1 in GL NDC (y up)
    vec4 flags; // x: V4 encode, y: flip v
};

void main()
{
    uv = vec2(corner.x, flags.y > 0.5 ? 1.0 - corner.y : corner.y);
    vec2 p = vec2(mix(rect.x, rect.z, corner.x), mix(rect.y, rect.w, corner.y));
    gl_Position = corr * vec4(p, 0.0, 1.0);
}
