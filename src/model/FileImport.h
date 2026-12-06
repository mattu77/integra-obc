// File import into the asset server through the engine
// (specs/protocol/editor-commands-m6.md §6): importable-file listing, names,
// the per-kind IMPORT commands, and a sequential importer that checks every
// destination first, because the engine replaces an existing asset silently
// (E§6.4).
#pragma once

#include <QList>
#include <QObject>
#include <QPointer>
#include <QSize>
#include <QString>
#include <QStringList>

#include <functional>

namespace obc {
class CommandBackend;
class PathService;
}

namespace obc::fileimport {

// `{IMAGE "obc_m6_blue" "obc_m6_blue.png" 1792338931}` (E§6.1).
struct ImportableFile {
    QString type;          // IMAGE, GEOM, ARCHIVE, FONT, SCENE, AUDIO_CLIP, SUBSTANCE, …
    QString suggestedName; // asset name proposal
    QString fileName;      // file name in the listed directory
    qint64 mtime = 0;      // Unix seconds
};
QList<ImportableFile> parseImportable(const QString &payload);
// S6: the listing of a directory of the editor's machine for a remote renderer (which
// cannot read it), with the OBC renderer's classification (FI-01).
QList<ImportableFile> localImportable(const QString &dir, const QString &type);

// The Import panel's type selector (UI §7.1) -> GET_IMPORTABLE_FILES type word.
QStringList panelTypes();                    // Fonts, Images, Geometries, Scenes, Audio, Substances, Archives
QString typeWordForPanel(const QString &panelType);
// Kinds OBC imports (UI §7.2): images, geometry, FBX scenes and classic fonts (archives go through §5).
bool supported(const QString &type);
// The same for one file: of the scene files only .fbx is imported (FX§1).
bool supportedFile(const QString &type, const QString &fileName);
// FX§1.2: the import task of a scene file and its commands.
QString taskCmd(const QString &linuxFile, const PathService *paths = nullptr); // IMPORTER*TASKS GET_OR_CREATE "<Z:file>"
// The task's handle ("#1045") from the reply; empty for -1 / anything else.
QString parseTask(const QString &payload);
QString taskSetCmd(const QString &task, const QString &property, const QString &value); // #t*<PROPERTY> SET <value>
// FX§1.2: success <=> the START reply ends with " success".
bool taskSucceeded(const QString &payload);

// Wine path of a local file / directory as the engine sees it, with forward
// slashes (E§6.1): "/home/u/a.png" -> "Z:/home/u/a.png".
QString enginePath(const QString &linuxPath);
// The path as the backend wants it (CommandBackend::paths()), the Wine form when `paths` is null.
QString backendPath(const QString &linuxPath, const PathService *paths);
// Characters outside [A-Za-z0-9_.-] (and non-ASCII letters) -> '_' (E§6.5).
QString sanitizeName(const QString &name);

QString listCmd(const QString &linuxDir, const QString &type, const PathService *paths = nullptr); // MAIN GET_IMPORTABLE_FILES "<Z:dir>" <TYPE>
// MAIN IS_IMPORTABLE "<Z:file>" -> `IMAGE "name"` / empty (E§6.1).
QString importableCmd(const QString &linuxFile, const PathService *paths = nullptr);
// The reply of importableCmd(): type word and suggested name; false = not importable.
bool parseIsImportable(const QString &payload, QString *type, QString *name);
QString nameCmd(const QString &type, const QString &linuxFile, const PathService *paths = nullptr); // <TYPE> IMPORT_GET_NAME "<Z:file>"
// "/vizartist-qt-test" + "obc_m6_red" -> `IMAGE EXIST "IMAGE*vizartist-qt-test/obc_m6_red"`.
QString existCmd(const QString &type, const QString &destFolder, const QString &name);
// IMAGE IMPORT "<dest>" <name> "<file>" <compression> / GEOM IMPORT "<dest>" <name> "<file>" (E§6.2).
QString importCmd(const QString &type, const QString &destFolder, const QString &name, const QString &linuxFile,
                  const QString &compression = QStringLiteral("DXTSMART"), const PathService *paths = nullptr);
// OBC extension: `GEOM OBC_IMPORT "<dest>" <name> "<file>" TEXTURES 1` (OBJ with the MTL's textures).
QString objTexturesCmd(const QString &destFolder, const QString &name, const QString &linuxFile, const PathService *paths = nullptr);
QStringList compressions(); // DXTSMART NONE DXT1 DXT5
// SSE§2 (scene-editor-snapshot-engine.md): the engine renders its scene editor view and
// stores it: `IMAGE SNAPSHOT "IMAGE*vizartist-qt-test/obc_snap" RGBA 960 540`.
QString snapshotCmd(const QString &destFolder, const QString &name, QSize size, bool rgba);

struct Job {
    QString file;        // local (Linux) path
    QString type;        // IMAGE / GEOM / SCENE / FONT
    QString destFolder;  // "/vizartist-qt-test"
    QString name;        // asset name
    QString compression = QStringLiteral("DXTSMART");
    // FBX scene options (FX§1.4), set every time: a reused task keeps its last values.
    QString renderEngine = QStringLiteral("V4"); // V3 | V4
    bool importTextures = true;
    bool vertexSkinning = true;
    // OBC extensions (FX "OBC extensions"; sent only when `extensions` is set, i.e. to a
    // renderer with the capability `fbx-import-extensions` / `obj-mtl-textures`).
    bool extensions = false;
    bool convertAxes = false;
    bool convertUnits = false;
    bool vertexColors = false;
    bool visibility = false;
    bool allTakes = false;
    bool mtlTextures = false; // OBJ: GEOM OBC_IMPORT … TEXTURES 1
    // SSE§2: an engine snapshot instead of a file (`file` unused): the engine draws
    // its scene editor view at this size and saves it to the destination.
    QSize snapshotSize;
    bool snapshotRgba = false;
    bool isSnapshot() const { return !snapshotSize.isEmpty(); }
};

// Conflict dialog answer (UI §7.3).
struct Resolution {
    enum class Kind { Replace, Rename, Skip, ReplaceAll, CancelAll };
    Kind kind = Kind::Skip;
    QString newName; // Rename
};

struct Result {
    Job job;
    bool imported = false;
    bool skipped = false;
    QString location; // "IMAGE*vizartist-qt-test/obc_m6_red"
    QString error;
};

class Importer : public QObject
{
    Q_OBJECT
public:
    // Called when the destination exists; answer with `reply`.
    using Resolver = std::function<void(const Job &job, std::function<void(const Resolution &)> reply)>;

    explicit Importer(CommandBackend *link, QObject *parent = nullptr);
    void setResolver(Resolver r) { m_resolver = std::move(r); }
    // Imports one file at a time. `restrictRoot` (non-empty) refuses every
    // destination outside that folder.
    void run(const QList<Job> &jobs, const QString &restrictRoot,
             std::function<void(const QList<Result> &)> done);
    void cancel() { m_cancel = true; } // stops after the current file
    bool busy() const { return m_running; }

signals:
    void progress(int index, int count, const QString &file);
    void engineMessage(const QString &text); // 0 MESSAGE … (E§11)

private:
    void next();
    void importNow(const Job &job);
    void importScene(const Job &job, const QString &file);

    QPointer<CommandBackend> m_link;
    Resolver m_resolver;
    QList<Job> m_jobs;
    QList<Result> m_results;
    std::function<void(const QList<Result> &)> m_done;
    QString m_root;
    int m_index = 0;
    bool m_replaceAll = false;
    bool m_cancel = false;
    bool m_running = false;
};

} // namespace obc::fileimport
