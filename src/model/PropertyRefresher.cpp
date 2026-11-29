#include "PropertyRefresher.h"

#include "PropertyEditors.h"
#include "engine/CommandBackend.h"

namespace obc::props {

PropertyRefresher::PropertyRefresher(CommandBackend *link, QObject *parent)
    : QObject(parent)
    , m_link(link)
{
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(50);
    connect(&m_debounce, &QTimer::timeout, this, [this] { emit refreshRequested(false); });
    m_poll.setInterval(500);
    connect(&m_poll, &QTimer::timeout, this, [this] {
        if (!m_canPoll || m_canPoll())
            emit refreshRequested(true);
    });
    if (link)
        connect(link, &CommandBackend::engineCommand, this, &PropertyRefresher::handleEngineCommand);
}

void PropertyRefresher::setWatched(const QStringList &containers, const QStringList &objects)
{
    m_containers = containers;
    m_objects = objects;
}

void PropertyRefresher::setPolling(bool on)
{
    if (on && !m_poll.isActive())
        m_poll.start();
    else if (!on)
        m_poll.stop();
}

void PropertyRefresher::schedule()
{
    if (!m_debounce.isActive())
        m_debounce.start();
}

void PropertyRefresher::notifyUndoRedo(const QString &replyPayload)
{
    QStringList watched = m_objects + m_containers;
    if (touchesAny(undoReplyLocations(replyPayload), watched))
        schedule();
}

void PropertyRefresher::handleEngineCommand(const QString &text)
{
    if (m_containers.isEmpty() && m_objects.isEmpty() && !m_anyMaterialIcon)
        return;
    const RefreshTrigger t = parseRefreshTrigger(text);
    switch (t.kind) {
    case RefreshTrigger::Kind::None:
        return;
    case RefreshTrigger::Kind::UndoRedoUpdate:
        schedule();
        return;
    case RefreshTrigger::Kind::IconChanged:
        if (m_anyMaterialIcon && t.location.isEmpty()) {
            schedule();
            return;
        }
        if (touchesAny({t.location}, m_objects + m_containers) || m_objects.contains(t.object))
            schedule();
        return;
    case RefreshTrigger::Kind::ContainerTransformation:
    case RefreshTrigger::Kind::ContainerRebuilt:
        if (m_containers.contains(t.location))
            schedule();
        return;
    case RefreshTrigger::Kind::AnimatorTick:
        if (!m_lastTick.isValid() || m_lastTick.elapsed() >= 100) {
            m_lastTick.restart();
            if (!m_canPoll || m_canPoll())
                emit refreshRequested(true);
        }
        return;
    }
}

} // namespace obc::props
