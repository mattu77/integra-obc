#version 440
// Overlay lines and triangles in view pixels (origin top-left) (NV§3).
layout(location = 0) in vec2 pixel;
layout(location = 1) in vec4 colour;
layout(location = 0) out vec4 vColour;

layout(std140, binding = 0) uniform Overlay {
    mat4 corr;
    vec4 view; // width, height
};

void main()
{
    vColour = colour;
    vec2 ndc = vec2(pixel.x / view.x * 2.0 - 1.0, 1.0 - pixel.y / view.y * 2.0);
    gl_Position = corr * vec4(ndc, 0.0, 1.0);
}
