// The V4 scene-level render settings (v4/tonemapping.md, v4/ibl.md,
// v4/postfx-v4.md). Their file fields are S§13.1, §13.4, §13.5
// (codec::SceneSettingKey): a loaded scene renders with its own settings
// (v4SettingsFrom(SceneGlobals)); the native interpreter serves them as scene
// properties and hands them to the renderer (native/V4Scene.h, SceneSource /
// ViewDelta::Globals).
#pragma once

#include <QString>

#include <array>
#include <functional>

namespace obc::codec {
struct SceneGlobals;
}

namespace obc::render {

// The V4 scene settings the renderer applies (v4/tonemapping.md R4T§5–6 for
// the output encoding and the colour limits; the environment for R2c).
struct V4Settings {
    bool gammaCorrection = true;   // GLOBALS*GAMMA_CORRECTION: c^(1/2.2), else linear
    bool limitOutput = true;       // COLOR_LIMITS*LIMIT_OUTPUT
    double limitMin = 0, limitMax = 1; // on the encoded value
    // R4T§1–4: GLOBALS*COLOR_CORRECTION gates exposure, saturation, contrast,
    // lift, gamma and gain (all under TONEMAPPING* on the wire);
    // GLOBALS*TONEMAPPING gates the Hable curve.
    bool colorCorrection = false, toneMapping = false;
    double exposure = 0, saturation = 1, contrast = 1;
    std::array<double, 3> lift{0, 0, 0}, gamma{1, 1, 1}, gain{1, 1, 1};
    double shoulderStrength = 0.22, linearStrength = 0.30, linearAngle = 0.10;
    double toeStrength = 0.20, toeNumerator = 0.01, toeDenominator = 0.30, whitePoint = 11.2;
    // The environment (v4/ibl.md R4E§1): ENVIRONMENT_MAP*INTENSITY (linear
    // /100), *ROTATION (degrees about +Y), *USE_DEFAULT (without an image: the
    // built-in environment, else no image-based lighting).
    double environmentIntensity = 100, environmentRotation = 0;
    bool environmentUseDefault = true;
    // ENVIRONMENT_MAP*RENDER: the environment drawn as the frame's opaque
    // background (its sharpest level along the view ray, × INTENSITY / 100).
    bool environmentRender = false;
    // SSAO (v4/postfx-v4.md R4P§1): `#S*AO*MODE SSAO` switches it on; the
    // parameters are GLOBALS*SSAO*… (RANGE in world units, BLUR_KERNEL K<n>
    // as its tap count n, the edge-aware K1E / K2E as 1 / 2 with ssaoBlurEdge).
    bool ssao = false;
    double ssaoFactor = 1, ssaoRange = 10, ssaoCulling = 2, ssaoThreshold = 2, ssaoCompensate = 3, ssaoBlurFactor = 3;
    int ssaoSamples = 16, ssaoBlurKernel = 8, ssaoBlurIterations = 2;
    bool ssaoBlurEdge = false;
    // SSR (v4/postfx-v4.md R4P§2): GLOBALS*SSR switches it on (a new scene's
    // default; only materials with REFLECTIVE 1 receive it), the parameters
    // are GLOBALS*SSR*… (FADE_DISTANCE and MAX_THICKNESS in world units).
    bool ssr = false;
    double ssrStrength = 0.4, ssrVignette = 0.5, ssrFadeDistance = 5000, ssrRoughnessScale = 0.5, ssrBrdfBias = 0.7;
    double ssrMaxThickness = 30, ssrMaxRoughness = 0.6, ssrReprojectFactor = 0.2, ssrDenoiseStrength = 3;
    int ssrMinRays = 2, ssrMaxRays = 16, ssrMaxIterations = 64, ssrMaxHistory = 2;
    bool ssrDenoise = true, ssrHalfResolution = false;
    // Bloom (R4P§3): GLOBALS*BLOOM and GLOBALS*BLOOM*…
    bool bloom = false;
    double bloomIntensity = 1, bloomThreshold = 1, bloomSoftThreshold = 0.5;
    int bloomIterations = 2;
    // Light glares (R4P§5): GLOBALS*LIGHT_GLARES and GLOBALS*LIGHT_GLARES*…
    // (angles in degrees, LENGTH as on the wire, the spectral colours linear RGB).
    bool glares = false;
    double glareIntensity = 5, glareThreshold = 1, glareSoftThreshold = 0.15, glareLength = 5, glareSpread = 1.2;
    double glareAngleOffset = 15, glareAngleStep = 45, glareSwirl = 0;
    int glareSamples = 50, glareStreaks = 4;
    std::array<std::array<double, 3>, 3> glareColours{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
    // Chromatic aberration (R4P§4): GLOBALS*CHROMATIC_ABERRATION and the
    // per-channel OFFSET_R / G / B (x y in output pixels, +y up).
    bool chromaticAberration = false;
    std::array<std::array<double, 2>, 3> caOffsets{{{0, 0}, {2, 0}, {0, 2}}};
    // The program format's height: the offsets are pixels of that format, so a frame
    // rendered smaller (an editor view) shifts by offset × frame height / this [V: the
    // 960 × 540 reference frames of a 1080-line engine shift by half the offset]. 0: frame pixels.
    int referenceHeight = 0;
    // Fog (render/v4/r2h.md R4H§5): GLOBALS*FOG and GLOBALS*FOG*… (START,
    // LENGTH in world units of view depth; COLOR linear RGB).
    enum FogMode { FogLinear = 0, FogExp = 1, FogExp2 = 2 };
    bool fog = false;
    int fogMode = FogLinear;
    double fogIntensity = 0.5, fogStart = 1000, fogLength = 10000, fogDensity = 1;
    std::array<double, 3> fogColor{0.8, 0.8, 0.8};
    // Anti-aliasing (R4H§7): MSAA override and sample count, the resolve
    // filter, the software AA (ANTIALIASING_MODE), TAA's jitter and clip box /
    // contribution (%), SHADING_RATE (%).
    enum AaMode { AaOff = 0, AaFxaa = 1, AaTaa = 2 };
    int aaMode = AaOff;
    bool msaaOverride = false;
    int msaaSamples = 1;
    bool resolveTriangle = false;
    bool jitter = true;
    double shadingRate = 0;
    double taaClipBoxScale = 100, taaContribution = 10;
    // Depth of field (R4H§6): DEFOCUS_MODE ACTIVE; the parameters are the
    // camera's (CameraParams::defocus).
    bool defocus = false;
    // Shadows (R4H§1, §2, §4.3): ENABLE_SHADOWS, SHADOW_TYPE (V4 draws shadow
    // maps for both values), GLOBALS*SHADOW_COLOR (stored, no effect: R2-7),
    // SHADOWMAPS*RESOLUTION (log2 of the map size), PCF_SAMPLES (0/1/2: 1,
    // 3 × 3, 5 × 5 taps), ALPHA_DISCARD_THRESHOLD.
    bool shadows = true;
    int shadowType = 0;
    bool shadowColor = true;
    int shadowResolution = 11, shadowPcf = 0;
    double shadowAlphaDiscard = 0.5;
    // The scene's depth function (render/scene-graph.md RG§2.2), V3 and V4 alike despite the
    // struct's name: GLOBALS*DEPTH_FUNCTION LEQUAL (also a scene without the field), LESS, or a
    // stored invalid value (-1), which V3 draws as LEQUAL and V4 as LESS.
    enum class DepthFunction { LessOrEqual, Less, Invalid };
    DepthFunction depthFunction = DepthFunction::LessOrEqual;
    // At equal depth the later item wins (LEQUAL) or the earlier one (LESS) for `v4` scenes.
    bool laterWinsAtEqualDepth(bool v4) const
    {
        return depthFunction == DepthFunction::LessOrEqual || (depthFunction == DepthFunction::Invalid && !v4);
    }

    // SHOW_POSTPROCESSING 0 on a view (v4/README.md, steps 4, 6, 9): SSAO, SSR and the post
    // chain off; lighting, shadows and the colour pipeline as they are.
    void disablePostEffects()
    {
        ssao = ssr = fog = bloom = glares = chromaticAberration = defocus = false;
    }
};

// The settings from `#S*` property values by path ("GLOBALS*SSR*STRENGTH");
// an empty or unparsable value gives the row's default.
V4Settings v4SettingsFrom(const std::function<QString(const char *)> &value);
// The settings a scene file holds (defaults where a field is absent).
V4Settings v4SettingsFrom(const codec::SceneGlobals &globals);

} // namespace obc::render
