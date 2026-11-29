#version 440
// FXAA (render/v4/r2h.md R4H§7 [I]: after tone mapping, on the encoded LDR
// frame), after the published FXAA 3.11 "quality" algorithm (T. Lottes 2011):
// local contrast test on luma, edge direction from the 3 × 3 luma, a search
// along the edge for its ends, a sub-pixel blend from the neighbourhood
// average; the frame is re-sampled bilinearly at the shifted position.

layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform Fxaa {
    vec4 size; // xy frame size, zw 1 / size
} u;

layout(binding = 1) uniform sampler2D src;

const float EdgeThreshold = 0.166, EdgeThresholdMin = 0.0833, Subpix = 0.75;
const int Steps = 12;
const float StepSize[12] = float[12](1.0, 1.0, 1.0, 1.0, 1.0, 1.5, 2.0, 2.0, 2.0, 2.0, 4.0, 8.0);

float luma(vec4 c) { return dot(c.rgb, vec3(0.299, 0.587, 0.114)); }
float lumaAt(vec2 uv) { return luma(textureLod(src, uv, 0.0)); }
float lumaOff(ivec2 p, ivec2 o, ivec2 last) { return luma(texelFetch(src, clamp(p + o, ivec2(0), last), 0)); }

void main()
{
    ivec2 p = ivec2(gl_FragCoord.xy);
    ivec2 last = ivec2(u.size.xy) - 1;
    vec2 inv = u.size.zw;
    vec2 uv = (vec2(p) + 0.5) * inv;
    vec4 centre = texelFetch(src, p, 0);
    float lM = luma(centre);
    float lN = lumaOff(p, ivec2(0, 1), last), lS = lumaOff(p, ivec2(0, -1), last);
    float lE = lumaOff(p, ivec2(1, 0), last), lW = lumaOff(p, ivec2(-1, 0), last);
    float lMax = max(lM, max(max(lN, lS), max(lE, lW)));
    float lMin = min(lM, min(min(lN, lS), min(lE, lW)));
    float range = lMax - lMin;
    if (range < max(EdgeThresholdMin, lMax * EdgeThreshold)) {
        fragColor = centre;
        return;
    }
    float lNE = lumaOff(p, ivec2(1, 1), last), lNW = lumaOff(p, ivec2(-1, 1), last);
    float lSE = lumaOff(p, ivec2(1, -1), last), lSW = lumaOff(p, ivec2(-1, -1), last);
    float lNS = lN + lS, lWE = lW + lE;
    float edgeH = abs(-2.0 * lW + lNW + lSW) + 2.0 * abs(-2.0 * lM + lNS) + abs(-2.0 * lE + lNE + lSE);
    float edgeV = abs(-2.0 * lS + lSW + lSE) + 2.0 * abs(-2.0 * lM + lWE) + abs(-2.0 * lN + lNW + lNE);
    bool horizontal = edgeH >= edgeV; // the edge runs along x: step across it in y
    float l1 = horizontal ? lS : lW, l2 = horizontal ? lN : lE;
    float g1 = abs(l1 - lM), g2 = abs(l2 - lM);
    bool firstSteeper = g1 >= g2;
    float gradientScaled = 0.25 * max(g1, g2);
    float stepLen = horizontal ? inv.y : inv.x;
    float lLocal;
    if (firstSteeper) {
        stepLen = -stepLen;
        lLocal = 0.5 * (l1 + lM);
    } else
        lLocal = 0.5 * (l2 + lM);
    vec2 cur = uv;
    if (horizontal)
        cur.y += 0.5 * stepLen;
    else
        cur.x += 0.5 * stepLen;
    vec2 along = horizontal ? vec2(inv.x, 0.0) : vec2(0.0, inv.y);
    vec2 uv1 = cur - along, uv2 = cur + along;
    float e1 = lumaAt(uv1) - lLocal, e2 = lumaAt(uv2) - lLocal;
    bool done1 = abs(e1) >= gradientScaled, done2 = abs(e2) >= gradientScaled;
    for (int i = 1; i < Steps && !(done1 && done2); ++i) {
        if (!done1) {
            uv1 -= along * StepSize[i];
            e1 = lumaAt(uv1) - lLocal;
            done1 = abs(e1) >= gradientScaled;
        }
        if (!done2) {
            uv2 += along * StepSize[i];
            e2 = lumaAt(uv2) - lLocal;
            done2 = abs(e2) >= gradientScaled;
        }
    }
    float d1 = horizontal ? uv.x - uv1.x : uv.y - uv1.y;
    float d2 = horizontal ? uv2.x - uv.x : uv2.y - uv.y;
    bool nearer1 = d1 < d2;
    float dMin = min(d1, d2);
    float edgeLength = d1 + d2;
    float pixelOffset = -dMin / edgeLength + 0.5;
    bool centreSmaller = lM < lLocal;
    bool correct = ((nearer1 ? e1 : e2) < 0.0) != centreSmaller;
    float finalOffset = correct ? pixelOffset : 0.0;
    float lAvg = (2.0 * (lNS + lWE) + lNE + lNW + lSE + lSW) / 12.0;
    float sub1 = clamp(abs(lAvg - lM) / range, 0.0, 1.0);
    float sub2 = (-2.0 * sub1 + 3.0) * sub1 * sub1;
    finalOffset = max(finalOffset, sub2 * sub2 * Subpix);
    vec2 fuv = uv;
    if (horizontal)
        fuv.y += finalOffset * stepLen;
    else
        fuv.x += finalOffset * stepLen;
    fragColor = textureLod(src, fuv, 0.0);
}
