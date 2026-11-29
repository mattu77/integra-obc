#version 440
// ObcExampleVignette: darkens the scene colour towards the corners.
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform Params { vec4 strength; } p;
layout(binding = 1) uniform sampler2D scene;

void main()
{
    vec4 c = texture(scene, uv);
    float d = distance(uv, vec2(0.5));
    fragColor = vec4(c.rgb * (1.0 - p.strength.x * 0.01 * smoothstep(0.3, 0.75, d)), c.a);
}
