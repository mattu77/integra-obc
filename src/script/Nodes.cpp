#include "Nodes.h"

#include "Bytecode.h"
#include "Format.h"
#include "Host.h"

#include <chrono>
#include <cmath>
#include <ctime>
#include <limits>

namespace obc::vs {

Program::~Program() = default;

Exec::Exec()
{
    stack.resize(1 << 16);
}

qint64 Exec::nowNs()
{
#ifdef CLOCK_MONOTONIC_COARSE
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC_COARSE, &ts);
    return qint64(ts.tv_sec) * 1000000000 + ts.tv_nsec;
#else
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
#endif
}

void backEdge(Frame &f)
{
    if (++f.x->ticks >= 1024) {
        f.x->ticks = 0;
        f.x->checkTime(f.inst, f.cur);
    }
}

void Exec::checkTime(Instance *inst, const Stmt *at)
{
    if (deadlineNs && nowNs() > deadlineNs)
        throw ScriptAbort{ScriptAbort::Watchdog, inst, at ? at->pos : Pos{}};
}

namespace {

QByteArray stringOf(const Value &v)
{
    return v.kind() == VK::String ? v.str() : v.kind() == VK::Ref ? stringOf(*v.ref()) : fcat(v);
}

} // namespace

void Expr::store(Frame &f, Value v) const
{
    if (Value *p = ref(f))
        *p = std::move(v);
}

Flow Block::exec(Frame &f) const
{
    for (const Stmt *s : stmts) {
        f.cur = s;
        const Flow fl = s->exec(f);
        if (fl != Flow::Normal)
            return fl;
    }
    return Flow::Normal;
}

// --- leaves ------------------------------------------------------------------------------

Value GlobalE::eval(Frame &f) const
{
    return f.inst->globals[index];
}
qint32 GlobalE::evalInt(Frame &f) const
{
    return f.inst->globals[index].i();
}
double GlobalE::evalDouble(Frame &f) const
{
    return f.inst->globals[index].d();
}
bool GlobalE::evalBool(Frame &f) const
{
    return f.inst->globals[index].b();
}
Value *GlobalE::ref(Frame &f) const
{
    return &f.inst->globals[index];
}

Value ThisE::eval(Frame &f) const
{
    return Value::fromObject(f.inst->self);
}

// --- conversions -------------------------------------------------------------------------

Value ConvertE::eval(Frame &f) const
{
    switch (conv) {
    case Conv::None:
        return x->eval(f);
    case Conv::IntToDouble:
        return Value::fromDouble(x->evalInt(f));
    case Conv::DoubleToInt:
    case Conv::BoolToInt:
    case Conv::StringToInt:
    case Conv::AnyToInt:
        return Value::fromInt(evalInt(f));
    case Conv::BoolToDouble:
    case Conv::StringToDouble:
    case Conv::AnyToDouble:
        return Value::fromDouble(evalDouble(f));
    case Conv::NumToBool:
        return Value::fromBool(x->evalDouble(f) != 0);
    case Conv::StringToBool: {
        const QByteArray s = x->eval(f).str().trimmed().toLower();
        return Value::fromBool(s == "true" || cAtoi(s) != 0);
    }
    case Conv::AnyToBool: {
        const Value v = x->eval(f);
        if (v.kind() == VK::Bool)
            return v;
        if (v.kind() == VK::String)
            return Value::fromBool(v.str().trimmed().toLower() == "true" || cAtoi(v.str()) != 0);
        return Value::fromBool(v.toDouble() != 0);
    }
    case Conv::IntToString:
        return Value::fromString(QByteArray::number(x->evalInt(f)));
    case Conv::DoubleToStringC:
        return Value::fromString(fcstr(x->evalDouble(f)));
    case Conv::DoubleToStringCat:
        return Value::fromString(fcat(x->evalDouble(f)));
    case Conv::BoolToStringC:
        return Value::fromString(x->evalBool(f) ? "1" : "0");
    case Conv::BoolToStringCat:
        return Value::fromString(x->evalBool(f) ? "true" : "false");
    case Conv::VertexToStringC:
    case Conv::AnyToStringC:
        return Value::fromString(fcstr(x->eval(f)));
    case Conv::VertexToStringCat:
    case Conv::AnyToStringCat:
        return Value::fromString(fcat(x->eval(f)));
    case Conv::DoubleToVertex: {
        const float d = float(x->evalDouble(f));
        return Value::fromVertex(d, d, d);
    }
    case Conv::IntToVertex: {
        const float d = float(x->evalInt(f));
        return Value::fromVertex(d, d, d);
    }
    case Conv::UuidToString: {
        const Value v = x->eval(f);
        QByteArray h = QByteArray(reinterpret_cast<const char *>(v.uuid().b.data()), 16).toHex().toUpper();
        return Value::fromString(h.left(8) + '-' + h.mid(8, 4) + '-' + h.mid(12, 4) + '-' + h.mid(16));
    }
    case Conv::UuidToBool: {
        const Value v = x->eval(f);
        bool any = false;
        for (quint8 b : v.uuid().b)
            any = any || b;
        return Value::fromBool(any);
    }
    case Conv::StringToUuid: {
        QByteArray s = x->eval(f).str();
        s.replace("-", "").replace("<", "").replace(">", "");
        auto *u = new UuidBox;
        const QByteArray b = QByteArray::fromHex(s);
        if (b.size() == 16)
            std::memcpy(u->b.data(), b.constData(), 16);
        return Value::fromBox(VK::Uuid, u);
    }
    }
    return {};
}

qint32 ConvertE::evalInt(Frame &f) const
{
    switch (conv) {
    case Conv::DoubleToInt:
        return truncToInt(x->evalDouble(f));
    case Conv::BoolToInt:
        return x->evalBool(f) ? 1 : 0;
    case Conv::StringToInt:
        return cAtoi(x->eval(f).str());
    case Conv::AnyToInt:
        return x->eval(f).toInt();
    case Conv::None:
        return x->evalInt(f);
    default:
        return eval(f).toInt();
    }
}

double ConvertE::evalDouble(Frame &f) const
{
    switch (conv) {
    case Conv::IntToDouble:
        return x->evalInt(f);
    case Conv::BoolToDouble:
        return x->evalBool(f) ? 1 : 0;
    case Conv::StringToDouble:
        return cStrtod(x->eval(f).str());
    case Conv::AnyToDouble:
        return x->eval(f).toDouble();
    case Conv::None:
        return x->evalDouble(f);
    default:
        return eval(f).toDouble();
    }
}

// --- operators ---------------------------------------------------------------------------

namespace {

qint32 ipow(qint32 a, qint32 b)
{
    return truncToInt(std::pow(double(a), double(b)));
}

} // namespace

qint32 intOp(Op op, qint32 a, qint32 b)
{
    switch (op) {
    case Op::Add:
        return qint32(quint32(a) + quint32(b));
    case Op::Sub:
        return qint32(quint32(a) - quint32(b));
    case Op::Mul:
        return qint32(quint32(a) * quint32(b));
    case Op::Div:
    case Op::IDiv:
        if (b == 0 || (a == std::numeric_limits<qint32>::min() && b == -1))
            return b == 0 ? 0 : a;
        return a / b;
    case Op::Mod:
        if (b == 0 || b == -1)
            return 0;
        return a % b;
    case Op::Pow:
        return ipow(a, b);
    case Op::And:
        return a & b;
    case Op::Or:
        return a | b;
    case Op::Xor:
        return a ^ b;
    case Op::Shl:
        return qint32(quint32(a) << (b & 31));
    case Op::Shr:
        return a >> (b & 31);
    default:
        return 0;
    }
}

double doubleOp(Op op, double a, double b)
{
    switch (op) {
    case Op::Add:
        return a + b;
    case Op::Sub:
        return a - b;
    case Op::Mul:
        return a * b;
    case Op::Div:
        return b == 0 ? 0.0 : a / b;
    case Op::Mod:
        return b == 0 ? 0.0 : std::fmod(a, b);
    case Op::Pow: {
        const double p = std::pow(a, b);
        return std::isnan(p) ? indefinite() : p;
    }
    default:
        return 0;
    }
}

qint32 IntBinE::evalInt(Frame &f) const
{
    const qint32 a = l->evalInt(f), b = r->evalInt(f);
    return intOp(op, a, b);
}

double DblBinE::evalDouble(Frame &f) const
{
    const double a = l->evalDouble(f), b = r->evalDouble(f);
    return doubleOp(op, a, b);
}

bool NumCmpE::evalBool(Frame &f) const
{
    if (ints) {
        const qint32 a = l->evalInt(f), b = r->evalInt(f);
        return compare(op, a, b);
    }
    const double a = l->evalDouble(f), b = r->evalDouble(f);
    return compare(op, a, b);
}

bool CmpE::evalBool(Frame &f) const
{
    Value a = l->eval(f), b = r->eval(f);
    if (a.kind() == VK::Ref)
        a = *a.ref();
    if (b.kind() == VK::Ref)
        b = *b.ref();
    int c = 0;
    if (a.kind() == VK::String && b.kind() == VK::String) {
        const QByteArray &x = a.str(), &y = b.str();
        c = std::memcmp(x.constData(), y.constData(), size_t(qMin(x.size(), y.size())));
        if (c == 0)
            c = x.size() < y.size() ? -1 : x.size() > y.size() ? 1 : 0;
    } else if ((a.kind() == VK::Int || a.kind() == VK::Double || a.kind() == VK::Bool)
               && (b.kind() == VK::Int || b.kind() == VK::Double || b.kind() == VK::Bool) && a.kind() != b.kind()) {
        // Variants against numbers: numerically.
        const double x = a.toDouble(), y = b.toDouble();
        c = x < y ? -1 : x > y ? 1 : 0;
    } else if (a.kind() == VK::Int && b.kind() == VK::Int) {
        c = a.i() < b.i() ? -1 : a.i() > b.i() ? 1 : 0;
    } else if (a.kind() == VK::Double && b.kind() == VK::Double) {
        c = a.d() < b.d() ? -1 : a.d() > b.d() ? 1 : 0;
    } else if (a.kind() == VK::Object || b.kind() == VK::Object) {
        // Identity: the handle (and the aspect for sub-object views); Null is handle 0.
        const ObjRef x = a.obj(), y = b.obj();
        c = x.handle == y.handle && (x.handle == 0 || x.cls == y.cls) ? 0 : 1;
    } else {
        c = a.sameAs(b) ? 0 : 1;
    }
    switch (op) {
    case Op::Eq: return c == 0;
    case Op::Ne: return c != 0;
    case Op::Lt: return c < 0;
    case Op::Le: return c <= 0;
    case Op::Gt: return c > 0;
    case Op::Ge: return c >= 0;
    default: return false;
    }
}

bool LogicE::evalBool(Frame &f) const
{
    switch (op) {
    case Op::And:
        return l->evalBool(f) && r->evalBool(f);
    case Op::Or:
        return l->evalBool(f) || r->evalBool(f);
    case Op::Xor:
        return l->evalBool(f) != r->evalBool(f);
    default:
        return false;
    }
}

Value NegE::eval(Frame &f) const
{
    switch (type->kind) {
    case TK::Integer:
        return Value::fromInt(evalInt(f));
    case TK::Double:
        return Value::fromDouble(evalDouble(f));
    case TK::Vertex: {
        Value v = x->eval(f);
        return Value::fromVertex(-v.v()[0], -v.v()[1], -v.v()[2]);
    }
    case TK::Matrix: {
        Value v = x->eval(f);
        for (double &d : v.matrixMut())
            d = -d;
        return v;
    }
    default:
        return {};
    }
}

Value VecBinE::eval(Frame &f) const
{
    const Value a = l->eval(f), b = r->eval(f);
    const TK ka = l->type->kind, kb = r->type->kind;
    if (ka == TK::Vertex && kb == TK::Vertex) {
        const float *x = a.v(), *y = b.v();
        switch (op) {
        case Op::Add:
            return Value::fromVertex(x[0] + y[0], x[1] + y[1], x[2] + y[2]);
        case Op::Sub:
            return Value::fromVertex(x[0] - y[0], x[1] - y[1], x[2] - y[2]);
        case Op::Mul: // the dot product (VL§6.2)
            return Value::fromDouble(double(x[0]) * y[0] + double(x[1]) * y[1] + double(x[2]) * y[2]);
        case Op::Cross:
            return Value::fromVertex(x[1] * y[2] - x[2] * y[1], x[2] * y[0] - x[0] * y[2], x[0] * y[1] - x[1] * y[0]);
        default:
            return {};
        }
    }
    if (ka == TK::Vertex || kb == TK::Vertex) {
        const Value &vv = ka == TK::Vertex ? a : b;
        const double s = ka == TK::Vertex ? b.toDouble() : a.toDouble();
        const float *x = vv.v();
        switch (op) {
        case Op::Mul:
            return Value::fromVertex(float(x[0] * s), float(x[1] * s), float(x[2] * s));
        case Op::Div:
            return s == 0 ? Value::fromVertex(0, 0, 0) : Value::fromVertex(float(x[0] / s), float(x[1] / s), float(x[2] / s));
        default:
            return {};
        }
    }
    if (ka == TK::Matrix && kb == TK::Matrix) {
        const auto &x = a.matrix(), &y = b.matrix();
        Value out = Value::fromBox(VK::Matrix, new MatrixBox);
        auto &o = out.matrixMut();
        for (int i = 0; i < 16; ++i) {
            switch (op) {
            case Op::Add: o[i] = x[i] + y[i]; break;
            case Op::Sub: o[i] = x[i] - y[i]; break;
            default: break;
            }
        }
        if (op == Op::Mul)
            for (int c = 0; c < 4; ++c)
                for (int r2 = 0; r2 < 4; ++r2) {
                    double s = 0;
                    for (int k = 0; k < 4; ++k)
                        s += x[k * 4 + r2] * y[c * 4 + k];
                    o[c * 4 + r2] = s;
                }
        return out;
    }
    if (ka == TK::Color && kb == TK::Color) {
        const auto &x = a.color(), &y = b.color();
        switch (op) {
        case Op::Add: return Value::fromColor(x[0] + y[0], x[1] + y[1], x[2] + y[2], x[3] + y[3]);
        case Op::Sub: return Value::fromColor(x[0] - y[0], x[1] - y[1], x[2] - y[2], x[3] - y[3]);
        case Op::Mul: return Value::fromColor(x[0] * y[0], x[1] * y[1], x[2] * y[2], x[3] * y[3]);
        default: return {};
        }
    }
    return {};
}

Value CatE::eval(Frame &f) const
{
    if (!parts.empty()) {
        // Every part in order, then one buffer of the total size.
        QByteArray small[8];
        std::vector<QByteArray> large;
        QByteArray *pieces = small;
        if (parts.size() > 8) {
            large.resize(parts.size());
            pieces = large.data();
        }
        qsizetype total = 0;
        for (size_t k = 0; k < parts.size(); ++k) {
            pieces[k] = stringOf(parts[k]->eval(f));
            total += pieces[k].size();
        }
        QByteArray s;
        s.reserve(total);
        for (size_t k = 0; k < parts.size(); ++k)
            s += pieces[k];
        return Value::fromString(std::move(s));
    }
    Value a = l->eval(f);
    Value b = r->eval(f);
    QByteArray s = stringOf(a);
    s += stringOf(b);
    return Value::fromString(std::move(s));
}

Value AssignE::eval(Frame &f) const
{
    Value v = value->eval(f);
    if (v.kind() == VK::Ref)
        v = *v.ref();
    if (Value *p = target->ref(f)) {
        *p = v;
        return v;
    }
    target->store(f, v);
    return v;
}

// --- calls --------------------------------------------------------------------------------

Value runProc(Exec &x, Instance *inst, const Proc *proc, Value *base)
{
    if (x.depth >= Exec::MaxDepth)
        throw ScriptAbort{ScriptAbort::Depth, inst, proc->pos};
    if (proc->retSlot >= 0)
        base[proc->retSlot] = defaultValue(proc->ret);
    ++x.depth;
    Frame nf{&x, inst, base, nullptr};
    struct Guard {
        Exec &x;
        ~Guard() { --x.depth; }
    } guard{x};
    // The watchdog is read every 1024 calls or loop iterations (a clock read
    // can be a system call: HPET clock sources).
    if (x.deadlineNs && ++x.ticks >= 1024) {
        x.ticks = 0;
        x.checkTime(inst, nullptr);
    }
    if (proc->code)
        runCode(*proc->code, nf);
    else
        proc->body->exec(nf);
    return proc->retSlot >= 0 ? std::move(base[proc->retSlot]) : Value();
}

namespace {

// A new frame of `n` regs on the value stack; released on scope exit.
struct StackFrame {
    Exec &x;
    Value *base;
    int n;
    StackFrame(Exec &e, int regs, Instance *inst, const Pos &pos)
        : x(e), base(nullptr), n(regs)
    {
        if (x.top + n > int(x.stack.size()))
            throw ScriptAbort{ScriptAbort::Depth, inst, pos};
        base = x.stack.data() + x.top;
        x.top += n;
    }
    ~StackFrame()
    {
        for (int i = 0; i < n; ++i)
            base[i].clear();
        x.top -= n;
    }
};

} // namespace

Value CallUserE::eval(Frame &f) const
{
    Exec &x = *f.x;
    StackFrame sf(x, proc->nSlots, f.inst, proc->pos);
    for (size_t i = 0; i < args.size(); ++i) {
        const ProcParam &p = proc->params[int(i)];
        const Arg &a = args[i];
        if (p.byRef) {
            Value *target = a.byRef ? a.e->ref(f) : nullptr;
            if (!target) {
                sf.base[p.temp] = a.e->eval(f);
                if (sf.base[p.temp].kind() == VK::Ref)
                    sf.base[p.temp] = *sf.base[p.temp].ref();
                target = &sf.base[p.temp];
            }
            sf.base[p.slot] = Value::fromRef(target);
        } else {
            sf.base[p.slot] = a.e->eval(f);
            if (sf.base[p.slot].kind() == VK::Ref)
                sf.base[p.slot] = *sf.base[p.slot].ref();
        }
    }
    return runProc(x, f.inst, proc, sf.base);
}

Value BuiltinE::eval(Frame &f) const
{
    // Only the arguments present are constructed (hot calls: Push, Sin, …).
    alignas(Value) unsigned char storage[16 * sizeof(Value)];
    Value *argv = reinterpret_cast<Value *>(storage);
    struct Built {
        Value *v;
        int n = 0;
        ~Built()
        {
            for (int i = 0; i < n; ++i)
                v[i].~Value();
        }
    } built{argv};
    const int n = int(qMin<size_t>(args.size(), 16));
    Value receiverTemp;
    for (int i = 0; i < n; ++i) {
        const Arg &a = args[size_t(i)];
        new (&argv[i]) Value();
        built.n = i + 1;
        if (a.byRef) {
            if (Value *p = a.e->ref(f)) {
                argv[i] = Value::fromRef(p);
                continue;
            }
            if (i == 0 && writesReceiver && a.e->assignable()) {
                receiverTemp = a.e->eval(f);
                argv[i] = Value::fromRef(&receiverTemp);
                continue;
            }
        }
        argv[i] = a.e->eval(f);
        if (argv[i].kind() == VK::Ref)
            argv[i] = *argv[i].ref();
    }
    // The rest read as Empty (optional arguments); builtins never store there.
    for (int i = n; i < 16; ++i)
        new (&argv[i]) Value();
    f.resultUnused = f.discarded == this;
    Value r = fn(f, m, argv, n);
    f.resultUnused = false;
    if (receiverTemp.kind() != VK::Empty)
        args[0].e->store(f, receiverTemp);
    return r;
}

Value ValuePropE::eval(Frame &f) const
{
    Value b = base->eval(f);
    if (b.kind() == VK::Ref)
        b = *b.ref();
    return get(f, b);
}

void ValuePropE::store(Frame &f, Value v) const
{
    if (Value *p = base->ref(f)) {
        set(f, *p, v);
        return;
    }
    if (base->assignable()) {
        Value b = base->eval(f);
        set(f, b, v);
        base->store(f, b);
    }
}

double VertexCompE::evalDouble(Frame &f) const
{
    const Value b = base->eval(f);
    const int c = index ? index->evalInt(f) : comp;
    if (c < 0 || c > 2)
        return 0;
    return b.kind() == VK::Vertex ? double(b.v()[c]) : b.kind() == VK::Ref ? double(b.ref()->v()[c]) : 0.0;
}

void VertexCompE::store(Frame &f, Value v) const
{
    const int c = index ? index->evalInt(f) : comp;
    if (c < 0 || c > 2)
        return;
    if (Value *p = base->ref(f)) {
        p->vMut()[c] = float(v.toDouble());
        return;
    }
    if (base->assignable()) {
        Value b = base->eval(f);
        b.vMut()[c] = float(v.toDouble());
        base->store(f, b);
    }
}

double MatrixIndexE::evalDouble(Frame &f) const
{
    const Value b = base->eval(f);
    const int i = index->evalInt(f);
    if (i < 0 || i > 15)
        return 0;
    return b.kind() == VK::Matrix ? b.matrix()[size_t(i)] : 0.0;
}

void MatrixIndexE::store(Frame &f, Value v) const
{
    const int i = index->evalInt(f);
    if (i < 0 || i > 15)
        return;
    if (Value *p = base->ref(f)) {
        p->matrixMut()[size_t(i)] = v.toDouble();
        return;
    }
    if (base->assignable()) {
        Value b = base->eval(f);
        b.matrixMut()[size_t(i)] = v.toDouble();
        base->store(f, b);
    }
}

namespace {

int arrayIndex(qint32 i, size_t size)
{
    const qint64 n = qint64(size);
    const qint64 k = i < 0 ? n + i : i;
    return k >= 0 && k < n ? int(k) : -1;
}

} // namespace

Value ArrayIndexE::eval(Frame &f) const
{
    const Value b = base->eval(f);
    const Value &a = b.kind() == VK::Ref ? *b.ref() : b;
    const qint32 i = index->evalInt(f);
    if (a.kind() != VK::Array)
        return defaultValue(type);
    const int k = arrayIndex(i, a.array().items.size());
    return k < 0 ? defaultValue(type) : a.array().items[size_t(k)];
}

Value *ArrayIndexE::ref(Frame &f) const
{
    Value *p = base->ref(f);
    if (!p || p->kind() != VK::Array)
        return nullptr;
    const qint32 i = index->evalInt(f);
    ArrayBox &a = p->arrayMut();
    const int k = arrayIndex(i, a.items.size());
    if (k < 0) {
        static thread_local Value scratch; // VL§8.1: writes out of range are ignored
        scratch = defaultValue(type);
        return &scratch;
    }
    return &a.items[size_t(k)];
}

void ArrayIndexE::store(Frame &f, Value v) const
{
    if (Value *p = ref(f)) {
        *p = std::move(v);
        return;
    }
    if (base->assignable()) {
        Value b = base->eval(f);
        if (b.kind() != VK::Array)
            return;
        const int k = arrayIndex(index->evalInt(f), b.array().items.size());
        if (k < 0)
            return;
        b.arrayMut().items[size_t(k)] = std::move(v);
        base->store(f, b);
    }
}

Value FieldE::eval(Frame &f) const
{
    const Value b = base->eval(f);
    const Value &s = b.kind() == VK::Ref ? *b.ref() : b;
    if (s.kind() != VK::Struct || field >= int(s.structure().fields.size()))
        return defaultValue(type);
    return s.structure().fields[size_t(field)];
}

Value *FieldE::ref(Frame &f) const
{
    Value *p = base->ref(f);
    if (!p || p->kind() != VK::Struct)
        return nullptr;
    return &p->structureMut().fields[size_t(field)];
}

void FieldE::store(Frame &f, Value v) const
{
    if (Value *p = ref(f)) {
        *p = std::move(v);
        return;
    }
    if (base->assignable()) {
        Value b = base->eval(f);
        if (b.kind() != VK::Struct)
            return;
        b.structureMut().fields[size_t(field)] = std::move(v);
        base->store(f, b);
    }
}

Value StringMapIndexE::eval(Frame &f) const
{
    const Value b = base->eval(f);
    const Value &m = b.kind() == VK::Ref ? *b.ref() : b;
    if (m.kind() != VK::StringMap)
        return {};
    return m.stringMap().map.value(key->eval(f).str());
}

void StringMapIndexE::store(Frame &f, Value v) const
{
    const QByteArray k = key->eval(f).str();
    if (Value *p = base->ref(f)) {
        p->stringMapMut().map.insert(k, v);
        return;
    }
    if (base->assignable()) {
        Value b = base->eval(f);
        b.stringMapMut().map.insert(k, v);
        base->store(f, b);
    }
}

// --- engine objects -----------------------------------------------------------------------

Value ObjPropE::eval(Frame &f) const
{
    const ObjRef o = obj->eval(f).obj();
    if (o.isNull())
        return m->nullDefault.isEmpty() ? defaultValue(type) : m->nullDefault;
    return f.inst->host->model()->get(o, m);
}

void ObjPropE::store(Frame &f, Value v) const
{
    const ObjRef o = obj->eval(f).obj();
    if (!o.isNull())
        f.inst->host->model()->set(o, m, v);
}

Value ObjCallE::eval(Frame &f) const
{
    const ObjRef o = obj->eval(f).obj();
    Value argv[16];
    const int n = int(qMin<size_t>(args.size(), 16));
    for (int i = 0; i < n; ++i) {
        const Arg &a = args[size_t(i)];
        if (a.byRef)
            if (Value *p = a.e->ref(f)) {
                argv[i] = Value::fromRef(p);
                continue;
            }
        argv[i] = a.e->eval(f);
        if (argv[i].kind() == VK::Ref)
            argv[i] = *argv[i].ref();
    }
    if (o.isNull())
        return defaultValue(type);
    return f.inst->host->model()->call(o, m, argv, n);
}

Value MapIndexE::eval(Frame &f) const
{
    const ObjRef o = map->eval(f).obj();
    if (o.isNull())
        return {};
    return f.inst->host->mapGet(o.handle, key->eval(f).str());
}

void MapIndexE::store(Frame &f, Value v) const
{
    const ObjRef o = map->eval(f).obj();
    if (o.isNull())
        return;
    const Value k = key->eval(f);
    f.inst->host->mapSet(o.handle, k.str(), v);
}

Value DynCallE::eval(Frame &f) const
{
    const ObjRef o = target->eval(f).obj();
    QList<Value> argv;
    argv.reserve(qsizetype(args.size()));
    for (const Expr *a : args) {
        Value v = a->eval(f);
        argv.append(v.kind() == VK::Ref ? *v.ref() : v);
    }
    if (o.isNull())
        return {};
    return f.inst->host->dynamicCall(*f.inst, o, name, argv);
}

Value SceneGlobalE::eval(Frame &f) const
{
    Instance *s = f.inst->host->sceneInstance(f.inst->scene);
    if (!s)
        return defaultValue(type);
    const int g = s->program->globalIndex.value(name, -1);
    return g < 0 ? defaultValue(type) : s->globals[size_t(g)];
}

void SceneGlobalE::store(Frame &f, Value v) const
{
    Instance *s = f.inst->host->sceneInstance(f.inst->scene);
    if (!s)
        return;
    const int g = s->program->globalIndex.value(name, -1);
    if (g >= 0)
        s->globals[size_t(g)] = std::move(v);
}

Value SceneCallE::eval(Frame &f) const
{
    QList<Value> argv;
    for (const Expr *a : args) {
        Value v = a->eval(f);
        argv.append(v.kind() == VK::Ref ? *v.ref() : v);
    }
    Instance *s = f.inst->host->sceneInstance(f.inst->scene);
    if (!s)
        return defaultValue(type);
    const Value r = f.inst->host->dynamicCall(*f.inst, s->self, name, argv);
    return r.isEmpty() ? defaultValue(type) : r;
}

// --- statements ---------------------------------------------------------------------------

Flow ExprS::exec(Frame &f) const
{
    f.discarded = e;
    e->eval(f);
    f.discarded = nullptr;
    return Flow::Normal;
}

Flow AssignNumS::exec(Frame &f) const
{
    switch (kind) {
    case TK::Integer: {
        const qint32 v = value->evalInt(f);
        target->ref(f)->setInt(v);
        break;
    }
    case TK::Double: {
        const double v = value->evalDouble(f);
        target->ref(f)->setDouble(v);
        break;
    }
    default: {
        const bool v = value->evalBool(f);
        target->ref(f)->setBool(v);
        break;
    }
    }
    return Flow::Normal;
}

Flow DimS::exec(Frame &f) const
{
    Value v = init ? init->eval(f) : defaultValue(t);
    if (v.kind() == VK::Ref)
        v = *v.ref();
    (global ? f.inst->globals[size_t(slot)] : f.regs[slot]) = std::move(v);
    return Flow::Normal;
}

Flow IfS::exec(Frame &f) const
{
    for (const auto &[cond, body] : arms)
        if (cond->evalBool(f))
            return body->exec(f);
    return otherwise ? otherwise->exec(f) : Flow::Normal;
}

Flow SelectS::exec(Frame &f) const
{
    f.regs[slot] = selector->eval(f);
    if (f.regs[slot].kind() == VK::Ref)
        f.regs[slot] = *f.regs[slot].ref();
    const Block *chosen = otherwise;
    for (const Arm &a : arms) {
        bool hit = false;
        for (const Expr *t : a.tests)
            if (t->evalBool(f)) {
                hit = true;
                break;
            }
        if (hit) {
            chosen = a.body;
            break;
        }
    }
    if (!chosen)
        return Flow::Normal;
    const Flow fl = chosen->exec(f);
    return fl == Flow::ExitSelect ? Flow::Normal : fl;
}

Flow ForS::exec(Frame &f) const
{
    // VL§7.4: start once; limit and step before every iteration.
    Value *c = counter->ref(f);
    if (real) {
        *c = Value::fromDouble(start->evalDouble(f));
        for (;;) {
            const double lim = limit->evalDouble(f);
            const double st = step ? step->evalDouble(f) : 1.0;
            const double v = c->d();
            if (st >= 0 ? !(v <= lim) : !(v >= lim))
                break;
            const Flow fl = body->exec(f);
            if (fl == Flow::ExitFor)
                break;
            if (fl != Flow::Normal)
                return fl;
            *c = Value::fromDouble(c->d() + (step ? st : 1.0));
            backEdge(f);
        }
        return Flow::Normal;
    }
    c->setInt(start->evalInt(f));
    if (constantBounds) {
        // Literal limit and step: read once.
        const qint32 lim = limit->evalInt(f);
        const qint32 st = step ? step->evalInt(f) : 1;
        for (;;) {
            const qint32 v = c->i();
            if (st >= 0 ? v > lim : v < lim)
                break;
            const Flow fl = body->exec(f);
            if (fl == Flow::ExitFor)
                break;
            if (fl != Flow::Normal)
                return fl;
            c->setInt(qint32(quint32(c->i()) + quint32(st)));
            backEdge(f);
        }
        return Flow::Normal;
    }
    for (;;) {
        const qint32 lim = limit->evalInt(f);
        const qint32 st = step ? step->evalInt(f) : 1;
        const qint32 v = c->i();
        if (st >= 0 ? v > lim : v < lim)
            break;
        const Flow fl = body->exec(f);
        if (fl == Flow::ExitFor)
            break;
        if (fl != Flow::Normal)
            return fl;
        c->setInt(qint32(quint32(c->i()) + quint32(st)));
        backEdge(f);
    }
    return Flow::Normal;
}

Flow ForEachS::exec(Frame &f) const
{
    const Value snapshot = array->eval(f); // VL§7.5: iterates a copy
    const Value &a = snapshot.kind() == VK::Ref ? *snapshot.ref() : snapshot;
    if (a.kind() != VK::Array)
        return Flow::Normal;
    Value *e = element->ref(f);
    for (const Value &v : a.array().items) {
        *e = v;
        const Flow fl = body->exec(f);
        if (fl == Flow::ExitFor)
            break;
        if (fl != Flow::Normal)
            return fl;
        backEdge(f);
    }
    return Flow::Normal;
}

Flow DoS::exec(Frame &f) const
{
    for (;;) {
        if (kind == PreWhile && !cond->evalBool(f))
            break;
        const Flow fl = body->exec(f);
        if (fl == Flow::ExitDo)
            break;
        if (fl != Flow::Normal)
            return fl;
        if (kind == PostWhile && !cond->evalBool(f))
            break;
        if (kind == PostUntil && cond->evalBool(f))
            break;
        backEdge(f);
    }
    return Flow::Normal;
}

} // namespace obc::vs
