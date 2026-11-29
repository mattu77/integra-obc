#version 440
// The program frame (specs/output/outputs.md OO§2.3): each layer image is
// the 8-bit frame OffscreenRenderer reads back (V4: the output pass's encoded
// premultiplied RGBA8 with linear alpha, R4T§5–7, so the scene's tone mapping,
// colour correction, gamma and limits apply; V3: RGBA8 as it is, its alpha the key),
// then back, main and front are composited premultiplied on the 8-bit
// values: out = src + (dst · (255 − αsrc) + 127) / 255 (integer).
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform Compose {
    ivec4 present; // per layer: drawn
    ivec4 v4;      // per layer: V4 (not used here: V3 and V4 layers both carry their alpha)
};
layout(binding = 1) uniform sampler2D layer0;
layout(binding = 2) uniform sampler2D layer1;
layout(binding = 3) uniform sampler2D layer2;

uvec4 encodeLayer(vec4 c, int isV4)
{
    // A V3 frame is the picture over black with the key in alpha, which composes as a
    // premultiplied image does.
    return uvec4(round(c * 255.0));
}

uvec4 over(uvec4 s, uvec4 d)
{
    return min(s + (d * (255u - s.a) + 127u) / 255u, uvec4(255u));
}

void main()
{
    ivec2 p = ivec2(gl_FragCoord.xy);
    uvec4 d = uvec4(0u);
    if (present.x != 0)
        d = over(encodeLayer(texelFetch(layer0, p, 0), v4.x), d);
    if (present.y != 0)
        d = over(encodeLayer(texelFetch(layer1, p, 0), v4.y), d);
    if (present.z != 0)
        d = over(encodeLayer(texelFetch(layer2, p, 0), v4.z), d);
    fragColor = vec4(d) / 255.0;
}
