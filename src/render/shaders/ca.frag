#version 440
// Chromatic aberration (v4/postfx-v4.md R4P§4) [V]: each colour channel of
// the frame translated by its own offset (output pixels; the y sign of the
// framebuffer applied on the CPU), bilinear for fractional offsets, clamped at
// the frame edge. The key follows the channels: the mean of the alphas at
// the three offsets, so a fringe of one channel outside an object is keyed
// semi-transparent (1/3) [U].

layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform Ca {
    vec4 size;   // xy frame size
    vec4 offR;   // xy the red offset (framebuffer pixels)
    vec4 offG;
    vec4 offB;
} u;

layout(binding = 1) uniform sampler2D src;

void main()
{
    vec2 p = gl_FragCoord.xy;
    vec2 inv = 1.0 / u.size.xy;
    vec4 r = texture(src, (p - u.offR.xy) * inv);
    vec4 g = texture(src, (p - u.offG.xy) * inv);
    vec4 b = texture(src, (p - u.offB.xy) * inv);
    fragColor = vec4(r.r, g.g, b.b, (r.a + g.a + b.a) / 3.0);
}
