// Export of geometry assets to Wavefront OBJ and of scenes to Autodesk FBX through an
// OBC renderer (specs/protocol/obc-export.md; the original has no such export). The
// renderer writes the files; for a renderer on another machine they are written into
// its staging folder and fetched back (CommandBackend::fileTransfer()).
#pragma once

#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <functional>

namespace obc {
class CommandBackend;
}

namespace obc::assetexport {

enum class Kind { Geometry, Scene };

// The renderer's capability token for a kind (`geom-obj-export`, `scene-fbx-export`).
QString capability(Kind kind);
bool supported(const CommandBackend *link, Kind kind);
// "obj" / "fbx".
QString extension(Kind kind);
// The main file written for `name`: the extension is appended unless the name ends with it.
QString fileName(const QString &name, Kind kind);

struct Options {
    bool textures = true;  // TEXTURES: MTL + image (OBJ); Texture objects and images (FBX)
    bool embed = false;    // EMBED: the images inside the FBX file
    bool animation = true; // ANIMATION
    bool skinning = true;  // SKINNING
    bool ascii = false;    // ASCII
};

// `GEOM OBC_EXPORT <uuid> "<file>" TEXTURES <0|1>` /
// `SCENE OBC_EXPORT <uuid> "<file>" TEXTURES … EMBED … ANIMATION … SKINNING … ASCII …`;
// `uuid` is the bracketed form, `enginePath` the renderer's notation of the main file.
QString exportCmd(Kind kind, const QString &uuid, const QString &enginePath, const Options &options);
// The reply: the files written, each quoted, the main file first.
QStringList parseFiles(const QString &payload);

struct Job {
    Kind kind = Kind::Geometry;
    QString uuid; // "<8-4-4-16>"
    QString name; // the asset's name = the main file's base name
};

struct Result {
    Job job;
    bool exported = false;
    bool skipped = false; // cancelled before its turn
    QStringList files;    // the local files written, the main file first
    QString error;
};

class Exporter : public QObject
{
    Q_OBJECT
public:
    explicit Exporter(CommandBackend *link, QObject *parent = nullptr);
    // One asset at a time into the local `folder`; a failed one does not stop the rest.
    // Existing files are replaced: the caller asks first.
    void run(const QList<Job> &jobs, const QString &folder, const Options &options,
             std::function<void(const QList<Result> &)> done);
    void cancel() { m_cancel = true; }
    bool busy() const { return m_running; }

signals:
    void progress(int index, int count, const QString &name);

private:
    void next();
    void finish(const Job &job, const QStringList &files, const QString &error);
    void fetch(const Job &job, const QStringList &remote, int index, const QStringList &local);

    QPointer<CommandBackend> m_link;
    QList<Job> m_jobs;
    QList<Result> m_results;
    std::function<void(const QList<Result> &)> m_done;
    QString m_folder;
    Options m_options;
    int m_index = 0;
    bool m_cancel = false;
    bool m_running = false;
};

} // namespace obc::assetexport
