// Asset-server files <-> the asset-format library (obccodec): what OBC needs
// to read, store and overwrite assets without the engine in the loop
// (gh-corba-write.md, cited W§n; vdb-container.md, V§n). Library obcghasset
// (obccore + obccodec).
#pragma once

#include "AssetServerClient.h"
#include "GhFiles.h"

#include "codec/AssetPackage.h"

#include <QObject>

namespace obc::gh {

codec::AssetId toAssetId(const GhUuid &id);
GhUuid toGhUuid(const codec::AssetId &id);

// Units and references of a read file as the codec's item (id, units,
// references by id). Name, type and dates come from `info` when given.
codec::AssetItem assetItemFromContent(const GhFileContent &content, const GhObjectInfo *info = nullptr,
                                      quint64 checksum = 0);
// The write request for an item: units in index order, references in
// link-list-2 order.
GhFileWrite fileWriteFromItem(const codec::AssetItem &item);
// A `.vdb` blob (V§9 "Writing") for a read file: units, link lists 0–2 as
// read, header from `info`; the checksum is recomputed (V§7).
QByteArray vdbFromContent(const GhFileContent &content, const GhObjectInfo &info);

// The VERSION unit (W§5.4, V§5.5). `writer` is the application text of the
// revision note: "app=obc;ver=0.1.9", or Viz's own ("app=viz;ver=5.3.0.60024") while
// setSaveAsViz(true) (the renderer's `hub.saveAsViz`, V§5.6).
QByteArray versionWriterText();
// Process-wide, any thread: files are marked as saved by Viz 5.3 instead of OBC.
void setSaveAsViz(bool on);
bool saveAsViz();

// Who saved a file last (V§5.6): the newest note of its VERSION unit ("app=…;ver=…"),
// else the <app> of its XML. `app` is the writer's own name ("viz", "viz_gui_archive",
// "obc", "obc_editor").
struct SavedBy {
    QString app, version;
    bool known() const { return !app.isEmpty(); }
    bool isObc() const { return app.startsWith(QLatin1String("obc"), Qt::CaseInsensitive); }
    // "Viz 5.3.0.60024", "Integra OBC 0.1.9", "<app> <version>".
    QString displayName() const;
};
SavedBy savedBy(const QByteArray &versionUnit);
// < 0, 0, > 0: dotted numbers compared part by part.
int compareVersions(const QString &a, const QString &b);
// The warning for overwriting a file last saved by `by` with OBC `ownVersion`: a file of
// another application or of a newer OBC may lose data. Empty: nothing to warn about.
QString overwriteWarning(const SavedBy &by, const QString &ownVersion);
// Create: one record {time, 0, user, 0x10000300} and one note; the XML of
// `templateVersion` is kept when it parses (else a default for engine 5.3), with its
// <app> replaced by the writer's (V§5.6).
QByteArray createVersionUnit(const QByteArray &templateVersion, quint32 time, int userId,
                             const QByteArray &writer = versionWriterText());
// Overwrite: prepends {time, 0, user, 0x00000200} and {time, writer} to the
// stored unit and puts the writer into the XML's <app>; a stored unit that does not
// parse is replaced by a fresh one.
GhVersionUpdate saveVersionUpdate(quint32 time, int userId, const QByteArray &writer = versionWriterText());
QByteArray prependSaveRecord(const QByteArray &storedVersion, quint32 time, int userId,
                             const QByteArray &writer = versionWriterText());

// Typed asset reads and writes on top of AssetServerClient.
class GhAssetStore : public QObject
{
    Q_OBJECT
public:
    struct Asset {
        codec::AssetItem item;  // what obccodec works on (units, references)
        GhFileContent content;  // as read, with the link lists
        GhObjectInfo info;
        quint64 checksum = 0;   // GetFileChecksum (lo | hi << 32)
    };
    template<typename T> using Callback = AssetServerClient::Callback<T>;
    using Done = AssetServerClient::Done;

    explicit GhAssetStore(AssetServerClient *client, QObject *parent = nullptr);
    AssetServerClient *client() const { return m_client; }

    // One file, completely (W§3.1), with its metadata and link lists
    // (and the G§7.4 header with `header`).
    void fetch(const GhUuid &id, QObject *ctx, Callback<Asset> cb, bool header = false);
    // The file and everything it references, recursively, each once; the
    // root first (W§3.1, "fetch a scene and everything it uses").
    void fetchClosure(const GhUuid &id, QObject *ctx, Callback<QList<Asset>> cb);
    // Stores an item built by obccodec as a new file `name` in `folder`
    // (W§5.2): a fresh client id, a fresh VERSION record (W§5.4), the
    // item's references in list-2 order. Returns the new id.
    void store(const GhUuid &folder, const QString &name, const codec::AssetItem &item, QObject *ctx, Callback<GhUuid> cb,
               const QList<int> &keywords = {});
    // Overwrites a stored file with the item's units and references (W§5.3),
    // prepending the save record to the stored VERSION unit (W§5.4).
    void overwrite(const GhUuid &file, const codec::AssetItem &item, QObject *ctx, Done cb);

private:
    void fetchInfo(GhFileContent content, Callback<Asset> cb);

    AssetServerClient *m_client;
};

} // namespace obc::gh
