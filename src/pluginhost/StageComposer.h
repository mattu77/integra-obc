// Stage shaders of shader plugins (SKA§10.2, SKB§4.4): a stage class's shader
// for the host's stage template — the module's precompiled pack
// (stages/<Name>.v1.frag.qsb) when its template version matches, otherwise
// the stage composed into the template and baked with Qt Shader Tools at
// load, cached on disk (~/.cache/Integra/OBC/shaders/<hash>.qsb).
#pragma once

#include "HostTypes.h"

#include <rhi/qshader.h>

#include <QByteArray>
#include <QString>

namespace obc::pluginhost {

class StageComposer
{
public:
    // The fragment shader of `cls` composed into `templateSource` (the host's
    // scene.frag, stage template v1). Invalid on failure (`error` says why).
    static QShader shaderFor(const ClassRecord &cls, const QByteArray &templateSource, QString *error = nullptr);
    // The composition (the same text the SDK's CMake composes at build time).
    static QByteArray compose(const QByteArray &templateSource, const QByteArray &stageSource);
    static QString cacheDir();
};

} // namespace obc::pluginhost
