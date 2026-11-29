// Implementations of the global procedures and of the value-type members
// (object-model.md VO§2.9, §2.11, §3), looked up by the resolved member.
#pragma once

#include "Nodes.h"

namespace obc::vs {

struct BuiltinImpl {
    BuiltinFn fn = nullptr;
    bool writesReceiver = false; // the method changes its receiver (s.MakeUpper(), a.Push(x), …)
};
struct PropImpl {
    GetterFn get = nullptr;
    SetterFn set = nullptr;
};

// nullptr: not implemented (a T3 stub: the default of the return type).
const BuiltinImpl *builtinImpl(const MemberInfo *m);
const PropImpl *propImpl(const MemberInfo *m);
// Maths with a fast path (MathE): Sin, Cos, … of one Double.
using MathFn = double (*)(double);
MathFn mathImpl(const MemberInfo *m);

// String helpers shared with the host (INVOKE arguments, Text).
QByteArray utf8Chr(qint32 codePoint);
qint32 utf8Asc(const QByteArray &s);

} // namespace obc::vs
