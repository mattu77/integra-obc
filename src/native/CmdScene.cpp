// NC§4 (scenes: lifecycle and identity), §14 (scene settings), the scene
// level of §13 and §24 (EDITED_OBJECTS).
#include "Commands.h"
#include "codec/LiveChannels.h"
#include "Elements.h"
#include "Model.h"
#include "Persistence.h"
#include "Props.h"
#include "ScriptBridge.h"
#include "Templates.h"
#include "V4Scene.h"

#include "codec/SceneData.h"
#include "render/Plugin.h"

#include <QRegularExpression>

#include <algorithm>

namespace obc::native {

// CmdSlots.cpp: the scene plugin list.
bool addSceneFunction(Runtime &rt, const Catalog &cat, Element *doc, const QString &name);
QStringList sceneFunctionNames(const Element *doc);

using namespace el;

namespace {

// Scene settings without a mapped file field (NC§14; P§9 defaults).
const Prop kSceneProps[] = {
    {"KEY_RENDERMODE", Prop::Enum, "SINGLE", -1e300, 1e300, "CONFIG DOUBLE SINGLE"},
    {"GLOBALS*DEFAULT_KEY_RENDERMODE", Prop::Enum, "ONE_MINUS_SRC_ALPHA", -1e300, 1e300, "ONE_MINUS_SRC_ALPHA ONE DISABLED"},
    {"ENABLE_SHADOWS", Prop::Bool, "1"},
    {"GLOBALS*TONEMAPPING*USE_COLOR_LUT", Prop::Bool, "0"},
    {"CULLING", Prop::Bool, "1"},
    {"BACKFACE_CULLING", Prop::Bool, "1"},
    {"ENVIRONMENT_MAP*INTENSITY", Prop::Float, "100"},
    {"ENVIRONMENT_MAP*ROTATION", Prop::Float, "0"},
    {"ENVIRONMENT_MAP*USE_DEFAULT", Prop::Bool, "1"},
    {"ENVIRONMENT_MAP*RENDER", Prop::Bool, "0"},
    {"CAMERA_ASPECT", Prop::Enum, "ASPECT_CONFIG", -1e300, 1e300,
     "ASPECT_CONFIG ASPECT_4X3 ASPECT_16X9_HORIZONTAL ASPECT_16X9_VERTICAL ASPECT_USER ASPECT_FORMAT"},
    {"USER_ASPECT", Prop::Float, "1.3333334"},
    // Anti-aliasing (render/v4/r2h.md R4H§1, §2) [V].
    {"GLOBALS*ANTIALIASING_MODE", Prop::Enum, "INACTIVE", -1e300, 1e300, "INACTIVE FXAA TAA"},
    {"GLOBALS*TAA*CONTRIBUTION", Prop::Float, "10", 1, 75},
    {"GLOBALS*TAA*CLIP_BOX_SCALE", Prop::Float, "100", 50, 150},
    {"GLOBALS*MSAA", Prop::Bool, "0"},
    {"GLOBALS*MSAA_SAMPLES", Prop::Int, "1"}, // 1, 4, 8, 16 only (Commands::scene)
    {"GLOBALS*JITTER", Prop::Bool, "1"},
    {"GLOBALS*RESOLVE*FILTER", Prop::Enum, "AVERAGE", -1e300, 1e300, "AVERAGE TRIANGLE"},
    {"GLOBALS*SHADING_RATE", Prop::Float, "0", 0, 100},
    {"DEFOCUS_MODE", Prop::Enum, "INACTIVE", -1e300, 1e300, "INACTIVE ACTIVE"},
    // Shadows (render/v4/r2h.md R4H§1, §2) [V]: a number for SHADOW_TYPE is stored invalid (-1).
    {"SHADOW_TYPE", Prop::Enum, "STENCIL", -1e300, 1e300, "STENCIL SHADOWMAP"},
    {"GLOBALS*SHADOW_COLOR", Prop::Bool, "1"},
    {"GLOBALS*SHADOWMAPS*RESOLUTION", Prop::Int, "11", 7, 12},
    {"GLOBALS*SHADOWMAPS*PCF_SAMPLES", Prop::Int, "0", 0, 2},
    {"GLOBALS*SHADOWMAPS*ALPHA_DISCARD_THRESHOLD", Prop::Float, "0.5", 0, 1},
    {"GLOBALS*DEPTH_FUNCTION", Prop::Enum, "LEQUAL", -1e300, 1e300, "LESS LEQUAL"},
    {"GLOBALS*TEXT_BB_STYLE", Prop::Enum, "FULL_HEIGHT", -1e300, 1e300, "TIGHT FULL_HEIGHT MAX_SIZE 2X_TIGHT"},
    {"GLOBALS*GAMMA_CORRECTION", Prop::Bool, "1"},
    {"GLOBALS*GAMMA", Prop::Float, "1"},
    {"GLOBALS*COLOR_CORRECTION", Prop::Bool, "0"},
    {"GLOBALS*COLOR_LUT", Prop::String, ""},
    {"GLOBALS*COLOR_LIMITS*LIMIT_OUTPUT", Prop::Bool, "1"},
    {"GLOBALS*COLOR_LIMITS*OUTPUT_LIMIT_MIN", Prop::Float, "0"},
    {"GLOBALS*COLOR_LIMITS*OUTPUT_LIMIT_MAX", Prop::Float, "1"},
    {"GLOBALS*GAMMA_CORRECTION*OUTPUT_LIMIT_MIN", Prop::Float, "0"},
    {"GLOBALS*GAMMA_CORRECTION*OUTPUT_LIMIT_MAX", Prop::Float, "1"},
    {"GLOBALS*BLOOM*THRESHOLD", Prop::Float, "1"},
    {"GLOBALS*BLOOM*SOFT_THRESHOLD", Prop::Float, "0.5"},
    {"GLOBALS*BLOOM*ITERATIONS", Prop::Int, "2"},
    {"GLOBALS*FOG", Prop::Bool, "0"},
    // Fog (R4H§2) [V]: MODE takes a name only (Commands::scene).
    {"GLOBALS*FOG*MODE", Prop::Enum, "LINEAR", -1e300, 1e300, "LINEAR EXP EXP2"},
    {"GLOBALS*FOG*COLOR", Prop::Color3Short, "0.8 0.8 0.8", 0, 1},
    {"GLOBALS*FOG*START", Prop::Float, "1000", 0},
    {"GLOBALS*FOG*INTENSITY", Prop::Float, "0.5", 0, 1},
    {"GLOBALS*FOG*LENGTH", Prop::Float, "10000", 0},
    {"GLOBALS*FOG*DENSITY", Prop::Float, "1", 0},
    {"GLOBALS*SSR", Prop::Bool, "1"},
    {"GLOBALS*SSR*STRENGTH", Prop::Float, "0.4"},
    // R4P§2: the further SSR parameters (defaults of a new scene).
    {"GLOBALS*SSR*VIGNETTE", Prop::Float, "0.5"},
    {"GLOBALS*SSR*FADE_DISTANCE", Prop::Float, "5000"},
    {"GLOBALS*SSR*ROUGHNESS_SCALE", Prop::Float, "0.5"},
    {"GLOBALS*SSR*BRDF_BIAS", Prop::Float, "0.7"},
    {"GLOBALS*SSR*MIN_RAYS", Prop::Int, "2"},
    {"GLOBALS*SSR*MAX_RAYS", Prop::Int, "16"},
    {"GLOBALS*SSR*MAX_THICKNESS", Prop::Float, "30"},
    {"GLOBALS*SSR*MAX_ITERATIONS", Prop::Int, "64"},
    {"GLOBALS*SSR*MAX_ROUGHNESS", Prop::Float, "0.6"},
    {"GLOBALS*SSR*MAX_HISTORY", Prop::Int, "2"},
    {"GLOBALS*SSR*REPROJECT_FACTOR", Prop::Float, "0.2"},
    {"GLOBALS*SSR*DENOISE", Prop::Bool, "1"},
    {"GLOBALS*SSR*DENOISE_STRENGTH", Prop::Float, "3"},
    {"GLOBALS*SSR*USE_HALF_RESOLUTION", Prop::Bool, "0"},
    {"GLOBALS*TONEMAPPING*EXPOSURE", Prop::Float, "0"},
    {"GLOBALS*TONEMAPPING*WHITE_POINT", Prop::Float, "11.2"},
    // Tone curve and colour correction (v4/tonemapping.md R4T§2–4; wire form [I]).
    {"GLOBALS*TONEMAPPING*SATURATION", Prop::Float, "1"},
    {"GLOBALS*TONEMAPPING*CONTRAST", Prop::Float, "1"},
    {"GLOBALS*TONEMAPPING*LIFT", Prop::Vec3Short, "0 0 0"},
    {"GLOBALS*TONEMAPPING*GAMMA", Prop::Vec3Short, "1 1 1"},
    {"GLOBALS*TONEMAPPING*GAIN", Prop::Vec3Short, "1 1 1"},
    {"GLOBALS*TONEMAPPING*SHOULDER_STRENGTH", Prop::Float, "0.22"},
    {"GLOBALS*TONEMAPPING*LINEAR_STRENGTH", Prop::Float, "0.3"},
    {"GLOBALS*TONEMAPPING*LINEAR_ANGLE", Prop::Float, "0.1"},
    {"GLOBALS*TONEMAPPING*TOE_STRENGTH", Prop::Float, "0.2"},
    {"GLOBALS*TONEMAPPING*TOE_NUMERATOR", Prop::Float, "0.01"},
    {"GLOBALS*TONEMAPPING*TOE_DENOMINATOR", Prop::Float, "0.3"},
    {"GLOBALS*BLOOM*KEY_INTENSITY", Prop::Float, "0"},
    {"GLOBALS*LIGHT_GLARES", Prop::Bool, "0"},
    {"GLOBALS*LIGHT_GLARES*INTENSITY", Prop::Float, "5"},
    // R4P§5: the further light-glare parameters; defaults and clamps R4H§2 [V].
    {"GLOBALS*LIGHT_GLARES*THRESHOLD", Prop::Float, "1"},
    {"GLOBALS*LIGHT_GLARES*SOFT_THRESHOLD", Prop::Float, "0.15"},
    {"GLOBALS*LIGHT_GLARES*SAMPLES", Prop::Int, "50", 1, 80},
    {"GLOBALS*LIGHT_GLARES*LENGTH", Prop::Float, "5", 0},
    {"GLOBALS*LIGHT_GLARES*STREAK_COUNT", Prop::Int, "4", 2, 8},
    {"GLOBALS*LIGHT_GLARES*SPREAD", Prop::Float, "1.2"},
    {"GLOBALS*LIGHT_GLARES*ANGLE_OFFSET", Prop::Float, "15", -1e300, 360},
    {"GLOBALS*LIGHT_GLARES*ANGLE_STEP", Prop::Float, "45"},
    {"GLOBALS*LIGHT_GLARES*SWIRL", Prop::One, "0"},
    {"GLOBALS*LIGHT_GLARES*SPECTRAL_COLOR1", Prop::Color3Short, "1 0 0"},
    {"GLOBALS*LIGHT_GLARES*SPECTRAL_COLOR2", Prop::Color3Short, "0 1 0"},
    {"GLOBALS*LIGHT_GLARES*SPECTRAL_COLOR3", Prop::Color3Short, "0 0 1"},
    {"GLOBALS*CHROMATIC_ABERRATION", Prop::Bool, "0"},
    // R4P§4: per-channel offsets in output pixels (+y up), new-scene defaults.
    {"GLOBALS*CHROMATIC_ABERRATION*OFFSET_R", Prop::Vec2Short, "0 0"},
    {"GLOBALS*CHROMATIC_ABERRATION*OFFSET_G", Prop::Vec2Short, "2 0"},
    {"GLOBALS*CHROMATIC_ABERRATION*OFFSET_B", Prop::Vec2Short, "0 2"},
    {"GLOBALS*DLSS", Prop::Bool, "0"},
    {"GLOBALS*DLSS*QUALITY", Prop::Enum, "MAX_QUALITY", -1e300, 1e300, "MAX_PERFORMANCE BALANCE MAX_QUALITY ULTRA_PERFORMANCE"},
    {"GLOBALS*SSAO*FACTOR", Prop::Float, "1"},
    {"GLOBALS*SSAO*SAMPLES", Prop::Int, "16"},
    // R4P§1: the further SSAO parameters (defaults of a new scene).
    {"GLOBALS*SSAO*RANGE", Prop::Float, "10"},
    {"GLOBALS*SSAO*CULLING", Prop::Float, "2"},
    {"GLOBALS*SSAO*THRESHOLD", Prop::Float, "2"},
    {"GLOBALS*SSAO*COMPENSATE", Prop::Float, "3"},
    {"GLOBALS*SSAO*BLUR_KERNEL", Prop::Enum, "K8", -1e300, 1e300, "K6 K8 K12 K16 K24 K32 K1E K2E"},
    {"GLOBALS*SSAO*BLUR_ITERATIONS", Prop::Int, "2"},
    {"GLOBALS*SSAO*BLUR_FACTOR", Prop::Float, "3"},
    {"GLOBAL_ILLUMINATION_FX*ENABLED", Prop::Bool, "0", -1e300, 1e300, nullptr, false, "1"},
    {"AO*MODE", Prop::Enum, "INACTIVE", -1e300, 1e300, "INACTIVE SSAO HBAO"},
    {"FRAME_RATE", Prop::Int, "1", -1e300, 1e300, nullptr, true},
    {"INITIALIZE*TYPE", Prop::Int, "0"},
    {"INITIALIZE*DIRECTOR", Prop::String, ""},
    {"INITIALIZE*FREQUENCY", Prop::Int, "1"},
    {"INITIALIZE*COMMAND", Prop::String, ""},
};

Element *globalsEl(Scene &s)
{
    return path(s.document(), {0x06B0, 0x06B0});
}

Element *backgroundMaterial(Scene &s)
{
    return path(globalsEl(s), {0x0696, 0x0600});
}

} // namespace

// The GET form of a scene setting stored in the file (codec::SceneSettingKey),
// or a null string when the scene has no such field.
QString fileSettingText(Scene &s, const QString &prop)
{
    const codec::SceneSettingKey *k = codec::findSceneSetting(prop);
    if (!k || !s.document())
        return {};
    return settingText(codec::sceneSettingElement(s.document(), *k), *k);
}

QString settingText(const codec::Element *e, const codec::SceneSettingKey &kk)
{
    const codec::SceneSettingKey *k = &kk;
    const auto v = codec::readSceneSetting(e, *k);
    if (!v)
        return {};
    const double x = (*v)[0];
    switch (k->kind) {
    case codec::SceneSettingKey::U8:
    case codec::SceneSettingKey::U32:
    case codec::SceneSettingKey::Bit16: return QString::number(qint64(x));
    case codec::SceneSettingKey::Layers: return formatLayerSet(quint32(qint64(x)));
    case codec::SceneSettingKey::Coded: {
        const QString n = codec::sceneSettingCodeName(*k, quint32(qint64(x)));
        return n.isNull() ? QStringLiteral("-1") : n;
    }
    case codec::SceneSettingKey::Enum: {
        const QStringList names = QString::fromLatin1(k->enums).split(u' ', Qt::SkipEmptyParts);
        return qint64(x) >= 0 && qint64(x) < names.size() ? names[int(x)] : QStringLiteral("-1");
    }
    case codec::SceneSettingKey::F32:
        if (k->scale == 1 || k->scale == 100)
            return fmt::shortFloat(float(x / k->scale) * float(k->scale)); // float maths (INTENSITY 12.5 → 0.125 → 12.5)
        return fmt::shortDouble(x); // ROTATION 90 → 90.00000250447816 (S§13.4)
    case codec::SceneSettingKey::F32x2: return fmt::shortList({float((*v)[0]), float((*v)[1])});
    case codec::SceneSettingKey::F32x3: return fmt::shortList({float((*v)[0]), float((*v)[1]), float((*v)[2])});
    }
    return {};
}

namespace {

bool setFileSetting(Scene &s, const codec::SceneSettingKey &k, const QString &canonical)
{
    return writeSetting(codec::sceneSettingElement(s.document(), k), k, canonical);
}

} // namespace

bool writeSetting(codec::Element *e, const codec::SceneSettingKey &k, const QString &canonical)
{
    if (!e)
        return false;
    std::array<double, 3> v{};
    switch (k.kind) {
    case codec::SceneSettingKey::Enum: {
        const qsizetype i = QString::fromLatin1(k.enums).split(u' ', Qt::SkipEmptyParts).indexOf(canonical);
        if (i < 0)
            return false;
        v[0] = double(i);
        break;
    }
    case codec::SceneSettingKey::Coded: {
        // A name of the row, else invalid: stored 0xFFFFFFFF, read -1 (RG§2.2 [V]).
        v[0] = double(codec::sceneSettingCode(k, canonical).value_or(0xFFFFFFFFu));
        break;
    }
    case codec::SceneSettingKey::F32x2: {
        const QStringList t = canonical.split(u' ', Qt::SkipEmptyParts);
        if (t.size() != 2)
            return false;
        v[0] = t[0].toDouble();
        v[1] = t[1].toDouble();
        break;
    }
    case codec::SceneSettingKey::F32x3: {
        const QStringList t = canonical.split(u' ', Qt::SkipEmptyParts);
        if (t.size() != 3)
            return false;
        // TONEMAPPING*GAMMA / GAIN: components clamped to ≤ 1 (S§13.4).
        const bool clampOne = QLatin1String(k.prop).endsWith(QLatin1String("*GAMMA")) || QLatin1String(k.prop).endsWith(QLatin1String("*GAIN"));
        for (int i = 0; i < 3; ++i)
            v[size_t(i)] = clampOne ? std::min(t[i].toDouble(), 1.0) : t[i].toDouble();
        break;
    }
    case codec::SceneSettingKey::F32:
        // The wire float as the file stores it (degrees → radians in f32, S§13.5).
        v[0] = double(float(canonical.toDouble() / k.scale)) * k.scale;
        break;
    default: v[0] = canonical.toDouble(); break;
    }
    codec::writeSceneSetting(e, k, v);
    return true;
}

QString sceneInfoLine(const Scene &s)
{
    QString line = QStringLiteral("#%1, %2, #ref=0, channel=%3").arg(s.handle).arg(s.uuid.isEmpty() ? fmt::nullUuid() : s.uuid).arg(s.isTemplate ? 1 : 0);
    if (s.session)
        line += QStringLiteral(", session=1");
    return line;
}

bool Commands::setRenderEngine(Scene &s, bool v4)
{
    if (v4 == s.v4)
        return false;
    // NP§4.2: exactly three fields differ between the templates; the content
    // is kept (no conversion, UI §10.1).
    Element *doc = s.document();
    setU32(tableValue(doc, 11), v4 ? 4 : 3);
    // FOREGROUND_GRAPHICS_PRIORITY (1003 / 07E3) stays: a V3 save renumbers it (GMA§3.2 [V]).
    s.v4 = v4;
    m_rt.structureChanged(s);
    return true;
}

Reply Commands::sceneVerb(ParsedCommand &c, Interpreter::Outcome *async)
{
    const QString &v = c.verb;
    if (v == QLatin1String("NEW")) {
        // S-01: from the template of SCENE_DEFAULTS*RENDERENGINE_VERSION (NP§4).
        if (!c.args.value(0).isEmpty())
            return fail(QStringLiteral("could not create object"));
        ParsedCommand def = ParsedCommand::parse(QStringLiteral("CONFIGURATION*SCENE_DEFAULTS*RENDERENGINE_VERSION GET"));
        const bool v4 = mainGroup(def).payload != QLatin1String("V3");
        if (!m_rt.templates().isValid())
            return fail(m_rt.templates().error());
        QString err;
        auto s = model::build(m_rt, m_rt.templates().scene(v4), &err);
        if (!s)
            return fail(err);
        if (!v4) {
            // The V3 template is a V3 save (FOREGROUND_GRAPHICS_PRIORITY renumbered to 2); a new
            // scene holds 300 in memory as a V4 one (GMA§2.5, §3.2 [V]); its save writes 2 again.
            if (Element *e = codec::mediaHeader(s->document()) ? kid(codec::mediaHeader(s->document()), 0x1003) : nullptr)
                setU32(e, 300);
            if (Element *e = kid(codec::legacyVideoBlock(s->document()), 0x07E3))
                setU32(e, 300);
        }
        s->session = true;
        s->muxSession = client().muxSession; // a MUX session's own scene (o5.md O5§5.2)
        s->dirty = false;
        s->versionText = QStringLiteral("0.0.0.0");
        Scene *p = m_rt.addScene(std::move(s));
        m_rt.bind(p->handle, Obj::Scene, p->handle);
        m_in.scripts().sceneCreated(*p);
        return ok(QStringLiteral("SCENE*#%1").arg(p->handle));
    }
    if (v == QLatin1String("INFO")) {
        QStringList lines;
        for (Scene *s : m_rt.scenes())
            lines << sceneInfoLine(*s);
        if (lines.isEmpty())
            return ok();
        return ok(lines.join(QStringLiteral("\n ")) + u'\n');
    }
    if (v == QLatin1String("IS_CHANGED")) {
        Scene *s = sceneOf(c.args.value(0));
        if (!s)
            return fail(why::invalidLocation());
        return ok(s->dirty ? QStringLiteral("1") : QStringLiteral("0"));
    }
    if (v == QLatin1String("MARK_UNCHANGED")) {
        Scene *s = sceneOf(c.args.value(0));
        if (!s)
            return fail(why::invalidLocation());
        s->dirty = false;
        return ok();
    }
    if (v == QLatin1String("CLOSE")) {
        Scene *s = sceneOf(c.args.value(0));
        if (!s)
            return fail(why::invalidLocation());
        m_in.scripts().sceneClosing(*s); // VS-SC34: OnSceneClose first
        closeScene(m_rt, *s);
        return ok();
    }
    if (v == QLatin1String("LOAD"))
        return persist::load(*this, c, async);
    if (v == QLatin1String("SAVE"))
        return persist::save(*this, c, async);
    if (v == QLatin1String("SAVE_AS"))
        return persist::saveAs(*this, c, async);
    if (v == QLatin1String("RELOAD"))
        return persist::reload(*this, c, async);
    return fail(why::invalidCommand(v));
}

void closeScene(Runtime &rt, Scene &s)
{
    // S-05: the scene with its templates; undo instances named after it stay
    // until POP (the editor pops them, E§1.4).
    const Handle h = s.handle;
    QList<Handle> templates;
    for (Scene *t : rt.scenes())
        if (t->isTemplate && t->templateHost == h)
            templates << t->handle;
    for (Handle t : templates)
        rt.removeScene(t);
    rt.removeScene(h);
}

Reply Commands::sceneObject(Scene &s, ParsedCommand &c, int first)
{
    const QStringList steps = c.steps.mid(first);
    const QString prop = steps.join(u'*');
    const QString &v = c.verb;
    const bool get = v == QLatin1String("GET");
    const bool set = v == QLatin1String("SET");
    const QString S = loc(s.handle);

    if (steps.isEmpty()) {
        if (v == QLatin1String("SEARCH_IN_SCRIPT"))
            return fail(why::notAvailable());
        return fail(why::invalidCommand(v));
    }
    const QString head = steps.first();

    // Identity (S-10 … S-16).
    if (prop == QLatin1String("UUID") && get)
        return ok(s.uuid.isEmpty() ? fmt::nullUuid() : s.uuid);
    if (prop == QLatin1String("NAME") && get)
        return ok(s.name.isEmpty() ? S : s.name);
    if (prop == QLatin1String("LOCATION_PATH") && get) {
        if (s.name.isEmpty())
            return ok(QStringLiteral("SCENE*") + S);
        QString folder = s.folder;
        if (folder.startsWith(u'/'))
            folder.remove(0, 1);
        return ok(QStringLiteral("SCENE*") + (folder.isEmpty() ? s.name : folder + u'/' + s.name));
    }
    if (prop == QLatin1String("VERSION") && get)
        return ok(QStringLiteral("%1 5.3.0.60024 0").arg(s.versionText.isEmpty() ? QStringLiteral("0.0.0.0") : s.versionText));
    if (prop == QLatin1String("RENDERENGINE_VERSION")) {
        if (get)
            return ok(s.v4 ? QStringLiteral("V4") : QStringLiteral("V3"));
        if (set) {
            const QString want = c.args.value(0);
            if (want != QLatin1String("V3") && want != QLatin1String("V4"))
                return ok();
            setRenderEngine(s, want == QLatin1String("V4"));
            return ok();
        }
    }
    if (prop == QLatin1String("MERGE_STYLE")) {
        if (get)
            return ok(s.mergeStyle);
        if (set) {
            s.mergeStyle = c.args.value(0);
            return ok();
        }
    }
    if (prop == QLatin1String("LAYERS") && get) {
        static const char *names[] = {"Main", "SSR Foreground", "Overlay", "Auxiliary"};
        QString out;
        for (int i = 0; i < 4 && i < s.layers.size(); ++i)
            out += QStringLiteral("{ #%1 0 \"%2\" } ").arg(s.layers[i]).arg(QLatin1String(names[i]));
        return ok(out);
    }
    if (prop == QLatin1String("CURRENT_CAMERA")) {
        if (get)
            return ok(QString::number(s.currentCamera));
        if (set) {
            QString r;
            const auto n = parseFloat(c.args, &r);
            if (!n)
                return fail(r);
            if (int(*n) < 1 || int(*n) > 16)
                return fail(why::outOfRange());
            s.currentCamera = int(*n);
            if (Runtime::View *view = m_rt.viewShowing(s.handle))
                view->stateDirty = true;
            return ok();
        }
    }
    if (prop == QLatin1String("DEFAULT_CAMERA")) {
        Element *e = path(globalsEl(s), {0x0692});
        if (get)
            return ok(QString::number(getU32(e, 0) + 1));
        if (set) {
            QString r;
            const auto n = parseFloat(c.args, &r);
            if (!n)
                return fail(r);
            if (int(*n) < 1 || int(*n) > 16)
                return fail(why::outOfRange());
            setU32(e, quint32(int(*n) - 1));
            m_rt.globalsChanged(s);
            return ok();
        }
    }
    if (prop == QLatin1String("EDITED_OBJECTS")) {
        if (get) {
            if (s.editedCamera > 0)
                return ok(QStringLiteral("{#%1}").arg(s.cameras.value(s.editedCamera - 1)));
            QStringList hs;
            for (Handle h : s.edited)
                hs << loc(h);
            return ok(u'{' + hs.join(u' ') + u'}');
        }
        if (set) {
            // S-23: a container, a quoted list, {} or a camera location.
            QString arg = c.raw.trimmed();
            if (arg.startsWith(u'"') && arg.endsWith(u'"') && arg.size() >= 2)
                arg = arg.mid(1, arg.size() - 2);
            if (arg.startsWith(u'{') && arg.endsWith(u'}'))
                arg = arg.mid(1, arg.size() - 2);
            s.edited.clear();
            s.editedCamera = 0;
            static const QRegularExpression cam(QStringLiteral("^(?:SCENE\\*)?#\\d+\\*CAMERA(\\d+)$"));
            if (const auto m = cam.match(arg.trimmed()); m.hasMatch()) {
                s.editedCamera = m.captured(1).toInt();
            } else {
                for (const QString &t : arg.split(u' ', Qt::SkipEmptyParts))
                    if (Container *k = containerOf(t); k && k->scene == s.handle && !s.edited.contains(k->handle))
                        s.edited.append(k->handle);
            }
            if (Runtime::View *view = m_rt.viewShowing(s.handle))
                view->stateDirty = true;
            command(QStringLiteral("NO_DELAY ANIMATOR SELECT_CHANGED"));
            command(QStringLiteral("NO_DELAY ANIMATOR SELECT_CHANGED"));
            return ok();
        }
    }
    if (prop == QLatin1String("EDITED_OBJECT") && get) {
        if (s.editedCamera > 0)
            return ok(QStringLiteral("%1*CAMERA%2").arg(S).arg(s.editedCamera));
        return ok(s.edited.isEmpty() ? QString() : loc(s.edited.first()));
    }
    // The Media Asset manager (live-inputs.md LI§2.5, CmdLive.cpp).
    if (head == QLatin1String("MEDIA_ASSETS"))
        return mediaAssets(s, c, first + 1);
    if (prop == QLatin1String("INFOTEXT")) {
        Element *e = kid(s.document(), 0x06CF);
        if (get)
            return ok(getString(e));
        if (set) {
            setString(e, fmt::engineString(c.raw));
            m_rt.touch(s);
            return ok();
        }
    }
    if (prop == QLatin1String("INITIALIZE*LOAD")) {
        Element *e = kid(s.document(), 0x06CA);
        if (get)
            return ok(QString::number(getU8(e)));
        if (set) {
            QString r;
            const auto n = parseFloat(c.args, &r);
            if (!n)
                return fail(r);
            setU8(e, *n != 0 ? 1 : 0);
            m_rt.touch(s);
            return ok();
        }
    }
    if (prop == QLatin1String("FUNCTION") && get) {
        // The scene plugins, `FUNCTION*<Name>` space-joined ("" without one, S-32; PC3§11 [V]).
        QStringList names;
        for (const QString &f : sceneFunctionNames(s.root.child(0x0690)))
            names << QStringLiteral("FUNCTION*") + f;
        return ok(names.join(u' '));
    }
    if (prop == QLatin1String("MISSING_PLUGINS") && get) {
        // OBC addition: the plugins the scene uses that this renderer has no class for
        // (kept in the scene and saved, not drawn): `FUNCTION*<Name>`, `GEOM*<Name>`,
        // `SHADER*<Name>` space-joined, sorted; "" when every plugin is there.
        QStringList missing;
        auto check = [&missing](uint32_t kind, const char *prefix, const QString &name) {
            if (name.isEmpty() || render::pluginHost().findClass(kind, name))
                return;
            const QString item = QLatin1String(prefix) + u'*' + name;
            if (!missing.contains(item))
                missing << item;
        };
        for (const QString &f : sceneFunctionNames(s.root.child(0x0690))) {
            if (!render::pluginHost().findClass(OBC_KIND_SCENE_FUNCTION, f))
                check(OBC_KIND_CONTAINER_FUNCTION, "FUNCTION", f);
        }
        for (const Container *k : m_rt.preorder(s, true)) {
            const Element *c = &k->get().el;
            for (const QString &f : model::functionNames(c))
                check(OBC_KIND_CONTAINER_FUNCTION, "FUNCTION", f);
            if (model::hasGeometry(c))
                if (const QString g = model::geometryPluginName(c); !render::isKnownPlugin(g))
                    check(OBC_KIND_GEOMETRY, "GEOM", g);
            if (model::has(c, 0x0335))
                check(OBC_KIND_SHADER, "SHADER", getString(path(const_cast<Element *>(c), {0x0335, 0x0A80, 0x0623})));
        }
        std::sort(missing.begin(), missing.end());
        return ok(missing.join(u' '));
    }
    if (prop == QLatin1String("CAMERA_NEAR") || prop == QLatin1String("GLOBALS*CAMERA*NEAR")
        || prop == QLatin1String("CAMERA_FAR") || prop == QLatin1String("GLOBALS*CAMERA*FAR")) {
        Element *e = kid(globalsEl(s), prop.endsWith(QLatin1String("NEAR")) ? 0x0698 : 0x0699);
        if (get)
            return ok(fmt::shortFloat(getF32(e, prop.endsWith(QLatin1String("NEAR")) ? 50 : 20000)));
        if (set) {
            QString r;
            const auto f = parseFloat(c.args, &r);
            if (!f)
                return fail(r);
            setF32(e, *f);
            m_rt.globalsChanged(s);
            return ok();
        }
    }
    // The environment image (render/v4/ibl.md R4E§1; S§13.5: document key 0x0C, a V4 texture
    // slot <0006 class 0x011B> <0770 <0777 <0004 [i]>>>).
    if (prop == QLatin1String("ENVIRONMENT_MAP")) {
        Element *sv = tableValue(s.document(), 0x0C);
        if (get) {
            const Element *ref = path(sv, {0x0770, 0x0777, 0x0004});
            const int i = ref ? int(getU32(ref)) : -1;
            return i >= 0 && i < s.references.size() ? ok(QStringLiteral("TEXTURE_IMAGE*") + loc(imageHandle(s, s.references[i]))) : ok();
        }
        if (set) {
            if (!sv)
                return fail(why::notAvailable());
            const QString arg = fmt::engineString(c.raw);
            if (arg.isEmpty() || arg == QLatin1String("NULL")) {
                sv->children.clear();
                sv->parts.clear();
                sv->appendChild(Element::leaf(0x0006, QByteArray(6, '\0')));
                m_rt.globalsChanged(s);
                return ok();
            }
            const auto id = assetIdOf(arg);
            if (!id)
                return fail(why::invalidParameter());
            const Handle sh = s.handle;
            return withAssets({*id}, [sh, id](Commands &cmd) -> Reply {
                Runtime &rt = cmd.rt();
                Scene *sc = rt.scene(sh);
                Element *v = sc ? tableValue(sc->document(), 0x0C) : nullptr;
                if (!v || !rt.assets.contains(*id))
                    return fail(QStringLiteral("could not load image"));
                v->children.clear();
                v->parts.clear();
                QByteArray h(6, '\0');
                h[2] = char(0x1B);
                h[3] = char(0x01);
                v->appendChild(Element::leaf(0x0006, h));
                Element t(0x0770);
                Element r(0x0777);
                r.appendChild(Element::leaf(0x0004, u32Bytes(quint32(cmd.referenceIndex(*sc, *id)))));
                t.appendChild(std::move(r));
                v->appendChild(std::move(t));
                cmd.imageHandle(*sc, *id);
                rt.globalsChanged(*sc);
                cmd.loadingInformation(*id, "IMAGE");
                return ok();
            });
        }
    }
    // The image drop zones of Global Settings (ui/global-media-assets.md GMA§2.6).
    if (steps.value(1) == QLatin1String("IMAGE")) {
        static const QStringList zones{QStringLiteral("BACKGROUND"), QStringLiteral("FOREGROUND"), QStringLiteral("AUX"), QStringLiteral("DEPTH")};
        if (const int z = int(zones.indexOf(head)); z >= 0)
            return sceneImageZone(s, codec::ImageZone(z), c, first);
    }
    // GFX channels: the TARGET the GFX video output checks (GMA§2.4).
    if (head == QLatin1String("GFX"))
        return gfxChannel(s, c, first);
    // Image channels (image-channels.md IC§2).
    if (head == QLatin1String("IMAGECHANNEL"))
        return imageChannel(s, c, first);
    if (prop == QLatin1String("NO_GFX_CHANNELS") && get)
        return ok(QStringLiteral("32"));
    // Background colour (G-01): the background material's COLOR convenience.
    if (prop == QLatin1String("BACKGROUND*COLOR*COLOR") || prop == QLatin1String("GLOBALS*BACKGROUND*COLOR*COLOR")
        || prop.startsWith(QLatin1String("BACKGROUND*COLOR*")) || prop.startsWith(QLatin1String("GLOBALS*BACKGROUND*COLOR*"))) {
        ParsedCommand d = c;
        const QString rest = prop.mid(prop.indexOf(QLatin1String("COLOR*")) + 6);
        d.steps = QStringList{S, QStringLiteral("BACKGROUND"), rest};
        Reply r = sceneMaterial(s, backgroundMaterial(s), s.background, rest, d);
        if (!r.error && set)
            m_rt.globalsChanged(s);
        return r;
    }
    // Render sequence (S§13.1): globals 0695, the index of the name; FULLSCREEN also makes the
    // background material opaque (its alpha 1), another value transparent again (0) [V].
    if (prop == QLatin1String("BACKGROUND*ALPHA")) {
        const codec::SceneSettingKey *k = codec::findSceneSetting(prop);
        const QStringList names = QString::fromLatin1(k->enums).split(u' ', Qt::SkipEmptyParts);
        constexpr quint32 Fullscreen = 1, AutoKey = 4;
        Element *e = kid(globalsEl(s), 0x0695);
        if (get) {
            const quint32 i = getU32(e, AutoKey);
            return ok(i < quint32(names.size()) ? names[int(i)] : QString::number(qint32(i)));
        }
        if (set) {
            const qsizetype i = names.indexOf(c.args.value(0));
            if (i < 0)
                return ok(); // not a render sequence: the value stays [I]
            Element *g = globalsEl(s);
            if (!g)
                return fail(why::notAvailable());
            if (!e)
                e = &setChild(g, Element::leaf(0x0695, u32Bytes(AutoKey)));
            const quint32 before = getU32(e, AutoKey);
            setU32(e, quint32(i));
            // The background material's alpha (0601; `BACKGROUND*COLOR*ALPHA` 100 / 0) [V files].
            if ((before == Fullscreen) != (quint32(i) == Fullscreen))
                setF32(kid(backgroundMaterial(s), 0x0601), quint32(i) == Fullscreen ? 1.0f : 0.0f);
            m_rt.globalsChanged(s);
            return ok();
        }
    }
    // Masks (render/masks.md RK§2, §3): inverted layers 06A1, the free layers.
    if (prop == QLatin1String("MASK_INVERT") || prop == QLatin1String("GLOBALS*MASK_INVERT")) {
        Element *e = kid(globalsEl(s), 0x06A1);
        if (get)
            return ok(formatLayerSet(getU32(e, 0)));
        if (set) {
            if (!e)
                return fail(why::notAvailable());
            setU32(e, parseLayerSet(c.args));
            m_rt.globalsChanged(s);
            return ok();
        }
    }
    if (prop == QLatin1String("NUMBER_OF_MASK_BITS") && get)
        return ok(fileSettingText(s, QStringLiteral("ENABLE_SHADOWS")) == QLatin1String("0") ? QStringLiteral("8") : QStringLiteral("6"));
    // Mapped globals (S§13.1): bloom 660C, tonemapping key 1, AA key 8.
    if (prop == QLatin1String("GLOBALS*BLOOM")) {
        Element *e = kid(globalsEl(s), 0x660C);
        if (get)
            return ok(QString::number(getU8(e)));
        if (set) {
            QString r;
            const auto n = parseFloat(c.args, &r);
            if (!n)
                return fail(r);
            setU8(e, *n != 0);
            m_rt.globalsChanged(s);
            return ok();
        }
    }
    if (prop == QLatin1String("GLOBALS*TONEMAPPING")) {
        Element *e = tableValue(globalsEl(s), 1);
        if (get)
            return ok(QString::number(getU8(e)));
        if (set) {
            QString r;
            const auto n = parseFloat(c.args, &r);
            if (!n)
                return fail(r);
            setU8(e, *n != 0);
            m_rt.globalsChanged(s);
            return ok();
        }
    }
    if (prop == QLatin1String("GLOBALS*BLOOM*INTENSITY")) {
        Element *e = tableValue(kid(tableValue(globalsEl(s), 13), 0x202E), 0x103);
        if (get)
            return ok(fmt::shortFloat(getF32(e, 1)));
        if (set) {
            QString r;
            const auto f = parseFloat(c.args, &r);
            if (!f)
                return fail(r);
            setF32(e, *f);
            m_rt.globalsChanged(s);
            return ok();
        }
    }
    if (const Prop *p = findProp(kSceneProps, prop)) {
        // R4H§1, §2 [V]: the values the engine refuses (the stored value is kept).
        if (set && p->name == QLatin1String("GLOBALS*MSAA_SAMPLES")) {
            QString r;
            const auto n = parseFloat(c.args, &r);
            if (!n)
                return fail(r);
            if (*n != 1 && *n != 4 && *n != 8 && *n != 16)
                return fail(QStringLiteral("Invalid sample count: should be one of [1,4,8,16]"));
        }
        if (set && p->name == QLatin1String("GLOBALS*FOG*MODE") && c.args.size() == 1
            && !QString::fromLatin1(p->enums).split(u' ').contains(c.args[0]))
            return fail(QStringLiteral("provided arguments invalid"));
        // Rows with a file field (S§13.1, §13.4, §13.5): the file holds the
        // value; the side table only what the file cannot store.
        if (const codec::SceneSettingKey *fk = codec::findSceneSetting(prop); fk && (get || (set && !p->readOnly))) {
            if (const QString f = fileSettingText(s, prop); !f.isNull()) {
                if (get)
                    return s.side.contains(prop) ? sideProperty(*p, s.side, prop, c, nullptr) : ok(f);
                QString r;
                const auto val = parseValue(*p, c, &r);
                if (!val)
                    return fail(r);
                if (setFileSetting(s, *fk, *val))
                    s.side.remove(prop);
                else
                    s.side.insert(prop, *val);
                m_rt.globalsChanged(s);
                return ok(p->setReply ? QString::fromLatin1(p->setReply) : QString());
            }
        }
        bool changed = false;
        Reply r = sideProperty(*p, s.side, prop, c, &changed);
        if (changed && affectsV4Settings(prop))
            m_rt.globalsChanged(s); // the renderer's V4 settings (ViewDelta::Globals)
        else if (changed)
            m_rt.touch(s);
        return r;
    }
    if (head == QLatin1String("BLOOM") || head == QLatin1String("FOG") || head == QLatin1String("SSR")
        || head == QLatin1String("TONEMAPPING"))
        return fail(why::invalidCommand(v)); // only under GLOBALS (V:05)

    // Scene plugins (DataPool, Presets): FUNCTION SET BUILT_IN*FUNCTION*<Name>, FUNCTION GET, and
    // FUNCTION*<Name>*<param> GET / SET / INVOKE, hosted in the interpreter mirror (PC3§11).
    if (head == QLatin1String("FUNCTION") && steps.size() >= 3)
        return sceneFunction(s, steps[1], c, first + 2);
    if (head == QLatin1String("FUNCTION") && steps.size() == 1) {
        Element *doc = s.root.child(0x0690);
        if (set) {
            const QString id = c.args.value(0);
            if (id.startsWith(QLatin1String("BUILT_IN*FUNCTION*")) && addSceneFunction(m_rt, catalog(), doc, id.mid(18))) {
                scenePluginAdded(s, id.mid(18));
                m_rt.structureChanged(s); // the mirror hosts the new instance
            }
            return ok();
        }
        return fail(why::invalidCommand(v));
    }

    // Sub-objects.
    if (head == QLatin1String("TREE"))
        return treeObject(s, c, first + 1);
    if (head == QLatin1String("STAGE"))
        return stageObject(s, c, first + 1);
    if (head == QLatin1String("SCRIPT"))
        return script(nullptr, s, c, first + 1);
    if (head == QLatin1String("MAP") && steps.size() == 1)
        return sharedMap(s.handle, c); // VC§6: Scene.Map
    // The scene's clip channel settings (clip-channels.md CL§2.7).
    if (std::optional<Reply> r = clipSceneSetting(s, c, first))
        return *r;
    // Live video inputs and the scene video globals (LI§2.4, §2.6).
    if (head == QLatin1String("VIDEO"))
        return sceneVideo(s, c, first + 1);
    if (head == QLatin1String("CONTAINERSCRIPTS")) {
        // VS-SC31, SC-32 (VR§3.2).
        ScriptBridge &sb = m_in.scripts();
        for (Container *k : m_rt.preorder(s))
            if (model::hasScript(&const_cast<Element &>(k->get().el)))
                sb.holder(k, s);
        if (v == QLatin1String("COMPILE_ALL")) {
            sb.host().compileAll(s.handle, [&](qint64 owner) {
                Container *k = m_rt.container(owner);
                return k ? sb.source(k, s) : QByteArray();
            });
            m_rt.touch(s);
            return ok();
        }
        if (v == QLatin1String("STOP_ALL")) {
            QList<vs::Holder *> stopped;
            for (Container *k : m_rt.preorder(s))
                if (vs::Holder *h = sb.existing(k->handle); h && h->instance)
                    stopped << h;
            sb.host().stopAll(s.handle);
            for (vs::Holder *h : std::as_const(stopped)) {
                command(QStringLiteral("NO_DELAY SCRIPT REFRESH #%1 CVScript").arg(h->plugin));
                command(QStringLiteral("NO_DELAY TREE_EDITOR CONTAINER #%1").arg(h->owner));
            }
            command(QStringLiteral("NO_DELAY SCRIPT REFRESH #%1 CVScript").arg(s.scriptPlugin));
            return ok();
        }
    }
    if (head.startsWith(QLatin1String("CLIPPER"))) {
        // The scene clipper planes (PB4F§2.2): CLIPPER0 / CLIPPER7 are out of range.
        bool okn = false;
        const int n = head.mid(7).toInt(&okn);
        if (okn) {
            if (n < 1 || n > 6)
                return fail(why::outOfRange());
            return sceneClipper(s, n, c, first + 1);
        }
    }
    if (head.startsWith(QLatin1String("CAMERA"))) {
        bool okn = false;
        const int n = head.mid(6).toInt(&okn);
        if (okn) {
            if (n < 1 || n > 16)
                return fail(why::outOfRange());
            return camera(s, n, c, first + 1);
        }
    }
    if (head == QLatin1String("LIGHT") && steps.value(1) == QLatin1String("DATA") && get) {
        QStringList parts;
        Element *list = kid(s.document(), 0x06A0);
        int i = 0;
        for (Element &l : list->children) {
            if (l.id != 0x05E0)
                continue;
            static const char *types[] = {"", "LOCAL", "SPOT", "INFINITE"};
            const quint32 t = getU32(kid(&l, 0x05E5), 3);
            parts << QStringLiteral("{ %1 %2 %3 }")
                         .arg(QLatin1String(types[t <= 3 ? t : 3]))
                         .arg(getU8(kid(&l, 0x05E1)))
                         .arg(s.side.value(QStringLiteral("LIGHT%1*VISIBLE").arg(i + 1), QStringLiteral("0")));
            ++i;
        }
        return ok(parts.join(u' '));
    }
    if (head.startsWith(QLatin1String("LIGHT"))) {
        bool okn = false;
        const int n = head.mid(5).toInt(&okn);
        if (okn) {
            if (n < 1 || n > 8)
                return fail(why::outOfRange());
            return sceneLight(s, n, c, first + 1);
        }
    }
    if (head == QLatin1String("FUNCTION"))
        return fail(why::notAvailable());
    return fail(why::invalidCommand(v));
}

} // namespace obc::native

namespace obc::native {

bool affectsV4Settings(const QString &prop)
{
    return prop.startsWith(QLatin1String("GLOBALS*")) || prop.startsWith(QLatin1String("AO*"))
        || prop.startsWith(QLatin1String("ENVIRONMENT_MAP*")) || prop == QLatin1String("DEFOCUS_MODE")
        || prop == QLatin1String("ENABLE_SHADOWS") || prop == QLatin1String("SHADOW_TYPE");
}

render::V4Settings v4Settings(const Scene &sc)
{
    Scene &s = const_cast<Scene &>(sc); // read only
    // The side table (values without a file field, or not storable there),
    // then the file (S§13), then the row's default.
    return render::v4SettingsFrom([&](const char *prop) {
        const QString key = QLatin1String(prop);
        if (auto it = s.side.constFind(key); it != s.side.constEnd())
            return *it;
        if (const QString f = fileSettingText(s, key); !f.isNull())
            return f;
        const Prop *p = findProp(kSceneProps, key);
        return p ? QString::fromUtf8(p->def) : QString();
    });
}

} // namespace obc::native
