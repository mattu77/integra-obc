#include "StageController.h"

#include <algorithm>

#include "EngineController.h"
#include "model/Playback.h"
#include "model/StageSession.h"

#include <memory>

namespace obc::stage {

using namespace obc::anim;

StageController::StageController(EngineController *engine, StageSession *session, PlaybackController *playback,
                                 QObject *parent)
    : QObject(parent)
    , m_engine(engine)
    , m_session(session)
    , m_playback(playback)
{
    connect(m_playback, &PlaybackController::status, this, [this](const QString &d, bool, double t) {
        if (std::abs(t - m_session->directorTime(d)) > 1e-9) {
            m_session->setDirectorTime(d, t);
            emit timeMoved();
        }
    });
    connect(m_playback, &PlaybackController::seeked, this, [this](const QString &d, double t) {
        m_session->setDirectorTime(d, t);
        emit timeMoved();
    });
    connect(m_session, &StageSession::activeDirectorChanged, this, [this] { applyPlaybackDirectors(); });
    connect(m_session, &StageSession::refreshed, this, [this] {
        // Drop directors that are gone.
        QStringList kept;
        for (const QString &d : std::as_const(m_selected))
            if (m_session->model().director(d))
                kept << d;
        if (kept != m_selected)
            m_selected = kept;
        if (m_session->model().isEmpty()) {
            m_userPicked = false;
            m_armed.clear();
        }
        applyPlaybackDirectors();
        loadSelection();
    });
}

// The selection stored with the scene (A§3.4 [I]), once per scene. The original keeps it in its
// own way, so this needs the renderer.
void StageController::loadSelection()
{
    if (!m_engine || m_session->model().isEmpty() || !m_engine->backend()->capabilities().hasToken(QStringLiteral("director-selection")))
        return;
    const QString scene = m_engine->sceneHandle();
    if (scene.isEmpty() || scene == m_selectionScene)
        return;
    m_selectionScene = scene;
    m_engine->backend()->send(scene + QStringLiteral("*STAGE*OBC_SELECTED_DIRECTORS GET"), this, [this, scene](const EngineReply &r) {
        if (!r.ok() || !m_engine || m_engine->sceneHandle() != scene)
            return;
        QStringList stored;
        for (const QString &d : r.payload.split(u' ', Qt::SkipEmptyParts))
            if (m_session->model().director(d))
                stored << d;
        if (stored.isEmpty())
            return;
        const QStringList top = m_session->model().topLevelDirectors();
        const bool all = top.size() > 1 && std::all_of(top.cbegin(), top.cend(), [&](const QString &d) { return stored.contains(d); });
        m_all = all;
        m_selected = all ? QStringList() : stored;
        applyPlaybackDirectors();
    });
}

void StageController::storeSelection()
{
    if (m_engine && !m_engine->sceneHandle().isEmpty() && m_engine->backend()->capabilities().hasToken(QStringLiteral("director-selection")))
        m_engine->backend()->post(m_engine->sceneHandle() + QStringLiteral("*STAGE*OBC_SELECTED_DIRECTORS SET ") + selectedDirectors().join(u' '));
}

QStringList StageController::selectedDirectors() const
{
    if (m_all)
        return m_session->model().topLevelDirectors();
    if (!m_selected.isEmpty())
        return m_selected;
    const QString a = m_session->activeDirector();
    return a.isEmpty() ? QStringList() : QStringList{a};
}

void StageController::setSelectedDirectors(const QStringList &directors)
{
    if (m_lock)
        return;
    m_all = false;
    m_selected = directors;
    applyPlaybackDirectors();
    storeSelection();
}

void StageController::setLockSelection(bool on)
{
    // What the buttons act on now stays, also when it was only the active director.
    if (on && !m_all)
        m_selected = selectedDirectors();
    m_lock = on;
    emit directorsChanged();
}

void StageController::selectDirector(const QString &director)
{
    if (!director.isEmpty())
        setSelectedDirectors({director});
}

void StageController::selectAllDirectors()
{
    if (m_lock)
        return;
    m_all = true;
    m_selected.clear();
    applyPlaybackDirectors();
    storeSelection();
}

QString StageController::selectionLabel() const
{
    if (m_all)
        return tr("All");
    const QStringList s = selectedDirectors();
    if (s.size() > 1)
        return tr("User Defined");
    if (s.isEmpty())
        return tr("(none)");
    const Director *d = m_session->model().director(s.first());
    return d ? d->name : s.first();
}

void StageController::applyPlaybackDirectors()
{
    m_playback->setDirectors(selectedDirectors());
    emit directorsChanged();
}

void StageController::userPickedDirector(const QString &director)
{
    if (director.isEmpty())
        return;
    m_userPicked = true;
    m_session->setActiveDirector(director);
}

void StageController::containerSelectionChanged(const QList<int> &handles)
{
    m_containers = handles;
    if (handles.isEmpty())
        return;
    const QString c = QStringLiteral("#%1").arg(handles.first());
    QStringList holding;
    for (const QString &ch : m_session->model().channelHandles())
        if (const Channel *cc = m_session->model().channel(ch); cc && cc->actorHandle == c && !holding.contains(cc->director))
            holding << cc->director;
    if (holding.isEmpty())
        return;
    // §2.4: without a clicked stage row the active director follows the container.
    if (!m_userPicked && !holding.contains(m_session->activeDirector()))
        m_session->setActiveDirector(holding.first());
    // §6 item 3: Lock Selection off → the directors that hold its channels.
    if (!m_lock && !m_all)
        setSelectedDirectors(holding);
}

bool StageController::canPlay() const
{
    // The engine plays only a scene shown in an editor (A§6.3); the native clock needs no view (NC§1.4 X4).
    return m_engine && (m_engine->hasEditor() || m_engine->backend()->capabilities().rendersWithoutView)
           && !m_engine->sceneHandle().isEmpty() && !selectedDirectors().isEmpty();
}

void StageController::play()
{
    if (!canPlay()) {
        emit message(tr("Playback needs the scene in the Scene Editor and a director"));
        return;
    }
    applyPlaybackDirectors();
    m_playback->play(m_reverse);
}

void StageController::playActiveOnly()
{
    const QString a = m_session->activeDirector();
    if (a.isEmpty() || !canPlay())
        return;
    m_playback->setDirectors({a});
    m_playback->play(m_reverse);
}

void StageController::stop()
{
    applyPlaybackDirectors();
    m_playback->stop();
}

void StageController::stopActiveOnly()
{
    const QString a = m_session->activeDirector();
    if (a.isEmpty())
        return;
    m_playback->setDirectors({a});
    m_playback->stop();
}

void StageController::continuePlay()
{
    if (!canPlay())
        return;
    applyPlaybackDirectors();
    m_playback->continuePlay(m_reverse);
}

void StageController::toStart()
{
    for (const QString &d : selectedDirectors())
        m_playback->seek(0, false, {d}); // A§6.1: #d SHOW 0
}

void StageController::toEnd()
{
    // #d SHOW <OUTER_END_TIME>; for an infinite director the end of its keys (A§6.1).
    for (const QString &d : selectedDirectors())
        m_playback->seek(m_session->model().directorEnd(d), false, {d});
}

void StageController::seekActive(double stageTime, bool scrub)
{
    const QString a = m_session->activeDirector();
    if (a.isEmpty())
        return;
    m_playback->seek(std::max(0.0, stageTime), scrub, {a});
}

void StageController::seekSelected(double stageTime, bool scrub)
{
    const QStringList dirs = selectedDirectors();
    if (dirs.isEmpty())
        return;
    m_playback->seek(std::max(0.0, stageTime), scrub, dirs);
}

double StageController::markerTime() const
{
    // Scrubbing moves the selected directors: the marker follows them (ui §6.2).
    const QStringList dirs = selectedDirectors();
    if (dirs.isEmpty() || dirs.contains(m_session->activeDirector()))
        return m_session->activeTime();
    return m_session->directorTime(dirs.first());
}

void StageController::stepFields(int fields)
{
    const FieldRate &r = m_session->rate();
    seekSelected(snapToField(markerTime(), r) + fromFields(fields, r));
}

void StageController::jump(int dir)
{
    stepFields(dir * m_jumpFields);
}

QList<double> StageController::containerKeyTimes() const
{
    QList<double> out;
    const QString a = m_session->activeDirector();
    const StageModel &m = m_session->model();
    QStringList actors;
    for (int h : m_containers)
        actors << QStringLiteral("#%1").arg(h);
    for (const QString &ch : m.channelsOf(a)) {
        const Channel *c = m.channel(ch);
        if (!c || (!actors.isEmpty() && !actors.contains(c->actorHandle)))
            continue;
        const double off = m.totalOffset(a) + m.actorOffset(c->actorHandle);
        for (const Key &k : c->keys)
            out << k.data.time + off;
    }
    return out;
}

void StageController::prevKey()
{
    const double now = markerTime(), half = m_session->rate().halfField();
    double best = -1;
    for (double t : containerKeyTimes())
        if (t < now - half && t > best)
            best = t;
    if (best >= 0)
        seekActive(best);
}

void StageController::nextKey()
{
    const double now = markerTime(), half = m_session->rate().halfField();
    double best = 1e300;
    for (double t : containerKeyTimes())
        if (t > now + half && t < best)
            best = t;
    if (best < 1e299)
        seekActive(best);
}

void StageController::setUnit(TimeUnit u)
{
    if (u == m_unit)
        return;
    m_unit = u;
    emit unitChanged(u);
}

void StageController::createKeyframe()
{
    if (!m_engine || m_engine->sceneHandle().isEmpty())
        return;
    const QList<int> sel = m_engine->session()->selection();
    if (sel.isEmpty()) {
        emit message(tr("Select a container to set a key."));
        return;
    }
    const int c = sel.first();
    const QString actor = QStringLiteral("#%1").arg(c);
    const bool first = !m_armed.contains(c);
    m_armed.insert(c);
    // What the container has now, to report what got keyed.
    auto before = std::make_shared<QHash<QString, int>>();
    for (const QString &ch : m_session->model().channelHandles())
        if (const Channel *cc = m_session->model().channel(ch); cc && cc->actorHandle == actor)
            before->insert(cc->director + u'|' + cc->name, int(cc->keys.size()));
    const double at = markerTime();
    m_session->stageSetKey(m_advance ? m_jumpFields : 0);
    auto conn = std::make_shared<QMetaObject::Connection>();
    *conn = connect(m_session, &StageSession::refreshed, this, [this, conn, before, actor, first, at] {
        if (m_session->busy() || m_session->isRefreshing())
            return;
        QObject::disconnect(*conn);
        QStringList keyed;
        for (const QString &ch : m_session->model().channelHandles()) {
            const Channel *cc = m_session->model().channel(ch);
            if (!cc || cc->actorHandle != actor)
                continue;
            const QString k = cc->director + u'|' + cc->name;
            if (!before->contains(k) || before->value(k) != cc->keys.size())
                keyed << cc->name;
        }
        if (!keyed.isEmpty())
            emit message(tr("%1 keyed at %2 s").arg(keyed.join(QStringLiteral(", ")), QString::number(at, 'f', 2)));
        else if (first)
            emit message(tr("Key reference stored. Change properties and press Set Key again."));
        else
            emit message(tr("Nothing changed since the last Set Key."));
    });
}

} // namespace obc::stage
