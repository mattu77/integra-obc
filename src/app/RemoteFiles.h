// The editor's file transfer to a renderer on another machine (S6; lifecycle.md
// SL§9, QUESTIONS SP-Q8 / S6): local files are uploaded into the renderer's
// staging folder over the binary channel 6998 (`OBC_FILE PUT / DATA / END`,
// base64 chunks, SHA-256 checked) before an `… IMPORT` or `ARCHIVE OPEN`, and
// what the renderer wrote there (`ARCHIVE STORE`) is fetched back (`STAT`,
// `GET` in 60 000-byte chunks, pipelined). Every request names this editor's
// 6999 session token (MAIN*OBC_SESSION GET); the renderer accepts it only from
// the same address and only for its staging folder.
#pragma once

#include "engine/CommandBackend.h"

#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QPointer>

#include <functional>

namespace obc {

class BinaryLink;

class RemoteFiles : public QObject, public FileTransfer
{
    Q_OBJECT
public:
    // `token` asks the 6999 link for the session token and calls back with it ("" on failure).
    using TokenSource = std::function<void(QObject *context, std::function<void(const QString &token)>)>;
    RemoteFiles(BinaryLink *link, TokenSource token, QObject *parent = nullptr);

    void upload(const QString &localPath, QObject *context, PathDone done) override;
    void stagePath(const QString &fileName, QObject *context, PathDone done) override;
    void download(const QString &remotePath, const QString &localPath, QObject *context, Done done) override;
    void remove(const QString &remotePath) override;

    // The renderer's staging folder is per 6999 connection: a new connection forgets the cache.
    void reset();

    // Diagnostics (tests, the benchmark).
    qint64 bytesUploaded() const { return m_up; }
    qint64 bytesDownloaded() const { return m_down; }

    // `<id> "<path>"` / `OK "<path>"` / `"<path>"` → the path (unescaped).
    static QString quotedPath(const QString &text);

signals:
    void progress(const QString &file, qint64 done, qint64 total);

private:
    struct Cached {
        qint64 size = 0;
        QDateTime modified;
        QString remote;
    };
    QPointer<BinaryLink> m_link;
    TokenSource m_token;
    QHash<QString, Cached> m_cache;
    qint64 m_up = 0, m_down = 0;
};

} // namespace obc
