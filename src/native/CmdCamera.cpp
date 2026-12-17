// NC§13.2–§13.3: scene lights and cameras; the classic material that the
// background, the scene lights and classic containers share (§12.1).
#include "Commands.h"
#include "Stage.h"
#include "Elements.h"
#include "Props.h"
#include "V4Scene.h"

#include "codec/SceneData.h"

#include <QColor>
#include <QRegularExpression>

#include <cmath>

namespace obc::native {

using namespace el;

namespace {

// The camera's file-stored depth-of-field rows (codec::cameraSettingKeys,
// render/v4/r2h.md R4H§6) [V]: wire form, default, clamp.
const Prop kCameraFileProps[] = {
    {"FOCAL_PLANE_INTERNAL", Prop::Float, "500"},
    {"DEFOCUS*BLUR_KERNEL", Prop::Enum, "K6", -1e300, 1e300, "K6 K8 K12 K16 K24 K32"},
    {"DEFOCUS*COC_SCALE_NEAR", Prop::Float, "1", 0},
    {"DEFOCUS*COC_SCALE_FAR", Prop::Float, "1", 0},
    {"DEFOCUS*FOCUS_OFFSET", Prop::Float, "0"},
    {"DEFOCUS*FOCUS_RANGE", Prop::Float, "0", 0},
    {"DEFOCUS*FSTOP_OVERRIDE", Prop::Bool, "0"},
    {"DEFOCUS*FSTOP", Prop::Float, "40", 0, 100},
    {"DEFOCUS*FOCAL_LENGTH_OVERRIDE", Prop::Bool, "0"},
    {"DEFOCUS*FOCAL_LENGTH", Prop::Float, "30", 0, 150},
};

const Prop kCameraProps[] = {
    {"LOCK", Prop::Bool, "0"},
    {"EXTERNAL", Prop::Bool, "0"},
    {"VISIBLE", Prop::Bool, "1"},
    {"LOCAL_CLIPPING", Prop::Bool, "0"},
    {"CLIPPING_NEAR", Prop::Float, "50"},
    {"CLIPPING_FAR", Prop::Float, "20000"},
    {"POSITION*TRACK*ACTIVE", Prop::Bool, "0"},
    {"ROTATION*TRACK*ACTIVE", Prop::Bool, "0"},
    {"ORIENTATION*TRACK*ACTIVE", Prop::Bool, "0"},
    {"EYE_SEPARATION", Prop::Float, "6"},
    {"ZERO_PARALLAX_DIST", Prop::Float, "500"},
    {"STEREO_METHOD", Prop::Enum, "OFF_AXIS", -1e300, 1e300, "OFF_AXIS TOE_IN"},
    {"VERBOSE", Prop::Bool, "0"},
    // Classic focal fields (R4H§6 [V GET]; no file field identified).
    {"FOCAL_F_STOP", Prop::Float, "5.6"},
    {"FOCAL_PLANE_NEAR", Prop::Float, "0"},
    {"FOCAL_PLANE_FAR", Prop::Float, "0"},
};

const Prop kLightProps[] = {
    {"VISIBLE", Prop::Bool, "0"},
    {"ROTATION_MODE", Prop::Enum, "DIRECTION", -1e300, 1e300, "DIRECTION ROTATION"},
    {"INTENSITY", Prop::Float, "1"},
    {"RADIOSITY_SCALE", Prop::Float, "1"},
    {"DECAYRADIUS", Prop::Float, "0"},
    {"SHADOW*ACTIVE", Prop::Bool, "0"},
    {"SHADOW*INTENSITY", Prop::Float, "60.000004"},
    {"SHADOW*SMOOTHNESS", Prop::Int, "4", 1, 10},
    {"SHADOW*SHOWDISTANCES", Prop::Bool, "0"},
    {"SHADOW*DISTANCES", Prop::Vec3Short, "700 1200 20000"},
    {"POSITION*TRACK*ACTIVE", Prop::Bool, "0"},
    {"ROTATION*TRACK*ACTIVE", Prop::Bool, "0"},
    {"ORIENTATION*TRACK*ACTIVE", Prop::Bool, "0"},
};

Element *cameraEl(Scene &s, int n)
{
    Element *list = kid(s.document(), 0x06A9);
    int i = 0;
    if (list)
        for (Element &c : list->children)
            if (c.id == 0x0270 && ++i == n)
                return &c;
    return nullptr;
}

Element *lightEl(Scene &s, int n)
{
    Element *list = kid(s.document(), 0x06A0);
    int i = 0;
    if (list)
        for (Element &c : list->children)
            if (c.id == 0x05E0 && ++i == n)
                return &c;
    return nullptr;
}

std::array<float, 3> vec3(Element *e)
{
    const auto v = getVec(e, 3);
    return {v[0], v[1], v[2]};
}

void putVec3(Element *e, const std::array<float, 3> &v)
{
    setVec(e, v.data(), 3);
}

// A vector field with *X/*Y/*Z components (camera / light POSITION, ROTATION).
Reply vectorField(Element *e, const QString &sub, ParsedCommand &c, bool *changed)
{
    *changed = false;
    std::array<float, 3> v = vec3(e);
    if (sub.isEmpty()) {
        if (c.verb == QLatin1String("GET"))
            return ok(fmt::fixedList({v[0], v[1], v[2]}));
        if (c.verb == QLatin1String("SET")) {
            QString r;
            const auto f = parseFloats(c.args, 3, &r);
            if (!f)
                return fail(r);
            putVec3(e, {(*f)[0], (*f)[1], (*f)[2]});
            *changed = true;
            return ok();
        }
        return fail(why::invalidCommand(c.verb));
    }
    const int i = sub == QLatin1String("X") ? 0 : sub == QLatin1String("Y") ? 1 : sub == QLatin1String("Z") ? 2 : -1;
    if (i < 0)
        return fail(why::invalidCommand(c.verb));
    if (c.verb == QLatin1String("GET"))
        return ok(fmt::shortFloat(v[size_t(i)]));
    if (c.verb == QLatin1String("SET") || c.verb == QLatin1String("SET_RELATIVE")) {
        QString r;
        const auto f = parseFloat(c.args, &r);
        if (!f)
            return fail(r);
        v[size_t(i)] = c.verb == QLatin1String("SET") ? *f : v[size_t(i)] + *f;
        putVec3(e, v);
        *changed = true;
        return ok();
    }
    return fail(why::invalidCommand(c.verb));
}

// Tracking object (L-27): `SET #c` → GET `#c <name>`; a bare SET clears.
Reply trackObject(Commands &cmd, QHash<QString, QString> &side, const QString &key, ParsedCommand &c, bool *changed)
{
    *changed = false;
    if (c.verb == QLatin1String("GET")) {
        const QString h = side.value(key);
        if (h.isEmpty())
            return ok();
        Container *k = cmd.containerOf(h);
        if (!k)
            return ok();
        return ok(QStringLiteral("%1 %2").arg(h, getString(kid(&k->mut().el, 0x0317))));
    }
    if (c.verb == QLatin1String("SET")) {
        const QString t = c.args.value(0);
        if (t.isEmpty()) {
            side.remove(key);
        } else {
            Container *k = cmd.containerOf(t);
            if (!k)
                return fail(why::invalidLocation());
            side.insert(key, Commands::loc(k->handle));
        }
        *changed = true;
        return ok();
    }
    return fail(why::invalidCommand(c.verb));
}

} // namespace

Reply Commands::sceneMaterial(Scene &s, Element *m, Handle iconHandle, const QString &prop, ParsedCommand &c)
{
    Q_UNUSED(s);
    if (!m)
        return fail(why::invalidCommand(c.verb));
    const QString S = loc(iconHandle);
    bool changed = false;
    Reply r = classicMaterialProps(m, prop, c, &changed);
    if (changed && !r.error)
        command(QStringLiteral("ICON_CHANGED %1 MATERIAL*%1 ").arg(S));
    return r;
}

Reply Commands::classicMaterialProps(Element *m, const QString &prop, ParsedCommand &c, bool *changed)
{
    *changed = false;
    const bool get = c.verb == QLatin1String("GET");
    const bool set = c.verb == QLatin1String("SET");
    auto colorEl = [&](quint16 id) { return boxedColor(m, id); };
    auto readColor = [&](quint16 id, std::array<float, 4> fb) { return getVec(colorEl(id), 4, fb); };
    auto writeColor = [&](quint16 id, const std::array<float, 4> &v) { setVec(colorEl(id), v.data(), 4); };
    struct Field {
        const char *name;
        quint16 id;
        std::array<float, 4> def;
    };
    static const Field fields[] = {{"AMBIENT", 0x0602, {0.2f, 0.2f, 0.2f, 1}},
                                   {"DIFFUSE", 0x0604, {0.8f, 0.8f, 0.8f, 1}},
                                   {"SPECULAR", 0x0608, {0.2f, 0.2f, 0.2f, 1}},
                                   {"EMISSION", 0x0605, {0, 0, 0, 1}}};
    for (const Field &f : fields) {
        if (prop != QLatin1String(f.name))
            continue;
        if (get)
            return ok(formatColor(readColor(f.id, f.def)));
        if (set) {
            QString r;
            const auto col = parseColor(c.args, &r);
            if (!col)
                return fail(r);
            writeColor(f.id, *col);
            if (f.id == 0x0604) {
                // S§9.1: DIFFUSE derives COLOR = max(D, 0.2·A) per channel, the colour an unlit
                // material shows (RM§3): 1 0 0 → 1 0.04 0.04, 0 0 0 → 0.04, 0.25 → 0.25 with the
                // default ambient [V obc_r1_m3_calib, cv_rc_j1; I for another ambient].
                const auto a = readColor(0x0602, {0.2f, 0.2f, 0.2f, 1});
                writeColor(0x0603, {std::max((*col)[0], 0.2f * a[0]), std::max((*col)[1], 0.2f * a[1]),
                                    std::max((*col)[2], 0.2f * a[2]), (*col)[3]});
            }
            *changed = true;
            return ok();
        }
        return fail(why::invalidCommand(c.verb));
    }
    if (prop == QLatin1String("COLOR")) {
        if (get)
            return ok(formatColor(readColor(0x0603, {0.8f, 0.8f, 0.8f, 1})));
        if (set) {
            // M-02: ambient 0.2·c, diffuse 0.8·c, specular 0 (V:05).
            QString r;
            const auto col = parseColor(c.args, &r);
            if (!col)
                return fail(r);
            const auto &v = *col;
            writeColor(0x0603, v);
            writeColor(0x0602, {0.2f * v[0], 0.2f * v[1], 0.2f * v[2], v[3]});
            writeColor(0x0604, {0.8f * v[0], 0.8f * v[1], 0.8f * v[2], v[3]});
            writeColor(0x0608, {0, 0, 0, v[3]});
            *changed = true;
            return ok();
        }
        if (c.verb == QLatin1String("GET_RGB"))
            return ok(fmt::shortList({readColor(0x0603, {0.8f, 0.8f, 0.8f, 1})[0], readColor(0x0603, {0.8f, 0.8f, 0.8f, 1})[1],
                                      readColor(0x0603, {0.8f, 0.8f, 0.8f, 1})[2], readColor(0x0603, {0.8f, 0.8f, 0.8f, 1})[3]}));
        if (c.verb == QLatin1String("GET_HSV")) {
            const auto v = readColor(0x0604, {0.8f, 0.8f, 0.8f, 1}); // of the diffuse colour (V:05)
            const QColor q = QColor::fromRgbF(v[0], v[1], v[2]);
            float h = 0, sat = 0, val = 0;
            q.getHsvF(&h, &sat, &val);
            return ok(fmt::shortList({h < 0 ? 0.0f : h * 360.0f, sat, val, v[3]}));
        }
        return fail(why::invalidCommand(c.verb));
    }
    if (prop == QLatin1String("SHININESS")) {
        Element *e = kid(m, 0x0607);
        if (get)
            return ok(fmt::shortFloat(float(double(getF32(e, 25.6f)) / 1.28)));
        if (set) {
            QString r;
            const auto f = parseFloat(c.args, &r);
            if (!f)
                return fail(r);
            setF32(e, float(std::clamp(double(*f), 0.0, 100.0) * 1.28));
            *changed = true;
            return ok();
        }
    }
    if (prop == QLatin1String("ALPHA")) {
        Element *e = kid(m, 0x0601);
        if (get)
            return ok(fmt::shortFloat(getF32(e, 1) * 100.0f));
        if (set) {
            QString r;
            const auto f = parseFloat(c.args, &r);
            if (!f)
                return fail(r);
            setF32(e, float(std::clamp(double(*f), 0.0, 100.0) / 100.0));
            return ok(); // no ICON_CHANGED for ALPHA (V:05)
        }
    }
    if (prop == QLatin1String("ENLIGHTED")) {
        Element *e = kid(m, 0x0606);
        if (get)
            return ok(QString::number(getU8(e, 1)));
        if (set) {
            QString r;
            const auto f = parseFloat(c.args, &r);
            if (!f)
                return fail(r);
            setU8(e, *f != 0);
            *changed = true;
            return ok();
        }
    }
    if (prop == QLatin1String("DATA") && get) {
        QList<double> v;
        for (quint16 id : {0x0602, 0x0604, 0x0608, 0x0605}) {
            const auto col = readColor(id, {0, 0, 0, 1});
            v << col[0] << col[1] << col[2];
        }
        v << double(getF32(kid(m, 0x0607), 25.6f)) / 1.28 << double(getF32(kid(m, 0x0601), 1)) * 100.0;
        return ok(fmt::fixedList(v) + u' ' + QString::number(getU8(kid(m, 0x0606), 1)));
    }
    return fail(why::invalidCommand(c.verb));
}

Reply Commands::camera(Scene &s, int n, ParsedCommand &c, int first)
{
    Element *e = cameraEl(s, n);
    if (!e)
        return fail(why::outOfRange());
    const QStringList steps = c.steps.mid(first);
    const QString prop = steps.join(u'*');
    const bool get = c.verb == QLatin1String("GET");
    const bool set = c.verb == QLatin1String("SET");
    const QString key = QStringLiteral("CAMERA%1*").arg(n);
    bool changed = false;
    auto done = [&](Reply r) {
        if (changed && !r.error)
            m_rt.cameraChanged(s, n - 1);
        return r;
    };
    if (c.verb.startsWith(QLatin1String("GET")))
        if (Container *a = m_rt.actor(s, QStringLiteral("CAMERA%1").arg(n), false))
            stage::evaluateObject(m_rt, s, *a);
    // Camera animation (A§4.2, §4.3): the camera is a scene-level actor.
    if ((steps.isEmpty() && c.verb == QLatin1String("CREATE_ANIMATION_CHANNEL")) || steps.value(0) == QLatin1String("ANIMATION")) {
        Container *a = m_rt.actor(s, QStringLiteral("CAMERA%1").arg(n), true);
        return a ? animationOf(*a, QString(), c, first) : fail(why::internal());
    }

    if (steps.isEmpty()) {
        // L-28: `#S*CAMERA<dst> SET #S*CAMERA<src>` copies the camera.
        static const QRegularExpression src(QStringLiteral("^(?:SCENE\\*)?#(\\d+)\\*CAMERA(\\d+)$"));
        if (set) {
            const auto m = src.match(c.args.value(0));
            if (!m.hasMatch())
                return fail(why::invalidParameter());
            Scene *from = m_rt.scene(m.captured(1).toLongLong());
            Element *se = from ? cameraEl(*from, m.captured(2).toInt()) : nullptr;
            if (!se)
                return fail(why::outOfRange());
            *e = *se;
            for (auto it = from->side.cbegin(); it != from->side.cend(); ++it)
                if (it.key().startsWith(QStringLiteral("CAMERA%1*").arg(m.captured(2))))
                    s.side.insert(key + it.key().section(u'*', 1), it.value());
            changed = true;
            return done(ok());
        }
        return fail(why::invalidCommand(c.verb));
    }
    if (prop == QLatin1String("OBJECT_TYPE") && get)
        return ok(QStringLiteral("Rendercamera"));
    if (prop == QLatin1String("CAMERA_NAME")) {
        if (get)
            return ok(getString(kid(e, 0x0291)));
        if (set) {
            setString(kid(e, 0x0291), fmt::engineString(c.raw));
            changed = true;
            return done(ok());
        }
    }
    if (steps.first() == QLatin1String("POSITION") && (steps.size() == 1 || (steps.size() == 2 && steps[1].size() == 1)))
        return done(vectorField(boxed(e, 0x0650, 0x0650), steps.value(1), c, &changed));
    if (prop == QLatin1String("ROTATION"))
        return done(vectorField(boxed(e, 0x0275, 0x0670), {}, c, &changed));
    if (prop == QLatin1String("PAN") || prop == QLatin1String("TILT") || prop == QLatin1String("TWIST")) {
        // 0275 = (tilt, pan, twist) (S§10).
        const int i = prop == QLatin1String("TILT") ? 0 : prop == QLatin1String("PAN") ? 1 : 2;
        Element *r = boxed(e, 0x0275, 0x0670);
        auto v = vec3(r);
        if (get)
            return ok(fmt::shortFloat(v[size_t(i)]));
        if (set || c.verb == QLatin1String("SET_RELATIVE")) {
            QString why;
            const auto f = parseFloat(c.args, &why);
            if (!f)
                return fail(why);
            v[size_t(i)] = set ? *f : v[size_t(i)] + *f;
            putVec3(r, v);
            changed = true;
            return done(ok());
        }
    }
    if (prop == QLatin1String("ZOOM")) {
        Element *fov = kid(e, 0x0278);
        auto v = getVec(fov, 2, {72.734f, 45, 0, 0});
        if (get)
            return ok(fmt::shortFloat(v[1]));
        if (set || c.verb == QLatin1String("SET_RELATIVE")) {
            QString why;
            const auto f = parseFloat(c.args, &why);
            if (!f)
                return fail(why);
            const float z = float(std::clamp(double(set ? *f : v[1] + *f), 0.0001, 179.999));
            v[1] = z;
            // 0278[0]: the horizontal value, kept for the default camera only (S§10)
            // and 0 in orthogonal view (RC§3).
            const int def = int(getU32(path(s.document(), {0x06B0, 0x06B0, 0x0692}), 0)) + 1;
            const bool ortho = getU32(kid(e, 0x0274), 0) == 2;
            v[0] = n == def && !ortho ? float(2.0 * std::atan(std::tan(z * M_PI / 360.0) * 16.0 / 9.0) * 180.0 / M_PI) : 0.0f;
            setVec(fov, v.data(), 2);
            changed = true;
            return done(ok());
        }
    }
    if (prop == QLatin1String("VIEW")) {
        Element *ve = kid(e, 0x0274);
        static const QStringList names{QStringLiteral("PERSPECTIVE"), QStringLiteral("WINDOW"), QStringLiteral("ORTHOGONAL")};
        if (get) {
            const quint32 i = getU32(ve, 0);
            return ok(i < 3 ? names[int(i)] : QStringLiteral("-1"));
        }
        if (set) {
            const int i = names.indexOf(c.args.value(0));
            const bool wasOrtho = getU32(ve, 0) == 2;
            setU32(ve, i < 0 ? 0xFFFFFFFF : quint32(i));
            {
                // 0278[0] follows the view: 0 in orthogonal view, the derived
                // horizontal value of the default camera otherwise (RC§3).
                Element *fov = kid(e, 0x0278);
                auto v = getVec(fov, 2, {72.734f, 45, 0, 0});
                const int def = int(getU32(path(s.document(), {0x06B0, 0x06B0, 0x0692}), 0)) + 1;
                v[0] = n == def && i != 2 ? float(2.0 * std::atan(std::tan(v[1] * M_PI / 360.0) * 16.0 / 9.0) * 180.0 / M_PI) : 0.0f;
                setVec(fov, v.data(), 2);
            }
            if (i == 2 && !wasOrtho) {
                // RC§5: switching to ORTHOGONAL recomputes the frustum so that the
                // image at the camera's distance from the origin is unchanged:
                // t = d·tan(fovy/2), r = t·A (A = 16/9, RC§2); stored in 0285.
                const auto p = vec3(boxed(e, 0x0650, 0x0650));
                const auto f = getVec(kid(e, 0x0278), 2, {72.734f, 45, 0, 0});
                const double d = std::sqrt(double(p[0]) * p[0] + double(p[1]) * p[1] + double(p[2]) * p[2]);
                const float t = float(d * std::tan(double(f[1]) * M_PI / 360.0)), r = t * (16.0f / 9.0f);
                const float fr[4] = {-r, r, -t, t};
                setVec(kid(e, 0x0285), fr, 4);
            }
            changed = true;
            return done(ok());
        }
    }
    if (prop == QLatin1String("FRUSTUM")) {
        Element *fe = kid(e, 0x0285);
        if (get) {
            const auto v = getVec(fe, 4, {-500, 500, -500, 500});
            return ok(QStringLiteral("%1 %2 %3 %4").arg(fmt::fixedN(v[0], 4), fmt::fixedN(v[1], 4), fmt::fixedN(v[2], 4), fmt::fixedN(v[3], 4)));
        }
        if (set) {
            QString why;
            const auto f = parseFloats(c.args, 4, &why);
            if (!f)
                return fail(why);
            setVec(fe, f->constData(), 4);
            changed = true;
            return done(ok());
        }
    }
    if (prop == QLatin1String("CENTER_SHIFT_X") || prop == QLatin1String("CENTER_SHIFT_Y")) {
        Element *se = kid(e, 0x0286);
        auto v = getVec(se, 2);
        const int i = prop.endsWith(u'X') ? 0 : 1;
        if (get)
            return ok(fmt::shortFloat(v[size_t(i)]));
        if (set) {
            QString why;
            const auto f = parseFloat(c.args, &why);
            if (!f)
                return fail(why);
            v[size_t(i)] = *f;
            setVec(se, v.data(), 2);
            changed = true;
            return done(ok());
        }
    }
    if (prop.endsWith(QLatin1String("*TRACK*OBJECT")))
        return done(trackObject(*this, s.side, key + prop, c, &changed));
    if (prop == QLatin1String("DATA") && get) {
        const auto p = vec3(boxed(e, 0x0650, 0x0650));
        const auto r = vec3(boxed(e, 0x0275, 0x0670));
        const auto f = getVec(kid(e, 0x0278), 2, {72.734f, 45, 0, 0});
        return ok(fmt::fixedList({p[0], p[1], p[2], r[1], r[0], f[1]}));
    }
    if (const Prop *pr = findProp(kCameraFileProps, prop)) {
        // In the camera element (S§13.6); a value without a file form (an
        // unknown kernel name) or a camera without the table: the side table.
        const codec::SceneSettingKey *fk = codec::findCameraSetting(prop);
        Element *fe = fk ? codec::cameraSettingElement(e, *fk) : nullptr;
        const QString f = fe ? settingText(fe, *fk) : QString();
        if (f.isNull() || (get && s.side.contains(key + prop)))
            return done(sideProperty(*pr, s.side, key + prop, c, &changed));
        if (get)
            return ok(f);
        if (set) {
            QString r;
            const auto val = parseValue(*pr, c, &r);
            if (!val)
                return fail(r);
            if (writeSetting(fe, *fk, *val))
                s.side.remove(key + prop);
            else
                s.side.insert(key + prop, *val);
            changed = true;
            return done(ok());
        }
    }
    if (const Prop *pr = findProp(kCameraProps, prop))
        return done(sideProperty(*pr, s.side, key + prop, c, &changed));
    if (steps.first() == QLatin1String("POSITION_RELATIVE"))
        return fail(why::notAvailable());
    return fail(why::invalidCommand(c.verb));
}

Reply Commands::sceneLight(Scene &s, int n, ParsedCommand &c, int first)
{
    Element *e = lightEl(s, n);
    if (!e)
        return fail(why::outOfRange());
    const QStringList steps = c.steps.mid(first);
    const QString prop = steps.join(u'*');
    const bool get = c.verb == QLatin1String("GET");
    const bool set = c.verb == QLatin1String("SET");
    const QString key = QStringLiteral("LIGHT%1*").arg(n);
    if ((steps.isEmpty() && c.verb == QLatin1String("CREATE_ANIMATION_CHANNEL")) || steps.value(0) == QLatin1String("ANIMATION")) {
        Container *a = m_rt.actor(s, QStringLiteral("LIGHT%1").arg(n), true);
        return a ? animationOf(*a, QString(), c, first) : fail(why::internal());
    }
    bool changed = false;
    auto done = [&](Reply r) {
        if (changed && !r.error)
            m_rt.lightChanged(s, n - 1);
        return r;
    };
    if (steps.isEmpty()) {
        static const QRegularExpression src(QStringLiteral("^(?:SCENE\\*)?#(\\d+)\\*LIGHT(\\d+)$"));
        if (set) {
            const auto m = src.match(c.args.value(0));
            Scene *from = m.hasMatch() ? m_rt.scene(m.captured(1).toLongLong()) : nullptr;
            Element *se = from ? lightEl(*from, m.captured(2).toInt()) : nullptr;
            if (!se)
                return fail(why::invalidParameter());
            const QString name = getString(kid(e, 0x05E4));
            *e = *se;
            setString(kid(e, 0x05E4), name);
            changed = true;
            return done(ok());
        }
        return fail(why::invalidCommand(c.verb));
    }
    if (steps.first() == QLatin1String("COLOR")) {
        Reply r = sceneMaterial(s, path(e, {0x0600, 0x0600}), s.lightMaterials.value(n - 1), steps.mid(1).join(u'*'), c);
        changed = set && !r.error;
        return done(r);
    }
    if (prop == QLatin1String("ACTIVE")) {
        if (get)
            return ok(QString::number(getU8(kid(e, 0x05E1))));
        if (set) {
            QString why;
            const auto f = parseFloat(c.args, &why);
            if (!f)
                return fail(why);
            setU8(kid(e, 0x05E1), *f != 0);
            changed = true;
            return done(ok());
        }
    }
    if (prop == QLatin1String("TYPE")) {
        static const QStringList names{QString(), QStringLiteral("LOCAL"), QStringLiteral("SPOT"), QStringLiteral("INFINITE")};
        if (get) {
            const quint32 t = getU32(kid(e, 0x05E5), 3);
            return ok(t >= 1 && t <= 3 ? names[int(t)] : QStringLiteral("-1"));
        }
        if (set) {
            const int i = names.indexOf(c.args.value(0));
            setU32(kid(e, 0x05E5), i <= 0 ? 0xFFFFFFFF : quint32(i));
            changed = true;
            return done(ok());
        }
    }
    if (prop == QLatin1String("NAME")) {
        if (get)
            return ok(getString(kid(e, 0x05E4)));
        if (set) {
            setString(kid(e, 0x05E4), fmt::engineString(c.raw));
            changed = true;
            return done(ok());
        }
    }
    if (steps.first() == QLatin1String("POSITION") && (steps.size() == 1 || (steps.size() == 2 && steps[1].size() == 1)))
        return done(vectorField(boxed(e, 0x0650, 0x0650), steps.value(1), c, &changed));
    if (steps.first() == QLatin1String("ROTATION") && (steps.size() == 1 || (steps.size() == 2 && steps[1].size() == 1)))
        return done(vectorField(boxed(e, 0x0670, 0x0670), steps.value(1), c, &changed));
    if (prop == QLatin1String("CUTOFF") || prop == QLatin1String("EXPONENT")) {
        Element *fe = kid(e, prop == QLatin1String("CUTOFF") ? 0x05E2 : 0x05E3);
        if (get)
            return ok(fmt::shortFloat(getF32(fe, prop == QLatin1String("CUTOFF") ? 90 : 70)));
        if (set) {
            QString why;
            const auto f = parseFloat(c.args, &why);
            if (!f)
                return fail(why);
            setF32(fe, prop == QLatin1String("CUTOFF") ? std::clamp(*f, 0.0f, 90.0f) : *f);
            changed = true;
            return done(ok());
        }
    }
    if (prop.endsWith(QLatin1String("*TRACK*OBJECT")))
        return done(trackObject(*this, s.side, key + prop, c, &changed));
    if (const Prop *pr = findProp(kLightProps, prop))
        return done(sideProperty(*pr, s.side, key + prop, c, &changed));
    return fail(why::invalidCommand(c.verb));
}

} // namespace obc::native
