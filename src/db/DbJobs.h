// Long operations of OBC Database (web.md WEB§5 "jobs"): import, export,
// backup, restore, check. Each job runs on its own thread (with an event loop,
// so import-hub can drive the asset-server client), reports progress and
// messages, can be cancelled, and may leave a file for download. State
// changes are published through a callback (DbServer turns them into the SSE
// `job` events of WEB§2).
#pragma once

#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QString>
#include <QStringList>

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>

class QThread;

namespace obc::db {

// Progress sink of a long operation (jobs and the CLI). Thread-safe.
class DbProgress
{
public:
    virtual ~DbProgress() = default;
    virtual void progress(const QString &phase, qint64 done, qint64 total) { Q_UNUSED(phase) Q_UNUSED(done) Q_UNUSED(total) }
    virtual void message(const QString &text) { Q_UNUSED(text) }
    virtual bool cancelled() const { return false; }
};

class DbJobs;

// What a running job's work function sees.
class DbJob : public DbProgress
{
public:
    QString id;
    QString kind;  // backup | restore | import-via | import-vdb | import-hub | export | check
    int user = 0;
    QString title;

    void progress(const QString &phase, qint64 done, qint64 total) override;
    void message(const QString &text) override;
    bool cancelled() const override { return m_cancel.load(); }
    void setResult(const QJsonObject &result);
    // A file the user can download afterwards (GET /jobs/{id}/download).
    void setDownload(const QString &path, const QString &fileName, const QByteArray &contentType);

    // Snapshot for the API / SSE (no secrets are ever stored in a job).
    QJsonObject json() const;
    QString state() const;
    QString downloadPath() const;
    QString downloadName() const;
    QByteArray downloadType() const;
    bool finished() const;

private:
    friend class DbJobs;
    void changed(bool force);
    DbJobs *m_owner = nullptr;
    mutable std::mutex m_lock;
    QString m_state = QStringLiteral("queued"); // queued running done failed cancelled
    QString m_phase;
    qint64 m_done = 0, m_total = 0;
    QStringList m_messages; // the last 500
    int m_messageCount = 0;
    QJsonObject m_result;
    QString m_error;
    qint64 m_created = 0, m_started = 0, m_finished = 0;
    qint64 m_lastPush = 0;
    QString m_download, m_downloadName;
    QByteArray m_downloadType;
    std::atomic<bool> m_cancel{false};
    QThread *m_thread = nullptr;
};

class DbJobs
{
public:
    // The work returns false with `error` set on failure.
    using Work = std::function<bool(DbJob &job, QString *error)>;

    DbJobs();
    ~DbJobs(); // cancels and joins every running job

    // Starts `work` on a new thread; returns the job id.
    QString start(const QString &kind, int user, const QString &title, Work work);
    std::shared_ptr<DbJob> job(const QString &id) const;
    QList<std::shared_ptr<DbJob>> all() const; // newest first
    bool cancel(const QString &id);
    // Blocks until the job has finished (tests, the CLI through the control socket).
    bool wait(const QString &id, int timeoutMs);
    void cancelAll();

    // Called (any thread) with the job's JSON on every state change and at
    // most every 250 ms on progress.
    std::function<void(const QJsonObject &)> onChange;

private:
    friend class DbJob;
    void publish(const QJsonObject &o);
    mutable std::mutex m_lock;
    QList<std::shared_ptr<DbJob>> m_jobs;
    int m_serial = 0;
};

} // namespace obc::db
