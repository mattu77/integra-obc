#include "FileImport.h"

#include "engine/CommandBackend.h"
#include "engine/ReplyParser.h"
#include "model/FontManagement.h"

#include <QDateTime>
#include <QDir>

#include <memory>
#include <QFileInfo>
#include <QImageReader>

namespace obc::fileimport {

QList<ImportableFile> parseImportable(const QString &payload)
{
    QList<ImportableFile> out;
    for (const ReplyValue &g : ReplyParser::parse(payload)) {
        if (!g.isList() || g.items.size() < 3)
            continue;
        out.append({g.at(0).toString(), g.at(1).toString(), g.at(2).toString(), g.at(3).toString().toLongLong()});
    }
    return out;
}

QStringList panelTypes()
{
    // The original's Audio and Substances types are left out: OBC imports neither (no dead GUI).
    return {QStringLiteral("Fonts"), QStringLiteral("Images"), QStringLiteral("Geometries"), QStringLiteral("Scenes"),
            QStringLiteral("Archives")};
}

QString typeWordForPanel(const QString &t)
{
    if (t == QLatin1String("Fonts"))
        return QStringLiteral("FONT");
    if (t == QLatin1String("Images"))
        return QStringLiteral("IMAGE");
    if (t == QLatin1String("Geometries"))
        return QStringLiteral("GEOM");
    if (t == QLatin1String("Scenes"))
        return QStringLiteral("SCENE");
    if (t == QLatin1String("Audio"))
        return QStringLiteral("AUDIO_CLIP");
    if (t == QLatin1String("Substances"))
        return QStringLiteral("SUBSTANCE");
    if (t == QLatin1String("Archives"))
        return QStringLiteral("ARCHIVE");
    return QStringLiteral("ALL");
}

bool supported(const QString &type)
{
    return type == QLatin1String("IMAGE") || type == QLatin1String("GEOM") || type == QLatin1String("SCENE")
        || type == QLatin1String("FONT");
}

bool supportedFile(const QString &type, const QString &fileName)
{
    if (type == QLatin1String("SCENE"))
        return fileName.endsWith(QLatin1String(".fbx"), Qt::CaseInsensitive);
    return supported(type);
}

QString taskCmd(const QString &linuxFile, const PathService *paths)
{
    return QStringLiteral("IMPORTER*TASKS GET_OR_CREATE \"%1\"").arg(backendPath(linuxFile, paths));
}

QString parseTask(const QString &payload)
{
    const QString p = payload.trimmed();
    if (p.size() < 2 || !p.startsWith(u'#'))
        return {};
    for (int i = 1; i < p.size(); ++i)
        if (!p[i].isDigit())
            return {};
    return p;
}

QString taskSetCmd(const QString &task, const QString &property, const QString &value)
{
    return QStringLiteral("%1*%2 SET %3").arg(task, property, value);
}

bool taskSucceeded(const QString &payload)
{
    return payload.trimmed().endsWith(QLatin1String(" success"));
}

QString enginePath(const QString &linuxPath)
{
    QString p = linuxPath;
    if (p.size() >= 2 && p[1] == u':')
        return p;
    return QStringLiteral("Z:") + p;
}

QString sanitizeName(const QString &name)
{
    QString out;
    for (const QChar c : name) {
        const bool ok = (c.unicode() < 128 && (c.isLetterOrNumber() || c == u'_' || c == u'.' || c == u'-'));
        out.append(ok ? c : u'_');
    }
    return out;
}

QString backendPath(const QString &linuxPath, const PathService *paths)
{
    return paths ? paths->importPath(linuxPath) : enginePath(linuxPath);
}

QString listCmd(const QString &linuxDir, const QString &type, const PathService *paths)
{
    return QStringLiteral("MAIN GET_IMPORTABLE_FILES \"%1\" %2").arg(backendPath(linuxDir, paths), type);
}

QString nameCmd(const QString &type, const QString &linuxFile, const PathService *paths)
{
    return QStringLiteral("%1 IMPORT_GET_NAME \"%2\"").arg(type, backendPath(linuxFile, paths));
}

namespace {
QString location(const QString &type, const QString &destFolder, const QString &name)
{
    QString f = destFolder;
    while (f.startsWith(u'/'))
        f.remove(0, 1);
    while (f.endsWith(u'/'))
        f.chop(1);
    return type + u'*' + (f.isEmpty() ? name : f + u'/' + name);
}
} // namespace

QString existCmd(const QString &type, const QString &destFolder, const QString &name)
{
    return QStringLiteral("%1 EXIST \"%2\"").arg(type, location(type, destFolder, name));
}

QString snapshotCmd(const QString &destFolder, const QString &name, QSize size, bool rgba)
{
    // SSE§2 step 4, without the original's stray ')' after the height; the location in
    // the IMAGE EXIST form (E§6.3).
    return QStringLiteral("IMAGE SNAPSHOT \"%1\" %2 %3 %4")
        .arg(location(QStringLiteral("IMAGE"), destFolder, name), rgba ? QStringLiteral("RGBA") : QStringLiteral("RGB"))
        .arg(size.width())
        .arg(size.height());
}

QString importCmd(const QString &type, const QString &destFolder, const QString &name, const QString &linuxFile,
                  const QString &compression, const PathService *paths)
{
    QString dest = destFolder.startsWith(u'/') ? destFolder : u'/' + destFolder;
    if (type == QLatin1String("IMAGE"))
        return QStringLiteral("IMAGE IMPORT \"%1\" %2 \"%3\" %4")
            .arg(dest, name, backendPath(linuxFile, paths), compressions().contains(compression) ? compression : QStringLiteral("DXTSMART"));
    return QStringLiteral("%1 IMPORT \"%2\" %3 \"%4\"").arg(type, dest, name, backendPath(linuxFile, paths));
}

QString objTexturesCmd(const QString &destFolder, const QString &name, const QString &linuxFile, const PathService *paths)
{
    const QString dest = destFolder.startsWith(u'/') ? destFolder : u'/' + destFolder;
    return QStringLiteral("GEOM OBC_IMPORT \"%1\" %2 \"%3\" TEXTURES 1").arg(dest, name, backendPath(linuxFile, paths));
}

QStringList compressions()
{
    return {QStringLiteral("DXTSMART"), QStringLiteral("NONE"), QStringLiteral("DXT1"), QStringLiteral("DXT5")};
}

// ---------------------------------------------------------------------------

Importer::Importer(CommandBackend *link, QObject *parent)
    : QObject(parent)
    , m_link(link)
{
    if (m_link)
        connect(m_link, &CommandBackend::unsolicited, this, [this](const QString &p) {
            if (m_running && p.startsWith(QLatin1String("MESSAGE")) && !p.startsWith(QLatin1String("MESSAGE_END")))
                emit engineMessage(p.mid(7).trimmed());
        });
}

void Importer::run(const QList<Job> &jobs, const QString &restrictRoot, std::function<void(const QList<Result> &)> done)
{
    m_jobs = jobs;
    m_results.clear();
    m_done = std::move(done);
    m_root = restrictRoot;
    m_index = 0;
    m_replaceAll = false;
    m_cancel = false;
    m_running = true;
    next();
}

void Importer::next()
{
    if (m_index >= m_jobs.size() || m_cancel || !m_link) {
        for (int i = m_index; i < m_jobs.size(); ++i)
            m_results.append({m_jobs[i], false, true, {}, QStringLiteral("cancelled")});
        m_running = false;
        auto done = std::move(m_done);
        m_done = {};
        if (done)
            done(m_results);
        return;
    }
    const Job job = m_jobs[m_index];
    emit progress(m_index + 1, int(m_jobs.size()), job.file);
    auto fail = [this, job](const QString &why) {
        m_results.append({job, false, false, {}, why});
        ++m_index;
        next();
    };
    if (!supported(job.type) || (!job.isSnapshot() && !supportedFile(job.type, job.file)))
        return fail(tr("Import of this type is not supported yet"));
    if (job.name.isEmpty() || sanitizeName(job.name) != job.name)
        return fail(tr("Invalid asset name \"%1\"").arg(job.name));
    if (!m_root.isEmpty()) {
        QString root = m_root;
        while (root.endsWith(u'/'))
            root.chop(1);
        if (job.destFolder != root && !job.destFolder.startsWith(root + u'/'))
            return fail(tr("refused: %1 is outside %2").arg(job.destFolder, root));
    }
    if (job.isSnapshot() && (job.type != QLatin1String("IMAGE") || job.snapshotSize.width() > 8192 || job.snapshotSize.height() > 8192))
        return fail(tr("Invalid snapshot size"));
    if (!job.isSnapshot() && !QFileInfo(job.file).isFile())
        return fail(tr("File not found: %1").arg(job.file));
    // Existence check first: the engine would replace the asset silently (E§6.4).
    m_link->send(existCmd(job.type, job.destFolder, job.name), this, [this, job, fail](const EngineReply &r) {
        const auto v = reply::toInt(r);
        if (!v)
            return fail(tr("Cannot check whether %1 exists: %2").arg(job.name, r.errorReason));
        if (*v == 0 || m_replaceAll)
            return importNow(job);
        if (!m_resolver) {
            m_results.append({job, false, true, {}, tr("exists")});
            ++m_index;
            return next();
        }
        m_resolver(job, [this, job](const Resolution &res) {
            switch (res.kind) {
            case Resolution::Kind::ReplaceAll:
                m_replaceAll = true;
                [[fallthrough]];
            case Resolution::Kind::Replace:
                importNow(job);
                return;
            case Resolution::Kind::Rename: {
                // Ask again with the new name (checked like the first one).
                Job renamed = job;
                renamed.name = res.newName;
                m_jobs[m_index] = renamed;
                next();
                return;
            }
            case Resolution::Kind::CancelAll:
                m_cancel = true;
                [[fallthrough]];
            case Resolution::Kind::Skip:
                m_results.append({job, false, true, {}, tr("exists (skipped)")});
                ++m_index;
                next();
                return;
            }
        });
    });
}

void Importer::importNow(const Job &job)
{
    // One file at a time; the reply arrives when the engine is done.
    auto send = [this, job](const QString &file) {
        if (job.type == QLatin1String("SCENE"))
            return importScene(job, file);
        const QString cmd = job.isSnapshot() ? snapshotCmd(job.destFolder, job.name, job.snapshotSize, job.snapshotRgba)
                            : (job.type == QLatin1String("GEOM") && job.extensions && job.mtlTextures)
                                  ? objTexturesCmd(job.destFolder, job.name, file, m_link->paths())
                                             : importCmd(job.type, job.destFolder, job.name, file, job.compression, m_link->paths());
        m_link->send(cmd, this,
                     [this, job](const EngineReply &r) {
                         Result res{job, r.ok(), false, r.ok() ? r.trimmed() : QString(), r.ok() ? QString() : r.errorReason};
                         m_results.append(res);
                         ++m_index;
                         next();
                     });
    };
    if (job.isSnapshot())
        return send({});
    if (FileTransfer *ft = m_link->fileTransfer()) {
        // S6 (SL§9): a remote renderer imports the uploaded copy in its staging folder.
        ft->upload(job.file, this, [this, job, send](const QString &remote, const QString &error) {
            if (remote.isEmpty()) {
                m_results.append({job, false, false, {}, tr("Upload to the renderer failed: %1").arg(error)});
                ++m_index;
                next();
                return;
            }
            send(remote);
        });
        return;
    }
    send(job.file);
}

void Importer::importScene(const Job &job, const QString &file)
{
    // FX§1.2: the import task; its options are set every time, then START blocks until
    // the scene is saved.
    auto finish = [this, job](bool ok, const QString &text) {
        m_results.append({job, ok, false, ok ? location(QStringLiteral("SCENE"), job.destFolder, job.name) : QString(), ok ? QString() : text});
        ++m_index;
        next();
    };
    m_link->send(taskCmd(file, m_link->paths()), this, [this, job, finish](const EngineReply &r) {
        const QString task = r.ok() ? parseTask(r.payload) : QString();
        if (task.isEmpty() || !m_link)
            return finish(false, r.ok() ? tr("The file is not importable") : r.errorReason);
        const QString dest = job.destFolder.startsWith(u'/') ? job.destFolder : u'/' + job.destFolder;
        auto flag = [](bool on) { return on ? QStringLiteral("1") : QStringLiteral("0"); };
        QStringList sets{
            taskSetCmd(task, QStringLiteral("DB_LOCATION"), u'"' + dest + u'"'),
            taskSetCmd(task, QStringLiteral("DB_NAME"), job.name),
            taskSetCmd(task, QStringLiteral("IMPORT_RENDERENGINE_VERSION"), job.renderEngine == QLatin1String("V3") ? QStringLiteral("V3") : QStringLiteral("V4")),
            taskSetCmd(task, QStringLiteral("IMPORT_TEXTURE"), job.importTextures ? QStringLiteral("1") : QStringLiteral("0")),
            taskSetCmd(task, QStringLiteral("IMPORT_VERTEX_SKINNING"), job.vertexSkinning ? QStringLiteral("1") : QStringLiteral("0")),
        };
        if (job.extensions)
            sets << taskSetCmd(task, QStringLiteral("OBC_CONVERT_AXES"), flag(job.convertAxes))
                 << taskSetCmd(task, QStringLiteral("OBC_CONVERT_UNITS"), flag(job.convertUnits))
                 << taskSetCmd(task, QStringLiteral("OBC_IMPORT_VERTEX_COLORS"), flag(job.vertexColors))
                 << taskSetCmd(task, QStringLiteral("OBC_IMPORT_VISIBILITY"), flag(job.visibility))
                 << taskSetCmd(task, QStringLiteral("OBC_IMPORT_ALL_TAKES"), flag(job.allTakes));
        auto failed = std::make_shared<QString>();
        for (const QString &cmd : sets)
            m_link->send(cmd, this, [failed](const EngineReply &s) {
                if (!s.ok() && failed->isEmpty())
                    *failed = s.errorReason;
            });
        // Sent after the SETs: replies come back in order.
        m_link->send(task + QStringLiteral(" START"), this, [finish, failed](const EngineReply &s) {
            if (!failed->isEmpty())
                return finish(false, *failed);
            if (!s.ok())
                return finish(false, s.errorReason);
            finish(taskSucceeded(s.payload), s.payload.trimmed());
        });
    });
}

QString importableCmd(const QString &linuxFile, const PathService *paths)
{
    return QStringLiteral("MAIN IS_IMPORTABLE \"%1\"").arg(backendPath(linuxFile, paths));
}

bool parseIsImportable(const QString &payload, QString *type, QString *name)
{
    const QString p = payload.trimmed();
    const int sp = p.indexOf(u' ');
    if (p.isEmpty() || sp <= 0)
        return false;
    *type = p.left(sp);
    QString n = p.mid(sp + 1).trimmed();
    if (n.size() >= 2 && n.startsWith(u'"') && n.endsWith(u'"'))
        n = n.mid(1, n.size() - 2);
    // A scene file answers its full path without the extension (FX§1.1).
    if (const qsizetype cut = qMax(n.lastIndexOf(u'/'), n.lastIndexOf(u'\\')); cut >= 0)
        n = n.mid(cut + 1);
    *name = n;
    return !n.isEmpty();
}

QList<ImportableFile> localImportable(const QString &dir, const QString &type)
{
    // The rule of OBC's renderer (MAIN GET_IMPORTABLE_FILES, FI-01) applied to a directory
    // of the editor's machine: .via archives, .obj geometry, .fbx scenes, font files, images Qt can read.
    QList<ImportableFile> out;
    const QFileInfoList files = QDir(dir).entryInfoList(QDir::Files, QDir::Name);
    for (const QFileInfo &fi : files) {
        QString kind;
        if (fi.suffix().compare(QLatin1String("via"), Qt::CaseInsensitive) == 0)
            kind = QStringLiteral("ARCHIVE");
        else if (fi.suffix().compare(QLatin1String("obj"), Qt::CaseInsensitive) == 0)
            kind = QStringLiteral("GEOM");
        else if (fi.suffix().compare(QLatin1String("fbx"), Qt::CaseInsensitive) == 0)
            kind = QStringLiteral("SCENE");
        else if (fontmgmt::isFontFile(fi.fileName()))
            kind = QStringLiteral("FONT");
        else if (!QImageReader::imageFormat(fi.absoluteFilePath()).isEmpty())
            kind = QStringLiteral("IMAGE");
        if (kind.isEmpty() || (type != QLatin1String("ALL") && !type.isEmpty() && type != kind))
            continue;
        out.append({kind, fi.completeBaseName(), fi.fileName(), fi.lastModified().toSecsSinceEpoch()});
    }
    return out;
}

} // namespace obc::fileimport
