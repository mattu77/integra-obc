// The resolved tree the compiler produces and the VM runs (runtime.md VR§8.1):
// every node is typed, variables are slot indices, members are resolved
// binding entries. Expressions have typed fast paths (evalInt, evalDouble,
// evalBool) so scalar code runs without boxing.
#pragma once

#include "Program.h"

namespace obc::vs {

struct Expr;

// The control flow out of a statement.
enum class Flow : quint8 { Normal, ExitProc, ExitFor, ExitDo, ExitSelect };

struct Stmt : Program::NodeBase {
    Pos pos;
    virtual Flow exec(Frame &f) const = 0;
};

struct Block final : Stmt {
    std::vector<Stmt *> stmts;
    Flow exec(Frame &f) const override;
};

struct Expr : Program::NodeBase {
    const Type *type = nullptr;
    virtual Value eval(Frame &f) const = 0;
    virtual qint32 evalInt(Frame &f) const { return eval(f).toInt(); }
    virtual double evalDouble(Frame &f) const { return eval(f).toDouble(); }
    virtual bool evalBool(Frame &f) const { return eval(f).b(); }
    // Lvalues: direct storage, when the value lives in a slot, a global, an
    // array element or a structure member.
    virtual Value *ref(Frame &) const { return nullptr; }
    // Lvalues without storage (properties, vertex components, map elements).
    virtual bool assignable() const { return false; }
    virtual void store(Frame &f, Value v) const;
    // "'X': property is read-only" (VL§7.1): the property's name, or empty.
    virtual QByteArray readOnlyName() const { return {}; }
    // A variable (local, parameter, global) of exactly its type: ByRef passing.
    virtual bool isVariable() const { return false; }
};

// Native implementations of built-in procedures and value-type members.
// `args[0]` is the receiver for members (a Ref when it can be written).
using BuiltinFn = Value (*)(Frame &f, const MemberInfo *m, Value *args, int n);
// Value-type properties: read from a value, write into one.
using GetterFn = Value (*)(Frame &f, const Value &self);
using SetterFn = void (*)(Frame &f, Value &self, const Value &v);

// --- leaves -----------------------------------------------------------------------------
struct ConstE final : Expr {
    Value v;
    Value eval(Frame &) const override { return v; }
    qint32 evalInt(Frame &) const override { return v.kind() == VK::Int ? v.i() : v.toInt(); }
    double evalDouble(Frame &) const override { return v.kind() == VK::Double ? v.d() : v.toDouble(); }
    bool evalBool(Frame &) const override { return v.b(); }
};

struct LocalE final : Expr {
    int slot = 0;
    Value eval(Frame &f) const override { return f.regs[slot]; }
    qint32 evalInt(Frame &f) const override { return f.regs[slot].i(); }
    double evalDouble(Frame &f) const override { return f.regs[slot].d(); }
    bool evalBool(Frame &f) const override { return f.regs[slot].b(); }
    Value *ref(Frame &f) const override { return &f.regs[slot]; }
    bool isVariable() const override { return true; }
};

struct ByRefE final : Expr {
    int slot = 0;
    Value eval(Frame &f) const override { return *f.regs[slot].ref(); }
    qint32 evalInt(Frame &f) const override { return f.regs[slot].ref()->i(); }
    double evalDouble(Frame &f) const override { return f.regs[slot].ref()->d(); }
    bool evalBool(Frame &f) const override { return f.regs[slot].ref()->b(); }
    Value *ref(Frame &f) const override { return f.regs[slot].ref(); }
    bool isVariable() const override { return true; }
};

struct GlobalE final : Expr {
    int index = 0;
    Value eval(Frame &f) const override;
    qint32 evalInt(Frame &f) const override;
    double evalDouble(Frame &f) const override;
    bool evalBool(Frame &f) const override;
    Value *ref(Frame &f) const override;
    bool isVariable() const override { return true; }
};

struct ThisE final : Expr {
    Value eval(Frame &f) const override;
};

// --- conversions ------------------------------------------------------------------------
enum class Conv : quint8 {
    None,
    IntToDouble,
    DoubleToInt,      // truncation (CInt)
    BoolToInt,
    BoolToDouble,
    StringToInt,      // atoi
    StringToDouble,   // strtod
    NumToBool,        // non-zero
    StringToBool,     // CBool(String)
    IntToString,      // decimal (both rules)
    DoubleToStringC,  // F-CSTR
    DoubleToStringCat,// F-CAT
    BoolToStringC,    // 1 / 0
    BoolToStringCat,  // true / false
    VertexToStringC,
    VertexToStringCat,
    AnyToStringC,     // the run-time kind decides (Variants), F-CSTR
    AnyToStringCat,
    AnyToInt,
    AnyToDouble,
    AnyToBool,
    DoubleToVertex,
    IntToVertex,
    UuidToString,
    UuidToBool,
    StringToUuid,
};

struct ConvertE final : Expr {
    Expr *x = nullptr;
    Conv conv = Conv::None;
    Value eval(Frame &f) const override;
    qint32 evalInt(Frame &f) const override;
    double evalDouble(Frame &f) const override;
};

// --- operators ---------------------------------------------------------------------------
enum class Op : quint8 {
    Add, Sub, Mul, Div, IDiv, Mod, Pow, Cat, Eq, Ne, Lt, Le, Gt, Ge, And, Or, Xor, Shl, Shr, Cross, Neg, Not,
};
// The operators' semantics, shared by the tree and the bytecode (VL§6).
qint32 intOp(Op op, qint32 a, qint32 b);
double doubleOp(Op op, double a, double b);
template<typename T>
inline bool compare(Op op, T a, T b)
{
    switch (op) {
    case Op::Eq: return a == b;
    case Op::Ne: return a != b;
    case Op::Lt: return a < b;
    case Op::Le: return a <= b;
    case Op::Gt: return a > b;
    case Op::Ge: return a >= b;
    default: return false;
    }
}
// A loop's back edge: the watchdog is read every 1024 iterations (VR§8.4).
void backEdge(Frame &f);

struct IntBinE final : Expr { // Integer × Integer → Integer
    Op op;
    Expr *l = nullptr, *r = nullptr;
    Value eval(Frame &f) const override { return Value::fromInt(evalInt(f)); }
    qint32 evalInt(Frame &f) const override;
    double evalDouble(Frame &f) const override { return evalInt(f); }
};

struct DblBinE final : Expr { // numeric → Double
    Op op;
    Expr *l = nullptr, *r = nullptr;
    Value eval(Frame &f) const override { return Value::fromDouble(evalDouble(f)); }
    double evalDouble(Frame &f) const override;
};

struct NumCmpE final : Expr { // numeric comparisons (Integer/Double mixed)
    Op op;
    bool ints = false;
    Expr *l = nullptr, *r = nullptr;
    Value eval(Frame &f) const override { return Value::fromBool(evalBool(f)); }
    bool evalBool(Frame &f) const override;
};

struct CmpE final : Expr { // other comparisons, by run-time value
    Op op;
    Expr *l = nullptr, *r = nullptr;
    Value eval(Frame &f) const override { return Value::fromBool(evalBool(f)); }
    bool evalBool(Frame &f) const override;
};

struct LogicE final : Expr { // And / Or / Xor on Booleans (And, Or short-circuit)
    Op op;
    Expr *l = nullptr, *r = nullptr;
    Value eval(Frame &f) const override { return Value::fromBool(evalBool(f)); }
    bool evalBool(Frame &f) const override;
};

struct NotE final : Expr {
    Expr *x = nullptr;
    Value eval(Frame &f) const override { return type->kind == TK::Boolean ? Value::fromBool(evalBool(f)) : Value::fromInt(evalInt(f)); }
    bool evalBool(Frame &f) const override { return !x->evalBool(f); }
    qint32 evalInt(Frame &f) const override { return ~x->evalInt(f); }
};

struct NegE final : Expr {
    Expr *x = nullptr;
    Value eval(Frame &f) const override;
    qint32 evalInt(Frame &f) const override { return qint32(0u - quint32(x->evalInt(f))); }
    double evalDouble(Frame &f) const override { return -x->evalDouble(f); }
};

struct VecBinE final : Expr { // vertex, colour and matrix arithmetic
    Op op;
    Expr *l = nullptr, *r = nullptr;
    Value eval(Frame &f) const override;
    double evalDouble(Frame &f) const override { return eval(f).toDouble(); }
};

struct CatE final : Expr { // & (F-CAT of both sides)
    Expr *l = nullptr, *r = nullptr;
    // A left-nested chain a & b & c … as one node (one buffer; same order).
    std::vector<Expr *> parts;
    Value eval(Frame &f) const override;
};

struct AssignE final : Expr { // target = value (also inside expressions, VL§6.4)
    Expr *target = nullptr, *value = nullptr;
    Value eval(Frame &f) const override;
};

// --- calls -------------------------------------------------------------------------------
struct Arg {
    Expr *e = nullptr;
    bool byRef = false; // pass the storage of a variable of exactly the parameter type
};

struct CallUserE final : Expr {
    const Proc *proc = nullptr;
    std::vector<Arg> args;
    Value eval(Frame &f) const override;
    qint32 evalInt(Frame &f) const override { return eval(f).toInt(); }
    double evalDouble(Frame &f) const override { return eval(f).toDouble(); }
};

struct BuiltinE final : Expr { // a global procedure or a value-type method
    BuiltinFn fn = nullptr;
    const MemberInfo *m = nullptr;
    std::vector<Arg> args;      // args[0]: the receiver of a method
    bool writesReceiver = false;
    Value eval(Frame &f) const override;
};

// Fast paths for the hottest maths (b05, NS-1).
struct MathE final : Expr {
    double (*fn)(double) = nullptr;
    Expr *x = nullptr;
    Value eval(Frame &f) const override { return Value::fromDouble(evalDouble(f)); }
    double evalDouble(Frame &f) const override { return fn(x->evalDouble(f)); }
};

struct ValuePropE final : Expr { // a property of a value type (String.Length, Array.Size, Color.Red8, …)
    Expr *base = nullptr;
    GetterFn get = nullptr;
    SetterFn set = nullptr;
    QByteArray name;
    Value eval(Frame &f) const override;
    bool assignable() const override { return set != nullptr; }
    void store(Frame &f, Value v) const override;
    QByteArray readOnlyName() const override { return set ? QByteArray() : name; }
};

struct VertexCompE final : Expr { // v.x, v[1]
    Expr *base = nullptr;
    Expr *index = nullptr; // or a fixed component
    int comp = 0;
    Value eval(Frame &f) const override { return Value::fromDouble(evalDouble(f)); }
    double evalDouble(Frame &f) const override;
    bool assignable() const override { return true; }
    void store(Frame &f, Value v) const override;
};

struct MatrixIndexE final : Expr {
    Expr *base = nullptr, *index = nullptr;
    Value eval(Frame &f) const override { return Value::fromDouble(evalDouble(f)); }
    double evalDouble(Frame &f) const override;
    bool assignable() const override { return true; }
    void store(Frame &f, Value v) const override;
};

struct ArrayIndexE final : Expr { // a[i]: negative indices from the end, out of range = default (VL§8.1)
    Expr *base = nullptr, *index = nullptr;
    Value eval(Frame &f) const override;
    Value *ref(Frame &f) const override;
    bool assignable() const override { return true; }
    void store(Frame &f, Value v) const override;
};

struct FieldE final : Expr { // structure member
    Expr *base = nullptr;
    int field = 0;
    Value eval(Frame &f) const override;
    Value *ref(Frame &f) const override;
    bool assignable() const override { return true; }
    void store(Frame &f, Value v) const override;
};

struct StringMapIndexE final : Expr {
    Expr *base = nullptr, *key = nullptr;
    Value eval(Frame &f) const override;
    bool assignable() const override { return true; }
    void store(Frame &f, Value v) const override;
};

// --- engine objects ------------------------------------------------------------------------
struct ObjPropE final : Expr { // object.Property through the host's model (VO)
    Expr *obj = nullptr;
    const MemberInfo *m = nullptr;
    Value eval(Frame &f) const override;
    qint32 evalInt(Frame &f) const override { return eval(f).toInt(); }
    double evalDouble(Frame &f) const override { return eval(f).toDouble(); }
    bool assignable() const override { return !m->readOnly; }
    void store(Frame &f, Value v) const override;
    QByteArray readOnlyName() const override { return m->readOnly ? m->name : QByteArray(); }
};

struct ObjCallE final : Expr {
    Expr *obj = nullptr;
    const MemberInfo *m = nullptr;
    std::vector<Arg> args;
    Value eval(Frame &f) const override;
};

struct MapIndexE final : Expr { // SharedMemory[key] (VR§4.5)
    Expr *map = nullptr, *key = nullptr;
    Value eval(Frame &f) const override;
    bool assignable() const override { return true; }
    void store(Frame &f, Value v) const override;
};

struct DynCallE final : Expr { // x.Script.Proc(…): resolved at run time (VL§9.3)
    Expr *target = nullptr; // a Script reference
    QByteArray name;        // lower case
    std::vector<Expr *> args;
    Value eval(Frame &f) const override;
};

struct SceneGlobalE final : Expr { // Scene.<global of the scene script> (VL§9.3)
    QByteArray name;
    Value eval(Frame &f) const override;
    bool assignable() const override { return true; }
    void store(Frame &f, Value v) const override;
};

struct SceneCallE final : Expr { // Scene.<procedure of the scene script>(…)
    QByteArray name;
    std::vector<Expr *> args;
    Value eval(Frame &f) const override;
};

// --- statements ---------------------------------------------------------------------------
struct ExprS final : Stmt {
    Expr *e = nullptr;
    Flow exec(Frame &f) const override;
};

// `variable = value` as a statement for Integer, Double and Boolean
// variables: no Value round trip (b01, b05, NS-1).
struct AssignNumS final : Stmt {
    Expr *target = nullptr, *value = nullptr;
    TK kind = TK::Integer;
    Flow exec(Frame &f) const override;
};

struct DimS final : Stmt { // a local's (re)initialisation (VL§4.2)
    int slot = 0;
    bool global = false;
    const Type *t = nullptr;
    Expr *init = nullptr;
    Flow exec(Frame &f) const override;
};

struct IfS final : Stmt {
    std::vector<std::pair<Expr *, Block *>> arms;
    Block *otherwise = nullptr;
    Flow exec(Frame &f) const override;
};

struct SelectS final : Stmt {
    Expr *selector = nullptr;
    int slot = 0; // the selector's value, read by the case tests
    struct Arm {
        std::vector<Expr *> tests; // Boolean expressions over the selector slot
        Block *body = nullptr;
    };
    std::vector<Arm> arms;
    Block *otherwise = nullptr;
    Flow exec(Frame &f) const override;
};

struct ForS final : Stmt {
    Expr *counter = nullptr; // a variable
    Expr *start = nullptr, *limit = nullptr, *step = nullptr;
    bool real = false;
    bool constantBounds = false; // Integer loop with literal limit and step
    Block *body = nullptr;
    Flow exec(Frame &f) const override;
};

struct ForEachS final : Stmt {
    Expr *element = nullptr; // a variable
    Expr *array = nullptr;
    Block *body = nullptr;
    Flow exec(Frame &f) const override;
};

struct DoS final : Stmt {
    enum Kind { PreWhile, PostWhile, PostUntil, Endless } kind = Endless;
    Expr *cond = nullptr;
    Block *body = nullptr;
    Flow exec(Frame &f) const override;
};

struct ExitS final : Stmt {
    Flow flow = Flow::ExitProc;
    Flow exec(Frame &) const override { return flow; }
};

// Runs `proc` of the instance of frame `f` with the arguments already in
// place (`base` = the new frame). Used by calls, the host's entry points and
// dynamic calls.
Value runProc(Exec &x, Instance *inst, const Proc *proc, Value *base);

} // namespace obc::vs
