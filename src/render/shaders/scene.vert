#version 440
// OBC Renderer: one shader for every draw item (specs/render/materials-lighting.md,
// cited RM§n). V3: classic per-vertex lighting (Gouraud, RM§2), unlit
// max(D, 0.2·A) (RM§3), white without material; V4: base colour, lit per
// fragment (RM§6). The CPU reference of the same formulas is Shading.cpp.

layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aUv;
layout(location = 3) in vec4 aColor;
layout(location = 4) in vec3 aTangent; // custom geometry (R2i, AD§3.1); zero: none

layout(std140, binding = 0) uniform Draw {
    mat4 mvp;
    mat4 model;
    mat4 normalMatrix;
    vec4 toViewer;     // world direction to the infinite viewer
    vec4 cameraPos;    // xyz camera position, w 1 perspective / 0 orthogonal
    vec4 extra;        // x: faces (PRX§1.5): sign + front = gl_FrontFacing, − the opposite; |x| − 1
                       //    bit 0 back faces culled, bit 1 V3 two-sided lighting; 0 none,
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
} u;

layout(location = 0) out vec4 vColor;
layout(location = 1) out vec2 vTex;
layout(location = 2) out vec3 vNormal;
layout(location = 3) out vec3 vWorldPos;
layout(location = 4) out vec3 vTangent; // world space
layout(location = 5) out vec4 vColorBack; // V3 two-sided lighting: the colour lit with −N (PRX§1.3)

// Classic per-vertex lighting (RM§2) with the normal n.
vec3 classicLit(vec3 n, vec3 worldPos)
{
    vec3 col = u.emission.rgb + 0.2 * u.ambient.rgb; // global ambient 0.2 (RM§2)
    vec3 v = normalize(u.toViewer.xyz);
    int count = int(u.counts.x + 0.5);
    for (int i = 0; i < count; ++i) {
        int type = int(u.lightPos[i].w + 0.5);
        vec3 L;
        float spot = 1.0;
        if (type == 3) {
            L = normalize(-u.lightDir[i].xyz);
        } else {
            L = normalize(u.lightPos[i].xyz - worldPos);
            if (type == 2) {
                float cosAngle = dot(-L, normalize(u.lightDir[i].xyz));
                float cutoff = min(u.lightDir[i].w, 90.0);
                spot = cosAngle >= cos(radians(cutoff)) ? pow(max(cosAngle, 0.0), u.lightColor[i].w) : 0.0;
            }
        }
        float nl = dot(n, L);
        if (nl <= 0.0)
            continue;
        vec3 h = normalize(L + v);
        float nh = max(dot(n, h), 0.0);
        float s = u.params.x > 0.0 ? pow(nh, u.params.x) : 1.0;
        col += spot * u.lightColor[i].rgb * (u.diffuse.rgb * nl + u.specular.rgb * s);
    }
    return clamp(col, 0.0, 1.0);
}

void main()
{
    vec4 worldPos = u.model * vec4(aPos, 1.0);
    vec3 n = normalize((u.normalMatrix * vec4(aNormal, 0.0)).xyz);
    vNormal = n;
    vWorldPos = worldPos.xyz;
    vTangent = (u.model * vec4(aTangent, 0.0)).xyz;
    vec2 src = u.flags.w > 0.5 ? aPos.xy : aUv;
    vTex = vec2(dot(u.texRow0.xyz, vec3(src, 1.0)), dot(u.texRow1.xyz, vec3(src, 1.0)));

    vec4 c = vec4(1.0);
    vec4 back = vec4(-1.0); // unset: the back face shows c
    int kind = int(u.params.z + 0.5);
    bool v4 = u.flags.x > 0.5;
    if (u.counts.z > 0.5 && u.counts.z < 1.5) {
        c = aColor; // Rectangle vertex colours replace the material
    } else if (kind == 1) {
        if (u.params.w > 0.5) {
            c = vec4(classicLit(n, worldPos.xyz), 1.0);
            if (abs(u.extra.x) > 2.5) // V3 two-sided lighting (PRX§1.3)
                back = vec4(classicLit(-n, worldPos.xyz), 1.0) * aColor;
        } else {
            c = vec4(clamp(max(u.diffuse.rgb, 0.2 * u.ambient.rgb), 0.0, 1.0), 1.0); // RM§3
        }
        c *= aColor; // Fade_Rectangle colour and alpha (RP§5)
    } else if (kind >= 2) {
        c = vec4(u.base.rgb, 1.0); // V4 materials ignore the vertex alpha (RP§5)
        if (u.counts.z > 1.5)
            c *= aColor; // per-character TFx colour / alpha (PB4A§2.6)
    } else {
        c = aColor; // no material: white unlit (RM§1), times the vertex colour
    }
    vColor = c;
    vColorBack = back.x < -0.5 ? c : back;
    gl_Position = u.mvp * vec4(aPos, 1.0);
    gl_Position.z -= u.extra.y * gl_Position.w;
    gl_Position.xy += u.glowOffset.xy * gl_Position.w; // a Glow splat (PB4F§1)
}
