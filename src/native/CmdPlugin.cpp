// NC§15 (texts) and §16 (plugin parameters): geometry, function and shader
// plugin instances; live or opaque, the parameters are data with the
// catalogue's types and clamps (scene-runtime.md NR§9).
#include "Catalog.h"
#include "ClassicText.h"
#include "Commands.h"
#include "Elements.h"
#include "Format.h"
#include "Model.h"
#include "Props.h"
#include "SceneMirror.h"
#include "V4Text.h"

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

// `ACTIVE SET`: 1, ON and TRUE switch on, anything else off, no error (PL§3.5 [V]).
bool activeArg(const ParsedCommand &c)
{
    const QString a = c.args.value(0);
    return a == QLatin1String("1") || a.compare(QLatin1String("ON"), Qt::CaseInsensitive) == 0 || a.compare(QLatin1String("TRUE"), Qt::CaseInsensitive) == 0;
}

} // namespace

Element *Commands::pluginInstance(Element *c, const QString &slot)
{
    if (slot == QLatin1String("GEOM"))
        return model::geometryPlugin(c);
    if (slot == QLatin1String("SHADER"))
        return path(c, {0x0335, 0x0A80});
    if (slot == QLatin1String("RENDERER_SHADER_PLUGIN"))
        return model::rendererShaderPlugin(c); // the 2027 item of a renderer shader material (SKA§34.4)
    if (slot.startsWith(QLatin1String("FUNCTION*")))
        return model::functionItem(c, slot.mid(9));
    return nullptr;
}

const PluginClass *Commands::pluginClassOf(Element *c, const QString &slot)
{
    Element *inst = pluginInstance(c, slot);
    const QString name = getString(kid(inst, 0x0623));
    const QString kind = slot == QLatin1String("GEOM") ? QStringLiteral("GEOM") : slot == QLatin1String("SHADER") ? QStringLiteral("SHADER")
                       : slot == QLatin1String("RENDERER_SHADER_PLUGIN") ? QStringLiteral("RENDERER_SHADER") : QStringLiteral("FUNCTION");
    return catalog().plugin(kind, name);
}

Reply Commands::plugin(Container &k, const QString &slot, ParsedCommand &c, int first)
{
    const Handle kh0 = k.handle;
    QStringList steps = c.steps.mid(first);
    // `#c*SHADER*DATA*<param>` is the parameter itself (PSH§1.5, PB4G§2.1.3 [V]).
    if (slot == QLatin1String("SHADER") && steps.size() == 2 && steps.first() == QLatin1String("DATA"))
        steps.removeFirst();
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
    // `DATA GET` on a shader: the same list with the strings as they are, an empty one `{}` (PSH§2.5 [V]).
    const bool plainData = prop == QLatin1String("DATA") && get && (slot == QLatin1String("SHADER") || slot == QLatin1String("RENDERER_SHADER_PLUGIN"));
    if (prop == QLatin1String("DATA") && (v == QLatin1String("GET_WITH_ESCAPED_CHARS") || plainData)) {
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
            QString text = getString(val);
            if (type == QLatin1String("CONTAINER") && !text.isEmpty()) {
                // As GET answers it: the handle of the container the stored tree path names (PSH§2.5 [V]).
                Scene *s = m_rt.scene(k.scene);
                if (Container *t = s ? m_rt.resolveRef(*s, &k, text) : nullptr)
                    text = loc(t->handle);
            }
            if (plainData)
                return text.isEmpty() ? QStringLiteral("{}") : text;
            return escaped(text);
        };
        if (cls && !cls->params.isEmpty()) {
            // The flags of a hosted geometry or function class that states them (OBCCallbacks.gui_status:
            // 2DRibbon's panel dependencies, PRB§6; TextBG's, PTX§3.2): `{ value enabled show update }`.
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
            } else if (slot.startsWith(QLatin1String("FUNCTION*")) && m_rt.pluginCallbacks == 0) {
                const pluginhost::ClassRecord *fc = render::pluginHost().findClass(OBC_KIND_CONTAINER_FUNCTION, getString(kid(inst, 0x0623)));
                if (Scene *s = fc && fc->cb.gui_status ? m_rt.scene(k.scene) : nullptr) {
                    SceneMirror &m = m_rt.mirror(*s);
                    render::LiveScene &live = m.live();
                    if (render::LiveNode *n = m.node(k.handle))
                        if (pluginhost::InstanceRecord *f = live.function(*n, slot.mid(9)); f && f->pluginClass().cb.gui_status) {
                            hosted = &f->pluginClass();
                            flags = live.guiStatus(*f);
                        }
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
        // (A renderer shader has no info entry: 58 groups for ParticleSystem, particles.md §5.3 [V].)
        if (storedOf(QStringLiteral("info")) || (cls && slot != QLatin1String("RENDERER_SHADER_PLUGIN")))
            groups << QStringLiteral("{ {} 1}");
        return ok(groups.join(QStringLiteral("  ")) + u' ');
    }
    if (prop == QLatin1String("DYNAMIC_PARAMETER") && v == QLatin1String("GET_WITH_ESCAPED_CHARS")) {
        ParsedCommand d = ParsedCommand::parse(QStringLiteral("BUILT_IN*%1*%2*PARAMETER GET_WITH_ESCAPED_CHARS")
                                                   .arg(slot == QLatin1String("GEOM") ? QStringLiteral("GEOM") : slot == QLatin1String("SHADER") ? QStringLiteral("SHADER")
                                                        : slot == QLatin1String("RENDERER_SHADER_PLUGIN") ? QStringLiteral("RENDERER_SHADER") : QStringLiteral("FUNCTION"),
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
            const bool on = activeArg(c);
            if (!on && getU8(a, 1) != 0 && slot.startsWith(QLatin1String("FUNCTION*"))) {
                const QString name = slot.mid(9);
                if (Scene *s = m_rt.scene(k.scene))
                    s->frozenFunctions.insert({k.handle, name}, std::make_shared<const Element>(*pluginInstance(const_cast<Element *>(&k.get().el), slot)));
                storeFunctionResults(k, name);
            }
            setU8(kid(pluginInstance(&k.mut().el, slot), 0x0621), on);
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
    // A shader's hidden uniforms (kinds 18 … 26, name + type only) are no properties (PSH§2.5 [V]).
    if (!d && slot == QLatin1String("SHADER") && type == QLatin1String("UNKNOWN"))
        return fail(why::invalidCommand(v));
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
    // An IMAGE parameter names an image asset (a uuid, or IMAGE*<path>): the image is fetched before
    // the value is stored, and the scene's reference list gains it (b4b §8: DisplacementMap [V]), so
    // the renderer's copy of the scene holds the image when the instance resolves it (ASST
    // resolve_image) and a save keeps it as a dependency.
    std::optional<codec::AssetId> imageAsset;
    if (type == QLatin1String("IMAGE") && !c.raw.trimmed().isEmpty()) {
        static thread_local bool fetched = false;
        imageAsset = assetIdOf(c.raw.trimmed());
        if (imageAsset && !fetched && !m_rt.assets.value(*imageAsset).item && m_in.assetStore()) {
            ParsedCommand again = c;
            return withAssets({*imageAsset}, [again](Commands &x) mutable {
                fetched = true; // stored as it is when the asset store does not have it
                const Reply r = x.dispatch(again);
                fetched = false;
                return r;
            });
        }
    }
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
    const QByteArray before = wval->payload();
    const bool numeric = type == QLatin1String("FLOAT") || type == QLatin1String("SLIDER_FLOAT") || type == QLatin1String("INT") || type == QLatin1String("RADIO")
                      || type == QLatin1String("BOOL") || type == QLatin1String("LIST");
    // A shader's hidden choice (no descriptor entry: FilterColorBalance Mode, PSH§1.3) from its loaded class.
    const pluginhost::ClassRecord *hiddenClass = !d && slot == QLatin1String("SHADER") ? render::pluginHost().findClass(OBC_KIND_SHADER, getString(kid(inst, 0x0623))) : nullptr;
    const int hiddenIndex = hiddenClass ? hiddenClass->paramIndex(name) : -1;
    if (numeric && c.raw.trimmed().isEmpty() && hiddenIndex >= 0 && type != QLatin1String("BOOL") && type != QLatin1String("FLOAT") && type != QLatin1String("SLIDER_FLOAT")) {
        // An empty SET restores the default here too (FCB-Q3: the rule of the declared parameters [I for a hidden one]).
        setU32(wval, quint32(qint32(hiddenClass->params[size_t(hiddenIndex)].def)));
    } else if (numeric && c.raw.trimmed().isEmpty() && d) {
        // An empty SET of a number, a radio, a list or a flag sets the descriptor default (PC4C§1, PB4K§1 [V]).
        if (type == QLatin1String("FLOAT") || type == QLatin1String("SLIDER_FLOAT"))
            setF32(wval, float(d->def));
        else if (type == QLatin1String("BOOL"))
            setU8(wval, d->def != 0);
        else
            setU32(wval, quint32(qint32(d->def)));
    } else if (type == QLatin1String("BOOL")) {
        // Only `1`, `true` and `on` are true; anything else (2, -1, 1.5, yes, abc, OFF) false, no error
        // (PB4I§0, PC4C§1; ON / TRUE: PSH§2.5 [V]).
        const QString t = c.raw.trimmed();
        const auto f = fmt::number(t);
        setU8(wval, t.compare(QLatin1String("true"), Qt::CaseInsensitive) == 0 || t.compare(QLatin1String("on"), Qt::CaseInsensitive) == 0
                        || (f && *f == 1.0 && t.indexOf(u'.') < 0));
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
            if (!d && (slot == QLatin1String("GEOM") || slot == QLatin1String("SHADER"))) {
                // A hidden choice of a hosted geometry class (2DRibbon GeomType, PRB§1) or shader class
                // (FilterColorBalance Mode, PSH§1.3 [V]): its declared items.
                if (const pluginhost::ClassRecord *pc = render::pluginHost().findClass(slot == QLatin1String("GEOM") ? OBC_KIND_GEOMETRY : OBC_KIND_SHADER, getString(kid(inst, 0x0623))))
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
            if (!target && slot != QLatin1String("SHADER"))
                return fail(why::invalidLocation());
            // A shader keeps a value that names no container as text (GET answers it; it resolves
            // to nothing and a save writes an empty reference, PSH§2.4 [V]).
            setString(wval, target ? m_rt.refOf(&k, *target) : t);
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
    if (imageAsset && m_rt.assets.value(*imageAsset).item)
        if (Scene *s = m_rt.scene(k.scene))
            referenceIndex(*s, *imageAsset);
    m_rt.containerChanged(k);
    // The value parameters of the Control plugins do not re-register a renamed one (PC3§10 [I]).
    static const QStringList values{QStringLiteral("input"),    QStringLiteral("utf8_input"), QStringLiteral("material"), QStringLiteral("time"),
                                    QStringLiteral("key_time"), QStringLiteral("input_texture_position"), QStringLiteral("input_texture_scaling")};
    if (fh && !values.contains(name))
        m_rt.registeredFieldIds.remove(fh);
    const bool changedValue = wval->payload() != before;
    if (slot.startsWith(QLatin1String("FUNCTION*")))
        functionParamChanged(k, slot.section(u'*', 1, 1), name);
    else if (notifyGeometry)
        geometryParamChanged(k, name);
    // VR§4.6: a geometry parameter set to a new value calls the scripts' OnGeometryChanged.
    if (changedValue && slot == QLatin1String("GEOM") && m_rt.scripts)
        if (Container *kk = m_rt.container(kh0))
            m_rt.scripts->geometryChanged(*kk, false);
    return ok();
}

void Commands::shaderSaveValues(Scene &s, Container &k, Element *inst)
{
    const QList<StoredParam> stored = storedParams(kid(inst, 0x0624));
    bool tracking = false;
    for (const StoredParam &p : stored) {
        if (p.type != 16 || !p.value || getString(p.value).isEmpty())
            continue;
        if (m_rt.resolveRef(s, &k, getString(p.value)))
            tracking = true;
        else
            setString(p.value, QString());
    }
    if (!tracking || m_rt.pluginCallbacks > 0)
        return;
    const pluginhost::ClassRecord *pc = render::pluginHost().findClass(OBC_KIND_SHADER, getString(kid(inst, 0x0623)));
    if (!pc || !pc->cb.shade)
        return;
    SceneMirror &m = m_rt.mirror(s);
    render::LiveScene &live = m.live();
    render::LiveNode *n = m.node(k.handle);
    const auto camera = m.camera(s.currentCamera);
    if (!n || !n->shader || !camera)
        return;
    const QHash<QString, double> saved = live.shaderSavedNumbers(*n, *camera);
    for (const StoredParam &p : stored) {
        const auto it = saved.constFind(p.name);
        if (it == saved.cend() || !p.value)
            continue;
        if (p.type == 1 || p.type == 29)
            setF32(p.value, float(*it));
        else if (p.type == 2)
            setU32(p.value, quint32(qint32(std::lround(*it))));
        else if (p.type == 3)
            setU8(p.value, *it != 0);
    }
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

namespace {
// The stored text of a CONTAINER parameter of a hosted class (its tree path), when `param` is one.
std::optional<QString> storedContainerRef(const pluginhost::ClassRecord &cls, Element *inst, const QString &param)
{
    const int i = cls.paramIndex(param);
    if (i < 0 || cls.params[size_t(i)].type != OBC_PARAM_CONTAINER)
        return std::nullopt;
    for (const StoredParam &p : storedParams(kid(inst, 0x0624)))
        if (p.name == param)
            return getString(p.value);
    return std::nullopt;
}
} // namespace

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
        // A CONTAINER parameter reaches the instance as stored (`CONTAINER|T0/<path>`), not as GET's
        // handle: the instance resolves the path, and the value it keeps is stored back unchanged.
        if (const std::optional<QString> ref = storedContainerRef(n->geometry.instance->pluginClass(), model::geometryPlugin(&k.mut().el), param)) {
            notified = live.applyProperty(*n, property, QStringLiteral("SET"), *ref, &e);
        } else {
            ParsedCommand get = ParsedCommand::parse(QStringLiteral("%1*GEOM*%2 GET").arg(loc(kh), param));
            const Reply value = dispatch(get);
            notified = !value.error && live.applyProperty(*n, property, QStringLiteral("SET"), value.payload, &e);
        }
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
// A container function was added by a client (`FUNCTION SET`): a hosted logic-domain class that
// handles scene events gets OBC_EVENT_ADDED once, with CMND.execute_command answered here (ABI 1.21,
// SKA§33, TL§6.1: Toggle builds its sides and directors). Only logic-domain classes: the delivery
// needs the scene's plugin mirror, which a run of additions would otherwise rebuild each time.
void Commands::functionAdded(Container &k, const QString &plugin)
{
    const pluginhost::ClassRecord *pc = render::pluginHost().findClass(OBC_KIND_CONTAINER_FUNCTION, plugin);
    if (!pc || !pc->cb.on_scene_event || !(pc->flags & OBC_CLASS_LOGIC_DOMAIN))
        return;
    functionParamChanged(k, plugin, QString(), false, OBC_EVENT_ADDED);
}

void Commands::functionParamChanged(Container &k, const QString &plugin, const QString &param, bool invoke, int sceneEvent)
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
    if (sceneEvent) {
        notified = live.notifySceneEvent(*n, plugin, uint32_t(sceneEvent));
    } else if (invoke) {
        QString e;
        notified = live.function(*n, plugin) && live.applyProperty(*n, QStringLiteral("FUNCTION*%1*%2").arg(plugin, param), QStringLiteral("INVOKE"), QString(), &e);
    } else if (nested) {
        QString e;
        const pluginhost::InstanceRecord *fi = live.function(*n, plugin);
        if (const std::optional<QString> ref = fi ? storedContainerRef(fi->pluginClass(), pluginInstance(&k.mut().el, QStringLiteral("FUNCTION*") + plugin), param) : std::nullopt) {
            notified = live.applyProperty(*n, QStringLiteral("FUNCTION*%1*%2").arg(plugin, param), QStringLiteral("SET"), *ref, &e);
        } else {
            ParsedCommand get = ParsedCommand::parse(QStringLiteral("%1*FUNCTION*%2*%3 GET").arg(loc(kh), plugin, param));
            const Reply value = dispatch(get);
            notified = !value.error && live.applyProperty(*n, QStringLiteral("FUNCTION*%1*%2").arg(plugin, param), QStringLiteral("SET"), value.payload, &e);
        }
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

// A plugin that is switched off leaves what it wrote (PL§3.5 [V]): the engine's plugins write into the
// scene itself, OBC's into the evaluated copy, so its values are stored in the containers here.
void Commands::storeFunctionResults(Container &k, const QString &plugin)
{
    Scene *s = m_rt.scene(k.scene);
    if (!s)
        return;
    const bool nested = m_rt.pluginCallbacks > 0;
    SceneMirror *m = nested ? s->mirror.get() : &m_rt.mirror(*s);
    if (!m || (nested && !m->hasLive()))
        return;
    const render::LiveNode *owner = m->node(k.handle);
    if (!owner)
        return;
    render::LiveScene &live = m->live();
    if (!nested)
        live.settle(); // the pass as the view ran it
    struct Stored {
        Handle handle;
        render::LiveScene::FunctionResults what;
        render::Vec3d position, rotation, scaling, center;
        int rotationOrder;
        bool active;
        double alpha;
        QString text;
        bool v4Text;
        QStringList params; // "GEOM*size SET 5"
    };
    // Collected first: storing a value refreshes the mirror's nodes.
    QList<Stored> all;
    auto number = [](double v) { return QString::number(float(v), 'g', 9); };
    const auto results = live.functionResults(*owner, plugin);
    for (auto it = results.cbegin(); it != results.cend(); ++it) {
        const render::LiveNode &n = *it.key();
        const Handle h = m->handleOf(&n);
        if (!h)
            continue; // a node the plugin made itself (Cloner)
        Stored r{h, it.value(), n.position, n.rotation, n.scaling, n.center, n.rotationOrder, n.active, n.alpha, n.geometry.text,
                 n.geometry.source == render::LiveGeometry::V4Text, {}};
        if (n.geometry.instance)
            for (const QString &p : std::as_const(it.value().geometryParams))
                if (const int i = n.geometry.instance->pluginClass().paramIndex(p); i >= 0)
                    r.params.append(QStringLiteral("GEOM*%1 SET %2").arg(p, number(n.geometry.instance->numberAt(i))));
        for (const auto &[slot, i] : std::as_const(it.value().pluginParams)) {
            const pluginhost::InstanceRecord *p = slot == QLatin1String("GEOM") ? n.geometry.instance.get() : live.function(n, slot.mid(9));
            if (!p || i < 0 || size_t(i) >= p->pluginClass().params.size())
                continue;
            const pluginhost::ParamInfo &d = p->pluginClass().params[size_t(i)];
            QString value;
            if (d.type == OBC_PARAM_STRING || d.type == OBC_PARAM_TEXT) {
                value = p->textAt(i);
            } else if (d.isColor()) {
                const auto c = p->colorAt(i);
                value = QStringList{number(c[0]), number(c[1]), number(c[2]), number(c[3])}.join(u' ');
            } else if (d.numeric()) {
                value = number(p->numberAt(i));
            } else {
                continue;
            }
            r.params.append(QStringLiteral("%1*%2 SET %3").arg(slot, d.name, value));
        }
        all.append(r);
    }
    auto run = [this](const QString &command) {
        ParsedCommand pc = ParsedCommand::parse(command);
        dispatch(pc);
    };
    for (const Stored &r : std::as_const(all)) {
        Container *t = m_rt.container(r.handle);
        if (!t)
            continue;
        auto vector = [&](int member, const render::Vec3d &v) { transformationSet(*t, member, -1, false, {number(v.x), number(v.y), number(v.z)}); };
        if (r.what.center) // its SET moves the position too: the position follows
            vector(3, r.center);
        if (r.what.position || r.what.center)
            vector(0, r.position);
        if (r.what.rotation)
            vector(1, r.rotation);
        if (r.what.scaling)
            vector(2, r.scaling);
        if (r.what.rotationOrder) {
            setU32(kid(&t->mut().el, 0x034E), quint32(r.rotationOrder));
            m_rt.containerChanged(*t);
        }
        const QString at = loc(r.handle);
        if (r.what.active)
            run(at + QStringLiteral("*ACTIVE SET ") + (r.active ? u'1' : u'0'));
        if (r.what.alpha) {
            if (!path(const_cast<Element *>(&t->get().el), {0x0302, 0x0220}))
                run(at + QStringLiteral("*ALPHA SET ALPHA*ALPHA"));
            run(at + QStringLiteral("*ALPHA*ALPHA SET ") + number(r.alpha * 100));
        }
        if (r.what.text)
            run(at + (r.v4Text ? QStringLiteral("*GEOM*UTF8_TEXT SET ") : QStringLiteral("*GEOM*TEXT SET ")) + r.text);
        for (const QString &p : r.params)
            run(at + u'*' + p);
    }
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
    const QByteArray before = wval->payload();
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
    // VR§4.6: a geometry parameter set to a new value calls the scripts' OnGeometryChanged.
    if (slot == QLatin1String("GEOM") && m_rt.scripts && wval->payload() != before)
        m_rt.scripts->geometryChanged(k, false);
    return true;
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

// `#c*GEOM*EDITOR*FONT_FACE SET <face uuid>` (text.md §2 R2k, S§8.6; TV§14.1): the face
// joins the link list and the text's face list (key 2), and the records [first, end) and the
// editor style name it by its index in that list (key 1); the terminator record then is a
// copy of the last character's. `end` < 0: the whole text — every record and the style. A
// face no record names any more leaves the list, and the indices follow.
// The uuid is the engine's spelling (AssetId::toEngineString: the first three groups
// byte-reversed against the asset server's id); a uuid that names nothing answers
// `Invalid object location.` [V 14.1].
Reply Commands::assignFontFace(Container &k, ParsedCommand &c, int first, int end)
{
    // The face: `<uuid>`, `FONT_FACE*<uuid>`, or the `#f` of a face in use (EDITOR*FONT_FACE GET).
    std::optional<codec::AssetId> id;
    if (const QString a = c.args.value(0); a.startsWith(u'#')) {
        bool okH = false;
        const HandleRef *r = m_rt.ref(handleOf(a, &okH));
        bool okId = false;
        if (okH && r && r->kind == Obj::None && r->slot.startsWith(QLatin1String("FONT*")))
            if (const codec::AssetId parsed = codec::AssetId::parse(r->slot.mid(5), &okId); okId)
                id = parsed;
    } else {
        id = assetIdOf(a);
    }
    if (!id)
        return fail(why::invalidParameter());
    const Handle kh = k.handle;
    return withAssets({*id}, [kh, id, first, end](Commands &cmd) -> Reply {
        Runtime &rt = cmd.rt();
        Container *k = rt.container(kh);
        Scene *s = k ? rt.scene(k->scene) : nullptr;
        const auto e = rt.assets.constFind(*id);
        if (k && s && (e == rt.assets.cend() || !e->item))
            return fail(QStringLiteral("Invalid object location."));
        if (!k || !s || e->item->type != 321)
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
        QList<quint32> faces; // key 2: indices into the link list
        if (const Element *items = kid(tableValue(t, 2), 0x2005))
            for (const Element &i : items->children)
                if (i.id == 0x0004)
                    faces.append(getU32(&i, 0xFFFFFFFF));
        const auto faceOf = [](const Element *r) {
            const Element *v = tableValue(const_cast<Element *>(r), v4text::StyleFace);
            return v && v->payloadSize() >= 2 ? int(quint8(v->payload()[0])) | int(quint8(v->payload()[1])) << 8 : 0;
        };
        Element *recs = v4text::records(t);
        if (end < 0 || faces.isEmpty()) {
            faces = {quint32(ref)};
            v4text::setKey(v4text::editorStyle(t), v4text::StyleFace, u16Bytes(0));
            if (recs)
                for (Element &r : recs->children)
                    if (Element *i = tableValue(&r, v4text::StyleFace))
                        i->setPayload(u16Bytes(0));
        } else {
            int index = int(faces.indexOf(quint32(ref)));
            if (index < 0) {
                faces.append(quint32(ref));
                index = int(faces.size()) - 1;
            }
            v4text::setStyleKeyInRange(t, v4text::StyleFace, u16Bytes(quint16(index)), first, end);
            // The faces still named, in their order; the indices follow.
            QList<int> used;
            QList<Element *> holders{v4text::editorStyle(t)};
            if (recs)
                for (Element &r : recs->children)
                    if (r.id == v4text::Style)
                        holders.append(&r);
            for (const Element *h : std::as_const(holders))
                if (h && !used.contains(faceOf(h)))
                    used.append(faceOf(h));
            std::sort(used.begin(), used.end());
            QList<quint32> kept;
            for (int u : std::as_const(used))
                if (u < faces.size())
                    kept.append(faces[u]);
            if (kept.size() != faces.size()) {
                for (Element *h : std::as_const(holders))
                    if (h && tableValue(h, v4text::StyleFace))
                        tableValue(h, v4text::StyleFace)->setPayload(u16Bytes(quint16(std::max<qsizetype>(0, used.indexOf(faceOf(h))))));
                faces = kept;
            }
        }
        Element list(0x0410);
        list.appendChild(Element::leaf(0x2004, u32Bytes(quint32(faces.size())) + u32Bytes(0)));
        Element items(0x2005);
        for (quint32 f : std::as_const(faces))
            items.appendChild(Element::leaf(0x0004, u32Bytes(f)));
        list.appendChild(std::move(items));
        if (Element *v = tableValue(t, 2)) {
            *v = std::move(list);
        } else {
            Element entry(0x0007);
            entry.appendPayload(u32Bytes(2));
            entry.appendChild(std::move(list));
            t->appendChild(std::move(entry));
        }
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
    // One slot of the text: a change replaces it (text-fix.md §4 [V e_fab]). A shadow font's
    // slot 1 stays (TE§2.1), unless it is the new font: then the shadow follows the text again.
    Element holder(0x0760);
    holder.appendChild(Element::leaf(0x0001, u32Bytes(0) + u32Bytes(quint32(ref))));
    if (Element *cur = body->child(0x0760)) {
        bool shadowSlot = false;
        for (const Element &x : cur->children)
            if (x.id == 0x0001 && x.payloadSize() >= 8 && u32(x.payload().left(4)) != 0 && u32(x.payload().mid(4, 4)) != quint32(ref)) {
                holder.appendChild(x);
                shadowSlot = true;
            }
        *cur = std::move(holder);
        if (!shadowSlot) {
            const ctext::Records recs = ctext::records(body);
            for (Element *rec : QList<Element *>{recs.cursor} + recs.chars)
                if (rec && rec->child(ctext::Entries))
                    setU8(ctext::entryField(rec, 1, ctext::EntryFontSlot), 0);
        }
    } else {
        const int at = body->childIndex(0x0761);
        if (at >= 0 && at + 1 < int(body->children.size()))
            body->insertChild(body->partOfChild(at + 1), std::move(holder));
        else
            body->appendChild(std::move(holder));
        // The first font: the style record's 1844 (second entry) 0 → 1 and 0565 0 → 0x10, and
        // 0552 with (chars + 1) copies of it after 0760 (elements/classic_font_0581.txt).
        if (Element *rec = path(body, {0x0555, 0x0558})) {
            // A new text draws as Geometry with a Texture shadow (TE§3.1).
            setU32(ctext::entryField(rec, 1, ctext::EntryType), 1);
            if (Element *u = ctext::recordField(rec, ctext::Flags))
                u->setPayload(u32Bytes(getU32(u) | ctext::FontAssigned));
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
    // TV§3: the properties of a V4 text also answer under `GEOM*FUSION_TEXT*` (the location
    // ControlText registers) [V for UTF8_TEXT, I for the rest].
    if (kind == 9 && steps.size() > 1 && steps.first() == QLatin1String("FUSION_TEXT")) {
        ParsedCommand direct = c;
        direct.steps.removeAt(first);
        return geometry(k, direct, first);
    }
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
        // V4 text (NC§15): FusionText. specs/render/text-v4.md (TV), measured 2026-12-15 (TV§14.1).
        auto textTable = [](Element *g) { return kid(tableValue(path(g, {0x0500, 0x20F3}), 1), 0x20F4); };
        if (prop == QLatin1String("OBJECT_TYPE") && get)
            return ok(QStringLiteral("FusionText"));
        const bool hasFace = v4text::faceCount(textTable(geo)) > 0;
        // The selection (TV§14.1 C): characters [selBegin, selEnd), cut to the records the
        // text has. A text without a face has none (TF§2 [V]).
        const int characters = std::max(0, v4text::recordCount(textTable(geo)) - 1);
        const v4text::Selection stored = hasFace ? v4text::selection(textTable(geo)) : v4text::Selection{};
        const int selBegin = int(std::min<quint32>(stored.begin, quint32(characters))), selEnd = int(std::min<quint32>(stored.end, quint32(characters)));
        const bool selected = hasFace && selEnd > selBegin;
        // What `EDITOR*FONT_SIZE` / `EDITOR*COLOR` SET with an empty selection leave: the value GET
        // answers, stored nowhere (TV§14.1 C). Gone with the next selection command.
        const QString pendingKey = QStringLiteral("V4TEXT*PENDING*");
        const auto dropPending = [&] {
            for (const char *p : {"EDITOR*FONT_SIZE", "EDITOR*COLOR"})
                if (k.get().side.contains(pendingKey + QLatin1String(p)))
                    k.mut().side.remove(pendingKey + QLatin1String(p));
        };
        if (prop == QLatin1String("UTF8_TEXT")) {
            if (get)
                return ok(getString(tableValue(textTable(geo), 1)));
            if (set) {
                Element *t = textTable(wgeo());
                setString(tableValue(t, 1), c.raw);
                const int want = int(c.raw.toUcs4().size());
                if (v4text::faceCount(t) > 0) {
                    // TV§14.1 C [V]: every character's record anew from the editor style; the
                    // terminator record and the selection stay as they were.
                    v4text::rebuildRecords(t, want);
                } else if (Element *rec = kid(tableValue(t, 8), 0x2003)) {
                    // Without a face (TF§2 [V]): one record per character + 1, the style not copied.
                    Element *list = kid(rec, 0x2005);
                    if (list && !list->children.empty()) {
                        while (int(list->children.size()) < want + 1)
                            list->appendChild(list->children.back());
                        while (int(list->children.size()) > want + 1 && list->children.size() > 1)
                            list->removeChild(int(list->children.size()) - 1);
                        if (Element *n = kid(rec, 0x2004))
                            n->setPayload(u32Bytes(quint32(want + 1)) + u32Bytes(0));
                    }
                }
                if (m_rt.scripts) // VR§4.6 (V4 text: as the classic text [I])
                    m_rt.scripts->geometryChanged(k, true);
                return ok();
            }
        }
        // TV§3.1, §14.1 C [V]: with a face `SET <begin> <end> [<cursor at end>]` (begin > end is
        // swapped, both cut to the length), `ALL` (everything, cursor at the end), `RESET`
        // (nothing, cursor at the start); GET `<begin> <end> <cursor at end>`. Keys 6, 5, 7.
        // Without a face (TF§2 [V]): GET `0 0 1` always, the verbs accepted and ignored.
        if (prop == QLatin1String("EDITOR*SELECT")) {
            if (get)
                return ok(hasFace ? QStringLiteral("%1 %2 %3").arg(stored.begin).arg(stored.end).arg(stored.cursor == stored.end ? 1 : 0) : QStringLiteral("0 0 1"));
            const bool all = v == QLatin1String("ALL"), reset = v == QLatin1String("RESET");
            if (!set && !all && !reset)
                return fail(why::invalidCommand(v));
            v4text::Selection s;
            if (set) {
                if (c.args.size() < 2 || c.args.size() > 3)
                    return hasFace ? fail(why::arguments()) : ok();
                bool okB = false, okE = false;
                const qlonglong b = c.args[0].toLongLong(&okB), e = c.args[1].toLongLong(&okE);
                if (!okB || !okE)
                    return hasFace ? fail(why::arguments()) : ok();
                const qlonglong n = v4text::characterCount(textTable(geo));
                s.begin = quint32(std::clamp(std::min(b, e), 0ll, n));
                s.end = quint32(std::clamp(std::max(b, e), 0ll, n));
                const bool atEnd = c.args.size() < 3 || (c.args[2] != QLatin1String("0") && c.args[2].compare(QLatin1String("false"), Qt::CaseInsensitive) != 0);
                s.cursor = atEnd ? s.end : s.begin;
            } else if (all) {
                s.end = s.cursor = quint32(v4text::characterCount(textTable(geo)));
            }
            if (!hasFace)
                return ok();
            dropPending();
            v4text::setSelection(textTable(wgeo()), s);
            return ok();
        }
        // TV§3.2: the faces in use; the face of the whole text.
        if (prop == QLatin1String("FONT_FACE")) {
            Scene *s = m_rt.scene(k.scene);
            if (v == QLatin1String("LIST"))
                return s ? textFaceList(*s, textTable(geo)) : ok();
            if (set && !c.raw.trimmed().isEmpty())
                return assignFontFace(k, c, 0, -1);
            return fail(set ? why::arguments() : why::invalidCommand(v));
        }
        // The style commands (TV§3.1). Measured with a face (TV§14.1 C): a SET with a selection
        // [b, e) writes the editor style and the records b … e − 1 — letter spacing b … e − 2,
        // the last selected character is left out — and then the terminator record is a copy of
        // the last character's; with an empty selection nothing is stored (FONT_SIZE and COLOR
        // then change what GET answers). GET answers the selection's value, empty when the
        // selected records differ. Without a face (TF§2, RTS§5.4 [V]): the editor style only,
        // letter spacing nothing.
        {
            enum Kind { Size, Color, Modifier, Switch, Number };
            struct StyleProp {
                const char *name;
                quint32 key;
                Kind kind;
                bool spacing = false;
            };
            static const StyleProp styleProps[] = {
                {"EDITOR*FONT_SIZE", v4text::StyleFontSize, Size},
                {"EDITOR*COLOR", v4text::StyleColor, Color},
                {"EDITOR*MODIFIER", v4text::StyleModifier, Modifier},
                {"EDITOR*UNDERLINE", v4text::StyleUnderline, Switch},
                {"EDITOR*UNDERLINE*THICKNESS_REL", v4text::StyleUnderlineThicknessRel, Number},
                {"EDITOR*UNDERLINE*THICKNESS_ABS", v4text::StyleUnderlineThicknessAbs, Number},
                {"EDITOR*UNDERLINE*OFFSET_REL", v4text::StyleUnderlineOffsetRel, Number},
                {"EDITOR*UNDERLINE*OFFSET_ABS", v4text::StyleUnderlineOffsetAbs, Number},
                {"EDITOR*LETTER_SPACING*SCALE", v4text::StyleLetterScale, Number, true},
                {"EDITOR*LETTER_SPACING*EXTEND_REL", v4text::StyleLetterRel, Number, true},
                {"EDITOR*LETTER_SPACING*EXTEND_EM", v4text::StyleLetterRel, Number, true},
                {"EDITOR*LETTER_SPACING*EXTEND_ABS", v4text::StyleLetterAbs, Number, true},
                {"EDITOR*LETTER_SPACING*EXTEND_PX", v4text::StyleLetterAbs, Number, true},
            };
            static const QStringList modifiers{QStringLiteral("NONE"), QStringLiteral("SUBSCRIPT"), QStringLiteral("SUPERSCRIPT")};
            for (const StyleProp &p : styleProps) {
                if (prop != QLatin1String(p.name))
                    continue;
                const auto text = [&](const QByteArray &b) -> QString {
                    switch (p.kind) {
                    case Size: return QString::number(b.size() >= 4 ? u32(b) : 600u);
                    case Color: {
                        std::array<float, 4> col{1, 1, 1, 1};
                        for (int i = 0; i < 4 && b.size() >= 4 * (i + 1); ++i)
                            col[size_t(i)] = f32(b, i);
                        return formatColor(col);
                    }
                    case Modifier: return modifiers.value((b.isEmpty() ? 1 : int(quint8(b[0]))) - 1, QStringLiteral("-1"));
                    case Switch: return QString::number(!b.isEmpty() && b[0] != 0 ? 1 : 0);
                    default: return fmt::shortFloat(b.size() >= 4 ? f32(b, 0) : 0.0f);
                    }
                };
                const auto valueOf = [&](const Element *record) {
                    const Element *e = tableValue(const_cast<Element *>(record), p.key);
                    return e ? e->payload() : v4text::freshStyleValue(p.key);
                };
                // The records a SET writes and a GET reads.
                const int first = selBegin, end = p.spacing ? selEnd - 1 : selEnd;
                const QString pending = pendingKey + QLatin1String(p.name);
                if (get) {
                    const Element *t = textTable(geo);
                    if (!selected || end <= first) {
                        if (const auto it = k.get().side.constFind(pending); it != k.get().side.cend())
                            return ok(*it);
                        return ok(text(valueOf(v4text::editorStyle(t))));
                    }
                    const QByteArray one = valueOf(v4text::record(t, first));
                    for (int i = first + 1; i < end; ++i)
                        if (valueOf(v4text::record(t, i)) != one)
                            return ok(); // the selection is not uniform
                    return ok(text(one));
                }
                if (!set)
                    return fail(why::invalidCommand(v));
                QByteArray bytes;
                QString why;
                switch (p.kind) {
                case Size: {
                    // An integer, truncated; a negative size is 0 (TV§14.1 A).
                    const auto f = parseFloat(c.args, &why);
                    if (!f)
                        return fail(why);
                    bytes = u32Bytes(quint32(std::clamp(double(*f), 0.0, 4294967295.0)));
                    break;
                }
                case Color: {
                    const auto col = parseColor(c.args, &why);
                    if (!col)
                        return fail(why);
                    bytes = f32Bytes({(*col)[0], (*col)[1], (*col)[2], (*col)[3]});
                    break;
                }
                case Modifier: {
                    if (c.args.size() != 1)
                        return fail(why::arguments());
                    const int n = int(modifiers.indexOf(c.args[0]));
                    if (n < 0)
                        return fail(QStringLiteral("provided arguments invalid"));
                    bytes = QByteArray(1, char(n + 1));
                    break;
                }
                case Switch: {
                    static const Prop flag{"", Prop::Bool, "0"};
                    const auto value = parseValue(flag, c, &why);
                    if (!value)
                        return fail(why);
                    bytes = QByteArray(1, char(value->toLongLong() != 0));
                    break;
                }
                default: {
                    const auto f = parseFloat(c.args, &why);
                    if (!f)
                        return fail(why);
                    // A negative letter spacing term becomes 0 (TV§14.1 A).
                    bytes = f32Bytes({p.spacing ? std::max(*f, 0.0f) : *f});
                    break;
                }
                }
                if (!hasFace) {
                    if (p.spacing)
                        return ok(); // RTS§5.4 [V]: stores nothing
                    Element *t = textTable(wgeo());
                    // TF§2 [V]: the editor style only; a text whose records already carry values
                    // of their own (read from a file) is written through [OBC rule].
                    if (!v4text::recordsAreFresh(t))
                        v4text::setStyleKeyEverywhere(t, p.key, bytes);
                    else
                        v4text::setKey(v4text::editorStyle(t), p.key, bytes);
                    return ok();
                }
                if (!selected) {
                    if (p.kind == Size || p.kind == Color) {
                        k.mut().side.insert(pending, text(bytes));
                        m_rt.containerChanged(k);
                    }
                    return ok();
                }
                v4text::setStyleKeyInRange(textTable(wgeo()), p.key, bytes, first, end);
                return ok();
            }
        }
        // `CHAR*…` (TV§14.1 A [V]): the properties of one record, by its index. Measured forms:
        // `CHAR*SIZE GET` (the number of records), `CHAR*COLOR / FONT_FACE / UNDERLINE /
        // UNDERLINE*THICKNESS_REL GET <index>`, `CHAR*TERMINATOR_PROPERTY UPDATE`. The other
        // properties answered the arguments error to `GET <index>`; their form is not known.
        if (steps.size() > 1 && steps.first() == QLatin1String("CHAR")) {
            const QString sub = steps.mid(1).join(u'*');
            const Element *t = textTable(geo);
            if (sub == QLatin1String("SIZE"))
                return get ? ok(QString::number(v4text::recordCount(t))) : fail(why::invalidCommand(v));
            if (sub == QLatin1String("TERMINATOR_PROPERTY")) {
                if (v != QLatin1String("UPDATE"))
                    return fail(why::invalidCommand(v));
                if (v4text::recordCount(t) > 1)
                    v4text::copyTerminator(textTable(wgeo())); // TV§2.2 [D]
                return ok();
            }
            static const QStringList known{QStringLiteral("COLOR"),
                                           QStringLiteral("FONT_FACE"),
                                           QStringLiteral("FONT_SIZE"),
                                           QStringLiteral("MODIFIER"),
                                           QStringLiteral("LETTER_SPACING*SCALE"),
                                           QStringLiteral("LETTER_SPACING*EXTEND_REL"),
                                           QStringLiteral("LETTER_SPACING*EXTEND_ABS"),
                                           QStringLiteral("LETTER_SPACING*EXTEND_EM"),
                                           QStringLiteral("LETTER_SPACING*EXTEND_PX"),
                                           QStringLiteral("UNDERLINE"),
                                           QStringLiteral("UNDERLINE*THICKNESS_REL"),
                                           QStringLiteral("UNDERLINE*THICKNESS_ABS"),
                                           QStringLiteral("UNDERLINE*OFFSET_REL"),
                                           QStringLiteral("UNDERLINE*OFFSET_ABS")};
            if (!known.contains(sub) || (!get && !set))
                return fail(why::invalidCommand(v));
            static const QStringList measured{QStringLiteral("COLOR"), QStringLiteral("FONT_FACE"), QStringLiteral("UNDERLINE"),
                                              QStringLiteral("UNDERLINE*THICKNESS_REL")};
            bool okIndex = false;
            const int index = c.args.value(0).toInt(&okIndex);
            if (!get || !measured.contains(sub) || c.args.size() != 1 || !okIndex)
                return fail(why::arguments());
            const Element *r = v4text::record(t, index);
            if (!r)
                return fail(QStringLiteral("provided arguments invalid")); // [I]: an index past the records
            if (sub == QLatin1String("COLOR"))
                return ok(formatColor(getVec(tableValue(const_cast<Element *>(r), v4text::StyleColor), 4, {1, 1, 1, 1})));
            if (sub == QLatin1String("UNDERLINE"))
                return ok(QString::number(getU8(tableValue(const_cast<Element *>(r), v4text::StyleUnderline), 0) != 0 ? 1 : 0));
            if (sub == QLatin1String("UNDERLINE*THICKNESS_REL"))
                return ok(fmt::shortFloat(getF32(tableValue(const_cast<Element *>(r), v4text::StyleUnderlineThicknessRel), 0.08f)));
            // FONT_FACE: the `#f` of the record's face.
            Scene *s = m_rt.scene(k.scene);
            const Element *faceEl = tableValue(const_cast<Element *>(r), v4text::StyleFace);
            const int face = faceEl && faceEl->payloadSize() >= 2 ? int(quint8(faceEl->payload()[0])) | int(quint8(faceEl->payload()[1])) << 8 : 0;
            const Element *items = kid(tableValue(const_cast<Element *>(t), 2), 0x2005);
            int at = 0;
            if (s && items)
                for (const Element &i : items->children)
                    if (i.id == 0x0004 && at++ == face) {
                        const quint32 ref = getU32(&i, 0xFFFFFFFF);
                        if (ref < quint32(s->references.size()))
                            return ok(loc(fontHandle(*s, s->references[int(ref)])));
                    }
            return ok();
        }
        // `TEXT_BOX*SIZE` (RTS§5.2 [V]): both sizes; GET `<width> <height>`.
        if (prop == QLatin1String("TEXT_BOX*SIZE")) {
            if (get)
                return ok(fmt::shortFloat(getF32(tableValue(textTable(geo), v4text::KeyBoxWidth), 0)) + u' '
                          + fmt::shortFloat(getF32(tableValue(textTable(geo), v4text::KeyBoxHeight), 0)));
            if (set) {
                if (c.args.size() != 2)
                    return fail(why::arguments());
                QString why;
                const auto w = parseFloat({c.args[0]}, &why), h = parseFloat({c.args[1]}, &why);
                if (!w || !h)
                    return fail(why);
                Element *t = textTable(wgeo());
                v4text::setKey(t, v4text::KeyBoxWidth, f32Bytes({float(*w)}));
                v4text::setKey(t, v4text::KeyBoxHeight, f32Bytes({float(*h)}));
                return ok();
            }
        }
        // Font effects (TV§8, §14.1 A and H [V]): `FONT_EFFECT*/<face index>*BOLD | SCALE | SHEAR |
        // OFFSET`, GET `<face index>` → `<x> <y>`, SET `<x> <y> <face index>`. The form without
        // the `/` is `invalid command`; a face the text does not have `internal error`. The
        // first SET writes keys 0x5201 and 0x5202. [I]: the argument names the face when it is
        // given, else the path does.
        if (steps.value(0) == QLatin1String("FONT_EFFECT")) {
            static const char *const names[] = {"BOLD", "SCALE", "SHEAR", "OFFSET"};
            // The places of x and y among the eight stored floats (bold x, bold y, scale x,
            // shear x, shear y, scale y, offset x, offset y).
            static const int places[][2] = {{0, 1}, {2, 5}, {3, 4}, {6, 7}};
            int which = -1;
            for (int i = 0; i < 4; ++i)
                if (steps.value(2) == QLatin1String(names[i]))
                    which = i;
            bool okIndex = false;
            int face = steps.value(1).startsWith(u'/') ? steps.value(1).mid(1).toInt(&okIndex) : -1;
            if (steps.size() != 3 || which < 0 || !okIndex || (!get && !set))
                return fail(why::invalidCommand(v));
            const qsizetype numbers = set ? 2 : 0;
            if (c.args.size() != numbers && c.args.size() != numbers + 1)
                return fail(why::arguments());
            if (c.args.size() == numbers + 1) {
                face = c.args.last().toInt(&okIndex);
                if (!okIndex)
                    return fail(why::arguments());
            }
            if (face < 0 || face >= v4text::faceCount(textTable(geo)))
                return fail(why::internal());
            v4text::FontEffect fx = v4text::fontEffect(textTable(geo), face);
            if (get)
                return ok(fmt::shortFloat(fx.v[places[which][0]]) + u' ' + fmt::shortFloat(fx.v[places[which][1]]));
            QString why;
            const auto f = parseFloats(c.args.mid(0, 2), 2, &why);
            if (!f)
                return fail(why);
            fx.v[places[which][0]] = (*f)[0];
            fx.v[places[which][1]] = (*f)[1];
            v4text::setFontEffect(textTable(wgeo()), face, fx);
            return ok();
        }
        // Variable fonts (TV§8, §14.1 A [V]): the two lists of a text whose faces have no
        // variation axes are empty. OBC reads no axes, so they are empty for every text.
        if ((prop == QLatin1String("VARIABLE*AXES") || prop == QLatin1String("VARIABLE*COORDINATES")) && v == QLatin1String("LIST"))
            return ok();
        // The text's own extrusion (TV§2.1, §14.1 A [V]; keys 0x3101–0x3107, nothing on the
        // container). ACTIVE 1 writes DEPTH 10, SHADING_ANGLE 30, BCLOSENESS 2 (BSIZE 0, TYPE1,
        // BACKFACE 1); ACTIVE 0 writes them all back to 0 and BACKFACE to 1. The other
        // properties are `invalid sublocation` until ACTIVE is 1.
        if (prop.startsWith(QLatin1String("RENDERING*GEOMETRY*EXTRUSION*"))) {
            const QString sub = steps.mid(3).join(u'*');
            const bool active = getU8(tableValue(textTable(geo), 0x3101), 0) != 0;
            // 0x3107 exists in the 5.3.0 schema only (TV§2.1): a text of the older one answers the
            // fresh value and keeps its 49 keys, until BACKFACE itself is SET.
            const auto backface = [&](Element *t, bool on, bool force) {
                if (tableValue(t, 0x3107) || force) {
                    v4text::setKey(t, 0x3107, QByteArray(1, char(on)));
                    if (Element *schema = tableValue(t, v4text::SchemaKey); schema && getU32(schema) == v4text::Schema512)
                        schema->setPayload(u32Bytes(v4text::Schema530));
                }
            };
            if (sub == QLatin1String("ACTIVE")) {
                if (get)
                    return ok(active ? QStringLiteral("1") : QStringLiteral("0"));
                if (!set)
                    return fail(why::invalidCommand(v));
                static const Prop flag{"", Prop::Bool, "0"};
                QString why;
                const auto value = parseValue(flag, c, &why);
                if (!value)
                    return fail(why);
                const bool on = value->toLongLong() != 0;
                if (on == active)
                    return ok();
                Element *t = textTable(wgeo());
                v4text::setKey(t, 0x3101, QByteArray(1, char(on)));
                v4text::setKey(t, 0x3102, f32Bytes({on ? 10.0f : 0.0f}));
                v4text::setKey(t, 0x3103, f32Bytes({on ? 30.0f : 0.0f}));
                v4text::setKey(t, 0x3106, f32Bytes({on ? 2.0f : 0.0f}));
                v4text::setKey(t, 0x3104, QByteArray(1, char(0)));
                v4text::setKey(t, 0x3105, f32Bytes({0.0f}));
                backface(t, true, false);
                return ok();
            }
            struct Ex {
                const char *name;
                quint32 key;
            };
            static const Ex numbers[] = {{"DEPTH", 0x3102}, {"SHADING_ANGLE", 0x3103}, {"BCLOSENESS", 0x3106}, {"BSIZE", 0x3105}};
            const bool type = sub == QLatin1String("BTYPE"), back = sub == QLatin1String("BACKFACE");
            const Ex *number = nullptr;
            for (const Ex &x : numbers)
                if (sub == QLatin1String(x.name))
                    number = &x;
            if ((!number && !type && !back) || !active)
                return fail(QStringLiteral("invalid sublocation"));
            if (!get && !set)
                return fail(why::invalidCommand(v));
            const Element *t = textTable(geo);
            if (number) {
                if (get)
                    return ok(fmt::shortFloat(getF32(tableValue(const_cast<Element *>(t), number->key), 0)));
                QString why;
                const auto f = parseFloat(c.args, &why);
                if (!f)
                    return fail(why);
                v4text::setKey(textTable(wgeo()), number->key, f32Bytes({*f}));
                return ok();
            }
            if (type) { // TYPE1 … TYPE9, stored as n − 1
                if (get)
                    return ok(QStringLiteral("TYPE%1").arg(int(getU8(tableValue(const_cast<Element *>(t), 0x3104), 0)) + 1));
                bool okN = false;
                const int n = c.args.value(0).startsWith(QLatin1String("TYPE")) ? c.args.value(0).mid(4).toInt(&okN) : 0;
                if (c.args.size() != 1)
                    return fail(why::arguments());
                if (!okN || n < 1 || n > 9)
                    return fail(QStringLiteral("provided arguments invalid"));
                v4text::setKey(textTable(wgeo()), 0x3104, QByteArray(1, char(n - 1)));
                return ok();
            }
            if (get)
                return ok(QString::number(getU8(tableValue(const_cast<Element *>(t), 0x3107), 1) != 0 ? 1 : 0));
            static const Prop flag{"", Prop::Bool, "1"};
            QString why;
            const auto value = parseValue(flag, c, &why);
            if (!value)
                return fail(why);
            backface(textTable(wgeo()), value->toLongLong() != 0, true);
            return ok();
        }
        // Orientation (TV§14.1 A [V]): a text keeps, per orientation, its direction (the script
        // direction of a horizontal text, the column progression of a vertical one) and an
        // alignment pair. Keys 0x2001–0x2004 hold the values of the active orientation; the
        // other orientation's are remembered beside the table (not stored in a file: fresh
        // after a load), answered by GET, changed by SET, and written by the next LAYOUT SET.
        // Fresh: horizontal LEFT_TO_RIGHT, LEFT / TOP; vertical RIGHT_TO_LEFT, RIGHT / TOP.
        {
            const bool vertical = getU8(tableValue(textTable(geo), 0x2001), 1) == 3;
            enum Slot { Direction, Horizontal, Vertical };
            const auto memoryKey = [](bool ofVertical, Slot slot) {
                return QStringLiteral("V4TEXT*LAYOUT*%1*%2").arg(ofVertical ? u'V' : u'H').arg(int(slot));
            };
            const auto fresh = [](bool ofVertical, Slot slot) { return slot == Direction ? (ofVertical ? 2 : 1) : slot == Horizontal ? (ofVertical ? 3 : 1) : 1; };
            const auto stored = [&](bool ofVertical, Slot slot) -> int {
                const Element *t = textTable(geo);
                if (ofVertical == vertical) {
                    if (slot == Direction)
                        return getU8(tableValue(const_cast<Element *>(t), ofVertical ? 0x2002u : 0x2001u), quint8(fresh(ofVertical, slot))) == 2 ? 2 : 1;
                    return getU8(tableValue(const_cast<Element *>(t), slot == Horizontal ? 0x2003u : 0x2004u), 1);
                }
                const auto it = k.get().side.constFind(memoryKey(ofVertical, slot));
                return it != k.get().side.cend() ? it->toInt() : fresh(ofVertical, slot);
            };
            const auto store = [&](bool ofVertical, Slot slot, int value) {
                if (ofVertical == vertical) {
                    const quint32 key = slot == Direction ? (ofVertical ? 0x2002u : 0x2001u) : slot == Horizontal ? 0x2003u : 0x2004u;
                    v4text::setKey(textTable(wgeo()), key, QByteArray(1, char(value)));
                } else {
                    k.mut().side.insert(memoryKey(ofVertical, slot), QString::number(value));
                    m_rt.containerChanged(k);
                }
            };
            struct Oriented {
                const char *name;
                bool ofVertical;
                Slot slot;
                const char *words;
            };
            static const Oriented oriented[] = {
                {"LAYOUT*HORIZONTAL*ALIGNMENT*HORIZONTAL", false, Horizontal, "LEFT CENTER RIGHT"},
                {"LAYOUT*HORIZONTAL*ALIGNMENT*VERTICAL", false, Vertical, "TOP MIDDLE BOTTOM"},
                {"LAYOUT*VERTICAL*ALIGNMENT*HORIZONTAL", true, Horizontal, "LEFT CENTER RIGHT"},
                {"LAYOUT*VERTICAL*ALIGNMENT*VERTICAL", true, Vertical, "TOP MIDDLE BOTTOM"},
                {"LAYOUT*HORIZONTAL*SCRIPT_DIRECTION", false, Direction, "LEFT_TO_RIGHT RIGHT_TO_LEFT"},
                {"LAYOUT*VERTICAL*COLUMN_PROGRESSION", true, Direction, "LEFT_TO_RIGHT RIGHT_TO_LEFT"},
            };
            for (const Oriented &o : oriented) {
                if (prop != QLatin1String(o.name))
                    continue;
                const QStringList words = QString::fromLatin1(o.words).split(u' ');
                if (get)
                    return ok(words.value(stored(o.ofVertical, o.slot) - 1, QStringLiteral("-1")));
                if (!set)
                    return fail(why::invalidCommand(v));
                if (c.args.size() != 1)
                    return fail(why::arguments());
                const int n = int(words.indexOf(c.args[0]));
                if (n < 0)
                    return fail(QStringLiteral("provided arguments invalid"));
                store(o.ofVertical, o.slot, n + 1);
                return ok();
            }
            if (prop == QLatin1String("LAYOUT")) {
                if (get)
                    return ok(vertical ? QStringLiteral("VERTICAL") : QStringLiteral("HORIZONTAL"));
                if (set) {
                    const QString a = c.args.value(0);
                    if (c.args.size() != 1 || (a != QLatin1String("HORIZONTAL") && a != QLatin1String("VERTICAL")))
                        return fail(QStringLiteral("provided arguments invalid"));
                    const bool to = a == QLatin1String("VERTICAL");
                    if (to == vertical)
                        return ok(); // the orientation the text has: nothing changes
                    const int direction = stored(to, Direction), h = stored(to, Horizontal), vAlign = stored(to, Vertical);
                    const int oldDirection = stored(vertical, Direction), oldH = stored(vertical, Horizontal), oldV = stored(vertical, Vertical);
                    ContainerData &w = k.mut();
                    w.side.insert(memoryKey(vertical, Direction), QString::number(oldDirection));
                    w.side.insert(memoryKey(vertical, Horizontal), QString::number(oldH));
                    w.side.insert(memoryKey(vertical, Vertical), QString::number(oldV));
                    for (const Slot slot : {Direction, Horizontal, Vertical})
                        w.side.remove(memoryKey(to, slot));
                    Element *t = textTable(wgeo());
                    v4text::setKey(t, 0x2001, QByteArray(1, char(to ? 3 : direction)));
                    v4text::setKey(t, 0x2002, QByteArray(1, char(to ? direction : 3)));
                    v4text::setKey(t, 0x2003, QByteArray(1, char(h)));
                    v4text::setKey(t, 0x2004, QByteArray(1, char(vAlign)));
                    return ok();
                }
            }
        }
        // Stored V4 property keys of 20F4 (TV§2.1): GET reads, SET writes the key.
        struct V4Key {
            const char *name;
            quint32 key;
            const char *names; // u8 enum first..n ("-": no word for that number); null: f32
            float def = 0;     // f32: the value of a missing key; enum: its number
            int first = 1;     // enum: the number of the first word
            bool notNegative = false; // f32: a negative value becomes 0 (TV§14.1 A)
        };
        static const V4Key v4Keys[] = {
            {"WRAPPING*MODE", 0x1101, "NONE WORD SPACE ANY", 1},
            // RTS§5.2 [V]: NONE 1, ALIGNMENT 2, FIRST_LINE 3 (fresh).
            {"TEXT_BOX*ADJUSTMENT", 0x1003, "NONE ALIGNMENT FIRST_LINE", 3},
            // TV§2.1 [V 14.1]: TYPOGRAPHIC 0 (fresh), GEOMETRIC 1, TEXT_BOX 2.
            {"RENDERING*BOUNDING_BOX*TYPE", 0x3002, "TYPOGRAPHIC GEOMETRIC TEXT_BOX", 0, 0},
            // RTS§5.2 [V]: GLYPH 1, SPACE 2, TAB_STOP 3 (fresh); the width 240 (TV§5.7), negative kept.
            {"WHITESPACE*TAB_MODE", 0x1301, "GLYPH SPACE TAB_STOP", 3},
            {"WHITESPACE*TAB_STOP_WIDTH", 0x1302, nullptr, 240},
            {"TEXT_BOX*WIDTH", 0x1001, nullptr},
            {"TEXT_BOX*HEIGHT", 0x1002, nullptr},
            // RTS§5.2: EM and PX are aliases of REL and ABS.
            {"LINE_HEIGHT*SCALE", 0x4001, nullptr, 1, 1, true},
            {"LINE_HEIGHT*EXTEND_REL", 0x4002, nullptr, 0, 1, true},
            {"LINE_HEIGHT*EXTEND_EM", 0x4002, nullptr, 0, 1, true},
            {"LINE_HEIGHT*EXTEND_ABS", 0x4003, nullptr, 0, 1, true},
            {"LINE_HEIGHT*EXTEND_PX", 0x4003, nullptr, 0, 1, true},
            // TV§2.1 [V 14.1]: the Sharp (Razor) properties, the texture coordinate mode, the underline of the text.
            {"RENDERING*RAZOR*COLOR_BLENDING", 0x3202, "FONT_COLOR MULTIPLY TEXT_COLOR", 0, 0},
            {"RENDERING*RAZOR*OFFSCREEN*LOD", 0x3204, nullptr, 4},
            {"RENDERING*RAZOR*OFFSCREEN*BLUR", 0x3205, nullptr, 0},
            {"TEXGEN*MODE", 0x3301, "OFF CUBIC", 0, 0},
            {"UNDERLINE*SKIP_MODE", 0x5001, "NONE LEAD_TRAIL_SPACES ALL_SPACES", 2},
            {"UNDERLINE*POSITIONING", 0x5002, "DESCENDER - - BASELINE HALF_DESCENDER", 5},
            {"UNDERLINE*SPLIT", 0x5003, "JOIN SPLIT", 1}, // [I key, D numbers]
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
                    v4text::setKey(textTable(wgeo()), x.key, f32Bytes({x.notNegative ? std::max(*f, 0.0f) : *f}));
                    return ok();
                }
                break;
            }
            const QStringList names = QString::fromLatin1(x.names).split(u' ');
            if (get) {
                const QString word = names.value(int(getU8(e, quint8(x.def))) - x.first, QStringLiteral("-1"));
                return ok(word == QLatin1String("-") ? QStringLiteral("-1") : word);
            }
            if (set) {
                if (c.args.size() != 1)
                    return fail(why::arguments());
                const int n = c.args[0] == QLatin1String("-") ? -1 : int(names.indexOf(c.args[0]));
                if (n < 0)
                    return fail(QStringLiteral("provided arguments invalid"));
                v4text::setKey(textTable(wgeo()), x.key, QByteArray(1, char(n + x.first)));
                return ok();
            }
            break;
        }
        // Switches (u8) and vectors of three floats (TV§2.1 [V 14.1]).
        {
            struct Flag {
                const char *name;
                quint32 key;
                quint8 def;
            };
            static const Flag flags[] = {{"RENDERING*RAZOR*FONT_COLOR", 0x3201, 1}, {"RENDERING*RAZOR*OFFSCREEN*ENABLE", 0x3203, 0}};
            for (const Flag &x : flags) {
                if (prop != QLatin1String(x.name))
                    continue;
                if (get)
                    return ok(QString::number(getU8(tableValue(textTable(geo), x.key), x.def) != 0 ? 1 : 0));
                if (set) {
                    static const Prop flag{"", Prop::Bool, "0"};
                    QString why;
                    const auto value = parseValue(flag, c, &why);
                    if (!value)
                        return fail(why);
                    v4text::setKey(textTable(wgeo()), x.key, QByteArray(1, char(value->toLongLong() != 0)));
                    return ok();
                }
            }
            struct Vec {
                const char *name;
                quint32 key;
                float def;
            };
            static const Vec vectors[] = {{"TEXGEN*CUBIC*SCALING", 0x3302, 1}, {"TEXGEN*CUBIC*TRANSLATION", 0x3303, 0}, {"TEXGEN*CUBIC*ROTATION", 0x3304, 0}};
            for (const Vec &x : vectors) {
                if (prop != QLatin1String(x.name))
                    continue;
                const Element *e = tableValue(textTable(geo), x.key);
                if (get)
                    return ok(QStringLiteral("%1 %2 %3").arg(fmt::shortFloat(getF32(e, x.def, 0)), fmt::shortFloat(getF32(e, x.def, 1)), fmt::shortFloat(getF32(e, x.def, 2))));
                if (set) {
                    QString why;
                    const auto f = parseFloats(c.args, 3, &why);
                    if (!f)
                        return fail(why);
                    v4text::setKey(textTable(wgeo()), x.key, f32Bytes({(*f)[0], (*f)[1], (*f)[2]}));
                    return ok();
                }
            }
        }
        // Automatic font size (RTS§5.2 [V], TV§5.6): ACTIVE a switch (u8), MIN_SIZE and MAX_SIZE
        // integers × 10 like the font size. They hold each other (TV§14.1 A): a maximum below
        // the minimum becomes the minimum, a minimum above the maximum becomes the maximum;
        // the minimum takes 0 and negative numbers.
        {
            static const Prop autoSize[] = {
                {"AUTO_FONT_SIZE*ACTIVE", Prop::Bool, "0"},
                {"AUTO_FONT_SIZE*MIN_SIZE", Prop::Int, "100"},
                {"AUTO_FONT_SIZE*MAX_SIZE", Prop::Int, "600"},
            };
            if (const Prop *p = findProp(autoSize, prop)) {
                const bool flag = p->kind == Prop::Bool;
                const bool isMin = prop.endsWith(QLatin1String("MIN_SIZE"));
                const quint32 key = flag ? 0x1201u : isMin ? 0x1202u : 0x1203u;
                const Element *e = tableValue(textTable(geo), key);
                const auto size = [&](quint32 sizeKey) { return qint32(getU32(tableValue(textTable(geo), sizeKey), sizeKey == 0x1202 ? 100 : 600)); };
                if (get)
                    return ok(flag ? QString::number(quint32(getU8(e, 0) != 0)) : QString::number(size(key)));
                if (set) {
                    QString why;
                    const auto value = parseValue(*p, c, &why);
                    if (!value)
                        return fail(why);
                    qlonglong n = std::clamp<qlonglong>(value->toLongLong(), -2147483647ll, 2147483647ll);
                    if (!flag)
                        n = isMin ? std::min<qlonglong>(n, size(0x1203)) : std::max<qlonglong>(n, size(0x1202));
                    v4text::setKey(textTable(wgeo()), key, flag ? QByteArray(1, char(n != 0)) : u32Bytes(quint32(qint32(n))));
                    return ok();
                }
            }
        }
        if (prop == QLatin1String("RENDERING*METHOD")) {
            if (get)
                return ok(getU8(tableValue(textTable(geo), 0x3001), 1) == 0 ? QStringLiteral("GEOMETRY") : QStringLiteral("RAZOR"));
            if (set) {
                const QString a = c.args.value(0);
                if (c.args.size() != 1 || (a != QLatin1String("RAZOR") && a != QLatin1String("GEOMETRY")))
                    return fail(QStringLiteral("provided arguments invalid"));
                v4text::setKey(textTable(wgeo()), 0x3001, QByteArray(1, char(a == QLatin1String("RAZOR") ? 1 : 0)));
                return ok();
            }
        }
        if (prop == QLatin1String("EDITOR*FONT_FACE")) {
            if (get) {
                // The face of the selection as `#f` like a classic FONT (MA-1); empty when the
                // selected records name several faces. Without a selection: the editor style's.
                Scene *s = m_rt.scene(k.scene);
                const Element *t = textTable(geo);
                const auto faceOf = [](const Element *r) {
                    const Element *e = tableValue(const_cast<Element *>(r), v4text::StyleFace);
                    return e && e->payloadSize() >= 2 ? int(quint8(e->payload()[0])) | int(quint8(e->payload()[1])) << 8 : 0;
                };
                int face = faceOf(v4text::editorStyle(t));
                if (selected) {
                    face = faceOf(v4text::record(t, selBegin));
                    for (int i = selBegin + 1; i < selEnd; ++i)
                        if (faceOf(v4text::record(t, i)) != face)
                            return ok();
                }
                const Element *items = kid(tableValue(const_cast<Element *>(t), 2), 0x2005);
                int at = 0;
                if (s && items)
                    for (const Element &i : items->children)
                        if (i.id == 0x0004 && at++ == face) {
                            const quint32 ref = getU32(&i, 0xFFFFFFFF);
                            if (ref < quint32(s->references.size()))
                                return ok(loc(fontHandle(*s, s->references[int(ref)])));
                        }
                return ok();
            }
            if (set && !c.raw.trimmed().isEmpty()) {
                // The face of the selection [V with SELECT ALL]; with an empty selection the
                // whole text takes it [OBC rule: so a text gets its first face, R2k [V]].
                if (selected)
                    return assignFontFace(k, c, selBegin, selEnd);
                return assignFontFace(k, c, 0, -1);
            }
            return fail(set ? why::arguments() : why::invalidCommand(v));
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
                // 0552 holds one record per character + 1 (text-fix.md §4); new characters take the
                // cursor record's values (TE§1.2).
                ctext::resizeRecords(body, int(c.raw.toUcs4().size()));
                if (m_rt.scripts) // VR§4.6 [V m04]: also for the same text
                    m_rt.scripts->geometryChanged(k, true);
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
        if (prop == QLatin1String("SPACING_DATA") && get) { // kerning, line, word, fixed pitch
            const Element *body = path(geo, {0x0500, 0x0550});
            const Element *rec = path(body, {0x0555, 0x0558});
            const auto text = [](float x) { return QString::number(x, 'g', 6); };
            // The fourth field is the fixed pitch switch (TE§6).
            return ok(QStringLiteral("{  %1   %2   %3   %4  }")
                          .arg(text(getF32(kid(rec, 0x0566), 0)), text(getF32(kid(body, 0x0556), 0)), text(getF32(kid(rec, 0x056B), 0)))
                          .arg(getU32(kid(rec, ctext::Flags), 0) & ctext::FixedPitch ? 1 : 0));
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
        // Shadow, text type, colour, per-character properties, Special tab (TE; CmdClassicText.cpp).
        if (auto r = classicText(k, c, steps))
            return *r;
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
    if (param == QLatin1String("ACTIVE")) {
        // The switch of a container function (PL§3.5 [V DataPool]).
        Element *a = kid(inst, 0x0621);
        if (v == QLatin1String("GET"))
            return ok(QString::number(getU8(a, 1)));
        if (v != QLatin1String("SET") || !a)
            return fail(why::invalidCommand(v));
        const bool on = activeArg(c), was = getU8(a, 1) != 0;
        setU8(a, on);
        if (on != was)
            m_rt.structureChanged(s); // the scene plugins are read with the scene
        else
            m_rt.touch(s);
        return ok();
    }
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
