#version 440
// The V4 output pass (v4/tonemapping.md R4T§5–7): the resolved linear
// premultiplied RGBA16F scene colour → RGBA8 encoded premultiplied RGB with
// linear alpha, the bytes the snapshot holds. The encoding is a 256 × 256
// table built on the CPU from Shading.h's v4Encode and indexed by the half's
// bits (r: round(255·clamp(c)^(1/2.2)), g: round(255·clamp(c))), so the GPU
// bytes equal the CPU read-back of R1 bit for bit (R4X§4). GAMMA_CORRECTION
// off takes the linear code; the colour limits clamp the encoded value
// (R4T§6). A 32-bit float target (no RGBA16F support) is encoded arithmetically,
// and so is every pixel while colour correction or tone mapping is on (R4T§1–4:
// exposure, saturation, contrast → Hable curve → gain, lift, gamma).
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform Output {
    vec4 params; // x gamma correction (1 / 0), y limit output (1 / 0), z limit min, w limit max
    vec4 extra;  // x half-float source (1) / float source (0), y colour correction, z tone mapping, w 1 / hable(white point)
    vec4 cc;     // x 2^EXPOSURE, y SATURATION, z CONTRAST
    vec4 lift, gamma, gain; // rgb, per channel (gain and gamma ≤ 1, R4T§4)
    vec4 hableP; // A B C D
    vec4 hableQ; // E F, z 1: the Masking weights in maskTex (R4H§9)
};
layout(binding = 1) uniform sampler2D scene;
layout(binding = 2) uniform sampler2D lut;
// Masking (render/masks.md RK§7): per pixel the TONEMAP (r) and GAMMA (g)
// weights, the amounts of tone mapping and gamma correction applied.
layout(binding = 3) uniform sampler2D maskTex;

// The binary16 bits of a value that is exactly a half (the texel of an
// RGBA16F target); GLSL 3.30 has no packHalf2x16.
uint halfBits(float x)
{
    uint f = floatBitsToUint(x);
    uint sign = (f >> 16u) & 0x8000u;
    int e = int((f >> 23u) & 0xFFu) - 127 + 15;
    uint m = f & 0x7FFFFFu;
    if (e <= 0) {
        if (e < -10)
            return sign;                       // zero
        return sign | ((m | 0x800000u) >> uint(14 - e)); // subnormal half
    }
    if (e >= 31)
        return sign | 0x7C00u | (m != 0u ? 0x200u : 0u);
    return sign | (uint(e) << 10u) | (m >> 13u);
}

float code(float h, bool gamma)
{
    if (extra.x > 0.5) {
        uint bits = halfBits(h);
        vec4 e = texelFetch(lut, ivec2(int(bits & 255u), int(bits >> 8u)), 0);
        return round((gamma ? e.r : e.g) * 255.0);
    }
    float c = clamp(h, 0.0, 1.0);
    return round(255.0 * (gamma ? pow(c, 1.0 / 2.2) : c));
}

vec3 hable(vec3 x)
{
    float A = hableP.x, B = hableP.y, C = hableP.z, D = hableP.w, E = hableQ.x, F = hableQ.y;
    return (x * (A * x + C * B) + D * E) / (x * (A * x + B) + D * F) - E / F;
}

// R4T§1–4 on the linear colour; the result is encoded arithmetically.
vec3 graded(vec3 x)
{
    if (extra.y > 0.5) {
        x *= cc.x;
        float Y = dot(x, vec3(0.2126, 0.7152, 0.0722));
        x = vec3(Y) + (x - vec3(Y)) * cc.y;
        const float P = 1.146; // the measured contrast pivot (R4T§2)
        x = mix(vec3(0.0), P * pow(max(x, vec3(1e-30)) / P, vec3(cc.z)), greaterThan(x, vec3(0.0)));
    }
    if (extra.z > 0.5)
        x = hable(max(x, vec3(0.0))) * extra.w;
    if (extra.y > 0.5)
        x = pow(max(x * gain.rgb + lift.rgb, vec3(0.0)), gamma.rgb);
    return x;
}

void main()
{
    vec4 c = texelFetch(scene, ivec2(gl_FragCoord.xy), 0);
    bool gamma = params.x > 0.5;
    vec3 enc;
    // Masking (RK§7, measured): the weights are the amounts applied — x = mix(c, T(c), TONEMAP),
    // out = mix(x, x^(1/2.2), GAMMA); (1, 1) without the built-in.
    vec2 w = hableQ.z > 0.5 ? texelFetch(maskTex, ivec2(gl_FragCoord.xy), 0).rg : vec2(1.0);
    if (w.x < 1.0 || w.y < 1.0) {
        vec3 lin = clamp(c.rgb, 0.0, 1.0);
        vec3 x = extra.y > 0.5 || extra.z > 0.5 ? mix(lin, clamp(graded(c.rgb), 0.0, 1.0), w.x) : lin;
        vec3 e = gamma ? mix(x, pow(x, vec3(1.0 / 2.2)), w.y) : x;
        enc = round(255.0 * e) / 255.0;
    } else if (extra.y > 0.5 || extra.z > 0.5) {
        vec3 x = clamp(graded(c.rgb), 0.0, 1.0);
        enc = round(255.0 * (gamma ? pow(x, vec3(1.0 / 2.2)) : x)) / 255.0;
    } else {
        enc = vec3(code(c.r, gamma), code(c.g, gamma), code(c.b, gamma)) / 255.0;
    }
    if (params.y > 0.5)
        enc = clamp(enc, vec3(params.z), vec3(params.w)); // on the encoded value, not a remap (R4T§6)
    float a = code(c.a, false);
    fragColor = vec4(round(enc * 255.0), a) / 255.0;
}
