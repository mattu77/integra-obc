#include "StageComposer.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QStandardPaths>
#include <rhi/qshaderbaker.h>

Q_LOGGING_CATEGORY(lcStage, "obc.plugin.stage")

namespace obc::pluginhost {

QByteArray StageComposer::compose(const QByteArray &templ, const QByteArray &stage)
{
    QByteArray out = templ;
    out.replace("#version 440\n", "#version 440\n#define OBC_STAGE 1\n");
    out.replace("// @OBC_STAGE_FUNCTION@\n", stage);
    return out;
}

QString StageComposer::cacheDir()
{
#if defined(_WIN32)
    return qEnvironmentVariable("LOCALAPPDATA") + QStringLiteral("/Integra/OBC/cache/shaders");
#elif defined(__APPLE__)
    return QDir::homePath() + QStringLiteral("/Library/Caches/Integra/OBC/shaders");
#else
    const QString xdg = qEnvironmentVariable("XDG_CACHE_HOME");
    return (xdg.isEmpty() ? QDir::homePath() + QStringLiteral("/.cache") : xdg) + QStringLiteral("/Integra/OBC/shaders");
#endif
}

QShader StageComposer::shaderFor(const ClassRecord &cls, const QByteArray &templ, QString *error)
{
    auto fail = [&](const QString &e) {
        if (error)
            *error = e;
        return QShader();
    };
    if (cls.stagePath.isEmpty())
        return fail(QStringLiteral("%1 has no stage").arg(cls.name));
    // 1. The pack baked with the module (template v1).
    const QFileInfo src(cls.stagePath);
    const QString pack = src.absolutePath() + u'/' + src.completeBaseName() + QStringLiteral(".v1.frag.qsb");
    if (QFile f(pack); f.open(QIODevice::ReadOnly)) {
        const QShader s = QShader::fromSerialized(f.readAll());
        if (s.isValid())
            return s;
    }
    // 2. Composed and baked here, cached by the composed text.
    QFile sf(cls.stagePath);
    if (!sf.open(QIODevice::ReadOnly))
        return fail(QStringLiteral("%1: cannot read %2").arg(cls.name, cls.stagePath));
    const QByteArray composed = compose(templ, sf.readAll());
    const QString cached = cacheDir() + u'/' + QString::fromLatin1(QCryptographicHash::hash(composed, QCryptographicHash::Sha256).toHex()) + QStringLiteral(".qsb");
    if (QFile f(cached); f.open(QIODevice::ReadOnly)) {
        const QShader s = QShader::fromSerialized(f.readAll());
        if (s.isValid())
            return s;
    }
    QShaderBaker baker;
    baker.setSourceString(composed, QShader::FragmentStage, cls.stagePath);
    baker.setGeneratedShaders({{QShader::SpirvShader, QShaderVersion(100)},
                               {QShader::GlslShader, QShaderVersion(120)},
                               {QShader::GlslShader, QShaderVersion(150)},
                               {QShader::GlslShader, QShaderVersion(300, QShaderVersion::GlslEs)},
                               {QShader::GlslShader, QShaderVersion(330)},
                               {QShader::HlslShader, QShaderVersion(50)},
                               {QShader::MslShader, QShaderVersion(12)}});
    baker.setGeneratedShaderVariants({QShader::StandardShader});
    const QShader s = baker.bake();
    if (!s.isValid())
        return fail(QStringLiteral("%1: stage does not compile: %2").arg(cls.name, baker.errorMessage()));
    qCInfo(lcStage).noquote() << QStringLiteral("baked the stage of %1 (no precompiled pack)").arg(cls.name);
    QDir().mkpath(cacheDir());
    if (QFile f(cached); f.open(QIODevice::WriteOnly))
        f.write(s.serialized());
    return s;
}

} // namespace obc::pluginhost
