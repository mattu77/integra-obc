#version 440
// The geometry pre-pass of the V4 post effects (v4/README.md §3 step 3): the
// opaque items' view-space normal (xyz, facing the viewer) and view depth
// (w, > 0; 0 where nothing was drawn) into a single-sample target, the input
// of SSAO (v4/postfx-v4.md R4P§1) and the later screen-space passes. Normal
// maps are not applied [I]. Compiled a second time with OBC_SSR
// (prepass_ssr.frag.qsb) for frames with SSR (R4P§2): a second target gets
// the trace roughness (r) and REFLECTIVE (g) of the Draw block's v4LightDir[2],
// a third (R32F) the view depth alone, which the ray march reads.

layout(location = 0) in vec4 vColor;
layout(location = 1) in vec2 vTex;
layout(location = 2) in vec3 vNormal;
layout(location = 3) in vec3 vWorldPos;

layout(location = 0) out vec4 fragData;
#ifdef OBC_AO_LAYER
// The SSAO layer of semi-transparent surfaces (R4P§1.1): in front of the
// opaque layer only; r the item's alpha.
layout(location = 1) out vec4 fragAlpha;
layout(binding = 2) uniform sampler2D opaqueLayer;
#endif
#ifdef OBC_SSR
layout(location = 1) out vec4 fragMaterial;
layout(location = 2) out vec4 fragDepth;
#endif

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

layout(std140, binding = 1) uniform PrePass {
    mat4 view; // world → camera
} pre;

void main()
{
    // B4f: clipper planes and the Window Mask rectangle (PB4F§2, §7).
    for (int i = 0; i < int(u.b4f.x + 0.5); ++i)
        if (dot(u.clipPlanes[i].xyz, vWorldPos) + u.clipPlanes[i].w < 0.0)
            discard;
    if (u.b4f.y > 0.5 && (gl_FragCoord.x < u.screenRect.x || gl_FragCoord.x >= u.screenRect.z
                          || gl_FragCoord.y < u.screenRect.y || gl_FragCoord.y >= u.screenRect.w))
        discard;
    vec3 toEye = u.cameraPos.w > 0.5 ? u.cameraPos.xyz - vWorldPos : u.toViewer.xyz;
    vec3 n = normalize(vNormal);
    float facing = dot(n, normalize(toEye));
    // Culled back faces (PRX§1.5) are not in the pre-pass (as the colour pass).
    if (u.extra.x != 0.0 && (int(abs(u.extra.x) + 0.5) - 1) % 2 == 1 && gl_FrontFacing != (u.extra.x > 0.0))
        discard;
    if (facing < 0.0)
        n = -n;
    vec4 p = pre.view * vec4(vWorldPos, 1.0);
    fragData = vec4(normalize(mat3(pre.view) * n), max(-p.z, 1e-6));
#ifdef OBC_AO_LAYER
    float od = texelFetch(opaqueLayer, ivec2(gl_FragCoord.xy), 0).w;
    if (od > 0.0 && fragData.w >= od * (1.0 - 1e-4))
        discard;
    fragAlpha = vec4(clamp(u.params.y, 0.0, 1.0));
#endif
#ifdef OBC_SSR
    fragMaterial = vec4(u.v4LightDir[2].y, u.v4LightDir[2].x, 0.0, 1.0);
    fragDepth = vec4(fragData.w);
#endif
}
