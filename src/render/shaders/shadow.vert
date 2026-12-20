#version 440
// The V4 shadow-map pass (render/v4/r2h.md R4H§4.3): a caster's depth from a
// light into its tile of the shadow atlas. The Draw block is the item's (its
// model matrix, texture transform, alpha); the light's matrix comes per map.

layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aUv;
layout(location = 3) in vec4 aColor;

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
    mat4 viewProj;  // world → the light's clip space (with the backend's clip correction)
    vec4 params;    // x ALPHA_DISCARD_THRESHOLD, y 0 opaque pass / 1 translucent pass
    vec4 range;     // x near, y far, z 1 perspective
} sm;

layout(location = 0) out vec2 vTex;

void main()
{
    vec2 src = abs(u.flags.w - 1.0) < 0.5 ? aPos.xy : aUv; // generated mappings: the vertex coordinates [I]
    vTex = vec2(dot(u.texRow0.xyz, vec3(src, 1.0)), dot(u.texRow1.xyz, vec3(src, 1.0)));
    gl_Position = sm.viewProj * (u.model * vec4(aPos, 1.0));
}
