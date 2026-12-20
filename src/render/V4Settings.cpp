// V4 scene settings from property values (V4Settings.h).
#include "V4Settings.h"

#include "codec/SceneData.h"

#include <QStringList>

#include <algorithm>

namespace obc::render {

V4Settings v4SettingsFrom(const std::function<QString(const char *)> &str)
{
    auto num = [&](const char *prop, double def) {
        bool ok = false;
        const double x = str(prop).toDouble(&ok);
        return ok ? x : def;
    };
    auto vec3 = [&](const char *prop, double def) {
        const QStringList v = str(prop).split(u' ', Qt::SkipEmptyParts);
        std::array<double, 3> out{def, def, def};
        for (int k = 0; k < 3 && v.size() == 3; ++k)
            out[size_t(k)] = v[k].toDouble();
        return out;
    };
    V4Settings v4;
    v4.gammaCorrection = num("GLOBALS*GAMMA_CORRECTION", 1) != 0;
    v4.limitOutput = num("GLOBALS*COLOR_LIMITS*LIMIT_OUTPUT", 1) != 0;
    // COLOR_LIMITS* and GAMMA_CORRECTION*OUTPUT_LIMIT_*: one clamp with the tighter of both (R4T§6).
    v4.limitMin = std::max(num("GLOBALS*COLOR_LIMITS*OUTPUT_LIMIT_MIN", 0), num("GLOBALS*GAMMA_CORRECTION*OUTPUT_LIMIT_MIN", 0));
    v4.limitMax = std::min(num("GLOBALS*COLOR_LIMITS*OUTPUT_LIMIT_MAX", 1), num("GLOBALS*GAMMA_CORRECTION*OUTPUT_LIMIT_MAX", 1));
    v4.colorCorrection = num("GLOBALS*COLOR_CORRECTION", 0) != 0;
    v4.toneMapping = num("GLOBALS*TONEMAPPING", 0) != 0;
    v4.exposure = num("GLOBALS*TONEMAPPING*EXPOSURE", 0);
    v4.saturation = num("GLOBALS*TONEMAPPING*SATURATION", 1);
    v4.contrast = num("GLOBALS*TONEMAPPING*CONTRAST", 1);
    v4.lift = vec3("GLOBALS*TONEMAPPING*LIFT", 0);
    v4.gamma = vec3("GLOBALS*TONEMAPPING*GAMMA", 1);
    v4.gain = vec3("GLOBALS*TONEMAPPING*GAIN", 1);
    v4.shoulderStrength = num("GLOBALS*TONEMAPPING*SHOULDER_STRENGTH", 0.22);
    v4.linearStrength = num("GLOBALS*TONEMAPPING*LINEAR_STRENGTH", 0.30);
    v4.linearAngle = num("GLOBALS*TONEMAPPING*LINEAR_ANGLE", 0.10);
    v4.toeStrength = num("GLOBALS*TONEMAPPING*TOE_STRENGTH", 0.20);
    v4.toeNumerator = num("GLOBALS*TONEMAPPING*TOE_NUMERATOR", 0.01);
    v4.toeDenominator = num("GLOBALS*TONEMAPPING*TOE_DENOMINATOR", 0.30);
    v4.whitePoint = num("GLOBALS*TONEMAPPING*WHITE_POINT", 11.2);
    v4.environmentIntensity = num("ENVIRONMENT_MAP*INTENSITY", 100);
    v4.environmentRotation = num("ENVIRONMENT_MAP*ROTATION", 0);
    v4.environmentUseDefault = num("ENVIRONMENT_MAP*USE_DEFAULT", 1) != 0;
    v4.environmentRender = num("ENVIRONMENT_MAP*RENDER", 0) != 0;
    // SSAO (R4P§1): AO*MODE and the GLOBALS*SSAO* parameters.
    v4.ssao = str("AO*MODE") == QLatin1String("SSAO");
    v4.ssaoFactor = num("GLOBALS*SSAO*FACTOR", 1);
    v4.ssaoSamples = int(num("GLOBALS*SSAO*SAMPLES", 16));
    v4.ssaoRange = num("GLOBALS*SSAO*RANGE", 10);
    v4.ssaoCulling = num("GLOBALS*SSAO*CULLING", 2);
    v4.ssaoThreshold = num("GLOBALS*SSAO*THRESHOLD", 2);
    v4.ssaoCompensate = num("GLOBALS*SSAO*COMPENSATE", 3);
    v4.ssaoBlurIterations = int(num("GLOBALS*SSAO*BLUR_ITERATIONS", 2));
    v4.ssaoBlurFactor = num("GLOBALS*SSAO*BLUR_FACTOR", 3);
    if (const QString k = str("GLOBALS*SSAO*BLUR_KERNEL"); k.startsWith(u'K')) {
        v4.ssaoBlurEdge = k.endsWith(u'E');
        v4.ssaoBlurKernel = k.mid(1, v4.ssaoBlurEdge ? k.size() - 2 : -1).toInt();
    }
    // SSR (R4P§2): GLOBALS*SSR and its parameters.
    v4.ssr = num("GLOBALS*SSR", 1) != 0;
    v4.ssrStrength = num("GLOBALS*SSR*STRENGTH", 0.4);
    v4.ssrVignette = num("GLOBALS*SSR*VIGNETTE", 0.5);
    v4.ssrFadeDistance = num("GLOBALS*SSR*FADE_DISTANCE", 5000);
    v4.ssrRoughnessScale = num("GLOBALS*SSR*ROUGHNESS_SCALE", 0.5);
    v4.ssrBrdfBias = num("GLOBALS*SSR*BRDF_BIAS", 0.7);
    v4.ssrMinRays = int(num("GLOBALS*SSR*MIN_RAYS", 2));
    v4.ssrMaxRays = int(num("GLOBALS*SSR*MAX_RAYS", 16));
    v4.ssrMaxThickness = num("GLOBALS*SSR*MAX_THICKNESS", 30);
    v4.ssrMaxIterations = int(num("GLOBALS*SSR*MAX_ITERATIONS", 64));
    v4.ssrMaxRoughness = num("GLOBALS*SSR*MAX_ROUGHNESS", 0.6);
    v4.ssrMaxHistory = int(num("GLOBALS*SSR*MAX_HISTORY", 2));
    v4.ssrReprojectFactor = num("GLOBALS*SSR*REPROJECT_FACTOR", 0.2);
    v4.ssrDenoise = num("GLOBALS*SSR*DENOISE", 1) != 0;
    v4.ssrDenoiseStrength = num("GLOBALS*SSR*DENOISE_STRENGTH", 3);
    v4.ssrHalfResolution = num("GLOBALS*SSR*USE_HALF_RESOLUTION", 0) != 0;
    // Bloom, light glares, chromatic aberration (R4P§3–5).
    v4.bloom = num("GLOBALS*BLOOM", 0) != 0;
    v4.bloomIntensity = num("GLOBALS*BLOOM*INTENSITY", 1);
    v4.bloomThreshold = num("GLOBALS*BLOOM*THRESHOLD", 1);
    v4.bloomSoftThreshold = num("GLOBALS*BLOOM*SOFT_THRESHOLD", 0.5);
    v4.bloomIterations = int(num("GLOBALS*BLOOM*ITERATIONS", 2));
    v4.glares = num("GLOBALS*LIGHT_GLARES", 0) != 0;
    v4.glareIntensity = num("GLOBALS*LIGHT_GLARES*INTENSITY", 5);
    v4.glareThreshold = num("GLOBALS*LIGHT_GLARES*THRESHOLD", 1);
    v4.glareSoftThreshold = num("GLOBALS*LIGHT_GLARES*SOFT_THRESHOLD", 0.15);
    v4.glareSamples = int(num("GLOBALS*LIGHT_GLARES*SAMPLES", 50));
    v4.glareLength = num("GLOBALS*LIGHT_GLARES*LENGTH", 5);
    v4.glareStreaks = int(num("GLOBALS*LIGHT_GLARES*STREAK_COUNT", 4));
    v4.glareSpread = num("GLOBALS*LIGHT_GLARES*SPREAD", 1.2);
    v4.glareAngleOffset = num("GLOBALS*LIGHT_GLARES*ANGLE_OFFSET", 15);
    v4.glareAngleStep = num("GLOBALS*LIGHT_GLARES*ANGLE_STEP", 45);
    v4.glareSwirl = num("GLOBALS*LIGHT_GLARES*SWIRL", 0);
    const char *spectral[3] = {"GLOBALS*LIGHT_GLARES*SPECTRAL_COLOR1", "GLOBALS*LIGHT_GLARES*SPECTRAL_COLOR2",
                               "GLOBALS*LIGHT_GLARES*SPECTRAL_COLOR3"};
    for (size_t k = 0; k < 3; ++k)
        if (str(spectral[k]).split(u' ', Qt::SkipEmptyParts).size() == 3) // else the default R, G, B
            v4.glareColours[k] = vec3(spectral[k], 0);
    v4.chromaticAberration = num("GLOBALS*CHROMATIC_ABERRATION", 0) != 0;
    const char *caProps[3] = {"GLOBALS*CHROMATIC_ABERRATION*OFFSET_R", "GLOBALS*CHROMATIC_ABERRATION*OFFSET_G",
                              "GLOBALS*CHROMATIC_ABERRATION*OFFSET_B"};
    for (size_t c = 0; c < 3; ++c) {
        const QStringList v = str(caProps[c]).split(u' ', Qt::SkipEmptyParts);
        if (v.size() == 2)
            v4.caOffsets[c] = {v[0].toDouble(), v[1].toDouble()};
    }
    // Fog, anti-aliasing, depth of field (R4H§1, §2).
    v4.fog = num("GLOBALS*FOG", 0) != 0;
    {
        const QString m = str("GLOBALS*FOG*MODE");
        v4.fogMode = m == QLatin1String("EXP") ? V4Settings::FogExp : m == QLatin1String("EXP2") ? V4Settings::FogExp2 : V4Settings::FogLinear;
    }
    v4.fogIntensity = num("GLOBALS*FOG*INTENSITY", 0.5);
    v4.fogStart = num("GLOBALS*FOG*START", 1000);
    v4.fogLength = num("GLOBALS*FOG*LENGTH", 10000);
    v4.fogDensity = num("GLOBALS*FOG*DENSITY", 1);
    if (str("GLOBALS*FOG*COLOR").split(u' ', Qt::SkipEmptyParts).size() == 3)
        v4.fogColor = vec3("GLOBALS*FOG*COLOR", 0.8);
    {
        const QString m = str("GLOBALS*ANTIALIASING_MODE");
        v4.aaMode = m == QLatin1String("FXAA") ? V4Settings::AaFxaa : m == QLatin1String("TAA") ? V4Settings::AaTaa : V4Settings::AaOff;
    }
    v4.msaaOverride = num("GLOBALS*MSAA", 0) != 0;
    v4.msaaSamples = int(num("GLOBALS*MSAA_SAMPLES", 1));
    v4.resolveTriangle = str("GLOBALS*RESOLVE*FILTER") == QLatin1String("TRIANGLE");
    v4.jitter = num("GLOBALS*JITTER", 1) != 0;
    v4.shadingRate = num("GLOBALS*SHADING_RATE", 0);
    v4.taaClipBoxScale = num("GLOBALS*TAA*CLIP_BOX_SCALE", 100);
    v4.taaContribution = num("GLOBALS*TAA*CONTRIBUTION", 10);
    v4.defocus = str("DEFOCUS_MODE") == QLatin1String("ACTIVE");
    // Shadows (R4H§1, §2).
    v4.shadows = num("ENABLE_SHADOWS", 1) != 0;
    v4.shadowType = str("SHADOW_TYPE") == QLatin1String("SHADOWMAP") ? 1 : 0;
    v4.shadowColor = num("GLOBALS*SHADOW_COLOR", 1) != 0;
    v4.shadowResolution = std::clamp(int(num("GLOBALS*SHADOWMAPS*RESOLUTION", 11)), 7, 12);
    v4.shadowPcf = std::clamp(int(num("GLOBALS*SHADOWMAPS*PCF_SAMPLES", 0)), 0, 2);
    v4.shadowAlphaDiscard = std::clamp(num("GLOBALS*SHADOWMAPS*ALPHA_DISCARD_THRESHOLD", 0.5), 0.0, 1.0);
    // RG§2.2: LEQUAL by default and without the field; any other stored value reads -1.
    if (const QString df = str("GLOBALS*DEPTH_FUNCTION"); df == QLatin1String("LESS"))
        v4.depthFunction = V4Settings::DepthFunction::Less;
    else if (!df.isEmpty() && df != QLatin1String("LEQUAL"))
        v4.depthFunction = V4Settings::DepthFunction::Invalid;
    return v4;
}

V4Settings v4SettingsFrom(const codec::SceneGlobals &g)
{
    return v4SettingsFrom([&](const char *prop) {
        const codec::SceneSetting *s = g.setting(QString::fromLatin1(prop));
        return s ? s->text() : QString();
    });
}

} // namespace obc::render
