#include "PluginPageLayout.h"

#include <QRegularExpression>

#include <algorithm>
#include <cmath>

namespace obc::props {

namespace {

// The numbers of a curve string; `ok` false when a token is not a number.
QList<double> numbers(const QString &text, bool *ok)
{
    QString t = text;
    t.remove(u'"');
    static const QRegularExpression sep(QStringLiteral("[\\s,;]+"));
    QList<double> out;
    bool good = true;
    for (const QString &w : t.split(sep, Qt::SkipEmptyParts)) {
        bool n = false;
        const double v = w.toDouble(&n);
        if (!n || !std::isfinite(v)) {
            good = false;
            continue;
        }
        out << v;
    }
    if (ok)
        *ok = good;
    return out;
}

QString num(double v)
{
    if (std::abs(v) < 1e-12)
        v = 0;
    return QString::asprintf("%g", v);
}

} // namespace

QList<CurveKey> parseCurve(const QString &text, bool *ok)
{
    const QList<double> n = numbers(text, ok);
    QList<CurveKey> out;
    for (qsizetype i = 0; i + 1 < n.size(); i += 2)
        out.append({n[i], n[i + 1]});
    std::stable_sort(out.begin(), out.end(), [](const CurveKey &a, const CurveKey &b) { return a.t < b.t; });
    return out;
}

QString formatCurve(const QList<CurveKey> &keys)
{
    QList<CurveKey> k = keys;
    std::stable_sort(k.begin(), k.end(), [](const CurveKey &a, const CurveKey &b) { return a.t < b.t; });
    QStringList parts;
    for (const CurveKey &c : std::as_const(k))
        parts << num(c.t) << num(c.v);
    return parts.join(u' ');
}

double evalCurve(const QList<CurveKey> &keys, double t)
{
    if (keys.isEmpty())
        return 0;
    if (t <= keys.first().t)
        return keys.first().v;
    for (qsizetype i = 1; i < keys.size(); ++i) {
        const CurveKey &a = keys[i - 1], &b = keys[i];
        if (t <= b.t)
            return b.t > a.t ? a.v + (b.v - a.v) * (t - a.t) / (b.t - a.t) : b.v;
    }
    return keys.last().v;
}

QList<ColorKey> parseGradient(const QString &text, bool *ok)
{
    const QList<double> n = numbers(text, ok);
    QList<ColorKey> out;
    for (qsizetype i = 0; i + 3 < n.size(); i += 4)
        out.append({n[i], n[i + 1], n[i + 2], n[i + 3]});
    std::stable_sort(out.begin(), out.end(), [](const ColorKey &a, const ColorKey &b) { return a.t < b.t; });
    return out;
}

QString formatGradient(const QList<ColorKey> &keys)
{
    QList<ColorKey> k = keys;
    std::stable_sort(k.begin(), k.end(), [](const ColorKey &a, const ColorKey &b) { return a.t < b.t; });
    QStringList parts;
    for (const ColorKey &c : std::as_const(k))
        parts << num(c.t) << num(c.r) << num(c.g) << num(c.b);
    return parts.join(u' ');
}

ColorKey evalGradient(const QList<ColorKey> &keys, double t)
{
    if (keys.isEmpty())
        return {t, 1, 1, 1};
    auto at = [t](const ColorKey &k) { return ColorKey{t, k.r, k.g, k.b}; };
    if (t <= keys.first().t)
        return at(keys.first());
    for (qsizetype i = 1; i < keys.size(); ++i) {
        const ColorKey &a = keys[i - 1], &b = keys[i];
        if (t <= b.t) {
            const double f = b.t > a.t ? (t - a.t) / (b.t - a.t) : 1.0;
            return {t, a.r + (b.r - a.r) * f, a.g + (b.g - a.g) * f, a.b + (b.b - a.b) * f};
        }
    }
    return at(keys.last());
}

// ---------------------------------------------------------------------------

const Item *PageLayout::item(const QString &param) const
{
    for (const Item &i : top)
        if (i.param == param)
            return &i;
    for (const Tab &t : tabs)
        for (const Item &i : t.items)
            if (i.param == param)
                return &i;
    return nullptr;
}

QStringList PageLayout::placed() const
{
    QStringList out;
    for (const Item &i : top)
        out << i.param;
    for (const Tab &t : tabs)
        for (const Item &i : t.items)
            out << i.param;
    return out;
}

bool PageLayout::enabled(const QString &param, const std::function<QVariant(const QString &)> &value) const
{
    for (const EnableRule &r : rules) {
        if (r.param != param)
            continue;
        const QVariant v = value(r.control);
        if (!v.isValid())
            continue;
        const int n = v.typeId() == QMetaType::Bool ? int(v.toBool()) : int(std::lround(v.toDouble()));
        if (!r.values.contains(n))
            return false;
    }
    return true;
}

namespace {

Item row(const QString &p, const QString &label = {})
{
    Item i;
    i.param = p;
    i.label = label;
    return i;
}

Item hidden(const QString &p)
{
    Item i;
    i.param = p;
    i.widget = Widget::Hidden;
    return i;
}

// A curve over the particle's life: x 0 … Life Time seconds, y 0 … 100 %.
Item lifeCurve(const QString &p, const QString &title, const QString &lifeParam = QStringLiteral("life_time"))
{
    Item i;
    i.param = p;
    i.widget = Widget::Curve;
    i.title = title;
    i.axes.xSpanParam = lifeParam;
    return i;
}

// A curve over the effect (Container / Text FX ++): x 0 … 100 %, y 0 … 100 %.
Item fxCurve(const QString &p, const QString &title)
{
    Item i;
    i.param = p;
    i.widget = Widget::Curve;
    i.title = title;
    i.axes.xPercent = true;
    return i;
}

Item gradient(const QString &p, const QString &title)
{
    Item i;
    i.param = p;
    i.widget = Widget::Gradient;
    i.title = title;
    return i;
}

QList<Item> rows(std::initializer_list<const char *> names)
{
    QList<Item> out;
    for (const char *n : names)
        out << row(QString::fromLatin1(n));
    return out;
}

void rule(PageLayout &l, std::initializer_list<const char *> params, const char *control, QList<int> values)
{
    for (const char *p : params)
        l.rules.append({QString::fromLatin1(p), QString::fromLatin1(control), values});
}

// Particle System (Modern; §6.2, the guide's panels).
PageLayout particleSystem()
{
    PageLayout l;
    l.pluginId = QStringLiteral("BUILT_IN*RENDERER_SHADER*ParticleSystem");
    l.top = rows({"sort_particles", "pause_simulation", "reference", "billboard", "reset_simulation"});
    Tab emission{QStringLiteral("Emission"), {}};
    emission.items << row(QStringLiteral("burst")) << row(QStringLiteral("number_of_particles"), QStringLiteral("Particle Limit"))
                   << rows({"emission_rate", "life_time", "life_time_spread", "random_seed", "emitter_space", "emitter_type",
                            "sphere_radius", "opening_angle_x", "opening_angle_z", "cube_x", "cube_y", "cube_z"});
    Tab force{QStringLiteral("Force"),
              rows({"initial_speed", "initial_speed_spread", "initial_rot_x", "initial_rot_z", "gravity", "air_resistance", "wind_force",
                    "wind_rot_x", "wind_rot_z", "turbulence_x", "turbulence_y", "turbulence_z", "particle_rotation_speed_z",
                    "particle_rotation_speed_spread_z"})};
    Tab texture{QStringLiteral("Texture"),
                rows({"texture", "srgb", "premultiply_alpha", "texture_horizontal_tiles", "texture_vertical_tiles", "tile_linear"})};
    texture.items << lifeCurve(QStringLiteral("tile_curve"), QStringLiteral("Tile Number")) << row(QStringLiteral("build_tile"))
                  << hidden(QStringLiteral("tile_return_value")) << rows({"alphamask", "alphamask_threshold"});
    Tab size{QStringLiteral("Size"), rows({"size_scale_x", "size_spread_x"})};
    size.items << lifeCurve(QStringLiteral("size_curve_x"), QStringLiteral("Size X")) << row(QStringLiteral("build_size_x"))
               << hidden(QStringLiteral("size_return_value_x")) << rows({"size_scale_y", "size_spread_y"})
               << lifeCurve(QStringLiteral("size_curve_y"), QStringLiteral("Size Y")) << row(QStringLiteral("build_size_y"))
               << hidden(QStringLiteral("size_return_value_y"));
    Tab color{QStringLiteral("Color"), {gradient(QStringLiteral("color"), QStringLiteral("Color"))}};
    Tab alpha{QStringLiteral("Alpha"),
              {lifeCurve(QStringLiteral("alpha_curve"), QStringLiteral("Alpha")), row(QStringLiteral("build_alpha")),
               hidden(QStringLiteral("alpha_return_value"))}};
    l.tabs = {emission, force, texture, size, color, alpha};
    // The emitter's own dimensions (guide: Sphere radius / azimuth / polar, Cube X Y Z, Face X Z).
    rule(l, {"sphere_radius", "opening_angle_x", "opening_angle_z"}, "emitter_type", {1});
    rule(l, {"cube_x", "cube_z"}, "emitter_type", {0, 2});
    rule(l, {"cube_y"}, "emitter_type", {0});
    // "Uncheck to control the tile selection using an animation curve."
    rule(l, {"tile_curve", "build_tile"}, "tile_linear", {0});
    rule(l, {"alphamask_threshold"}, "alphamask", {1});
    return l;
}

// RFxSmoke (Legacy; §6.2).
PageLayout rfxSmoke()
{
    PageLayout l;
    l.pluginId = QStringLiteral("BUILT_IN*GEOM*RFxSmoke");
    l.top = rows({"number_of_particles", "birth_rate", "life_time", "life_time_spread", "preroll_fields", "reference", "billboard", "sort",
                  "disable_depth", "use_array", "freeze_motion", "show_forces", "reset"});
    l.top << hidden(QStringLiteral("return_value"));
    Tab spawn{QStringLiteral("Spawn"),
              rows({"spawn_type", "spawn_range_x", "spawn_range_y", "spawn_range_z", "spawn_offset", "spawn_cont_name", "spawn_cont_ref_plane",
                    "spawn_cont_coord", "spawn_image", "spawn_image_bool", "ParticlePlane"})};
    Tab impulse{QStringLiteral("Impulse"),
                rows({"initial_speed", "initial_speed_spread", "initial_rot_x", "initial_rot_z", "opening_angle_x", "opening_angle_z",
                      "opening_angle_lock", "opening_angle_twist", "initial_align_to_spawn_center", "NormSpeed"})};
    Tab forces{QStringLiteral("Forces"),
               rows({"gravity", "air_resistance", "turbulence_x", "turbulence_y", "turbulence_z", "wind_force", "wind_rot_x", "wind_rot_z",
                     "use_wind_image", "wind_image", "wind_image_range_x", "wind_image_range_y", "life_time_scale"})};
    Tab size{QStringLiteral("Size"),
             rows({"size_birth_x", "size_birth_spread_x", "size_death_x", "size_death_spread_x", "size_birth_y", "size_birth_spread_y",
                   "size_death_y", "size_death_spread_y", "size_lock", "NormSize"})};
    Tab rotation{QStringLiteral("Rotation"), rows({"rot_start", "rot_start_spread", "rot_change", "rot_change_spread", "rot_follow_path"})};
    Tab color{QStringLiteral("Color"), {gradient(QStringLiteral("color"), QStringLiteral("Color"))}};
    Tab alpha{QStringLiteral("Alpha"), {lifeCurve(QStringLiteral("alpha_curve"), QStringLiteral("Alpha")), row(QStringLiteral("build_alpha"))}};
    l.tabs = {spawn, impulse, forces, size, rotation, color, alpha};
    // The guide's Spawn types: Cube / Sphere use the size and range, Container its container, Image its image.
    rule(l, {"spawn_range_x", "spawn_range_y", "spawn_range_z", "spawn_offset"}, "spawn_type", {0, 1});
    rule(l, {"spawn_cont_name", "spawn_cont_ref_plane", "spawn_cont_coord"}, "spawn_type", {2});
    rule(l, {"spawn_image", "spawn_image_bool"}, "spawn_type", {3});
    rule(l, {"wind_image", "wind_image_range_x", "wind_image_range_y"}, "use_wind_image", {1});
    // The locks: Y follows X (§1.3), Z follows X.
    rule(l, {"size_birth_y", "size_death_y", "size_birth_spread_y", "size_death_spread_y"}, "size_lock", {0});
    rule(l, {"opening_angle_z"}, "opening_angle_lock", {0});
    return l;
}

// Container FX ++ / Text FX ++: descriptor order, the seven curves and the colour ramp.
PageLayout plusPlus(const QString &id)
{
    PageLayout l;
    l.pluginId = id;
    l.descriptorOrder = true;
    l.top << fxCurve(QStringLiteral("scale_x_curve"), QStringLiteral("Scale X")) << fxCurve(QStringLiteral("scale_y_curve"), QStringLiteral("Scale Y"))
          << fxCurve(QStringLiteral("scale_z_curve"), QStringLiteral("Scale Z"))
          << fxCurve(QStringLiteral("rotation_x_curve"), QStringLiteral("Rotation X"))
          << fxCurve(QStringLiteral("rotation_y_curve"), QStringLiteral("Rotation Y"))
          << fxCurve(QStringLiteral("rotation_z_curve"), QStringLiteral("Rotation Z"))
          << fxCurve(QStringLiteral("alpha_curve"), QStringLiteral("Alpha")) << gradient(QStringLiteral("color"), QStringLiteral("Color"))
          << hidden(QStringLiteral("return_value"));
    return l;
}

// Wave: the envelope generator's upper / lower break points ("x y …", x in units of the wave's travel,
// y in % of the amplitude; PB4B§8) on one graph with the time line; `res` is derived (hidden).
PageLayout wave()
{
    PageLayout l;
    l.pluginId = QStringLiteral("BUILT_IN*GEOM*Wave");
    l.descriptorOrder = true;
    Item env;
    env.param = QStringLiteral("eg1");
    env.widget = Widget::Envelope;
    env.title = QStringLiteral("Envelope");
    env.lower = QStringLiteral("eg2");
    env.timeParam = QStringLiteral("time");
    env.axes.fixedEnds = false;
    env.axes.yPercent = false;
    env.axes.yMin = -100;
    env.axes.yMax = 100;
    l.top << env << hidden(QStringLiteral("eg2")) << hidden(QStringLiteral("res"));
    rule(l, {"eg1"}, "dis", {1});
    return l;
}

const QList<PageLayout> &all()
{
    static const QList<PageLayout> layouts{particleSystem(), rfxSmoke(), plusPlus(QStringLiteral("BUILT_IN*FUNCTION*CFxPlusPlus")),
                                           plusPlus(QStringLiteral("BUILT_IN*FUNCTION*TFXPlusPlus")), wave()};
    return layouts;
}

} // namespace

const PageLayout *pageLayout(const QString &pluginId)
{
    for (const PageLayout &l : all())
        if (l.pluginId == pluginId)
            return &l;
    return nullptr;
}

QStringList pageLayoutClasses()
{
    QStringList out;
    for (const PageLayout &l : all())
        out << l.pluginId;
    return out;
}

} // namespace obc::props
