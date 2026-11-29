#include "DbJobs.h"

#include <QDeadlineTimer>
#include <QJsonArray>
#include <QLoggingCategory>
#include <QRandomGenerator>
#include <QThread>
#include <QTimeZone>

Q_LOGGING_CATEGORY(lcDbJobs, "obc.db.jobs")

namespace obc::db {

namespace {
QJsonValue isoMs(qint64 ms)
{
    return ms ? QJsonValue(QDateTime::fromMSecsSinceEpoch(ms, QTimeZone::UTC).toString(Qt::ISODate)) : QJsonValue();
}
} // namespace

void DbJob::progress(const QString &phase, qint64 done, qint64 total)
{
    {
        std::lock_guard g(m_lock);
        m_phase = phase;
        m_done = done;
        m_total = total;
    }
    changed(false);
}

void DbJob::message(const QString &text)
{
    {
        std::lock_guard g(m_lock);
        m_messages.append(text);
        ++m_messageCount;
        if (m_messages.size() > 500)
            m_messages.removeFirst();
    }
    qCInfo(lcDbJobs).noquote() << QStringLiteral("job %1 (%2): %3").arg(id, kind, text);
    changed(false);
}

void DbJob::setResult(const QJsonObject &result)
{
    std::lock_guard g(m_lock);
    m_result = result;
}

void DbJob::setDownload(const QString &path, const QString &fileName, const QByteArray &contentType)
{
    std::lock_guard g(m_lock);
    m_download = path;
    m_downloadName = fileName;
    m_downloadType = contentType;
}

QString DbJob::state() const
{
    std::lock_guard g(m_lock);
    return m_state;
}

bool DbJob::finished() const
{
    const QString s = state();
    return s == QLatin1String("done") || s == QLatin1String("failed") || s == QLatin1String("cancelled");
}

QString DbJob::downloadPath() const
{
    std::lock_guard g(m_lock);
    return m_download;
}

QString DbJob::downloadName() const
{
    std::lock_guard g(m_lock);
    return m_downloadName;
}

QByteArray DbJob::downloadType() const
{
    std::lock_guard g(m_lock);
    return m_downloadType;
}

QJsonObject DbJob::json() const
{
    std::lock_guard g(m_lock);
    QJsonObject o{{QStringLiteral("id"), id},
                  {QStringLiteral("kind"), kind},
                  {QStringLiteral("title"), title},
                  {QStringLiteral("user"), user},
                  {QStringLiteral("state"), m_state},
                  {QStringLiteral("phase"), m_phase},
                  {QStringLiteral("done"), m_done},
                  {QStringLiteral("total"), m_total},
                  {QStringLiteral("created"), isoMs(m_created)},
                  {QStringLiteral("started"), isoMs(m_started)},
                  {QStringLiteral("finished"), isoMs(m_finished)},
                  {QStringLiteral("message_count"), m_messageCount},
                  {QStringLiteral("messages"), QJsonArray::fromStringList(m_messages.mid(std::max<qsizetype>(0, m_messages.size() - 50)))},
                  {QStringLiteral("result"), m_result},
                  {QStringLiteral("download"), !m_download.isEmpty()}};
    if (!m_error.isEmpty())
        o.insert(QStringLiteral("error"), m_error);
    return o;
}

void DbJob::changed(bool force)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    {
        std::lock_guard g(m_lock);
        if (!force && now - m_lastPush < 250)
            return;
        m_lastPush = now;
    }
    if (m_owner)
        m_owner->publish(json());
}

DbJobs::DbJobs() = default;

DbJobs::~DbJobs()
{
    cancelAll();
    QList<std::shared_ptr<DbJob>> jobs;
    {
        std::lock_guard g(m_lock);
        jobs = m_jobs;
    }
    for (const auto &j : jobs)
        if (j->m_thread) {
            j->m_thread->wait();
            delete j->m_thread;
            j->m_thread = nullptr;
        }
}

void DbJobs::publish(const QJsonObject &o)
{
    if (onChange)
        onChange(o);
}

QString DbJobs::start(const QString &kind, int user, const QString &title, Work work)
{
    auto job = std::make_shared<DbJob>();
    QList<QThread *> reap;
    {
        std::lock_guard g(m_lock);
        job->id = QStringLiteral("%1-%2").arg(++m_serial).arg(QRandomGenerator::global()->generate() & 0xFFFFFF, 6, 16, QLatin1Char('0'));
        job->kind = kind;
        job->user = user;
        job->title = title;
        job->m_owner = this;
        job->m_created = QDateTime::currentMSecsSinceEpoch();
        m_jobs.prepend(job);
        // keep the last 50 jobs; finished ones beyond that are dropped
        while (m_jobs.size() > 50 && m_jobs.last()->finished()) {
            if (m_jobs.last()->m_thread)
                reap.append(m_jobs.last()->m_thread);
            m_jobs.removeLast();
        }
    }
    for (QThread *t : reap) {
        t->wait();
        delete t;
    }
    job->m_thread = QThread::create([job, work] {
        {
            std::lock_guard g(job->m_lock);
            job->m_state = QStringLiteral("running");
            job->m_started = QDateTime::currentMSecsSinceEpoch();
        }
        job->changed(true);
        QString error;
        bool ok = false;
        try {
            ok = work(*job, &error);
        } catch (const std::exception &e) {
            error = QString::fromUtf8(e.what());
        }
        {
            std::lock_guard g(job->m_lock);
            job->m_state = job->m_cancel.load() && !ok ? QStringLiteral("cancelled") : ok ? QStringLiteral("done") : QStringLiteral("failed");
            job->m_error = ok ? QString() : (error.isEmpty() && job->m_cancel.load() ? QStringLiteral("cancelled") : error);
            job->m_finished = QDateTime::currentMSecsSinceEpoch();
        }
        qCInfo(lcDbJobs).noquote() << QStringLiteral("job %1 (%2) %3%4").arg(job->id, job->kind, job->state(),
                                                                             error.isEmpty() ? QString() : QStringLiteral(": ") + error);
        job->changed(true);
    });
    job->m_thread->setObjectName(QStringLiteral("job-") + kind);
    job->m_thread->start();
    return job->id;
}

std::shared_ptr<DbJob> DbJobs::job(const QString &id) const
{
    std::lock_guard g(m_lock);
    for (const auto &j : m_jobs)
        if (j->id == id)
            return j;
    return {};
}

QList<std::shared_ptr<DbJob>> DbJobs::all() const
{
    std::lock_guard g(m_lock);
    return m_jobs;
}

bool DbJobs::cancel(const QString &id)
{
    const auto j = job(id);
    if (!j || j->finished())
        return false;
    j->m_cancel = true;
    j->changed(true);
    return true;
}

bool DbJobs::wait(const QString &id, int timeoutMs)
{
    const auto j = job(id);
    if (!j || !j->m_thread)
        return false;
    return j->m_thread->wait(QDeadlineTimer(timeoutMs)) && j->finished();
}

void DbJobs::cancelAll()
{
    std::lock_guard g(m_lock);
    for (const auto &j : m_jobs)
        j->m_cancel = true;
}

} // namespace obc::db
