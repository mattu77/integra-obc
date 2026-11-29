#include "PluginProbes.h"

#include "AssetLibrary.h"
#include "ProbeSet.h"
#include "Renderer.h"
#include "SceneEvaluator.h"

#include "codec/SceneData.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <cmath>

namespace obc::render {

namespace {

QJsonObject readJson(const QString &path, QString *error)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = path + QStringLiteral(": ") + f.errorString();
        return {};
    }
    return QJsonDocument::fromJson(f.readAll()).object();
}

PluginProbeCase caseOf(const QJsonObject &o)
{
    PluginProbeCase c;
    c.name = o.value(QStringLiteral("case")).toString();
    for (const QJsonValue &s : o.value(QStringLiteral("sets")).toArray())
        c.sets << s.toString();
    c.reads = o.value(QStringLiteral("reads")).toObject();
    for (const QJsonValue &s : o.value(QStringLiteral("samples")).toArray()) {
        const QJsonArray pair = s.toArray();
        c.samples.append({pair.at(0).toDouble(), pair.at(1).toObject()});
    }
    return c;
}

PluginProbeFrame frameOf(const QString &file, const QString &afterCase)
{
    PluginProbeFrame f;
    f.file = file;
    f.afterCase = afterCase;
    // Frames after a samples case are named by their stage time (cnt_t05 = 0.5 s).
    static const QRegularExpression t(QStringLiteral("_t(\\d+)$"));
    if (const auto m = t.match(QFileInfo(file).completeBaseName()); m.hasMatch())
        f.time = m.captured(1).toDouble() / 10.0;
    return f;
}

void fillSet(PluginProbeSet &set, const QJsonObject &p)
{
    set.description = p.value(QStringLiteral("desc")).toString();
    const QJsonObject h = p.value(QStringLiteral("handles")).toObject();
    for (auto it = h.begin(); it != h.end(); ++it)
        set.handles.insert(it.key(), it.value().toString());
    for (const QJsonValue &c : p.value(QStringLiteral("cases")).toArray())
        set.cases.append(caseOf(c.toObject()));
}

QList<double> numbersOf(const QJsonValue &v)
{
    QList<double> out;
    if (v.isArray()) {
        for (const QJsonValue &x : v.toArray())
            out.append(x.toDouble());
        return out;
    }
    for (const QString &part : v.toString().split(u' ', Qt::SkipEmptyParts))
        out.append(part.toDouble());
    return out;
}

QString joinNumbers(const QList<double> &v)
{
    QStringList s;
    for (double x : v)
        s << QString::number(x, 'f', 4);
    return s.join(u' ');
}

// The values of a GEOM*DATA read-back, `{ value flags… }` per declared parameter.
QStringList dataValues(const QString &data)
{
    QStringList out;
    static const QRegularExpression item(QStringLiteral("\\{ ([^}]*) \\}"));
    for (auto it = item.globalMatch(data); it.hasNext();)
        out << it.next().captured(1).split(u' ', Qt::SkipEmptyParts).value(0);
    return out;
}

Mat4d worldOf(const LiveNode &n)
{
    return n.parent ? worldOf(*n.parent) * n.localMatrix() : n.localMatrix();
}

double geometryValue(const LiveNode &n, const QString &name, double fallback)
{
    return n.geometry.instance ? n.geometry.instance->number(name, fallback) : n.geometry.params.number(name, fallback);
}

// A geometry instance whose values are a declared, clamped block (2DRibbon): the
// host-written built-in geometries (RAW_HOST_WRITES) keep the earlier name-keyed
// behaviour of the probe setup.
const InstanceRecord *declaredGeometry(const LiveNode &n)
{
    const InstanceRecord *p = n.geometry.instance.get();
    return p && !p->pluginClass().rawHostWrites() ? p : nullptr;
}

const ParamInfo *paramOf(const InstanceRecord &p, const QString &name)
{
    const int i = p.pluginClass().paramIndex(name);
    return i >= 0 ? &p.pluginClass().params[size_t(i)] : nullptr;
}

} // namespace

QList<PluginProbeSet> loadPluginProbes(const QString &manifestPath, QString *error)
{
    QList<PluginProbeSet> out;
    const QJsonObject m = readJson(manifestPath, error);
    const QDir base = QFileInfo(manifestPath).absoluteDir();
    QHash<QString, QJsonObject> numeric; // file → content
    for (const QJsonValue &v : m.value(QStringLiteral("probes")).toArray()) {
        const QJsonObject p = v.toObject();
        PluginProbeSet set;
        set.probe = p.value(QStringLiteral("probe")).toString();
        set.plugin = p.value(QStringLiteral("plugin")).toString();
        set.v3 = p.value(QStringLiteral("render_engine")).toString() == QLatin1String("V3");
        set.scenePath = base.filePath(p.value(QStringLiteral("scene")).toString());
        set.savedAfter = p.value(QStringLiteral("saved_after")).toString();
        for (const QJsonValue &f : p.value(QStringLiteral("frames")).toArray())
            set.frames.append(frameOf(base.filePath(f.toObject().value(QStringLiteral("file")).toString()),
                                      f.toObject().value(QStringLiteral("after_case")).toString()));
        const QString file = p.value(QStringLiteral("numeric")).toString();
        if (!numeric.contains(file))
            numeric.insert(file, readJson(base.filePath(file), error));
        for (const QJsonValue &ps : numeric.value(file).value(QStringLiteral("probe_sets")).toArray())
            if (ps.toObject().value(QStringLiteral("probe")).toString() == set.probe)
                fillSet(set, ps.toObject());
        out.append(set);
    }
    if (out.isEmpty() && error && error->isEmpty())
        *error = manifestPath + QStringLiteral(": no probes");
    return out;
}

QList<PluginProbeSet> loadPluginProbeRefs(const QString &dir, QString *error)
{
    QList<PluginProbeSet> out;
    QFile f(QDir(dir).filePath(QStringLiteral("cases.jsonl")));
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = f.fileName() + QStringLiteral(": ") + f.errorString();
        return out;
    }
    QHash<QString, int> index; // the last run of a probe set wins
    for (const QByteArray &line : f.readAll().split('\n')) {
        const QJsonObject p = QJsonDocument::fromJson(line).object();
        if (p.isEmpty())
            continue;
        PluginProbeSet set;
        set.probe = p.value(QStringLiteral("probe")).toString();
        set.v3 = p.value(QStringLiteral("v3")).toBool();
        const QJsonObject saved = p.value(QStringLiteral("saved")).toObject();
        set.scenePath = QDir(dir).filePath(QStringLiteral("scenes/") + saved.value(QStringLiteral("scene")).toString());
        set.savedAfter = saved.value(QStringLiteral("after_case")).toString();
        for (const QJsonValue &fr : p.value(QStringLiteral("frames")).toArray())
            set.frames.append(frameOf(QDir(dir).filePath(QStringLiteral("frames/") + fr.toObject().value(QStringLiteral("file")).toString()),
                                      fr.toObject().value(QStringLiteral("after_case")).toString()));
        fillSet(set, p);
        if (saved.isEmpty() || !QFileInfo::exists(set.scenePath))
            continue;
        if (index.contains(set.probe))
            out[index.value(set.probe)] = set;
        else {
            index.insert(set.probe, int(out.size()));
            out.append(set);
        }
    }
    return out;
}

int ProbeCaseOutcome::failures() const
{
    int n = int(errors.size());
    for (const ProbeCheck &c : checks)
        n += c.pass ? 0 : 1;
    return n;
}

// --- the runner ----------------------------------------------------------------------------------

PluginProbeRunner::PluginProbeRunner(const PluginProbeSet &set, AssetLibrary *assets) : m_set(set), m_assets(assets) {}

PluginProbeRunner::~PluginProbeRunner() = default;

LiveNode *PluginProbeRunner::node(const QString &label) const
{
    return m_live ? m_live->findByName(label) : nullptr;
}

bool PluginProbeRunner::load(QString *error)
{
    auto loaded = AssetLibrary::loadScene(m_set.scenePath, {}, m_assets, error);
    if (!loaded)
        return false;
    m_loaded = std::make_unique<LoadedScene>(std::move(*loaded));
    LiveOptions o;
    o.mode = PluginMode::Live;
    m_live = std::make_unique<LiveScene>(*m_loaded->document, m_assets, o);
    resetToInitialState();
    m_next = 0;
    return true;
}

bool PluginProbeRunner::apply(const QString &set, QString *error)
{
    static const QRegularExpression re(QStringLiteral("^\\{(\\w+)\\}\\*(\\S+) (SET|INVOKE)(?: (.*))?$"),
                                       QRegularExpression::DotMatchesEverythingOption);
    const auto m = re.match(set);
    if (!m.hasMatch()) {
        if (error)
            *error = QStringLiteral("cannot parse: ") + set;
        return false;
    }
    LiveNode *n = node(m.captured(1));
    if (!n) {
        if (error)
            *error = QStringLiteral("no container %1: ").arg(m.captured(1)) + set;
        return false;
    }
    QString value = m.captured(4);
    // A container reference by handle label: its tree path (S§8.5 CONTAINER).
    static const QRegularExpression ref(QStringLiteral("^\\{(\\w+)\\}$"));
    if (const auto r = ref.match(value.trimmed()); r.hasMatch())
        if (LiveNode *t = node(r.captured(1)))
            value = QStringLiteral("CONTAINER|") + t->treePath();
    return m_live->applyProperty(*n, m.captured(2), m.captured(3), value, error);
}

// Initial values the vectors do not show (no read-back before the first
// SET), from the probe descriptions and the first read-backs. Keys: probe set
// (V3 variants end in "3"), "label|property".
const QHash<QString, QString> &probeSetup(const QString &probe)
{
    static const QHash<QString, QHash<QString, QString>> table{
        // "direction Y (the users' list layout)": f's x stays −300 in af_y_default.
        {QStringLiteral("af_y"), {{QStringLiteral("f|FUNCTION*Autofollow*DIRECTION"), QStringLiteral("1")}}},
        // "three followers stacked in −Y": r3 follows in Y until af_chain_r3_other_x.
        {QStringLiteral("af_chain"), {{QStringLiteral("r3|FUNCTION*Autofollow*DIRECTION"), QStringLiteral("1")}}},
        // g's box is −60 … 115 in bact_default with k0 centred at 0: k0 was 120 wide;
        // k1 is 30 wide (the box reached 315 after k1 moved to 300), so it sat at 100.
        {QStringLiteral("bact"), {{QStringLiteral("k0|GEOM*width"), QStringLiteral("120")},
                                  {QStringLiteral("k1|TRANSFORMATION*POSITION"), QStringLiteral("100 0 0")}}},
    };
    static const QHash<QString, QString> none;
    QString key = probe;
    if (!table.contains(key) && key.endsWith(u'3'))
        key.chop(1);
    if (key == QLatin1String("af_x2"))
        key = probe; // af_x23 is the V3 variant of af_x2
    return table.contains(key) ? table.find(key).value() : none;
}

void PluginProbeRunner::resetToInitialState()
{
    // Containers the probe created between cases (see the class comment).
    m_appears.clear();
    for (const QString &label : m_set.handles.keys()) {
        const QString tag = u'{' + label + u'}';
        int first = -1;
        for (int i = 0; i < int(m_set.cases.size()) && first < 0; ++i) {
            const PluginProbeCase &c = m_set.cases[i];
            if (c.reads.contains(label) || std::any_of(c.sets.cbegin(), c.sets.cend(), [&](const QString &s) { return s.contains(tag); }))
                first = i;
            for (const auto &[t, v] : c.samples)
                for (auto it = v.begin(); it != v.end() && first < 0; ++it)
                    if (it.key().startsWith(label + u'.'))
                        first = i;
        }
        for (int i = first; i > 0; --i)
            if (m_set.cases[i].sets.isEmpty()) {
                m_appears.insert(label, m_set.cases[i].name);
                break;
            }
    }
    // Properties a case sets, with the index of the first case that sets them.
    struct Touched { QString label, property; int first; };
    QList<Touched> touched;
    QSet<QString> seen, replaced;
    static const QRegularExpression re(QStringLiteral("^\\{(\\w+)\\}\\*(\\S+) (SET|INVOKE)"));
    for (int i = 0; i < int(m_set.cases.size()); ++i)
        for (const QString &s : m_set.cases[i].sets) {
            const auto m = re.match(s);
            if (!m.hasMatch() || m.captured(3) != QLatin1String("SET"))
                continue;
            const QString key = m.captured(1) + u'|' + m.captured(2);
            if (m.captured(2) == QLatin1String("GEOM"))
                replaced.insert(m.captured(1));
            if (!seen.contains(key)) {
                seen.insert(key);
                touched.append({m.captured(1), m.captured(2), i});
            }
        }
    // The earliest read of label.key in a case before `before`.
    auto earliest = [&](const QString &label, const QString &key, int before) -> std::optional<QJsonValue> {
        for (int i = 0; i < before && i < int(m_set.cases.size()); ++i) {
            const QJsonObject r = m_set.cases[i].reads.value(label).toObject();
            if (r.contains(key))
                return r.value(key);
        }
        return std::nullopt;
    };
    auto set = [&](LiveNode &n, const QString &property, const QString &value) {
        QString e;
        m_live->applyProperty(n, property, QStringLiteral("SET"), value, &e);
    };

    // 1. Geometry that a case replaces started as a Rectangle of its first box.
    for (const QString &label : replaced) {
        LiveNode *n = node(label);
        if (!n)
            continue;
        set(*n, QStringLiteral("GEOM"), QStringLiteral("BUILT_IN*GEOM*Rectangle"));
        if (auto b = earliest(label, QStringLiteral("bounding_box"), int(m_set.cases.size()))) {
            const QList<double> v = numbersOf(*b);
            if (v.size() >= 6) {
                set(*n, QStringLiteral("GEOM*width"), QString::number(v[3] - v[0], 'g', 10));
                set(*n, QStringLiteral("GEOM*height"), QString::number(v[4] - v[1], 'g', 10));
            }
        }
    }
    // 2. A 2DRibbon with a GEOM*DATA read: every parameter from it (the point count first).
    for (const QString &label : m_set.handles.keys()) {
        LiveNode *n = node(label);
        if (!n || !declaredGeometry(*n))
            continue;
        const auto data = earliest(label, QStringLiteral("GEOM*DATA"), 1);
        if (!data)
            continue;
        const QStringList values = dataValues(data->toString());
        const std::vector<ParamInfo> &decls = n->geometry.instance->pluginClass().params;
        const auto count = std::find_if(decls.cbegin(), decls.cend(), [](const ParamInfo &d) { return d.name == QLatin1String("nofControlPoints"); });
        if (count != decls.cend())
            set(*n, QStringLiteral("GEOM*nofControlPoints"), values.value(int(count - decls.cbegin())));
        for (int i = 0; i < int(decls.size()) && i < values.size(); ++i)
            if (decls[size_t(i)].numeric() && decls[size_t(i)].inDescriptor())
                set(*n, QStringLiteral("GEOM*") + decls[size_t(i)].name, values[i]);
    }
    // 3. The read-backs of the first case for every container (positions, flags,
    //    texts, parameters that plugins write and no case sets).
    if (!m_set.cases.isEmpty()) {
        const QJsonObject reads = m_set.cases.first().reads;
        for (auto it = reads.begin(); it != reads.end(); ++it) {
            LiveNode *n = node(it.key());
            if (!n)
                continue;
            const QJsonObject r = it.value().toObject();
            for (auto k = r.begin(); k != r.end(); ++k) {
                const QString key = k.key();
                const QJsonValue v = k.value();
                if (key == QLatin1String("position") || key == QLatin1String("scaling") || key == QLatin1String("rotation"))
                    set(*n, QStringLiteral("TRANSFORMATION*") + key.toUpper(), joinNumbers(numbersOf(v)));
                else if (key == QLatin1String("TRANSFORMATION*CENTER"))
                    set(*n, key, joinNumbers(numbersOf(v)));
                else if (key == QLatin1String("active"))
                    set(*n, QStringLiteral("ACTIVE"), v.toString());
                else if (key == QLatin1String("GEOM*TEXT") || key == QLatin1String("GEOM*UTF8_TEXT"))
                    set(*n, key, v.toString());
                else if ((key.startsWith(QLatin1String("GEOM*")) && key != QLatin1String("GEOM*DATA")) || key.startsWith(QLatin1String("FUNCTION*"))) {
                    bool ok = false;
                    const double x = v.isString() ? v.toString().toDouble(&ok) : (ok = true, v.toDouble());
                    if (ok)
                        set(*n, key, QString::number(x, 'g', 10));
                }
            }
        }
    }
    // 4. Everything else a case sets: the read before its first SET, else the default.
    std::stable_sort(touched.begin(), touched.end(), [](const Touched &a, const Touched &b) {
        auto rank = [](const QString &p) { return p.endsWith(QLatin1String("CENTER")) ? 0 : 1; }; // centre before position
        return rank(a.property) < rank(b.property);
    });
    for (const Touched &t : touched) {
        LiveNode *n = node(t.label);
        if (!n || t.property == QLatin1String("GEOM"))
            continue;
        const QString p = t.property;
        auto vecProp = [&](const QString &key, const QString &fallback) {
            const auto v = earliest(t.label, key, t.first);
            set(*n, p, v ? joinNumbers(numbersOf(*v)) : fallback);
        };
        if (p == QLatin1String("TRANSFORMATION*POSITION"))
            vecProp(QStringLiteral("position"), QStringLiteral("0 0 0"));
        else if (p == QLatin1String("TRANSFORMATION*SCALING"))
            vecProp(QStringLiteral("scaling"), QStringLiteral("1 1 1"));
        else if (p == QLatin1String("TRANSFORMATION*ROTATION"))
            vecProp(QStringLiteral("rotation"), QStringLiteral("0 0 0"));
        else if (p == QLatin1String("TRANSFORMATION*CENTER"))
            vecProp(QStringLiteral("TRANSFORMATION*CENTER"), QStringLiteral("0 0 0"));
        else if (p == QLatin1String("ACTIVE")) {
            const auto v = earliest(t.label, QStringLiteral("active"), t.first);
            set(*n, p, v ? v->toString() : QStringLiteral("1"));
        } else if (p == QLatin1String("GEOM*TEXT") || p == QLatin1String("GEOM*UTF8_TEXT")) {
            auto v = earliest(t.label, p, t.first);
            if (!v)
                v = earliest(t.label, p == QLatin1String("GEOM*TEXT") ? QStringLiteral("GEOM*UTF8_TEXT") : QStringLiteral("GEOM*TEXT"), t.first);
            set(*n, p, v ? v->toString() : QString());
        } else if (p.startsWith(QLatin1String("GEOM*"))) {
            if (declaredGeometry(*n) && earliest(t.label, QStringLiteral("GEOM*DATA"), 1))
                continue; // done in step 2
            if (auto v = earliest(t.label, p, t.first)) {
                set(*n, p, v->isString() ? v->toString() : QString::number(v->toDouble(), 'g', 10));
            } else if (const ParamInfo *d = declaredGeometry(*n) ? paramOf(*n->geometry.instance, p.mid(5)) : nullptr) {
                set(*n, p, QString::number(d->def, 'g', 17)); // a fresh registered geometry: its default
            } else if (p == QLatin1String("GEOM*width") || p == QLatin1String("GEOM*height")) {
                if (auto b = earliest(t.label, QStringLiteral("bounding_box"), t.first)) {
                    const QList<double> v = numbersOf(*b);
                    const int k = p == QLatin1String("GEOM*width") ? 0 : 1;
                    const bool alone = std::all_of(n->children.cbegin(), n->children.cend(),
                                                   [&](const LiveNode *k) { return m_appears.contains(k->name); });
                    if (v.size() >= 6 && alone)
                        set(*n, p, QString::number(v[3 + k] - v[k], 'g', 10));
                }
            }
        } else if (p.startsWith(QLatin1String("FUNCTION*")) || p.startsWith(QLatin1String("SHADER*"))) {
            const QStringList parts = p.split(u'*');
            InstanceRecord *pl = parts[0] == QLatin1String("FUNCTION") ? m_live->function(*n, parts.value(1)) : n->shader.get();
            if (!pl || parts.last() == QLatin1String("ACTIVE"))
                continue;
            const ParamInfo *d = paramOf(*pl, parts.last());
            if (!d)
                continue;
            if (auto v = earliest(t.label, p, t.first); v && d->numeric())
                set(*n, p, v->isString() ? v->toString() : QString::number(v->toDouble(), 'g', 10));
            else if (d->numeric())
                set(*n, p, QString::number(d->def, 'g', 17));
            else
                set(*n, p, d->defText);
        }
    }
    const QHash<QString, QString> &setup = probeSetup(m_set.probe);
    for (auto it = setup.cbegin(); it != setup.cend(); ++it) {
        const QStringList kv = it.key().split(u'|');
        if (LiveNode *n = node(kv.value(0)))
            set(*n, kv.value(1), it.value());
    }
    for (auto it = m_appears.cbegin(); it != m_appears.cend(); ++it)
        if (LiveNode *n = node(it.key()))
            set(*n, QStringLiteral("ACTIVE"), QStringLiteral("0"));
    m_live->reload();
}

void PluginProbeRunner::compare(const QString &label, const QString &key, const QJsonValue &expected, ProbeCaseOutcome &out)
{
    ProbeCheck c;
    c.label = label;
    c.key = key;
    LiveNode *n = node(label);
    if (!n) {
        c.expected = expected.toVariant().toString();
        c.actual = QStringLiteral("(no container)");
        out.checks.append(c);
        return;
    }
    auto vectors = [&](const QList<double> &want, const QList<double> &got, double tol) {
        c.expected = joinNumbers(want);
        c.actual = joinNumbers(got);
        c.pass = want.size() == got.size();
        for (int i = 0; i < int(want.size()) && i < int(got.size()); ++i) {
            c.error = std::max(c.error, std::abs(want[i] - got[i]));
            c.pass = c.pass && std::abs(want[i] - got[i]) <= tol;
        }
    };
    auto vec = [](const Vec3d &v) { return QList<double>{v.x, v.y, v.z}; };
    if (key == QLatin1String("position")) {
        vectors(numbersOf(expected), vec(n->position), 0.01);
    } else if (key == QLatin1String("scaling")) {
        vectors(numbersOf(expected), vec(n->scaling), 0.0001);
    } else if (key == QLatin1String("rotation")) {
        vectors(numbersOf(expected), vec(n->rotation), 0.01);
    } else if (key == QLatin1String("TRANSFORMATION*CENTER")) {
        vectors(numbersOf(expected), vec(n->center), 0.01);
    } else if (key == QLatin1String("w_position") && !n->active) {
        return; // a hidden container reads back 0 0 0 or a stale value (grid_default, grid_r2_c2)
    } else if (key == QLatin1String("w_position")) {
        // W_POSITION read back as the world image of −centre (af_x2_ref_center: 7 for position 67, centre 30) [V].
        vectors(numbersOf(expected), vec(worldOf(*n).mapPoint(-n->center)), 0.01);
    } else if (key == QLatin1String("bounding_box")) {
        const BoundingBox b = m_live->box(*n);
        QList<double> got;
        for (int i = 0; i < 3; ++i)
            got << (b.valid ? b.min[size_t(i)] : 0);
        for (int i = 0; i < 3; ++i)
            got << (b.valid ? b.max[size_t(i)] : 0);
        // The size triple includes the scalings of the container and its
        // ancestors (ms_with_child: a child of a 0.2 × 3 parent) [V].
        Vec3d s{1, 1, 1};
        for (const LiveNode *a = n; a; a = a->parent)
            s = {s.x * a->scaling.x, s.y * a->scaling.y, s.z * a->scaling.z};
        for (int i = 0; i < 3; ++i)
            got << (b.valid ? (b.max[size_t(i)] - b.min[size_t(i)]) * (i == 0 ? s.x : (i == 1 ? s.y : s.z)) : 0);
        vectors(numbersOf(expected), got, 0.01);
    } else if (key == QLatin1String("active") || key == QLatin1String("ACTIVE")) {
        c.expected = expected.toString();
        c.actual = n->active ? QStringLiteral("1") : QStringLiteral("0");
        c.pass = c.expected == c.actual;
    } else if (key == QLatin1String("GEOM*TEXT") || key == QLatin1String("GEOM*UTF8_TEXT")) {
        // The probe client trimmed leading spaces (PL§6).
        c.expected = expected.toString();
        QString t = n->geometry.text;
        while (t.startsWith(u' '))
            t.remove(0, 1);
        c.actual = t;
        c.pass = c.expected == c.actual;
    } else if (key == QLatin1String("info_state")) {
        static const QRegularExpression vre(QStringLiteral("Vertices:\\s+(\\d+)")), pre(QStringLiteral("Primitives:\\s+(\\d+)"));
        const QString s = expected.toString();
        const auto mesh = m_live->geometryMesh(*n);
        const int v = mesh ? mesh->vertexCount() : 0, p = mesh ? mesh->primitiveCount() : 0;
        c.expected = vre.match(s).captured(1) + u'/' + pre.match(s).captured(1);
        c.actual = QString::number(v) + u'/' + QString::number(p);
        c.pass = c.expected == c.actual;
    } else if (key == QLatin1String("GEOM*DATA")) {
        if (!declaredGeometry(*n))
            return;
        const QStringList values = dataValues(expected.toString());
        const std::vector<ParamInfo> &decls = n->geometry.instance->pluginClass().params;
        QList<double> want, got;
        for (int i = 0; i < int(decls.size()) && i < values.size(); ++i)
            if (decls[size_t(i)].numeric() && decls[size_t(i)].inDescriptor()) {
                want << values[i].toDouble();
                got << n->geometry.instance->number(decls[size_t(i)].name);
            }
        vectors(want, got, 0.01);
        c.expected = QStringLiteral("%1 values").arg(want.size());
        if (!c.pass)
            for (int i = 0, j = 0; i < int(decls.size()) && i < values.size(); ++i)
                if (decls[size_t(i)].numeric() && decls[size_t(i)].inDescriptor()) {
                    if (std::abs(want[j] - got[j]) > 0.01) {
                        c.actual = QStringLiteral("%1 = %2, want %3").arg(decls[size_t(i)].name).arg(got[j]).arg(want[j]);
                        break;
                    }
                    ++j;
                }
    } else if (key.startsWith(QLatin1String("GEOM*"))) {
        vectors({expected.isString() ? expected.toString().toDouble() : expected.toDouble()},
                {geometryValue(*n, key.mid(5), std::nan(""))}, 0.01);
    } else if (key.startsWith(QLatin1String("FUNCTION*"))) {
        const QStringList parts = key.split(u'*');
        InstanceRecord *p = m_live->function(*n, parts.value(1));
        const ParamInfo *d = p ? paramOf(*p, parts.value(2)) : nullptr;
        if (!d || !d->numeric())
            return; // container handles (#18400) are not comparable
        vectors({expected.isString() ? expected.toString().toDouble() : expected.toDouble()}, {p->number(d->name)}, 0.01);
    } else if (key == QLatin1String("SHADER*ACTIVE")) {
        c.expected = expected.toString();
        c.actual = n->shader && n->shaderOn ? QStringLiteral("1") : QStringLiteral("0");
        c.pass = c.expected == c.actual;
    } else {
        return; // screen_bound and other read-backs outside the plugin specs
    }
    out.checks.append(c);
}

ProbeCaseOutcome PluginProbeRunner::run(const PluginProbeCase &c)
{
    ProbeCaseOutcome out;
    out.name = c.name;
    for (auto it = m_appears.cbegin(); it != m_appears.cend(); ++it)
        if (it.value() == c.name)
            if (LiveNode *n = node(it.key()))
                m_live->applyProperty(*n, QStringLiteral("ACTIVE"), QStringLiteral("SET"), QStringLiteral("1"));
    for (const QString &s : c.sets) {
        QString e;
        if (!apply(s, &e))
            out.errors << e;
    }
    // The probes waited ≥ 0.3 s (≥ 15 fields) before reading back (PL§6).
    m_live->settle(15);
    for (auto it = c.reads.begin(); it != c.reads.end(); ++it) {
        const QJsonObject r = it.value().toObject();
        for (auto k = r.begin(); k != r.end(); ++k)
            compare(it.key(), k.key(), k.value(), out);
    }
    for (const auto &[time, values] : c.samples) {
        m_live->applyAnimation(time);
        m_live->settle(15);
        for (auto k = values.begin(); k != values.end(); ++k) {
            const qsizetype dot = k.key().indexOf(u'.');
            ProbeCaseOutcome one;
            compare(k.key().left(dot), k.key().mid(dot + 1), k.value(), one);
            for (ProbeCheck &ch : one.checks) {
                ch.key = QStringLiteral("%1 @%2").arg(ch.key).arg(time);
                out.checks.append(ch);
            }
        }
    }
    return out;
}

QList<ProbeCaseOutcome> PluginProbeRunner::runUntil(const QString &name)
{
    QList<ProbeCaseOutcome> out;
    while (m_next < int(m_set.cases.size())) {
        const PluginProbeCase &c = m_set.cases[m_next++];
        out.append(run(c));
        if (c.name == name)
            break;
    }
    return out;
}

void PluginProbeRunner::prepareFrame(const PluginProbeFrame &frame)
{
    runUntil(frame.afterCase);
    for (const PluginProbeCase &c : m_set.cases)
        if (c.name == frame.afterCase && !c.samples.isEmpty()) {
            m_live->applyAnimation(frame.time);
            m_live->settle(15);
        }
}

PluginFrameOutcome runPluginFrame(OffscreenRenderer &renderer, PluginProbeRunner &runner, const PluginProbeFrame &frame)
{
    PluginFrameOutcome o;
    o.frame = QFileInfo(frame.file).completeBaseName();
    o.reference = QImage(frame.file);
    if (o.reference.isNull()) {
        o.error = frame.file + QStringLiteral(": cannot read the reference");
        return o;
    }
    runner.prepareFrame(frame);
    EvalOptions eo;
    eo.animate = false;
    const EvaluatedScene scene = SceneEvaluator::evaluate(*runner.scene(), eo);
    o.approximations = scene.approximations;
    o.content = contentClassOf(scene);
    const FrameKind kind = frameKindForSize(o.reference.size());
    RenderOptions ro;
    ro.size = renderSizeFor(kind);
    ro.idPass = true;
    const RenderResult r = renderer.render(scene, ro);
    if (!r.ok) {
        o.error = r.error;
        return o;
    }
    o.rendered = true;
    o.ours = toReferenceLayout(r.image, kind);
    DiffOptions d;
    d.kind = kind;
    d.content = o.content;
    d.ids = r.ids;
    o.metrics = compareFrames(o.ours, o.reference, d);
    return o;
}

} // namespace obc::render
