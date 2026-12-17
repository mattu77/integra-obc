#include "Compiler.h"

#include "Bytecode.h"

#include "Builtins.h"
#include "Host.h"
#include "Nodes.h"

#include <deque>

namespace obc::vs {

namespace {

// --- the untyped operator tree of one expression ----------------------------------------
// Operands are typed as soon as they are read (names and members resolve at
// once: "undeclared identifier" right after the name); operators are typed
// when the whole expression has been read, so their errors carry the
// position after the expression's terminator (VL§11.2).
struct PNode {
    enum Kind { Leaf, Bin, Un, Cast, Assign } kind = Leaf;
    Expr *leaf = nullptr;
    Op op = Op::Add;
    Tok assignTok = Tok::Eq; // Assign: = or a compound operator
    PNode *a = nullptr, *b = nullptr;
    const Type *castType = nullptr;
};

enum class Mode { Assign, Cond };

struct Local {
    int slot = 0;
    const Type *type = nullptr;
    bool byRef = false; // a ByRef parameter: the slot holds a Ref
};

// What a name or member resolved to when it can be called.
struct Callable {
    enum Kind { None, User, Builtin, ObjMethod, ValueMethod, Dynamic, SceneProc } kind = None;
    const Proc *proc = nullptr;
    const QList<const MemberInfo *> *overloads = nullptr;
    Expr *receiver = nullptr;
    QByteArray name;   // as written
    QByteArray lower;
};

const char *opName(Op op)
{
    switch (op) {
    case Op::Add: return "add";
    case Op::Sub: return "sub";
    case Op::Mul: return "mul";
    case Op::Div: return "div";
    case Op::IDiv: return "idiv";
    case Op::Mod: return "mod";
    case Op::Pow: return "pow";
    case Op::Cat: return "strAdd";
    case Op::Eq: return "eq";
    case Op::Ne: return "ne";
    case Op::Lt: return "lt";
    case Op::Le: return "le";
    case Op::Gt: return "gt";
    case Op::Ge: return "ge";
    case Op::And: return "lAnd";
    case Op::Or: return "lOr";
    case Op::Xor: return "lXor";
    case Op::Shl: return "shl";
    case Op::Shr: return "shr";
    case Op::Cross: return "cross";
    case Op::Neg: return "uMinus";
    case Op::Not: return "lNot";
    }
    return "";
}

const char *assignName(Tok t)
{
    switch (t) {
    case Tok::PlusEq: return "assignAdd";
    case Tok::MinusEq: return "assignSub";
    case Tok::StarEq: return "assignMul";
    case Tok::SlashEq: return "assignDiv";
    case Tok::BackslashEq: return "assignIDiv";
    case Tok::CaretEq: return "assignPow";
    case Tok::AmpEq: return "assignStrAdd";
    case Tok::ShlEq: return "assignShl";
    case Tok::ShrEq: return "assignShr";
    default: return "assign";
    }
}

Op compoundOp(Tok t)
{
    switch (t) {
    case Tok::PlusEq: return Op::Add;
    case Tok::MinusEq: return Op::Sub;
    case Tok::StarEq: return Op::Mul;
    case Tok::SlashEq: return Op::Div;
    case Tok::BackslashEq: return Op::IDiv;
    case Tok::CaretEq: return Op::Pow;
    case Tok::AmpEq: return Op::Cat;
    case Tok::ShlEq: return Op::Shl;
    default: return Op::Shr;
    }
}

bool isCompound(Tok t)
{
    return t >= Tok::PlusEq && t <= Tok::ShrEq;
}

// Binding powers (VL§6.1): larger binds tighter.
enum Bp { BpAssign = 1, BpOr = 2, BpAnd = 3, BpNot = 4, BpCmp = 5, BpShift = 6, BpCat = 7, BpAdd = 8, BpMod = 9, BpIDiv = 10,
          BpCross = 11, BpMul = 12, BpPow = 13, BpUnary = 14 };

struct Scope {
    QHash<QByteArray, Local> names;
};

class Compiler
{
public:
    Compiler(const QByteArray &src, const CompileOptions &o)
        : m_lex(src), m_opt(o), m_types(Types::instance())
    {
    }

    std::shared_ptr<Program> run();

private:
    // Tokens. The engine reads a whole line before it parses it: a lexical
    // error anywhere on the line comes first (native corpus 08, c02 e03);
    // other errors are placed just after the token they were found at.
    void lexLine()
    {
        for (;;) {
            const Token t = m_lex.next();
            m_buf.push_back(t);
            if (t.kind == Tok::Newline || t.kind == Tok::Eof)
                return;
        }
    }
    const Token &peek(size_t i = 0)
    {
        while (m_buf.size() <= i)
            lexLine(); // the lexer answers Eof again at the end
        return m_buf[i];
    }
    void next()
    {
        peek(0);
        m_cur = m_buf.front();
        m_buf.pop_front();
    }
    [[noreturn]] void fail(const QByteArray &message) { throw CompileError{message, m_cur.end}; }
    bool atEnd() const { return m_cur.kind == Tok::Newline || m_cur.kind == Tok::Eof; }

    // Pre-pass.
    void collect();
    const Type *lenientType(Lexer &lx, Token &t, const QHash<QByteArray, QByteArray> &structNames);

    // Declarations and blocks.
    void topLevel();
    void procedure();
    void structure();
    Block *block(const QList<Tok> &terminators, const char *what);
    Stmt *statement();
    Stmt *dimStatement();
    Stmt *ifStatement();
    Stmt *selectStatement();
    Stmt *forStatement();
    Stmt *forEachStatement();
    Stmt *doStatement();
    Stmt *exprStatement();
    void endOfStatement();
    const Type *parseType();

    // Scopes.
    bool inProc() const { return m_proc != nullptr; }
    Proc *frameProc() { return m_proc ? m_proc : m_prog->init; }
    int newSlot() { return frameProc()->nSlots++; }
    void declareLocal(const QByteArray &lower, const Type *t, int slot, bool byRef = false);
    const Local *findLocal(const QByteArray &lower) const;
    void checkRedefinition(const QByteArray &lower, const QByteArray &written);

    // Expressions.
    PNode *pnode() { return &m_pnodes.emplace_back(); }
    PNode *leaf(Expr *e)
    {
        PNode *p = pnode();
        p->kind = PNode::Leaf;
        p->leaf = e;
        return p;
    }
    PNode *parseExpr(int minBp, Mode mode, bool stmtStart);
    PNode *parseOperand(Mode mode, bool stmtStart);
    bool binaryOp(Mode mode, Op *op, int *bp, bool *assign) const;
    // A complete expression with its terminators, typed at the terminator.
    Expr *topExpr(const QList<Tok> &terms, Mode mode, bool stmtStart = false);
    Expr *nestedExpr(const QList<Tok> &terms, Mode mode);
    void checkTerminator(const QList<Tok> &terms, bool nested);
    Expr *type(PNode *p);
    Expr *typeBinary(Op op, Expr *l, Expr *r, const char *errName);
    Expr *typeAssign(Tok t, Expr *target, Expr *value);
    Expr *typeCat(Expr *l, Expr *r, const char *errName);

    // Operands.
    Expr *primaryName(Callable *call, bool *done);
    Expr *postfix(Expr *base, Callable call, bool stmtStart);
    Expr *member(Expr *base, Callable *call);
    Expr *index(Expr *base, Expr *idx);
    Expr *call(const Callable &c, std::vector<Expr *> args);
    Expr *callArgs(const Callable &c, bool stmtStart, bool *noParen);
    const MemberInfo *resolveOverload(const QList<const MemberInfo *> &list, const QByteArray &name, std::vector<Expr *> &args,
                                      const Type *elem);
    Expr *special(const MemberInfo *m, std::vector<Expr *> &args);

    // Conversions (VL§5).
    bool implicitOk(const Type *from, const Type *to) const;
    Expr *implicit(Expr *e, const Type *to);
    Expr *explicitConv(Expr *e, const Type *to, bool cast, bool *ok);
    Expr *asDouble(Expr *e);
    Expr *asInt(Expr *e);
    Expr *convert(Expr *e, Conv c, const Type *t);
    Expr *constant(const Value &v, const Type *t);
    QByteArray typeName(const Type *t) const { return t ? t->name : QByteArray("Void"); }

    Lexer m_lex;
    Token m_cur;
    std::deque<Token> m_buf;
    CompileOptions m_opt;
    Types &m_types;
    std::shared_ptr<Program> m_prog;
    std::deque<PNode> m_pnodes;
    const Type *m_self = nullptr;
    QHash<QByteArray, Proc *> m_declared;  // pre-pass: procedures by lower-case name
    QList<QByteArray> m_duplicates;        // names defined twice (VL§10)
    Proc *m_proc = nullptr;                // the procedure being compiled
    std::vector<Scope> m_scopes;
    int m_loops = 0, m_dos = 0, m_selects = 0;
    bool m_firstOperand = false;           // the next operand starts an expression ("invalid expression")
    int m_nested = 0;
};

// --- conversions ----------------------------------------------------------------------------

bool isString(const Type *t)
{
    return t && (t->kind == TK::String || t->kind == TK::Text);
}

bool Compiler::implicitOk(const Type *from, const Type *to) const
{
    if (!from || !to)
        return false;
    if (from == to)
        return true;
    if (to->kind == TK::Variant || to->kind == TK::Any)
        return from->kind != TK::Void;
    switch (to->kind) {
    case TK::Double:
        return from->kind == TK::Integer;
    case TK::Vertex:
        return from->kind == TK::Double || from->kind == TK::Integer;
    case TK::String:
    case TK::Text:
        // A Variant converts as (String)v (VL§5.1 [V m02_anim_edits b3: `R = System.Map["k"]`]).
        return isString(from) || from->kind == TK::Variant;
    case TK::Object:
    case TK::Self:
        if (from->kind == TK::Null)
            return true;
        if ((from->kind == TK::Object || from->kind == TK::Self) && from->cls && to->cls)
            return from->cls->derivesFrom(to->cls) || to->cls->name == "Base";
        return false;
    case TK::Script:
        return from->kind == TK::Null;
    case TK::Struct:
        return from->kind == TK::Struct && from->sdef == to->sdef;
    default:
        return false;
    }
}

Expr *Compiler::convert(Expr *e, Conv c, const Type *t)
{
    if (c == Conv::None && e->type == t)
        return e;
    auto *n = m_prog->make<ConvertE>();
    n->x = e;
    n->conv = c;
    n->type = t;
    return n;
}

Expr *Compiler::constant(const Value &v, const Type *t)
{
    auto *c = m_prog->make<ConstE>();
    c->v = v;
    c->type = t;
    return c;
}

Expr *Compiler::asDouble(Expr *e)
{
    if (e->type->kind == TK::Double)
        return e;
    if (auto *c = dynamic_cast<ConstE *>(e); c && c->v.kind() == VK::Int)
        return constant(Value::fromDouble(c->v.i()), m_types.dbl());
    return convert(e, e->type->kind == TK::Integer ? Conv::IntToDouble : Conv::AnyToDouble, m_types.dbl());
}

Expr *Compiler::asInt(Expr *e)
{
    if (e->type->kind == TK::Integer)
        return e;
    return convert(e, e->type->kind == TK::Double ? Conv::DoubleToInt : Conv::AnyToInt, m_types.integer());
}

Expr *Compiler::implicit(Expr *e, const Type *to)
{
    const Type *from = e->type;
    if (from == to || to->kind == TK::Variant || to->kind == TK::Any)
        return e;
    if (to->kind == TK::Double && from->kind == TK::Integer)
        return asDouble(e);
    if (to->kind == TK::Vertex && from->kind == TK::Double)
        return convert(e, Conv::DoubleToVertex, to);
    if (to->kind == TK::Vertex && from->kind == TK::Integer)
        return convert(e, Conv::IntToVertex, to);
    if (from->kind == TK::Null) {
        Expr *c = constant(Value::fromObject({0, to->cls ? to->cls->id : 0}), to);
        return c;
    }
    if ((to->kind == TK::String || to->kind == TK::Text) && from->kind == TK::Variant)
        return convert(e, Conv::AnyToStringC, to);
    return e; // string↔text, object upcasts: same representation
}

// Explicit conversions: typed-Dim initialisers (`cast` false: F-CAT for
// strings, no String → Boolean) and casts / CType (`cast` true: F-CSTR).
Expr *Compiler::explicitConv(Expr *e, const Type *to, bool cast, bool *ok)
{
    *ok = true;
    const Type *from = e->type;
    if (implicitOk(from, to))
        return implicit(e, to);
    const TK f = from->kind;
    switch (to->kind) {
    case TK::String:
    case TK::Text:
        switch (f) {
        case TK::Integer: return convert(e, Conv::IntToString, to);
        case TK::Double: return convert(e, cast ? Conv::DoubleToStringC : Conv::DoubleToStringCat, to);
        case TK::Boolean: return convert(e, cast ? Conv::BoolToStringC : Conv::BoolToStringCat, to);
        case TK::Vertex: return convert(e, cast ? Conv::VertexToStringC : Conv::VertexToStringCat, to);
        case TK::Variant: return convert(e, cast ? Conv::AnyToStringC : Conv::AnyToStringCat, to);
        case TK::Uuid: return convert(e, Conv::UuidToString, to);
        default: break;
        }
        break;
    case TK::Integer:
        switch (f) {
        case TK::Double: return convert(e, Conv::DoubleToInt, to);
        case TK::String:
        case TK::Text: return convert(e, Conv::StringToInt, to);
        case TK::Boolean: return convert(e, Conv::BoolToInt, to);
        case TK::Variant: return convert(e, Conv::AnyToInt, to);
        default: break;
        }
        break;
    case TK::Double:
        switch (f) {
        case TK::String:
        case TK::Text: return convert(e, Conv::StringToDouble, to);
        case TK::Boolean: return convert(e, Conv::BoolToDouble, to);
        case TK::Variant: return convert(e, Conv::AnyToDouble, to);
        default: break;
        }
        break;
    case TK::Boolean:
        switch (f) {
        case TK::Integer:
        case TK::Double: return convert(e, Conv::NumToBool, to);
        case TK::String:
        case TK::Text:
            if (cast)
                return convert(e, Conv::StringToBool, to);
            break;
        case TK::Variant: return convert(e, Conv::AnyToBool, to);
        default: break;
        }
        break;
    case TK::Object:
    case TK::Self:
        if (cast && (f == TK::Object || f == TK::Self))
            return e;
        if (f == TK::Variant)
            return e;
        break;
    case TK::Uuid:
        if (isString(from))
            return convert(e, Conv::StringToUuid, to);
        break;
    default:
        break;
    }
    *ok = false;
    return e;
}

// --- the pre-pass: procedure headers and structures -------------------------------------------

const Type *Compiler::lenientType(Lexer &lx, Token &t, const QHash<QByteArray, QByteArray> &structNames)
{
    if (!t.isWord())
        return nullptr;
    const QByteArray lower = t.text.toLower();
    if (lower == "array") {
        t = lx.next();
        if (t.kind != Tok::LBracket)
            return nullptr;
        t = lx.next();
        const Type *e = lenientType(lx, t, structNames);
        if (!e || t.kind != Tok::RBracket)
            return nullptr;
        t = lx.next();
        return m_types.array(e);
    }
    const Type *r = m_types.builtin(lower);
    if (!r)
        r = m_prog->structs.value(lower);
    if (!r && structNames.contains(lower))
        r = nullptr;
    t = lx.next();
    return r;
}

void Compiler::collect()
{
    // Pass 1: structure names; pass 2: structure members and procedure headers.
    QHash<QByteArray, QByteArray> structNames;
    for (int pass = 0; pass < 2; ++pass) {
        Lexer lx(m_lex.source());
        try {
            Token t = lx.next();
            bool lineStart = true;
            bool inProc = false;
            while (t.kind != Tok::Eof) {
                if (t.kind == Tok::Newline) {
                    lineStart = true;
                    t = lx.next();
                    continue;
                }
                if (lineStart && !inProc && t.kind == Tok::Structure) {
                    t = lx.next();
                    if (!t.isWord())
                        continue;
                    const QByteArray name = t.text;
                    if (pass == 0) {
                        structNames.insert(name.toLower(), name);
                        auto def = std::make_unique<StructDef>();
                        def->name = name;
                        auto ty = std::make_unique<Type>();
                        ty->kind = TK::Struct;
                        ty->name = name;
                        ty->sdef = def.get();
                        m_prog->structs.insert(name.toLower(), ty.get());
                        m_prog->m_structDefs.push_back(std::move(def));
                        m_prog->m_types.push_back(std::move(ty));
                        continue;
                    }
                    auto *def = const_cast<StructDef *>(m_prog->structs.value(name.toLower())->sdef);
                    if (!def->fieldNames.isEmpty())
                        continue; // a second definition: the main pass reports it
                    // Members until End Structure.
                    for (;;) {
                        t = lx.next();
                        if (t.kind == Tok::Eof || t.kind == Tok::EndStructure)
                            break;
                        if (t.kind == Tok::Newline)
                            continue;
                        QList<QByteArray> names;
                        while (t.isWord() && t.kind != Tok::As) {
                            names << t.text;
                            t = lx.next();
                            if (t.kind == Tok::Comma)
                                t = lx.next();
                        }
                        if (t.kind != Tok::As)
                            break;
                        t = lx.next();
                        const Type *ft = lenientType(lx, t, structNames);
                        for (const QByteArray &n : names) {
                            def->fieldNames << n;
                            def->fieldTypes << (ft ? ft : m_types.variant());
                        }
                        while (t.kind != Tok::Newline && t.kind != Tok::Eof)
                            t = lx.next();
                    }
                    continue;
                }
                if (lineStart && !inProc && (t.kind == Tok::Sub || t.kind == Tok::Function)) {
                    inProc = true;
                    if (pass == 0) {
                        t = lx.next();
                        continue;
                    }
                    const bool fn = t.kind == Tok::Function;
                    const Pos at = t.start;
                    t = lx.next();
                    if (!t.isWord())
                        continue;
                    auto proc = std::make_unique<Proc>();
                    proc->name = t.text;
                    proc->isFunction = fn;
                    proc->pos = at;
                    t = lx.next();
                    bool okHeader = t.kind == Tok::LParen;
                    if (okHeader) {
                        t = lx.next();
                        while (t.kind != Tok::RParen && t.kind != Tok::Eof && t.kind != Tok::Newline) {
                            ProcParam p;
                            if (t.kind == Tok::ByVal || t.kind == Tok::ByRef) {
                                p.byRef = t.kind == Tok::ByRef;
                                t = lx.next();
                            }
                            p.name = t.text;
                            t = lx.next();
                            if (t.kind != Tok::As) {
                                okHeader = false;
                                break;
                            }
                            t = lx.next();
                            p.type = lenientType(lx, t, structNames);
                            if (!p.type) {
                                okHeader = false;
                                break;
                            }
                            proc->params.append(p);
                            if (t.kind == Tok::Comma)
                                t = lx.next();
                        }
                        if (okHeader && t.kind == Tok::RParen)
                            t = lx.next();
                        if (fn && okHeader) {
                            if (t.kind == Tok::As) {
                                t = lx.next();
                                proc->ret = lenientType(lx, t, structNames);
                            }
                            if (!proc->ret)
                                okHeader = false;
                        }
                    }
                    if (okHeader) {
                        const QByteArray lower = proc->name.toLower();
                        if (m_declared.contains(lower)) {
                            if (!m_duplicates.contains(lower))
                                m_duplicates << m_declared.value(lower)->name;
                        } else {
                            m_declared.insert(lower, proc.get());
                            m_prog->m_procs.push_back(std::move(proc));
                        }
                    }
                    lineStart = false;
                    continue;
                }
                if (t.kind == Tok::EndSub || t.kind == Tok::EndFunction)
                    inProc = false;
                lineStart = false;
                t = lx.next();
            }
        } catch (const CompileError &) {
            // The main pass reports lexical errors where they occur.
        }
    }
}

// --- scopes ------------------------------------------------------------------------------------

void Compiler::declareLocal(const QByteArray &lower, const Type *t, int slot, bool byRef)
{
    m_scopes.back().names.insert(lower, Local{slot, t, byRef});
}

const Local *Compiler::findLocal(const QByteArray &lower) const
{
    for (auto it = m_scopes.rbegin(); it != m_scopes.rend(); ++it)
        if (auto f = it->names.constFind(lower); f != it->names.cend())
            return &*f;
    return nullptr;
}

void Compiler::checkRedefinition(const QByteArray &lower, const QByteArray &written)
{
    // A Sub's own name is free for its locals (VL§4.2 [V m02_anim_edits b2: `Dim p` in `Sub P()`]);
    // a Function's is its result variable.
    const bool ownSub = m_proc && !m_proc->isFunction && m_proc->name.toLower() == lower;
    const bool clash = findLocal(lower) || m_prog->globalIndex.contains(lower) || (m_declared.contains(lower) && !ownSub)
                       || (m_proc && m_proc->isFunction && m_proc->name.toLower() == lower);
    if (clash)
        fail("'" + written + "': redefinition");
}

// --- the main pass ---------------------------------------------------------------------------

std::shared_ptr<Program> Compiler::run()
{
    m_prog = std::make_shared<Program>();
    m_prog->sceneScript = m_opt.sceneScript;
    m_prog->selfName = m_opt.selfName;
    for (int &c : m_prog->callbacks)
        c = -1;
    m_self = m_types.selfType(m_opt.selfName, m_types.cls(m_opt.sceneScript ? "Scene" : "Container"));
    auto init = std::make_unique<Proc>();
    init->name = "$init";
    init->body = m_prog->make<Block>();
    m_prog->init = init.get();
    m_prog->m_procs.push_back(std::move(init));
    collect();
    m_scopes.emplace_back(); // the init procedure's scope
    next();
    topLevel();
    if (!m_duplicates.isEmpty())
        throw CompileError{"multiple definitions of " + m_duplicates.first() + " found", Pos{1, 1}, false};
    // Procedures in source order, callbacks (VR§4.1).
    std::sort(m_prog->procs.begin(), m_prog->procs.end(), [](const Proc *a, const Proc *b) {
        return a->pos.line != b->pos.line ? a->pos.line < b->pos.line : a->pos.col < b->pos.col;
    });
    for (size_t i = 0; i < m_prog->procs.size(); ++i) {
        Proc *p = m_prog->procs[i];
        p->index = int(i);
        m_prog->procIndex.insert(p->name.toLower(), int(i));
        const Callback cb = callbackOf(*p, m_opt.sceneScript);
        if (cb != Callback::Count && m_prog->callbacks[int(cb)] < 0)
            m_prog->callbacks[int(cb)] = int(i);
    }
    return m_prog;
}

void Compiler::topLevel()
{
    Block *initBody = m_prog->init->body;
    for (;;) {
        while (m_cur.kind == Tok::Newline)
            next();
        switch (m_cur.kind) {
        case Tok::Eof:
            return;
        case Tok::Sub:
        case Tok::Function:
            procedure();
            break;
        case Tok::Structure:
            structure();
            break;
        default: {
            Stmt *s = statement();
            if (s)
                initBody->stmts.push_back(s);
            break;
        }
        }
    }
}

void Compiler::structure()
{
    // The pre-pass defined the members; check the syntax here.
    next();
    if (!m_cur.isWord())
        fail("invalid expression");
    next();
    endOfStatement();
    for (;;) {
        while (m_cur.kind == Tok::Newline)
            next();
        if (m_cur.kind == Tok::EndStructure) {
            next();
            endOfStatement();
            return;
        }
        if (m_cur.kind == Tok::Eof)
            fail("unexpected end-of-file; 'End Structure' expected");
        while (m_cur.isWord() && m_cur.kind != Tok::As) {
            next();
            if (m_cur.kind == Tok::Comma)
                next();
        }
        if (m_cur.kind != Tok::As)
            fail("'As' expected");
        next();
        parseType();
        endOfStatement();
    }
}

void Compiler::procedure()
{
    const bool fn = m_cur.kind == Tok::Function;
    const Pos at = m_cur.start;
    next();
    if (!m_cur.isWord())
        fail("invalid expression");
    const QByteArray name = m_cur.text;
    Proc *proc = m_declared.value(name.toLower());
    if (!proc || proc->pos.line != at.line || proc->pos.col != at.col) {
        // Not the procedure the pre-pass recorded (a duplicate or a header it
        // could not read): compile it into a procedure of its own.
        auto p = std::make_unique<Proc>();
        proc = p.get();
        proc->name = name;
        proc->isFunction = fn;
        proc->pos = at;
        m_prog->m_procs.push_back(std::move(p));
    }
    proc->params.clear();
    next();
    if (m_cur.kind != Tok::LParen)
        fail("'(' expected");
    m_proc = proc;
    proc->nSlots = 0;
    m_scopes.clear();
    m_scopes.emplace_back();
    next();
    while (m_cur.kind != Tok::RParen) {
        ProcParam p;
        if (m_cur.kind == Tok::ByVal || m_cur.kind == Tok::ByRef) {
            p.byRef = m_cur.kind == Tok::ByRef;
            next();
        }
        if (!m_cur.isWord())
            fail("invalid expression");
        p.name = m_cur.text;
        const QByteArray lower = p.name.toLower();
        if (m_scopes.back().names.contains(lower))
            fail("'" + p.name + "': redefinition");
        next();
        if (m_cur.kind != Tok::As)
            fail("'As' expected");
        next();
        p.type = parseType();
        p.slot = proc->nSlots++;
        declareLocal(lower, p.type, p.slot, p.byRef);
        proc->params.append(p);
        if (m_cur.kind == Tok::Comma) {
            next();
            continue;
        }
        if (m_cur.kind != Tok::RParen)
            fail("operator expected");
    }
    for (ProcParam &p : proc->params)
        if (p.byRef)
            p.temp = proc->nSlots++;
    next();
    if (fn) {
        if (m_cur.kind != Tok::As)
            fail("'As' expected");
        next();
        proc->ret = parseType();
        proc->retSlot = proc->nSlots++;
    } else {
        proc->ret = nullptr;
        proc->retSlot = -1;
    }
    endOfStatement();
    proc->body = block({fn ? Tok::EndFunction : Tok::EndSub}, fn ? "'End Function'" : "'End Sub'");
    next();
    endOfStatement();
    m_prog->procs.push_back(proc);
    m_proc = nullptr;
    m_scopes.clear();
    m_scopes.emplace_back();
    // The init procedure's locals (top-level Dims are globals; temps only).
}

const Type *Compiler::parseType()
{
    if (!m_cur.isWord())
        fail("Type name expected.");
    const QByteArray lower = m_cur.text.toLower();
    if (lower == "array") {
        next();
        if (m_cur.kind != Tok::LBracket)
            fail("Type name expected.");
        next();
        const Type *e = parseType();
        if (m_cur.kind != Tok::RBracket)
            fail("Type name expected.");
        next();
        return m_types.array(e);
    }
    const Type *t = m_types.builtin(lower);
    if (!t)
        t = m_prog->structs.value(lower);
    if (!t || t->kind == TK::Void)
        fail("Type name expected.");
    next();
    return t;
}

void Compiler::endOfStatement()
{
    if (m_cur.kind == Tok::Newline) {
        next();
        return;
    }
    if (m_cur.kind != Tok::Eof)
        fail("end of line expected");
}

Block *Compiler::block(const QList<Tok> &terminators, const char *what)
{
    static const QList<Tok> blockWords = {Tok::EndIf2, Tok::EndIf, Tok::EndSelect, Tok::EndStructure, Tok::Else, Tok::ElseIf,
                                          Tok::Case, Tok::CaseElse, Tok::EndSub, Tok::EndFunction};
    Block *b = m_prog->make<Block>();
    m_scopes.emplace_back();
    for (;;) {
        while (m_cur.kind == Tok::Newline)
            next();
        if (terminators.contains(m_cur.kind))
            break;
        if (m_cur.kind == Tok::Eof)
            fail(QByteArray("unexpected end-of-file; ") + what + " expected");
        if (blockWords.contains(m_cur.kind)) {
            const bool procEnd = m_cur.kind == Tok::EndSub || m_cur.kind == Tok::EndFunction;
            if (procEnd && m_scopes.size() == 2 && m_proc)
                fail(QByteArray("unexpected '") + tokenSpelling(m_cur.kind) + "'");
            fail("unexpected keyword '" + m_cur.text + "'");
        }
        if (m_cur.kind == Tok::Sub || m_cur.kind == Tok::Function)
            fail("local function definitions are illegal");
        if (m_cur.kind == Tok::Structure)
            fail("unexpected keyword '" + m_cur.text + "'");
        if (Stmt *s = statement())
            b->stmts.push_back(s);
    }
    m_scopes.pop_back();
    return b;
}

Stmt *Compiler::statement()
{
    const Pos at = m_cur.start;
    Stmt *s = nullptr;
    switch (m_cur.kind) {
    case Tok::Dim:
        s = dimStatement();
        break;
    case Tok::If:
        s = ifStatement();
        break;
    case Tok::SelectCase:
        s = selectStatement();
        break;
    case Tok::For:
        s = forStatement();
        break;
    case Tok::ForEach:
        s = forEachStatement();
        break;
    case Tok::Do:
        s = doStatement();
        break;
    case Tok::ExitSub:
    case Tok::ExitFunction:
    case Tok::ExitFor:
    case Tok::ExitDo:
    case Tok::ExitSelect: {
        auto *e = m_prog->make<ExitS>();
        switch (m_cur.kind) {
        case Tok::ExitFor:
            if (!m_loops)
                fail("internal compiler error");
            e->flow = Flow::ExitFor;
            break;
        case Tok::ExitDo:
            if (!m_dos)
                fail("internal compiler error");
            e->flow = Flow::ExitDo;
            break;
        case Tok::ExitSelect:
            if (!m_selects)
                fail("internal compiler error");
            e->flow = Flow::ExitSelect;
            break;
        default:
            if (!m_proc)
                fail("internal compiler error");
            e->flow = Flow::ExitProc;
            break;
        }
        next();
        endOfStatement();
        s = e;
        break;
    }
    case Tok::EndSub:
    case Tok::EndFunction:
    case Tok::EndIf2:
    case Tok::EndIf:
    case Tok::EndSelect:
    case Tok::EndStructure:
    case Tok::Else:
    case Tok::ElseIf:
    case Tok::Case:
    case Tok::CaseElse:
        fail("unexpected keyword '" + m_cur.text + "'");
    default:
        s = exprStatement();
        break;
    }
    if (s)
        s->pos = at;
    return s;
}

Stmt *Compiler::dimStatement()
{
    // Dim a As T [= e], b, c As T, d = e (VL§4.1).
    std::vector<Stmt *> out;
    next();
    for (;;) {
        QList<QPair<QByteArray, QByteArray>> names; // lower, written
        for (;;) {
            if (m_cur.kind == Tok::Sub || m_cur.kind == Tok::Function)
                fail("local function definitions are illegal");
            if (!m_cur.isWord())
                fail("invalid expression");
            const QByteArray lower = m_cur.text.toLower();
            checkRedefinition(lower, m_cur.text);
            for (const auto &n : std::as_const(names))
                if (n.first == lower)
                    fail("'" + m_cur.text + "': redefinition");
            names << qMakePair(lower, m_cur.text);
            next();
            if (m_cur.kind == Tok::Comma) {
                next();
                continue;
            }
            break;
        }
        const Type *t = nullptr;
        Expr *init = nullptr;
        if (m_cur.kind == Tok::As) {
            next();
            t = parseType();
            if (m_cur.kind == Tok::Eq) {
                next();
                m_firstOperand = true;
                Expr *e = topExpr({Tok::Newline, Tok::Eof, Tok::Comma}, Mode::Assign);
                bool ok = true;
                init = explicitConv(e, t, false, &ok);
                if (!ok)
                    fail("cannot convert type '" + typeName(e->type) + "' into type '" + typeName(t) + "'");
            }
        } else if (m_cur.kind == Tok::Eq && names.size() == 1) {
            next();
            m_firstOperand = true;
            init = topExpr({Tok::Newline, Tok::Eof, Tok::Comma}, Mode::Assign);
            t = init->type ? init->type : m_types.voidT();
        } else {
            fail("',', '=', or 'As' expected");
        }
        for (const auto &n : std::as_const(names)) {
            auto *d = m_prog->make<DimS>();
            d->t = t;
            d->init = init;
            if (!m_proc && m_scopes.size() == 1) {
                d->global = true;
                d->slot = int(m_prog->globals.size());
                m_prog->globals.push_back({n.second, t});
                m_prog->globalIndex.insert(n.first, d->slot);
            } else {
                d->slot = newSlot();
                declareLocal(n.first, t, d->slot);
            }
            out.push_back(d);
        }
        if (m_cur.kind == Tok::Comma) {
            next();
            continue;
        }
        break;
    }
    endOfStatement();
    if (out.size() == 1)
        return out.front();
    auto *b = m_prog->make<Block>();
    b->stmts = out;
    return b;
}

Stmt *Compiler::ifStatement()
{
    auto *s = m_prog->make<IfS>();
    next();
    m_firstOperand = true;
    Expr *cond = topExpr({Tok::Then}, Mode::Cond);
    if (cond->type->kind != TK::Boolean)
        fail("boolean expression expected");
    next();
    if (!atEnd()) {
        // Single-line If: one statement, no Else (VL§7.2).
        auto *b = m_prog->make<Block>();
        m_scopes.emplace_back();
        if (Stmt *one = statement())
            b->stmts.push_back(one);
        m_scopes.pop_back();
        s->arms.push_back({cond, b});
        return s;
    }
    next();
    Block *body = block({Tok::ElseIf, Tok::Else, Tok::EndIf2, Tok::EndIf}, "'End If'");
    s->arms.push_back({cond, body});
    for (;;) {
        if (m_cur.kind == Tok::ElseIf) {
            next();
            m_firstOperand = true;
            Expr *c = topExpr({Tok::Then}, Mode::Cond);
            if (c->type->kind != TK::Boolean)
                fail("boolean expression expected");
            next();
            endOfStatement();
            Block *b = block({Tok::ElseIf, Tok::Else, Tok::EndIf2, Tok::EndIf}, "'End If'");
            s->arms.push_back({c, b});
            continue;
        }
        if (m_cur.kind == Tok::Else) {
            next();
            endOfStatement();
            s->otherwise = block({Tok::EndIf2, Tok::EndIf}, "'End If'");
        }
        break;
    }
    next();
    endOfStatement();
    return s;
}

Stmt *Compiler::selectStatement()
{
    auto *s = m_prog->make<SelectS>();
    next();
    m_firstOperand = true;
    s->selector = topExpr({Tok::Newline, Tok::Eof}, Mode::Assign);
    s->slot = newSlot();
    next();
    auto *sel = m_prog->make<LocalE>();
    sel->slot = s->slot;
    sel->type = s->selector->type;
    ++m_selects;
    for (;;) {
        while (m_cur.kind == Tok::Newline)
            next();
        if (m_cur.kind == Tok::EndSelect)
            break;
        if (m_cur.kind == Tok::Eof)
            fail("unexpected end-of-file; 'End Select' expected");
        if (m_cur.kind == Tok::CaseElse) {
            next();
            endOfStatement();
            s->otherwise = block({Tok::EndSelect}, "'End Select'");
            break;
        }
        if (m_cur.kind != Tok::Case)
            fail("unexpected keyword '" + m_cur.text + "'");
        next();
        SelectS::Arm arm;
        for (;;) {
            if (m_cur.kind == Tok::Is) {
                next();
                Op op;
                switch (m_cur.kind) {
                case Tok::Eq: op = Op::Eq; break;
                case Tok::Ne: op = Op::Ne; break;
                case Tok::Lt: op = Op::Lt; break;
                case Tok::Le: op = Op::Le; break;
                case Tok::Gt: op = Op::Gt; break;
                case Tok::Ge: op = Op::Ge; break;
                default: fail("operator expected");
                }
                next();
                m_firstOperand = true;
                Expr *v = topExpr({Tok::Comma, Tok::Newline, Tok::Eof}, Mode::Cond);
                arm.tests.push_back(typeBinary(op, sel, v, opName(op)));
            } else {
                m_firstOperand = true;
                PNode *item = parseExpr(BpAssign, Mode::Cond, false);
                if (m_cur.kind == Tok::To) {
                    checkTerminator({Tok::To}, false);
                    Expr *lo = type(item);
                    next();
                    m_firstOperand = true;
                    Expr *hi = topExpr({Tok::Comma, Tok::Newline, Tok::Eof}, Mode::Cond);
                    Expr *a = typeBinary(Op::Ge, sel, lo, "ge");
                    Expr *b = typeBinary(Op::Le, sel, hi, "le");
                    auto *both = m_prog->make<LogicE>();
                    both->op = Op::And;
                    both->l = a;
                    both->r = b;
                    both->type = m_types.boolean();
                    arm.tests.push_back(both);
                } else {
                    checkTerminator({Tok::Comma, Tok::Newline, Tok::Eof}, false);
                    // The case test is `item = selector`, with `= selector`
                    // attached to the rightmost operand of a comparison chain
                    // (m07: "Case x > 3" on a Boolean selector is eq:Integer,Boolean).
                    PNode *selNode = leaf(sel);
                    PNode **slot = &item;
                    while ((*slot)->kind == PNode::Bin && ((*slot)->op == Op::Eq || (*slot)->op == Op::Ne || (*slot)->op == Op::Lt
                                                           || (*slot)->op == Op::Le || (*slot)->op == Op::Gt || (*slot)->op == Op::Ge
                                                           || (*slot)->op == Op::And || (*slot)->op == Op::Or || (*slot)->op == Op::Xor))
                        slot = &(*slot)->b;
                    PNode *eq = pnode();
                    eq->kind = PNode::Bin;
                    eq->op = Op::Eq;
                    eq->a = *slot;
                    eq->b = selNode;
                    *slot = eq;
                    Expr *t = type(item);
                    if (t->type->kind != TK::Boolean)
                        fail("boolean expression expected");
                    arm.tests.push_back(t);
                }
            }
            if (m_cur.kind == Tok::Comma) {
                next();
                continue;
            }
            break;
        }
        endOfStatement();
        arm.body = block({Tok::Case, Tok::CaseElse, Tok::EndSelect}, "'End Select'");
        s->arms.push_back(arm);
    }
    --m_selects;
    next();
    endOfStatement();
    return s;
}

Stmt *Compiler::forStatement()
{
    auto *s = m_prog->make<ForS>();
    next();
    if (!m_cur.isWord())
        fail("invalid expression");
    const QByteArray written = m_cur.text, lower = written.toLower();
    Expr *counter = nullptr;
    Callable dummy;
    bool known = findLocal(lower) || m_prog->globalIndex.contains(lower);
    if (known) {
        bool done = false;
        counter = primaryName(&dummy, &done);
    }
    next();
    if (m_cur.kind != Tok::Eq)
        fail("'=' expected");
    next();
    m_firstOperand = true;
    Expr *start = topExpr({Tok::To}, Mode::Assign);
    if (!counter) {
        // VL§4.2: an undeclared counter is declared with the start's type.
        const Type *t = start->type->kind == TK::Double ? m_types.dbl() : m_types.integer();
        const int slot = newSlot();
        // In the enclosing procedure scope (s27 reads it after the loop).
        m_scopes[m_proc ? 0 : 0].names.insert(lower, Local{slot, t, false});
        auto *l = m_prog->make<LocalE>();
        l->slot = slot;
        l->type = t;
        counter = l;
    }
    if (!counter->isVariable() || !counter->type->isNumeric())
        fail("invalid expression");
    s->counter = counter;
    s->real = counter->type->kind == TK::Double;
    next();
    m_firstOperand = true;
    Expr *limit = topExpr({Tok::Step, Tok::Newline, Tok::Eof}, Mode::Assign);
    Expr *step = nullptr;
    if (m_cur.kind == Tok::Step) {
        next();
        m_firstOperand = true;
        step = topExpr({Tok::Newline, Tok::Eof}, Mode::Assign);
    }
    if (!start->type->isNumeric() || !limit->type->isNumeric() || (step && !step->type->isNumeric()))
        fail("invalid operator expression (assign:" + typeName(counter->type) + ',' + typeName(start->type) + ')');
    if (s->real) {
        s->start = asDouble(start);
        s->limit = asDouble(limit);
        s->step = step ? asDouble(step) : nullptr;
    } else {
        s->start = asInt(start);
        s->limit = asInt(limit);
        s->step = step ? asInt(step) : nullptr;
        s->constantBounds = dynamic_cast<ConstE *>(s->limit) && (!s->step || dynamic_cast<ConstE *>(s->step));
    }
    next();
    ++m_loops;
    s->body = block({Tok::Next}, "'Next'");
    --m_loops;
    next();
    if (m_cur.isWord() && m_cur.kind != Tok::Next) {
        Callable c;
        bool done = false;
        primaryName(&c, &done); // "'j': undeclared identifier" (e20)
        next();
    }
    endOfStatement();
    return s;
}

Stmt *Compiler::forEachStatement()
{
    auto *s = m_prog->make<ForEachS>();
    next();
    if (!m_cur.isWord())
        fail("invalid expression");
    const QByteArray lower = m_cur.text.toLower();
    const Local *existing = findLocal(lower);
    next();
    if (m_cur.kind != Tok::In)
        fail("'In' expected");
    next();
    m_firstOperand = true;
    Expr *arr = topExpr({Tok::Newline, Tok::Eof}, Mode::Assign);
    if (arr->type->kind != TK::Array)
        fail("invalid expression");
    auto *el = m_prog->make<LocalE>();
    if (existing && !existing->byRef) {
        el->slot = existing->slot;
        el->type = existing->type;
    } else {
        el->slot = newSlot();
        el->type = arr->type->elem;
        m_scopes.back().names.insert(lower, Local{el->slot, el->type, false});
    }
    s->element = el;
    s->array = arr;
    next();
    ++m_loops;
    s->body = block({Tok::Next}, "'Next'");
    --m_loops;
    next();
    if (m_cur.isWord() && m_cur.kind != Tok::Next)
        next();
    endOfStatement();
    return s;
}

Stmt *Compiler::doStatement()
{
    auto *s = m_prog->make<DoS>();
    next();
    if (m_cur.kind == Tok::While) {
        next();
        m_firstOperand = true;
        s->cond = topExpr({Tok::Newline, Tok::Eof}, Mode::Cond);
        if (s->cond->type->kind != TK::Boolean)
            fail("boolean expression expected");
        s->kind = DoS::PreWhile;
    } else if (!atEnd()) {
        fail("end-of-line or 'While' expected");
    }
    next();
    ++m_dos;
    s->body = block({Tok::Loop}, "'Loop'");
    --m_dos;
    next();
    if (m_cur.kind == Tok::While || m_cur.kind == Tok::Until) {
        if (s->kind == DoS::PreWhile)
            fail("end of line expected");
        s->kind = m_cur.kind == Tok::While ? DoS::PostWhile : DoS::PostUntil;
        next();
        m_firstOperand = true;
        s->cond = topExpr({Tok::Newline, Tok::Eof}, Mode::Cond);
        if (s->cond->type->kind != TK::Boolean)
            fail("boolean expression expected");
    }
    endOfStatement();
    return s;
}

Stmt *Compiler::exprStatement()
{
    m_firstOperand = true;
    Expr *e = topExpr({Tok::Newline, Tok::Eof}, Mode::Assign, true);
    endOfStatement();
    if (auto *a = dynamic_cast<AssignE *>(e)) {
        const TK k = a->target->type->kind;
        if ((k == TK::Integer || k == TK::Double || k == TK::Boolean) && a->value->type->kind == k
            && (dynamic_cast<LocalE *>(a->target) || dynamic_cast<GlobalE *>(a->target) || dynamic_cast<ByRefE *>(a->target))) {
            auto *s = m_prog->make<AssignNumS>();
            s->target = a->target;
            s->value = a->value;
            s->kind = k;
            return s;
        }
    }
    auto *s = m_prog->make<ExprS>();
    s->e = e;
    return s;
}

// --- expressions ----------------------------------------------------------------------------

bool Compiler::binaryOp(Mode mode, Op *op, int *bp, bool *assign) const
{
    *assign = false;
    switch (m_cur.kind) {
    case Tok::Plus: *op = Op::Add; *bp = BpAdd; return true;
    case Tok::Minus: *op = Op::Sub; *bp = BpAdd; return true;
    case Tok::Star: *op = Op::Mul; *bp = BpMul; return true;
    case Tok::Slash: *op = Op::Div; *bp = BpMul; return true;
    case Tok::Cross: *op = Op::Cross; *bp = BpCross; return true;
    case Tok::Backslash: *op = Op::IDiv; *bp = BpIDiv; return true;
    case Tok::Mod: *op = Op::Mod; *bp = BpMod; return true;
    case Tok::Caret: *op = Op::Pow; *bp = BpPow; return true;
    case Tok::Amp: *op = Op::Cat; *bp = BpCat; return true;
    case Tok::Shl: *op = Op::Shl; *bp = BpShift; return true;
    case Tok::Shr: *op = Op::Shr; *bp = BpShift; return true;
    case Tok::EqEq: *op = Op::Eq; *bp = BpCmp; return true;
    case Tok::Ne: *op = Op::Ne; *bp = BpCmp; return true;
    case Tok::Lt: *op = Op::Lt; *bp = BpCmp; return true;
    case Tok::Le: *op = Op::Le; *bp = BpCmp; return true;
    case Tok::Gt: *op = Op::Gt; *bp = BpCmp; return true;
    case Tok::Ge: *op = Op::Ge; *bp = BpCmp; return true;
    case Tok::And: *op = Op::And; *bp = BpAnd; return true;
    case Tok::Or: *op = Op::Or; *bp = BpOr; return true;
    case Tok::Xor: *op = Op::Xor; *bp = BpOr; return true;
    case Tok::Eq:
        if (mode == Mode::Cond) {
            *op = Op::Eq;
            *bp = BpCmp;
        } else {
            *assign = true;
            *bp = BpAssign;
        }
        return true;
    default:
        if (mode == Mode::Assign && isCompound(m_cur.kind)) {
            *assign = true;
            *bp = BpAssign;
            return true;
        }
        return false;
    }
}

PNode *Compiler::parseExpr(int minBp, Mode mode, bool stmtStart)
{
    PNode *left = parseOperand(mode, stmtStart);
    for (;;) {
        Op op;
        int bp = 0;
        bool assign = false;
        if (!binaryOp(mode, &op, &bp, &assign) || bp < minBp)
            break;
        const Tok t = m_cur.kind;
        next();
        PNode *right = parseExpr(assign ? bp : bp + 1, mode, false);
        PNode *n = pnode();
        if (assign) {
            n->kind = PNode::Assign;
            n->assignTok = t;
        } else {
            n->kind = PNode::Bin;
            n->op = op;
        }
        n->a = left;
        n->b = right;
        left = n;
    }
    return left;
}

PNode *Compiler::parseOperand(Mode mode, bool stmtStart)
{
    const bool first = m_firstOperand;
    m_firstOperand = false;
    switch (m_cur.kind) {
    case Tok::Int: {
        Expr *e = constant(Value::fromInt(qint32(m_cur.ival)), m_types.integer());
        next();
        return leaf(e);
    }
    case Tok::Double: {
        Expr *e = constant(Value::fromDouble(m_cur.dval), m_types.dbl());
        next();
        return leaf(e);
    }
    case Tok::String:
    case Tok::True:
    case Tok::False:
    case Tok::Null: {
        Expr *e = m_cur.kind == Tok::String  ? constant(Value::fromString(m_cur.text), m_types.string())
                  : m_cur.kind == Tok::Null ? constant(Value::fromObject({}), m_types.null())
                                            : constant(Value::fromBool(m_cur.kind == Tok::True), m_types.boolean());
        Expr *r = postfix(e, {}, false);
        return leaf(r);
    }
    case Tok::Minus: {
        next();
        PNode *x = parseExpr(BpUnary, mode, false);
        PNode *n = pnode();
        n->kind = PNode::Un;
        n->op = Op::Neg;
        n->a = x;
        return n;
    }
    case Tok::Not: {
        next();
        PNode *x = parseExpr(BpNot, mode, false);
        PNode *n = pnode();
        n->kind = PNode::Un;
        n->op = Op::Not;
        n->a = x;
        return n;
    }
    case Tok::LParen: {
        // A cast "(Type)x" or a parenthesised expression (VL§12 notes).
        const Token t1 = peek(0);
        if (t1.isWord()) {
            const Token t2 = peek(1);
            const QByteArray lower = t1.text.toLower();
            const Type *ct = m_types.builtin(lower);
            if (!ct)
                ct = m_prog->structs.value(lower);
            if (t2.kind == Tok::RParen && ct && ct->kind != TK::Void && !findLocal(lower) && !m_prog->globalIndex.contains(lower)) {
                next();
                next();
                next();
                PNode *x = parseExpr(BpUnary, mode, false);
                PNode *n = pnode();
                n->kind = PNode::Cast;
                n->castType = ct;
                n->a = x;
                return n;
            }
        }
        next();
        ++m_nested;
        m_firstOperand = false;
        PNode *inner = parseExpr(BpAssign, mode, false);
        --m_nested;
        if (m_cur.kind != Tok::RParen)
            fail(atEnd() ? "internal compiler error" : "operator expected");
        if (peek().kind == Tok::Dot || peek().kind == Tok::LBracket) {
            Expr *e = type(inner);
            return leaf(postfix(e, {}, false));
        }
        next();
        return inner;
    }
    default:
        break;
    }
    if (m_cur.kind == Tok::Sub || m_cur.kind == Tok::Function) {
        if (m_proc)
            fail("local function definitions are illegal");
    }
    const bool operatorWord = m_cur.kind == Tok::And || m_cur.kind == Tok::Or || m_cur.kind == Tok::Xor || m_cur.kind == Tok::Mod
                              || m_cur.kind == Tok::Cross || m_cur.kind == Tok::Eqv || m_cur.kind == Tok::Imp;
    // An operator where an operand belongs: "invalid operator" (08: "1 +* 2").
    if (operatorWord || (m_cur.kind >= Tok::Plus && m_cur.kind <= Tok::Shr && m_cur.kind != Tok::Minus) || isCompound(m_cur.kind))
        if (!first)
            fail("invalid operator");
    if (m_cur.isWord() && !operatorWord && m_cur.kind < Tok::EndIf2) {
        Callable c;
        bool done = false;
        Expr *e = primaryName(&c, &done);
        return leaf(postfix(e, c, stmtStart));
    }
    fail(first ? "invalid expression" : "internal compiler error");
}

void Compiler::checkTerminator(const QList<Tok> &terms, bool nested)
{
    if (terms.contains(m_cur.kind))
        return;
    if (nested && atEnd())
        fail("internal compiler error");
    fail("operator expected");
}

Expr *Compiler::topExpr(const QList<Tok> &terms, Mode mode, bool stmtStart)
{
    PNode *p = parseExpr(BpAssign, mode, stmtStart);
    checkTerminator(terms, false);
    return type(p);
}

Expr *Compiler::nestedExpr(const QList<Tok> &terms, Mode mode)
{
    m_firstOperand = true;
    ++m_nested;
    PNode *p = parseExpr(BpAssign, mode, false);
    --m_nested;
    checkTerminator(terms, true);
    return type(p);
}

// --- typing ------------------------------------------------------------------------------------

Expr *Compiler::type(PNode *p)
{
    switch (p->kind) {
    case PNode::Leaf:
        return p->leaf;
    case PNode::Bin: {
        Expr *l = type(p->a);
        Expr *r = type(p->b);
        return typeBinary(p->op, l, r, opName(p->op));
    }
    case PNode::Un: {
        Expr *x = type(p->a);
        const TK k = x->type->kind;
        if (p->op == Op::Neg) {
            if (k != TK::Integer && k != TK::Double && k != TK::Vertex && k != TK::Matrix)
                fail("invalid operator expression (uMinus:" + typeName(x->type) + ')');
            if (auto *c = dynamic_cast<ConstE *>(x)) {
                if (k == TK::Integer)
                    return constant(Value::fromInt(qint32(0u - quint32(c->v.i()))), x->type);
                if (k == TK::Double)
                    return constant(Value::fromDouble(-c->v.d()), x->type);
            }
            auto *n = m_prog->make<NegE>();
            n->x = x;
            n->type = x->type;
            return n;
        }
        if (k != TK::Boolean && k != TK::Integer)
            fail("invalid operator expression (lNot:" + typeName(x->type) + ')');
        auto *n = m_prog->make<NotE>();
        n->x = x;
        n->type = x->type;
        return n;
    }
    case PNode::Cast: {
        Expr *x = type(p->a);
        bool ok = true;
        Expr *r = explicitConv(x, p->castType, true, &ok);
        if (!ok)
            fail("invalid type cast (" + typeName(x->type) + " -> " + typeName(p->castType) + ')');
        if (r == x && x->type != p->castType && (p->castType->isObject() || p->castType->kind == TK::Variant)) {
            auto *c = m_prog->make<ConvertE>();
            c->x = x;
            c->type = p->castType;
            return c;
        }
        return r;
    }
    case PNode::Assign: {
        Expr *target = type(p->a);
        Expr *value = type(p->b);
        return typeAssign(p->assignTok, target, value);
    }
    }
    return nullptr;
}

Expr *Compiler::typeAssign(Tok t, Expr *target, Expr *value)
{
    const char *name = assignName(t);
    Expr *v = value;
    if (isCompound(t)) {
        const Op op = compoundOp(t);
        // a op= b is a = a op b; the result must assign without conversion,
        // except that Integer \= and /= stay Integer (VL§6.5).
        Expr *r = nullptr;
        try {
            r = op == Op::Cat ? typeCat(target, value, name) : typeBinary(op, target, value, name);
        } catch (const CompileError &) {
            fail(QByteArray("invalid operator expression (") + name + ':' + typeName(target->type) + ',' + typeName(value->type) + ')');
        }
        if (!implicitOk(r->type, target->type))
            fail(QByteArray("invalid operator expression (") + name + ':' + typeName(target->type) + ',' + typeName(value->type) + ')');
        v = implicit(r, target->type);
    } else {
        // A `Text & String` chain (typed Base, VL§3) assigns to a String as the string it is
        // [V m01_bbox a7: `R = CStr(x) & " t=[" & c.Geometry.Text & "]"`].
        const bool textCat = dynamic_cast<CatE *>(value) && (target->type->kind == TK::String || target->type->kind == TK::Text);
        if (!textCat && !implicitOk(value->type, target->type))
            fail(QByteArray("invalid operator expression (") + name + ':' + typeName(target->type) + ',' + typeName(value->type) + ')');
        v = textCat ? value : implicit(value, target->type);
    }
    if (const QByteArray ro = target->readOnlyName(); !ro.isEmpty())
        fail("'" + ro + "': property is read-only");
    if (!target->isVariable() && !target->assignable() && !dynamic_cast<ArrayIndexE *>(target) && !dynamic_cast<FieldE *>(target))
        fail("left-hand side of assignment must be a variable or property");
    auto *a = m_prog->make<AssignE>();
    a->target = target;
    a->value = v;
    a->type = target->type;
    return a;
}

Expr *Compiler::typeCat(Expr *l, Expr *r, const char *errName)
{
    const TK a = l->type->kind, b = r->type->kind;
    auto isBase = [](const Type *t) { return t->kind == TK::Object && t->cls && t->cls->name == "Base"; };
    // A text geometry's string with a String is typed Base in the engine (o12).
    if (a == TK::Text || b == TK::Text || isBase(l->type) || isBase(r->type)) {
        const bool okL = isString(l->type) || isBase(l->type), okR = isString(r->type) || isBase(r->type);
        if (!okL || !okR)
            fail(QByteArray("invalid operator expression (") + errName + ':' + typeName(a == TK::Text ? m_types.objectNamed("Base") : l->type) + ','
                 + typeName(b == TK::Text ? m_types.objectNamed("Base") : r->type) + ')');
        auto *c = m_prog->make<CatE>();
        c->l = l;
        c->r = r;
        c->type = m_types.objectNamed("Base");
        return c;
    }
    const bool sl = a == TK::String || a == TK::Variant, sr = b == TK::String || b == TK::Variant;
    if (!sl && !sr)
        fail(QByteArray("invalid operator expression (") + errName + ':' + typeName(l->type) + ',' + typeName(r->type) + ')');
    auto catOk = [](TK k) {
        return k == TK::String || k == TK::Variant || k == TK::Integer || k == TK::Double || k == TK::Boolean || k == TK::Vertex;
    };
    if (!catOk(a))
        fail("invalid type cast (" + typeName(l->type) + " -> String)");
    if (!catOk(b))
        fail("invalid type cast (" + typeName(r->type) + " -> String)");
    auto *c = m_prog->make<CatE>();
    c->l = l;
    c->r = r;
    c->type = m_types.string();
    if (auto *lc = dynamic_cast<CatE *>(l); lc && lc->type == c->type) {
        c->parts = lc->parts.empty() ? std::vector<Expr *>{lc->l, lc->r} : lc->parts;
        c->parts.push_back(r);
    }
    return c;
}

Expr *Compiler::typeBinary(Op op, Expr *l, Expr *r, const char *errName)
{
    const Type *lt = l->type, *rt = r->type;
    const TK a = lt->kind, b = rt->kind;
    auto bad = [&]() -> Expr * {
        // Mixed numeric operands are promoted before the check (o54: "lAnd:Double,Double").
        const bool mixed = lt->isNumeric() && rt->isNumeric() && lt != rt;
        fail(QByteArray("invalid operator expression (") + errName + ':' + typeName(mixed ? m_types.dbl() : lt) + ','
             + typeName(mixed ? m_types.dbl() : rt) + ')');
    };
    const bool ints = a == TK::Integer && b == TK::Integer;
    const bool nums = lt->isNumeric() && rt->isNumeric();
    auto intBin = [&](Op o, Expr *x, Expr *y) {
        auto *n = m_prog->make<IntBinE>();
        n->op = o;
        n->l = x;
        n->r = y;
        n->type = m_types.integer();
        return n;
    };
    auto dblBin = [&](Op o) {
        auto *n = m_prog->make<DblBinE>();
        n->op = o;
        n->l = asDouble(l);
        n->r = asDouble(r);
        n->type = m_types.dbl();
        return n;
    };
    auto vecBin = [&](Op o, const Type *t, Expr *x, Expr *y) {
        auto *n = m_prog->make<VecBinE>();
        n->op = o;
        n->l = x;
        n->r = y;
        n->type = t;
        return n;
    };
    auto cmp = [&]() -> Expr * {
        auto *n = m_prog->make<CmpE>();
        n->op = op;
        n->l = l;
        n->r = r;
        n->type = m_types.boolean();
        return n;
    };
    switch (op) {
    case Op::Add:
    case Op::Sub:
        if (ints)
            return intBin(op, l, r);
        if (nums)
            return dblBin(op);
        if (a == b && (a == TK::Vertex || a == TK::Matrix || a == TK::Color))
            return vecBin(op, lt, l, r);
        return bad();
    case Op::Mul:
        if (ints)
            return intBin(op, l, r);
        if (nums)
            return dblBin(op);
        if (a == TK::Vertex && b == TK::Vertex)
            return vecBin(op, m_types.dbl(), l, r);
        if (a == TK::Vertex && rt->isNumeric())
            return vecBin(op, lt, l, asDouble(r));
        if (lt->isNumeric() && b == TK::Vertex)
            return vecBin(op, rt, asDouble(l), r);
        if (a == b && (a == TK::Matrix || a == TK::Color))
            return vecBin(op, lt, l, r);
        return bad();
    case Op::Div:
        if (ints)
            return intBin(op, l, r);
        if (nums)
            return dblBin(op);
        if (a == TK::Vertex && rt->isNumeric())
            return vecBin(op, lt, l, asDouble(r));
        return bad();
    case Op::IDiv:
        if (!nums)
            return bad();
        return intBin(op, asInt(l), asInt(r));
    case Op::Mod:
    case Op::Pow:
        if (ints)
            return intBin(op, l, r);
        if (nums)
            return dblBin(op);
        return bad();
    case Op::Cat:
        return typeCat(l, r, errName);
    case Op::Shl:
    case Op::Shr:
        if (!ints)
            return bad();
        return intBin(op, l, r);
    case Op::Cross:
        if (a != TK::Vertex || b != TK::Vertex)
            return bad();
        return vecBin(op, lt, l, r);
    case Op::And:
    case Op::Or:
    case Op::Xor:
        if (ints)
            return intBin(op, l, r);
        if (a == TK::Boolean && b == TK::Boolean) {
            auto *n = m_prog->make<LogicE>();
            n->op = op;
            n->l = l;
            n->r = r;
            n->type = m_types.boolean();
            return n;
        }
        return bad();
    case Op::Eq:
    case Op::Ne:
    case Op::Lt:
    case Op::Le:
    case Op::Gt:
    case Op::Ge: {
        if (nums) {
            auto *n = m_prog->make<NumCmpE>();
            n->op = op;
            n->ints = ints;
            n->l = ints ? l : asDouble(l);
            n->r = ints ? r : asDouble(r);
            n->type = m_types.boolean();
            return n;
        }
        if (isString(lt) && isString(rt))
            return cmp();
        // A shared-memory element (a Variant) compares by its run-time value
        // (census: "map[key] = <Integer>").
        const auto scalar = [](TK k) {
            return k == TK::Variant || k == TK::Integer || k == TK::Double || k == TK::Boolean || k == TK::String || k == TK::Text;
        };
        if ((a == TK::Variant || b == TK::Variant) && scalar(a) && scalar(b))
            return cmp();
        if (op != Op::Eq && op != Op::Ne)
            return bad();
        if (a == b && (a == TK::Boolean || a == TK::Vertex || a == TK::Color || a == TK::Matrix || a == TK::Uuid))
            return cmp();
        const bool lo = a == TK::Object || a == TK::Self || a == TK::Null, ro = b == TK::Object || b == TK::Self || b == TK::Null;
        if (lo && ro)
            return cmp();
        return bad();
    }
    default:
        return bad();
    }
}

// --- operands --------------------------------------------------------------------------------

Expr *Compiler::primaryName(Callable *c, bool *done)
{
    *done = false;
    const QByteArray written = m_cur.text, lower = written.toLower();
    auto thisE = [&]() {
        auto *t = m_prog->make<ThisE>();
        t->type = m_self;
        return t;
    };
    // Locals and parameters.
    if (const Local *l = findLocal(lower)) {
        if (l->byRef) {
            auto *e = m_prog->make<ByRefE>();
            e->slot = l->slot;
            e->type = l->type;
            return e;
        }
        auto *e = m_prog->make<LocalE>();
        e->slot = l->slot;
        e->type = l->type;
        return e;
    }
    // A function's own name: its return value, unless called (VL§10).
    if (m_proc && m_proc->isFunction && m_proc->name.toLower() == lower && peek().kind != Tok::LParen) {
        auto *e = m_prog->make<LocalE>();
        e->slot = m_proc->retSlot;
        e->type = m_proc->ret;
        return e;
    }
    if (const int g = m_prog->globalIndex.value(lower, -1); g >= 0) {
        auto *e = m_prog->make<GlobalE>();
        e->index = g;
        e->type = m_prog->globals[size_t(g)].type;
        return e;
    }
    if (Proc *p = m_declared.value(lower)) {
        c->kind = Callable::User;
        c->proc = p;
        c->name = p->name;
        c->lower = lower;
        return nullptr;
    }
    if (lower == "this")
        return thisE();
    // Members of `this` (VL§9.1).
    if (const auto *list = m_self->cls->find(lower)) {
        Expr *self = thisE();
        if (list->first()->kind == MemberInfo::Property) {
            Callable dummy;
            return member(self, &dummy);
        }
        c->kind = Callable::ObjMethod;
        c->overloads = list;
        c->receiver = self;
        c->name = list->first()->name;
        c->lower = lower;
        if (builtinImpl(list->first()))
            c->kind = Callable::ValueMethod;
        return nullptr;
    }
    if (const auto *list = m_types.global()->find(lower)) {
        c->kind = Callable::Builtin;
        c->overloads = list;
        c->name = list->first()->name;
        c->lower = lower;
        return nullptr;
    }
    if (const Types::Constant *k = m_types.constant(lower))
        return constant(k->value, k->type);
    if (lower == "ctype") {
        c->kind = Callable::Builtin;
        c->name = written;
        c->lower = lower;
        return nullptr;
    }
    fail("'" + written + "': undeclared identifier");
}

Expr *Compiler::member(Expr *base, Callable *c)
{
    const QByteArray written = m_cur.text, lower = written.toLower();
    const Type *t = base->type;
    auto noMember = [&]() -> Expr * { fail("'" + written + "': no such member in type '" + typeName(t) + "'"); };
    switch (t->kind) {
    case TK::Vertex:
        if (lower == "x" || lower == "y" || lower == "z") {
            auto *v = m_prog->make<VertexCompE>();
            v->base = base;
            v->comp = lower[0] - 'x';
            v->type = m_types.dbl();
            return v;
        }
        break;
    case TK::Struct: {
        const int fi = t->sdef->field(lower);
        if (fi < 0)
            return noMember();
        auto *f = m_prog->make<FieldE>();
        f->base = base;
        f->field = fi;
        f->type = t->sdef->fieldTypes[fi];
        return f;
    }
    case TK::Script:
        c->kind = Callable::Dynamic;
        c->receiver = base;
        c->name = written;
        c->lower = lower;
        return nullptr;
    case TK::Self:
        // The script's own procedures and globals, then the class.
        if (Proc *p = m_declared.value(lower)) {
            c->kind = Callable::User;
            c->proc = p;
            c->name = p->name;
            c->lower = lower;
            return nullptr;
        }
        if (const int g = m_prog->globalIndex.value(lower, -1); g >= 0) {
            auto *e = m_prog->make<GlobalE>();
            e->index = g;
            e->type = m_prog->globals[size_t(g)].type;
            return e;
        }
        break;
    default:
        break;
    }
    const ClassInfo *cls = t->cls;
    const QList<const MemberInfo *> *list = cls ? cls->find(lower) : nullptr;
    if (!list && t->kind == TK::Object && cls && cls->name == "Scene") {
        // Scene.<member>: the scene script's interface (VL§9.3).
        const Program *sp = m_opt.sceneScript ? m_prog.get() : m_opt.sceneProgram.get();
        if (sp) {
            if (const int g = sp->globalIndex.value(lower, -1); g >= 0) {
                auto *e = m_prog->make<SceneGlobalE>();
                e->name = lower;
                e->type = sp->globals[size_t(g)].type;
                return e;
            }
            const Proc *p = nullptr;
            if (sp == m_prog.get())
                p = m_declared.value(lower);
            else if (const int pi = sp->procIndex.value(lower, -1); pi >= 0)
                p = sp->procs[size_t(pi)];
            if (p) {
                c->kind = Callable::SceneProc;
                c->proc = p;
                c->name = p->name;
                c->lower = lower;
                return nullptr;
            }
        }
    }
    if (!list)
        return noMember();
    const MemberInfo *m = list->first();
    if (m->kind == MemberInfo::Method) {
        c->kind = cls->valueType || builtinImpl(m) ? Callable::ValueMethod : Callable::ObjMethod;
        c->overloads = list;
        c->receiver = base;
        c->name = m->name;
        c->lower = lower;
        return nullptr;
    }
    // Properties.
    const Type *pt = m->type == m_types.any() && t->elem ? t->elem : m->type;
    if (const PropImpl *pi = propImpl(m)) {
        auto *v = m_prog->make<ValuePropE>();
        v->base = base;
        v->get = pi->get;
        v->set = pi->set;
        v->name = m->name;
        v->type = pt;
        return v;
    }
    if (cls->valueType) {
        // A documented value-type property without an implementation: its default.
        auto *v = m_prog->make<ValuePropE>();
        v->base = base;
        v->get = [](Frame &, const Value &) { return Value(); };
        v->name = m->name;
        v->type = pt;
        return convert(v, Conv::None, pt);
    }
    auto *o = m_prog->make<ObjPropE>();
    o->obj = base;
    o->m = m;
    o->type = pt;
    return o;
}

Expr *Compiler::index(Expr *base, Expr *idx)
{
    const Type *t = base->type;
    switch (t->kind) {
    case TK::Array: {
        if (!idx->type->isNumeric())
            fail("invalid argument types in function call");
        auto *e = m_prog->make<ArrayIndexE>();
        e->base = base;
        e->index = asInt(idx);
        e->type = t->elem;
        return e;
    }
    case TK::Vertex: {
        auto *e = m_prog->make<VertexCompE>();
        e->base = base;
        e->index = asInt(idx);
        e->type = m_types.dbl();
        return e;
    }
    case TK::Matrix: {
        auto *e = m_prog->make<MatrixIndexE>();
        e->base = base;
        e->index = asInt(idx);
        e->type = m_types.dbl();
        return e;
    }
    case TK::StringMap: {
        auto *e = m_prog->make<StringMapIndexE>();
        e->base = base;
        e->key = idx;
        e->type = m_types.variant();
        return e;
    }
    case TK::Object:
        if (t->cls && t->cls->name == "SharedMemory") {
            if (!isString(idx->type))
                fail("invalid argument types in function call");
            auto *e = m_prog->make<MapIndexE>();
            e->map = base;
            e->key = idx;
            e->type = m_types.variant();
            return e;
        }
        break;
    default:
        break;
    }
    fail("invalid expression");
}

Expr *Compiler::postfix(Expr *base, Callable c, bool stmtStart)
{
    for (;;) {
        if (c.kind != Callable::None) {
            bool noParen = false;
            base = callArgs(c, stmtStart, &noParen);
            c = Callable{};
            if (noParen)
                return base; // the statement's arguments ran to its end (cur is the newline)
            stmtStart = false;
            continue;
        }
        const Tok ch = peek().kind;
        if (ch == Tok::Dot) {
            next();
            next();
            if (!m_cur.isWord())
                fail("invalid expression");
            base = member(base, &c);
            continue;
        }
        if (ch == Tok::LBracket) {
            next();
            next();
            Expr *idx = nestedExpr({Tok::RBracket}, Mode::Assign);
            base = index(base, idx);
            continue;
        }
        break;
    }
    next();
    return base;
}

Expr *Compiler::callArgs(const Callable &c, bool stmtStart, bool *noParen)
{
    *noParen = false;
    std::vector<Expr *> args;
    // CType(x, T): the second argument is a type (VL§5.2).
    if (c.kind == Callable::Builtin && c.lower == "ctype") {
        if (peek().kind != Tok::LParen)
            fail("invalid function call syntax; '(' expected");
        next();
        next();
        Expr *x = nestedExpr({Tok::Comma}, Mode::Assign);
        next();
        const Type *t = parseType();
        if (m_cur.kind != Tok::RParen)
            fail("operator expected");
        bool ok = true;
        Expr *r = explicitConv(x, t, true, &ok);
        if (!ok)
            fail("invalid type cast (" + typeName(x->type) + " -> " + typeName(t) + ')');
        return r;
    }
    if (peek().kind == Tok::LParen) {
        next();
        if (peek().kind == Tok::RParen) {
            Expr *r = call(c, {});
            next();
            return r;
        }
        next();
        for (;;) {
            args.push_back(nestedExpr({Tok::Comma, Tok::RParen}, Mode::Assign));
            if (m_cur.kind == Tok::Comma) {
                next();
                continue;
            }
            break;
        }
        return call(c, args);
    }
    const bool isSub = c.kind == Callable::User ? !c.proc->isFunction : true;
    if (stmtStart) {
        // A call statement without parentheses (VL§6.6): `Two "a", "b"`, `Println`, `s.MakeUpper`.
        *noParen = true;
        next();
        if (!atEnd()) {
            for (;;) {
                m_firstOperand = true;
                PNode *p = parseExpr(BpAssign, Mode::Assign, false);
                checkTerminator({Tok::Comma, Tok::Newline, Tok::Eof}, false);
                args.push_back(type(p));
                if (m_cur.kind == Tok::Comma) {
                    next();
                    continue;
                }
                break;
            }
        }
        return call(c, args);
    }
    Q_UNUSED(isSub);
    fail("invalid function call syntax; '(' expected");
}

const MemberInfo *Compiler::resolveOverload(const QList<const MemberInfo *> &list, const QByteArray &name, std::vector<Expr *> &args,
                                            const Type *elem)
{
    auto ptype = [&](const Param &p) { return p.type == m_types.any() ? (elem ? elem : m_types.variant()) : p.type; };
    QList<const MemberInfo *> arity;
    for (const MemberInfo *m : list)
        if (m->params.size() == qsizetype(args.size()))
            arity << m;
    if (arity.isEmpty())
        fail("function '" + name + "' does not take " + QByteArray::number(qsizetype(args.size())) + " parameters");
    for (const MemberInfo *m : std::as_const(arity)) {
        bool exact = true;
        for (size_t i = 0; i < args.size() && exact; ++i) {
            const Type *pt = ptype(m->params[qsizetype(i)]);
            exact = args[i]->type == pt || (isString(args[i]->type) && isString(pt));
        }
        if (exact)
            return m;
    }
    for (const MemberInfo *m : std::as_const(arity)) {
        bool ok = true;
        for (size_t i = 0; i < args.size() && ok; ++i)
            ok = implicitOk(args[i]->type, ptype(m->params[qsizetype(i)]));
        if (ok)
            return m;
    }
    fail("invalid argument types in function call");
}

// Conversions and the maths fast path for the global procedures.
Expr *Compiler::special(const MemberInfo *m, std::vector<Expr *> &args)
{
    const QByteArray &n = m->name;
    if (args.size() == 1 && (n == "CStr" || n == "CInt" || n == "CDbl" || n == "CBool" || n == "CUuid")) {
        Expr *x = args[0];
        const TK k = x->type->kind;
        auto mk = [&](Conv cv) { return convert(x, cv, m->type); };
        if (n == "CStr") {
            switch (k) {
            case TK::Integer: return mk(Conv::IntToString);
            case TK::Double: return mk(Conv::DoubleToStringC);
            case TK::Boolean: return mk(Conv::BoolToStringC);
            case TK::Vertex: return mk(Conv::VertexToStringC);
            case TK::Uuid: return mk(Conv::UuidToString);
            case TK::String:
            case TK::Text: return mk(Conv::None);
            default: return mk(Conv::AnyToStringC);
            }
        }
        if (n == "CInt") {
            switch (k) {
            case TK::Integer: return x;
            case TK::Double: return mk(Conv::DoubleToInt);
            case TK::Boolean: return mk(Conv::BoolToInt);
            case TK::String:
            case TK::Text: return mk(Conv::StringToInt);
            default: return mk(Conv::AnyToInt);
            }
        }
        if (n == "CDbl") {
            switch (k) {
            case TK::Double: return x;
            case TK::Integer: return asDouble(x);
            case TK::Boolean: return mk(Conv::BoolToDouble);
            case TK::String:
            case TK::Text: return mk(Conv::StringToDouble);
            default: return mk(Conv::AnyToDouble);
            }
        }
        if (n == "CBool") {
            switch (k) {
            case TK::Boolean: return x;
            case TK::Integer:
            case TK::Double: return mk(Conv::NumToBool);
            case TK::String:
            case TK::Text: return mk(Conv::StringToBool);
            case TK::Uuid: return mk(Conv::UuidToBool);
            default: return mk(Conv::AnyToBool);
            }
        }
        return mk(Conv::StringToUuid);
    }
    if (args.size() == 1 && m->params.size() == 1 && m->params[0].type == m_types.dbl() && m->type == m_types.dbl()) {
        if (MathFn fn = mathImpl(m)) {
            auto *e = m_prog->make<MathE>();
            e->fn = fn;
            e->x = args[0];
            e->type = m_types.dbl();
            return e;
        }
    }
    return nullptr;
}

Expr *Compiler::call(const Callable &c, std::vector<Expr *> args)
{
    switch (c.kind) {
    case Callable::User:
    case Callable::SceneProc: {
        const Proc *p = c.proc;
        if (p->params.size() != qsizetype(args.size()))
            fail("function '" + p->name + "' does not take " + QByteArray::number(qsizetype(args.size())) + " parameters");
        for (size_t i = 0; i < args.size(); ++i)
            if (!implicitOk(args[i]->type, p->params[qsizetype(i)].type))
                fail("invalid argument types in function call");
        if (c.kind == Callable::SceneProc && p != m_declared.value(c.lower)) {
            auto *e = m_prog->make<SceneCallE>();
            e->name = c.lower;
            for (size_t i = 0; i < args.size(); ++i)
                e->args.push_back(implicit(args[i], p->params[qsizetype(i)].type));
            e->type = p->isFunction ? p->ret : m_types.voidT();
            return e;
        }
        auto *e = m_prog->make<CallUserE>();
        e->proc = p;
        for (size_t i = 0; i < args.size(); ++i) {
            const ProcParam &pp = p->params[qsizetype(i)];
            Arg a;
            // VL§10: ByRef needs a variable of exactly the parameter's type.
            a.byRef = pp.byRef && args[i]->type == pp.type && (args[i]->isVariable() || dynamic_cast<ArrayIndexE *>(args[i])
                                                                || dynamic_cast<FieldE *>(args[i]));
            a.e = a.byRef ? args[i] : implicit(args[i], pp.type);
            e->args.push_back(a);
        }
        e->type = p->isFunction ? p->ret : m_types.voidT();
        return e;
    }
    case Callable::Dynamic: {
        auto *e = m_prog->make<DynCallE>();
        e->target = c.receiver;
        e->name = c.lower;
        e->args = args;
        e->type = m_types.variant();
        return e;
    }
    case Callable::Builtin: {
        const MemberInfo *m = resolveOverload(*c.overloads, c.name, args, nullptr);
        for (size_t i = 0; i < args.size(); ++i)
            args[i] = implicit(args[i], m->params[qsizetype(i)].type);
        if (Expr *s = special(m, args))
            return s;
        auto *e = m_prog->make<BuiltinE>();
        e->m = m;
        const BuiltinImpl *impl = builtinImpl(m);
        e->fn = impl ? impl->fn : [](Frame &, const MemberInfo *mi, Value *, int) { return defaultValue(mi->type); };
        for (Expr *a : args)
            e->args.push_back({a, a->type->kind == TK::Array});
        e->type = m->type ? m->type : m_types.voidT();
        return e;
    }
    case Callable::ValueMethod:
    case Callable::ObjMethod: {
        const Type *rt = c.receiver->type;
        const MemberInfo *m = resolveOverload(*c.overloads, c.name, args, rt->elem);
        auto ptype = [&](int i) {
            const Type *t = m->params[i].type;
            return t == m_types.any() ? (rt->elem ? rt->elem : m_types.variant()) : t;
        };
        for (size_t i = 0; i < args.size(); ++i)
            if (!m->params[qsizetype(i)].out && args[i]->type->kind != TK::Array)
                args[i] = implicit(args[i], ptype(int(i)));
        const Type *ret = m->type == m_types.any() ? (rt->elem ? rt->elem : m_types.variant()) : m->type;
        const BuiltinImpl *impl = builtinImpl(m);
        if (c.kind == Callable::ObjMethod && !impl) {
            auto *e = m_prog->make<ObjCallE>();
            e->obj = c.receiver;
            e->m = m;
            for (size_t i = 0; i < args.size(); ++i)
                e->args.push_back({args[i], m->params[qsizetype(i)].out || args[i]->type->kind == TK::Array});
            e->type = ret ? ret : m_types.voidT();
            return e;
        }
        auto *e = m_prog->make<BuiltinE>();
        e->m = m;
        e->fn = impl ? impl->fn : [](Frame &, const MemberInfo *mi, Value *, int) { return defaultValue(mi->type); };
        e->writesReceiver = impl && impl->writesReceiver;
        e->args.push_back({c.receiver, true});
        for (size_t i = 0; i < args.size(); ++i)
            e->args.push_back({args[i], m->params[qsizetype(i)].out || args[i]->type->kind == TK::Array});
        e->type = ret ? ret : m_types.voidT();
        return e;
    }
    case Callable::None:
        break;
    }
    fail("internal compiler error");
}

} // namespace

std::shared_ptr<Program> compileScript(const QByteArray &source, const CompileOptions &options, CompileError *error)
{
    Compiler c(source, options);
    try {
        std::shared_ptr<Program> p = c.run();
        if (p)
            lowerProgram(*p);
        return p;
    } catch (const CompileError &e) {
        if (error)
            *error = e;
        return nullptr;
    }
}

Callback callbackOf(const Proc &p, bool sceneScript)
{
    const auto &table = Host::callbackTable(sceneScript);
    const QByteArray lower = p.name.toLower();
    for (const auto &[name, signature] : table) {
        if (name.toLower() != lower)
            continue;
        // The parameter types of "sub X(a As T, b as U)".
        const QByteArray inner = signature.mid(signature.indexOf('(') + 1, signature.lastIndexOf(')') - signature.indexOf('(') - 1);
        QList<QByteArray> types;
        for (const QByteArray &part : inner.split(','))
            if (!part.trimmed().isEmpty())
                types << part.trimmed().split(' ').last().toLower();
        if (types.size() != p.params.size() || p.isFunction)
            return Callback::Count;
        for (int i = 0; i < types.size(); ++i)
            if (p.params[i].type->name.toLower() != types[i])
                return Callback::Count;
        static const QHash<QByteArray, Callback> ids = [] {
            QHash<QByteArray, Callback> h;
            const char *names[] = {"OnInitParameters", "OnInit", "OnScenePreSave", "OnScenePostSave", "OnSceneClose", "OnEnter",
                                   "OnLeave", "OnEnterSubContainer", "OnLeaveSubContainer", "OnExecPerField", "OnExecAction",
                                   "OnGuiStatus", "OnParameterChanged", "OnKeyDown", "OnKeyUp", "OnButtonDown6DOF", "OnButtonUp6DOF",
                                   "OnMove6DOF", "OnMoveRelative6DOF", "OnScale6DOF", "OnMTHit", "OnMTMenu", "OnMTControlPZR2D",
                                   "OnMTControlButton", "OnMTControlInactive", "OnTouchTrace", "OnGesture", "OnMouseMove",
                                   "OnLButtonDown", "OnLButtonUp", "OnMButtonDown", "OnMButtonUp", "OnRButtonDown", "OnRButtonUp",
                                   "OnMouseWheel", "OnSharedMemoryVariableChanged", "OnSharedMemoryVariableDeleted",
                                   "OnGeometryChanged", "OnRequestStatusUpdate", "OnPreview", "OnEvent", "OnRequest", "OnResponse",
                                   "OnPostLoad"};
            for (int i = 0; i < int(Callback::Count); ++i)
                h.insert(QByteArray(names[i]).toLower(), Callback(i));
            return h;
        }();
        return ids.value(lower, Callback::Count);
    }
    return Callback::Count;
}

} // namespace obc::vs
