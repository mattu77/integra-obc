#version 440
// The scene's RGBA8 output texture shown opaque: V3 the frame as it is, V4 the
// encoded premultiplied bytes of the output pass (R4T§7) over black. flags.x
// (encode a linear source with the 2.2 power) is kept for a linear target.
// flags.z: key preview, the frame's alpha (the key signal) as grey (NV§2).
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform Composite {
    mat4 corr;
    vec4 rect;
    vec4 flags;
};
layout(binding = 1) uniform sampler2D frame;

void main()
{
    vec4 c = texture(frame, uv);
    if (flags.x > 0.5)
        c.rgb = pow(clamp(c.rgb, 0.0, 1.0), vec3(1.0 / 2.2));
    fragColor = flags.z > 0.5 ? vec4(c.aaa, 1.0) : vec4(c.rgb, 1.0);
}
