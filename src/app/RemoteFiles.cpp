#include "RemoteFiles.h"

#include "engine/BinaryLink.h"

#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>

#include <memory>

Q_LOGGING_CATEGORY(lcRemoteFiles, "obc.remotefiles")

namespace obc {

namespace {

constexpr qint64 kUploadChunk = 512 * 1024; // raw bytes per DATA (≈ 700 KB of base64)
constexpr int kUploadAhead = 6;             // DATA requests in flight
constexpr qint64 kDownloadChunk = 60000;    // the GET limit (the reply's u16 length)
constexpr int kDownloadAhead = 32;

QString quoteArg(QString s)
{
    s.replace(u'\\', QStringLiteral("\\\\")).replace(u'"', QStringLiteral("\\\""));
    return u'"' + s + u'"';
}

// The bytes of a 6998 reply (prefix, u16be n, n bytes).
QByteArray replyBytes(const BinaryReply &r, QString *error)
{
    if (r.error) {
        *error = r.errorReason.isEmpty() ? QStringLiteral("binary channel error") : r.errorReason;
        return {};
    }
    QString e;
    const QByteArray b = BinaryLink::extractIconPng(r.payload, &e);
    if (!e.isEmpty())
        *error = e;
    return b;
}

} // namespace

RemoteFiles::RemoteFiles(BinaryLink *link, TokenSource token, QObject *parent) : QObject(parent), m_link(link), m_token(std::move(token)) {}

void RemoteFiles::reset()
{
    m_cache.clear();
}

QString RemoteFiles::quotedPath(const QString &text)
{
    const qsizetype q = text.indexOf(u'"');
    if (q < 0)
        return text.trimmed();
    QString out;
    for (qsizetype i = q + 1; i < text.size(); ++i) {
        const QChar c = text[i];
        if (c == u'\\' && i + 1 < text.size()) {
            out += text[++i];
            continue;
        }
        if (c == u'"')
            break;
        out += c;
    }
    return out;
}

void RemoteFiles::upload(const QString &localPath, QObject *context, PathDone done)
{
    QPointer<QObject> ctx(context);
    auto finish = [ctx, done](const QString &remote, const QString &error) {
        if (ctx && done)
            done(remote, error);
    };
    const QFileInfo fi(localPath);
    if (!fi.isFile()) {
        finish({}, QStringLiteral("no such file: %1").arg(localPath));
        return;
    }
    const auto cached = m_cache.constFind(fi.absoluteFilePath());
    if (cached != m_cache.cend() && cached->size == fi.size() && cached->modified == fi.lastModified()) {
        finish(cached->remote, {});
        return;
    }
    if (!m_link || !m_link->isConnected()) {
        finish({}, QStringLiteral("the binary channel (6998) is not connected"));
        return;
    }
    struct Up {
        std::unique_ptr<QFile> file;
        QCryptographicHash hash{QCryptographicHash::Sha256};
        qint64 size = 0, sent = 0, acked = 0;
        int inFlight = 0;
        QString id, token, error;
        bool ended = false;
    };
    auto up = std::make_shared<Up>();
    up->file = std::make_unique<QFile>(fi.absoluteFilePath());
    if (!up->file->open(QIODevice::ReadOnly)) {
        finish({}, QStringLiteral("cannot read %1").arg(localPath));
        return;
    }
    up->size = fi.size();
    const QString key = fi.absoluteFilePath();
    const QDateTime modified = fi.lastModified();
    m_token(this, [this, up, key, modified, finish, name = fi.fileName()](const QString &token) {
        if (token.isEmpty() || !m_link) {
            finish({}, QStringLiteral("no session token"));
            return;
        }
        up->token = token;
        m_link->send(QStringLiteral("OBC_FILE PUT %1 %2 %3").arg(token, quoteArg(name)).arg(up->size), this,
                     [this, up, key, modified, finish, name](const BinaryReply &r) {
            QString err;
            const QString text = QString::fromUtf8(replyBytes(r, &err));
            if (text.isEmpty() || text.startsWith(QLatin1String("ERROR"))) {
                finish({}, text.isEmpty() ? err : text.mid(6));
                return;
            }
            up->id = text.section(u' ', 0, 0);
            // Pipelined DATA, then END with the checksum (the renderer verifies it).
            auto pump = std::make_shared<std::function<void()>>();
            *pump = [this, up, wp = std::weak_ptr<std::function<void()>>(pump), key, modified, finish, name]() {
                const auto pump = wp.lock(); // the requests in flight keep the pump alive (no cycle)
                if (!m_link || !pump) {
                    finish({}, QStringLiteral("disconnected"));
                    return;
                }
                while (up->error.isEmpty() && up->inFlight < kUploadAhead && up->sent < up->size) {
                    const QByteArray chunk = up->file->read(std::min(kUploadChunk, up->size - up->sent));
                    if (chunk.isEmpty()) {
                        up->error = QStringLiteral("read error");
                        break;
                    }
                    up->hash.addData(chunk);
                    const qint64 offset = up->sent;
                    up->sent += chunk.size();
                    ++up->inFlight;
                    m_link->send(QStringLiteral("OBC_FILE DATA %1 %2 %3").arg(up->id).arg(offset).arg(QString::fromLatin1(chunk.toBase64())), this,
                                 [this, up, pump, n = chunk.size(), name](const BinaryReply &rr) {
                        --up->inFlight;
                        QString e;
                        const QString t = QString::fromUtf8(replyBytes(rr, &e));
                        if (!t.startsWith(QLatin1String("OK")) && up->error.isEmpty())
                            up->error = t.isEmpty() ? e : t.mid(6);
                        up->acked += n;
                        m_up += n;
                        emit progress(name, up->acked, up->size);
                        (*pump)();
                    });
                }
                if (!up->error.isEmpty() && up->inFlight == 0 && !up->ended) {
                    up->ended = true;
                    finish({}, up->error);
                    return;
                }
                if (up->error.isEmpty() && up->sent >= up->size && up->inFlight == 0 && !up->ended) {
                    up->ended = true;
                    m_link->send(QStringLiteral("OBC_FILE END %1 %2").arg(up->id, QString::fromLatin1(up->hash.result().toHex())), this,
                                 [this, up, key, modified, finish](const BinaryReply &rr) {
                        QString e;
                        const QString t = QString::fromUtf8(replyBytes(rr, &e));
                        if (!t.startsWith(QLatin1String("OK"))) {
                            finish({}, t.isEmpty() ? e : t.mid(6));
                            return;
                        }
                        const QString remote = quotedPath(t);
                        m_cache.insert(key, {up->size, modified, remote});
                        qCInfo(lcRemoteFiles).noquote() << "uploaded" << key << "→" << remote << up->size << "bytes";
                        finish(remote, {});
                    });
                }
            };
            (*pump)();
        });
    });
}

void RemoteFiles::stagePath(const QString &fileName, QObject *context, PathDone done)
{
    QPointer<QObject> ctx(context);
    auto finish = [ctx, done](const QString &remote, const QString &error) {
        if (ctx && done)
            done(remote, error);
    };
    if (!m_link || !m_link->isConnected()) {
        finish({}, QStringLiteral("the binary channel (6998) is not connected"));
        return;
    }
    m_token(this, [this, fileName, finish](const QString &token) {
        if (token.isEmpty() || !m_link) {
            finish({}, QStringLiteral("no session token"));
            return;
        }
        m_link->send(QStringLiteral("OBC_FILE STAGE %1 %2").arg(token, quoteArg(fileName)), this, [finish](const BinaryReply &r) {
            QString err;
            const QString t = QString::fromUtf8(replyBytes(r, &err));
            if (t.isEmpty() || t.startsWith(QLatin1String("ERROR")))
                finish({}, t.isEmpty() ? err : t.mid(6));
            else
                finish(quotedPath(t), {});
        });
    });
}

void RemoteFiles::download(const QString &remotePath, const QString &localPath, QObject *context, Done done)
{
    QPointer<QObject> ctx(context);
    auto finish = [ctx, done](const QString &error) {
        if (ctx && done)
            done(error);
    };
    if (!m_link || !m_link->isConnected()) {
        finish(QStringLiteral("the binary channel (6998) is not connected"));
        return;
    }
    m_token(this, [this, remotePath, localPath, finish](const QString &token) {
        if (token.isEmpty() || !m_link) {
            finish(QStringLiteral("no session token"));
            return;
        }
        m_link->send(QStringLiteral("OBC_FILE STAT %1 %2").arg(token, quoteArg(remotePath)), this,
                     [this, token, remotePath, localPath, finish](const BinaryReply &r) {
            QString err;
            const QString t = QString::fromUtf8(replyBytes(r, &err));
            bool ok = false;
            const qint64 size = t.toLongLong(&ok);
            if (!ok) {
                finish(t.startsWith(QLatin1String("ERROR")) ? t.mid(6) : (err.isEmpty() ? QStringLiteral("no size") : err));
                return;
            }
            struct Down {
                std::unique_ptr<QFile> file;
                qint64 size = 0, asked = 0, got = 0;
                int inFlight = 0;
                QString error;
                bool ended = false;
            };
            auto d = std::make_shared<Down>();
            d->size = size;
            d->file = std::make_unique<QFile>(localPath + QStringLiteral(".part"));
            if (!d->file->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                finish(QStringLiteral("cannot write %1").arg(localPath));
                return;
            }
            auto pump = std::make_shared<std::function<void()>>();
            *pump = [this, d, wp = std::weak_ptr<std::function<void()>>(pump), token, remotePath, localPath, finish]() {
                const auto pump = wp.lock(); // the requests in flight keep the pump alive (no cycle)
                if (!m_link || !pump) {
                    finish(QStringLiteral("disconnected"));
                    return;
                }
                while (d->error.isEmpty() && d->inFlight < kDownloadAhead && d->asked < d->size) {
                    const qint64 n = std::min(kDownloadChunk, d->size - d->asked);
                    const qint64 offset = d->asked;
                    d->asked += n;
                    ++d->inFlight;
                    // Replies arrive in request order (one connection): written as they come.
                    m_link->send(QStringLiteral("OBC_FILE GET %1 %2 %3 %4").arg(token, quoteArg(remotePath)).arg(offset).arg(n), this,
                                 [this, d, pump, n, localPath](const BinaryReply &rr) {
                        --d->inFlight;
                        QString e;
                        const QByteArray bytes = replyBytes(rr, &e);
                        if (bytes.size() != n && d->error.isEmpty())
                            d->error = e.isEmpty() ? QStringLiteral("short read from the renderer") : e;
                        else if (d->error.isEmpty() && d->file->write(bytes) != bytes.size())
                            d->error = QStringLiteral("write failed");
                        d->got += bytes.size();
                        m_down += bytes.size();
                        emit progress(QFileInfo(localPath).fileName(), d->got, d->size);
                        (*pump)();
                    });
                }
                if (d->inFlight == 0 && !d->ended && (!d->error.isEmpty() || d->asked >= d->size)) {
                    d->ended = true;
                    d->file->close();
                    if (!d->error.isEmpty()) {
                        QFile::remove(d->file->fileName());
                        finish(d->error);
                        return;
                    }
                    QFile::remove(localPath);
                    if (!QFile::rename(d->file->fileName(), localPath)) {
                        finish(QStringLiteral("cannot write %1").arg(localPath));
                        return;
                    }
                    qCInfo(lcRemoteFiles).noquote() << "downloaded" << remotePath << "→" << localPath << d->size << "bytes";
                    finish({});
                }
            };
            (*pump)();
        });
    });
}

void RemoteFiles::remove(const QString &remotePath)
{
    if (!m_link || !m_link->isConnected())
        return;
    for (auto it = m_cache.begin(); it != m_cache.end();)
        it = it->remote == remotePath ? m_cache.erase(it) : std::next(it);
    m_token(this, [this, remotePath](const QString &token) {
        if (!token.isEmpty() && m_link)
            m_link->send(QStringLiteral("OBC_FILE DELETE %1 %2").arg(token, quoteArg(remotePath)), this, [](const BinaryReply &) {});
    });
}

} // namespace obc
