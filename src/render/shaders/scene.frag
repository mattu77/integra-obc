#version 440
// OBC Renderer fragment stage: texture combination (textures.md §2.5, §3.3),
// V4 lighting (v4/materials.md R4M, v4/lights.md R4L), the hook of
// shader-plugin stages (specs/plugins/sdk/api.md SKA§10.2; this file is the
// stage template v1 the SDK installs), alpha and premultiplication (§5). The
// V3 path is unchanged by R2 (testing.md R4X§4).

layout(location = 0) in vec4 vColor;
layout(location = 1) in vec2 vTex;
layout(location = 2) in vec3 vNormal;
layout(location = 3) in vec3 vWorldPos;
layout(location = 4) in vec3 vTangent;
layout(location = 5) in vec4 vColorBack; // V3 two-sided lighting: lit with −N (PRX§1.3)
layout(location = 8) in vec3 vReflect;   // classic CUBE mapping: the reflection vector (scene.vert)
// The further classic texture units (MTX§4, §5): the OBC_MULTITEXTURE variant (scene_mt.frag, with
// scene_mt.vert) and the shader-plugin stages; a drawing with one unit keeps the plain variant.
#if defined(OBC_STAGE) && !defined(OBC_MULTITEXTURE)
#define OBC_MULTITEXTURE
#endif
#ifdef OBC_MULTITEXTURE
layout(location = 9) in vec4 vTexUnits;  // the further texture units' coordinates (MTX§4): xy, zw
layout(location = 10) in vec2 vTexUnit3; // and the third
#endif
#ifdef OBC_STAGE
layout(location = 11) flat in vec4 vParticle; // stage template 5: a particle's random, normalised age, age, index
layout(location = 12) in vec2 vSprite;        // and the sprite's own uv
#endif
#ifdef OBC_SHARP
// Sharp text (specs/render/text-v4.md TV§7.1): the variants scene_sharp / scene_sharp_ext.
layout(location = 6) in vec2 vEm;          // the fragment's place in the glyph, em units
layout(location = 7) flat in vec2 vRecord; // column and row of the glyph's record in the curve texture
#endif

layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform Draw {
    mat4 mvp;
    mat4 model;
    mat4 normalMatrix;
    vec4 toViewer;
    vec4 cameraPos;
    vec4 extra;
    vec4 ambient;      // V4 Phong: AMBIENT_COLOR × AMBIENT_INTENSITY
    vec4 diffuse;
    vec4 specular;     // V4 Phong: SPECULAR_COLOR × SPECULAR_INTENSITY
    vec4 emission;
    vec4 base;
    vec4 v4diffuse;    // V4 Phong: DIFFUSE_COLOR × DIFFUSE_INTENSITY
    vec4 params;       // x shininess, y item alpha, z material (0 white, 1 classic, 2 Phong, 3 PBR), w lit
    vec4 flags;
    vec4 texRow0;
    vec4 texRow1;
    vec4 constColor;
    vec4 counts;       // x classic lights, y V4 lights, z vertex colour replaces, w id pass
    vec4 idColor;
    vec4 lightPos[8];
    vec4 lightDir[8];
    vec4 lightColor[8];
    vec4 v4LightDir[4];   // [0]: PBR image-based lighting (R4E): cos θ, sin θ of the rotation, intensity scale;
                          // [1]: PBR alpha Fresnel (R4M§6): x ALPHA_FRESNEL_POWER (0: off), yz ALPHA_FRESNEL_RANGE;
                          // [2]: SSR (R4P§2); [3]: refraction (R4H§3): x REFRACTIVE_INDEX (0: off), y material environment intensity
    vec4 v4LightColor[4];
    // The names of the stage template v1 are kept (precompiled stage packs of
    // shader plugins link against this block on GL); since R2 they carry the
    // lit V4 material parameters (R4M), see Renderer.cpp DrawUniforms:
    vec4 stageA;       // x roughness offset, y roughness scale, z metallic offset, w metallic scale
    vec4 stageB;       // x normal-map intensity, y AO intensity, z BASE_COLOR_SRGB, w slot mask (1 normal/ambient, 2 roughness/diffuse, 4 metallic/specular, 8 AO, 16 emissive)
    vec4 stageC;       // emissive colour × intensity (× factor)
    vec4 stageInfo;
    // B4f (specs/plugins/b4f.md PB4F), appended to the block (precompiled
    // stage packs see the 1024-byte prefix only):
    vec4 clipPlanes[6]; // world planes, keep dot(xyz, p) + w >= 0 (Clipper, §2)
    vec4 b4f;           // x clip plane count, y screen rectangle on, z Glow splat, w projection (0 off, 1 multiply, 2 replace)
    vec4 screenRect;    // framebuffer pixels x0 y0 x1 y1 (gl_FragCoord space) of a Window Mask (§7)
    vec4 glowColor;     // the splat's additive colour (Glow, §1)
    vec4 glowOffset;    // xy: the splat's offset in NDC; z V4 Expert render mode output (0 premultiplied,
                        // 1 straight colour, 2 advanced equation w over maskTex, expert-blending.md XB§4)
    mat4 projector;     // world → projector clip space (Projector, §9)
    // Classic multitexturing (render/multitexture.md MTX§4, §5), appended (scene.vert):
    vec4 mtx;           // x further texture units (0 … 3), y the material alpha a unit chain starts from
                        // (< 0: no chain, the item alpha holds it), z, w the lowest unit's INTERPOLATE
                        // factor and operand (−1 the previous result, 0 … 3 a texel, 4 white)
    vec4 mtxUnit;       // the texel holding unit 1 … 4 (0 the lowest unit at `tex`, 1 … 3 slot0 … slot2; −1 none)
    vec4 mtxRow0[3];    // [0].w: the part of the material alpha the item alpha applies after a stage
    vec4 mtxRow1[3];
    vec4 mtxParams[3];  // per further unit: x environment, y mapping, z INTERPOLATE factor, w operand
    vec4 mtxFormat;     // xyz the further units' image formats (RT§2.5.1), w the material alpha
} u;

// The V4 lights of the frame (R4L): per light position (w: 1 directional,
// 2 point, 3 spot, 4 area), travel direction (w: RADIUS),
// COLOR × INTENSITY (w: DIFFUSE_INTENSITY), cos of the half cone angles
// (x inner, y outer; area: the half sizes), SPECULAR_INTENSITY (z), LTC (w),
// the local x axis (area).
layout(std140, binding = 4) uniform V4Lights {
    vec4 pos[32];
    vec4 dir[32];
    vec4 color[32];
    vec4 cone[32];
    vec4 axis[32];
    // The environment (R4E§3): x prefilter levels (0: none), y K_d, zw atlas
    // size; per level its atlas band (top row, width, height); the SH9
    // irradiance coefficients.
    vec4 envParams;
    vec4 envBand[11];
    vec4 envSh[9];
    // SSAO (R4P§1): x 1 when the frame has an AO texture (binding 12), yz 1 / frame size.
    vec4 ssao;
    // SSR (R4P§2): x 1 when the frame has a reflection texture (binding 13), y STRENGTH, zw 1 / frame size.
    vec4 ssr;
    // Fog (render/v4/r2h.md R4H§5): x mode + 1 (0: off), y INTENSITY, z START, w LENGTH; fogColor rgb, w DENSITY.
    vec4 fog;
    vec4 fogColor;
} lights;

#ifdef OBC_EXTENDED
// Shadow maps (render/v4/r2h.md R4H§4.3; QUESTIONS.md, notes R2h part 2),
// a block of the extended variant only: per light x its first map + 1 (0:
// none), y its map count, z its shadow slot; per slot x the light, y
// SHADOW_LIGHT_MASK, z PURE_SHADOW_LIGHT; params x the slot count, y the PCF
// radius in texels (0, 1, 2), zw 1 / atlas size; params2 x 1 where the atlas
// rows grow downwards (y-down framebuffers); per map its light clip matrix
// (OpenGL convention), its atlas tile (uv x0, y0, w, h), its range (x the
// cascade's far view depth, y near, z far, w 1 perspective).
layout(std140, binding = 17) uniform Shadows {
    vec4 light[32];
    vec4 slot[4];
    vec4 params;
    vec4 params2;
    mat4 matrix[24];
    vec4 tile[24];
    vec4 range[24];
} sh;
#endif

layout(binding = 1) uniform sampler2D tex;      // colour slot (V4) / classic texture
layout(binding = 2) uniform sampler2D maskTex;  // shader-plugin stage texture; V4 advanced render modes: the destination
// Further V4 slots (R4M§2.1, §3): PBR normal / roughness / metallic / AO / emissive,
// Phong ambient / diffuse / specular / – / emissive.
layout(binding = 5) uniform sampler2D slot0;
layout(binding = 6) uniform sampler2D slot1;
layout(binding = 7) uniform sampler2D slot2;
layout(binding = 8) uniform sampler2D slot3;
layout(binding = 9) uniform sampler2D slot4;
// Image-based lighting (R4E§3): the prefiltered levels as bands of one atlas
// (one wrap column either side), the split-sum DFG terms (x N·V, y roughness)
// in the upper half (b: the LTC magnitude), the LTC inverse matrices of area
// lights (R4L§5.1) in the lower half.
layout(binding = 10) uniform sampler2D envAtlas;
layout(binding = 11) uniform sampler2D dfgTable;
// The frame's screen-space ambient occlusion (R4P§1; white without SSAO).
layout(binding = 12) uniform sampler2D ssaoTex;
// The frame's screen-space reflection (R4P§2): radiance × weight, weight (white without SSR).
layout(binding = 13) uniform sampler2D ssrTex;
#ifdef OBC_EXTENDED
// The extended variant (scene_ext.frag.qsb, R2h part 2): items with Texture
// Slot layers and frames with shadow maps. The plain variant has neither the
// bindings nor the code: three more samplers per draw cost recording time,
// the shadow lookups registers (R4F; QUESTIONS.md, notes R2h part 2).
// Texture Slot layers (specs/plugins/ts.md PTS§5), stored order: the slot
// images in one atlas and five parameter texels per layer (Renderer.cpp
// TextureSlotImages); a 1 × 1 white parameter texture means none.
layout(binding = 14) uniform sampler2D layerAtlas;
layout(binding = 15) uniform sampler2D layerParams;
// The frame's shadow-map atlas (R4H§4.3; depth, white without shadows).
layout(binding = 16) uniform sampler2D shadowAtlas;
// Its translucent layer (R4H§4.3a): rgb the transmittance of the translucent
// casters, a the nearest one's normalized linear depth (white: none).
layout(binding = 18) uniform sampler2D shadowTrans;
#endif

#ifdef OBC_SHARP
// The curve store of Sharp text (SharpText.h, SharpGlyphs): RGBA32F, 1024 texels per row.
layout(binding = 19) uniform sampler2D sharpCurves;

vec4 sharpTexel(int i)
{
    return texelFetch(sharpCurves, ivec2(i & 1023, i >> 10), 0);
}

// The root classes of a curve against the ray from the pixel (Lengyel 2017): bit 0 the root
// t1 counts, bit 1 the root t2; from the signs of the three ordinates.
int sharpRoots(float y1, float y2, float y3)
{
    int shift = (y1 > 0.0 ? 2 : 0) + (y2 > 0.0 ? 4 : 0) + (y3 > 0.0 ? 8 : 0);
    return (0x2E74 >> shift) & 3;
}

// One ray of sharpCoverage(): along x (`vertical` false) or along y, through `o` — the middle of
// the pixel's chord on the ray, as (along, across) the ray's axis — over the curves of its band
// (`band`: the record's band entry); `scale` = 1 / the chord's length. x: the signed share of
// the chord inside the outline, y: how near the crossings are to the chord's middle (0 … 1).
vec2 sharpRay(int L, int band, vec2 o, float scale, bool vertical)
{
    vec4 entry = sharpTexel(L + 2 + band);
    int first = L + int(entry.x + 0.5), count = int(entry.y + 0.5);
    float cov = 0.0, wgt = 0.0;
    for (int i = 0; i < count; ++i) {
        vec4 c12 = sharpTexel(first + 2 * i);
        vec2 c3 = sharpTexel(first + 2 * i + 1).xy;
        vec2 q1 = vertical ? c12.yx : c12.xy, q2 = vertical ? c12.wz : c12.zw, q3 = vertical ? c3.yx : c3.xy;
        vec2 p1 = q1 - o, p2 = q2 - o, p3 = q3 - o;
        if (max(max(p1.x, p2.x), p3.x) * scale < -0.5)
            break; // sorted by falling largest coordinate along the ray: the rest is behind the pixel
        int code = sharpRoots(p1.y, p2.y, p3.y);
        if (code == 0)
            continue;
        vec2 a = q1 - 2.0 * q2 + q3, b = q1 - q2;
        float t1, t2;
        if (abs(a.y) < 1.0 / 65536.0) {
            t1 = t2 = p1.y * 0.5 / b.y;
        } else {
            float d = sqrt(max(b.y * b.y - a.y * p1.y, 0.0)), ra = 1.0 / a.y;
            t1 = (b.y - d) * ra;
            t2 = (b.y + d) * ra;
        }
        float r1 = ((a.x * t1 - b.x * 2.0) * t1 + p1.x) * scale, r2 = ((a.x * t2 - b.x * 2.0) * t2 + p1.x) * scale;
        if ((code & 1) != 0) {
            cov += clamp(r1 + 0.5, 0.0, 1.0);
            wgt = max(wgt, clamp(1.0 - abs(r1) * 2.0, 0.0, 1.0));
        }
        if (code > 1) {
            cov -= clamp(r2 + 0.5, 0.0, 1.0);
            wgt = max(wgt, clamp(1.0 - abs(r2) * 2.0, 0.0, 1.0));
        }
    }
    // Seen along y the outline turns the other way.
    return vec2(vertical ? -cov : cov, wgt);
}

// The pixel in the glyph's plane is the parallelogram of a (one pixel step along the screen's
// x, em units) and b (one along its y) about its centre; both as (along, across) a ray's axis.
// The ray `across` from the centre meets it in a chord: x its middle along the axis, y its
// length (0: the ray misses the pixel).
vec2 sharpChord(vec2 a, vec2 b, float across)
{
    // The points u·a + v·b, |u|, |v| ≤ ½, with u·a.y + v·b.y = across: u = u0 + t·b.y, v = v0 − t·a.y.
    float n = max(a.y * a.y + b.y * b.y, 1e-30);
    float u0 = across * a.y / n, v0 = across * b.y / n;
    float t0 = -1e30, t1 = 1e30;
    if (abs(b.y) > 1e-30) {
        float lo = (-0.5 - u0) / b.y, hi = (0.5 - u0) / b.y;
        t0 = max(t0, min(lo, hi));
        t1 = min(t1, max(lo, hi));
    } else if (abs(u0) > 0.5) {
        t1 = t0;
    }
    if (abs(a.y) > 1e-30) {
        float lo = (-0.5 - v0) / -a.y, hi = (0.5 - v0) / -a.y;
        t0 = max(t0, min(lo, hi));
        t1 = min(t1, max(lo, hi));
    } else if (abs(v0) > 0.5) {
        t1 = t0;
    }
    float det = b.y * a.x - a.y * b.x;
    return vec2(u0 * a.x + v0 * b.x + det * (t0 + t1) * 0.5, t1 > t0 ? abs(det) * (t1 - t0) : 0.0);
}

// The coverage of this pixel by its glyph, from the outline's quadratic curves (TV§7.1):
// SHARP_RAYS rays along each em axis, spread evenly over the pixel. A ray cuts a chord from the
// pixel; every crossing of the outline counts by its place on the chord — the share of the
// chord inside the glyph, exactly — and the rays are summed by chord length. The two axes'
// results are weighted by how near their crossings are. The CPU copy of this function is
// SharpGlyphs::coverage (SharpText.cpp).
const int SHARP_RAYS = 4;
float sharpCoverage()
{
    int L = int(vRecord.y + 0.5) * 1024 + int(vRecord.x + 0.5);
    vec4 box = sharpTexel(L);
    vec4 head = sharpTexel(L + 1);
    int bandsH = int(head.x + 0.5), bandsV = int(head.y + 0.5);
    vec2 a = dFdx(vEm), b = dFdy(vEm); // one pixel step along the screen's x and y, em units
    vec2 extent = abs(a) + abs(b);     // the pixel's size along the em axes
    vec2 size = max(box.zw - box.xy, vec2(1e-9));
    vec3 x = vec3(0.0), y = vec3(0.0); // coverage, nearness, chord length — summed
    for (int ray = 0; ray < SHARP_RAYS; ++ray) {
        float offset = (float(ray) + 0.5) / float(SHARP_RAYS) - 0.5;
        // A ray along x, across the pixel's height.
        vec2 chord = sharpChord(a, b, offset * extent.y);
        if (chord.y > 0.0) {
            float ry = vEm.y + offset * extent.y;
            int band = clamp(int(floor((ry - box.y) / size.y * float(bandsH))), 0, bandsH - 1);
            x += vec3(sharpRay(L, band, vec2(vEm.x + chord.x, ry), 1.0 / chord.y, false), 1.0) * chord.y;
        }
        // A ray along y, across its width.
        chord = sharpChord(a.yx, b.yx, offset * extent.x);
        if (chord.y > 0.0) {
            float rx = vEm.x + offset * extent.x;
            int band = clamp(int(floor((rx - box.x) / size.x * float(bandsV))), 0, bandsV - 1);
            y += vec3(sharpRay(L, bandsH + band, vec2(vEm.y + chord.x, rx), 1.0 / chord.y, true), 1.0) * chord.y;
        }
    }
    x.xy /= max(x.z, 1e-30);
    y.xy /= max(y.z, 1e-30);
    float cov = max(abs(x.x * x.y + y.x * y.y) / max(x.y + y.y, 1.0 / 65536.0), min(abs(x.x), abs(y.x)));
    return clamp(cov, 0.0, 1.0);
}
#endif

const float V4Gamma = 2.2; // see Shading.h
const float Pi = 3.14159265358979;
// The residual specular of a dielectric (REFRACTIVE_INDEX 0): ≤ 19/255 on the
// black spheres of pbr_dir_d_black, a GGX lobe of the material's roughness
// with F0 ≈ 3·10⁻⁴ (QUESTIONS.md, implementation notes R2a) [I].
const float DielectricF0 = 0.0003;

// The stage hook of the plugin SDK (SKA§10.2, stage template version 1): a
// shader plugin's stage function is composed in where OBC_STAGE_FUNCTION is
// marked (one pipeline variant per stage class, SKM§3.5); without a stage the
// hook compiles to nothing. u.stageInfo = (1 when the item's texture is an image, not a
// glyph atlas; frame width, frame height, y up in the framebuffer).
#ifdef OBC_STAGE
struct ObcStageIn {
    vec4 color;      // the fragment colour after texturing, before blending (PL§3.4)
    vec2 frag_coord; // window pixel, origin top-left on every backend
    vec2 frame_size; // output size in pixels
    vec2 object_uv;  // the geometry's texture coordinates
    vec3 object_pos; // object-space position
    // Template version 2 (ABI 1.6, SKA§18): appended, version-1 stages ignore them.
    vec4 lit_color;  // the lit (classic: per-vertex) colour before texturing
    vec3 normal;     // unit world-space normal (interpolated)
    vec3 world_pos;  // world-space position
    vec3 view_dir;   // unit world-space direction from the fragment to the viewer
    vec2 texture_st; // the container texture's coordinate (t from the bottom), see obc_stage_texture
    float textured;  // 1 when the container draws a texture
    // Template version 5 (ABI 1.22, SKA§34.3): appended. A particle set's sprite (PRTC): object_uv is the
    // sprite's own 0 … 1 (its atlas tile), particle = (random 0 … 1, normalised age 0 … 1, age in seconds,
    // birth index) and time the simulated seconds of the set; zero for other drawings.
    vec4 particle;
    float time;
};
layout(std140, binding = 3) uniform ObcStageBlock { vec4 v[16]; } obc_stage_u;
#define obc_stage_tex0 maskTex
// Template version 2: the container's own texture (unit 0) and its size in texels,
// the classic lights (position w: 1 local, 2 spot, 3 infinite; direction; colour)
// and the classic material (ambient, diffuse, specular, emission; shininess).
vec4 obc_stage_texture(vec2 st) { return texture(tex, st); }
vec2 obc_stage_texture_size() { return vec2(textureSize(tex, 0)); }
int obc_stage_light_count() { return int(u.counts.x + 0.5); }
vec4 obc_stage_light_position(int k) { return u.lightPos[k]; }
vec3 obc_stage_light_direction(int k) { return u.lightDir[k].xyz; }
vec3 obc_stage_light_color(int k) { return u.lightColor[k].rgb; }
vec4 obc_stage_material(int k) { return k == 0 ? u.ambient : k == 1 ? u.diffuse : k == 2 ? u.specular : u.emission; }
float obc_stage_shininess() { return u.params.x; }
// Template version 3 (ABI 1.18, SKA§30): the texel hook. A stage source that defines
// OBC_STAGE_TEXEL also implements obc_stage_texel: the texturing step hands it the texel it is
// about to use and takes the returned one instead, before the texture environment combines it
// with the lit / material colour. Without an image texture (also a text's glyph atlas, which
// only supplies coverage) the hook gets white with image = 0 and its result multiplies the colour.
struct ObcStageTexel {
    vec4 texel;  // the container's image texture at st, straight rgba; (1, 1, 1, 1) when image is 0
    vec2 st;     // the lookup's coordinate: obc_stage_texture(st) is the texel of an image
    float image; // 1: the container draws an image texture; 0: none (or a glyph atlas)
};
// Template version 4 (multitexturing, MTX§3): the classic texture units of the drawing.
// obc_stage_unit_present(unit): unit 1 … 4 holds a texture; obc_stage_unit_texture(unit, st): its
// image at st (t from the top, as obc_stage_texture), white for an empty unit;
// obc_stage_material_alpha(): the material's alpha; obc_stage_material_alpha_pending(): the part
// of it the renderer still multiplies into the alpha the stage returns (1 when the colour it
// receives already holds it).
bool obc_stage_unit_present(int unit)
{
    return u.flags.y > 0.5 && unit >= 1 && unit <= 4 && u.mtxUnit[unit - 1] > -0.5;
}
vec4 obc_stage_unit_texture(int unit, vec2 st)
{
    if (!obc_stage_unit_present(unit))
        return vec4(1.0);
    int i = int(u.mtxUnit[unit - 1] + 0.5);
    return i == 0 ? texture(tex, st) : i == 1 ? texture(slot0, st) : i == 2 ? texture(slot1, st) : texture(slot2, st);
}
float obc_stage_material_alpha() { return u.mtxFormat.w; }
float obc_stage_material_alpha_pending() { return u.mtxRow0[0].w; }
vec4 obc_stage(ObcStageIn i);
// @OBC_STAGE_FUNCTION@
#endif

// SSAO at this pixel for items that receive it (u.extra.z: 1 opaque V4 items, the
// opaque layer r; 2 semi-transparent ones, their layer g, R4P§1.1), else 1.
float screenAo()
{
    if (lights.ssao.x < 0.5 || u.extra.z < 0.5)
        return 1.0;
    vec4 ao = texture(ssaoTex, gl_FragCoord.xy * lights.ssao.yz);
    return u.extra.z > 1.5 ? ao.g : ao.r;
}

// Light layers (R4H§8): light i (its LAYER in axis.w) lights the item when
// bit LAYER of the item's mask is set (u.idColor.xy: the mask's low and
// high 16 bits).
bool litBy(int i)
{
    float layer = lights.axis[i].w;
    if (layer < 0.5)
        return mod(u.idColor.x, 2.0) >= 1.0; // LAYER 0, the common case
    float half16 = layer < 15.5 ? u.idColor.x : u.idColor.y;
    float bit = layer < 15.5 ? layer : layer - 16.0;
    return mod(floor(half16 / exp2(bit) + 0.5 / 65536.0), 2.0) >= 1.0;
}

#ifdef OBC_EXTENDED
// The linear distance of a map's stored or receiver depth (window z ∈ [0, 1]).
float shadowDistance(int m, float z)
{
    vec4 r = sh.range[m];
    float ndc = z * 2.0 - 1.0;
    if (r.w > 0.5)
        return 2.0 * r.y * r.z / (r.z + r.y - ndc * (r.z - r.y));
    return r.y + z * (r.z - r.y);
}

// The visibility of light i at P (1 lit, 0 in shadow) from its shadow maps,
// PCF over (2·radius + 1)² texels within the map's tile.
float shadowVisibility(int i, vec3 P, vec3 n)
{
    int first = int(sh.light[i].x + 0.5) - 1;
    if (first < 0)
        return 1.0;
    int count = int(sh.light[i].y + 0.5);
    int type = int(lights.pos[i].w + 0.5);
    int m = first;
    if (type == 1) {
        float z = dot(u.cameraPos.xyz - P, u.toViewer.xyz); // view depth
        m = -1;
        for (int k = 0; k < count; ++k)
            if (m < 0 && z <= sh.range[first + k].x)
                m = first + k;
        if (m < 0)
            return 1.0; // beyond the last cascade
    } else if (count == 6) {
        vec3 d = P - lights.pos[i].xyz, a = abs(d);
        int face = a.x >= a.y && a.x >= a.z ? (d.x > 0.0 ? 0 : 1) : a.y >= a.z ? (d.y > 0.0 ? 2 : 3) : (d.z > 0.0 ? 4 : 5);
        m = first + face;
    }
    vec4 c = sh.matrix[m] * vec4(P, 1.0);
    if (c.w <= 0.0)
        return 1.0;
    vec3 ndc = c.xyz / c.w;
    if (any(greaterThan(abs(ndc.xy), vec2(1.0))) || ndc.z > 1.0)
        return 1.0;
    vec2 uv = ndc.xy * 0.5 + 0.5;
    if (sh.params2.x > 0.5)
        uv.y = 1.0 - uv.y;
    vec4 tile = sh.tile[m];
    float zr = ndc.z * 0.5 + 0.5;
    float dr = shadowDistance(m, zr);
    float bias = max(0.5, 0.002 * dr);
    vec4 rg = sh.range[m];
    float span = max(rg.z - rg.y, 1e-6);
    float dn = (dr - rg.y) / span;          // the receiver's normalized linear depth
    float biasN = bias / span + 1.0 / 1024.0; // + the 16-bit float steps of the stored depth
    int radius = int(sh.params.y + 0.5);
    vec2 texel = sh.params.zw;
    vec2 lo = tile.xy + 0.5 * texel, hi = tile.xy + tile.zw - 0.5 * texel;
    float lit = 0.0, taps = 0.0;
    for (int y = -2; y <= 2; ++y)
        for (int x = -2; x <= 2; ++x) {
            if (abs(x) > radius || abs(y) > radius)
                continue;
            vec2 q = clamp(tile.xy + uv * tile.zw + vec2(float(x), float(y)) * texel, lo, hi);
            float ds = shadowDistance(m, texture(shadowAtlas, q).r);
            // Behind a translucent caster the light is dimmed by its transmittance.
            vec4 t = texture(shadowTrans, q);
            float through = dn > t.a + biasN ? t.r : 1.0;
            lit += dr <= ds + bias ? through : 0.0;
            taps += 1.0;
        }
    return lit / taps;
}
#endif

// The light's share at a pixel (R4H§4.3) [D/I]: 0 outside its layers (R4H§8);
// in a light's own shadow its contribution goes, and every other light is
// scaled by the shadowing light's SHADOW_LIGHT_MASK; a PURE_SHADOW_LIGHT
// adds no light of its own.
float lightFactor(int i, float vis[4])
{
    if (!litBy(i))
        return 0.0;
#ifndef OBC_EXTENDED
    return 1.0;
#else
    int shadowCount = int(sh.params.x + 0.5);
    if (shadowCount == 0)
        return 1.0;
    float f = 1.0;
    for (int s = 0; s < 4; ++s) {
        if (s >= shadowCount)
            continue;
        if (int(sh.slot[s].x + 0.5) == i) {
            if (sh.slot[s].z > 0.5)
                return 0.0;
            f *= vis[s];
        } else {
            f *= mix(sh.slot[s].y, 1.0, vis[s]);
        }
    }
    return f;
#endif
}

bool hasSlot(int bit)
{
    return mod(floor(u.stageB.w / float(bit)), 2.0) >= 1.0;
}

vec4 sampleSlot(int i, vec2 st)
{
    if (i == 0)
        return texture(slot0, st);
    if (i == 1)
        return texture(slot1, st);
    if (i == 2)
        return texture(slot2, st);
    if (i == 3)
        return texture(slot3, st);
    return texture(slot4, st);
}

// Area light i (R4L§5): the corners of its square relative to P (a 200 × 200
// square at scale 1 in the container's xy plane), or false where P is behind
// it (one-sided, emitting along local −z).
bool areaQuad(int i, vec3 P, out vec3 q[4])
{
    vec3 c = lights.pos[i].xyz, d = normalize(lights.dir[i].xyz);
    q[0] = q[1] = q[2] = q[3] = vec3(0.0);
    if (dot(P - c, d) <= 0.0)
        return false;
    vec3 ex = normalize(lights.axis[i].xyz);
    vec3 ey = cross(-d, ex) * lights.cone[i].y; // local y = z × x
    ex *= lights.cone[i].x;
    q[0] = c - ex - ey - P;
    q[1] = c + ex - ey - P;
    q[2] = c + ex + ey - P;
    q[3] = c - ex + ey - P;
    return true;
}

// ∫ cos θ dω over the polygon q mapped by m (rows: the receiver frame with z
// = the normal, or an LTC's inverse matrix times it): clipped to z ≥ 0, then
// ½ |Σ edge angle · edge normal z| (the polygon form factor × π).
float polygonCosine(vec3 q[4], mat3 m)
{
    vec3 p[4];
    for (int k = 0; k < 4; ++k)
        p[k] = m * q[k];
    vec3 v[5];
    int n = 0;
    for (int k = 0; k < 4; ++k) {
        vec3 a = p[k], b = p[(k + 1) % 4];
        if (a.z >= 0.0)
            v[n++] = a;
        if ((a.z >= 0.0) != (b.z >= 0.0) && n < 5)
            v[n++] = mix(a, b, a.z / (a.z - b.z));
    }
    if (n < 3)
        return 0.0;
    float sum = 0.0;
    for (int k = 0; k < n; ++k) {
        vec3 a = normalize(v[k]), b = normalize(v[(k + 1) % n]);
        vec3 g = cross(a, b);
        float sl = length(g);
        if (sl > 1e-7)
            sum += atan(sl, dot(a, b)) * g.z / sl;
    }
    return 0.5 * abs(sum);
}

// The diffuse factor of area light i at P with normal n without LTC
// (R4L§5.2): the rectangle's solid angle × the mean of the clamped cosines
// towards its four corners and its centre (the approximation of Lagarde &
// de Rousiers 2014, "Moving Frostbite to PBR", which reproduces area_L0_* to
// 0.8 % rms; QUESTIONS.md, R2-5).
float areaIlluminance(int i, vec3 q[4], vec3 P, vec3 n)
{
    vec3 c[4];
    float cosSum = max(dot(normalize(lights.pos[i].xyz - P), n), 0.0);
    for (int k = 0; k < 4; ++k) {
        c[k] = normalize(cross(q[k], q[(k + 1) % 4]));
        cosSum += max(dot(normalize(q[k]), n), 0.0);
    }
    float g = 0.0;
    for (int k = 0; k < 4; ++k)
        g += acos(clamp(dot(-c[k], c[(k + 1) % 4]), -1.0, 1.0));
    return max(g - 2.0 * Pi, 0.0) * 0.2 * cosSum;
}

// The radiance L_e of area light i (R4L§5): 2π · COLOR · INTENSITY with LTC
// (§5.1), COLOR · INTENSITY without (§5.2, with areaIlluminance).
vec3 areaRadiance(int i)
{
    return lights.cone[i].w > 0.5 ? 2.0 * Pi * lights.color[i].rgb : lights.color[i].rgb;
}

// The receiver frame (rows T1, T2, n) with T1 in the plane of n and V.
mat3 receiverFrame(vec3 n, vec3 V)
{
    vec3 t = V - n * dot(V, n);
    t = dot(t, t) > 1e-10 ? normalize(t) : normalize(abs(n.x) < 0.9 ? cross(n, vec3(1.0, 0.0, 0.0)) : cross(n, vec3(0.0, 1.0, 0.0)));
    return transpose(mat3(t, cross(n, t), n));
}

// The inverse matrix of the GGX LTC (R4L§5.1, Heitz et al. 2016) per
// (N·V, roughness) from the second band of the DFG table (Ltc.h), and the
// lobe's magnitude from the first.
mat3 ltcInverse(float NV, float r, out float magnitude)
{
    float y = clamp(r, 0.5 / 64.0, 63.5 / 64.0) * 0.5;
    vec4 t = texture(dfgTable, vec2((sqrt(1.0 - NV) * 63.0 + 0.5) / 64.0, y + 0.5)); // columns: √(1 − N·V) = i/63
    magnitude = texture(dfgTable, vec2(NV, y)).b;
    return mat3(t.x, 0.0, t.z, 0.0, 1.0, 0.0, t.y, 0.0, t.w); // rows (x 0 y), (0 1 0), (z 0 w)
}

// Incident light E_l · NL of light i at P with shading normal n (R4L§2–4);
// L receives the unit vector towards the light. Area lights are integrated
// by the callers (areaQuad, polygonCosine).
vec3 incident(int i, vec3 P, vec3 n, out vec3 L, out float NL)
{
    int type = int(lights.pos[i].w + 0.5);
    vec3 E = lights.color[i].rgb;
    if (type == 1) {
        L = -normalize(lights.dir[i].xyz);
    } else if (type == 2 || type == 3) {
        vec3 d = lights.pos[i].xyz - P;
        float dist = max(length(d), 1e-4);
        L = d / dist;
        float t = dist / max(lights.dir[i].w, 1e-6);
        float w = clamp(1.0 - t * t * t * t, 0.0, 1.0);
        E *= 100.0 / (dist * dist) * w * w;                          // R4L§3
        if (type == 3) {
            float cosTheta = dot(-L, normalize(lights.dir[i].xyz));
            float cIn = lights.cone[i].x, cOut = lights.cone[i].y;
            float spot = cIn <= cOut ? (cosTheta >= cOut ? 1.0 : 0.0)
                                     : clamp((cosTheta - cOut) / (cIn - cOut), 0.0, 1.0); // R4L§4
            E *= spot;
        }
    } else {
        L = vec3(0.0, 0.0, 1.0);
        NL = 0.0;
        return vec3(0.0);
    }
    NL = max(dot(n, L), 0.0);
    return E * NL;
}

// The environment's direction for a world direction: Ry(θ)·d (R4E§1).
vec3 envDir(vec3 d)
{
    float c = u.v4LightDir[0].x, s = u.v4LightDir[0].y;
    return vec3(c * d.x + s * d.z, d.y, -s * d.x + c * d.z);
}

// One prefilter level at direction d (our lat-long convention, R4E§2).
vec3 envLevel(int level, vec3 d)
{
    vec4 band = lights.envBand[level];
    float phi = atan(d.x, d.z);
    float theta = acos(clamp(d.y, -1.0, 1.0));
    float x = (phi / (2.0 * Pi) + 0.5) * band.y + 1.0;
    float y = band.x + clamp(theta / Pi * band.z, 0.5, band.z - 0.5);
    return texture(envAtlas, vec2(x, y) / lights.envParams.zw).rgb;
}

// Pref(R, r): the levels r = level / (levels − 1), linear between them.
vec3 envPrefiltered(vec3 d, float r)
{
    float l = clamp(r, 0.0, 1.0) * (lights.envParams.x - 1.0);
    float l0 = floor(l);
    float l1 = min(l0 + 1.0, lights.envParams.x - 1.0);
    return mix(envLevel(int(l0 + 0.5), d), envLevel(int(l1 + 0.5), d), l - l0);
}

// Irr(N): the SH9 irradiance (Ramamoorthi–Hanrahan).
vec3 envIrradiance(vec3 n)
{
    vec3 e = lights.envSh[0].rgb * 0.282095;
    e += lights.envSh[1].rgb * (0.488603 * n.y) + lights.envSh[2].rgb * (0.488603 * n.z) + lights.envSh[3].rgb * (0.488603 * n.x);
    e += lights.envSh[4].rgb * (1.092548 * n.x * n.y) + lights.envSh[5].rgb * (1.092548 * n.y * n.z);
    e += lights.envSh[6].rgb * (0.315392 * (3.0 * n.z * n.z - 1.0)) + lights.envSh[7].rgb * (1.092548 * n.x * n.z);
    e += lights.envSh[8].rgb * (0.546274 * (n.x * n.x - n.y * n.y));
    return max(e, vec3(0.0));
}

// Shading normal: the interpolated normal, or the tangent-space normal map
// in the OpenGL convention (+R = +U, +G = +V) through a per-pixel derivative
// frame (R4M§2.1, QUESTIONS.md R2-2).
vec3 shadingNormal(vec3 n, vec2 st)
{
    if (!hasSlot(1) || int(u.params.z + 0.5) != 3)
        return n;
    vec3 t = sampleSlot(0, st).rgb * 2.0 - 1.0;
    t.xy *= u.stageB.x;
    // Custom geometry carries tangents (AD§3.1: N × T = B, mirrored or not).
    if (dot(vTangent, vTangent) > 1e-12) {
        vec3 T = normalize(vTangent - n * dot(n, vTangent));
        vec3 B = cross(n, T);
        return normalize(T * t.x + B * t.y + n * t.z);
    }
    vec3 dp1 = dFdx(vWorldPos), dp2 = dFdy(vWorldPos);
    vec2 duv1 = dFdx(vTex), duv2 = dFdy(vTex);
    vec3 dp2perp = cross(dp2, n), dp1perp = cross(n, dp1);
    vec3 T = dp2perp * duv1.x + dp1perp * duv2.x;
    vec3 B = dp2perp * duv1.y + dp1perp * duv2.y;
    float m = max(dot(T, T), dot(B, B));
    if (m < 1e-20)
        return n;
    // The per-pixel frame of the derivative method carries the handedness of
    // the screen derivatives in the sign of the UV determinant (y-down
    // framebuffers invert it); the normalisation would drop it.
    float invmax = inversesqrt(m) * sign(duv1.x * duv2.y - duv2.x * duv1.y);
    return normalize(T * invmax * t.x + B * invmax * t.y + n * t.z);
}

#ifdef OBC_EXTENDED
// Texture Slot (PTS§4–5): the modes per channel, as render/TextureSlotBlend.h.
float tsDodge(float t, float s) { return s >= 1.0 - 1e-6 ? 1.0 : min(t / (1.0 - s), 1.0); }
float tsBurn(float t, float s) { return s <= 1e-6 ? 0.0 : 1.0 - min((1.0 - t) / s, 1.0); }
float tsLinearLight(float t, float s) { return clamp(t + 2.0 * s - 1.0, 0.0, 1.0); }
float tsBlendColor(int m, float t, float s, float sa)
{
    float c = t;
    if (m == 1 || m == 18) c = s;                                   // REPLACE, NORMAL
    else if (m == 27) c = t * (1.0 - sa) + s * sa;                  // DECAL
    else if (m == 3) c = (t + s) * 0.5;                             // AVERAGE
    else if (m == 2 || m == 14) c = min(t + s, 1.0);                // ADD, LINEARDODGE
    else if (m == 12) c = max(t, s);                                // LIGHTEN
    else if (m == 6) c = min(t, s);                                 // DARKEN
    else if (m == 23) c = 1.0 - (1.0 - t) * (1.0 - s);              // SCREEN
    else if (m == 16) c = t * s;                                    // MULTIPLY
    else if (m == 25) c = max(t - s, 0.0);                          // SUBTRACT
    else if (m == 13) c = max(t + s - 1.0, 0.0);                    // LINEARBURN
    else if (m == 5) c = tsDodge(t, s);                             // COLORDODGE
    else if (m == 4) c = tsBurn(t, s);                              // COLORBURN
    else if (m == 22) c = s >= 1.0 - 1e-6 ? 1.0 : min(t * t / (1.0 - s), 1.0); // REFLECT
    else if (m == 9) c = t >= 1.0 - 1e-6 ? 1.0 : min(s * s / (1.0 - t), 1.0);  // GLOW
    else if (m == 19) c = t < 0.5 ? 2.0 * t * s : 1.0 - 2.0 * (1.0 - t) * (1.0 - s); // OVERLAY
    else if (m == 10) c = s < 0.5 ? 2.0 * t * s : 1.0 - 2.0 * (1.0 - t) * (1.0 - s); // HARDLIGHT
    else if (m == 24) {                                             // SOFTLIGHT (W3C)
        float d = t <= 0.25 ? ((16.0 * t - 12.0) * t + 4.0) * t : sqrt(t);
        c = s < 0.5 ? t - (1.0 - 2.0 * s) * t * (1.0 - t) : t + (2.0 * s - 1.0) * (d - t);
    }
    else if (m == 26) c = s < 0.5 ? tsBurn(t, 2.0 * s) : tsDodge(t, 2.0 * s - 1.0); // VIVIDLIGHT
    else if (m == 15) c = tsLinearLight(t, s);                      // LINEARLIGHT
    else if (m == 11) c = tsLinearLight(t, s) < 0.5 ? 0.0 : 1.0;    // HARDMIX
    else if (m == 21) c = s < 0.5 ? min(t, 2.0 * s) : max(t, 2.0 * s - 1.0); // PINLIGHT
    else if (m == 7) c = abs(t - s);                                // DIFFERENCE
    else if (m == 8) c = t + s - 2.0 * t * s;                       // EXCLUSION
    else if (m == 20) c = min(t, s) - max(t, s) + 1.0;              // PHOENIX
    else if (m == 17) c = 1.0 - abs(1.0 - t - s);                   // NEGATION
    return clamp(c, 0.0, 1.0);
}
float tsBlendAlpha(int m, float ta, float sa)
{
    if (m == 1) return sa;
    if (m == 2) return ta * sa;
    if (m == 3) return min(ta + sa, 1.0);
    if (m == 4) return max(ta - sa, 0.0);
    if (m == 5) return max(sa - ta, 0.0);
    if (m == 6) return ta * (1.0 - sa);
    return ta;
}
// One texel of a slot image in the atlas (rect r) with its wrap (0 REPEAT,
// 2 CLAMP, 3 CLAMP_TO_BORDER: transparent black outside).
vec4 tsTexel(vec4 r, ivec2 p, ivec2 wrap)
{
    ivec2 n = ivec2(r.zw);
    for (int i = 0; i < 2; ++i) {
        if (wrap[i] == 3 && (p[i] < 0 || p[i] >= n[i]))
            return vec4(0.0);
        p[i] = wrap[i] == 0 ? ((p[i] % n[i]) + n[i]) % n[i] : clamp(p[i], 0, n[i] - 1);
    }
    return texelFetch(layerAtlas, ivec2(r.xy) + p, 0);
}
vec4 tsSample(vec4 r, vec2 q, ivec2 wrap, bool linear)
{
    vec2 x = q * r.zw;
    if (!linear)
        return tsTexel(r, ivec2(floor(x)), wrap);
    x -= 0.5;
    ivec2 i = ivec2(floor(x));
    vec2 f = fract(x);
    vec4 a = mix(tsTexel(r, i, wrap), tsTexel(r, i + ivec2(1, 0), wrap), f.x);
    vec4 b = mix(tsTexel(r, i + ivec2(0, 1), wrap), tsTexel(r, i + ivec2(1, 1), wrap), f.x);
    return mix(a, b, f.y);
}
float tsChannel(vec4 t, int c) { return c < 4 ? t[c] : (c == 4 ? 0.0 : 1.0); }
#endif

// A glyph atlas of classic texture text (specs/render/text-effects.md TE§3.3): mip-mapped,
// with an anisotropic filter of rate u.texRow0.w (ANISOTROPY; below 2: plain mip selection)
// and the level bias u.texRow1.w (SHARPEN). The taps lie along the longer axis of the
// footprint, each at the level of the shorter one; their count depends on the uniform only.
vec4 glyphTexel(vec2 st)
{
    float bias = u.texRow1.w;
    int taps = int(min(u.texRow0.w, 16.0) + 0.5);
    if (taps < 2)
        return texture(tex, st, bias);
    vec2 dx = dFdx(st), dy = dFdy(st);
    float lx = length(dx), ly = length(dy);
    vec2 major = lx > ly ? dx : dy;
    float n = clamp(max(lx, ly) / max(min(lx, ly), 1e-9), 1.0, float(taps));
    vec2 span = major * (1.0 - 1.0 / n);
    float level = bias - log2(n);
    vec4 sum = vec4(0.0);
    for (int i = 0; i < 16; ++i)
        if (i < taps)
            sum += texture(tex, st + span * ((float(i) + 0.5) / float(taps) - 0.5), level);
    return sum / float(taps);
}

// V4 advanced render modes (render/expert-blending.md XB§4.2): the KHR / NV advanced blend
// equations (premultiplied form, X = Y = Z = 1) with the straight colour taken as premultiplied
// (Cs = s, As = α) over the destination Cd with the hidden fill alpha Ad; S = Cs/As and
// D = Cd/Ad are not clamped. `mode` is the stored index (9 … 30, not 26).
float advLum(vec3 c) { return dot(c, vec3(0.30, 0.59, 0.11)); }
float advMin3(vec3 c) { return min(c.r, min(c.g, c.b)); }
float advMax3(vec3 c) { return max(c.r, max(c.g, c.b)); }
vec3 advClipColor(vec3 c)
{
    float l = advLum(c);
    float lo = advMin3(c), hi = advMax3(c);
    if (lo < 0.0)
        c = l + (c - l) * l / (l - lo);
    if (hi > 1.0)
        c = l + (c - l) * (1.0 - l) / (hi - l);
    return c;
}
vec3 advSetLum(vec3 c, float l) { return advClipColor(c + (l - advLum(c))); }
vec3 advSetSat(vec3 c, float s)
{
    float lo = advMin3(c), sat = advMax3(c) - lo;
    return sat > 0.0 ? (c - lo) * s / sat : vec3(0.0);
}
float advChannel(int mode, float s, float d)
{
    if (mode == 9) return s * d;                                                   // MULTIPLY
    if (mode == 10) return s + d - s * d;                                          // SCREEN
    if (mode == 11) return d <= 0.5 ? 2.0 * s * d : 1.0 - 2.0 * (1.0 - s) * (1.0 - d); // OVERLAY
    if (mode == 12) return min(s, d);                                              // DARKEN
    if (mode == 13) return max(s, d);                                              // LIGHTEN
    if (mode == 14) return d <= 0.0 ? 0.0 : s < 1.0 ? min(1.0, d / (1.0 - s)) : 1.0; // COLORDODGE
    if (mode == 15) return d >= 1.0 ? 1.0 : s > 0.0 ? 1.0 - min(1.0, (1.0 - d) / s) : 0.0; // COLORBURN
    if (mode == 16) return s <= 0.5 ? 2.0 * s * d : 1.0 - 2.0 * (1.0 - s) * (1.0 - d); // HARDLIGHT
    if (mode == 17) {                                                              // SOFTLIGHT
        if (s <= 0.5)
            return d - (1.0 - 2.0 * s) * d * (1.0 - d);
        if (d <= 0.25)
            return d + (2.0 * s - 1.0) * d * ((16.0 * d - 12.0) * d + 3.0);
        return d + (2.0 * s - 1.0) * (sqrt(max(d, 0.0)) - d);
    }
    if (mode == 18) return abs(d - s);                                             // DIFFERENCE
    if (mode == 19) return s + d - 2.0 * s * d;                                    // EXCLUSION
    if (mode == 20) return min(1.0, s + d);                                        // LINEARDODGE
    if (mode == 21) return max(0.0, s + d - 1.0);                                  // LINEARBURN
    if (mode == 22) {                                                              // VIVIDLIGHT
        if (s <= 0.5)
            return d >= 1.0 ? 1.0 : s <= 0.0 ? 0.0 : max(0.0, 1.0 - (1.0 - d) / (2.0 * s));
        return s >= 1.0 ? (d > 0.0 ? 1.0 : 0.0) : min(1.0, d / (2.0 * (1.0 - s)));
    }
    if (mode == 23) return clamp(2.0 * s + d - 1.0, 0.0, 1.0);                     // LINEARLIGHT
    if (mode == 24) {                                                              // PINLIGHT
        if (2.0 * s - 1.0 > d && s > 0.5)
            return 2.0 * s - 1.0;
        if (2.0 * s - 1.0 <= d && s < 0.5 * d)
            return 2.0 * s;
        return d;
    }
    if (mode == 25) return s + d >= 1.0 ? 1.0 : 0.0;                               // HARDMIX
    return s;
}
vec3 advancedBlend(int mode, vec3 cs, float as)
{
    vec4 dst = texture(maskTex, gl_FragCoord.xy / u.stageInfo.yz);
    vec3 cd = dst.rgb;
    float ad = dst.a;
    vec3 S = as > 0.0 ? cs / as : vec3(0.0);
    vec3 D = ad > 0.0 ? cd / ad : vec3(0.0);
    vec3 f;
    if (mode == 27)
        f = advSetLum(advSetSat(S, advMax3(D) - advMin3(D)), advLum(D)); // HSL HUE
    else if (mode == 28)
        f = advSetLum(advSetSat(D, advMax3(S) - advMin3(S)), advLum(D)); // HSL SATURATION
    else if (mode == 29)
        f = advSetLum(S, advLum(D));                                     // HSL COLOR
    else if (mode == 30)
        f = advSetLum(D, advLum(S));                                     // HSL LUMINOSITY
    else
        f = vec3(advChannel(mode, S.r, D.r), advChannel(mode, S.g, D.g), advChannel(mode, S.b, D.b));
    return f * (as * ad) + S * (as * (1.0 - ad)) + D * (ad * (1.0 - as));
}

#ifdef OBC_MULTITEXTURE
// One classic texture environment (RT§2.5, §2.5.1; MTX§5): the texel t of an image of `format`
// combined with the previous result p; INTERPOLATE (6) mixes t with the operand o by f.
vec4 classicEnvironment(int env, int format, vec4 p, vec4 t, float f, vec4 o)
{
    if (format == 1) // an alpha image: the colour stays, the alpha by the environment
        return vec4(p.rgb, env == 1 ? p.a : env == 5 ? t.a : env == 6 ? mix(t.a, o.a, f) : p.a * t.a);
    if (format == 2 && env == 1) // DECAL with a luminance(-alpha) image: unchanged
        return p;
    if (env == 1)
        return vec4(p.rgb * (1.0 - t.a) + t.rgb * t.a, p.a);                 // DECAL
    if (env == 2)
        return vec4(p.rgb * (1.0 - t.rgb) + u.constColor.rgb * t.rgb, p.a * t.a); // BLEND
    if (env == 3)
        return vec4(min(p.rgb + t.rgb, vec3(1.0)), p.a * t.a);                 // ADD
    if (env == 4)
        return vec4(clamp(p.rgb + t.rgb - 0.5, 0.0, 1.0), p.a * t.a);         // ADD_SIGNED
    if (env == 5)
        return t;                                                             // REPLACE
    if (env == 6)
        return mix(t, o, f);                                                  // INTERPOLATE
    return p * t;                                                             // MODULATE
}

// The texel of the further texture unit k (1 … 3) at its own coordinates, t from the bottom.
vec4 unitTexel(int k)
{
    if (k == 1)
        return texture(slot0, vec2(vTexUnits.x, 1.0 - vTexUnits.y));
    if (k == 2)
        return texture(slot1, vec2(vTexUnits.z, 1.0 - vTexUnits.w));
    return texture(slot2, vec2(vTexUnit3.x, 1.0 - vTexUnit3.y));
}

// INTERPOLATE's other operand (MTX§5): −1 the previous result, 0 … 3 a texel of the chain, 4 white.
vec4 unitOperand(float operand, vec4 p, vec4 texels[4])
{
    int i = int(floor(operand + 0.5));
    return i < 0 ? p : i > 3 ? vec4(1.0) : texels[i];
}
#endif


void main()
{
    if (u.counts.w > 0.5 && u.counts.w < 1.5) { // edge-mask pass: a flat id colour
        fragColor = u.idColor;
        return;
    }
    // A Mask Source (render/masks.md RK§1.3, u.counts.w = 2): only its coverage counts, where
    // its final alpha reaches the threshold (the end of main); both faces, not clipped.
    bool maskSource = u.counts.w > 1.5;
    // B4f: clipper planes and the Window Mask rectangle (PB4F§2, §7).
    for (int i = 0; i < int(u.b4f.x + 0.5); ++i)
        if (dot(u.clipPlanes[i].xyz, vWorldPos) + u.clipPlanes[i].w < 0.0)
            discard;
    if (u.b4f.y > 0.5 && (gl_FragCoord.x < u.screenRect.x || gl_FragCoord.x >= u.screenRect.z
                          || gl_FragCoord.y < u.screenRect.y || gl_FragCoord.y >= u.screenRect.w))
        discard;
#ifdef OBC_SHARP
    // Sharp text: the glyph's coverage of this pixel multiplies the alpha (TV§7.1); a pixel
    // the glyph does not reach is not drawn (no colour, no key, no depth).
    float sharp = sharpCoverage();
    if (sharp < 1.0 / 510.0)
        discard;
#endif
    if (u.b4f.z > 0.5) { // a Glow splat: additive colour, alpha kept (PB4F§1)
        fragColor = vec4(u.glowColor.rgb, 0.0);
        return;
    }
    // Back faces are culled by winding (PRX§1.5, u.extra.x); a drawn back face (Expert
    // BACKSIDE) of a V3 item with two-sided lighting shows the colour lit with −N.
    bool frontFace = gl_FrontFacing == (u.extra.x >= 0.0);
    if (!maskSource && u.extra.x != 0.0 && (int(abs(u.extra.x) + 0.5) - 1) % 2 == 1 && !frontFace)
        discard;
    vec4 c = abs(u.extra.x) > 2.5 && !frontFace ? vColorBack : vColor;
    bool v4 = u.flags.x > 0.5;
    int kind = int(u.params.z + 0.5);
    if (v4 && kind == 4) {
        // Invisible material, a shadow catcher (plugins/im.md PIM§6.1): with
        // s the occlusion of the most shadowing light (× the receiver ALPHA),
        // k = 0.302 · SHADOW_COLOR.a · s and the output (SHADOW_COLOR.rgb · k,
        // k), premultiplied linear; nothing outside the shadow, nothing
        // without a receiver. SHADOW_COLOR is u.base.
        // REFLECTIVE (PIM§6.3) in an SSR frame (v4LightDir[2].x, as PBR): the
        // reflection STRENGTH × the SSR radiance × weight, premultiplied with
        // STRENGTH × the weight (the reflection's alpha) as its coverage, over
        // the shadow term.
        bool reflects = lights.ssr.x > 0.5 && u.v4LightDir[2].x > 0.5;
        if (u.extra.w <= 0.0 && !reflects)
            discard;
        float s = 0.0;
#ifdef OBC_EXTENDED
        int shadowCount = int(sh.params.x + 0.5);
        vec3 n = normalize(vNormal);
        if (u.extra.w > 0.0)
            for (int i = 0; i < 4; ++i)
                if (i < shadowCount)
                    s = max(s, (1.0 - shadowVisibility(int(sh.slot[i].x + 0.5), vWorldPos, n)) * u.extra.w);
#endif
        float k = 0.302 * clamp(u.base.a, 0.0, 1.0) * s;
        fragColor = vec4(clamp(u.base.rgb, 0.0, 1.0) * k, k);
        if (reflects) {
            vec4 r = texture(ssrTex, gl_FragCoord.xy * lights.ssr.zw);
            float a = clamp(lights.ssr.y * r.a, 0.0, 1.0) * u.params.y; // fades with the item's alpha
            fragColor = vec4(lights.ssr.y * r.rgb * u.params.y, a) + fragColor * (1.0 - a);
        }
        return;
    }
    // Texel (s, t) with t from the bottom (textures.md §1); the image is stored top-down.
    vec2 st = vec2(vTex.x, 1.0 - vTex.y);
    if (int(u.flags.w + 0.5) == 6 && !v4) {
        // Classic CUBE (RT§2.6, RD-D1 [I]): the image on every face of a cube map indexed by the
        // reflection vector, the OpenGL face rule with t flipped.
        vec3 r = vReflect;
        vec3 a = abs(r);
        float sc, tc, ma;
        if (a.x >= a.y && a.x >= a.z) {
            ma = a.x;
            sc = r.x > 0.0 ? -r.z : r.z;
            tc = -r.y;
        } else if (a.y >= a.z) {
            ma = a.y;
            sc = r.x;
            tc = r.y > 0.0 ? r.z : -r.z;
        } else {
            ma = a.z;
            sc = r.z > 0.0 ? r.x : -r.x;
            tc = -r.y;
        }
        ma = max(ma, 1e-6);
        vec2 f = vec2(0.5 * (sc / ma + 1.0), 0.5 * (tc / ma + 1.0));
        st = vec2(f.x, f.y); // t flipped: the image's rows from the top = the GL t
    }
    if (u.flags.y > 0.5) {
        vec4 t;
        if (u.texRow0.w > 0.5 || u.texRow1.w != 0.0)
            t = glyphTexel(st); // texture text (TE§3.3)
        else
            t = texture(tex, st);
#ifdef OBC_STAGE_TEXEL
        {
            // The stage's texel hook (SKA§30): an image's texel goes through it; under a glyph
            // atlas the hook's answer to white multiplies the colour and the coverage follows.
            ObcStageTexel ti;
            ti.st = st;
            ti.image = u.stageInfo.x;
            if (ti.image > 0.5) {
                ti.texel = t;
                t = obc_stage_texel(ti);
            } else {
                ti.texel = vec4(1.0);
                c *= obc_stage_texel(ti);
            }
        }
#endif
        if (v4) {
            if (kind < 2 || u.stageB.z > 0.5)
                t.rgb = pow(t.rgb, vec3(V4Gamma)); // image colours are sRGB-like (RT§3.2; BASE_COLOR_SRGB, R4M§2.1)
            c *= t;
#ifdef OBC_MULTITEXTURE
        } else if (u.mtx.y >= 0.0) {
            // A unit chain (MTX§4, §5): the texels of all units first (INTERPOLATE may take any
            // of them), then each unit in ascending order against the previous result, which
            // starts as the material colour with its alpha; in float, clamped once at the end.
            vec4 texels[4];
            texels[0] = t;
            int further = int(u.mtx.x + 0.5);
            for (int k = 1; k < 4; ++k)
                texels[k] = k <= further ? unitTexel(k) : vec4(1.0);
            vec4 p = vec4(c.rgb, c.a * u.mtx.y);
            p = classicEnvironment(int(u.flags.z + 0.5), int(u.constColor.w + 0.5), p, t, u.mtx.z, unitOperand(u.mtx.w, p, texels));
            for (int k = 1; k < 4; ++k) {
                if (k > further)
                    break;
                vec4 q = u.mtxParams[k - 1];
                p = classicEnvironment(int(q.x + 0.5), int(u.mtxFormat[k - 1] + 0.5), p, texels[k], q.z, unitOperand(q.w, p, texels));
            }
            c = p;
#endif
        } else {
            int env = int(u.flags.z + 0.5);
            int format = int(u.constColor.w + 0.5);
            if (format == 1) {
                // An alpha image (RT§2.5.1): the colour stays, the alpha by the environment.
                c.a = env == 1 ? c.a : env == 5 ? t.a : c.a * t.a;
            } else if (format == 2 && env == 1) {
                // DECAL with a luminance(-alpha) image: the material unchanged (RT§2.5.1).
            } else if (env == 1)
                c = vec4(c.rgb * (1.0 - t.a) + t.rgb * t.a, c.a);              // DECAL
            else if (env == 2)
                c = vec4(c.rgb * (1.0 - t.rgb) + u.constColor.rgb * t.rgb, c.a * t.a); // BLEND
            else if (env == 3)
                c = vec4(min(c.rgb + t.rgb, vec3(1.0)), c.a * t.a);              // ADD
            else if (env == 4)
                c = vec4(clamp(c.rgb + t.rgb - 0.5, 0.0, 1.0), c.a * t.a);      // ADD_SIGNED
            else if (env == 5)
                c = t;                                                           // REPLACE, INTERPOLATE
            else
                c *= t;                                                          // MODULATE
        }
    }
#ifdef OBC_STAGE_TEXEL
    else {
        ObcStageTexel ti;
        ti.st = st;
        ti.image = 0.0;
        ti.texel = vec4(1.0);
        c *= obc_stage_texel(ti);
    }
    // The classic texture environment's result is clamped once, here (PSH§1.2 [V]: no clamp
    // between the hook's steps nor before the multiplication by the colour).
    if (!v4)
        c = clamp(c, 0.0, 1.0);
#endif
    // Texture Slot layers (PTS§5) [D/I]: per slot the texel S at its own UV
    // (texgen, UV transform, wrap, filters), swizzle, sRGB, premultiply; C =
    // mode(T, S) per channel; T = mix(T, C, factor); the alpha likewise.
    vec3 layerEmissive = vec3(1.0);
    bool layerEmissiveSet = false;
#ifdef OBC_EXTENDED
    int layerCount = v4 ? textureSize(layerParams, 0).x / 5 : 0;
    for (int k = 0; k < layerCount && k < 32; ++k) {
        vec4 p0 = texelFetch(layerParams, ivec2(5 * k, 0), 0);
        vec4 p1 = texelFetch(layerParams, ivec2(5 * k + 1, 0), 0);
        vec4 p2 = texelFetch(layerParams, ivec2(5 * k + 2, 0), 0);
        vec4 p3 = texelFetch(layerParams, ivec2(5 * k + 3, 0), 0);
        vec4 p4 = texelFetch(layerParams, ivec2(5 * k + 4, 0), 0);
        int flags = int(p3.x + 0.5);
        int target = flags & 1;
        int gen = (flags >> 5) & 3;
        // Texture coordinates: mesh UV (VERTEX), or the classic texgen (R1) [I].
        vec2 uv = st;
        if (gen != 0) {
            vec3 N = normalize(vNormal);
            vec3 I = normalize(vWorldPos - u.cameraPos.xyz);
            vec3 R = reflect(I, N);
            if (gen == 1) {        // SPHERICAL: the sphere map of the reflection
                float m = 2.0 * sqrt(R.x * R.x + R.y * R.y + (R.z + 1.0) * (R.z + 1.0));
                uv = vec2(R.x / m + 0.5, 0.5 - R.y / m);
            } else if (gen == 2) { // REFLECTION: latitude / longitude of the reflection
                uv = vec2(atan(R.x, -R.z) / (2.0 * Pi) + 0.5, acos(clamp(R.y, -1.0, 1.0)) / Pi);
            } else {               // LINEAR: object XY, 100 units per image (RT§2.2)
                vec4 o = inverse(u.model) * vec4(vWorldPos, 1.0);
                uv = vec2(o.x / 100.0 + 0.5, 0.5 - o.y / 100.0);
            }
        }
        vec2 q = vec2(dot(p1.xy, uv) + p1.z, p1.w * uv.x + p2.x * uv.y + p2.y);
        // Minification by the texel footprint (no mip levels, Implementation status).
        vec2 fp = fwidth(q * p0.zw);
        bool linear = max(fp.x, fp.y) > 1.0 ? (flags & 16) != 0 : (flags & 8) != 0;
        vec4 raw = tsSample(p0, q, ivec2(p2.zw + 0.5), linear);
        ivec4 sw = ivec4(p4 + 0.5);
        vec4 t = vec4(tsChannel(raw, sw.x), tsChannel(raw, sw.y), tsChannel(raw, sw.z), tsChannel(raw, sw.w));
        if ((flags & 2) != 0)
            t.rgb = pow(t.rgb, vec3(V4Gamma));
        if ((flags & 4) != 0)
            t.rgb *= t.a;
        int mc = int(p3.y + 0.5), ma = int(p3.z + 0.5);
        float factor = p3.w;
        vec3 dst = target == 0 ? c.rgb : (layerEmissiveSet ? layerEmissive : u.stageC.rgb);
        vec3 col = vec3(tsBlendColor(mc, dst.r, t.r, t.a), tsBlendColor(mc, dst.g, t.g, t.a), tsBlendColor(mc, dst.b, t.b, t.a));
        col = mix(dst, col, factor);
        if (target == 0) {
            c = vec4(col, mix(c.a, tsBlendAlpha(ma, c.a, t.a), factor));
        } else {
            layerEmissive = col;
            layerEmissiveSet = true;
        }
    }
#endif
    if (v4 && kind >= 2 && u.params.w > 0.5) {
        // Lit V4 materials (R4M§2–3). c.rgb is the base colour b (× colour map).
        vec3 b = c.rgb;
        vec3 n = normalize(vNormal); // one-sided: the winding of the strips is not specified
        n = shadingNormal(n, st);
        vec3 V = normalize(u.cameraPos.xyz - vWorldPos); // position-based also in orthographic views (R4§1.2)
        float NV = max(dot(n, V), 1e-4);
        int count = int(u.counts.y + 0.5);
        // Shadows (R4H§4.3): the visibility of each shadow light, × the
        // item's receiver ALPHA (u.extra.w; 0 = receives none).
        float vis[4];
        vis[0] = vis[1] = vis[2] = vis[3] = 1.0;
#ifdef OBC_EXTENDED
        int shadowCount = int(sh.params.x + 0.5);
        if (shadowCount > 0 && u.extra.w > 0.0) {
            for (int s = 0; s < 4; ++s)
                if (s < shadowCount)
                    vis[s] = mix(1.0, shadowVisibility(int(sh.slot[s].x + 0.5), vWorldPos, n), u.extra.w);
        }
#endif
        vec3 Lo = vec3(0.0);
        vec3 emissive = layerEmissiveSet ? layerEmissive : u.stageC.rgb;
        if (hasSlot(16)) {
            vec3 e = sampleSlot(4, st).rgb;
            if (u.stageB.z > 0.5)
                e = pow(e, vec3(V4Gamma));
            emissive *= e;
        }
        // Area lights (R4L§5) are integrated once after the material branch:
        // Lo += (kd · diffuse factor + ks · LTC specular at roughness rArea) · L_e.
        vec3 kd = vec3(0.0), ks = vec3(0.0);
        float rArea = 1.0;
        if (kind == 3) {
            // PBR (R4M§2.2): Lambert + GGX / Smith, F = F0 = m·b, no Fresnel.
            float r = u.stageA.x, m = u.stageA.z;
            if (hasSlot(2))
                r = u.stageA.x + u.stageA.y * sampleSlot(1, st).r;
            if (hasSlot(4))
                m = u.stageA.z + u.stageA.w * sampleSlot(2, st).r;
            r = clamp(r, 0.0, 1.0);
            m = clamp(m, 0.0, 1.0);
            vec3 F0 = m * b;
            vec3 fd = (1.0 - m) * (1.0 - F0) * b / Pi;
            kd = fd;
            ks = F0 + vec3((1.0 - m) * DielectricF0);
            rArea = r;
            float a = max(r * r, 0.002);
            float a2 = a * a;
            for (int i = 0; i < count; ++i) {
                if (lights.pos[i].w > 3.5)
                    continue; // area lights below
                vec3 L;
                float NL;
                vec3 E = incident(i, vWorldPos, n, L, NL) * lightFactor(i, vis);
                if (NL <= 0.0)
                    continue;
                vec3 H = normalize(L + V);
                float NH = max(dot(n, H), 0.0);
                float dd = NH * NH * (a2 - 1.0) + 1.0;
                float D = a2 / (Pi * dd * dd);
                // Smith in the Schlick-GGX form, k = α/2 (equal to the exact
                // separable form at α = 1; 0.95 of it at r = 0.75, which is what
                // R4M§2.2 measured: pbr_dir_m_hi fits within 0.14/255 against
                // 1.63/255 with the exact form; QUESTIONS.md R2a notes) [I].
                float kk = a * 0.5;
                float g1l = NL / (NL * (1.0 - kk) + kk);
                float g1v = NV / (NV * (1.0 - kk) + kk);
                vec3 fs = F0 * (D * g1l * g1v / (4.0 * NL * NV));
                fs += vec3((1.0 - m) * DielectricF0 * D * g1l * g1v / (4.0 * NL * NV)); // the dielectric residual
                Lo += (fd * lights.color[i].w + fs * lights.cone[i].z) * E;
            }
            // Image-based lighting (R4E§3, split sum): SH9 diffuse × K_d × AO map × SSAO (R4P§1),
            // prefiltered specular with the DFG terms (the dielectric keeps the
            // Fresnel B term). Not shadowed by lights.
            float envScale = u.v4LightDir[0].z;
            if (lights.envParams.x > 0.5 && envScale > 0.0) {
                float ao = 1.0;
                if (hasSlot(8))
                    ao = mix(1.0, sampleSlot(3, st).r, u.stageB.y); // R4M§2.1: red, linear, × AO_INTENSITY [I]
                // The reflection vector. Where the interpolated normal faces away
                // from the viewer (N·V < 0 at a sphere's silhouette under a
                // perspective V) the normal is bent into the plane ⟂ V, and for
                // rough surfaces R leans towards N (the GGX lobe's dominant
                // direction, (1 − α)(√(1 − α) + α)): what ibl_def_mirror and
                // ibl_def_m_r50 / r75 show (QUESTIONS.md, implementation notes R2c) [I].
                vec3 nr = n;
                float nvr = dot(nr, V);
                if (nvr < 0.0)
                    nr = normalize(nr - V * nvr);
                vec3 R = 2.0 * dot(nr, V) * nr - V;
                float ar = r * r;
                R = normalize(mix(nr, R, (1.0 - ar) * (sqrt(1.0 - ar) + ar)));
                vec3 pref = envPrefiltered(envDir(R), r);
                vec2 ab = texture(dfgTable, vec2(NV, clamp(r, 0.5 / 64.0, 63.5 / 64.0) * 0.5)).rg; // the DFG band
                vec3 irr = envIrradiance(envDir(n));
                vec3 diffIbl = (1.0 - m) * (1.0 - F0) * b * lights.envParams.y * irr / Pi * ao * screenAo();
                vec3 specIbl = pref * (F0 * ab.x + ab.y);
                Lo += envScale * (diffIbl + specIbl);
            }
            // Refraction (R4H§3, R2-6; QUESTIONS.md, implementation notes R2h) [I,
            // fitted to glass_*]: REFRACTIVE_INDEX > 0 adds the transmitted
            // environment along refract(−V, N, 1/IOR), × base colour × the
            // material's ENVIRONMENT_INTENSITY (the scene's intensity does not
            // apply, glass_noenv), at the material's roughness; under total
            // internal reflection the environment along N. No screen-space
            // term: an opaque refractive panel shows no geometry behind it (glass_fp0).
            if (u.v4LightDir[3].x > 0.0 && lights.envParams.x > 0.5) {
                vec3 T = refract(-V, n, 1.0 / u.v4LightDir[3].x);
                if (dot(T, T) < 1e-6)
                    T = n;
                Lo += b * envPrefiltered(envDir(T), r) * u.v4LightDir[3].y;
            }
            // SSR on REFLECTIVE pixels (R4P§2): STRENGTH × the weighted hit
            // radiance is added, independent of F0 and without removing the
            // environment specular (ssaossr_ssr_*: the metal floor gains
            // S·hit like the dielectric one; QUESTIONS.md, notes R2f) [V].
            if (lights.ssr.x > 0.5 && u.v4LightDir[2].x > 0.5)
                Lo += lights.ssr.y * texture(ssrTex, gl_FragCoord.xy * lights.ssr.zw).rgb;
        } else {
            // Phong (R4M§3): ambient + Σ E·[diffuse·NL/π + specular·(s+2)/(8π)·NH^s·NL], × base.
            vec3 ambient = u.ambient.rgb, diff = u.v4diffuse.rgb, spec = u.specular.rgb;
            if (hasSlot(1))
                ambient *= sampleSlot(0, st).rgb;
            if (hasSlot(2))
                diff *= sampleSlot(1, st).rgb;
            if (hasSlot(4))
                spec *= sampleSlot(2, st).rgb;
            float s = u.params.x;
            // With LTC the specular lobe is the GGX of α² = 2/(s + 2), the
            // Blinn–Phong equivalent [I].
            kd = diff * b / Pi;
            ks = spec * b;
            rArea = sqrt(sqrt(2.0 / (s + 2.0)));
            Lo = ambient * screenAo(); // SSAO: "only on ambient diffuse lit areas" (R4P§1) [I]
            for (int i = 0; i < count; ++i) {
                if (lights.pos[i].w > 3.5)
                    continue; // area lights below
                vec3 L;
                float NL;
                vec3 E = incident(i, vWorldPos, n, L, NL) * lightFactor(i, vis);
                if (NL <= 0.0)
                    continue;
                vec3 H = normalize(L + V);
                float NH = max(dot(n, H), 0.0);
                float blinn = (s + 2.0) / (8.0 * Pi) * pow(NH, s);
                Lo += (diff * lights.color[i].w / Pi + spec * lights.cone[i].z * blinn) * E;
            }
            Lo *= b;
        }
        float ltcMagnitude = 0.0;
        mat3 ltcMinv = ltcInverse(NV, rArea, ltcMagnitude);
        mat3 frame = receiverFrame(n, V);
        for (int i = 0; i < count; ++i) {
            vec3 q[4];
            if (lights.pos[i].w < 3.5 || !areaQuad(i, vWorldPos, q))
                continue;
            // With LTC: pass 0 the exact diffuse ∫ cos θ dω, pass 1 the
            // specular (the polygon under the LTC's inverse matrix; one
            // instance of polygonCosine in the shader keeps its link time down).
            bool ltc = lights.cone[i].w > 0.5;
            float diffuse = ltc ? 0.0 : areaIlluminance(i, q, vWorldPos, n), specular = 0.0;
            int passes = ltc ? (lights.cone[i].z > 0.0 ? 2 : 1) : 0;
            for (int k = 0; k < passes; ++k) {
                float v = polygonCosine(q, k == 0 ? frame : ltcMinv * frame);
                if (k == 0)
                    diffuse = v;
                else
                    specular = ltcMagnitude * v / Pi;
            }
            Lo += (kd * (lights.color[i].w * diffuse) + ks * (lights.cone[i].z * specular)) * areaRadiance(i) * lightFactor(i, vis);
        }
        c.rgb = Lo + emissive;
        // Alpha Fresnel (R4M§6): a = α · mix(range.x, range.y, (1 − N·V)^p), V position-based.
        if (kind == 3 && u.v4LightDir[1].x > 0.0)
            // A drawn back face (Expert BACKSIDE) looks along its own surface too: |N·V|, not the
            // grazing angle the clamped NV gives it, which turned glass opaque and bright [I].
            c.a *= mix(u.v4LightDir[1].y, u.v4LightDir[1].z, pow(1.0 - (frontFace ? NV : max(abs(dot(n, V)), 1e-4)), u.v4LightDir[1].x));
    }
#ifdef OBC_STAGE
    {
        ObcStageIn si;
        si.color = c;
        si.frag_coord = vec2(gl_FragCoord.x, u.stageInfo.w > 0.5 ? u.stageInfo.z - gl_FragCoord.y : gl_FragCoord.y);
        si.frame_size = u.stageInfo.yz;
        si.object_uv = vTex;
        si.object_pos = (inverse(u.model) * vec4(vWorldPos, 1.0)).xyz;
        si.lit_color = vColor;
        si.normal = normalize(vNormal);
        si.world_pos = vWorldPos;
        si.view_dir = normalize(u.cameraPos.w > 0.5 ? u.cameraPos.xyz - vWorldPos : u.toViewer.xyz);
        si.texture_st = st;
        si.textured = u.flags.y;
        // A particle item's glowColor: (time, 1, 0, −alpha threshold) (a Glow splat's has w 1).
        bool particle = u.glowColor.y > 0.5 && u.glowColor.w <= 0.0;
        si.particle = particle ? vParticle : vec4(0.0);
        if (particle)
            si.object_uv = vSprite;
        si.time = particle ? u.glowColor.x : 0.0;
        c = obc_stage(si);
    }
#endif
    if (v4 && lights.fog.x > 0.5) {
        // Fog (R4H§5) on the view depth z: linear clamp((z − START) / LENGTH),
        // EXP / EXP2 1 − e^(−(DENSITY·d)^k) with d = max(z − START, 0) in
        // metres (world units / 100) [I]; c' = mix(c, COLOR, INTENSITY · f).
        float z = dot(u.cameraPos.xyz - vWorldPos, u.toViewer.xyz);
        float f;
        if (lights.fog.x < 1.5)
            f = lights.fog.w > 0.0 ? clamp((z - lights.fog.z) / lights.fog.w, 0.0, 1.0) : step(lights.fog.z, z);
        else {
            float d = max(z - lights.fog.z, 0.0) * 0.01 * lights.fogColor.w;
            f = 1.0 - exp(-(lights.fog.x > 2.5 ? d * d : d));
        }
        c.rgb = mix(c.rgb, lights.fogColor.rgb, lights.fog.y * f);
    }
    if (u.b4f.w > 0.5) {
        // A Projector's texture on a Projection Target (PB4F§9) [I]: inside the
        // projector's frustum, multiplied with the lit colour or replacing it.
        vec4 pc = u.projector * vec4(vWorldPos, 1.0);
        if (pc.w > 0.0) {
            vec2 puv = pc.xy / pc.w * 0.5 + 0.5;
            if (all(greaterThanEqual(puv, vec2(0.0))) && all(lessThanEqual(puv, vec2(1.0)))) {
                vec4 texel = texture(tex, vec2(puv.x, 1.0 - puv.y));
                c.rgb = u.b4f.w < 1.5 ? c.rgb * texel.rgb : texel.rgb;
            }
        }
    }
    float a = clamp(c.a * u.params.y, 0.0, 1.0);
    if (a > 0.9995) // interpolated vertex alpha of an opaque item is not exactly 1
        a = 1.0;
#ifdef OBC_SHARP
    a *= sharp;
#endif
    // A Mask Source fragment below the alpha threshold does not mask (RK§1.3, measured): V3 —
    // a mask from 0.0022 (none at 0.00215; the constant leaves room for the float product);
    // V4 — any alpha above 0 masks: 1e-6 does, 1e-8 (which reads back 0.000000) does not.
    if (maskSource && a < (v4 ? 5e-7 : 0.002199))
        discard;
    // The alpha mask of a particle set (SKA§34.1): glowColor.w < 0 holds −threshold (glowColor is a
    // Glow splat's alone, whose w is 1).
    if (u.glowColor.w < 0.0 && a < -u.glowColor.w)
        discard;
    if (v4 && u.glowOffset.z > 1.5) // an advanced render mode, colour only (XB§4.2)
        fragColor = vec4(advancedBlend(int(u.glowOffset.w + 0.5), c.rgb, a), a);
    else if (v4 && u.glowOffset.z > 0.5) // the states that take the straight colour (XB§4.1)
        fragColor = vec4(c.rgb, a);
    else if (v4)
        fragColor = vec4(c.rgb * a, a); // premultiplied linear; the output pass encodes it (R4T§5)
    else
        fragColor = vec4(c.rgb, a);     // classic: src·α + dst·(1 − α) on 8-bit values (RM§5.2)
}
