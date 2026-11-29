#include "ViewFeed.h"

#include <QHash>
#include <QMutexLocker>

namespace obc::native {

std::shared_ptr<const codec::Element> SceneSource::rootElement() const
{
    if (root || !assemble)
        return root;
    QMutexLocker lock(&lazy->mutex);
    if (!lazy->root)
        lazy->root = std::make_shared<const codec::Element>(assemble());
    return lazy->root;
}


void ViewFeed::push(ViewDelta delta)
{
    QMutexLocker lock(&m_mutex);
    m_open.append(std::move(delta));
}

quint64 ViewFeed::lastCommitted()
{
    QMutexLocker lock(&m_mutex);
    return m_lastCommitted;
}

quint64 ViewFeed::commit(qint64 nowNs)
{
    std::function<void()> wake;
    quint64 n = 0;
    {
        QMutexLocker lock(&m_mutex);
        if (m_open.isEmpty())
            return m_lastCommitted;
        m_committed += std::move(m_open);
        m_open.clear();
        ++m_lastCommitted;
        if (nowNs > 0) {
            m_commitTimes.append({m_lastCommitted, nowNs});
            if (m_commitTimes.size() > 4096)
                m_commitTimes.remove(0, m_commitTimes.size() - 4096);
        }
        n = m_lastCommitted;
        wake = m_wakeUp;
    }
    if (wake)
        wake();
    return n;
}

void ViewFeed::setWakeUp(std::function<void()> wakeUp)
{
    QMutexLocker lock(&m_mutex);
    m_wakeUp = std::move(wakeUp);
}

bool ViewFeed::hasPending()
{
    QMutexLocker lock(&m_mutex);
    return !m_committed.isEmpty();
}

QList<ViewDelta> ViewFeed::take(quint64 *lastTransaction)
{
    QList<ViewDelta> all;
    {
        QMutexLocker lock(&m_mutex);
        all.swap(m_committed);
        if (lastTransaction)
            *lastTransaction = m_lastCommitted;
    }
    if (all.size() < 2)
        return all;
    // Collapse per (kind, scene, object): the last delta wins, at the place of
    // the first. A structure delta drops the scene's earlier object deltas
    // (the rebuild contains them).
    QList<ViewDelta> out;
    out.reserve(all.size());
    QHash<QString, qsizetype> last;
    auto keyOf = [](const ViewDelta &d) {
        return QStringLiteral("%1:%2:%3:%4").arg(int(d.kind)).arg(d.scene).arg(d.container).arg(d.index);
    };
    for (ViewDelta &d : all) {
        if (d.kind == ViewDelta::Structure) {
            QList<ViewDelta> kept;
            kept.reserve(out.size() + 1);
            for (ViewDelta &o : out)
                if (o.scene != d.scene || o.kind == ViewDelta::View || o.kind == ViewDelta::Clocks)
                    kept.append(std::move(o));
            out.swap(kept);
            last.clear();
            for (qsizetype i = 0; i < out.size(); ++i)
                last.insert(keyOf(out[i]), i);
        }
        if (d.kind == ViewDelta::Values) {
            // Not collapsed; later container deltas of the scene go after it.
            for (auto it = last.begin(); it != last.end();)
                it = out[*it].scene == d.scene && out[*it].kind == ViewDelta::Container ? last.erase(it) : std::next(it);
            out.append(std::move(d));
            continue;
        }
        const QString k = keyOf(d);
        if (auto it = last.find(k); it != last.end()) {
            out[*it] = std::move(d);
            continue;
        }
        last.insert(k, out.size());
        out.append(std::move(d));
    }
    return out;
}

void ViewFeed::presented(quint64 transaction, qint64 nowNs)
{
    QMutexLocker lock(&m_mutex);
    if (transaction <= m_lastPresented)
        return;
    m_lastPresented = transaction;
    while (!m_commitTimes.isEmpty() && m_commitTimes.first().first <= transaction) {
        m_latencies.append(nowNs - m_commitTimes.first().second);
        m_commitTimes.removeFirst();
    }
}

QList<qint64> ViewFeed::takeLatencies()
{
    QMutexLocker lock(&m_mutex);
    QList<qint64> l;
    l.swap(m_latencies);
    return l;
}

} // namespace obc::native
