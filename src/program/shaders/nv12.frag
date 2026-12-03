#version 440
// The NV12 conversion of the program frame for the stream outputs
// (specs/output/outputs.md OO§2.3, §5.3): BT.709, limited range, from the
// premultiplied colour (= over black; a stream carries no alpha: the key is a
// second stream, `info.w` 1, and the fill may be unshaped, `info.w` 2), 4:2:0 with the
// chroma co-sited horizontally (the even column) and centred vertically (the
// mean of the two rows). Integer arithmetic so that the result equals the CPU
// reference conversion bit for bit (tests/OutputReference.cpp).
//
// The target is an RGBA8 texture of (W / 4) × (H · 3 / 2) texels whose bytes,
// read back, are the NV12 frame itself: rows 0 … H − 1 hold Y' (4 samples per
// texel), rows H … 3H/2 − 1 the interleaved Cb, Cr pairs (2 pairs per texel).
// Memory row = framebuffer row = floor(gl_FragCoord.y) on every backend (a
// texture read-back returns rows in framebuffer order), so the frame is stored
// top-down; `info.z` says whether the program texture's rows are bottom-up.
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform Conv {
    ivec4 info; // x: width, y: height, z: program rows bottom-up (OpenGL), w: signal (0 fill, 1 key, 2 unshaped fill)
};
layout(binding = 1) uniform sampler2D program;

ivec3 px(int x, int y)
{
    int ty = info.z != 0 ? info.y - 1 - y : y;
    ivec4 c = ivec4(round(texelFetch(program, ivec2(x, ty), 0) * 255.0));
    if (info.w == 1) // key: α as a grey (Y' = 16 + 219 α / 255, Cb = Cr = 128)
        return c.aaa;
    if (info.w == 2) // unshaped fill: c = 0 < max(c) <= α ? round(c_pm · 255 / α) : c (OO§2.3)
        return c.a > 0 && max(max(c.r, c.g), c.b) <= c.a ? min(ivec3(255), (c.rgb * 255 + c.a / 2) / c.a) : c.rgb;
    return c.rgb;
}

void main()
{
    ivec2 p = ivec2(gl_FragCoord.xy);
    int h = info.y;
    vec4 o;
    if (p.y < h) {
        for (int k = 0; k < 4; ++k) {
            ivec3 c = px(4 * p.x + k, p.y);
            int y = (11966 * c.r + 40254 * c.g + 4064 * c.b + 1081344) >> 16; // + (16 << 16) + 2^15
            o[k] = float(clamp(y, 0, 255)) / 255.0;
        }
    } else {
        int cy = p.y - h;
        for (int j = 0; j < 2; ++j) {
            int x = 4 * p.x + 2 * j;
            ivec3 s = px(x, 2 * cy) + px(x, 2 * cy + 1);
            int cb = (-6596 * s.r - 22189 * s.g + 28785 * s.b + 16842752) >> 17; // + (128 << 17) + 2^16
            int cr = (28784 * s.r - 26145 * s.g - 2639 * s.b + 16842752) >> 17;
            o[2 * j] = float(clamp(cb, 0, 255)) / 255.0;
            o[2 * j + 1] = float(clamp(cr, 0, 255)) / 255.0;
        }
    }
    fragColor = o;
}
