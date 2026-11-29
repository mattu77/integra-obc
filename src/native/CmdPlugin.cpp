// NC§15 (texts) and §16 (plugin parameters): geometry, function and shader
// plugin instances; live or opaque, the parameters are data with the
// catalogue's types and clamps (scene-runtime.md NR§9).
#include "Catalog.h"
#include "Commands.h"
#include "Elements.h"
#include "Format.h"
#include "Model.h"
#include "Props.h"
#include "SceneMirror.h"

#include "pluginhost/InstanceRecord.h"
#include "render/LiveScene.h"

#include <QRegularExpression>

#include <algorithm>
#include <cmath>
#include <utility>

namespace obc::native {

using namespace el;

namespace {

// One parameter of a stored block (S§8.5): its triple's elements.
struct StoredParam {
    QString name;
    quint32 type = 0;
    Element *value = nullptr; // null for PUSHBUTTON / INFO
};

QList<StoredParam> storedParams(Element *block)
{
    QList<StoredParam> out;
    if (!block)
        return out;
    for (size_t i = 0; i < block->children.size(); ++i) {
        Element &e = block->children[i];
        if (e.id != 0x062E)
            continue;
        StoredParam p;
        p.name = getString(&e);
        if (i + 1 < block->children.size() && block->children[i + 1].id == 0x0631)
            p.type = getU32(&block->children[i + 1]);
        if (i + 2 < block->children.size()) {
            Element &v = block->children[i + 2];
            if (v.id != 0x062E && v.id != 0x0631)
                p.value = &v;
        }
        out.append(p);
    }
    return out;
}

QString typeName(quint32 t)
{
    switch (t) {
    case 1: return QStringLiteral("FLOAT");
    case 2: return QStringLiteral("INT");
    case 3: return QStringLiteral("BOOL");
    case 4: return QStringLiteral("COLOR");
    case 5: return QStringLiteral("RADIO");
    case 6: return QStringLiteral("PUSHBUTTON");
    case 7: return QStringLiteral("FILE");
    case 8: return QStringLiteral("STRING");
    case 10: return QStringLiteral("INFO");
    case 11: return QStringLiteral("TEXT");
    case 12: return QStringLiteral("LIST");
    case 13: return QStringLiteral("IMAGE");
    case 16: return QStringLiteral("CONTAINER");
    case 17: return QStringLiteral("DATA");
    case 29: return QStringLiteral("SLIDER_FLOAT");
    case 31: return QStringLiteral("DROPDOWN");
    default: return QStringLiteral("UNKNOWN");
    }
}

QString escaped(const QString &s)
{
    QString out;
    for (QChar c : s) {
        if (c == u'"' || c == u'\\' || c == u'{' || c == u'}')
            out += u'\\';
        out += c;
    }
    return u'"' + out + u'"';
}

std::array<float, 4> byteColor(const Element *v)
{
    const QByteArray p = v ? v->payload() : QByteArray(4, char(0xFF));
    std::array<float, 4> c{};
    for (int i = 0; i < 4; ++i)
        c[size_t(i)] = float(i < p.size() ? quint8(p[i]) : quint8(0xFF)) / 255.0f;
    return c;
}

} // namespace

Element *Commands::pluginInstance(Element *c, const QString &slot)
{
    if (slot == QLatin1String("GEOM"))
        return model::geometryPlugin(c);
    if (slot == QLatin1String("SHADER"))
        return path(c, {0x0335, 0x0A80});
    if (slot.startsWith(QLatin1String("FUNCTION*")))
        return model::functionItem(c, slot.mid(9));
    return nullptr;
}

const PluginClass *Commands::pluginClassOf(Element *c, const QString &slot)
{
    Element *inst = pluginInstance(c, slot);
    const QString name = getString(kid(inst, 0x0623));
    const QString kind = slot == QLatin1String("GEOM") ? QStringLiteral("GEOM") : slot == QLatin1String("SHADER") ? QStringLiteral("SHADER") : QStringLiteral("FUNCTION");
    return catalog().plugin(kind, name);
}

Reply Commands::plugin(Container &k, const QString &slot, ParsedCommand &c, int first)
{
    const QStringList steps = c.steps.mid(first);
    const QString prop = steps.join(u'*');
    const QString &v = c.verb;
    const bool get = v == QLatin1String("GET");
    const bool set = v == QLatin1String("SET");
    Element *rd = const_cast<Element *>(&k.get().el);
    Element *inst = pluginInstance(rd, slot);
    if (!inst)
        return fail(why::atLocation(slot.section(u'*', 0, 0)));
    const PluginClass *cls = pluginClassOf(rd, slot);
    const QList<StoredParam> stored = storedParams(kid(inst, 0x0624));
    auto storedOf = [&](const QString &name) -> const StoredParam * {
        for (const StoredParam &p : stored)
            if (p.name == name)
                return &p;
        return nullptr;
    };
    auto descOf = [&](const QString &name) -> const ParamDescriptor * {
        if (cls)
            for (const ParamDescriptor &d : cls->params)
                if (d.name == name)
                    return &d;
        return nullptr;
    };

    if (steps.isEmpty()) {
        if (v == QLatin1String("RECOMPUTE_STATUS"))
            return ok();
        if (v == QLatin1String("GET") && slot.startsWith(QLatin1String("FUNCTION*")))
            return ok(loc(k.handle) + u'*' + slot); // the instance's location form (PC2§2.3 [V])
        if (v == QLatin1String("CREATE_ANIMATION_CHANNEL"))
            return animationOf(k, slot, c, first);
        return fail(why::invalidCommand(v));
    }
    if (steps.first() == QLatin1String("ANIMATION"))
        return animationOf(k, slot, c, first);
    if (prop == QLatin1String("DATA") && v == QLatin1String("GET_WITH_ESCAPED_CHARS")) {
        // Q-01: one group per descriptor entry, two spaces apart, trailing space.
        QStringList groups;
        auto valueOf = [&](const QString &name, const QString &type) -> QString {
            const StoredParam *sp = storedOf(name);
            const Element *val = sp ? sp->value : nullptr;
            if (type == QLatin1String("FLOAT") || type == QLatin1String("SLIDER_FLOAT"))
                return fmt::fixed(getF32(val));
            if (type == QLatin1String("INT") || type == QLatin1String("RADIO") || type == QLatin1String("LIST") || type == QLatin1String("DATA") || type == QLatin1String("DROPDOWN"))
                return QString::number(qint32(getU32(val)));
            if (type == QLatin1String("BOOL"))
                return QString::number(getU8(val));
            if (type == QLatin1String("COLOR")) {
                const auto col = byteColor(val);
                return fmt::fixedList({col[0], col[1], col[2], col[3]});
            }
            return escaped(getString(val));
        };
        if (cls && !cls->params.isEmpty()) {
            // The flags of a hosted geometry class that states them (OBCCallbacks.gui_status: 2DRibbon's
            // panel dependencies, PRB§6): `{ value enabled show update }`.
            std::vector<OBCGuiFlags> flags;
            const pluginhost::ClassRecord *hosted = nullptr;
            if (slot == QLatin1String("GEOM") && m_rt.pluginCallbacks == 0) {
                hosted = render::pluginHost().findClass(OBC_KIND_GEOMETRY, getString(kid(inst, 0x0623)));
                Scene *s = hosted && hosted->cb.gui_status ? m_rt.scene(k.scene) : nullptr;
                if (s) {
                    SceneMirror &m = m_rt.mirror(*s);
                    m.live();
                    if (render::LiveNode *n = m.node(k.handle); n && n->geometry.instance)
                        flags = m.live().guiStatus(*n->geometry.instance);
                }
            }
            auto flagOf = [&](const QString &name) {
                const int i = hosted && !flags.empty() ? hosted->paramIndex(name) : -1;
                return i >= 0 && size_t(i) < flags.size() ? flags[size_t(i)] : OBCGuiFlags{1, 1, 1, 0};
            };
            for (const ParamDescriptor &d : cls->params) {
                const OBCGuiFlags f = flagOf(d.name);
                if (d.type == QLatin1String("PUSHBUTTON"))
                    groups << QStringLiteral("{ - %1 %2 }").arg(f.enabled ? 1 : 0).arg(f.show ? 1 : 0);
                else if (d.type == QLatin1String("INFO"))
                    groups << QStringLiteral("{ {} 1}");
                else
                    groups << QStringLiteral("{ %1 %2 %3 %4 }").arg(valueOf(d.name, d.type)).arg(f.enabled ? 1 : 0).arg(f.show ? 1 : 0).arg(f.update ? 1 : 0);
            }
        } else {
            for (const StoredParam &p : stored) {
                const QString t = typeName(p.type);
                if (t == QLatin1String("PUSHBUTTON"))
                    groups << QStringLiteral("{ - 1 1 }");
                else if (t != QLatin1String("INFO"))
                    groups << QStringLiteral("{ %1 1 1 1 }").arg(valueOf(p.name, t));
            }
        }
        if (storedOf(QStringLiteral("info")) || cls)
            groups << QStringLiteral("{ {} 1}");
        return ok(groups.join(QStringLiteral("  ")) + u' ');
    }
    if (prop == QLatin1String("DYNAMIC_PARAMETER") && v == QLatin1String("GET_WITH_ESCAPED_CHARS")) {
        ParsedCommand d = ParsedCommand::parse(QStringLiteral("BUILT_IN*%1*%2*PARAMETER GET_WITH_ESCAPED_CHARS")
                                                   .arg(slot == QLatin1String("GEOM") ? QStringLiteral("GEOM") : slot == QLatin1String("SHADER") ? QStringLiteral("SHADER") : QStringLiteral("FUNCTION"),
                                                        getString(kid(inst, 0x0623))));
        Reply r = builtInGroup(d);
        if (r.error)
            return r;
        QString p = r.payload;
        if (p.endsWith(QLatin1String("USE_LOD")))
            p.chop(7);
        return ok(p);
    }
    if (prop == QLatin1String("OBJECT_TYPE") && get)
        return ok(slot == QLatin1String("GEOM") ? QStringLiteral("GEOM_PLUGIN") : QStringLiteral("FUNCTION_PLUGIN"));
    if (prop == QLatin1String("INFO_TEXT") && get)
        return ok();
    if (prop == QLatin1String("ACTIVE") && slot != QLatin1String("GEOM")) {
        Element *a = kid(inst, 0x0621);
        if (get)
            return ok(QString::number(getU8(a, 1)));
        if (set) {
            QString why;
            const auto f = parseFloat(c.args, &why);
            if (!f)
                return fail(why);
            setU8(kid(pluginInstance(&k.mut().el, slot), 0x0621), *f != 0);
            m_rt.containerChanged(k);
            return ok();
        }
    }
    // One parameter.
    const QString name = prop;
    const StoredParam *sp = storedOf(name);
    const ParamDescriptor *d = descOf(name);
    if (!sp && !d)
        return fail(why::invalidCommand(v));
    const QString type = d ? d->type : typeName(sp->type);
    // FieldRenamer's rename (specs/plugins/c3.md PC3§10; OBC-internal verbs): `field_id SET_QUIET v`
    // stores the id without notifying the plugin and remembers the id it is registered with its
    // ControlObject under; `field_id GET_REGISTERED` answers that id (the current one when none is
    // remembered). A later SET of any other parameter than the plugin's value re-registers it.
    const Handle fh = slot.startsWith(QLatin1String("FUNCTION*")) ? k.get().objects.value(slot) : 0;
    if (name == QLatin1String("field_id") && fh && type == QLatin1String("STRING")
        && (v == QLatin1String("GET_REGISTERED") || v == QLatin1String("SET_QUIET"))) {
        const QString current = getString(sp ? sp->value : nullptr);
        const QString registered = m_rt.registeredFieldIds.value(fh, current);
        if (v == QLatin1String("GET_REGISTERED"))
            return ok(registered);
        Element *wval = nullptr;
        for (const StoredParam &p : storedParams(kid(pluginInstance(&k.mut().el, slot), 0x0624)))
            if (p.name == name)
                wval = p.value;
        if (!wval)
            return fail(why::invalidCommand(v));
        setString(wval, c.raw);
        if (c.raw == registered)
            m_rt.registeredFieldIds.remove(fh);
        else
            m_rt.registeredFieldIds.insert(fh, registered);
        m_rt.containerChanged(k);
        return ok();
    }
    if (type == QLatin1String("PUSHBUTTON")) {
        if (v == QLatin1String("INVOKE")) {
            // Q-07: an opaque plugin's button does nothing [D]; a hosted one's on_button runs
            // (ControlList refresh, PC2§2.2).
            if (slot.startsWith(QLatin1String("FUNCTION*")))
                functionParamChanged(k, slot.section(u'*', 1, 1), name, true);
            else if (slot == QLatin1String("GEOM") && geometryNotifies(k)) {
                prepareGeometryNotify(k);
                geometryParamChanged(k, name, true);
            }
            return ok();
        }
        return fail(why::invalidCommand(v));
    }
    if (type == QLatin1String("INFO"))
        return fail(why::invalidCommand(v));
    const Element *val = sp ? sp->value : nullptr;
    if (get) {
        if (type == QLatin1String("FLOAT") || type == QLatin1String("SLIDER_FLOAT"))
            return ok(fmt::shortFloat(getF32(val, float(d ? d->def : 0))));
        if (type == QLatin1String("INT") || type == QLatin1String("RADIO") || type == QLatin1String("LIST") || type == QLatin1String("DATA") || type == QLatin1String("DROPDOWN"))
            return ok(QString::number(qint32(getU32(val))));
        if (type == QLatin1String("BOOL"))
            return ok(QString::number(getU8(val)));
        if (type == QLatin1String("COLOR")) {
            const auto col = byteColor(val);
            return ok(fmt::fixedList({col[0], col[1], col[2], col[3]}));
        }
        if (type == QLatin1String("CONTAINER")) {
            // Stored as `CONTAINER|T0/<path>` (S§8.5); read back as the handle.
            const QString ref = getString(val);
            if (ref.isEmpty())
                return ok();
            Scene *s = m_rt.scene(k.scene);
            Container *t = s ? m_rt.resolveRef(*s, &k, ref) : nullptr;
            return ok(t ? loc(t->handle) : ref);
        }
        return ok(getString(val));
    }
    if (!set)
        return fail(why::invalidCommand(v));
    // A hosted geometry class that reacts to its parameters (2DRibbon, PRB§9): its instance of
    // the interpreter mirror is brought up to date before the value changes.
    const bool notifyGeometry = slot == QLatin1String("GEOM") && geometryNotifies(k);
    if (notifyGeometry)
        prepareGeometryNotify(k);
    // Writes: the stored element of the cloned data.
    Element *winst = pluginInstance(&k.mut().el, slot);
    Element *wval = nullptr;
    for (const StoredParam &p : storedParams(kid(winst, 0x0624)))
        if (p.name == name)
            wval = p.value;
    if (!wval)
        return fail(why::invalidCommand(v));
    const bool numeric = type == QLatin1String("FLOAT") || type == QLatin1String("SLIDER_FLOAT") || type == QLatin1String("INT") || type == QLatin1String("RADIO")
                      || type == QLatin1String("BOOL") || type == QLatin1String("LIST");
    if (numeric && c.raw.trimmed().isEmpty() && d) {
        // An empty SET of a number, a radio, a list or a flag sets the descriptor default (PC4C§1, PB4K§1 [V]).
        if (type == QLatin1String("FLOAT") || type == QLatin1String("SLIDER_FLOAT"))
            setF32(wval, float(d->def));
        else if (type == QLatin1String("BOOL"))
            setU8(wval, d->def != 0);
        else
            setU32(wval, quint32(qint32(d->def)));
    } else if (type == QLatin1String("BOOL")) {
        // Only `1` and `true` are true; anything else (2, -1, 1.5, yes, abc) false, no error (PB4I§0, PC4C§1 [V]).
        const QString t = c.raw.trimmed();
        const auto f = fmt::number(t);
        setU8(wval, t.compare(QLatin1String("true"), Qt::CaseInsensitive) == 0 || (f && *f == 1.0 && t.indexOf(u'.') < 0));
    } else if (type == QLatin1String("FLOAT") || type == QLatin1String("SLIDER_FLOAT")) {
        QString why;
        const auto f = parseFloat(c.args, &why);
        if (!f)
            return fail(why);
        double x = *f;
        if (d && d->hasRange)
            x = std::clamp(x, d->min, d->max);
        setF32(wval, float(x));
    } else if (type == QLatin1String("INT") || type == QLatin1String("RADIO") || type == QLatin1String("LIST") || type == QLatin1String("DATA") || type == QLatin1String("DROPDOWN")) {
        QString why;
        const auto f = parseFloat(c.args, &why);
        if (!f)
            return fail(why);
        double x = std::trunc(*f);
        if (type == QLatin1String("DROPDOWN") && (!d || d->options.isEmpty())) {
            x = std::max(x, 0.0); // a list the plugin fills (Presets selected_preset, PC3§11 [I])
        } else if (type == QLatin1String("RADIO") || type == QLatin1String("LIST") || type == QLatin1String("DROPDOWN")) {
            int n = d ? int(d->options.size()) : 0;
            if (!d && slot == QLatin1String("GEOM")) {
                // A hidden choice of a hosted geometry class (2DRibbon GeomType, PRB§1): its declared items.
                if (const pluginhost::ClassRecord *pc = render::pluginHost().findClass(OBC_KIND_GEOMETRY, getString(kid(inst, 0x0623))))
                    if (const int i = pc->paramIndex(name); i >= 0)
                        n = int(pc->params[size_t(i)].items.size());
            }
            x = std::clamp(x, 0.0, double(std::max(0, n - 1)));
        } else if (d && d->hasRange) {
            x = std::clamp(x, d->min, d->max);
        }
        setU32(wval, quint32(qint32(x)));
    } else if (type == QLatin1String("COLOR") && c.args.size() == 1) {
        // One argument (PB4A§2.1): 0xRRGGBBAA, or a bare decimal as the red byte (clamped).
        const QString a = c.args.first();
        QByteArray b(4, '\0');
        bool okNum = false;
        if (a.startsWith(QLatin1String("0x"), Qt::CaseInsensitive)) {
            const quint32 x = a.mid(2).toUInt(&okNum, 16);
            if (!okNum)
                return fail(why::internal());
            for (int i = 0; i < 4; ++i)
                b[i] = char((x >> (24 - 8 * i)) & 0xff);
        } else {
            const double x = a.toDouble(&okNum);
            if (!okNum)
                return fail(why::internal());
            b[0] = char(std::clamp(std::lround(x), 0l, 255l));
        }
        wval->setPayload(b);
    } else if (type == QLatin1String("COLOR")) {
        QString why;
        const auto col = parseByteColor(c.args, &why);
        if (!col)
            return fail(why);
        QByteArray b(4, '\0');
        for (int i = 0; i < 4; ++i)
            b[i] = char(std::lround((*col)[size_t(i)] * 255.0f));
        wval->setPayload(b);
    } else if (type == QLatin1String("CONTAINER")) {
        const QString t = c.raw.trimmed();
        if (t.isEmpty()) {
            setString(wval, QString());
        } else {
            Container *target = containerOf(t);
            if (!target)
                return fail(why::invalidLocation());
            setString(wval, m_rt.refOf(&k, *target));
        }
    } else if (type == QLatin1String("STRING") && d) {
        // Cut to the descriptor's maximum length (PB4D§0; PB4J§1: DataLUImage `Value<i>` 20 / 30 [V]).
        static const QRegularExpression lengths(QStringLiteral("STRING\\s+\"(?:[^\"\\\\]|\\\\.)*\"\\s+(-?\\d+)\\s+(-?\\d+)"));
        const QRegularExpressionMatch m = lengths.match(d->raw);
        const int max = m.hasMatch() ? m.captured(2).toInt() : 0;
        setString(wval, max > 0 && c.raw.size() > max ? c.raw.left(max) : c.raw);
    } else {
        setString(wval, c.raw); // raw strings: everything after SET (P§1.5)
    }
    m_rt.containerChanged(k);
    // The value parameters of the Control plugins do not re-register a renamed one (PC3§10 [I]).
    static const QStringList values{QStringLiteral("input"),    QStringLiteral("utf8_input"), QStringLiteral("material"), QStringLiteral("time"),
                                    QStringLiteral("key_time"), QStringLiteral("input_texture_position"), QStringLiteral("input_texture_scaling")};
    if (fh && !values.contains(name))
        m_rt.registeredFieldIds.remove(fh);
    if (slot.startsWith(QLatin1String("FUNCTION*")))
        functionParamChanged(k, slot.section(u'*', 1, 1), name);
    else if (notifyGeometry)
        geometryParamChanged(k, name);
    return ok();
}

bool Commands::geometryNotifies(const Container &k) const
{
    Element *inst = model::geometryPlugin(const_cast<Element *>(&k.get().el));
    if (!inst)
        return false;
    const pluginhost::ClassRecord *pc = render::pluginHost().findClass(OBC_KIND_GEOMETRY, getString(kid(inst, 0x0623)));
    return pc && (pc->cb.on_param_changed || pc->cb.on_button);
}

void Commands::prepareGeometryNotify(Container &k)
{
    Scene *s = m_rt.scene(k.scene);
    if (!s || m_rt.pluginCallbacks > 0)
        return; // inside a plugin callback the mirror stays as it is (its instances are on the stack)
    m_rt.mirror(*s).live();
}

void Commands::geometryParamChanged(Container &k, const QString &param, bool invoke)
{
    static thread_local int depth = 0;
    Scene *s = m_rt.scene(k.scene);
    if (!s || depth > 6)
        return;
    const Handle kh = k.handle;
    const bool nested = m_rt.pluginCallbacks > 0;
    // The mirror as prepareGeometryNotify() left it: not synchronised with the value just stored,
    // so the instance (which a sync would rebuild from the stored values) still knows the old state.
    SceneMirror *m = s->mirror.get();
    if (!m || !m->hasLive())
        return;
    render::LiveNode *n = m->node(kh);
    if (!n || !n->geometry.instance)
        return;
    render::LiveScene &live = m->live();
    std::function<QString(const QString &)> outer = m_rt.pluginExecute;
    std::function<QImage(const QString &)> outerImage = m_rt.pluginImage;
    m_rt.pluginImage = [this](const QString &reference) { return imageOf(reference); };
    m_rt.pluginExecute = [this](const QString &command) {
        const QString saved = std::exchange(m_rt.pluginError, QString());
        ParsedCommand pc = ParsedCommand::parse(command);
        const Reply r = dispatch(pc);
        const QString error = std::exchange(m_rt.pluginError, saved);
        if (!r.error && !error.isEmpty())
            return QStringLiteral("ERROR <%1 > : %2").arg(command, error);
        return r.wire(command);
    };
    ++depth;
    ++m_rt.pluginCallbacks;
    bool notified = false;
    QString e;
    const QString property = QStringLiteral("GEOM*") + param;
    if (invoke) {
        notified = live.applyProperty(*n, property, QStringLiteral("INVOKE"), QString(), &e);
    } else {
        ParsedCommand get = ParsedCommand::parse(QStringLiteral("%1*GEOM*%2 GET").arg(loc(kh), param));
        const Reply value = dispatch(get);
        notified = !value.error && live.applyProperty(*n, property, QStringLiteral("SET"), value.payload, &e);
    }
    if (notified)
        if (Container *c = m_rt.container(kh))
            if (n->geometry.instance)
                storeBackGeometry(*c, *n->geometry.instance);
    --m_rt.pluginCallbacks;
    m_rt.pluginExecute = outer;
    m_rt.pluginImage = outerImage;
    if (m_rt.pluginCallbacks == 0)
        m_rt.retiredMirrors.clear();
    if (notified && !nested) {
        QStringList cmds;
        cmds.swap(m_rt.pluginCommands);
        for (const QString &c : std::as_const(cmds)) {
            ParsedCommand pc = ParsedCommand::parse(c);
            dispatch(pc);
        }
    }
    --depth;
}

// Every value a geometry plugin wrote to its own instance in on_param_changed / on_button
// (numbers, flags, choices and strings that differ from the stored ones), stored without
// notifying it again.
void Commands::storeBackGeometry(Container &k, const pluginhost::InstanceRecord &p)
{
    const std::vector<pluginhost::ParamInfo> &infos = p.pluginClass().params;
    QHash<QString, int> index;
    for (int i = 0; i < int(infos.size()); ++i)
        if ((infos[size_t(i)].numeric() || infos[size_t(i)].textual()) && p.present(i))
            index.insert(infos[size_t(i)].name, i);
    auto differs = [&](const StoredParam &x, int i) {
        const pluginhost::ParamInfo &d = infos[size_t(i)];
        if (!x.value)
            return false;
        if (d.textual())
            return getString(x.value) != p.textAt(i);
        if (d.type == OBC_PARAM_FLOAT || d.type == OBC_PARAM_SLIDER_FLOAT)
            return getF32(x.value) != float(p.numberAt(i));
        if (d.type == OBC_PARAM_BOOL)
            return (getU8(x.value) != 0) != (p.numberAt(i) != 0);
        return qint32(getU32(x.value)) != qint32(std::lround(p.numberAt(i)));
    };
    bool any = false;
    for (const StoredParam &x : storedParams(kid(model::geometryPlugin(const_cast<Element *>(&k.get().el)), 0x0624)))
        if (auto it = index.constFind(x.name); it != index.cend() && differs(x, *it))
            any = true;
    if (!any)
        return;
    for (const StoredParam &x : storedParams(kid(model::geometryPlugin(&k.mut().el), 0x0624))) {
        auto it = index.constFind(x.name);
        if (it == index.cend() || !differs(x, *it))
            continue;
        const pluginhost::ParamInfo &d = infos[size_t(*it)];
        if (d.textual())
            setString(x.value, p.textAt(*it));
        else if (d.type == OBC_PARAM_FLOAT || d.type == OBC_PARAM_SLIDER_FLOAT)
            setF32(x.value, float(p.numberAt(*it)));
        else if (d.type == OBC_PARAM_BOOL)
            setU8(x.value, p.numberAt(*it) != 0);
        else
            setU32(x.value, quint32(qint32(std::lround(p.numberAt(*it)))));
    }
    m_rt.containerChanged(k);
}

// A function plugin's parameter was SET: its on_param_changed runs in the
// interpreter mirror's plugin host, and the commands it posts (texture,
// material, Texture Slot writes; SK-Q21, PTS§6) run here, after this one, in
// order. Commands it executes (CMND.execute_command, SKA§22: the Control
// plugins, PCT§4) run synchronously through this Commands; a parameter SET
// they make reaches its plugin at once, on the mirror as it is (a re-sync
// would rebuild the instances on the stack). The instance's own parameter
// writes (ControlObject result / error, a canonical ControlImage input) are
// stored back into the document. Nested runs are bounded. `invoke`: the parameter is a button
// that was pressed (on_button instead of on_param_changed).
void Commands::functionParamChanged(Container &k, const QString &plugin, const QString &param, bool invoke)
{
    static thread_local int depth = 0;
    Scene *s = m_rt.scene(k.scene);
    if (!s || depth > 6)
        return;
    const Handle kh = k.handle;
    const bool nested = m_rt.pluginCallbacks > 0;
    SceneMirror *m = nested ? s->mirror.get() : &m_rt.mirror(*s);
    if (!m || (nested && !m->hasLive()))
        return;
    render::LiveNode *n = m->node(kh);
    if (!n)
        return;
    render::LiveScene &live = m->live();
    std::function<QString(const QString &)> outer = m_rt.pluginExecute;
    std::function<QImage(const QString &)> outerImage = m_rt.pluginImage;
    m_rt.pluginImage = [this](const QString &reference) { return imageOf(reference); };
    m_rt.pluginExecute = [this](const QString &command) {
        const QString saved = std::exchange(m_rt.pluginError, QString());
        ParsedCommand pc = ParsedCommand::parse(command);
        const Reply r = dispatch(pc);
        const QString error = std::exchange(m_rt.pluginError, saved);
        if (!r.error && !error.isEmpty())
            return QStringLiteral("ERROR <%1 > : %2").arg(command, error);
        return r.wire(command);
    };
    ++depth;
    ++m_rt.pluginCallbacks;
    bool notified = false;
    if (invoke) {
        QString e;
        notified = live.function(*n, plugin) && live.applyProperty(*n, QStringLiteral("FUNCTION*%1*%2").arg(plugin, param), QStringLiteral("INVOKE"), QString(), &e);
    } else if (nested) {
        ParsedCommand get = ParsedCommand::parse(QStringLiteral("%1*FUNCTION*%2*%3 GET").arg(loc(kh), plugin, param));
        const Reply value = dispatch(get);
        QString e;
        notified = !value.error && live.applyProperty(*n, QStringLiteral("FUNCTION*%1*%2").arg(plugin, param), QStringLiteral("SET"), value.payload, &e);
    } else {
        notified = live.notifyParamChanged(*n, plugin, param);
    }
    if (notified)
        if (Container *c = m_rt.container(kh))
            if (const pluginhost::InstanceRecord *p = live.function(*n, plugin))
                storeBack(*c, QStringLiteral("FUNCTION*") + plugin, *p);
    --m_rt.pluginCallbacks;
    m_rt.pluginExecute = outer;
    m_rt.pluginImage = outerImage;
    if (m_rt.pluginCallbacks == 0)
        m_rt.retiredMirrors.clear();
    if (notified && !nested) {
        QStringList cmds;
        cmds.swap(m_rt.pluginCommands);
        for (const QString &c : std::as_const(cmds)) {
            ParsedCommand pc = ParsedCommand::parse(c);
            dispatch(pc);
        }
    }
    --depth;
}

// The parameters a plugin wrote to its own instance in on_param_changed (strings and texts
// that differ from the stored ones), stored without notifying it again.
void Commands::storeBack(Container &k, const QString &slot, const pluginhost::InstanceRecord &p)
{
    const std::vector<pluginhost::ParamInfo> &infos = p.pluginClass().params;
    bool changed = false;
    for (int i = 0; i < int(infos.size()); ++i) {
        const pluginhost::ParamInfo &d = infos[size_t(i)];
        // Strings and texts only: numbers a plugin derives for itself (TextureFit's reference size)
        // stay as stored, as in the engine's files (PB4H§0).
        const bool text = d.type == OBC_PARAM_STRING || d.type == OBC_PARAM_TEXT;
        const bool number = false;
        if ((!text && !number) || !p.present(i))
            continue;
        const StoredParam *sp = nullptr;
        const QList<StoredParam> stored = storedParams(kid(pluginInstance(const_cast<Element *>(&k.get().el), slot), 0x0624));
        for (const StoredParam &x : stored)
            if (x.name == d.name && x.value)
                sp = &x;
        if (!sp)
            continue;
        bool same = false;
        if (text)
            same = getString(sp->value) == p.textAt(i);
        else if (d.type == OBC_PARAM_FLOAT)
            same = getF32(sp->value) == float(p.numberAt(i));
        else if (d.type == OBC_PARAM_BOOL)
            same = (getU8(sp->value) != 0) == (p.numberAt(i) != 0);
        else
            same = qint32(getU32(sp->value)) == qint32(std::lround(p.numberAt(i)));
        if (same)
            continue;
        Element *wval = nullptr;
        for (const StoredParam &x : storedParams(kid(pluginInstance(&k.mut().el, slot), 0x0624)))
            if (x.name == d.name)
                wval = x.value;
        if (!wval)
            continue;
        if (text)
            setString(wval, p.textAt(i));
        else if (d.type == OBC_PARAM_FLOAT)
            setF32(wval, float(p.numberAt(i)));
        else if (d.type == OBC_PARAM_BOOL)
            setU8(wval, p.numberAt(i) != 0);
        else
            setU32(wval, quint32(qint32(std::lround(p.numberAt(i)))));
        changed = true;
    }
    if (changed)
        m_rt.containerChanged(k);
}

bool Commands::setGeometryNumber(Container &k, const QByteArray &nameUtf8, double x)
{
    // The hint without a QString (script writes every field); else the full path.
    const Container::ParamHint &hint = k.paramHint;
    if (hint.data == k.data.get() && hint.version == k.data->version && hint.value && hint.nameUtf8 == nameUtf8 && k.data.use_count() == 1
        && hint.slot == QLatin1String("GEOM"))
        return setPluginNumber(k, hint.slot, hint.name, x);
    return setPluginNumber(k, QStringLiteral("GEOM"), QString::fromUtf8(nameUtf8), x);
}

bool Commands::setPluginNumber(Container &k, const QString &slot, const QString &name, double x)
{
    Container::ParamHint &hint = k.paramHint;
    if (!(hint.data == k.data.get() && hint.version == k.data->version && hint.value && hint.slot == slot && hint.name == name
          && k.data.use_count() == 1)) {
        // One pass over the stored parameters, names compared as stored bytes.
        hint = {};
        Element *rinst = pluginInstance(const_cast<Element *>(&k.get().el), slot);
        if (!rinst)
            return false;
        const QByteArray want = name.toUtf8();
        Element *block = kid(rinst, 0x0624);
        Element *value = nullptr;
        quint32 storedType = 0;
        for (size_t i = 0; block && i < block->children.size(); ++i) {
            const Element &e = block->children[i];
            if (e.id != 0x062E)
                continue;
            const QByteArray p = e.payload();
            if (!(p.size() >= 2 + want.size() && u16(p) == want.size() && std::memcmp(p.constData() + 2, want.constData(), size_t(want.size())) == 0))
                continue;
            if (i + 1 < block->children.size() && block->children[i + 1].id == 0x0631)
                storedType = getU32(&block->children[i + 1]);
            if (i + 2 < block->children.size() && block->children[i + 2].id != 0x062E && block->children[i + 2].id != 0x0631)
                value = &block->children[i + 2];
            break;
        }
        if (!value)
            return false;
        const PluginClass *cls = pluginClassOf(const_cast<Element *>(&k.get().el), slot);
        const ParamDescriptor *d = nullptr;
        if (cls)
            for (const ParamDescriptor &p : cls->params)
                if (p.name == name)
                    d = &p;
        const QString type = d ? d->type : typeName(storedType);
        if (type == QLatin1String("FLOAT") || type == QLatin1String("SLIDER_FLOAT"))
            hint.kind = 1;
        else if (type == QLatin1String("INT") || type == QLatin1String("DATA"))
            hint.kind = 2;
        else if (type == QLatin1String("RADIO") || type == QLatin1String("LIST") || type == QLatin1String("DROPDOWN"))
            hint.kind = 3;
        else if (type == QLatin1String("BOOL"))
            hint.kind = 4;
        else
            return false;
        // The value element in the container's own (unshared) data.
        if (k.data.use_count() > 1) {
            k.mutValues();
            return setPluginNumber(k, slot, name, x);
        }
        hint.data = k.data.get();
        hint.version = k.data->version;
        hint.slot = slot;
        hint.name = name;
        hint.nameUtf8 = name.toUtf8();
        hint.value = value;
        hint.hasRange = d && d->hasRange;
        hint.min = d ? d->min : 0;
        hint.max = d ? d->max : 0;
        hint.options = d ? int(d->options.size()) : 0;
    }
    // As the SET path above (a value: the derived caches stay).
    Element *wval = hint.value;
    switch (hint.kind) {
    case 1:
        if (hint.hasRange)
            x = std::clamp(x, hint.min, hint.max);
        model::writeF32(wval, float(x));
        break;
    case 2:
        x = std::trunc(x);
        if (hint.hasRange)
            x = std::clamp(x, hint.min, hint.max);
        setU32(wval, quint32(qint32(x)));
        break;
    case 3:
        x = std::clamp(std::trunc(x), 0.0, double(std::max(0, hint.options - 1)));
        setU32(wval, quint32(qint32(x)));
        break;
    default:
        setU8(wval, x != 0);
        break;
    }
    if (slot == QLatin1String("GEOM"))
        m_rt.containerParamChanged(k, name);
    else
        m_rt.containerChanged(k);
    return true;
}

// The key order of a V4 text's 20F4 table (text-fix.md §1, vector `v4_defaults_20F4`).
static const quint32 v4KeyOrder[] = {0xFFFF, 0x0001, 0x0002, 0x0003, 0x0004, 0x0005, 0x0006, 0x0007, 0x0008, 0x1001, 0x1002, 0x1003,
                                     0x1101, 0x1301, 0x1302, 0x1201, 0x1202, 0x1203, 0x2001, 0x2002, 0x2003, 0x2004, 0x3001, 0x3002,
                                     0x3101, 0x3102, 0x3103, 0x3106, 0x3104, 0x3105, 0x3107, 0x3201, 0x3202, 0x3203, 0x3204, 0x3205,
                                     0x5001, 0x5002, 0x5003, 0x4001, 0x4002, 0x4003, 0x3301, 0x3302, 0x3303, 0x3304, 0x5101, 0x5102,
                                     0x5103, 0x5201, 0x5202};

// Writes key `key` of a key/value table (20F4 or a 20F5 style); a missing key is
// inserted at its place in the 20F4 order (else appended).
static void setV4Key(Element *t, quint32 key, const QByteArray &bytes)
{
    if (!t)
        return;
    if (Element *v = tableValue(t, key)) {
        v->setPayload(bytes);
        return;
    }
    Element entry(0x0007);
    entry.appendPayload(u32Bytes(key));
    entry.appendChild(Element::leaf(0x0410, bytes));
    const auto rank = [](quint32 k) {
        const auto it = std::find(std::begin(v4KeyOrder), std::end(v4KeyOrder), k);
        return it == std::end(v4KeyOrder) ? -1 : int(it - std::begin(v4KeyOrder));
    };
    const int r = rank(key);
    if (r >= 0)
        for (int i = 0; i < int(t->children.size()); ++i) {
            const Element &c = t->children[size_t(i)];
            const int cr = c.id == 0x0007 ? rank(u32(c.payload())) : -1;
            if (cr > r) {
                t->insertChild(t->partOfChild(i), std::move(entry));
                return;
            }
        }
    t->appendChild(std::move(entry));
}

// The `#f` of a font in use: one per scene and asset (MA-1).
Handle Commands::fontHandle(Scene &s, const codec::AssetId &id)
{
    const QString key = id.toEngineString(true);
    Handle h = s.fonts.value(key);
    if (!h) {
        h = m_rt.allocate(Obj::None, s.handle, 0, QStringLiteral("FONT*") + key);
        s.fonts.insert(key, h);
    }
    return h;
}

// `#c*GEOM*EDITOR*FONT_FACE SET <face uuid>` (text.md §2 R2k, S§8.6): the face
// joins the link list, text property key 2 lists it, every per-character
// record's key 1 indexes it (one face: index 0; a second face is open).
Reply Commands::assignFontFace(Container &k, ParsedCommand &c)
{
    const auto id = assetIdOf(c.args.value(0));
    if (!id)
        return fail(why::invalidParameter());
    const Handle kh = k.handle;
    return withAssets({*id}, [kh, id](Commands &cmd) -> Reply {
        Runtime &rt = cmd.rt();
        Container *k = rt.container(kh);
        Scene *s = k ? rt.scene(k->scene) : nullptr;
        const auto e = rt.assets.constFind(*id);
        if (!k || !s || e == rt.assets.cend() || !e->item || e->item->type != 321)
            return fail(why::invalidParameter());
        const int ref = cmd.referenceIndex(*s, *id);
        // The face's font file travels with the scene's items (the renderer reads its Original).
        for (const codec::AssetId &dep : e->item->referenceIds()) {
            const auto de = rt.assets.constFind(dep);
            if (de == rt.assets.cend() || !de->item)
                continue;
            bool have = false;
            for (const codec::AssetItem &it : s->assets)
                have = have || it.id == dep;
            if (!have)
                s->assets.append(*de->item);
        }
        Element *g = model::geometryObject(&k->mut().el);
        Element *t = kid(tableValue(path(g, {0x0500, 0x20F3}), 1), 0x20F4);
        if (!t)
            return fail(why::invalidParameter());
        Element list(0x0410);
        list.appendChild(Element::leaf(0x2004, u32Bytes(1) + u32Bytes(0)));
        Element items(0x2005);
        items.appendChild(Element::leaf(0x0004, u32Bytes(quint32(ref))));
        list.appendChild(std::move(items));
        if (Element *v = tableValue(t, 2)) {
            *v = std::move(list);
        } else {
            Element entry(0x0007);
            entry.appendPayload(u32Bytes(2));
            entry.appendChild(std::move(list));
            t->appendChild(std::move(entry));
        }
        if (Element *recs = kid(kid(tableValue(t, 8), 0x2003), 0x2005))
            for (Element &r : recs->children)
                if (Element *i = tableValue(&r, 1))
                    i->setPayload(QByteArray(2, '\0'));
        rt.containerChanged(*k);
        return ok();
    });
}

// `#c*GEOM*FONT SET <FONT uuid>` on a classic text (MA-1, R2k-1 [V]). The
// per-character `0552` records the original adds are not written [I]: OBC
// lays the text out from the font when drawing.
Reply Commands::assignClassicFont(Handle kh, const codec::AssetId &id)
{
    Container *k = m_rt.container(kh);
    Scene *s = k ? m_rt.scene(k->scene) : nullptr;
    const auto e = m_rt.assets.constFind(id);
    if (!k || !s || e == m_rt.assets.cend() || !e->item || e->item->type != 51)
        return fail(QStringLiteral("parameter is invalid location"));
    Element *body = path(model::geometryObject(&k->mut().el), {0x0500, 0x0550});
    if (!body)
        return fail(why::invalidCommand(QStringLiteral("SET")));
    const int ref = referenceIndex(*s, id);
    // The font's parts (BASE_FONT, FONT_FILE) travel with the scene's items, so the
    // renderer's library can open the new font (text-fix.md §4).
    QList<codec::AssetId> deps = e->item->referenceIds();
    for (qsizetype di = 0; di < deps.size() && di < 64; ++di) {
        const auto de = m_rt.assets.constFind(deps[di]);
        if (de == m_rt.assets.cend() || !de->item)
            continue;
        bool have = false;
        for (const codec::AssetItem &it : s->assets)
            have = have || it.id == deps[di];
        if (!have) {
            s->assets.append(*de->item);
            for (const codec::AssetId &d2 : de->item->referenceIds())
                if (!deps.contains(d2))
                    deps.append(d2);
        }
    }
    // One slot: a change replaces it (text-fix.md §4 [V e_fab]).
    Element holder(0x0760);
    holder.appendChild(Element::leaf(0x0001, u32Bytes(0) + u32Bytes(quint32(ref))));
    if (Element *cur = body->child(0x0760)) {
        *cur = std::move(holder);
    } else {
        const int at = body->childIndex(0x0761);
        if (at >= 0 && at + 1 < int(body->children.size()))
            body->insertChild(body->partOfChild(at + 1), std::move(holder));
        else
            body->appendChild(std::move(holder));
        // The first font: the style record's 1844 (second entry) 0 → 1 and 0565 0 → 0x10, and
        // 0552 with (chars + 1) copies of it after 0760 (elements/classic_font_0581.txt).
        if (Element *rec = path(body, {0x0555, 0x0558})) {
            if (Element *list = rec->child(0x055C))
                if (Element *f = list->child(0x1844, 1))
                    f->setPayload(u32Bytes(1));
            if (Element *u = rec->child(0x0565))
                u->setPayload(u32Bytes(0x10));
            if (!body->child(0x0552)) {
                Element records(0x0552);
                const int n = int(getString(body->child(0x056E)).chopped(getString(body->child(0x056E)).endsWith(u'\n') ? 1 : 0).toUcs4().size()) + 1;
                for (int i = 0; i < n; ++i) {
                    Element one(0x0001);
                    one.appendChild(*rec);
                    if (i == n - 1) // the terminator's record: 0565 stays 0 [V e_fa]
                        if (Element *u = one.path({0x0558, 0x0565}))
                            u->setPayload(u32Bytes(0));
                    records.appendChild(std::move(one));
                }
                const int fi = body->childIndex(0x0760);
                if (fi >= 0 && fi + 1 < int(body->children.size()))
                    body->insertChild(body->partOfChild(fi + 1), std::move(records));
                else
                    body->appendChild(std::move(records));
            }
        }
    }
    m_rt.containerChanged(*k);
    return ok();
}

Reply Commands::geometry(Container &k, ParsedCommand &c, int first)
{
    const QStringList steps = c.steps.mid(first);
    const QString prop = steps.join(u'*');
    const QString &v = c.verb;
    const bool get = v == QLatin1String("GET");
    const bool set = v == QLatin1String("SET");
    Element *rd = const_cast<Element *>(&k.get().el);
    const quint32 kind = model::geometryKind(rd);
    if (auto r = customGeometry(k, c, first))
        return *r; // a geometry asset or an embedded mesh / tree (R2i)
    if (model::geometryPlugin(rd) && get && steps.size() == 1) {
        // MS§7.1 [V:2582, 2583]: a plugin geometry reads its plugin's name and no asset.
        if (steps.first() == QLatin1String("TYPE"))
            return ok(model::geometryPluginName(rd));
        if (steps.first() == QLatin1String("UUID"))
            return ok(fmt::nullUuid());
    }
    if (model::geometryPlugin(rd)) {
        // A plugin geometry has no TEXT sub-location (census live check: the
        // engine answers " at location <TEXT>" for Geometry.Text on a Noggi).
        if (steps.value(0) == QLatin1String("TEXT"))
            return fail(why::atLocation(QStringLiteral("TEXT")));
        return plugin(k, QStringLiteral("GEOM"), c, first);
    }
    // A geometry that is neither a plugin nor a text (census live check).
    if (steps.value(0) == QLatin1String("TEXT") && kind != 2 && kind != 9)
        return fail(why::atLocation(QStringLiteral("GEOM")));
    Element *geo = model::geometryObject(rd);
    auto wgeo = [&] {
        m_rt.containerChanged(k);
        return model::geometryObject(&k.mut().el);
    };
    if (kind == 9) {
        // V4 text (NC§15): FusionText.
        if (prop.startsWith(QLatin1String("RENDERING*GEOMETRY*EXTRUSION*"))) {
            // The V4 text's own extrusion (PB4A§1.4, PB4A-Q3): mapped onto the container's
            // EXTRUSION built-in, the one mesh builder of both pipelines (storage: 030B / 030A).
            const QStringList sub = steps.mid(3);
            const bool present = getU8(kid(rd, 0x030B), 0) && kid(rd, 0x030A);
            ParsedCommand c2 = c;
            if (sub == QStringList{QStringLiteral("ACTIVE")}) {
                if (get)
                    return ok(present ? QStringLiteral("1") : QStringLiteral("0"));
                if (!set)
                    return fail(why::invalidCommand(v));
                bool okNum = false;
                const bool on = c.args.value(0).toDouble(&okNum) == 1.0 && okNum;
                if (on == present)
                    return ok();
                c2.steps = {QStringLiteral("EXTRUSION")};
                if (on) {
                    if (kid(rd, 0x030A)) { // present but switched off
                        c2.steps << QStringLiteral("ACTIVE");
                        return propertySlot(k, QStringLiteral("EXTRUSION"), c2, 0);
                    }
                    c2.args = {QStringLiteral("EXTRUSION*EXTRUSION")};
                    c2.raw = c2.args.first();
                } else {
                    c2.verb = QStringLiteral("DELETE");
                    c2.args.clear();
                    c2.raw.clear();
                }
                return propertySlot(k, QStringLiteral("EXTRUSION"), c2, 0);
            }
            static const QStringList names{QStringLiteral("DEPTH"), QStringLiteral("BSIZE"), QStringLiteral("BTYPE"), QStringLiteral("BCLOSENESS"),
                                           QStringLiteral("BACKFACE"), QStringLiteral("SHADING_ANGLE")};
            if (sub.size() != 1 || !names.contains(sub.first()) || !present)
                return fail(QStringLiteral("invalid sublocation"));
            c2.steps = {QStringLiteral("EXTRUSION")};
            if (sub.first() == QLatin1String("DEPTH"))
                c2.steps << QStringLiteral("PATH") << QStringLiteral("DEPTH");
            else
                c2.steps << sub.first();
            return propertySlot(k, QStringLiteral("EXTRUSION"), c2, 0);
        }
        auto textTable = [](Element *g) { return kid(tableValue(path(g, {0x0500, 0x20F3}), 1), 0x20F4); };
        if (prop == QLatin1String("OBJECT_TYPE") && get)
            return ok(QStringLiteral("FusionText"));
        if (prop == QLatin1String("UTF8_TEXT")) {
            if (get)
                return ok(getString(tableValue(textTable(geo), 1)));
            if (set) {
                Element *t = textTable(wgeo());
                setString(tableValue(t, 1), c.raw);
                // One style record per character + 1 (S§8.6).
                if (Element *rec = kid(tableValue(t, 8), 0x2003)) {
                    Element *list = kid(rec, 0x2005);
                    const int want = int(c.raw.toUcs4().size()) + 1;
                    if (list && !list->children.empty()) {
                        while (int(list->children.size()) < want)
                            list->appendChild(list->children.back());
                        while (int(list->children.size()) > want && list->children.size() > 1)
                            list->removeChild(int(list->children.size()) - 1);
                        if (Element *n = kid(rec, 0x2004))
                            n->setPayload(u32Bytes(quint32(want)) + u32Bytes(0));
                    }
                }
                return ok();
            }
        }
        if (prop == QLatin1String("EDITOR*SELECT"))
            return ok();
        if (prop == QLatin1String("EDITOR*FONT_SIZE")) {
            Element *style = kid(tableValue(textTable(geo), 4), 0x20F5);
            if (get)
                return ok(QString::number(getU32(tableValue(style, 2), 600)));
            if (set) {
                QString why;
                const auto f = parseFloat(c.args, &why);
                if (!f)
                    return fail(why);
                Element *t = textTable(wgeo());
                setU32(tableValue(kid(tableValue(t, 4), 0x20F5), 2), quint32(*f));
                if (Element *list = kid(kid(tableValue(t, 8), 0x2003), 0x2005))
                    for (Element &r : list->children)
                        setU32(tableValue(&r, 2), quint32(*f));
                return ok();
            }
        }
        // Letter spacing commands as the engine (RTS§5.4): SET replies empty and stores nothing.
        if (prop.startsWith(QLatin1String("EDITOR*LETTER_SPACING*"))) {
            const QString part = prop.mid(22);
            if (part == QLatin1String("SCALE") || part == QLatin1String("EXTEND_REL") || part == QLatin1String("EXTEND_EM") || part == QLatin1String("EXTEND_ABS")
                || part == QLatin1String("EXTEND_PX")) {
                if (get)
                    return ok(part == QLatin1String("SCALE") ? QStringLiteral("1") : QStringLiteral("0"));
                if (set)
                    return ok();
            }
        }
        // Stored V4 property keys of 20F4 (text-fix.md §1, §2): GET reads, SET writes the key.
        if (prop == QLatin1String("EDITOR*COLOR")) {
            Element *style = kid(tableValue(textTable(geo), 4), 0x20F5);
            const Element *cv = tableValue(style, 0x3001);
            if (get) {
                const auto c = getVec(cv, 4, {1, 1, 1, 1});
                return ok(formatColor(c));
            }
            if (set) {
                QString why;
                const auto col = parseColor(c.args, &why);
                if (!col)
                    return fail(why);
                Element *ws = kid(tableValue(textTable(wgeo()), 4), 0x20F5);
                if (!ws)
                    return fail(why::invalidCommand(v));
                setV4Key(ws, 0x3001, f32Bytes({(*col)[0], (*col)[1], (*col)[2], (*col)[3]}));
                return ok();
            }
        }
        struct V4Key {
            const char *name;
            quint32 key;
            const char *names; // u8 enum 1..n; null: f32
            float def = 0;
        };
        static const V4Key v4Keys[] = {
            {"LAYOUT*HORIZONTAL*ALIGNMENT*HORIZONTAL", 0x2003, "LEFT CENTER RIGHT"},
            {"LAYOUT*HORIZONTAL*ALIGNMENT*VERTICAL", 0x2004, "TOP MIDDLE BOTTOM"},
            {"LAYOUT*VERTICAL*ALIGNMENT*HORIZONTAL", 0x2003, "LEFT CENTER RIGHT"},
            {"LAYOUT*VERTICAL*ALIGNMENT*VERTICAL", 0x2004, "TOP MIDDLE BOTTOM"},
            {"WRAPPING*MODE", 0x1101, "NONE WORD SPACE ANY"},
            {"TEXT_BOX*WIDTH", 0x1001, nullptr},
            {"TEXT_BOX*HEIGHT", 0x1002, nullptr},
            // RTS§5.2: stored raw; EM and PX are aliases of REL and ABS.
            {"LINE_HEIGHT*SCALE", 0x4001, nullptr, 1},
            {"LINE_HEIGHT*EXTEND_REL", 0x4002, nullptr},
            {"LINE_HEIGHT*EXTEND_EM", 0x4002, nullptr},
            {"LINE_HEIGHT*EXTEND_ABS", 0x4003, nullptr},
            {"LINE_HEIGHT*EXTEND_PX", 0x4003, nullptr},
        };
        for (const V4Key &x : v4Keys) {
            if (prop != QLatin1String(x.name))
                continue;
            const Element *e = tableValue(textTable(geo), x.key);
            if (!x.names) {
                if (get)
                    return ok(fmt::shortFloat(getF32(e, x.def)));
                if (set) {
                    QString why;
                    const auto f = parseFloat(c.args, &why);
                    if (!f)
                        return fail(why);
                    setV4Key(textTable(wgeo()), x.key, f32Bytes({*f}));
                    return ok();
                }
                break;
            }
            const QStringList names = QString::fromLatin1(x.names).split(u' ');
            if (get)
                return ok(names.value(int(getU8(e, 1)) - 1, QStringLiteral("-1")));
            if (set) {
                if (c.args.size() != 1)
                    return fail(why::arguments());
                const int n = int(names.indexOf(c.args[0]));
                if (n < 0)
                    return fail(QStringLiteral("provided arguments invalid"));
                setV4Key(textTable(wgeo()), x.key, QByteArray(1, char(n + 1)));
                return ok();
            }
            break;
        }
        if (prop == QLatin1String("RENDERING*METHOD")) {
            if (get)
                return ok(getU8(tableValue(textTable(geo), 0x3001), 1) == 0 ? QStringLiteral("GEOMETRY") : QStringLiteral("RAZOR"));
            if (set) {
                const QString a = c.args.value(0);
                if (c.args.size() != 1 || (a != QLatin1String("RAZOR") && a != QLatin1String("GEOMETRY")))
                    return fail(QStringLiteral("provided arguments invalid"));
                setV4Key(textTable(wgeo()), 0x3001, QByteArray(1, char(a == QLatin1String("RAZOR") ? 1 : 0)));
                return ok();
            }
        }
        if (prop == QLatin1String("LAYOUT")) {
            if (get)
                return ok(getU8(tableValue(textTable(geo), 0x2001), 1) == 3 ? QStringLiteral("VERTICAL") : QStringLiteral("HORIZONTAL"));
            if (set) {
                const QString a = c.args.value(0);
                if (c.args.size() != 1 || (a != QLatin1String("HORIZONTAL") && a != QLatin1String("VERTICAL")))
                    return fail(QStringLiteral("provided arguments invalid"));
                Element *t = textTable(wgeo());
                const bool vert = a == QLatin1String("VERTICAL");
                setV4Key(t, 0x2001, QByteArray(1, char(vert ? 3 : 1)));
                setV4Key(t, 0x2002, QByteArray(1, char(vert ? 2 : 3)));
                if (vert)
                    setV4Key(t, 0x2003, QByteArray(1, char(3))); // [V] LAYOUT SET VERTICAL resets it to RIGHT
                return ok();
            }
        }
        static const Prop textProps[] = {
            {"EDITOR*FONT_FACE", Prop::String, ""},
        };
        if (const Prop *p = findProp(textProps, prop)) {
            if (prop == QLatin1String("EDITOR*FONT_FACE") && get) {
                // The first used face (20F4 key 2, S§8.6), as `#f` like a classic FONT (MA-1).
                Scene *s = m_rt.scene(k.scene);
                const Element *t = kid(tableValue(el::path(geo, {0x0500, 0x20F3}), 1), 0x20F4);
                const Element *i = kid(kid(tableValue(t, 2), 0x2005), 0x0004);
                const quint32 ref = i ? getU32(i, 0xFFFFFFFF) : 0xFFFFFFFF;
                if (!s || ref >= quint32(s->references.size()))
                    return ok();
                return ok(loc(fontHandle(*s, s->references[int(ref)])));
            }
            if (get)
                return ok(k.get().side.value(QStringLiteral("GEOM*") + prop, QString::fromLatin1(p->def)));
            if (prop == QLatin1String("EDITOR*FONT_FACE") && set && !c.raw.trimmed().isEmpty())
                return assignFontFace(k, c); // R2k (S§8.6)
            bool ch = false;
            Reply r = sideProperty(*p, k.mut().side, QStringLiteral("GEOM*") + prop, c, &ch);
            if (ch)
                m_rt.containerChanged(k);
            return r;
        }
        return fail(why::invalidCommand(v));
    }
    if (kind == 2) {
        // Classic text (NC§15): GEOM_TEXT.
        if (prop == QLatin1String("OBJECT_TYPE") && get)
            return ok(QStringLiteral("GEOM_TEXT"));
        if (prop == QLatin1String("TEXT")) {
            if (get)
                return ok(getString(path(geo, {0x0500, 0x0550, 0x056E})));
            if (set) {
                Element *body = path(wgeo(), {0x0500, 0x0550});
                setString(kid(body, 0x056E), c.raw + u'\n');
                // 0552 holds one record per character + 1 (text-fix.md §4).
                if (Element *list = kid(body, 0x0552); list && !list->children.empty()) {
                    const int want = int(c.raw.toUcs4().size()) + 1;
                    while (int(list->children.size()) < want)
                        list->appendChild(list->children.back());
                    while (int(list->children.size()) > want)
                        list->removeChild(int(list->children.size()) - 1);
                }
                return ok();
            }
        }
        // 0557 codes (text-fix.md §3): index = the stored u32.
        static const QStringList horizontal{QString(), QStringLiteral("LEFT"), QStringLiteral("RIGHT"), QStringLiteral("CENTER"),
                                            QString(), QString(), QString(), QStringLiteral("CHAR"), QStringLiteral("JUSTIFIED"),
                                            QStringLiteral("SCALE_JUSTIFIED")};
        static const QStringList vertical{QString(), QString(), QString(), QStringLiteral("CENTER"), QStringLiteral("TOP"),
                                          QStringLiteral("BOTTOM"), QStringLiteral("FIRST_LINE")};
        if (prop == QLatin1String("ORIENTATION") || prop == QLatin1String("VERTICAL_ORIENTATION")) {
            const int i = prop == QLatin1String("ORIENTATION") ? 0 : 1;
            const QStringList &names = i == 0 ? horizontal : vertical;
            Element *o = path(geo, {0x0500, 0x0550, 0x0557});
            const QByteArray p = o ? o->payload() : QByteArray();
            const quint32 cur = p.size() >= 8 ? u32(p.mid(4 * i, 4)) : (i == 0 ? 1 : 6); // missing: LEFT, FIRST_LINE
            if (get)
                return ok(names.value(int(cur), QStringLiteral("-1")));
            if (set) {
                const QString arg = c.args.value(0);
                const int n = arg.isEmpty() ? -1 : int(names.indexOf(arg));
                Element *body = path(wgeo(), {0x0500, 0x0550});
                if (!body)
                    return fail(why::invalidCommand(v));
                Element *w = body->child(0x0557);
                if (!w || w->payloadSize() < 8) {
                    // Every classic text has 0557, after 057E (text-fix.md §3).
                    Element fresh = Element::leaf(0x0557, u32Bytes(1) + u32Bytes(6));
                    if (w) {
                        *w = std::move(fresh);
                    } else {
                        const int at = body->childIndex(0x057E);
                        w = at >= 0 && at + 1 < int(body->children.size()) ? &body->insertChild(body->partOfChild(at + 1), std::move(fresh))
                                                                           : &body->appendChild(std::move(fresh));
                    }
                }
                QByteArray b = w->payload();
                b.replace(4 * i, 4, u32Bytes(n <= 0 ? 0xFFFFFFFF : quint32(n)));
                w->setPayload(b);
                return ok();
            }
        }
        if (prop == QLatin1String("FONT")) {
            // MA-1 / R2k-1 [V]: `0760 { 0001 [u32 0, u32 link index] }` in 0550.
            Scene *s = m_rt.scene(k.scene);
            if (get) {
                const Element *f = path(geo, {0x0500, 0x0550, 0x0760, 0x0001});
                const QByteArray p = f ? f->payload() : QByteArray();
                const quint32 i = p.size() >= 8 ? u32(p.mid(4, 4)) : 0xFFFFFFFF;
                if (!s || i >= quint32(s->references.size()))
                    return ok();
                return ok(loc(fontHandle(*s, s->references[int(i)])));
            }
            if (set) {
                QString arg = fmt::engineString(c.args.value(0));
                if (arg.startsWith(QLatin1String("FONT*")))
                    arg = arg.mid(5);
                const auto id = arg.startsWith(u'<') ? assetIdOf(arg) : std::nullopt;
                if (!id)
                    return fail(QStringLiteral("parameter is invalid location"));
                const Handle kh = k.handle;
                const codec::AssetId fid = *id;
                return withAssets({fid}, [kh, fid](Commands &cmd) -> Reply { return cmd.assignClassicFont(kh, fid); });
            }
        }
        // Spacing and text box (specs/render/text-spacing.md RTS§1–2), stored in the text body; KERNING
        // and WORD_SPACING in the default record and every character's. Replies in `%g`.
        struct BodyProp {
            const char *name;
            quint16 id;
            bool isFloat, inRecords;
            float def;
            bool inverted = false;
        };
        static const BodyProp bodyProps[] = {
            {"LINE_SPACING", 0x0556, true, false, 0}, {"KERNING", 0x0566, true, true, 0},     {"WORD_SPACING", 0x056B, true, true, 0},
            {"TBOX*WIDTH", 0x0504, true, false, 500}, {"TBOX*HEIGHT", 0x0502, true, false, 500},
            {"TBOX*STATE", 0x0503, false, false, 0},  {"TBOX*SCALING", 0x057F, false, false, 0, true},
            {"TBOX*ANYCHAR", 0x057B, false, false, 0},
        };
        for (const BodyProp &p : bodyProps) {
            if (prop != QLatin1String(p.name))
                continue;
            const auto text = [](float v) { return QString::number(v, 'g', 6); };
            if (get) {
                const Element *holder = path(geo, {0x0500, 0x0550});
                if (p.inRecords)
                    holder = path(holder, {0x0555, 0x0558});
                const Element *e = kid(holder, p.id);
                return ok(p.isFloat ? text(getF32(e, p.def)) : QString::number((getU8(e, quint8(p.def)) != 0) != p.inverted ? 1 : 0));
            }
            if (!set)
                return fail(why::invalidCommand(v));
            QByteArray bytes;
            if (p.isFloat) {
                QString why;
                const auto f = parseFloat(c.args.mid(0, 1), &why); // `KERNING SET a b`: a, for the whole text (RTS§2.1)
                if (!f)
                    return fail(why);
                bytes = f32Bytes({prop.startsWith(QLatin1String("TBOX*")) ? std::max(*f, 0.0f) : *f});
            } else {
                if (c.args.isEmpty())
                    return fail(why::arguments());
                const bool on = c.args.value(0) == QLatin1String("1"); // STATE 2 reads back 0 (RTS§2.1)
                bytes = QByteArray(1, on != p.inverted ? char(1) : char(0));
            }
            const auto store = [&](Element *holder) {
                if (Element *e = holder->child(p.id))
                    e->setPayload(bytes);
                else
                    holder->appendChild(Element::leaf(p.id, bytes));
            };
            Element *body = path(wgeo(), {0x0500, 0x0550});
            if (!body)
                return fail(why::invalidCommand(v));
            if (p.inRecords) {
                std::function<void(Element &)> visit = [&](Element &e) {
                    for (Element &x : e.children) {
                        if (x.id == 0x0558)
                            store(&x);
                        else
                            visit(x);
                    }
                };
                for (const quint16 list : {quint16(0x0555), quint16(0x0552)})
                    if (Element *l = body->child(list))
                        visit(*l);
            } else {
                store(body);
            }
            m_rt.containerChanged(k);
            return ok();
        }
        if (prop == QLatin1String("SPACING_DATA") && get) { // kerning, line, word, a fourth field [?]
            const Element *body = path(geo, {0x0500, 0x0550});
            const Element *rec = path(body, {0x0555, 0x0558});
            const auto text = [](float x) { return QString::number(x, 'g', 6); };
            return ok(QStringLiteral("{  %1   %2   %3   0  }").arg(text(getF32(kid(rec, 0x0566), 0)), text(getF32(kid(body, 0x0556), 0)), text(getF32(kid(rec, 0x056B), 0))));
        }
        // TBOX*SHOW: an editor outline, not stored (RTS§4.1).
        static const Prop classicProps[] = {{"TBOX*SHOW", Prop::Bool, "0"}};
        if (const Prop *p = findProp(classicProps, prop)) {
            if (get)
                return ok(k.get().side.value(QStringLiteral("GEOM*") + prop, QString::fromLatin1(p->def)));
            bool ch = false;
            Reply r = sideProperty(*p, k.mut().side, QStringLiteral("GEOM*") + prop, c, &ch);
            if (ch)
                m_rt.containerChanged(k);
            return r;
        }
        return fail(why::invalidCommand(v));
    }
    if (prop == QLatin1String("OBJECT_TYPE") && get)
        return ok(kind == 12 ? QStringLiteral("GEOM_RECT") : kind == 11 ? QStringLiteral("GEOM_QUAD") : QStringLiteral("GEOM"));
    return fail(why::invalidCommand(v));
}


// The stored instance (0524) of the scene plugin `name` (0690 → 04E0 → 04E0 → 04E1 → 0001 → 04E1).
static Element *sceneFunctionInstance(Scene &s, const QString &name)
{
    Element *list = path(s.root.child(0x0690), {0x04E0, 0x04E0, 0x04E1});
    if (list)
        for (Element &e : list->children)
            if (e.id == 0x0001 && getString(path(&e, {0x04E1, 0x0623})) == name)
                return path(&e, {0x04E1});
    return nullptr;
}

Reply Commands::sceneFunction(Scene &s, const QString &name, ParsedCommand &c, int first)
{
    Element *inst = sceneFunctionInstance(s, name);
    if (!inst)
        return fail(why::atLocation(QStringLiteral("FUNCTION")));
    const QString param = c.steps.mid(first).join(u'*');
    const QString &v = c.verb;
    const PluginClass *cls = catalog().plugin(QStringLiteral("FUNCTION"), name);
    const ParamDescriptor *d = nullptr;
    if (cls)
        for (const ParamDescriptor &x : cls->params)
            if (x.name == param)
                d = &x;
    StoredParam sp;
    for (const StoredParam &x : storedParams(kid(inst, 0x0624)))
        if (x.name == param)
            sp = x;
    if (sp.name.isEmpty() && !d)
        return fail(why::invalidCommand(v));
    const QString type = d ? d->type : typeName(sp.type);
    const bool number = type == QLatin1String("INT") || type == QLatin1String("RADIO") || type == QLatin1String("LIST") || type == QLatin1String("DROPDOWN");
    const bool real = type == QLatin1String("FLOAT") || type == QLatin1String("SLIDER_FLOAT");
    if (type == QLatin1String("PUSHBUTTON")) {
        if (v != QLatin1String("INVOKE"))
            return fail(why::invalidCommand(v));
        sceneFunctionParamChanged(s, name, param, true);
        return ok();
    }
    if (type == QLatin1String("INFO"))
        return fail(why::invalidCommand(v));
    if (v == QLatin1String("GET")) {
        if (real)
            return ok(fmt::shortFloat(getF32(sp.value, float(d ? d->def : 0))));
        if (number)
            return ok(QString::number(qint32(getU32(sp.value))));
        if (type == QLatin1String("BOOL"))
            return ok(QString::number(getU8(sp.value)));
        if (type == QLatin1String("COLOR")) { // as a container function's (DataMaterialTable, PB4J§12)
            const auto col = byteColor(sp.value);
            return ok(fmt::fixedList({col[0], col[1], col[2], col[3]}));
        }
        return ok(getString(sp.value));
    }
    if (v != QLatin1String("SET") || !sp.value)
        return fail(why::invalidCommand(v));
    if (type == QLatin1String("BOOL") && !c.raw.trimmed().isEmpty()) {
        // Only `1` and `true` are true, as a container function's (PB4I§0, PB4K§1 [V]).
        const QString t = c.raw.trimmed();
        const auto f = fmt::number(t);
        setU8(sp.value, t.compare(QLatin1String("true"), Qt::CaseInsensitive) == 0 || (f && *f == 1.0 && t.indexOf(u'.') < 0));
        m_rt.touch(s);
        sceneFunctionParamChanged(s, name, param);
        return ok();
    }
    if (real || number || type == QLatin1String("BOOL")) {
        QString why;
        const auto f = parseFloat(c.args, &why);
        if (!f)
            return fail(why);
        double x = *f;
        if (real) {
            if (d && d->hasRange)
                x = std::clamp(x, d->min, d->max);
            setF32(sp.value, float(x));
        } else if (number) {
            x = std::trunc(x);
            if (type == QLatin1String("DROPDOWN") && (!d || d->options.isEmpty()))
                x = std::max(x, 0.0); // a list the plugin fills (selected_preset [I])
            else if (type != QLatin1String("INT"))
                x = std::clamp(x, 0.0, double(std::max(0, int(d ? d->options.size() : 0) - 1)));
            else if (d && d->hasRange)
                x = std::clamp(x, d->min, d->max);
            setU32(sp.value, quint32(qint32(x)));
        } else {
            setU8(sp.value, x != 0);
        }
    } else if (type == QLatin1String("COLOR") && c.args.size() == 1 && c.args.first().startsWith(QLatin1String("0x"), Qt::CaseInsensitive)) {
        // 0xRRGGBBAA, as a container function's one-argument form (PB4A§2.1; PB4K§1 [V]).
        bool okNum = false;
        const quint32 x = c.args.first().mid(2).toUInt(&okNum, 16);
        if (!okNum)
            return fail(why::internal());
        QByteArray b(4, '\0');
        for (int i = 0; i < 4; ++i)
            b[i] = char((x >> (24 - 8 * i)) & 0xff);
        sp.value->setPayload(b);
    } else if (type == QLatin1String("COLOR")) {
        // `r g b [a]` bytes (PB4J§12, as a container function's multi-argument form).
        QString why;
        const auto col = parseByteColor(c.args, &why);
        if (!col)
            return fail(why);
        QByteArray b(4, '\0');
        for (int i = 0; i < 4; ++i)
            b[i] = char(std::lround((*col)[size_t(i)] * 255.0f));
        sp.value->setPayload(b);
    } else {
        setString(sp.value, c.raw); // raw strings: everything after SET (P§1.5)
    }
    m_rt.touch(s);
    sceneFunctionParamChanged(s, name, param);
    return ok();
}

// A scene plugin's parameter was SET or its button pressed: the instance of the interpreter
// mirror is given the stored value and notified (on_param_changed / on_button), with
// CMND.execute_command answered here as for a container function (functionParamChanged). Its own
// string and integer parameter writes are stored back.
void Commands::sceneFunctionParamChanged(Scene &s, const QString &plugin, const QString &param, bool invoke)
{
    static thread_local int depth = 0;
    if (depth > 6)
        return;
    const bool nested = m_rt.pluginCallbacks > 0;
    SceneMirror *m = nested ? s.mirror.get() : &m_rt.mirror(s);
    if (!m || (nested && !m->hasLive()))
        return;
    render::LiveScene &live = m->live();
    std::function<QString(const QString &)> outer = m_rt.pluginExecute;
    std::function<QImage(const QString &)> outerImage = m_rt.pluginImage;
    m_rt.pluginImage = [this](const QString &reference) { return imageOf(reference); };
    m_rt.pluginExecute = [this](const QString &command) {
        const QString saved = std::exchange(m_rt.pluginError, QString());
        ParsedCommand pc = ParsedCommand::parse(command);
        const Reply r = dispatch(pc);
        const QString error = std::exchange(m_rt.pluginError, saved);
        if (!r.error && !error.isEmpty())
            return QStringLiteral("ERROR <%1 > : %2").arg(command, error);
        return r.wire(command);
    };
    const qint64 sh = s.handle;
    ++depth;
    ++m_rt.pluginCallbacks;
    const QString property = QStringLiteral("FUNCTION*%1*%2").arg(plugin, param);
    QString e;
    bool notified = false;
    if (invoke) {
        notified = live.applySceneProperty(property, QStringLiteral("INVOKE"), QString(), &e);
    } else {
        ParsedCommand get = ParsedCommand::parse(QStringLiteral("%1*%2 GET").arg(loc(sh), property));
        const Reply value = dispatch(get);
        notified = !value.error && live.applySceneProperty(property, QStringLiteral("SET"), value.payload, &e);
    }
    if (notified)
        if (Scene *sc = m_rt.scene(sh))
            if (const pluginhost::InstanceRecord *p = live.scenePlugin(plugin))
                if (Element *inst = sceneFunctionInstance(*sc, plugin)) {
                    const std::vector<pluginhost::ParamInfo> &infos = p->pluginClass().params;
                    for (int i = 0; i < int(infos.size()); ++i) {
                        const pluginhost::ParamInfo &d = infos[size_t(i)];
                        const bool text = d.type == OBC_PARAM_STRING || d.type == OBC_PARAM_TEXT;
                        const bool integer = d.type == OBC_PARAM_INT || d.type == OBC_PARAM_DROPDOWN || d.type == OBC_PARAM_STORED_DROPDOWN;
                        if ((!text && !integer) || !p->present(i))
                            continue;
                        for (const StoredParam &x : storedParams(kid(inst, 0x0624)))
                            if (x.name == d.name && x.value) {
                                if (text && getString(x.value) != p->textAt(i))
                                    setString(x.value, p->textAt(i));
                                else if (integer && qint32(getU32(x.value)) != qint32(std::lround(p->numberAt(i))))
                                    setU32(x.value, quint32(qint32(std::lround(p->numberAt(i)))));
                            }
                    }
                }
    --m_rt.pluginCallbacks;
    m_rt.pluginExecute = outer;
    m_rt.pluginImage = outerImage;
    if (m_rt.pluginCallbacks == 0)
        m_rt.retiredMirrors.clear();
    if (notified && !nested) {
        QStringList cmds;
        cmds.swap(m_rt.pluginCommands);
        for (const QString &c : std::as_const(cmds)) {
            ParsedCommand pc = ParsedCommand::parse(c);
            dispatch(pc);
        }
    }
    --depth;
}

// A scene plugin was added (PC3§11): Presets reads the output aspect at once (1.777778 [V]; OBC:
// 16:9 [I]).
void Commands::scenePluginAdded(Scene &s, const QString &name)
{
    if (name != QLatin1String("Presets"))
        return;
    if (Element *inst = sceneFunctionInstance(s, name))
        for (const StoredParam &x : storedParams(kid(inst, 0x0624)))
            if (x.name == QLatin1String("aspect") && x.value)
                setF32(x.value, float(16.0 / 9.0));
}

} // namespace obc::native
