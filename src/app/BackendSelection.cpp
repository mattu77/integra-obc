#include "BackendSelection.h"

#include "EngineSelection.h"

#include <QElapsedTimer>
#include <QSettings>
#include <QTcpSocket>
#include <QtDebug>

namespace obc::backendsel {

std::optional<Choice> parseChoice(const QString &word)
{
    const QString w = word.trimmed().toLower();
    if (w == QLatin1String("viz") || w == QLatin1String("engine"))
        return Choice::ConnectOnly;
    if (w == QLatin1String("native"))
        return Choice::LocalRenderer;
    return std::nullopt;
}

QString choiceName(Choice choice)
{
    return choice == Choice::LocalRenderer ? QStringLiteral("native") : QStringLiteral("viz");
}

std::optional<Choice> choose(const QString &env, const QString &flag, const QString &setting)
{
    for (const QString &s : {env, flag, setting})
        if (auto c = parseChoice(s))
            return c;
    return std::nullopt;
}

bool migrateSettings(QSettings &settings)
{
    const QString oldKey = QStringLiteral("backend/kind");
    if (!settings.contains(oldKey))
        return false;
    const std::optional<Choice> c = parseChoice(settings.value(oldKey).toString());
    if (c == Choice::LocalRenderer)
        settings.setValue(QStringLiteral("engine/localRenderer"), true);
    else if (c == Choice::ConnectOnly && !settings.contains(QStringLiteral("engine/launch")))
        settings.setValue(QStringLiteral("engine/launch"), QStringLiteral("never"));
    settings.remove(oldKey);
    return true;
}

void noteDeprecatedNative()
{
    static bool said = false;
    if (said)
        return;
    said = true;
    qInfo("--backend native now means a local obc-renderer");
}

void apply(Choice choice, EngineSelection &selection)
{
    if (choice == Choice::ConnectOnly) {
        selection.launch = EngineSelection::Launch::Never;
        return;
    }
    selection.obcOnly = true;
    noteDeprecatedNative();
}

bool engineAnswers(const QString &host, quint16 port, int msecs)
{
    QElapsedTimer t;
    t.start();
    QTcpSocket s;
    s.connectToHost(host, port);
    if (!s.waitForConnected(msecs))
        return false;
    s.write(QByteArrayLiteral("1 MAIN VERSION") + '\0');
    QByteArray in;
    while (t.elapsed() < msecs && !in.contains('\0')) {
        if (!s.waitForReadyRead(int(qMax<qint64>(1, msecs - t.elapsed()))))
            break;
        in += s.readAll();
    }
    s.disconnectFromHost();
    return in.startsWith("1 ") && in.contains("Version");
}

} // namespace obc::backendsel
