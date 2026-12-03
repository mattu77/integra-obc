#version 440
// The shared frame holds display-encoded RGBA8 (SV§2.3): copied as it is, opaque.
// The program monitor (SV§6.2) picks a signal of the program frame: the fill, the key (the
// alpha as a grey) or both, beside or above each other; the fill shaped (as it is,
// premultiplied) or unshaped (divided by the alpha where the colour does not exceed it;
// a pixel drawn outside the key stays as it is, OO§2.3).
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform Blit {
    vec4 uvRect;
    vec4 flags; // x: NDC y up, y: signal (0 fill, 1 key, 2 fill | key, 3 fill over key), z: unshaped fill
};
layout(binding = 1) uniform sampler2D frame;

void main()
{
    int signal = int(flags.y + 0.5);
    vec2 p = uv;
    bool key = signal == 1;
    if (signal == 2) {
        key = p.x >= 0.5;
        p.x = key ? p.x * 2.0 - 1.0 : p.x * 2.0;
    } else if (signal == 3) {
        key = p.y >= 0.5;
        p.y = key ? p.y * 2.0 - 1.0 : p.y * 2.0;
    }
    vec4 c = texture(frame, p);
    vec3 rgb = c.rgb;
    if (key)
        rgb = vec3(c.a);
    else if (flags.z > 0.5)
        rgb = c.a > 0.0 && max(max(c.r, c.g), c.b) <= c.a ? min(c.rgb / c.a, vec3(1.0)) : c.rgb;
    fragColor = vec4(rgb, 1.0);
}
