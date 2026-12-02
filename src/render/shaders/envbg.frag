#version 440
// The environment as the frame's background (v4/ibl.md R4E§1,
// ENVIRONMENT_MAP*RENDER): the sharpest prefilter level (roughness 0) along the
// pixel's view ray, rotated and scaled as the lighting's lookups (scene.frag
// envDir / envLevel), opaque. Linear HDR like the rest of the frame: the
// output chain (tone mapping, colour correction, gamma) follows.
layout(std140, binding = 0) uniform EnvBackground {
    mat4 clipToWorld; // inverse of the frame's clip transform of the camera without its position
    vec4 rotation;    // cos θ, sin θ of ENVIRONMENT_MAP*ROTATION; z: INTENSITY / 100
    vec4 band;        // level 0 of the atlas: its top row, width, height
    vec4 atlas;       // atlas width, height
} e;
layout(binding = 1) uniform sampler2D envAtlas;
layout(location = 0) in vec2 vClip;
layout(location = 0) out vec4 fragColor;

const float Pi = 3.14159265358979;

void main()
{
    // Two points of the pixel's ray (clip depths valid on every backend).
    vec4 a = e.clipToWorld * vec4(vClip, 0.0, 1.0);
    vec4 b = e.clipToWorld * vec4(vClip, 1.0, 1.0);
    vec3 w = normalize(b.xyz / b.w - a.xyz / a.w);
    float c = e.rotation.x, s = e.rotation.y;
    vec3 d = vec3(c * w.x + s * w.z, w.y, -s * w.x + c * w.z);
    float phi = atan(d.x, d.z);
    float theta = acos(clamp(d.y, -1.0, 1.0));
    float x = (phi / (2.0 * Pi) + 0.5) * e.band.y + 1.0;
    float y = e.band.x + clamp(theta / Pi * e.band.z, 0.5, e.band.z - 0.5);
    // The explicit level keeps the seam of φ (u jumps there) off the derivative-chosen one.
    fragColor = vec4(textureLod(envAtlas, vec2(x, y) / e.atlas.xy, 0.0).rgb * e.rotation.z, 1.0);
}
