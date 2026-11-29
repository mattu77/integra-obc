// NC§19 / VC (specs/script/commands.md): script holders, their compiler side
// and running instances, forwarded to the VizScript host (ScriptBridge.h).
#include "Commands.h"
#include "Elements.h"
#include "Model.h"
#include "ScriptBridge.h"

#include "script/Format.h"

#include <QRegularExpression>

namespace obc::native {

using namespace el;

namespace {

QByteArray utf8(const QString &s)
{
    return s.toUtf8();
}

} // namespace

Reply Commands::script(Container *k, Scene &s, ParsedCommand &c, int first)
{
    // VC§2–§4 (specs/script/commands.md): the holder (#x*SCRIPT), its
    // compiler side (*PLUGIN) and the running instance (*INSTANCE).
    const QStringList steps = c.steps.mid(first);
    const QString prop = steps.join(u'*');
    const QString &v = c.verb;
    const bool get = v == QLatin1String("GET");
    const bool set = v == QLatin1String("SET");
    const QString owner = loc(k ? k->handle : s.handle);
    Element *holderRd = k ? path(const_cast<Element *>(&k->get().el), {0x0700, 0x0700, 0x0704, 0x0704})
                          : path(s.document(), {0x0700, 0x0700, 0x0704, 0x0704});
    auto holderW = [&]() -> Element * {
        if (k) {
            Element *h = path(&k->mut().el, {0x0700, 0x0700, 0x0704, 0x0704});
            m_rt.containerChanged(*k);
            return h;
        }
        m_rt.touch(s);
        return path(s.document(), {0x0700, 0x0700, 0x0704, 0x0704});
    };
    ScriptBridge &sb = m_in.scripts();
    vs::Host &host = sb.host();
    vs::Holder &h = sb.holder(k, s);
    const Handle scriptHandle = sb.pluginHandle(k, s);
    QHash<QString, QString> &side = k ? k->mut().side : s.side;
    const QByteArray source = sb.source(k, s);
    const QString name = [&] {
        const QString n = getString(kid(holderRd, 0x070D));
        return n.isEmpty() ? QStringLiteral("Script") : n;
    }();
    // B-10, B-20 (VC§7): a holder's state changed.
    auto refreshed = [&](const vs::Holder &x) {
        Container *xk = m_rt.container(x.owner);
        command(QStringLiteral("NO_DELAY SCRIPT REFRESH #%1 CVScript").arg(x.plugin));
        if (xk)
            command(QStringLiteral("NO_DELAY TREE_EDITOR CONTAINER ") + loc(xk->handle));
    };

    if (steps.isEmpty()) {
        if (v == QLatin1String("INVOKE")) {
            // VS-SC23 (VC§3).
            QList<QByteArray> args;
            for (const QString &a : c.args.mid(1))
                args << utf8(a);
            QByteArray reply;
            if (!host.invoke(h, utf8(c.args.value(0)), args, &reply))
                return fail(QStringLiteral("function not found"));
            return ok(QString::fromUtf8(reply));
        }
        if (v == QLatin1String("MAKE_PLUGIN") || v == QLatin1String("LOAD_PLUGIN_SOURCE"))
            return fail(why::notAvailable()); // VS-SC21: S3
        return fail(why::invalidCommand(v));
    }
    if (prop == QLatin1String("STATUS") && get)
        return ok(QString::fromLatin1(vs::statusWord(h.status)));
    if (prop == QLatin1String("ACTIVE") && k) {
        ParsedCommand d = c;
        return propertySlot(*k, QStringLiteral("SCRIPT"), d, first - 1);
    }
    if (steps.first() == QLatin1String("INSTANCE")) {
        // VS-SC24 … SC-30.
        const QString sub = steps.mid(1).join(u'*');
        if (!h.instance)
            return fail(why::atLocation(QStringLiteral("INSTANCE")));
        if (sub == QLatin1String("DATA") && (get || v == QLatin1String("GET_WITH_ESCAPED_CHARS"))) {
            // VSG§3.5: the GUI's state read calls OnGuiStatus first.
            host.guiStatus(h);
            if (!h.instance)
                return fail(why::atLocation(QStringLiteral("INSTANCE")));
            return ok(QString::fromUtf8(host.parameterValues(h, !get)));
        }
        if (sub == QLatin1String("DYNAMIC_PARAMETER") && (get || v == QLatin1String("GET_WITH_ESCAPED_CHARS")))
            return ok(QString::fromUtf8(host.parameterDescriptors(h, true)));
        if (sub == QLatin1String("INFO_TEXT") && get) {
            bool found = false;
            const QByteArray t = host.infoText(h, &found);
            return ok(QString::fromUtf8(t));
        }
        if (sub.isEmpty() && v == QLatin1String("RECOMPUTE_STATUS")) {
            host.guiStatus(h);
            return ok();
        }
        if (steps.value(1) == QLatin1String("ANIMATION") && k)
            return animationOf(*k, QStringLiteral("SCRIPT"), c, first + 1);
        if (steps.size() == 2) {
            const QByteArray param = utf8(steps[1]);
            if (get) {
                bool found = false;
                const QByteArray t = host.parameterText(h, param, &found);
                if (!found)
                    return fail(why::invalidCommand(v));
                return ok(QString::fromUtf8(t));
            }
            if (set) {
                // VSG§1.2: parse errors are internal errors, value-less kinds invalid commands.
                const vs::Host::SetResult r = host.setParameter(h, param, utf8(c.raw));
                if (r == vs::Host::SetResult::InvalidCommand)
                    return fail(why::invalidCommand(v));
                if (r == vs::Host::SetResult::InternalError)
                    return fail(why::internal());
                if (k)
                    m_rt.containerChanged(*k);
                else
                    m_rt.touch(s);
                return ok();
            }
            if (v == QLatin1String("INVOKE")) {
                if (!host.pushButton(h, param))
                    return fail(why::invalidCommand(v));
                return ok();
            }
        }
        return fail(why::invalidCommand(v));
    }
    if (steps.first() != QLatin1String("PLUGIN"))
        return fail(why::invalidCommand(v));
    const QString sub = steps.mid(1).join(u'*');
    if (sub == QLatin1String("SOURCE_CODE")) {
        if (get)
            return ok(QString::fromUtf8(source) + u'$');
        if (set) {
            // E§8.2: quoted → the two quotes removed, the rest verbatim;
            // unquoted → leading whitespace and empty lines dropped.
            QString src = c.raw;
            if (src.size() >= 2 && src.startsWith(u'"') && src.endsWith(u'"'))
                src = src.mid(1, src.size() - 2);
            else {
                qsizetype i = 0;
                while (i < src.size() && src[i].isSpace())
                    ++i;
                src = src.mid(i);
            }
            if (src.toUtf8().size() > 0xFFFF)
                return fail(QStringLiteral("string too long"));
            // VS-SC02: a running instance keeps running the old code.
            setString(kid(holderW(), 0x0702), src);
            command(QStringLiteral("SCRIPT SET ") + owner);
            return ok();
        }
        if (v == QLatin1String("LOCK") || v == QLatin1String("UNLOCK"))
            return fail(why::notAvailable());
    }
    if (sub == QLatin1String("NAME")) {
        if (get)
            return ok(name);
        if (set) {
            setString(kid(holderW(), 0x070D), fmt::containerName(c.raw).value_or(QStringLiteral("Script")));
            return ok();
        }
    }
    if (sub == QLatin1String("CURSORPOS")) {
        if (get)
            return ok(side.value(QStringLiteral("SCRIPT*CURSORPOS"), QStringLiteral("1.0")));
        if (set) {
            side.insert(QStringLiteral("SCRIPT*CURSORPOS"), c.raw.trimmed());
            return ok();
        }
    }
    if (sub == QLatin1String("COMPILE_STATUS") && get) {
        const vs::CompileResult &r = h.last;
        if (r.ok)
            return ok(QStringLiteral("1 {OK}"));
        return ok(QString::fromUtf8("0 " + r.statusText().mid(r.statusText().indexOf('{'))));
    }
    if (sub == QLatin1String("PARAMETER") && (get || v == QLatin1String("GET_WITH_ESCAPED_CHARS")))
        return ok(QString::fromUtf8(host.parameterDescriptors(h)));
    // VSG§1.1: a script page is a generated page without tabs.
    if (sub == QLatin1String("GUI_TYPE") && get)
        return ok(QStringLiteral("PLUGIN_GUI_TYPE_GENERATED"));
    if (sub == QLatin1String("TABS") && get)
        return ok();
    if (sub == QLatin1String("DATA") && get)
        return ok(QString::fromUtf8(host.dataText(h, source, utf8(name))));
    if (sub == QLatin1String("FUNCTIONS") && get)
        return ok(QString::fromUtf8(host.functionsText(h, source, true)));
    if (sub == QLatin1String("CALLBACKS") && get)
        return ok(QString::fromUtf8(vs::Host::callbacksGetText(k == nullptr)));
    if (!sub.isEmpty())
        return fail(why::invalidCommand(v));
    // Verbs on the plugin.
    if (v == QLatin1String("STATUS"))
        return ok(QString::fromLatin1(vs::statusWord(h.status)));
    if (v == QLatin1String("COMPILE")) {
        // VS-SC03: compile and run, synchronously (VR§3.1).
        host.compile(h, source);
        if (k)
            m_rt.containerChanged(*k);
        else
            m_rt.touch(s);
        return ok();
    }
    if (v == QLatin1String("COMPILESTATUS"))
        return ok(QString::fromUtf8(h.last.statusText()));
    if (v == QLatin1String("COMPILESCRIPT"))
        return ok(QString::fromUtf8(host.check(h, source).checkText()));
    if (v == QLatin1String("CANCEL")) {
        host.cancel(h);
        return ok();
    }
    if (v == QLatin1String("STOP")) {
        // VS-SC08; the scene script stops its container scripts too (c03).
        QList<vs::Holder *> stopped;
        if (!k)
            for (vs::Holder *x : host.holdersOf(s.handle))
                if (!x->sceneScript && x->instance)
                    stopped << x;
        host.stop(h);
        for (vs::Holder *x : std::as_const(stopped))
            refreshed(*x);
        refreshed(h);
        return ok();
    }
    if (v == QLatin1String("GETFUNCTIONS"))
        return ok(QString::fromUtf8(host.functionsText(h, source, false)));
    if (v == QLatin1String("GETCALLBACKS"))
        return ok(QString::fromUtf8(host.callbacksText(h, source)));
    if (v == QLatin1String("FUNCTIONLOCATION"))
        return ok(QString::fromUtf8(host.functionLocation(h, source, utf8(c.args.value(0)))));
    if (v == QLatin1String("KEYWORDS"))
        return ok(QString::fromUtf8(vs::Host::keywords()));
    if (v == QLatin1String("SYMBOLS"))
        return ok(QString::fromUtf8(vs::Host::symbols()));
    if (v == QLatin1String("SYMBOLDESC") || v == QLatin1String("SYMBOLDOCFILE"))
        return fail(why::internal()); // VS-SC17 (as recorded for "-1 Position")
    if (v == QLatin1String("ADD_TRACEPOINT") || v == QLatin1String("REMOVE_TRACEPOINT")) {
        QStringList lines = side.value(QStringLiteral("SCRIPT*TRACEPOINTS")).split(u' ', Qt::SkipEmptyParts);
        const QString l = c.args.value(0);
        lines.removeAll(l);
        if (v == QLatin1String("ADD_TRACEPOINT"))
            lines << l;
        std::sort(lines.begin(), lines.end(), [](const QString &a, const QString &b) { return a.toInt() < b.toInt(); });
        side.insert(QStringLiteral("SCRIPT*TRACEPOINTS"), lines.join(u' '));
        return ok();
    }
    if (v == QLatin1String("CLEAR_TRACEPOINTS")) {
        side.remove(QStringLiteral("SCRIPT*TRACEPOINTS"));
        return ok();
    }
    if (v == QLatin1String("GET_TRACEPOINTS")) {
        // VS-SC20: "<l> " per point.
        QString out;
        for (const QString &l : side.value(QStringLiteral("SCRIPT*TRACEPOINTS")).split(u' ', Qt::SkipEmptyParts))
            out += l + u' ';
        return ok(out);
    }
    Q_UNUSED(scriptHandle);
    return fail(why::invalidCommand(v));
}

Reply Commands::sharedMap(qint64 handle, ParsedCommand &c)
{
    vs::Host &host = m_in.scripts().host();
    const QString &v = c.verb;
    const QByteArray key = utf8(c.args.value(0));
    // The value: everything after the key (quotes removed).
    auto valueText = [&]() {
        QString r = c.raw.trimmed();
        const qsizetype sp = r.indexOf(u' ');
        r = sp < 0 ? QString() : r.mid(sp + 1).trimmed();
        if (r.size() >= 2 && r.startsWith(u'"') && r.endsWith(u'"'))
            r = r.mid(1, r.size() - 2);
        return utf8(r);
    };
    const vs::Value cur = host.mapGet(handle, key);
    if (v == QLatin1String("GET_ELEMENT"))
        return ok(QString::fromUtf8(vs::mapSerialize(cur)));
    if (v == QLatin1String("GET_STRING_ELEMENT"))
        return ok(QString::fromUtf8(vs::mapString(cur)));
    if (v == QLatin1String("GET_INTEGER_ELEMENT"))
        return ok(cur.isEmpty() ? QString() : QString::number(cur.toInt()));
    if (v == QLatin1String("GET_DOUBLE_ELEMENT"))
        return ok(cur.isEmpty() ? QString() : QString::fromUtf8(vs::fcstr(cur.toDouble())));
    if (v == QLatin1String("GET_BOOLEAN_ELEMENT"))
        return ok(cur.isEmpty() ? QString() : (cur.kind() == vs::VK::Bool ? cur.b() : cur.toDouble() != 0) ? QStringLiteral("1") : QStringLiteral("0"));
    if (v == QLatin1String("HAS_ELEMENT"))
        return ok(host.hasMap(handle) && host.map(handle).values.contains(key) ? QStringLiteral("1") : QStringLiteral("0"));
    if (v == QLatin1String("SET_STRING_ELEMENT")) {
        host.mapSet(handle, key, vs::Value::fromString(valueText()));
        return ok();
    }
    if (v == QLatin1String("SET_ELEMENT")) {
        host.mapSet(handle, key, vs::Value::fromString(vs::mapUnescape(valueText())));
        return ok();
    }
    if (v == QLatin1String("SET_INTEGER_ELEMENT")) {
        host.mapSet(handle, key, vs::Value::fromInt(vs::cAtoi(valueText())));
        return ok();
    }
    if (v == QLatin1String("SET_DOUBLE_ELEMENT")) {
        host.mapSet(handle, key, vs::Value::fromDouble(vs::cStrtod(valueText())));
        return ok();
    }
    if (v == QLatin1String("SET_BOOLEAN_ELEMENT")) {
        const QByteArray t = valueText().trimmed().toLower();
        host.mapSet(handle, key, vs::Value::fromBool(t == "true" || vs::cAtoi(t) != 0));
        return ok();
    }
    if (v == QLatin1String("CREATE_ELEMENT")) {
        vs::SharedMap &m = host.map(handle);
        if (!m.values.contains(key))
            m.values.insert(key, vs::Value());
        return ok();
    }
    if (v == QLatin1String("DELETE_ELEMENT")) {
        host.mapDelete(handle, key);
        return ok();
    }
    if (v == QLatin1String("CLEAR") || v == QLatin1String("PURGE_ELEMENTS")) {
        host.mapClear(handle);
        return ok();
    }
    if (v.startsWith(QLatin1String("DUMP_SMM")) || v.contains(QLatin1String("_DB")) || v == QLatin1String("RESTORE_ELEMENT")
        || v == QLatin1String("SET_VALUE"))
        return fail(why::notAvailable()); // VC§6: class D (policy VR§10)
    return fail(why::invalidCommand(v));
}

QString mediaOverview(Runtime &rt, const Scene &s)
{
    // S-17: `{ 1 SCENE <name|#S> <uuid|#S> { } { } #S }` plus subscenes (V:08).
    const QString S = Commands::loc(s.handle);
    QString out = QStringLiteral("{ 1 SCENE %1 %2 { } { } %3 }\n")
                      .arg(s.name.isEmpty() ? S : s.name, s.uuid.isEmpty() ? S : s.uuid, S);
    int n = 0;
    for (Container *k : rt.preorder(s)) {
        Element *c = const_cast<Element *>(&k->get().el);
        if (!model::hasSubscene(c))
            continue;
        ++n;
        out += QStringLiteral("{ 1/%1 SUBSCENE %2 %3 \"\" \"\"  { }  }\n").arg(n).arg(getString(kid(c, 0x0317)), Commands::loc(k->handle));
        const int ref = model::subsceneRef(c);
        if (ref < 0 || ref >= s.references.size())
            continue;
        const QString uuid = s.references[ref].toEngineString(true);
        for (Scene *t : rt.scenes())
            if (t->isTemplate && t->templateHost == s.handle && t->uuid == uuid)
                out += QStringLiteral("{ 1/%1/1 SCENE %2 %3 { } { } %4 }\n").arg(n).arg(t->name, uuid, Commands::loc(t->handle));
    }
    // The media assets in use (live-inputs.md LI§2.5 [V]): `{ 1/<k> LIVE Live1 LIVE1 TEXTURE INACTIVE  { }  }`.
    return out + mediaChannelLines(rt, const_cast<Scene &>(s), n);
}

} // namespace obc::native
