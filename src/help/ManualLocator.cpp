#include "ManualLocator.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>

namespace obc::manual {

namespace {

struct Cache {
    bool known = false;
    QString dir;
};

Cache &cache()
{
    static Cache c;
    return c;
}

} // namespace

QStringList candidateDirs()
{
    QStringList out;
    const QString env = qEnvironmentVariable("OBC_MANUAL_DIR");
    if (!env.isEmpty())
        out << env;
    const QString app = QCoreApplication::applicationDirPath();
    if (!app.isEmpty()) {
        out << QDir(app).absoluteFilePath(QStringLiteral("../share/obc/manual"));
        out << QDir(app).absoluteFilePath(QStringLiteral("../Resources/manual"));
    }
    for (const QString &d : QStandardPaths::standardLocations(QStandardPaths::GenericDataLocation))
        out << QDir(d).absoluteFilePath(QStringLiteral("obc/manual"));
    if (!app.isEmpty()) {
        // The build tree: <build>/manual next to obc-editor, obc-renderer and obc-control,
        // two folders up from src/db/obc-db and the tests.
        out << QDir(app).absoluteFilePath(QStringLiteral("manual"));
        out << QDir(app).absoluteFilePath(QStringLiteral("../manual"));
        out << QDir(app).absoluteFilePath(QStringLiteral("../../manual"));
    }
    for (QString &d : out)
        d = QDir::cleanPath(d);
    out.removeDuplicates();
    return out;
}

QString manualDir()
{
    Cache &c = cache();
    if (!c.known) {
        c.known = true;
        for (const QString &d : candidateDirs()) {
            if (QFileInfo::exists(d + QStringLiteral("/index.html"))) {
                c.dir = d;
                break;
            }
        }
    }
    return c.dir;
}

QString pdfPath()
{
    const QString dir = manualDir();
    if (dir.isEmpty())
        return {};
    const QFileInfoList pdfs = QDir(dir).entryInfoList({QStringLiteral("integra-obc-manual*.pdf")}, QDir::Files, QDir::Name);
    return pdfs.isEmpty() ? QString() : pdfs.constLast().absoluteFilePath();
}

void resetCache()
{
    cache() = Cache{};
}

} // namespace obc::manual
