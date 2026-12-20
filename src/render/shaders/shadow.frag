#version 440
// The V4 shadow-map pass (R4H§4.3): texels of a caster whose colour-texture
// alpha is below SHADOWMAPS*ALPHA_DISCARD_THRESHOLD cast nothing [D]. Pass 0 writes the depth of the opaque texels; pass 1
// (R4H§4.3a) the translucent ones: transmittance 1 − α (multiplied) and their
// normalized linear depth (the nearest kept).

layout(location = 0) in vec2 vTex;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform Draw {
    mat4 mvp;
    mat4 model;
    mat4 normalMatrix;
    vec4 toViewer;     // world direction to the infinite viewer
    vec4 cameraPos;    // xyz camera position, w 1 perspective / 0 orthogonal
    vec4 extra;        // x: faces (PRX§1.5; scene.vert): sign the front's gl_FrontFacing, |x| − 1 bit 0 cull,
                       // y: depth bias by draw order (later wins at equal depth)
    vec4 ambient;
    vec4 diffuse;
    vec4 specular;
    vec4 emission;
    vec4 base;         // V4 base colour
    vec4 v4diffuse;
    vec4 params;       // x shininess, y item alpha, z material (0 white, 1 classic, 2 Phong, 3 PBR), w lit
    vec4 flags;        // x V4, y textured, z environment (0 modulate, 1 decal, 2 blend, 3 add), w linear mapping
    vec4 texRow0;      // st = (dot(row0.xyz, (src, 1)), dot(row1.xyz, (src, 1)))
    vec4 texRow1;
    vec4 constColor;
    vec4 counts;       // x classic lights, y V4 lights, z vertex colour replaces, w id pass
    vec4 idColor;
    vec4 lightPos[8];   // w: type (1 local, 2 spot, 3 infinite)
    vec4 lightDir[8];   // w: spot cutoff (degrees)
    vec4 lightColor[8]; // w: spot exponent
    vec4 v4LightDir[4];  // R1 leftovers, unused (the V4 lights are the V4Lights block of scene.frag)
    vec4 v4LightColor[4];
    vec4 stageA;       // the lit V4 material parameters since R2 (names of the stage template v1 kept; see scene.frag)
    vec4 stageB;
    vec4 stageC;
    vec4 stageInfo;
    // B4f (specs/plugins/b4f.md PB4F), appended to the block (precompiled
    // stage packs see the 1024-byte prefix only):
    vec4 clipPlanes[6]; // world planes, keep dot(xyz, p) + w >= 0 (Clipper, §2)
    vec4 b4f;           // x clip plane count, y screen rectangle on, z Glow splat, w projection (0 off, 1 multiply, 2 replace)
    vec4 screenRect;    // framebuffer pixels x0 y0 x1 y1 (gl_FragCoord space) of a Window Mask (§7)
    vec4 glowColor;     // the splat's additive colour (Glow, §1)
    vec4 glowOffset;    // xy: the splat's offset in NDC
    mat4 projector;     // world → projector clip space (Projector, §9)
    // Classic multitexturing (MTX; scene.vert / scene.frag), unused here: the block matches theirs.
    vec4 mtx;
    vec4 mtxUnit;
    vec4 mtxRow0[3];
    vec4 mtxRow1[3];
    vec4 mtxParams[3];
    vec4 mtxFormat;
} u;

layout(std140, binding = 2) uniform ShadowMap {
    mat4 viewProj;
    vec4 params; // x ALPHA_DISCARD_THRESHOLD, y 0 opaque pass / 1 translucent pass
    vec4 range;  // x near, y far, z 1 perspective
} sm;

layout(binding = 1) uniform sampler2D tex;

void main()
{
    // The threshold cuts texture alpha (cut-outs); the item's alpha (Alpha
    // plugin, material alpha) only thins the shadow, so a fading object's
    // shadow fades with it (R4H§4.3a).
    float ta = u.flags.y > 0.5 ? texture(tex, vec2(vTex.x, 1.0 - vTex.y)).a : 1.0;
    if (ta < sm.params.x)
        discard;
    float a = u.params.y * ta;
    if (a <= 1.0 / 255.0)
        discard;
    // At or above this a texel is opaque (8-bit alpha 254 or more).
    bool translucent = a < 0.996;
    if (sm.params.y < 0.5) {
        if (translucent)
            discard;
        fragColor = vec4(1.0);
        return;
    }
    if (!translucent)
        discard;
    float ndc = gl_FragCoord.z * 2.0 - 1.0;
    float n = sm.range.x, f = sm.range.y;
    float dist = sm.range.z > 0.5 ? 2.0 * n * f / (f + n - ndc * (f - n)) : n + gl_FragCoord.z * (f - n);
    fragColor = vec4(vec3(1.0 - a), clamp((dist - n) / max(f - n, 1e-6), 0.0, 1.0));
}
