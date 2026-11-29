// The VizScript bytecode (runtime.md VR§8.1): every procedure's checked tree
// is lowered to a compact register code. Locals are frame registers (slot
// indices), temporaries follow them, globals and constants are operands of
// their own; Integer, Double and Boolean values stay unboxed in the
// registers' payloads; numeric properties of engine objects go through the
// model's direct property slots (ScriptModel::getNumber / setNumber). Nodes
// the lowering does not translate are run by their tree code from inside the
// bytecode (one instruction), so the two paths share one definition of every
// semantic; the tree remains the reference (OBC_SCRIPT_TREE=1 runs it alone).
#pragma once

#include "Program.h"
#include "ScriptModel.h"

#include <vector>

namespace obc::vs {

struct Expr;

enum class BOp : quint8 {
    Exec,      // p->exec(f): Flow::ExitFor → a, ExitDo → b (−1: leave the procedure)
    ExecN,     // p->exec(f), flow ignored (statements that always complete)
    Eval,      // R[a] = p->eval(f) (Refs read through)
    EvalI,     // R[a] = Int(p->evalInt(f))
    EvalD,     // R[a] = Double(p->evalDouble(f))
    EvalB,     // R[a] = Bool(p->evalBool(f))
    Move,      // R[a] = V(b)
    SetI,      // R[a].setInt(V(b).i())
    SetD,
    SetB,
    IBin,      // R[a] = intOp(sub, V(b).i(), V(c).i())
    DBin,      // R[a] = doubleOp(sub, V(b).d(), V(c).d())
    ICmp,      // R[a] = compare(sub, V(b).i(), V(c).i())
    DCmp,
    INeg,
    DNeg,
    INot,      // ~
    BNot,
    I2D,
    D2I,       // truncToInt
    B2I,
    B2D,
    Math,      // R[a] = p(V(b).d())
    Jmp,       // → a
    JF,        // V(a).b() false → b
    JT,
    ForChkI,   // st = V(c).i(): (st >= 0 ? V(a).i() > V(b).i() : V(a).i() < V(b).i()) → d
    ForStepI,  // R[a].setInt(R[a].i() + V(b).i()) (wrapping), back edge of loop p, → c
    ForChkD,   // st = V(c).d(): (st >= 0 ? !(V(a).d() <= V(b).d()) : !(V(a).d() >= V(b).d())) → d
    ForStepD,
    Loop,      // back edge of loop p (the watchdog tick, VR§8.4; f.cur = p), → a
    PGetD,     // R[a] = Double of property p (a MemberInfo) of object V(b), slot c; Null object: the tree's default (d = node)
    PGetO,     // R[a] = object property p of object V(b), slot c (d: the node, Null defaults)
    CallM,     // R[a] = method p of object V(b) with the d operands argLists[c…], slot e; Null object: the default of node f
    MapSet,    // shared map V(a) [key V(b)] = V(c) (MapIndexE::store; Null map: nothing)
    PSet,      // property p of object V(a) = V(b) (sub: 0 Double, 1 Integer), slot c
    Ret,
};

struct Insn {
    BOp op = BOp::Ret;
    quint8 sub = 0;
    qint32 a = 0, b = 0, c = 0, d = 0, e = 0, f = 0;
    const void *p = nullptr;
};

struct Code final : Program::NodeBase {
    std::vector<Insn> insns;
    std::vector<Value> consts;
    int constBase = 0; // operands from here up to the globals are constants
    int siteEnd = 0;                     // property slot indices used are below this (program-wide numbering)
    std::vector<const Expr *> nodes;    // the tree nodes of PGet / CallM (their Null defaults)
    std::vector<qint32> argLists;      // CallM's argument operands
};

// Lowers every procedure of `program` (sets Proc::code and the frame sizes).
void lowerProgram(Program &program);
// Runs a lowered body in frame `f` (the counterpart of Block::exec).
void runCode(const Code &code, Frame &f);
// False when OBC_SCRIPT_TREE=1 (the tree interpreter only: comparisons).
bool bytecodeEnabled();

} // namespace obc::vs
