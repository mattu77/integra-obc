#version 440
// A display output's picture drawn on the card into the display's scan-out buffer
// (specs/output/outputs.md OO§7.7): the program frame, pixel for pixel, as fill (the
// premultiplied colour), key (the alpha as grey) or unshaped fill (colour / alpha; a pixel
// whose colour exceeds its alpha, e.g. drawn outside the key, is not shaped and stays as it
// is, OO§2.3). The same values as convertDisplayRow() on the CPU.
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform Display {
    ivec4 mode; // x: 0 fill, 1 key, 2 unshaped fill; y: the program texture's rows are bottom-up
};
layout(binding = 1) uniform sampler2D program;

void main()
{
    ivec2 p = ivec2(gl_FragCoord.xy);
    if (mode.y != 0)
        p.y = textureSize(program, 0).y - 1 - p.y;
    vec4 c = texelFetch(program, p, 0);
    vec3 o = c.rgb;
    if (mode.x == 1)
        o = c.aaa;
    else if (mode.x == 2)
        o = c.a > 0.0 && max(max(c.r, c.g), c.b) <= c.a ? min(c.rgb / c.a, vec3(1.0)) : c.rgb;
    fragColor = vec4(o, 1.0);
}
