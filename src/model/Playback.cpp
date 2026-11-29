#include "Playback.h"

#include "AnimTime.h"
#include "StageData.h"
#include "engine/CommandBackend.h"

#include <memory>

namespace obc::anim {

PlaybackController::PlaybackController(CommandBackend *link, QObject *parent)
    : QObject(parent)
    , m_link(link)
{
    m_fast.setInterval(50);
    connect(&m_fast, &QTimer::timeout, this, &PlaybackController::tick);
    m_idle.setInterval(500);
    connect(&m_idle, &QTimer::timeout, this, [this] {
        if (m_state == State::Idle)
            tick();
    });
    m_scrub.setSingleShot(true);
    connect(&m_scrub, &QTimer::timeout, this, &PlaybackController::sendSeek);
    m_lastSeek.start();
}

void PlaybackController::setDirectors(const QStringList &directors)
{
    m_directors = directors;
}

void PlaybackController::reset()
{
    ++m_gen;
    m_fast.stop();
    m_scrub.stop();
    m_outstanding = 0;
    m_seekPending = false;
    m_directors.clear();
    setState(State::Idle);
}

void PlaybackController::setState(State s)
{
    if (s == m_state)
        return;
    m_state = s;
    if (s == State::Playing)
        m_fast.start();
    else
        m_fast.stop();
    emit stateChanged(s);
}

void PlaybackController::play(bool reverse, bool ignoreStops)
{
    if (!m_link || m_directors.isEmpty())
        return;
    QString verb = ignoreStops ? QStringLiteral(" START_NOSTOP") : QStringLiteral(" START");
    if (reverse)
        verb += QStringLiteral(" REVERSE");
    for (const QString &d : std::as_const(m_directors))
        m_link->send(d + verb);
    setState(State::Playing);
}

void PlaybackController::stop()
{
    if (!m_link)
        return;
    for (const QString &d : std::as_const(m_directors))
        m_link->send(d + QStringLiteral(" STOP"));
    // One status batch reports the final times; the poll ends on STOP.
    if (m_state == State::Playing)
        tick();
    else
        setState(State::Idle);
}

void PlaybackController::continuePlay(bool reverse)
{
    if (!m_link || m_directors.isEmpty())
        return;
    for (const QString &d : std::as_const(m_directors))
        m_link->send(d + (reverse ? QStringLiteral(" CONTINUE REVERSE") : QStringLiteral(" CONTINUE")));
    setState(State::Playing);
}

void PlaybackController::setIdlePolling(bool on)
{
    if (on && !m_idle.isActive())
        m_idle.start();
    else if (!on)
        m_idle.stop();
}

void PlaybackController::tick()
{
    if (!m_link || m_directors.isEmpty()) {
        setState(State::Idle);
        return;
    }
    if (m_outstanding > 0) {
        ++m_skipped; // the previous batch is still out (A§6.4)
        return;
    }
    ++m_batches;
    const int gen = m_gen;
    auto anyRunning = std::make_shared<bool>(false);
    const QStringList dirs = m_directors;
    m_outstanding = int(dirs.size());
    for (const QString &d : dirs) {
        m_link->send(d + QStringLiteral("*STATUS GET"), this, [this, gen, d, anyRunning](const EngineReply &r) {
            if (gen != m_gen)
                return;
            if (const auto s = r.ok() ? parseStatus(r.payload) : std::nullopt) {
                *anyRunning = *anyRunning || s->running;
                emit status(d, s->running, s->time);
            }
            if (--m_outstanding > 0)
                return;
            if (m_state == State::Playing && !*anyRunning)
                setState(State::Idle);
            else if (m_state == State::Idle && *anyRunning)
                setState(State::Playing); // started elsewhere
        });
    }
}

void PlaybackController::seek(double stageTime, bool scrub, const QStringList &only)
{
    m_seekTime = stageTime;
    m_seekOnly = only;
    m_seekPending = true;
    if (!scrub || m_lastSeek.elapsed() >= 33) {
        m_scrub.stop();
        sendSeek();
        return;
    }
    if (!m_scrub.isActive())
        m_scrub.start(int(std::max<qint64>(1, 33 - m_lastSeek.elapsed())));
}

void PlaybackController::sendSeek()
{
    if (!m_seekPending || !m_link)
        return;
    m_seekPending = false;
    m_lastSeek.restart();
    const QStringList dirs = m_seekOnly.isEmpty() ? m_directors : m_seekOnly;
    const QString t = wireTime(std::max(0.0, m_seekTime));
    for (const QString &d : dirs) {
        m_link->send(d + QStringLiteral(" SHOW ") + t); // with an id (A§6.5)
        emit seeked(d, m_seekTime);
    }
}

} // namespace obc::anim
