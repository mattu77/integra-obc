#version 440
// The window output (specs/output/outputs.md OO§3): the program frame placed
// in the window — 1:1 (texel for pixel, the bit-exact mode), fit (letterbox,
// linear filtering) or stretch — over black; the window has no alpha. Key
// preview (PO-49) shows the key as grey. Coordinates are framebuffer-native
// (the program texture was rendered with the same convention).
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform Window {
    vec4 rect;   // destination of the frame in framebuffer-native pixels: x, y, w, h
    ivec4 mode;  // x: 1 = 1:1 (texelFetch); y: key preview
};
layout(binding = 1) uniform sampler2D program;

void main()
{
    vec2 p = gl_FragCoord.xy - rect.xy;
    if (p.x < 0.0 || p.y < 0.0 || p.x >= rect.z || p.y >= rect.w) {
        fragColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }
    vec4 c;
    if (mode.x != 0)
        c = texelFetch(program, ivec2(p), 0);
    else
        c = texture(program, p / rect.zw);
    fragColor = mode.y != 0 ? vec4(c.aaa, 1.0) : vec4(c.rgb, 1.0);
}
