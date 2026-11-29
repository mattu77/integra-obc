// The VizScript compiler (language.md VL, runtime.md VR§8.1): one pass over
// the tokens that parses, resolves names and checks types the way the engine
// does, so that the first error and its position are the engine's (VL§11).
// Procedure headers and structures are collected first (forward calls).
#pragma once

#include "Program.h"

#include <memory>

namespace obc::vs {

struct CompileOptions {
    bool sceneScript = false;
    QByteArray selfName = "$script_plugin_0"; // the type of `this` in messages (VL§6.6)
    // The running scene script, for `Scene.<member>` in container scripts (VL§9.3).
    std::shared_ptr<const Program> sceneProgram;
};

// Throws nothing: the error, if any, is returned in `error` (and the result is null).
std::shared_ptr<Program> compileScript(const QByteArray &source, const CompileOptions &options, CompileError *error);

// The callback a procedure is, or Callback::Count (VR§4.1: name and parameter types).
Callback callbackOf(const Proc &p, bool sceneScript);

} // namespace obc::vs
