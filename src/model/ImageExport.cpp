#include "ImageExport.h"

#include "FileImport.h"
#include "engine/CommandBackend.h"

#include <QDir>
#include <QFileInfo>

namespace obc::imageexport {

QStringList formats()
{
    return {QStringLiteral("tiff"), QStringLiteral("tif"), QStringLiteral("bmp"), QStringLiteral("sgi"), QStringLiteral("jpg"),
            QStringLiteral("psd"),  QStringLiteral("tga"), QStringLiteral("xpm"), QStringLiteral("hdr"), QStringLiteral("png")};
}

QString fileName(const QString &name, const QString &format)
{
    const QString ext = u'.' + format;
    return name.endsWith(ext, Qt::CaseInsensitive) ? name : name + ext;
}

bool validName(const QString &name)
{
    if (name.isEmpty() || name == QLatin1String(".") || name == QLatin1String(".."))
        return false;
    for (const QChar c : name) {
        if (c.unicode() < 0x20 || QStringLiteral("\"/\\:*?<>|").contains(c))
            return false;
    }
    return true;
}

QString exportCmd(const QString &uuid, const QString &enginePath, const QString &format)
{
    return QStringLiteral("IMAGE EXPORT %1 \"%2\" %3").arg(uuid, enginePath, format);
}

Exporter::Exporter(CommandBackend *link, QObject *parent)
    : QObject(parent)
    , m_link(link)
{
}

void Exporter::run(const QList<Job> &jobs, const QString &folder, const QString &format,
                   std::function<void(const QList<Result> &)> done)
{
    m_jobs = jobs;
    m_results.clear();
    m_done = std::move(done);
    m_folder = QDir::cleanPath(folder);
    m_format = format;
    m_index = 0;
    m_cancel = false;
    m_running = true;
    next();
}

void Exporter::finish(const Job &job, const QString &file, const QString &error)
{
    m_results.append({job, error.isEmpty(), false, file, error});
    ++m_index;
    next();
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
    if (!validName(job.name))
        return finish(job, {}, tr("\"%1\" cannot be used as a file name").arg(job.name));
    if (!formats().contains(m_format))
        return finish(job, {}, tr("Unknown image format \"%1\"").arg(m_format));
    if (!QFileInfo(m_folder).isDir())
        return finish(job, {}, tr("The folder %1 does not exist").arg(m_folder));
    const QString local = QDir(m_folder).filePath(fileName(job.name, m_format));
    const QString format = m_format;

    if (FileTransfer *ft = m_link->fileTransfer()) {
        // The engine is on another machine: it writes into its staging folder,
        // the file is fetched from there.
        ft->stagePath(fileName(job.name, format), this, [this, job, local, format](const QString &remote, const QString &error) {
            if (remote.isEmpty() || !m_link)
                return finish(job, {}, error.isEmpty() ? tr("no staging folder") : error);
            m_link->send(exportCmd(job.uuid, remote, format), this, [this, job, local, format, remote](const EngineReply &r) {
                if (!r.ok())
                    return finish(job, {}, r.errorReason);
                FileTransfer *t = m_link ? m_link->fileTransfer() : nullptr;
                if (!t)
                    return finish(job, {}, tr("the connection was lost"));
                const QString written = fileName(remote, format); // IE§2.4
                t->download(written, local, this, [this, job, local, written](const QString &err) {
                    if (m_link && m_link->fileTransfer())
                        m_link->fileTransfer()->remove(written);
                    finish(job, err.isEmpty() ? local : QString(), err);
                });
            });
        });
        return;
    }
    const QString enginePath = fileimport::backendPath(QDir(m_folder).filePath(job.name), m_link->paths());
    m_link->send(exportCmd(job.uuid, enginePath, format), this, [this, job, local](const EngineReply &r) {
        if (!r.ok())
            return finish(job, {}, r.errorReason);
        if (!QFileInfo::exists(local))
            return finish(job, {}, tr("the Renderer reported success, but %1 was not written").arg(local));
        finish(job, local, {});
    });
}

} // namespace obc::imageexport
