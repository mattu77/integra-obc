#version 440
// The nested scene's frame (premultiplied colour, the key in alpha) as the channel's straight
// picture, the way Live / Clip pictures are sampled; params.x = 1: the frame is stored bottom row
// first (a y-up framebuffer); params.y = 1: NDC y is up but the framebuffer's rows go down (Metal),
// vRow then counts from the last row.
layout(std140, binding = 0) uniform Convert {
    vec4 params;
};
layout(binding = 1) uniform sampler2D frame;
layout(location = 0) in vec2 vRow;
layout(location = 0) out vec4 fragColor;
void main()
{
    float row = params.y > 0.5 ? 1.0 - vRow.y : vRow.y;
    vec2 uv = vec2(vRow.x, params.x > 0.5 ? 1.0 - row : row);
    vec4 c = texture(frame, uv);
    fragColor = c.a > 0.0 ? vec4(clamp(c.rgb / c.a, 0.0, 1.0), c.a) : vec4(0.0);
}
