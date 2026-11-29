#include "Bytecode.h"

#include "Format.h"
#include "Host.h"
#include "Nodes.h"

#include <QHash>

#include <cstdio>
#include <cstdlib>

namespace obc::vs {

namespace {

// Operands: registers 0 … GlobalBase−1, globals from GlobalBase, constants
// negative (−1 − index into Code::consts).
constexpr qint32 GlobalBase = 1 << 24;

struct Lowering {
    Lowering(Code &c, int frameSize)
        : code(c)
        , regs(frameSize)
        , maxRegs(frameSize)
    {
    }
    Code &code;
    int regs;     // the next free temporary
    int maxRegs;  // the frame size needed
    struct Loop {
        bool isFor;
        QList<int> exits; // jumps to patch to the loop's end
    };
    QList<Loop> loops;
    QHash<const Expr *, int> slotIndex; // property sites

    int put(Insn i)
    {
        code.insns.push_back(i);
        return int(code.insns.size()) - 1;
    }
    int here() const { return int(code.insns.size()); }
    int temp()
    {
        const int r = regs++;
        maxRegs = std::max(maxRegs, regs);
        return r;
    }
    qint32 constant(const Value &v)
    {
        code.consts.push_back(v);
        return -qint32(code.consts.size());
    }
    int site()
    {
        const int i = (*sites)++;
        code.siteEnd = std::max(code.siteEnd, i + 1);
        return i;
    }
    int *sites = nullptr; // Program::propertySites

    // --- expressions: the operand holding what the node's evalInt /
    // evalDouble / evalBool / eval would return.
    static const Type *typeOf(const Expr *e) { return e->type; }

    qint32 fallback(BOp op, const Expr *e)
    {
        const int t = temp();
        Insn i;
        i.op = op;
        i.a = t;
        i.p = e;
        put(i);
        return t;
    }
    qint32 unary(BOp op, qint32 x)
    {
        const int t = temp();
        Insn i;
        i.op = op;
        i.a = t;
        i.b = x;
        put(i);
        return t;
    }
    qint32 binary(BOp op, Op sub, qint32 l, qint32 r)
    {
        const int t = temp();
        Insn i;
        i.op = op;
        i.sub = quint8(sub);
        i.a = t;
        i.b = l;
        i.c = r;
        put(i);
        return t;
    }

    qint32 lowerInt(const Expr *e)
    {
        if (auto *c = dynamic_cast<const ConstE *>(e))
            return constant(Value::fromInt(c->v.kind() == VK::Int ? c->v.i() : c->v.toInt()));
        if (auto *l = dynamic_cast<const LocalE *>(e))
            return l->slot;
        if (auto *g = dynamic_cast<const GlobalE *>(e))
            return GlobalBase + g->index;
        if (auto *b = dynamic_cast<const IntBinE *>(e)) {
            const qint32 x = lowerInt(b->l);
            const qint32 y = lowerInt(b->r);
            if (x < 0 && y < 0) // both constant: folded
                return constant(Value::fromInt(intOp(b->op, code.consts[size_t(-1 - x)].i(), code.consts[size_t(-1 - y)].i())));
            return binary(BOp::IBin, b->op, x, y);
        }
        if (auto *n = dynamic_cast<const NegE *>(e))
            return unary(BOp::INeg, lowerInt(n->x));
        if (auto *n = dynamic_cast<const NotE *>(e))
            return unary(BOp::INot, lowerInt(n->x));
        if (auto *c = dynamic_cast<const ConvertE *>(e)) {
            switch (c->conv) {
            case Conv::DoubleToInt:
                return unary(BOp::D2I, lowerDouble(c->x));
            case Conv::BoolToInt:
                return unary(BOp::B2I, lowerBool(c->x));
            case Conv::None:
                return lowerInt(c->x);
            default:
                break;
            }
        }
        return fallback(BOp::EvalI, e);
    }

    qint32 lowerDouble(const Expr *e)
    {
        if (auto *c = dynamic_cast<const ConstE *>(e))
            return constant(Value::fromDouble(c->v.kind() == VK::Double ? c->v.d() : c->v.toDouble()));
        if (auto *l = dynamic_cast<const LocalE *>(e))
            return l->slot;
        if (auto *g = dynamic_cast<const GlobalE *>(e))
            return GlobalBase + g->index;
        if (dynamic_cast<const IntBinE *>(e)) // evalDouble = evalInt
            return unary(BOp::I2D, lowerInt(e));
        if (auto *b = dynamic_cast<const DblBinE *>(e)) {
            const qint32 x = lowerDouble(b->l);
            const qint32 y = lowerDouble(b->r);
            if (x < 0 && y < 0) // both constant: folded
                return constant(Value::fromDouble(doubleOp(b->op, code.consts[size_t(-1 - x)].d(), code.consts[size_t(-1 - y)].d())));
            return binary(BOp::DBin, b->op, x, y);
        }
        if (auto *n = dynamic_cast<const NegE *>(e))
            return unary(BOp::DNeg, lowerDouble(n->x));
        if (auto *m = dynamic_cast<const MathE *>(e)) {
            if (auto *c = dynamic_cast<const ConstE *>(m->x)) // constant folding: the functions are pure
                return constant(Value::fromDouble(m->fn(c->v.kind() == VK::Double ? c->v.d() : c->v.toDouble())));
            const qint32 x = lowerDouble(m->x);
            const int t = temp();
            Insn i;
            i.op = BOp::Math;
            i.a = t;
            i.b = x;
            i.p = reinterpret_cast<const void *>(m->fn);
            put(i);
            return t;
        }
        if (auto *c = dynamic_cast<const ConvertE *>(e)) {
            switch (c->conv) {
            case Conv::IntToDouble:
                return unary(BOp::I2D, lowerInt(c->x));
            case Conv::BoolToDouble:
                return unary(BOp::B2D, lowerBool(c->x));
            case Conv::None:
                return lowerDouble(c->x);
            default:
                break;
            }
        }
        if (auto *p = dynamic_cast<const ObjPropE *>(e); p && p->type && p->type->kind == TK::Double) {
            // evalDouble = eval(f).toDouble(): the object, then the model's slot.
            const qint32 o = lowerValue(p->obj);
            const int t = temp();
            Insn i;
            i.op = BOp::PGetD;
            i.a = t;
            i.b = o;
            i.c = site();
            i.p = p->m;
            i.d = 0;
            nodes.push_back(p);
            i.d = int(nodes.size()) - 1;
            put(i);
            return t;
        }
        return fallback(BOp::EvalD, e);
    }

    qint32 lowerBool(const Expr *e)
    {
        if (auto *c = dynamic_cast<const ConstE *>(e))
            return constant(Value::fromBool(c->v.b()));
        if (auto *l = dynamic_cast<const LocalE *>(e))
            return l->slot;
        if (auto *g = dynamic_cast<const GlobalE *>(e))
            return GlobalBase + g->index;
        if (auto *c = dynamic_cast<const NumCmpE *>(e)) {
            if (c->ints) {
                const qint32 x = lowerInt(c->l);
                const qint32 y = lowerInt(c->r);
                return binary(BOp::ICmp, c->op, x, y);
            }
            const qint32 x = lowerDouble(c->l);
            const qint32 y = lowerDouble(c->r);
            return binary(BOp::DCmp, c->op, x, y);
        }
        if (auto *n = dynamic_cast<const NotE *>(e))
            return unary(BOp::BNot, lowerBool(n->x));
        if (auto *l = dynamic_cast<const LogicE *>(e); l && (l->op == Op::And || l->op == Op::Or)) {
            // Short circuit as `l && r` / `l || r`.
            const int t = temp();
            const qint32 x = lowerBool(l->l);
            Insn set;
            set.op = BOp::SetB;
            set.a = t;
            set.b = x;
            put(set);
            Insn j;
            j.op = l->op == Op::And ? BOp::JF : BOp::JT;
            j.a = t;
            const int skip = put(j);
            const qint32 y = lowerBool(l->r);
            set.b = y;
            put(set);
            code.insns[size_t(skip)].b = here();
            return t;
        }
        return fallback(BOp::EvalB, e);
    }

    qint32 lowerValue(const Expr *e)
    {
        if (auto *c = dynamic_cast<const ConstE *>(e))
            return constant(c->v);
        if (auto *l = dynamic_cast<const LocalE *>(e))
            return l->slot;
        if (auto *g = dynamic_cast<const GlobalE *>(e))
            return GlobalBase + g->index;
        if (dynamic_cast<const IntBinE *>(e))
            return lowerInt(e); // eval = Int(evalInt)
        if (dynamic_cast<const DblBinE *>(e) || dynamic_cast<const MathE *>(e))
            return lowerDouble(e);
        if (dynamic_cast<const NumCmpE *>(e) || dynamic_cast<const LogicE *>(e))
            return lowerBool(e);
        if (auto *c = dynamic_cast<const ObjCallE *>(e);
            c && c->args.size() <= 16 && std::none_of(c->args.begin(), c->args.end(), [](const Arg &a) { return a.byRef; })) {
            // ObjCallE::eval: the object, the arguments, then the call (or the default for Null).
            const qint32 o = lowerValue(c->obj);
            std::vector<qint32> ops;
            for (const Arg &a : c->args)
                ops.push_back(lowerValue(a.e));
            const int t = temp();
            Insn i;
            i.op = BOp::CallM;
            i.a = t;
            i.b = o;
            i.c = int(code.argLists.size());
            code.argLists.insert(code.argLists.end(), ops.begin(), ops.end());
            i.d = int(ops.size());
            i.p = c->m;
            i.e = site();
            nodes.push_back(c);
            i.f = int(nodes.size()) - 1;
            put(i);
            return t;
        }
        if (auto *p = dynamic_cast<const ObjPropE *>(e); p && p->type && p->type->kind == TK::Object) {
            const qint32 o = lowerValue(p->obj);
            const int t = temp();
            Insn i;
            i.op = BOp::PGetO;
            i.a = t;
            i.b = o;
            i.c = site();
            i.p = p->m;
            nodes.push_back(p);
            i.d = int(nodes.size()) - 1;
            put(i);
            return t;
        }
        return fallback(BOp::Eval, e);
    }

    // --- statements -------------------------------------------------------------------------

    void exitTo(bool isFor, Insn &i, qint32 Insn::*field)
    {
        // The innermost lowered loop of that kind; the procedure's end without one.
        for (int k = int(loops.size()) - 1; k >= 0; --k)
            if (loops[k].isFor == isFor) {
                i.*field = -2 - k; // patched to the loop's end
                return;
            }
        i.*field = -1;
    }

    void execFallback(const Stmt *s, bool flows)
    {
        Insn i;
        i.op = flows ? BOp::Exec : BOp::ExecN;
        i.p = s;
        if (flows) {
            exitTo(true, i, &Insn::a);
            exitTo(false, i, &Insn::b);
        }
        const int at = put(i);
        if (flows) {
            if (i.a <= -2)
                loops[-2 - i.a].exits.append(at * 2);
            if (i.b <= -2)
                loops[-2 - i.b].exits.append(at * 2 + 1);
        }
    }

    void jumpOut(Flow fl)
    {
        Insn i;
        if (fl == Flow::ExitFor || fl == Flow::ExitDo) {
            for (int k = int(loops.size()) - 1; k >= 0; --k)
                if (loops[k].isFor == (fl == Flow::ExitFor)) {
                    i.op = BOp::Jmp;
                    loops[k].exits.append(put(i) * 2);
                    return;
                }
        }
        i.op = BOp::Ret; // ExitProc, or a flow no lowered loop catches: the procedure ends
        put(i);
    }

    void block(const Block *b)
    {
        for (const Stmt *s : b->stmts)
            stmt(s);
    }

    void stmt(const Stmt *s)
    {
        const int saved = regs;
        statement(s);
        regs = saved;
    }

    // The last instruction produced `t` (a fresh temporary): it writes `dst`
    // instead (operands are read before the result is written).
    bool retarget(qint32 t, qint32 dst)
    {
        if (t < 0 || t >= GlobalBase || code.insns.empty() || code.insns.back().a != t)
            return false;
        switch (code.insns.back().op) {
        case BOp::IBin: case BOp::DBin: case BOp::ICmp: case BOp::DCmp: case BOp::INeg: case BOp::DNeg: case BOp::INot:
        case BOp::BNot: case BOp::I2D: case BOp::D2I: case BOp::B2I: case BOp::B2D: case BOp::Math: case BOp::EvalI:
        case BOp::EvalD: case BOp::EvalB: case BOp::PGetD:
            break;
        default:
            return false;
        }
        if (t < regsAtStatement)
            return false; // not a temporary of this statement
        code.insns.back().a = dst;
        return true;
    }
    int regsAtStatement = 0;

    void statement(const Stmt *s)
    {
        if (auto *b = dynamic_cast<const Block *>(s)) {
            block(b);
            return;
        }
        if (auto *a = dynamic_cast<const AssignNumS *>(s)) {
            qint32 dst = -1;
            if (auto *l = dynamic_cast<const LocalE *>(a->target))
                dst = l->slot;
            else if (auto *g = dynamic_cast<const GlobalE *>(a->target))
                dst = GlobalBase + g->index;
            if (dst < 0)
                return execFallback(s, false);
            regsAtStatement = regs;
            Insn i;
            i.a = dst;
            switch (a->kind) {
            case TK::Integer:
                i.op = BOp::SetI;
                i.b = lowerInt(a->value);
                break;
            case TK::Double:
                i.op = BOp::SetD;
                i.b = lowerDouble(a->value);
                break;
            default:
                i.op = BOp::SetB;
                i.b = lowerBool(a->value);
                break;
            }
            if (!retarget(i.b, dst))
                put(i);
            return;
        }
        if (auto *x = dynamic_cast<const ExprS *>(s)) {
            // `object.Property = number`: the value, then the object, then the
            // model's slot (AssignE / ObjPropE::store order).
            auto *as = dynamic_cast<const AssignE *>(x->e);
            auto *target = as ? dynamic_cast<const ObjPropE *>(as->target) : nullptr;
            const TK k = target && target->type ? target->type->kind : TK::Void;
            if (target && (k == TK::Double || k == TK::Integer) && as->value->type && as->value->type->kind == k) {
                const qint32 v = k == TK::Double ? lowerDouble(as->value) : lowerInt(as->value);
                const qint32 o = lowerValue(target->obj);
                Insn i;
                i.op = BOp::PSet;
                i.sub = k == TK::Double ? 0 : 1;
                i.a = o;
                i.b = v;
                i.c = site();
                i.p = target->m;
                put(i);
                return;
            }
            if (auto *mt = as ? dynamic_cast<const MapIndexE *>(as->target) : nullptr) {
                // AssignE::eval: the value (Refs read through), then MapIndexE::store: map, key.
                qint32 v = lowerValue(as->value);
                const qint32 m = lowerValue(mt->map);
                const qint32 k = lowerValue(mt->key);
                Insn i;
                i.op = BOp::MapSet;
                i.a = m;
                i.b = k;
                i.c = v;
                put(i);
                return;
            }
            if (dynamic_cast<const ObjCallE *>(x->e)) {
                lowerValue(x->e); // ExprS::exec: evaluated, the result not used
                return;
            }
            return execFallback(s, false);
        }
        if (auto *i = dynamic_cast<const IfS *>(s)) {
            QList<int> ends;
            for (const auto &[cond, body] : i->arms) {
                const qint32 c = lowerBool(cond);
                Insn jf;
                jf.op = BOp::JF;
                jf.a = c;
                const int at = put(jf);
                block(body);
                Insn j;
                j.op = BOp::Jmp;
                ends << put(j);
                code.insns[size_t(at)].b = here();
            }
            if (i->otherwise)
                block(i->otherwise);
            for (int e : ends)
                code.insns[size_t(e)].a = here();
            return;
        }
        if (auto *f = dynamic_cast<const ForS *>(s)) {
            qint32 c = -1;
            if (auto *l = dynamic_cast<const LocalE *>(f->counter))
                c = l->slot;
            else if (auto *g = dynamic_cast<const GlobalE *>(f->counter))
                c = GlobalBase + g->index;
            if (c < 0)
                return execFallback(s, true);
            // ForS::exec: start once; limit and step before every iteration
            // (the step's value of the iteration is used for the increment).
            Insn init;
            init.op = f->real ? BOp::SetD : BOp::SetI;
            init.a = c;
            init.b = f->real ? lowerDouble(f->start) : lowerInt(f->start);
            put(init);
            const int top = here();
            const qint32 lim = f->real ? lowerDouble(f->limit) : lowerInt(f->limit);
            qint32 st = f->real ? constant(Value::fromDouble(1.0)) : constant(Value::fromInt(1));
            if (f->step) {
                const qint32 s0 = f->real ? lowerDouble(f->step) : lowerInt(f->step);
                st = temp();
                Insn cp;
                cp.op = f->real ? BOp::SetD : BOp::SetI;
                cp.a = st;
                cp.b = s0;
                put(cp);
            }
            Insn chk;
            chk.op = f->real ? BOp::ForChkD : BOp::ForChkI;
            chk.a = c;
            chk.b = lim;
            chk.c = st;
            const int chkAt = put(chk);
            loops.append(Loop{true, {}});
            block(f->body);
            // Increment, back edge, next iteration: one instruction.
            Insn next;
            next.op = f->real ? BOp::ForStepD : BOp::ForStepI;
            next.a = c;
            next.b = st;
            next.c = top;
            next.p = s;
            put(next);
            closeLoop();
            code.insns[size_t(chkAt)].d = here();
            return;
        }
        if (auto *d = dynamic_cast<const DoS *>(s)) {
            const int top = here();
            int pre = -1;
            if (d->kind == DoS::PreWhile) {
                Insn jf;
                jf.op = BOp::JF;
                jf.a = lowerBool(d->cond);
                pre = put(jf);
            }
            loops.append(Loop{false, {}});
            block(d->body);
            QList<int> outs;
            if (d->kind == DoS::PostWhile || d->kind == DoS::PostUntil) {
                Insn jc;
                jc.op = d->kind == DoS::PostWhile ? BOp::JF : BOp::JT;
                jc.a = lowerBool(d->cond);
                outs << put(jc);
            }
            Insn back;
            back.op = BOp::Loop;
            back.a = top;
            back.p = s;
            put(back);
            closeLoop();
            if (pre >= 0)
                code.insns[size_t(pre)].b = here();
            for (int o : outs)
                code.insns[size_t(o)].b = here();
            return;
        }
        if (auto *e = dynamic_cast<const ExitS *>(s)) {
            jumpOut(e->flow);
            return;
        }
        // Dim, Select, For Each, the rest: the tree, with its flows.
        execFallback(s, true);
    }

    void closeLoop()
    {
        const Loop l = loops.takeLast();
        for (int x : l.exits) {
            Insn &i = code.insns[size_t(x / 2)];
            if (i.op == BOp::Jmp)
                i.a = here();
            else if (x % 2 == 0)
                i.a = here();
            else
                i.b = here();
        }
    }

    std::vector<const Expr *> nodes; // PGet / CallM tree nodes (Null defaults)
};

} // namespace

bool bytecodeEnabled()
{
    static const bool tree = qEnvironmentVariableIntValue("OBC_SCRIPT_TREE") != 0;
    return !tree;
}

void lowerProgram(Program &program)
{
    if (!bytecodeEnabled())
        return;
    auto lowerOne = [&](Proc *p) {
        if (!p || !p->body)
            return;
        Code *code = program.make<Code>();
        Lowering l(*code, p->nSlots);
        l.sites = &program.propertySites;
        l.block(p->body);
        Insn ret;
        ret.op = BOp::Ret;
        l.put(ret);
        code->nodes = std::move(l.nodes);
        // Constants are numbered after the registers (operands ≥ constBase).
        code->constBase = l.maxRegs;
        auto patch = [&](qint32 &x) {
            if (x < 0)
                x = code->constBase + (-1 - x);
        };
        for (qint32 &x : code->argLists)
            patch(x);
        for (Insn &i : code->insns) {
            switch (i.op) {
            case BOp::Exec: case BOp::ExecN: case BOp::Jmp: case BOp::Loop: case BOp::Ret:
                break;
            case BOp::JF: case BOp::JT:
                patch(i.a);
                break;
            case BOp::IBin: case BOp::DBin: case BOp::ICmp: case BOp::DCmp: case BOp::ForChkI: case BOp::ForChkD: case BOp::MapSet:
                patch(i.a), patch(i.b), patch(i.c);
                break;
            default: // a, b
                patch(i.a), patch(i.b);
                break;
            }
        }
        if (qEnvironmentVariableIsSet("OBC_SCRIPT_DUMP")) {
            std::fprintf(stderr, "proc %s slots %d -> %d\n", p->name.constData(), p->nSlots, l.maxRegs);
            for (size_t k = 0; k < code->insns.size(); ++k) {
                const Insn &i = code->insns[k];
                std::fprintf(stderr, "  %3zu op %2d sub %d a %d b %d c %d d %d\n", k, int(i.op), int(i.sub), i.a, i.b, i.c, i.d);
            }
        }
        p->nSlots = l.maxRegs;
        p->code = code;
    };
    for (Proc *p : program.procs)
        lowerOne(p);
    if (program.init && std::find(program.procs.begin(), program.procs.end(), program.init) == program.procs.end())
        lowerOne(program.init);
}

void runCode(const Code &code, Frame &f)
{
    const Insn *const base = code.insns.data();
    const Insn *pc = base;
    Value *const R = f.regs;
    Instance *const inst = f.inst;
    // Sized once for the whole program: never resized under a running frame.
    if (int(inst->propertySlots.size()) < code.siteEnd)
        inst->propertySlots.resize(size_t(std::max(code.siteEnd, inst->program ? inst->program->propertySites : 0)));
    PropSlot *const S = inst->propertySlots.data();
    const Value *const K = code.consts.data() - code.constBase;
    const qint32 constBase = code.constBase;
    auto V = [&](qint32 x) -> const Value & {
        if (x < constBase)
            return R[x];
        return x < GlobalBase ? K[x] : inst->globals[size_t(x - GlobalBase)];
    };
    auto W = [&](qint32 x) -> Value & { return x < GlobalBase ? R[x] : inst->globals[size_t(x - GlobalBase)]; };
    for (;;) {
        const Insn &i = *pc;
        switch (i.op) {
        case BOp::Exec: {
            const Flow fl = static_cast<const Stmt *>(i.p)->exec(f);
            if (fl != Flow::Normal) {
                const qint32 t = fl == Flow::ExitFor ? i.a : fl == Flow::ExitDo ? i.b : -1;
                if (t < 0)
                    return;
                pc = base + t;
                continue;
            }
            break;
        }
        case BOp::ExecN:
            static_cast<const Stmt *>(i.p)->exec(f);
            break;
        case BOp::Eval: {
            Value v = static_cast<const Expr *>(i.p)->eval(f);
            if (v.kind() == VK::Ref)
                v = *v.ref();
            W(i.a) = std::move(v);
            break;
        }
        case BOp::EvalI:
            W(i.a).setInt(static_cast<const Expr *>(i.p)->evalInt(f));
            break;
        case BOp::EvalD:
            W(i.a).setDouble(static_cast<const Expr *>(i.p)->evalDouble(f));
            break;
        case BOp::EvalB:
            W(i.a).setBool(static_cast<const Expr *>(i.p)->evalBool(f));
            break;
        case BOp::Move:
            W(i.a) = V(i.b);
            break;
        case BOp::SetI:
            W(i.a).setInt(V(i.b).i());
            break;
        case BOp::SetD:
            W(i.a).setDouble(V(i.b).d());
            break;
        case BOp::SetB:
            W(i.a).setBool(V(i.b).b());
            break;
        case BOp::IBin:
            W(i.a).setInt(intOp(Op(i.sub), V(i.b).i(), V(i.c).i()));
            break;
        case BOp::DBin:
            W(i.a).setDouble(doubleOp(Op(i.sub), V(i.b).d(), V(i.c).d()));
            break;
        case BOp::ICmp:
            W(i.a).setBool(compare(Op(i.sub), V(i.b).i(), V(i.c).i()));
            break;
        case BOp::DCmp:
            W(i.a).setBool(compare(Op(i.sub), V(i.b).d(), V(i.c).d()));
            break;
        case BOp::INeg:
            W(i.a).setInt(qint32(0u - quint32(V(i.b).i())));
            break;
        case BOp::DNeg:
            W(i.a).setDouble(-V(i.b).d());
            break;
        case BOp::INot:
            W(i.a).setInt(~V(i.b).i());
            break;
        case BOp::BNot:
            W(i.a).setBool(!V(i.b).b());
            break;
        case BOp::I2D:
            W(i.a).setDouble(double(V(i.b).i()));
            break;
        case BOp::D2I:
            W(i.a).setInt(truncToInt(V(i.b).d()));
            break;
        case BOp::B2I:
            W(i.a).setInt(V(i.b).b() ? 1 : 0);
            break;
        case BOp::B2D:
            W(i.a).setDouble(V(i.b).b() ? 1 : 0);
            break;
        case BOp::Math:
            W(i.a).setDouble(reinterpret_cast<double (*)(double)>(const_cast<void *>(i.p))(V(i.b).d()));
            break;
        case BOp::Jmp:
            pc = base + i.a;
            continue;
        case BOp::JF:
            if (!V(i.a).b()) {
                pc = base + i.b;
                continue;
            }
            break;
        case BOp::JT:
            if (V(i.a).b()) {
                pc = base + i.b;
                continue;
            }
            break;
        case BOp::ForChkI: {
            const qint32 st = V(i.c).i(), v = V(i.a).i(), lim = V(i.b).i();
            if (st >= 0 ? v > lim : v < lim) {
                pc = base + i.d;
                continue;
            }
            break;
        }
        case BOp::ForStepI: {
            Value &c = W(i.a);
            c.setInt(qint32(quint32(c.i()) + quint32(V(i.b).i())));
            f.cur = static_cast<const Stmt *>(i.p);
            backEdge(f);
            pc = base + i.c;
            continue;
        }
        case BOp::ForChkD: {
            const double st = V(i.c).d(), v = V(i.a).d(), lim = V(i.b).d();
            if (st >= 0 ? !(v <= lim) : !(v >= lim)) {
                pc = base + i.d;
                continue;
            }
            break;
        }
        case BOp::ForStepD: {
            Value &c = W(i.a);
            c.setDouble(c.d() + V(i.b).d());
            f.cur = static_cast<const Stmt *>(i.p);
            backEdge(f);
            pc = base + i.c;
            continue;
        }
        case BOp::Loop:
            f.cur = static_cast<const Stmt *>(i.p);
            backEdge(f);
            pc = base + i.a;
            continue;
        case BOp::PGetD: {
            const ObjRef o = V(i.b).obj();
            const MemberInfo *m = static_cast<const MemberInfo *>(i.p);
            double d = 0;
            if (o.isNull()) {
                const Expr *n = code.nodes[size_t(i.d)];
                d = (m->nullDefault.isEmpty() ? defaultValue(n->type) : m->nullDefault).toDouble();
            } else if (!inst->host->model()->getNumber(o, m, &d, S[i.c])) {
                d = inst->host->model()->get(o, m).toDouble();
            }
            W(i.a).setDouble(d);
            break;
        }
        case BOp::PGetO: {
            // ObjPropE::eval with the model's slot.
            const ObjRef o = V(i.b).obj();
            const MemberInfo *m = static_cast<const MemberInfo *>(i.p);
            ObjRef r;
            if (o.isNull()) {
                const Expr *n = code.nodes[size_t(i.d)];
                W(i.a) = m->nullDefault.isEmpty() ? defaultValue(n->type) : m->nullDefault;
            } else if (inst->host->model()->getObject(o, m, &r, S[i.c])) {
                W(i.a) = Value::fromObject(r);
            } else {
                W(i.a) = inst->host->model()->get(o, m);
            }
            break;
        }
        case BOp::CallM: {
            const ObjRef o = V(i.b).obj();
            Value args[16]; // as ObjCallE: absent optional arguments read as Empty
            const qint32 *ops = code.argLists.data() + i.c;
            for (int k = 0; k < i.d; ++k)
                args[k] = V(ops[k]);
            const MemberInfo *m = static_cast<const MemberInfo *>(i.p);
            if (o.isNull()) {
                W(i.a) = defaultValue(code.nodes[size_t(i.f)]->type);
                break;
            }
            Value r;
            if (!inst->host->model()->callFast(o, m, args, i.d, &r, S[i.e]))
                r = inst->host->model()->call(o, m, args, i.d);
            W(i.a) = std::move(r);
            break;
        }
        case BOp::MapSet: {
            const ObjRef o = V(i.a).obj();
            if (!o.isNull())
                inst->host->mapSet(o.handle, V(i.b).str(), V(i.c));
            break;
        }
        case BOp::PSet: {
            const ObjRef o = V(i.a).obj();
            if (!o.isNull()) {
                const MemberInfo *m = static_cast<const MemberInfo *>(i.p);
                const Value &v = V(i.b);
                const double d = i.sub == 0 ? v.d() : double(v.i());
                if (!inst->host->model()->setNumber(o, m, d, S[i.c]))
                    inst->host->model()->set(o, m, i.sub == 0 ? Value::fromDouble(v.d()) : Value::fromInt(v.i()));
            }
            break;
        }
        case BOp::Ret:
            return;
        }
        ++pc;
    }
}

} // namespace obc::vs
