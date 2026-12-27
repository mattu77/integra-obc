#version 440
// OBC Renderer: one shader for every draw item (specs/render/materials-lighting.md,
// cited RM§n). V3: classic per-vertex lighting (Gouraud, RM§2), unlit
// colour in u.base (RM§3), white without material; V4: base colour, lit per
// fragment (RM§6). The CPU reference of the same formulas is Shading.cpp.

#ifdef OBC_PARTICLE
// Particle sets of plugins (SDK ABI 1.22, SKA§34.1; the variants scene_particle / scene_particle_mt): one
// instanced quad per particle. Binding 0 is the unit quad, binding 1 one record per particle; the quad's
// axes are u.projector[0] / [1] (camera-facing or the set's plane, in the item's space). The usual vertex
// inputs are made from them at the start of main.
layout(location = 0) in vec2 pCorner;  // the unit quad's corner, −0.5 … 0.5 (y up)
layout(location = 1) in vec4 pCenter;  // xyz the centre, w the rotation (radians, counter-clockwise)
layout(location = 2) in vec4 pSize;    // x width, y height, z atlas tile, w birth index
layout(location = 3) in vec4 pColor;   // straight colour and alpha
layout(location = 4) in vec4 pAttr;    // x random, y normalised age, z age (s)
// the atlas: u.projector[2].xy = tiles across, down
vec3 aPos;
vec3 aNormal;
vec2 aUv;
vec4 aColor;
vec3 aTangent;
#else
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aUv;
layout(location = 3) in vec4 aColor;
#endif
#if defined(OBC_SHARP)
// Sharp text (specs/render/text-v4.md TV§7.1; SharpText.h, SharpVertex): one quad per glyph.
layout(location = 4) in vec4 aGlyph; // xy: the corner in em units of the glyph, zw: column and row of its record in the curve texture
layout(location = 5) in vec4 aAxisX; // xyz: one em along the glyph's x axis in object space, w: −1 left / +1 right corner
layout(location = 6) in vec4 aAxisY; // xyz: one em along its y axis, w: −1 bottom / +1 top corner
#elif !defined(OBC_PARTICLE)
layout(location = 4) in vec3 aTangent; // custom geometry (R2i, AD§3.1); zero: none
#endif

layout(std140, binding = 0) uniform Draw {
    mat4 mvp;
    mat4 model;
    mat4 normalMatrix;
    vec4 toViewer;     // world direction to the infinite viewer; w: 1 the vertex colour of a material-less V4 item is a display value (V4 text)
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
    vec4 flags;        // x V4, y textured, z environment (0 modulate, 1 decal, 2 blend, 3 add, 4 add signed, 5 replace),
                       // w mapping (0 vertex, 1 linear, 3 sphere, 4 spheric, 5 cylindric, 6 cube; RT§2.6)
    vec4 texRow0;      // st = (dot(row0.xyz, (src, 1)), dot(row1.xyz, (src, 1)))
    vec4 texRow1;
    vec4 constColor;
    vec4 counts;       // x classic lights, y V4 lights, z vertex colour (1 replaces the material, 2 tints a V4 material,
                       //    3 classic: vertices with a zero normal are flat in their own colour), w id pass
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
    // Classic multitexturing (render/multitexture.md MTX§4, §5), appended:
    vec4 mtx;           // x further texture units (0 … 3), y the material alpha of a unit chain (< 0: none),
                        // z, w INTERPOLATE factor and operand of the lowest unit (scene.frag)
    vec4 mtxUnit;       // the texel holding unit 1 … 4 (0 the lowest unit, 1 … 3 the further ones; −1 none)
    vec4 mtxRow0[3];    // per further unit: st = (dot(row0.xyz, (src, 1)), dot(row1.xyz, (src, 1)))
    vec4 mtxRow1[3];
    vec4 mtxParams[3];  // x environment, y mapping (as flags.w), z INTERPOLATE factor, w operand
    vec4 mtxFormat;     // xyz the further units' image formats (RT§2.5.1)
} u;

layout(location = 0) out vec4 vColor;
layout(location = 1) out vec2 vTex;
layout(location = 2) out vec3 vNormal;
layout(location = 3) out vec3 vWorldPos;
layout(location = 4) out vec3 vTangent; // world space
layout(location = 5) out vec4 vColorBack; // V3 two-sided lighting: the colour lit with −N (PRX§1.3)
#ifdef OBC_SHARP
layout(location = 6) out vec2 vEm;         // the fragment's place in the glyph, em units
layout(location = 7) flat out vec2 vRecord; // column and row of the glyph's record
#endif
layout(location = 8) out vec3 vReflect;    // classic CUBE mapping: the reflection vector, per vertex (RT§2.6)
// The further classic texture units (MTX§4) are in the OBC_MULTITEXTURE variant only (scene_mt.vert,
// with scene_mt.frag and the shader-plugin stages): a drawing with one unit keeps the plain one.
#ifdef OBC_MULTITEXTURE
layout(location = 9) out vec4 vTexUnits;   // the further texture units' coordinates: xy the first, zw the second (MTX§4)
layout(location = 10) out vec2 vTexUnit3;  // the third
// The stage template 5 particle input (SKA§34.3): random, normalised age, age, birth index; 0 for other
// drawings (the variant also serves the shader-plugin stages).
layout(location = 11) flat out vec4 vParticle;
layout(location = 12) out vec2 vSprite; // the sprite's own uv 0 … 1 (the stage's object_uv of a particle)
#endif

// The source of a classic mapping (RT§2.2, §2.6) before the texture transform: object xy
// (LINEAR), the vertex uv (VERTEX), or the generated one; CUBE leaves the reflection in `r`.
vec2 classicSource(int mapping, vec3 pos, vec3 n, vec4 worldPos, out vec3 r)
{
    r = vec3(0.0, 0.0, 1.0);
    if (mapping < 3)
        return mapping == 1 ? pos.xy : aUv;
    // The eye vector and the reflection in world space (= eye space for the measured,
    // unrotated camera [I]).
    vec3 e = u.cameraPos.w > 0.5 ? normalize(worldPos.xyz - u.cameraPos.xyz) : -normalize(u.toViewer.xyz);
    vec3 rr = e - 2.0 * dot(n, e) * n;
    const float TwoPi = 6.28318530718;
    const float OnePi = 3.14159265359;
    if (mapping == 3) { // SPHERE: the OpenGL sphere map (t scaled by w/h in the second row)
        float m = 2.0 * sqrt(rr.x * rr.x + rr.y * rr.y + (rr.z + 1.0) * (rr.z + 1.0));
        return vec2(rr.x / m + 0.5, rr.y / m + 0.5);
    }
    if (mapping == 4 || mapping == 5) {
        // SPHERIC / CYLINDRIC: object-space angle; s = atan2(x, z)/2π + 0.5 taken in
        // (−0.5, 0.5] (the flat Rectangle's vertices interpolate across 0, RT§2.6).
        float s = atan(-pos.x, -pos.z) / TwoPi;
        float len = length(pos);
        float t = mapping == 4 ? (len > 0.0 ? asin(clamp(pos.y / len, -1.0, 1.0)) / OnePi + 0.5 : 0.5) : pos.y;
        return vec2(s, t);
    }
    r = rr;
    return vec2(0.0); // CUBE: the reflection vector, looked up per fragment
}

// Classic per-vertex lighting (RM§2) with the normal n and the material's ambient and
// diffuse colours.
vec3 classicLit(vec3 n, vec3 worldPos, vec3 ambient, vec3 diffuse)
{
    vec3 col = u.emission.rgb + 0.2 * ambient; // global ambient 0.2 (RM§2)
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
        col += spot * u.lightColor[i].rgb * (diffuse * nl + u.specular.rgb * s);
    }
    return clamp(col, 0.0, 1.0);
}

void main()
{
#ifdef OBC_PARTICLE
    {
        vec3 ax = u.projector[0].xyz, ay = u.projector[1].xyz;
        float c = cos(pCenter.w), s = sin(pCenter.w);
        vec2 q = pCorner * pSize.xy;
        vec2 r = vec2(c * q.x - s * q.y, s * q.x + c * q.y);
        aPos = pCenter.xyz + ax * r.x + ay * r.y;
        aNormal = normalize(cross(ax, ay));
        vec2 f = pCorner + 0.5; // 0 … 1 across the quad, y up
        vec2 tiles = max(floor(u.projector[2].xy + 0.5), vec2(1.0));
        float tile = mod(floor(pSize.z + 0.5), tiles.x * tiles.y);
        vec2 cell = vec2(mod(tile, tiles.x), floor(tile / tiles.x)); // from the top-left
        // vTex as a mesh's uv (the fragment stage samples t = 1 − v): the tile's top at the quad's top.
        aUv = vec2((cell.x + f.x) / tiles.x, 1.0 - (cell.y + 1.0 - f.y) / tiles.y);
        aColor = pColor;
        aTangent = ax;
    }
#endif
#ifdef OBC_SHARP
    // The quad covers the outline's box; the pixels of the edge's antialiasing lie up to half a
    // pixel outside it (and a multisampled pixel is drawn when the quad covers any of its
    // samples). So each corner moves outwards along the glyph's axes by 1.5 pixels, found from
    // the screen-space derivative of the two axes at the corner; at most one em (a glyph seen
    // edge-on). u.stageInfo.yz is the frame size.
    vec3 pos = aPos;
    vec2 em = aGlyph.xy;
    {
        vec4 p0 = u.mvp * vec4(aPos, 1.0);
        vec4 dx = u.mvp * vec4(aAxisX.xyz, 0.0), dy = u.mvp * vec4(aAxisY.xyz, 0.0);
        if (p0.w > 1e-6) {
            vec2 halfFrame = 0.5 * u.stageInfo.yz;
            vec2 sx = (dx.xy * p0.w - p0.xy * dx.w) / (p0.w * p0.w) * halfFrame; // pixels per em along x
            vec2 sy = (dy.xy * p0.w - p0.xy * dy.w) / (p0.w * p0.w) * halfFrame;
            float area = max(abs(sx.x * sy.y - sx.y * sy.x), 1e-12);
            vec2 pad = min(1.5 * vec2(length(sy), length(sx)) / area, vec2(1.0)) * vec2(aAxisX.w, aAxisY.w);
            pos += aAxisX.xyz * pad.x + aAxisY.xyz * pad.y;
            em += pad;
        }
    }
    vEm = em;
    vRecord = aGlyph.zw;
    vec3 aTangent = vec3(0.0);
#else
    vec3 pos = aPos;
#endif
    vec4 worldPos = u.model * vec4(pos, 1.0);
    // A text's shadow in the text's own draw item (TE§14): its vertices carry no normal and are
    // drawn in their vertex colour alone, unlit, whatever the item's material.
    // Vertex colour modes (u.counts.z): 1 replaces the material, 2 tints a V4 material, 3 flat
    // shadow vertices, 4 the colour is a lit classic material's ambient and diffuse (a lit
    // text in a colour of its own, TE§4.2: its specular term stays untinted), 5 = 3 and 4.
    bool flatVertex = (u.counts.z > 2.5 && u.counts.z < 3.5 || u.counts.z > 4.5) && dot(aNormal, aNormal) < 0.25;
    bool vertexMaterial = u.counts.z > 3.5;
    vec3 n = flatVertex ? vec3(0.0, 0.0, 1.0) : normalize((u.normalMatrix * vec4(aNormal, 0.0)).xyz);
    vNormal = n;
    vWorldPos = worldPos.xyz;
    vTangent = (u.model * vec4(aTangent, 0.0)).xyz;
    // Classic texture coordinates (RT§2.2, §2.6), per vertex and interpolated.
    int mapping = int(u.flags.w + 0.5);
    vec3 r;
    vec2 src = classicSource(mapping, pos, n, worldPos, r);
    vReflect = r;
    vTex = vec2(dot(u.texRow0.xyz, vec3(src, 1.0)), dot(u.texRow1.xyz, vec3(src, 1.0)));
#ifdef OBC_MULTITEXTURE
    // The further texture units, each with its own mapping and transform (MTX§4).
    vTexUnits = vec4(0.0);
    vTexUnit3 = vec2(0.0);
#ifdef OBC_PARTICLE
    vParticle = vec4(pAttr.xyz, pSize.w);
    vSprite = pCorner + 0.5;
#else
    vParticle = vec4(0.0);
    vSprite = vec2(0.0);
#endif
    int further = int(u.mtx.x + 0.5);
    for (int k = 0; k < 3; ++k) {
        if (k >= further)
            break;
        vec2 us = classicSource(int(u.mtxParams[k].y + 0.5), pos, n, worldPos, r);
        vec2 st = vec2(dot(u.mtxRow0[k].xyz, vec3(us, 1.0)), dot(u.mtxRow1[k].xyz, vec3(us, 1.0)));
        if (k == 0)
            vTexUnits.xy = st;
        else if (k == 1)
            vTexUnits.zw = st;
        else
            vTexUnit3 = st;
    }
#endif

    vec4 c = vec4(1.0);
    vec4 back = vec4(-1.0); // unset: the back face shows c
    int kind = int(u.params.z + 0.5);
    bool v4 = u.flags.x > 0.5;
    if (u.counts.z > 0.5 && u.counts.z < 1.5) {
        c = aColor; // Rectangle vertex colours replace the material
    } else if (kind == 1) {
        if (u.params.w > 0.5 && vertexMaterial) {
            c = vec4(classicLit(n, worldPos.xyz, aColor.rgb, aColor.rgb), aColor.a);
            if (abs(u.extra.x) > 2.5)
                back = vec4(classicLit(-n, worldPos.xyz, aColor.rgb, aColor.rgb), aColor.a);
        } else {
            if (u.params.w > 0.5) {
                c = vec4(classicLit(n, worldPos.xyz, u.ambient.rgb, u.diffuse.rgb), 1.0);
                if (abs(u.extra.x) > 2.5) // V3 two-sided lighting (PRX§1.3)
                    back = vec4(classicLit(-n, worldPos.xyz, u.ambient.rgb, u.diffuse.rgb), 1.0) * aColor;
            } else {
                c = vec4(clamp(u.base.rgb, 0.0, 1.0), 1.0); // RM§3: the stored colour, or max(D, 0.2·A) (Shading.cpp)
            }
            c *= aColor; // Fade_Rectangle colour and alpha (RP§5)
        }
    } else if (kind >= 2) {
        c = vec4(u.base.rgb, 1.0); // V4 materials ignore the vertex alpha (RP§5)
        if (u.counts.z > 1.5)
            c *= aColor; // per-character TFx colour / alpha (PB4A§2.6)
    } else {
        c = aColor; // no material: white unlit (RM§1), times the vertex colour
        // A V4 text without a material shows its colour as stored (TV§7.3, §14.1 D): the value
        // is undone here for the output curve of the V4 pipeline (exponent 1 / 2.2, Shading.h).
        if (v4 && u.toViewer.w > 0.5)
            c.rgb = pow(max(c.rgb, vec3(0.0)), vec3(2.2));
    }
    if (flatVertex) {
        c = aColor;
        back = vec4(-1.0);
    }
    vColor = c;
    vColorBack = back.x < -0.5 ? c : back;
    gl_Position = u.mvp * vec4(pos, 1.0);
    gl_Position.z -= u.extra.y * gl_Position.w;
    gl_Position.xy += u.glowOffset.xy * gl_Position.w; // a Glow splat (PB4F§1)
}
