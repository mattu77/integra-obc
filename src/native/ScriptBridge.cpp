#include "ScriptBridge.h"

#include "Commands.h"
#include "Elements.h"
#include "Model.h"
#include "Format.h"
#include "Stage.h"

#include "script/Format.h"

#include <QCoreApplication>
#include <QHostInfo>

namespace obc::native {

using namespace el;

namespace {

Element *holderLeaf(Element *owner)
{
    return path(owner, {0x0700, 0x0700, 0x0704, 0x0704});
}

QByteArray rawString(const Element *e)
{
    // S§2: u16 length + bytes; the source is kept byte for byte (VL§1).
    if (!e)
        return {};
    const QByteArray p = e->payload();
    if (p.size() < 2)
        return {};
    const int n = qMin(int(el::u16(p)), int(p.size()) - 2);
    return p.mid(2, n);
}

QByteArray rawStringBytes(const QByteArray &s)
{
    return u16Bytes(quint16(qMin<qsizetype>(s.size(), 0xFFFF))) + s.left(0xFFFF);
}

// The 0624 block of a script instance: (062E name, 0631 type, value) triples (VP§2.2).
QList<vs::StoredParameter> readParameters(const Element *item)
{
    QList<vs::StoredParameter> out;
    const Element *block = kid(item, 0x0624);
    if (!block)
        return out;
    for (size_t i = 0; i < block->children.size(); ++i) {
        const Element &n = block->children[i];
        if (n.id != 0x062E)
            continue;
        vs::StoredParameter p;
        p.name = rawString(&n);
        if (i + 1 < block->children.size() && block->children[i + 1].id == 0x0631)
            p.type = int(getU32(&block->children[i + 1]));
        if (i + 2 < block->children.size() && block->children[i + 2].id != 0x062E) {
            const Element &v = block->children[i + 2];
            switch (v.id) {
            case 0x062D:
                p.integer = qint32(getU32(&v));
                break;
            case 0x062A:
                p.real = getF32(&v);
                break;
            case 0x0625:
                p.integer = getU8(&v);
                break;
            case 0x0626: {
                const QByteArray b = v.payload();
                for (int k = 0; k < 4 && k < b.size(); ++k)
                    p.color[size_t(k)] = quint8(b[k]);
                break;
            }
            default:
                p.text = rawString(&v);
                break;
            }
        }
        out << p;
    }
    return out;
}

Element writeParameters(const QList<vs::StoredParameter> &params)
{
    Element block(0x0624);
    for (const vs::StoredParameter &p : params) {
        block.appendChild(Element::leaf(0x062E, rawStringBytes(p.name)));
        block.appendChild(Element::leaf(0x0631, u32Bytes(quint32(p.type))));
        // VSG§4.1: the value element per stored type.
        switch (p.type) {
        case 2:  // INT
        case 5:  // RADIO
        case 12: // LIST
        case 15: // HLIST
        case 30: // SLIDER_INT
        case 31: // DROPDOWN
            block.appendChild(Element::leaf(0x062D, u32Bytes(quint32(qint32(p.integer)))));
            break;
        case 1:  // FLOAT
        case 29: // SLIDER_FLOAT
            block.appendChild(Element::leaf(0x062A, f32Bytes({float(p.real)})));
            break;
        case 3:
            block.appendChild(Element::leaf(0x0625, QByteArray(1, char(p.integer ? 1 : 0))));
            break;
        case 4:
            block.appendChild(Element::leaf(0x0626, QByteArray(reinterpret_cast<const char *>(p.color.data()), 4)));
            break;
        case 6:  // PUSHBUTTON
        case 10: // INFO (a name/type pair)
        case 32: // INFO_MESSAGE
        case 33: // SPACER
        case 34: // SEPARATOR
            break;
        case 16:
            block.appendChild(Element::leaf(0x0627, rawStringBytes(p.text)));
            break;
        case 9: // DIR
            block.appendChild(Element::leaf(0x0628, rawStringBytes(p.text)));
            break;
        case 7: // FILE
            block.appendChild(Element::leaf(0x0629, rawStringBytes(p.text)));
            break;
        case 13: // IMAGE
            block.appendChild(Element::leaf(0x062C, rawStringBytes(p.text)));
            break;
        case 11:
            block.appendChild(Element::leaf(0x0630, rawStringBytes(p.text)));
            break;
        default:
            block.appendChild(Element::leaf(0x062F, rawStringBytes(p.text)));
            break;
        }
    }
    return block;
}

// The item with its parameter block replaced (absent when nothing is
// registered); 0623 is the holder's SCRIPT*PLUGIN*NAME (a06: "sgname"),
// except in loaded items that store it empty (the census scenes keep "").
Element instanceItem(const Element *base, const QList<vs::StoredParameter> &params, const Element *holder)
{
    Element item = base ? *base : model::scriptInstanceTemplate();
    const QString name = getString(kid(holder, 0x070D));
    if (!base || !getString(kid(base, 0x0623)).isEmpty())
        setString(kid(&item, 0x0623), name.isEmpty() ? QStringLiteral("Script") : name);
    removeChildren(&item, 0x0624);
    if (!params.isEmpty()) {
        const int at = indexOf(&item, 0x0623);
        item.insertChild(at < 0 ? 0 : item.partOfChild(at) + 1, writeParameters(params));
    }
    return item;
}

} // namespace

ScriptBridge::ScriptBridge(Interpreter &in)
    : m_in(in)
    , m_host(std::make_unique<vs::Host>(this))
{
    m_client.name = QStringLiteral("script");
    const vs::Types &t = vs::Types::instance();
    auto id = [&](const char *n) { return t.cls(n) ? t.cls(n)->id : 0u; };
    m_cls = {id("Base"), id("Container"), id("Scene"), id("Position"), id("Rotation"), id("Scaling"), id("Center"), id("Alpha"),
             id("Geometry"), id("Text"), id("PluginInstance"), id("Script"), id("SharedMemory"), id("System"), id("Stage"),
             id("Director"), id("Channel"), id("Keyframe"), id("VizCommunication"), id("Material"), id("Texture"), id("Key"),
             id("Expert"), id("Camera"), id("Light"), id("Image"), id("PhongMaterial"), id("PbrMaterial"), id("InfoText"),
             id("InvisibleMaterial")};
    const int n = int(t.members().size());
    m_get.assign(size_t(n), nullptr);
    m_set.assign(size_t(n), nullptr);
    m_call.assign(size_t(n), nullptr);
    registerMembers();
    m_host->setWatchdogMs(qEnvironmentVariableIsSet("OBC_SCRIPT_WATCHDOG_MS") ? qEnvironmentVariableIntValue("OBC_SCRIPT_WATCHDOG_MS") : 250);
    rt().scripts = this;
}

ScriptBridge::~ScriptBridge()
{
    rt().scripts = nullptr;
}

QString ScriptBridge::run(const QString &command, bool *error)
{
    const Reply r = m_in.run(command, m_client);
    if (error)
        *error = r.error;
    return r.wire(command);
}

// --- holders --------------------------------------------------------------------------------

Handle ScriptBridge::pluginHandle(Container *k, Scene &s) const
{
    return k ? k->get().objects.value(QStringLiteral("SCRIPT")) : s.scriptPlugin;
}

vs::Holder &ScriptBridge::holder(Container *k, Scene &s)
{
    return m_host->ensureHolder(k ? k->handle : s.handle, s.handle, k == nullptr, pluginHandle(k, s));
}

QByteArray ScriptBridge::source(Container *k, Scene &s) const
{
    const Element *h = k ? holderLeaf(const_cast<Element *>(&k->get().el)) : holderLeaf(s.document());
    return rawString(kid(h, 0x0702));
}

vs::Status ScriptBridge::status(Handle owner)
{
    const vs::Holder *h = m_host->holder(owner);
    return h ? h->status : vs::Status::Editing;
}

// --- scenes ----------------------------------------------------------------------------------

void ScriptBridge::sceneCreated(Scene &s)
{
    // ND§6 F8: a new scene's script runs (the empty source).
    m_host->map(s.handle);
    vs::Holder &h = holder(nullptr, s);
    m_host->compile(h, source(nullptr, s));
    h.compiled = false;
}

void ScriptBridge::sceneLoaded(Scene &s)
{
    QElapsedTimer timer;
    timer.start();
    QList<vs::Host::Stored> stored;
    vs::Host::Stored sc;
    sc.owner = s.handle;
    sc.sceneScript = true;
    sc.plugin = s.scriptPlugin;
    const Element *sh = holderLeaf(s.document());
    sc.source = rawString(kid(sh, 0x0702));
    sc.running = getU8(kid(sh, 0x0707)) != 0;
    if (const Element *list = kid(s.document(), 0x06B1))
        for (size_t i = 0; i + 1 < list->children.size(); ++i)
            if (list->children[i].id == 0x0706 && getString(&list->children[i]) == QLatin1String("SCENE*SCRIPT")) {
                sc.params = readParameters(kid(&list->children[i + 1], 0x04E1));
                sc.hasEntry = true;
            }
    if (sh)
        stored << sc;
    for (Container *k : rt().preorder(s)) {
        Element *c = const_cast<Element *>(&k->get().el);
        if (!model::hasScript(c))
            continue;
        vs::Host::Stored st;
        st.owner = k->handle;
        st.plugin = pluginHandle(k, s);
        const Element *h = holderLeaf(c);
        st.source = rawString(kid(h, 0x0702));
        st.running = getU8(kid(h, 0x0707)) != 0;
        st.edited = getU8(kid(h, 0x070A)) != 0;
        if (const Element *item = model::scriptInstance(c)) {
            st.params = readParameters(item);
            st.hasEntry = true;
        }
        stored << st;
    }
    m_host->loadScene(s.handle, stored);
    m_loadNs = timer.nsecsElapsed();
}

void ScriptBridge::sceneClosing(Scene &s)
{
    m_host->sceneClosing(s.handle);
}

void ScriptBridge::sceneReloading(Scene &s)
{
    for (vs::Holder *h : m_host->holdersOf(s.handle))
        m_host->destroyHolder(h->owner);
}

void ScriptBridge::writeSaveState(Scene &s, Element &root)
{
    Element *doc = root.child(0x0690);
    if (!doc)
        return;
    // VP§1.3: 0707 from the instance state at the save, 070A for holders
    // compiled by a command (kept otherwise); the scene script's stays.
    // A holder runs its stored source only when the source was not edited
    // after the compile (native corpus 07: an edited scene script saves 0707 = 0).
    // A container script whose source was edited after the compile is saved
    // running, with the new source's registrations (VSG§4.2, a08).
    auto runs = [&](const vs::Holder *h, Element *leaf) {
        return h && h->instance && (!h->sceneScript || h->goodSource == rawString(kid(leaf, 0x0702)));
    };
    // A loaded running holder without a 06B1 entry keeps having none until it
    // is compiled again (stored scenes of the census, round trip A7).
    auto entry = [&](const vs::Holder *h, Element *leaf) { return runs(h, leaf) && (h->compiled || h->entry); };
    auto flags = [&](Element *leaf, Handle owner, bool scene) {
        const vs::Holder *h = m_host->holder(owner);
        if (Element *run = kid(leaf, 0x0707))
            setU8(run, runs(h, leaf) ? 1 : 0);
        if (!scene && h && h->compiled)
            if (Element *ed = kid(leaf, 0x070A))
                setU8(ed, h->instance ? 1 : 0); // s01: stopped and failed holders write 0
    };
    flags(holderLeaf(doc), s.handle, true);
    // VP§2.1: one 06B1 pair per running script, the scene script first, then
    // the container scripts in tree pre-order.
    Element entries(0x06B1);
    auto add = [&](const QString &where, Element item) {
        entries.appendChild(Element::leaf(0x0706, stringBytes(where)));
        Element holderEl(0x0709);
        holderEl.appendChild(std::move(item));
        entries.appendChild(std::move(holderEl));
    };
    if (vs::Holder *h = m_host->holder(s.handle); entry(h, holderLeaf(doc))) {
        const Element *base = nullptr;
        if (const Element *list = kid(doc, 0x06B1))
            for (size_t i = 0; i + 1 < list->children.size(); ++i)
                if (list->children[i].id == 0x0706 && getString(&list->children[i]) == QLatin1String("SCENE*SCRIPT"))
                    base = kid(&list->children[i + 1], 0x04E1);
        add(QStringLiteral("SCENE*SCRIPT"), instanceItem(base, m_host->storedParameters(*h), holderLeaf(doc)));
    }
    // Container entries: the loaded ones in their file order (not always the
    // tree order, census), then new ones in tree pre-order.
    struct Pending {
        qint64 rank;
        QString where;
        Element item;
    };
    QList<Pending> pending;
    const QList<Container *> order = rt().preorder(s);
    int i = 0;
    model::forEachContainerElement(doc, [&](Element *c, int) {
        const int at = i;
        Container *k = order.value(i++);
        const Element *hidden = kid(c, model::ScriptInstanceId);
        const qint64 rank = hidden && hidden->payloadSize() >= 4 ? qint64(getU32(hidden)) : (qint64(1) << 32) + at;
        Element *inst = model::scriptInstance(c);
        std::optional<Element> keep;
        if (inst)
            keep = *inst;
        removeChildren(c, model::ScriptInstanceId);
        if (!k || !model::hasScript(c))
            return;
        flags(holderLeaf(c), k->handle, false);
        vs::Holder *h = m_host->holder(k->handle);
        if (entry(h, holderLeaf(c)))
            pending << Pending{h->compiled ? (qint64(1) << 32) + at : rank, QStringLiteral("CONTAINER|%1*SCRIPT").arg(rt().pathOf(*k)),
                               instanceItem(keep ? &*keep : nullptr, m_host->storedParametersFor(*h, rawString(kid(holderLeaf(c), 0x0702))),
                                            holderLeaf(c))};
    });
    std::stable_sort(pending.begin(), pending.end(), [](const Pending &a, const Pending &b) { return a.rank < b.rank; });
    for (Pending &p : pending)
        add(p.where, std::move(p.item));
    // No running script: no 06B1 at all (the engine's save after an edited,
    // uncompiled scene script, native corpus 07).
    if (entries.children.empty()) {
        removeChildren(doc, 0x06B1);
    } else if (Element *list = kid(doc, 0x06B1)) {
        list->children = std::move(entries.children);
        list->parts = std::move(entries.parts);
    } else {
        // VP§1.2: right after the scene script's 0700 block.
        const int at = indexOf(doc, 0x0700);
        if (at >= 0)
            doc->insertChild(doc->partOfChild(at) + 1, std::move(entries));
        else
            doc->appendChild(std::move(entries));
    }
}

QStringList ScriptBridge::externalFiles(Scene &s)
{
    QStringList out;
    QList<vs::Holder *> holders;
    if (vs::Holder *h = m_host->holder(s.handle))
        holders << h;
    for (Container *k : rt().preorder(s))
        if (vs::Holder *h = m_host->holder(k->handle))
            holders << h;
    for (vs::Holder *h : std::as_const(holders)) {
        if (!h->instance)
            continue;
        for (const vs::Parameter &p : std::as_const(h->instance->params))
            if (p.kind == vs::Parameter::File && p.value.kind() == vs::VK::String) {
                // The registered default "<path>\<file>" with both empty is no file [I].
                const QString f = QString::fromUtf8(p.value.str());
                if (!f.isEmpty() && f != QLatin1String("\\") && !out.contains(f))
                    out << f;
            }
    }
    return out;
}

bool ScriptBridge::savesContainerScripts(Scene &s)
{
    for (Container *k : rt().preorder(s))
        if (const vs::Holder *h = m_host->holder(k->handle); h && h->instance)
            return true;
    return false;
}

// --- the logic tick (VR§6.1) ----------------------------------------------------------------------

bool ScriptBridge::wantsTicks() const
{
    for (const Runtime::View &v : const_cast<ScriptBridge *>(this)->rt().views)
        if (v.scene && m_host->hasRunning(v.scene))
            return true;
    return false;
}

void ScriptBridge::tick()
{
    m_tickField = qint64(double(rt().clock.nsecsElapsed()) * 1e-9 * rt().fieldRate);
    m_lastAnimationNs = m_lastPerFieldNs = 0;
    struct Reset {
        qint64 &f;
        ~Reset() { f = -1; }
    } reset{m_tickField};
    QSet<Handle> done;
    for (const Runtime::View &v : QList<Runtime::View>(rt().views)) {
        if (!v.scene || done.contains(v.scene))
            continue;
        done.insert(v.scene);
        Scene *s = rt().scene(v.scene);
        if (!s || !m_host->hasRunning(s->handle))
            continue;
        // Steps 1–3: the running directors' values and their parameter callbacks.
        QElapsedTimer t;
        t.start();
        stage::evaluateRunning(rt(), *s);
        m_lastAnimationNs += t.nsecsElapsed();
        t.restart();
        // Step 4.
        m_host->tick(s->handle);
        m_lastPerFieldNs += t.nsecsElapsed();
    }
}

// --- hooks ---------------------------------------------------------------------------------

void ScriptBridge::containerGone(Handle container)
{
    m_host->destroyHolder(container);
    m_geometrySubscriptions.removeIf([container](const GeometrySubscription &g) { return g.container == container; });
}

bool ScriptBridge::parameterWritten(Container &k, const QByteArray &name, double value, Callback mode)
{
    const vs::Host::Notify n = mode == Callback::Always ? vs::Host::Notify::Always
                               : mode == Callback::Never ? vs::Host::Notify::Never
                                                         : vs::Host::Notify::IfChanged;
    return m_host->animatedValue(k.handle, name, value, n);
}

void ScriptBridge::geometryChanged(Container &k, bool text)
{
    // VR§4.6 [V m04_geometry_callbacks]: synchronously, per subscription; a text change calls
    // both kinds, a parameter change the plain one; a replaced geometry ends the subscription.
    if (m_geometrySubscriptions.isEmpty())
        return;
    const Handle geometry = k.get().objects.value(QStringLiteral("GEOM"));
    QList<std::pair<std::shared_ptr<vs::Instance>, int>> calls;
    for (qsizetype i = 0; i < m_geometrySubscriptions.size();) {
        GeometrySubscription &g = m_geometrySubscriptions[i];
        std::shared_ptr<vs::Instance> inst = g.instance.lock();
        if (!inst || !inst->alive || (g.container == k.handle && g.geometry != geometry)) {
            m_geometrySubscriptions.removeAt(i);
            continue;
        }
        if (g.container == k.handle) {
            const int n = (text && g.text ? 1 : 0) + (g.changed ? 1 : 0);
            if (n)
                calls.append({inst, n});
        }
        ++i;
    }
    const vs::Value arg = vs::Value::fromObject({k.handle, m_cls.geometry});
    for (const auto &[inst, n] : std::as_const(calls))
        for (int i = 0; i < n && inst->alive; ++i)
            m_host->callback(*inst, vs::Callback::OnGeometryChanged, {arg});
}

void ScriptBridge::subscribeGeometry(Handle container, int kind)
{
    vs::Instance *inst = m_host->current();
    const Container *k = container ? rt().container(container) : nullptr;
    if (!inst || !inst->holder || inst->holder->instance.get() != inst || !k)
        return;
    const Handle geometry = k->get().objects.value(QStringLiteral("GEOM"));
    qsizetype at = -1;
    for (qsizetype i = 0; i < m_geometrySubscriptions.size(); ++i)
        if (m_geometrySubscriptions[i].container == container && m_geometrySubscriptions[i].instance.lock().get() == inst)
            at = i;
    if (kind == 0) { // both kinds end
        if (at >= 0)
            m_geometrySubscriptions.removeAt(at);
        return;
    }
    if (at < 0 || m_geometrySubscriptions[at].geometry != geometry) {
        if (at >= 0)
            m_geometrySubscriptions.removeAt(at);
        m_geometrySubscriptions.append({inst->holder->instance, container, geometry, false, false});
        at = m_geometrySubscriptions.size() - 1;
    }
    (kind == 1 ? m_geometrySubscriptions[at].text : m_geometrySubscriptions[at].changed) = true; // twice: once
}

void ScriptBridge::channelCreated(Container &k, const QString &name)
{
    if (vs::Holder *h = m_host->holder(k.handle))
        m_host->channelCreated(*h, name.toUtf8());
}

ScriptHooks::ParameterInfo ScriptBridge::parameter(const Container &k, const QString &name)
{
    ParameterInfo info;
    vs::Instance *inst = m_host->instanceOf(k.handle);
    vs::Parameter *p = inst ? inst->param(name.toUtf8()) : nullptr;
    if (!p)
        return info;
    // VSG§1.4: FLOAT/SLIDER_FLOAT → Float, INT/SLIDER_INT/RADIO → Int, BOOL;
    // COLOR (CChannelPackedColor) has no native channel yet; not animatable
    // kinds and SetAnimateParameter(false) get no channel.
    if (!p->canAnimate())
        return info;
    if (p->isFloat())
        info.kind = 1;
    else if (p->isInt())
        info.kind = 2;
    else if (p->kind == vs::Parameter::Bool)
        info.kind = 3;
    else
        return info;
    info.min = p->cur.min;
    info.max = p->cur.max;
    if (p->isIndex()) { // RADIO: the entry indices
        info.min = 0;
        info.max = qMax(0, int(p->cur.entries.size()) - 1);
    }
    info.value = p->value.toDouble();
    return info;
}

// --- ScriptModel ----------------------------------------------------------------------------------

vs::Value ScriptBridge::get(vs::ObjRef o, const vs::MemberInfo *m)
{
    if (Getter g = m_get[size_t(m->id)])
        return g(*this, o, m);
    stubUsed(m);
    return vs::defaultValue(m->type);
}

void ScriptBridge::set(vs::ObjRef o, const vs::MemberInfo *m, const vs::Value &v)
{
    if (Setter s = m_set[size_t(m->id)])
        s(*this, o, m, v);
    else
        stubUsed(m);
}

vs::Value ScriptBridge::call(vs::ObjRef o, const vs::MemberInfo *m, vs::Value *args, int n)
{
    if (Method f = m_call[size_t(m->id)])
        return f(*this, o, m, args, n);
    stubUsed(m);
    return vs::defaultValue(m->type);
}

bool ScriptBridge::valid(vs::ObjRef o)
{
    if (o.handle < 0)
        return true;
    if (o.cls == m_cls.container)
        return rt().container(o.handle) != nullptr;
    if (o.cls == m_cls.scene)
        return rt().scene(o.handle) != nullptr;
    return rt().ref(o.handle) != nullptr || rt().container(o.handle) != nullptr;
}

qint64 ScriptBridge::vizId(vs::ObjRef o)
{
    // A Geometry is reached through its container; its VizId is the geometry's handle
    // (`#c*GEOM GET`), −1 when the container has none (VR§4.6 [V m04_geometry_callbacks]).
    if (o.cls == m_cls.geometry) {
        const Container *k = o.handle ? rt().container(o.handle) : nullptr;
        const Handle g = k ? k->get().objects.value(QStringLiteral("GEOM")) : 0;
        return g && model::hasGeometry(const_cast<Element *>(&k->get().el)) ? g : -1;
    }
    return o.handle;
}

QByteArray ScriptBridge::sendCommand(const QByteArray &command, bool wantReply)
{
    // The prefix up to "<location> <verb> " exactly as ParsedCommand::parse
    // splits it; commands without arguments take the plain path.
    auto isSpace = [](char ch) { return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\v' || ch == '\f'; };
    qsizetype i = 0;
    const qsizetype n = command.size();
    while (i < n && isSpace(command[i]))
        ++i;
    qsizetype e = i;
    while (e < n && !isSpace(command[e]))
        ++e;
    qsizetype v = e;
    while (v < n && command[v] == ' ')
        ++v;
    qsizetype ve = v;
    while (ve < n && !isSpace(command[ve]))
        ++ve;
    const bool ascii = std::all_of(command.cbegin(), command.cbegin() + std::min(ve + 1, n), [](char ch) { return uchar(ch) < 0x80; });
    if (!ascii || ve >= n || ve == v || i == e || command[i] == '@')
        return run(QString::fromUtf8(command)).toUtf8();
    const QByteArray prefix = command.left(ve + 1);
    auto it = m_commandPrefixes.constFind(prefix);
    if (it == m_commandPrefixes.constEnd()) {
        if (m_commandPrefixes.size() > 4096)
            m_commandPrefixes.clear();
        auto parsed = std::make_shared<ParsedCommand>(ParsedCommand::parse(QString::fromLatin1(prefix) + u'x'));
        parsed->raw.clear();
        parsed->args.clear();
        CommandPrefix p;
        p.parsed = parsed;
        // The transformation vector SETs: resolved once (the census and NS-1 shape).
        const QStringList &st = parsed->steps;
        static const QStringList bases{QStringLiteral("POSITION"), QStringLiteral("ROTATION"), QStringLiteral("SCALING"), QStringLiteral("CENTER")};
        static const QStringList axes{QStringLiteral("X"), QStringLiteral("Y"), QStringLiteral("Z")};
        bool ok = false;
        const Handle h = st.size() >= 3 && st[0].startsWith(u'#') ? Commands::handleOf(st[0], &ok) : 0;
        if (ok && !parsed->meta && st[1] == QLatin1String("TRANSFORMATION") && bases.contains(st[2])) {
            const int axis = st.size() == 4 ? int(axes.indexOf(st[3])) : -1;
            const bool relative = parsed->verb == QLatin1String("SET_RELATIVE");
            if ((st.size() == 3 && parsed->verb == QLatin1String("SET")) || (st.size() == 4 && axis >= 0 && (relative || parsed->verb == QLatin1String("SET")))) {
                p.transform = true;
                p.handle = h;
                p.member = int(bases.indexOf(st[2]));
                p.axis = axis;
                p.relative = relative;
            }
        }
        it = m_commandPrefixes.insert(prefix, p);
    }
    if (it->transform) {
        // dispatch → handleObject → containerObject → transformation(), without the text.
        const HandleRef *r = rt().ref(it->handle);
        Container *k = r && r->kind == Obj::Container ? rt().container(it->handle) : nullptr;
        if (k && rt().scene(k->scene)) {
            const QStringList args = fmt::arguments(QString::fromUtf8(command.constData() + ve + 1, n - ve - 1));
            Commands cmd(m_in, m_client);
            const Reply r2 = cmd.transformationSet(*k, it->member, it->axis, it->relative, args);
            return wantReply ? r2.wire(QString::fromUtf8(command)).toUtf8() : QByteArray();
        }
    }
    ParsedCommand c = *it->parsed;
    c.text = QString::fromUtf8(command);
    c.raw = QString::fromUtf8(command.constData() + ve + 1, n - ve - 1);
    c.args = fmt::arguments(c.raw);
    Commands cmd(m_in, m_client);
    Interpreter::Outcome o = cmd.run(c);
    Reply r = o.reply;
    if (o.async) {
        bool done = false;
        o.async([&](Reply x) {
            r = x;
            done = true;
        });
        while (!done)
            QCoreApplication::processEvents(QEventLoop::AllEvents | QEventLoop::WaitForMoreEvents, 50);
    }
    return wantReply ? r.wire(c.text).toUtf8() : QByteArray();
}

QList<qint64> ScriptBridge::preorder(qint64 scene)
{
    QList<qint64> out;
    if (Scene *s = rt().scene(scene))
        for (Container *k : rt().preorder(*s))
            out << k->handle;
    return out;
}

quint64 ScriptBridge::treeRevision(qint64 scene)
{
    // The structural revision changes with every tree edit (NR§3).
    Scene *s = rt().scene(scene);
    return s ? s->revision : 0;
}

QByteArray ScriptBridge::describe(qint64 owner)
{
    if (Container *k = rt().container(owner)) {
        Scene *s = rt().scene(k->scene);
        const QString scene = s && !s->name.isEmpty() ? s->name : Commands::loc(k->scene);
        return (scene + u'/' + rt().pathOf(*k)).toUtf8();
    }
    if (Scene *s = rt().scene(owner))
        return (s->name.isEmpty() ? Commands::loc(owner) : s->name).toUtf8();
    return Commands::loc(owner).toUtf8();
}

void ScriptBridge::engineCommand(const QByteArray &text)
{
    emit m_in.broadcast(QStringLiteral("COMMAND ") + QString::fromUtf8(text));
}

void ScriptBridge::println(const vs::Instance &inst, const QByteArray &text)
{
    const QByteArray where = inst.holder ? describe(inst.holder->owner) : QByteArray();
    qCDebug(vs::lcScript).noquote() << QString::fromUtf8(where) << ":" << QString::fromUtf8(text);
    emit m_in.scriptOutput(Commands::loc(inst.holder ? inst.holder->owner : 0), QString::fromUtf8(text));
}

vs::ObjRef ScriptBridge::containerRef(qint64 handle)
{
    return {handle, m_cls.container};
}

vs::ObjRef ScriptBridge::sceneRef(qint64 handle)
{
    return {handle, m_cls.scene};
}

QByteArray ScriptBridge::containerPath(qint64 container)
{
    Container *k = rt().container(container);
    return k ? ("CONTAINER|T0/" + rt().pathOf(*k)).toUtf8() : QByteArray();
}

qint64 ScriptBridge::containerByPath(qint64 scene, const QByteArray &p)
{
    Scene *s = rt().scene(scene);
    if (!s || !p.startsWith("CONTAINER|T0/"))
        return 0;
    Container *k = rt().byPath(*s, QString::fromUtf8(p.mid(13)));
    return k ? k->handle : 0;
}

} // namespace obc::native
