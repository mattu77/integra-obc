// Image export from the asset server to files through the engine
// (specs/protocol/image-export.md): the format tokens, the file-name rule, the
// EXPORT command and a sequential exporter. The engine writes the files; for an
// engine on another machine they are written into its staging folder and
// fetched back (CommandBackend::fileTransfer()).
#pragma once

#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <functional>

namespace obc {
class CommandBackend;
class PathService;
}

namespace obc::imageexport {

// The format tokens offered to the user (IE§3.1), in the original's order.
QStringList formats();
// The file the engine writes for `name` and `format` (IE§2.4): ".<format>" is
// appended as sent unless the name already ends with it (compared without case).
QString fileName(const QString &name, const QString &format);
// A name that can go into the command's quoted path as one path component.
bool validName(const QString &name);
// `IMAGE EXPORT <UUID> "<path without extension>" <format>` (IE§2.6); `uuid` is
// the bracketed engine form, `enginePath` the engine's notation of the path.
QString exportCmd(const QString &uuid, const QString &enginePath, const QString &format);

struct Job {
    QString uuid; // "<8-4-4-16>"
    QString name; // the image's name on the asset server = the file's base name
};

struct Result {
    Job job;
    bool exported = false;
    bool skipped = false; // cancelled before its turn
    QString file;         // the local file written
    QString error;
};

class Exporter : public QObject
{
    Q_OBJECT
public:
    explicit Exporter(CommandBackend *link, QObject *parent = nullptr);
    // Exports one image at a time into the local `folder` (IE§7.6); a failed
    // image does not stop the rest. Existing files are replaced (the engine
    // overwrites silently, IE§2.5): the caller asks first.
    void run(const QList<Job> &jobs, const QString &folder, const QString &format,
             std::function<void(const QList<Result> &)> done);
    void cancel() { m_cancel = true; } // stops after the current image
    bool busy() const { return m_running; }

signals:
    void progress(int index, int count, const QString &name);

private:
    void next();
    void finish(const Job &job, const QString &file, const QString &error);

    QPointer<CommandBackend> m_link;
    QList<Job> m_jobs;
    QList<Result> m_results;
    std::function<void(const QList<Result> &)> m_done;
    QString m_folder;
    QString m_format;
    int m_index = 0;
    bool m_cancel = false;
    bool m_running = false;
};

} // namespace obc::imageexport
