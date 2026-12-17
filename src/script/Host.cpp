#include "Host.h"

#include "Compiler.h"
#include "Format.h"
#include "Nodes.h"

#include <QFile>

#include <cmath>
#include <cstdlib>
#include <cstring>

namespace obc::vs {

Q_LOGGING_CATEGORY(lcScript, "obc.script")

namespace {

QByteArray resource(const char *name)
{
    Types::instance(); // registers the resources
    QFile f(QStringLiteral(":/obcscript/") + QLatin1String(name));
    QByteArray b = f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    if (b.endsWith('\n'))
        b.chop(1);
    return b;
}

// "{{Name} {sub Name(…)} i u} …" → (name, signature) pairs.
QList<QPair<QByteArray, QByteArray>> parseCallbackTable(const QByteArray &text)
{
    QList<QPair<QByteArray, QByteArray>> out;
    qsizetype i = 0;
    while ((i = text.indexOf("{{", i)) >= 0) {
        const qsizetype nameEnd = text.indexOf('}', i + 2);
        const qsizetype sigStart = text.indexOf('{', nameEnd);
        const qsizetype sigEnd = text.indexOf('}', sigStart);
        if (nameEnd < 0 || sigStart < 0 || sigEnd < 0)
            break;
        out.append({text.mid(i + 2, nameEnd - i - 2), text.mid(sigStart + 1, sigEnd - sigStart - 1)});
        i = sigEnd;
    }
    return out;
}

QByteArray f6(double d)
{
    return cformat("%f", d);
}

QByteArray quoteEscaped(const QByteArray &s)
{
    // GET_WITH_ESCAPED_CHARS: a quoted string with \ and " escaped (P§11.4).
    QByteArray r = "\"";
    for (char c : s) {
        if (c == '"' || c == '\\')
            r += '\\';
        r += c;
    }
    return r + '"';
}

const Proc *procByName(const Program &p, const QByteArray &lower)
{
    const int i = p.procIndex.value(lower, -1);
    return i < 0 ? nullptr : p.procs[size_t(i)];
}

} // namespace

QByteArray CompileResult::statusText() const
{
    if (ok)
        return QByteArray::number(line0) + ' ' + QByteArray::number(col0) + " {OK}";
    if (!positioned)
        return "0 0 {Error: " + message + '}';
    return QByteArray::number(line0) + ' ' + QByteArray::number(col0) + " {Error: " + message + " (" + QByteArray::number(line0 + 1) + '/'
           + QByteArray::number(col0 + 1) + ")}";
}

QByteArray CompileResult::checkText() const
{
    if (ok)
        return QByteArray::number(line0) + ' ' + QByteArray::number(col0) + " {OK}";
    return QByteArray::number(line0) + ' ' + QByteArray::number(col0) + " {" + message + '}';
}

QByteArray statusWord(Status s)
{
    switch (s) {
    case Status::Running:
        return "RUNNING";
    case Status::Error:
        return "RUN_TIME_ERROR";
    case Status::Editing:
        break;
    }
    return "EDITING";
}

int Parameter::storedType() const
{
    // VSG§4.1 (06B1 → 0709 → 04E1 → 0624 triples).
    switch (kind) {
    case Float: return 1;
    case Int: return 2;
    case Bool: return 3;
    case Color: return 4;
    case Radio: return 5;
    case PushButton: return 6;
    case File: return 7;
    case String: return 8;
    case Dir: return 9;
    case Info: return 10;
    case Text: return 11;
    case List: return 12;
    case Image: return 13;
    case HList: return 15;
    case Container: return 16;
    case SliderFloat: return 29;
    case SliderInt: return 30;
    case DropDown: return 31;
    case Label: return 32;
    case Spacer: return 33;
    case Separator: return 34;
    }
    return 0;
}

Parameter *Instance::param(const QByteArray &name)
{
    for (Parameter &p : params)
        if (p.name == name)
            return &p;
    return nullptr;
}

Host::Host(ScriptModel *model)
    : m_model(model)
    , m_exec(std::make_unique<Exec>())
{
    m_exec->host = this;
    m_watchdogMs = 250;
}

Host::~Host() = default;

// --- holders ----------------------------------------------------------------------------------

Holder *Host::holder(qint64 owner)
{
    return m_holders.value(owner);
}

Holder &Host::ensureHolder(qint64 owner, qint64 scene, bool sceneScript, qint64 plugin)
{
    if (Holder *h = m_holders.value(owner)) {
        if (plugin)
            h->plugin = plugin;
        h->scene = scene;
        return *h;
    }
    m_holderStore.push_back(std::make_unique<Holder>());
    Holder *h = m_holderStore.back().get();
    h->owner = owner;
    h->scene = scene;
    h->sceneScript = sceneScript;
    h->plugin = plugin;
    h->order = m_nextOrder++;
    m_holders.insert(owner, h);
    ++m_holdersGeneration;
    return *h;
}

void Host::destroyHolder(qint64 owner)
{
    Holder *h = m_holders.take(owner);
    if (!h)
        return;
    ++m_holdersGeneration;
    destroyInstance(*h);
    for (auto it = m_holderStore.begin(); it != m_holderStore.end(); ++it)
        if (it->get() == h) {
            m_holderStore.erase(it);
            break;
        }
}

QList<Holder *> Host::holdersOf(qint64 scene)
{
    QList<Holder *> out;
    for (const auto &h : m_holderStore)
        if (h->scene == scene)
            out << h.get();
    return out;
}

void Host::stubUsed(const MemberInfo *m, const Instance *inst)
{
    if (!inst)
        inst = m_current;
    const qint64 owner = inst && inst->holder ? inst->holder->owner : 0;
    if (!m || m_stubsLogged.contains({owner, m->id}))
        return;
    m_stubsLogged.insert({owner, m->id});
    qCInfo(lcScript).noquote() << QString::fromUtf8(m_model->describe(owner)) + QStringLiteral(": ") + QString::fromUtf8(m->qualified)
                                      + QStringLiteral(" is not implemented in OBC, it answers its default");
}

Instance *Host::instanceOf(qint64 owner)
{
    Holder *h = m_holders.value(owner);
    return h && h->instance && h->instance->alive ? h->instance.get() : nullptr;
}

Instance *Host::sceneInstance(qint64 scene)
{
    return instanceOf(scene);
}

void Host::destroyInstance(Holder &h)
{
    if (h.instance) {
        h.instance->alive = false;
        h.instance.reset();
    }
}

QList<Holder *> Host::containerHoldersInTree(qint64 scene)
{
    const quint64 revision = m_model->treeRevision(scene);
    if (revision) {
        TreeOrder &o = m_treeOrders[scene];
        if (o.revision == revision && o.holders == m_holdersGeneration)
            return o.list;
        o.revision = 0;
    }
    QList<Holder *> out;
    for (qint64 c : m_model->preorder(scene))
        if (Holder *h = m_holders.value(c); h && !h->sceneScript)
            out << h;
    if (revision)
        m_treeOrders[scene] = {revision, m_holdersGeneration, out};
    return out;
}

// --- compile and run ----------------------------------------------------------------------------

std::shared_ptr<const Program> Host::parse(const Holder &h, const QByteArray &source, CompileResult *result)
{
    CompileOptions o;
    o.sceneScript = h.sceneScript;
    o.selfName = "$script_plugin_" + QByteArray::number(h.plugin);
    if (!h.sceneScript)
        if (Instance *s = sceneInstance(h.scene))
            o.sceneProgram = s->program;
    // Holders with the same source share one program (the users' scenes run
    // hundreds of copies of a script: one copy of its code stays in the
    // cache). Programs are immutable once compiled; `this` is the instance's.
    QByteArray key(1, h.sceneScript ? 's' : 'c');
    key += source;
    *result = CompileResult{};
    if (auto it = m_programs.constFind(key); it != m_programs.constEnd()) {
        std::shared_ptr<const Program> shared = it->program.lock();
        if (shared && (it->hadScene ? it->sceneProgram.lock() == o.sceneProgram && o.sceneProgram : !o.sceneProgram))
            return shared;
    }
    CompileError e;
    std::shared_ptr<Program> p = compileScript(source, o, &e);
    if (p) {
        if (m_programs.size() > 4096)
            m_programs.clear();
        m_programs.insert(key, {p, o.sceneProgram, o.sceneProgram != nullptr});
    }
    if (!p) {
        result->ok = false;
        result->message = e.message;
        result->positioned = e.positioned;
        result->line0 = e.positioned ? e.pos.line - 1 : 0;
        result->col0 = e.positioned ? e.pos.col - 1 : 0;
    }
    return p;
}

CompileResult Host::check(const Holder &h, const QByteArray &source)
{
    CompileResult r;
    parse(h, source, &r);
    return r;
}

CompileResult Host::compile(Holder &h, const QByteArray &source)
{
    destroyInstance(h);
    CompileResult r;
    std::shared_ptr<const Program> p = parse(h, source, &r);
    h.last = r;
    h.compiled = true;
    if (!p) {
        h.status = Status::Error;
        return r;
    }
    h.goodSource = source;
    h.status = Status::Running;
    initialise(h, p);
    if (h.instance)
        finishInit(*h.instance, nullptr);
    return r;
}

void Host::initialise(Holder &h, std::shared_ptr<const Program> program)
{
    auto inst = std::make_shared<Instance>();
    inst->host = this;
    inst->holder = &h;
    inst->program = std::move(program);
    inst->scene = h.scene;
    inst->self = h.sceneScript ? m_model->sceneRef(h.owner) : m_model->containerRef(h.owner);
    for (const GlobalVar &g : inst->program->globals)
        inst->globals.push_back(defaultValue(g.type));
    h.instance = inst;
    h.status = Status::Running;
    // VR§3.1 step 1: globals and top-level statements; step 2: OnInitParameters.
    call(*inst, inst->program->init, {});
    if (!inst->alive)
        return;
    inst->registering = true;
    callback(*inst, Callback::OnInitParameters);
    inst->registering = false;
}

void Host::finishInit(Instance &inst, const QList<StoredParameter> *stored)
{
    std::shared_ptr<Instance> keep = inst.holder ? inst.holder->instance : nullptr;
    if (!inst.alive)
        return;
    // Step 3: values (defaults, or the stored ones matched by name and
    // stored type, without clamping: VP§2.2, VSG§3.6, §4.3).
    if (stored)
        for (Parameter &p : inst.params)
            for (const StoredParameter &s : *stored) {
                if (s.name != p.name || s.type != p.storedType())
                    continue;
                if (p.isInt())
                    p.value = Value::fromInt(qint32(s.integer));
                else if (p.isFloat())
                    p.value = Value::fromDouble(double(float(s.real)));
                else if (p.kind == Parameter::Bool)
                    p.value = Value::fromBool(s.integer != 0);
                else if (p.kind == Parameter::Color)
                    p.value = Value::fromColor(s.color[0] / 255.0, s.color[1] / 255.0, s.color[2] / 255.0, s.color[3] / 255.0);
                else if (p.kind == Parameter::Container) {
                    const qint64 c = s.text.isEmpty() ? 0 : m_model->containerByPath(inst.scene, s.text);
                    p.value = Value::fromObject({c, 0});
                } else if (p.isText() && p.kind != Parameter::Label)
                    p.value = Value::fromString(s.text); // a label keeps its text (VSG§4.3)
                break;
            }
    // Step 4: OnInit; step 5: OnParameterChanged for every parameter.
    callback(inst, Callback::OnInit);
    const QList<Parameter> params = inst.params;
    for (const Parameter &p : params) {
        if (!inst.alive)
            return;
        callback(inst, Callback::OnParameterChanged, {Value::fromString(p.name)});
    }
}

void Host::stop(Holder &h)
{
    destroyInstance(h);
    h.status = Status::Editing;
    if (h.sceneScript)
        for (Holder *c : holdersOf(h.scene))
            if (!c->sceneScript && c->instance) {
                destroyInstance(*c);
                c->status = Status::Editing;
            }
}

void Host::cancel(Holder &h)
{
    // VR§1: drop the edited source, run the last good one (empty if none) [I].
    const QByteArray src = h.goodSource;
    compile(h, src);
}

void Host::compileAll(qint64 scene, const std::function<QByteArray(qint64)> &source, QList<Holder *> *changed)
{
    // VR§3.2 [V m03_compile_all]: a RUNNING holder is left alone (instance, values, old code).
    QList<Holder *> hs;
    for (Holder *h : holdersOf(scene))
        if (!h->sceneScript && !(h->instance && h->status == Status::Running))
            hs << h;
    std::sort(hs.begin(), hs.end(), [](const Holder *a, const Holder *b) { return a->order < b->order; });
    QList<Holder *> started;
    for (Holder *h : std::as_const(hs)) {
        destroyInstance(*h);
        CompileResult r;
        std::shared_ptr<const Program> p = parse(*h, source(h->owner), &r);
        h->last = r;
        h->compiled = true;
        if (changed)
            *changed << h;
        if (!p) {
            h->status = Status::Error;
            continue;
        }
        h->goodSource = source(h->owner);
        initialise(*h, p);
        started << h;
    }
    for (Holder *h : std::as_const(started))
        if (h->instance)
            finishInit(*h->instance, nullptr);
}

void Host::stopAll(qint64 scene, QList<Holder *> *changed)
{
    for (Holder *h : holdersOf(scene))
        if (!h->sceneScript && (h->instance || h->status != Status::Editing)) {
            if (changed && h->instance)
                *changed << h;
            destroyInstance(*h);
            h->status = Status::Editing;
        }
}

void Host::loadScene(qint64 scene, const QList<Stored> &scripts)
{
    m_maps[scene]; // the scene map exists from the load on
    QHash<qint64, const Stored *> byOwner;
    const Stored *sceneScript = nullptr;
    for (const Stored &s : scripts) {
        Holder &h = ensureHolder(s.owner, scene, s.sceneScript, s.plugin);
        h.status = Status::Editing;
        h.last = CompileResult{};
        h.compiled = false;
        h.entry = s.hasEntry;
        if (s.sceneScript)
            sceneScript = &s;
        else
            byOwner.insert(s.owner, &s);
    }
    auto start = [&](const Stored &s) -> bool {
        Holder &h = *m_holders.value(s.owner);
        CompileResult r;
        std::shared_ptr<const Program> p = parse(h, s.source, &r);
        if (!p) {
            // VP§4: a stored running script that no longer compiles.
            h.last = r;
            h.status = Status::Error;
            return false;
        }
        h.goodSource = s.source;
        initialise(h, p);
        return h.instance != nullptr;
    };
    // VR§3.3: containers steps 1–2 in tree pre-order, the scene script 1–5,
    // containers 3–5, the scene's OnPostLoad.
    QList<Holder *> containers;
    for (qint64 c : m_model->preorder(scene))
        if (const Stored *s = byOwner.value(c); s && s->running)
            containers << m_holders.value(c);
    // The scene script's globals come first: container scripts bind Scene.<member> to its program.
    std::shared_ptr<Instance> sceneInst;
    if (sceneScript && sceneScript->running) {
        Holder &h = *m_holders.value(sceneScript->owner);
        CompileResult r;
        std::shared_ptr<const Program> p = parse(h, sceneScript->source, &r);
        if (p) {
            h.goodSource = sceneScript->source;
            // Created now, initialised in step 2.
            auto inst = std::make_shared<Instance>();
            inst->host = this;
            inst->holder = &h;
            inst->program = p;
            inst->scene = scene;
            inst->self = m_model->sceneRef(h.owner);
            for (const GlobalVar &g : p->globals)
                inst->globals.push_back(defaultValue(g.type));
            h.instance = inst;
            h.status = Status::Running;
            sceneInst = inst;
        } else {
            h.last = r;
            h.status = Status::Error;
        }
    }
    QList<Holder *> started;
    for (Holder *h : std::as_const(containers))
        if (start(*byOwner.value(h->owner)))
            started << h;
    if (sceneInst && sceneInst->alive) {
        call(*sceneInst, sceneInst->program->init, {});
        if (sceneInst->alive) {
            sceneInst->registering = true;
            callback(*sceneInst, Callback::OnInitParameters);
            sceneInst->registering = false;
            finishInit(*sceneInst, &sceneScript->params);
        }
    }
    for (Holder *h : std::as_const(started))
        if (h->instance)
            finishInit(*h->instance, &byOwner.value(h->owner)->params);
    if (sceneInst && sceneInst->alive)
        callback(*sceneInst, Callback::OnPostLoad);
}

// --- events -----------------------------------------------------------------------------------

void Host::sceneSaving(qint64 scene, bool post)
{
    const Callback cb = post ? Callback::OnScenePostSave : Callback::OnScenePreSave;
    if (Instance *s = sceneInstance(scene))
        callback(*s, cb);
    for (Holder *h : containerHoldersInTree(scene))
        if (h->instance && h->instance->alive)
            callback(*h->instance, cb);
}

void Host::sceneClosing(qint64 scene)
{
    if (Instance *s = sceneInstance(scene))
        callback(*s, Callback::OnSceneClose);
    for (Holder *h : containerHoldersInTree(scene))
        if (h->instance && h->instance->alive)
            callback(*h->instance, Callback::OnSceneClose);
    for (Holder *h : holdersOf(scene))
        destroyHolder(h->owner);
    m_maps.remove(scene);
}

bool Host::hasPerField(qint64 scene) const
{
    for (const auto &h : m_holderStore)
        if (h->scene == scene && h->instance && h->instance->alive && h->instance->program->usesPerField())
            return true;
    return false;
}

bool Host::hasRunning(qint64 scene) const
{
    for (const auto &h : m_holderStore)
        if (h->scene == scene && h->instance && h->instance->alive && (h->instance->program->usesPerField() || !h->instance->params.isEmpty()))
            return true;
    return false;
}

void Host::tick(qint64 scene)
{
    if (!hasPerField(scene))
        return;
    if (Instance *s = sceneInstance(scene); s && s->program->usesPerField())
        callback(*s, Callback::OnExecPerField);
    for (Holder *h : containerHoldersInTree(scene))
        if (h->instance && h->instance->alive && h->instance->program->usesPerField())
            callback(*h->instance, Callback::OnExecPerField);
}

// --- the VM's entry points ------------------------------------------------------------------------

Value Host::call(Instance &inst, const Proc *proc, const QList<Value> &args, bool *aborted)
{
    if (aborted)
        *aborted = false;
    if (!inst.alive)
        return {};
    std::shared_ptr<Instance> keep = inst.holder && inst.holder->instance.get() == &inst ? inst.holder->instance : nullptr;
    struct Current {
        Instance *&at;
        Instance *was;
        ~Current() { at = was; }
    } current{m_current, m_current};
    m_current = &inst;
    Exec &x = *m_exec;
    const bool outermost = x.depth == 0;
    if (outermost)
        x.deadlineNs = m_watchdogMs > 0 ? Exec::nowNs() + qint64(m_watchdogMs) * 1000000 : 0;
    const int n = proc->nSlots;
    if (x.top + n > int(x.stack.size()))
        return {};
    Value *base = x.stack.data() + x.top;
    x.top += n;
    for (qsizetype i = 0; i < proc->params.size(); ++i) {
        const ProcParam &p = proc->params[i];
        Value v = i < args.size() ? args[i] : defaultValue(p.type);
        if (p.byRef) {
            base[p.temp] = std::move(v);
            base[p.slot] = Value::fromRef(&base[p.temp]);
        } else {
            base[p.slot] = std::move(v);
        }
    }
    Value result;
    try {
        result = runProc(x, &inst, proc, base);
    } catch (const ScriptAbort &a) {
        if (aborted)
            *aborted = true;
        stopAborted(a.instance ? a.instance : &inst, a, proc->name);
    }
    for (int i = 0; i < n; ++i)
        base[i].clear();
    x.top -= n;
    if (outermost)
        x.deadlineNs = 0;
    return result;
}

bool Host::callback(Instance &inst, Callback cb, const QList<Value> &args)
{
    if (!inst.alive)
        return false;
    const int i = inst.program->callbacks[int(cb)];
    if (i < 0)
        return false;
    call(inst, inst.program->procs[size_t(i)], args);
    return true;
}

void Host::stopAborted(Instance *inst, const ScriptAbort &a, const QByteArray &callback)
{
    Holder *h = inst->holder;
    if (!h || h->instance.get() != inst)
        return;
    if (a.reason == ScriptAbort::Watchdog) {
        // VR§8.4 (deviation D1).
        h->last.ok = false;
        h->last.positioned = true;
        h->last.line0 = qMax(0, a.pos.line - 1);
        h->last.col0 = qMax(0, a.pos.col - 1);
        h->last.message = "script stopped: time limit exceeded in " + callback;
        h->status = Status::Error;
        qCWarning(lcScript).noquote() << m_model->describe(h->owner) << ": script stopped by the watchdog";
    } else {
        // VL§10: the call depth stop leaves the script EDITING without a message.
        h->status = Status::Editing;
    }
    destroyInstance(*h);
    if (onStopped)
        onStopped(*h);
}

Value Host::dynamicCall(Instance &caller, ObjRef target, const QByteArray &lowerName, QList<Value> args)
{
    Q_UNUSED(caller);
    Instance *inst = instanceOf(target.handle);
    if (!inst)
        return {};
    const Proc *p = procByName(*inst->program, lowerName);
    if (!p || p->params.size() != args.size())
        return {};
    // VL§9.3: arguments by the implicit conversions only.
    for (qsizetype i = 0; i < args.size(); ++i) {
        const Type *t = p->params[i].type;
        Value &v = args[i];
        switch (t->kind) {
        case TK::Integer:
            if (v.kind() != VK::Int)
                return {};
            break;
        case TK::Double:
            if (v.kind() == VK::Int)
                v = Value::fromDouble(v.i());
            else if (v.kind() != VK::Double)
                return {};
            break;
        case TK::Boolean:
            if (v.kind() != VK::Bool)
                return {};
            break;
        case TK::String:
        case TK::Text:
            if (v.kind() != VK::String)
                return {};
            break;
        case TK::Variant:
            break;
        default:
            break;
        }
    }
    return call(*inst, p, args);
}

// --- parameters ---------------------------------------------------------------------------------

namespace {

QByteArray colorBytes(const Value &c)
{
    if (c.kind() != VK::Color)
        return {};
    const auto &k = c.color();
    return f6(k[0]) + ' ' + f6(k[1]) + ' ' + f6(k[2]) + ' ' + f6(k[3]);
}

// A number token of a SET ("C"-locale prefix parse; false when nothing parsed).
bool parseNumber(const QByteArray &argIn, double *out)
{
    bool parsed = false;
    *out = cStrtod(argIn.trimmed(), &parsed);
    return parsed;
}

// Tcl-braced plain form of DATA GET (VSG§1.2: `{ {x} 1 1 1 }`).
QByteArray braced(const QByteArray &s)
{
    return '{' + s + '}';
}

QByteArray quotedList(const QList<QByteArray> &l)
{
    QByteArray out;
    for (const QByteArray &e : l)
        out += ' ' + quoteEscaped(e);
    return out;
}

// One descriptor `{ "<name>" "<label>" <TYPE> … }` (VSG§1.1).
QByteArray descriptor(const Parameter &p, const Parameter::Range &r)
{
    const QByteArray head = "{ " + quoteEscaped(p.name) + ' ' + quoteEscaped(p.label) + ' ';
    auto n = [](qint64 v) { return QByteArray::number(v); };
    auto num = [](double d) { return QByteArray::number(qint64(d)); };
    switch (p.kind) {
    case Parameter::Int:
        return head + "INT  " + n(r.def.toInt()) + ' ' + num(r.min) + ' ' + num(r.max) + " }";
    case Parameter::Float:
        return head + "FLOAT " + f6(r.def.toDouble()) + ' ' + f6(r.min) + ' ' + f6(r.max) + " }";
    case Parameter::String:
        return head + "STRING " + quoteEscaped(r.def.str()) + ' ' + n(p.width) + ' ' + n(p.maxLength) + ' ' + quoteEscaped(p.charset) + " }";
    case Parameter::Bool:
        return head + "BOOL  " + QByteArray(r.def.b() ? "1" : "0") + " 0 1 }";
    case Parameter::Color: {
        // Packed 0xAABBGGRR of the byte colour (VR§5.1).
        const auto &c = r.def.color();
        quint32 packed = 0;
        for (int i = 0; i < 4; ++i)
            packed |= quint32(qBound(0, int(std::lround(c[size_t(i)] * 255.0)), 255)) << (8 * i);
        return head + "COLOR " + n(packed) + " 0 0 }";
    }
    case Parameter::Container:
        return head + "CONTAINER \"\" }";
    case Parameter::Text:
        return "{ " + quoteEscaped(p.name) + " \"\" TEXT " + quoteEscaped(r.def.str()) + ' ' + n(p.width) + ' ' + n(p.height) + " }";
    case Parameter::Image:
        return head + "IMAGE \"\" }";
    case Parameter::List:
        return head + "LIST " + n(r.def.toInt()) + ' ' + n(p.width) + ' ' + n(p.height) + quotedList(r.entries) + " }";
    case Parameter::DropDown:
        return head + "DROPDOWN " + n(r.def.toInt()) + ' ' + n(p.width) + ' ' + n(p.height) + quotedList(r.entries) + " }";
    case Parameter::HList:
        return head + "HLIST " + n(r.def.toInt()) + ' ' + quoteEscaped(p.separator) + ' ' + n(p.width) + ' ' + n(p.height)
               + quotedList(r.entries) + " }";
    case Parameter::SliderInt:
        return head + "SLIDER_INT " + n(r.def.toInt()) + ' ' + num(r.min) + ' ' + num(r.max) + ' ' + n(p.width) + " }";
    case Parameter::SliderFloat:
        return head + "SLIDER_FLOAT " + f6(r.def.toDouble()) + ' ' + f6(r.min) + ' ' + f6(r.max) + ' ' + n(p.width) + " }";
    case Parameter::Label:
        return head + "INFO_MESSAGE " + quoteEscaped(p.label) + ' ' + n(p.width) + ' ' + n(p.height) + " }";
    case Parameter::Radio:
        return head + "RADIO " + n(r.def.toInt()) + quotedList(r.entries) + " }";
    case Parameter::Separator:
        return head + "SEPARATOR }";
    case Parameter::Spacer:
        return "{ " + quoteEscaped(p.name) + " \"\" SPACER " + n(p.pixels) + " }";
    case Parameter::File:
        // File, path, filter: the order P§11.3 measured on a plugin (the
        // engine's script probe had both empty, VSG-Q3 [I]).
        return head + "FILE " + quoteEscaped(p.fileName) + ' ' + quoteEscaped(p.filePath) + ' ' + quoteEscaped(p.filter) + " }";
    case Parameter::Dir:
        return head + "DIR " + quoteEscaped(r.def.str()) + " }";
    case Parameter::PushButton:
        return head + "PUSHBUTTON }";
    case Parameter::Info:
        return "{ \"info\" \"\" INFO " + quoteEscaped(r.def.str()) + " }";
    }
    return {};
}

// The value as the stored kind holds it: an Int, an f32 Double, a Bool, …
Value coerce(const Parameter &p, const Value &v)
{
    if (p.isInt())
        return Value::fromInt(v.kind() == VK::String ? cAtoi(v.str()) : v.toInt());
    if (p.isFloat())
        return Value::fromDouble(double(float(v.kind() == VK::String ? cStrtod(v.str()) : v.toDouble())));
    switch (p.kind) {
    case Parameter::Bool:
        return Value::fromBool(v.kind() == VK::Bool ? v.b() : v.toInt() != 0);
    case Parameter::Color:
        return v.kind() == VK::Color ? v : Value::fromColor(0, 0, 0, 0);
    case Parameter::Container:
        return v.kind() == VK::Object ? Value::fromObject({v.obj().handle, 0}) : Value::fromObject({});
    default:
        break;
    }
    if (p.isText()) {
        QByteArray s = v.kind() == VK::String ? v.str() : fcstr(v);
        if (p.kind == Parameter::String && p.maxLength > 0 && s.size() > p.maxLength)
            s.truncate(p.maxLength); // VSG§1.2, §1.5: truncated, also from the script
        return Value::fromString(s);
    }
    return v;
}

} // namespace

QByteArray Host::parameterText(Holder &h, const QByteArray &name, bool *found)
{
    *found = false;
    if (!h.instance)
        return {};
    Parameter *p = h.instance->param(name);
    if (!p || !p->hasValue())
        return {}; // buttons, separators, spacers, info: invalid command GET
    *found = true;
    const Value &v = p->value;
    if (p->isInt())
        return QByteArray::number(v.toInt());
    if (p->isFloat())
        return cformat("%g", double(float(v.toDouble())));
    switch (p->kind) {
    case Parameter::Bool:
        return v.b() ? "1" : "0";
    case Parameter::Container:
        return v.obj().handle ? '#' + QByteArray::number(v.obj().handle) : QByteArray();
    case Parameter::Color:
        return colorBytes(v);
    default:
        return v.kind() == VK::String ? v.str() : fcstr(v);
    }
}

Host::SetResult Host::setParameter(Holder &h, const QByteArray &name, const QByteArray &arg)
{
    if (!h.instance)
        return SetResult::InvalidCommand;
    std::shared_ptr<Instance> inst = h.instance;
    Parameter *p = inst->param(name);
    if (!p || !p->hasValue())
        return SetResult::InvalidCommand;
    Value nv;
    bool clamped = false;
    if (p->isInt()) {
        double d = 0;
        if (!parseNumber(arg, &d))
            return SetResult::InternalError; // "abc", a RADIO label (VSG§1.2)
        qint64 i = qint64(d); // truncated (7.6 → 7)
        qint64 lo = qint64(p->cur.min), hi = qint64(p->cur.max);
        if (p->isIndex()) {
            lo = 0;
            hi = qMax<qint64>(0, p->cur.entries.size() - 1);
        }
        const qint64 b = qBound(lo, i, hi);
        clamped = b != i;
        nv = Value::fromInt(qint32(b));
    } else if (p->isFloat()) {
        double d = 0;
        if (!parseNumber(arg, &d))
            return SetResult::InternalError;
        nv = Value::fromDouble(double(float(qBound(p->cur.min, d, p->cur.max)))); // VR§5.2: stored as f32
    } else {
        switch (p->kind) {
        case Parameter::Bool: {
            // `1`/`true` → 1, everything else (`0`, `2`) → 0 (VSG§1.2).
            const QByteArray t = arg.trimmed().toLower();
            nv = Value::fromBool(t == "1" || t == "true");
            break;
        }
        case Parameter::Container: {
            const QByteArray t = arg.trimmed();
            nv = Value::fromObject({t.startsWith('#') ? t.mid(1).toLongLong() : 0, 0});
            break;
        }
        case Parameter::Color: {
            // Bytes r g b a (P§1.4); missing components are 0; a token with a
            // decimal point is a 0..1 fraction (0.5 → 128, VSG-Q4 [I]).
            const QList<QByteArray> w = arg.simplified().split(' ');
            auto comp = [&](int i) {
                const QByteArray t = w.value(i);
                if (t.isEmpty())
                    return 0.0;
                const double d = cStrtod(t);
                const double byte = t.contains('.') ? std::lround(d * 255.0) : std::trunc(d);
                return qBound(0.0, byte, 255.0) / 255.0;
            };
            nv = Value::fromColor(comp(0), comp(1), comp(2), comp(3));
            break;
        }
        default:
            nv = coerce(*p, Value::fromString(arg)); // verbatim, quotes included (VR§5.2); STRING truncated
            break;
        }
    }
    // OnParameterChanged when the stored value changed; LIST/HLIST also on a
    // clamped SET, IMAGE on every SET (VSG§1.2).
    const bool fire = !p->value.sameAs(nv) || ((p->kind == Parameter::List || p->kind == Parameter::HList) && clamped)
                      || p->kind == Parameter::Image;
    p->value = nv;
    // OnGuiStatus follows the change callback; an unchanged SET calls
    // neither (a02: `d SET 5` on a stored 0.2 with max 0.2).
    if (fire) {
        changed(*inst, name);
        if (inst->alive)
            callback(*inst, Callback::OnGuiStatus);
    }
    return SetResult::Ok;
}

bool Host::setParameterValue(Instance &inst, const QByteArray &name, const Value &v)
{
    Parameter *p = inst.param(name);
    if (!p || !p->hasValue())
        return false;
    // No clamping (VSG§1.5): INT 99 on 0…10 stays 99.
    Value nv = p->kind == Parameter::Color && v.kind() == VK::Color
                   ? Value::fromColor(std::lround(v.color()[0] * 255.0) / 255.0, std::lround(v.color()[1] * 255.0) / 255.0,
                                      std::lround(v.color()[2] * 255.0) / 255.0, std::lround(v.color()[3] * 255.0) / 255.0)
                   : coerce(*p, v);
    if (p->value.sameAs(nv))
        return true;
    p->value = nv;
    std::shared_ptr<Instance> keep = inst.holder && inst.holder->instance.get() == &inst ? inst.holder->instance : nullptr;
    changed(inst, name);
    return true;
}

Value Host::getParameterValue(Instance &inst, const QByteArray &name, const Type *type)
{
    const Parameter *p = inst.param(name);
    if (!p || !p->hasValue() || p->value.isEmpty())
        return defaultValue(type);
    const Value &v = p->value;
    switch (type->kind) {
    case TK::Integer:
        if (p->isFloat()) {
            // The f32 bit pattern (−0.25 → −1098907648, VSG§1.5).
            const float f = float(v.toDouble());
            qint32 bits = 0;
            std::memcpy(&bits, &f, sizeof bits);
            return Value::fromInt(bits);
        }
        if (p->isText())
            return Value::fromInt(cAtoi(v.str()));
        return Value::fromInt(v.toInt());
    case TK::Double:
        if (p->isInt()) {
            // The int bits read as an f32 (4 → 5.6e-45, "0.0000") [I].
            const qint32 i = v.toInt();
            float f = 0;
            std::memcpy(&f, &i, sizeof f);
            return Value::fromDouble(double(f));
        }
        if (p->isText())
            return Value::fromDouble(cStrtod(v.str()));
        return Value::fromDouble(v.toDouble());
    case TK::Boolean:
        return v.kind() == VK::Bool ? v : Value::fromBool(v.toInt() != 0);
    case TK::String:
        if (p->isIndex())
            return Value::fromString({}); // VSG§1.5: "" for the index kinds
        return v.kind() == VK::String ? v : Value::fromString(fcstr(v));
    case TK::Color:
        return v.kind() == VK::Color ? v : defaultValue(type);
    case TK::Object:
        return v.kind() == VK::Object && v.obj().handle ? Value::fromObject(m_model->containerRef(v.obj().handle)) : defaultValue(type);
    default:
        return defaultValue(type);
    }
}

void Host::changed(Instance &inst, const QByteArray &name)
{
    callback(inst, Callback::OnParameterChanged, {Value::fromString(name)});
}

bool Host::pushButton(Holder &h, const QByteArray &name)
{
    if (!h.instance)
        return false;
    Parameter *p = h.instance->param(name);
    if (!p || p->kind != Parameter::PushButton)
        return false;
    // VSG§3.5: OnGuiStatus around the action; ENABLED is not checked (VSG§1.2).
    std::shared_ptr<Instance> inst = h.instance;
    const int id = p->buttonId;
    callback(*inst, Callback::OnGuiStatus);
    if (inst->alive)
        callback(*inst, Callback::OnExecAction, {Value::fromInt(id)});
    if (inst->alive)
        callback(*inst, Callback::OnGuiStatus);
    return true;
}

bool Host::pushButtonNested(Instance &inst, const QByteArray &name)
{
    Parameter *p = inst.param(name);
    if (!p || p->kind != Parameter::PushButton)
        return false;
    callback(inst, Callback::OnExecAction, {Value::fromInt(p->buttonId)});
    return true;
}

void Host::guiStatus(Holder &h)
{
    if (std::shared_ptr<Instance> inst = h.instance; inst && inst->alive)
        callback(*inst, Callback::OnGuiStatus);
}

QByteArray Host::parameterDescriptors(Holder &h, bool dynamic)
{
    if (!h.instance)
        return {};
    QByteArray out;
    for (const Parameter &p : std::as_const(h.instance->params))
        if (!p.hidden)
            out += descriptor(p, dynamic ? p.cur : p.reg) + ' ';
    return out;
}

QByteArray Host::dataEntry(const Parameter &p, bool escaped)
{
    const auto bit = [](bool b) { return b ? '1' : '0'; };
    if (p.kind == Parameter::Info)
        return QByteArray("{ {} ") + bit(p.show) + '}';
    if (!p.hasValue())
        return QByteArray("{ - ") + bit(p.enabled) + ' ' + bit(p.show) + " }";
    const Value &v = p.value;
    QByteArray value;
    if (p.isInt())
        value = QByteArray::number(v.toInt());
    else if (p.isFloat())
        value = f6(v.toDouble());
    else if (p.kind == Parameter::Bool)
        value = v.b() ? "1" : "0";
    else if (p.kind == Parameter::Color)
        value = colorBytes(v);
    else {
        const QByteArray s = p.kind == Parameter::Container ? (v.obj().handle ? '#' + QByteArray::number(v.obj().handle) : QByteArray())
                                                            : (v.kind() == VK::String ? v.str() : fcstr(v));
        value = escaped ? quoteEscaped(s) : braced(s);
    }
    QByteArray out = "{ " + value + ' ' + bit(p.enabled) + ' ' + bit(p.show) + ' ' + bit(p.update) + ' ';
    if (p.dynamic)
        out += descriptor(p, p.cur) + ' '; // the current descriptor inline (VSG§2.1)
    return out + '}';
}

QByteArray Host::parameterValues(Holder &h, bool escaped)
{
    QByteArray out;
    if (!h.instance)
        return out;
    for (const Parameter &p : std::as_const(h.instance->params)) {
        if (p.hidden)
            continue;
        if (!out.isEmpty())
            out += "  ";
        out += dataEntry(p, escaped);
    }
    return out.isEmpty() ? out : out + ' ';
}

QByteArray Host::infoText(Holder &h, bool *found)
{
    *found = false;
    if (!h.instance)
        return {};
    for (const Parameter &p : std::as_const(h.instance->params))
        if (p.kind == Parameter::Info) {
            *found = true;
            return p.reg.def.str();
        }
    return {};
}

void Host::guiCall(Instance &inst, const QByteArray &call, const QByteArray &name, const QList<Value> &args)
{
    // VSG§2.2: the flags are created after OnInitParameters.
    if (inst.registering || !inst.alive)
        return;
    if (call == "SendGuiRefresh") {
        m_model->engineCommand("PLUGIN_EDITOR RECOMPUTE");
        return;
    }
    Parameter *p = inst.param(name);
    if (!p)
        return; // unknown names: nothing, no error
    const bool on = args.value(0).toInt() != 0;
    if (call == "SendGuiStatus") {
        p->enabled = on;
    } else if (call == "SendGuiParameterShow") {
        p->show = on;
    } else if (call == "SendGuiParameterUpdate") {
        p->update = on;
        m_model->engineCommand("PLUGIN_EDITOR RECOMPUTE_PARAMETER " + p->name + dataEntry(*p));
    } else if (call == "UpdateGuiParameterIntDefMinMax") {
        if (p->kind != Parameter::Int && p->kind != Parameter::SliderInt)
            return;
        // The value is not clamped; later SETs use the new range.
        p->cur.def = Value::fromInt(args.value(0).toInt());
        p->cur.min = args.value(1).toInt();
        p->cur.max = args.value(2).toInt();
        p->dynamic = true;
        changed(inst, p->name);
    } else if (call == "UpdateGuiParameterDoubleDefMinMax") {
        if (!p->isFloat())
            return;
        p->cur.def = Value::fromDouble(double(float(args.value(0).toDouble())));
        p->cur.min = float(args.value(1).toDouble());
        p->cur.max = float(args.value(2).toDouble());
        p->dynamic = true;
        p->value = Value::fromDouble(double(float(qBound(p->cur.min, p->value.toDouble(), p->cur.max)))); // clamped
        changed(inst, p->name);
    } else if (call == "UpdateGuiParameterEntries") {
        if (p->kind != Parameter::List && p->kind != Parameter::DropDown && p->kind != Parameter::HList)
            return;
        QList<QByteArray> entries;
        const Value &a = args.value(0);
        if (a.kind() == VK::Array)
            for (const Value &e : a.array().items)
                entries << (e.kind() == VK::String ? e.str() : fcstr(e));
        p->cur.entries = entries;
        p->cur.def = Value::fromInt(0);
        p->dynamic = true;
        p->value = Value::fromInt(0); // reset to 0; the callback runs twice (VSG§2.1)
        const QByteArray n = p->name;
        changed(inst, n);
        if (inst.alive)
            changed(inst, n);
    }
}

QList<StoredParameter> Host::stored(const QList<Parameter> &params, ScriptModel *model)
{
    QList<StoredParameter> out;
    for (const Parameter &p : params) {
        StoredParameter s;
        s.name = p.name;
        s.type = p.storedType();
        const Value &v = p.value;
        if (p.isInt()) {
            s.integer = v.toInt();
        } else if (p.isFloat()) {
            s.real = v.toDouble();
        } else if (p.kind == Parameter::Bool) {
            s.integer = v.b() ? 1 : 0;
        } else if (p.kind == Parameter::Color) {
            for (int i = 0; i < 4; ++i)
                s.color[size_t(i)] = quint8(qBound(0, int(std::lround(v.color()[size_t(i)] * 255.0)), 255));
        } else if (p.kind == Parameter::Container) {
            s.text = v.obj().handle ? model->containerPath(v.obj().handle) : QByteArray();
        } else if (p.isText() && p.kind != Parameter::Label) {
            s.text = v.kind() == VK::String ? v.str() : fcstr(v);
        }
        out << s;
    }
    return out;
}

QList<StoredParameter> Host::storedParameters(Holder &h)
{
    // VSG§4.1: every registration in order, hidden ones and `info` included.
    if (!h.instance)
        return {};
    return stored(h.instance->params, m_model);
}

QList<StoredParameter> Host::storedParametersFor(Holder &h, const QByteArray &source)
{
    if (!h.instance || source == h.goodSource)
        return storedParameters(h);
    // VSG§4.2: the edited source's registrations, from a throw-away instance
    // (its OnInitParameters only); on a compile error the running block.
    CompileResult r;
    std::shared_ptr<const Program> program = parse(h, source, &r);
    if (!program)
        return storedParameters(h);
    auto scratch = std::make_shared<Instance>();
    scratch->host = this;
    scratch->holder = &h;
    scratch->program = program;
    scratch->scene = h.scene;
    scratch->self = h.sceneScript ? m_model->sceneRef(h.owner) : m_model->containerRef(h.owner);
    for (const GlobalVar &g : program->globals)
        scratch->globals.push_back(defaultValue(g.type));
    call(*scratch, program->init, {});
    if (scratch->alive) {
        scratch->registering = true;
        callback(*scratch, Callback::OnInitParameters);
        scratch->registering = false;
    }
    QList<Parameter> merged = scratch->params;
    scratch->alive = false;
    for (Parameter &p : merged)
        if (const Parameter *old = h.instance->param(p.name); old && old->storedType() == p.storedType())
            p.value = old->value;
    return stored(merged, m_model);
}

void Host::channelCreated(Holder &h, const QByteArray &name)
{
    if (h.instance)
        if (Parameter *p = h.instance->param(name))
            p->animatedFresh = true;
}

bool Host::animatedValue(qint64 owner, const QByteArray &name, double value, Notify notify)
{
    Instance *inst = instanceOf(owner);
    Parameter *p = inst ? inst->param(name) : nullptr;
    if (!p)
        return false;
    Value nv;
    if (p->isFloat())
        nv = Value::fromDouble(double(float(value)));
    else if (p->isInt())
        nv = Value::fromInt(qint32(std::lround(value)));
    else if (p->kind == Parameter::Bool)
        nv = Value::fromBool(value != 0);
    else
        return false;
    // VR§5.3: the first evaluation after a channel was created calls the callback even when the
    // value did not change (c04 f01 "Cv=0@x50"); a key edit always calls it (VR§5.4).
    const bool call = notify == Notify::Always || (notify == Notify::IfChanged && (!p->value.sameAs(nv) || p->animatedFresh));
    if (notify != Notify::Never)
        p->animatedFresh = false;
    p->value = nv;
    if (!call)
        return false;
    std::shared_ptr<Instance> keep = inst->holder->instance;
    changed(*inst, name);
    return true;
}

bool Host::invoke(Holder &h, const QByteArray &procName, const QList<QByteArray> &args, QByteArray *reply)
{
    reply->clear();
    if (!h.instance)
        return true; // no instance: an empty reply (c02 e03_order)
    std::shared_ptr<Instance> inst = h.instance;
    const Proc *p = procByName(*inst->program, procName.toLower());
    if (!p)
        return false;
    // VC§3: CInt / CDbl / the string; missing arguments get the default.
    QList<Value> argv;
    for (qsizetype i = 0; i < p->params.size(); ++i) {
        const Type *t = p->params[i].type;
        if (i >= args.size()) {
            argv << defaultValue(t);
            continue;
        }
        const QByteArray &a = args[i];
        switch (t->kind) {
        case TK::Integer: argv << Value::fromInt(cAtoi(a)); break;
        case TK::Double: argv << Value::fromDouble(cStrtod(a)); break;
        case TK::Boolean: argv << Value::fromBool(a.trimmed().toLower() == "true" || cAtoi(a) != 0); break;
        case TK::String:
        case TK::Text:
        case TK::Variant: argv << Value::fromString(a); break;
        default: argv << defaultValue(t); break;
        }
    }
    const Value r = call(*inst, p, argv);
    if (p->isFunction)
        *reply = fcstr(r);
    return true;
}

// --- shared memory ----------------------------------------------------------------------------------

Value Host::mapGet(qint64 handle, const QByteArray &key) const
{
    auto it = m_maps.constFind(handle);
    return it == m_maps.cend() ? Value() : it->values.value(key);
}

void Host::mapSet(qint64 handle, const QByteArray &key, const Value &v, bool notify)
{
    SharedMap &m = m_maps[handle];
    auto it = m.values.find(key);
    const Value stored = v.kind() == VK::Ref ? *v.ref() : v;
    if (it != m.values.end()) {
        if (it->sameAs(stored))
            return; // VR§4.5: the same value again calls nothing
        *it = stored;
    } else {
        m.values.insert(key, stored);
    }
    if (notify && !m.subscribers.isEmpty())
        notifyMap(handle, key, false);
}

bool Host::mapDelete(qint64 handle, const QByteArray &key)
{
    auto mi = m_maps.find(handle);
    if (mi == m_maps.end() || !mi->values.remove(key))
        return false;
    if (!mi->subscribers.isEmpty())
        notifyMap(handle, key, true);
    return true;
}

void Host::mapClear(qint64 handle)
{
    auto mi = m_maps.find(handle);
    if (mi != m_maps.end())
        mi->values.clear();
}

void Host::mapSubscribe(qint64 handle, const std::shared_ptr<Instance> &inst, const QByteArray &key, bool on)
{
    SharedMap &m = m_maps[handle];
    for (qsizetype i = 0; i < m.subscribers.size(); ++i) {
        auto s = m.subscribers[i].instance.lock();
        if (!s || !s->alive || (s == inst && m.subscribers[i].key == key)) {
            m.subscribers.removeAt(i--);
        }
    }
    if (on)
        m.subscribers.append({inst, key});
}

void Host::notifyMap(qint64 handle, const QByteArray &key, bool deleted)
{
    const QList<SharedMap::Subscriber> subs = m_maps.value(handle).subscribers;
    const Types &t = Types::instance();
    const ObjRef mapRef{handle, t.cls("SharedMemory")->id};
    QList<Instance *> done;
    for (const SharedMap::Subscriber &s : subs) {
        std::shared_ptr<Instance> inst = s.instance.lock();
        if (!inst || !inst->alive || (!s.key.isEmpty() && s.key != key) || done.contains(inst.get()))
            continue;
        done << inst.get();
        callback(*inst, deleted ? Callback::OnSharedMemoryVariableDeleted : Callback::OnSharedMemoryVariableChanged,
                 {Value::fromObject(mapRef), Value::fromString(key)});
    }
}

// --- editor support ------------------------------------------------------------------------------

QByteArray Host::keywords()
{
    static const QByteArray k = resource("keywords.txt");
    return k;
}

QByteArray Host::symbols()
{
    static const QByteArray s = resource("symbols.txt");
    return s;
}

const QList<QPair<QByteArray, QByteArray>> &Host::callbackTable(bool sceneScript)
{
    static const QList<QPair<QByteArray, QByteArray>> container = parseCallbackTable(resource("getcallbacks_container.txt"));
    static const QList<QPair<QByteArray, QByteArray>> scene = parseCallbackTable(resource("getcallbacks_scene.txt"));
    return sceneScript ? scene : container;
}

QByteArray Host::callbacksGetText(bool sceneScript)
{
    if (!sceneScript) {
        static const QByteArray t = resource("callbacks_get_container.txt");
        return t;
    }
    QByteArray out;
    const auto &table = callbackTable(true);
    for (qsizetype i = 0; i < table.size(); ++i)
        out += "{{" + table[i].second + "} " + QByteArray::number(i) + "} ";
    return out;
}

QByteArray Host::functionsText(const Holder &h, const QByteArray &source, bool functionsGet)
{
    CompileResult r;
    std::shared_ptr<const Program> p = parse(h, source, &r);
    if (!p)
        return "ct_error";
    QByteArray out;
    for (size_t i = 0; i < p->procs.size(); ++i) {
        const QByteArray &n = p->procs[i]->name;
        out += functionsGet ? "{" + n + ' ' + n + '#' + QByteArray::number(qint64(i)) + "} "
                            : "{{" + n + "} " + QByteArray::number(qint64(i)) + "} ";
    }
    return out;
}

QByteArray Host::callbacksText(const Holder &h, const QByteArray &source)
{
    CompileResult r;
    std::shared_ptr<const Program> p = parse(h, source, &r);
    if (!p)
        return "ct_error";
    QByteArray out;
    const auto &table = callbackTable(h.sceneScript);
    for (qsizetype i = 0; i < table.size(); ++i) {
        const bool used = p->procIndex.contains(table[i].first.toLower());
        out += "{{" + table[i].first + "} {" + table[i].second + "} " + QByteArray::number(i) + ' ' + (used ? '1' : '0') + "} ";
    }
    return out;
}

QByteArray Host::dataText(const Holder &h, const QByteArray &source, const QByteArray &name)
{
    CompileResult r;
    parse(h, source, &r);
    const QByteArray running = h.status == Status::Running ? "1" : "0";
    if (r.ok)
        return '{' + name + "} 1.0 " + running + " {OK}";
    const QByteArray suffix = r.positioned ? " (" + QByteArray::number(r.line0 + 1) + '/' + QByteArray::number(r.col0 + 1) + ')' : QByteArray();
    return '{' + name + "} " + QByteArray::number(r.line0 + 1) + '.' + QByteArray::number(r.col0) + ' ' + running + " {Error: " + r.message
           + suffix + '}';
}

QByteArray Host::functionLocation(const Holder &h, const QByteArray &source, const QByteArray &name)
{
    CompileResult r;
    if (!parse(h, source, &r))
        return {};
    if (h.instance)
        if (const Proc *p = procByName(*h.instance->program, name.toLower()))
            return QByteArray::number(p->pos.line - 1) + ' ' + QByteArray::number(p->pos.col - 1);
    return "18446744073709551615 18446744073709551615";
}

} // namespace obc::vs
