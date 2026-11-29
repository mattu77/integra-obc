#include "AssetExport.h"

#include "FileImport.h"
#include "ImageExport.h"
#include "engine/CommandBackend.h"

#include <QDir>
#include <QFileInfo>

namespace obc::assetexport {

QString capability(Kind kind)
{
    return kind == Kind::Geometry ? QStringLiteral("geom-obj-export") : QStringLiteral("scene-fbx-export");
}

bool supported(const CommandBackend *link, Kind kind)
{
    return link && link->capabilities().hasToken(capability(kind));
}

QString extension(Kind kind)
{
    return kind == Kind::Geometry ? QStringLiteral("obj") : QStringLiteral("fbx");
}

QString fileName(const QString &name, Kind kind)
{
    return imageexport::fileName(name, extension(kind));
}

QString exportCmd(Kind kind, const QString &uuid, const QString &enginePath, const Options &o)
{
    auto flag = [](bool b) { return b ? QStringLiteral("1") : QStringLiteral("0"); };
    if (kind == Kind::Geometry)
        return QStringLiteral("GEOM OBC_EXPORT %1 \"%2\" TEXTURES %3").arg(uuid, enginePath, flag(o.textures));
    return QStringLiteral("SCENE OBC_EXPORT %1 \"%2\" TEXTURES %3 EMBED %4 ANIMATION %5 SKINNING %6 ASCII %7")
        .arg(uuid, enginePath, flag(o.textures), flag(o.textures && o.embed), flag(o.animation), flag(o.skinning), flag(o.ascii));
}

QStringList parseFiles(const QString &payload)
{
    QStringList files;
    qsizetype at = 0;
    while (true) {
        const qsizetype open = payload.indexOf(u'"', at);
        if (open < 0)
            break;
        const qsizetype close = payload.indexOf(u'"', open + 1);
        if (close < 0)
            break;
        if (close > open + 1)
            files << payload.mid(open + 1, close - open - 1);
        at = close + 1;
    }
    return files;
}

namespace {
// The last component of a path in either notation.
QString baseName(const QString &path)
{
    return path.mid(qMax(path.lastIndexOf(u'/'), path.lastIndexOf(u'\\')) + 1);
}
} // namespace

Exporter::Exporter(CommandBackend *link, QObject *parent)
    : QObject(parent)
    , m_link(link)
{
}

void Exporter::run(const QList<Job> &jobs, const QString &folder, const Options &options,
                   std::function<void(const QList<Result> &)> done)
{
    m_jobs = jobs;
    m_results.clear();
    m_done = std::move(done);
    m_folder = QDir::cleanPath(folder);
    m_options = options;
    m_index = 0;
    m_cancel = false;
    m_running = true;
    next();
}

void Exporter::finish(const Job &job, const QStringList &files, const QString &error)
{
    m_results.append({job, error.isEmpty(), false, files, error});
    ++m_index;
    next();
}

void Exporter::fetch(const Job &job, const QStringList &remote, int index, const QStringList &local)
{
    FileTransfer *t = m_link ? m_link->fileTransfer() : nullptr;
    if (!t)
        return finish(job, {}, tr("the connection was lost"));
    if (index >= remote.size())
        return finish(job, local, {});
    const QString from = remote[index];
    const QString to = QDir(m_folder).filePath(baseName(from));
    t->download(from, to, this, [this, job, remote, index, local, from, to](const QString &err) {
        if (m_link && m_link->fileTransfer())
            m_link->fileTransfer()->remove(from);
        if (!err.isEmpty()) {
            // The rest stays in the staging folder: remove it as well.
            if (m_link && m_link->fileTransfer())
                for (int i = index + 1; i < remote.size(); ++i)
                    m_link->fileTransfer()->remove(remote[i]);
            return finish(job, {}, err);
        }
        fetch(job, remote, index + 1, QStringList(local) << to);
    });
}

void Exporter::next()
{
    if (m_index >= m_jobs.size() || m_cancel || !m_link) {
        for (int i = m_index; i < m_jobs.size(); ++i)
            m_results.append({m_jobs[i], false, true, {}, tr("cancelled")});
        m_running = false;
        auto done = std::move(m_done);
        m_done = {};
        if (done)
            done(m_results);
        return;
    }
    const Job job = m_jobs[m_index];
    emit progress(m_index + 1, int(m_jobs.size()), job.name);
    if (!imageexport::validName(job.name))
        return finish(job, {}, tr("\"%1\" cannot be used as a file name").arg(job.name));
    if (!supported(m_link, job.kind))
        return finish(job, {}, tr("the renderer has no %1 export").arg(extension(job.kind).toUpper()));
    if (!QFileInfo(m_folder).isDir())
        return finish(job, {}, tr("The folder %1 does not exist").arg(m_folder));
    const QString main = fileName(job.name, job.kind);
    const Options options = m_options;

    if (FileTransfer *ft = m_link->fileTransfer()) {
        ft->stagePath(main, this, [this, job, options](const QString &remote, const QString &error) {
            if (remote.isEmpty() || !m_link)
                return finish(job, {}, error.isEmpty() ? tr("no staging folder") : error);
            m_link->send(exportCmd(job.kind, job.uuid, remote, options), this, [this, job, remote](const EngineReply &r) {
                if (!r.ok())
                    return finish(job, {}, r.errorReason);
                QStringList files = parseFiles(r.payload);
                if (files.isEmpty())
                    files << remote;
                fetch(job, files, 0, {});
            });
        });
        return;
    }
    const QString local = QDir(m_folder).filePath(main);
    const QString enginePath = fileimport::backendPath(local, m_link->paths());
    m_link->send(exportCmd(job.kind, job.uuid, enginePath, options), this, [this, job, local](const EngineReply &r) {
        if (!r.ok())
            return finish(job, {}, r.errorReason);
        if (!QFileInfo::exists(local))
            return finish(job, {}, tr("the renderer reported success, but %1 was not written").arg(local));
        // The side files are beside the main one.
        QStringList files{local};
        const QStringList written = parseFiles(r.payload);
        for (int i = 1; i < written.size(); ++i)
            files << QDir(m_folder).filePath(baseName(written[i]));
        finish(job, files, {});
    });
}

} // namespace obc::assetexport
