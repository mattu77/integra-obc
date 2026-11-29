#include "SceneLoadBusy.h"

#include <QCursor>
#include <QGuiApplication>

namespace obc {

SceneLoadBusy::SceneLoadBusy(QObject *parent)
    : QObject(parent)
{
    m_timer.setSingleShot(true);
    m_timer.setInterval(DefaultTimeoutMs);
    connect(&m_timer, &QTimer::timeout, this, [this] {
        // A crashed or hung engine never leaves the UI locked.
        end(false, tr("Loading %1 did not finish within %2 s").arg(m_name).arg(m_timer.interval() / 1000));
    });
}

SceneLoadBusy::~SceneLoadBusy()
{
    if (m_busy && qGuiApp)
        QGuiApplication::restoreOverrideCursor();
}

int SceneLoadBusy::begin(const QString &name)
{
    ++m_generation;
    m_name = name;
    m_value = 0;
    m_maximum = 0;
    m_timer.start();
    if (!m_busy) {
        m_busy = true;
        if (qGuiApp)
            QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    }
    emit busyChanged(true, m_name);
    emit progressChanged(m_value, m_maximum);
    return m_generation;
}

void SceneLoadBusy::setDetails(int generation, const QString &name, int references)
{
    if (!m_busy || generation != m_generation)
        return;
    if (!name.isEmpty() && name != m_name) {
        m_name = name;
        emit busyChanged(true, m_name);
    }
    if (references >= 0) {
        m_maximum = references + 1; // + the scene itself
        m_value = qMin(m_value, m_maximum - 1);
        emit progressChanged(m_value, m_maximum);
    }
}

void SceneLoadBusy::information(const QString &text)
{
    if (!m_busy || !text.startsWith(QLatin1String("Loading ")))
        return;
    ++m_value;
    if (m_maximum > 0)
        m_value = qMin(m_value, m_maximum - 1); // full only when the scene is shown
    emit progressChanged(m_value, m_maximum);
}

void SceneLoadBusy::finish(int generation)
{
    if (m_busy && generation == m_generation)
        end(true, {});
}

void SceneLoadBusy::fail(int generation, const QString &error)
{
    if (m_busy && generation == m_generation)
        end(false, error);
}

void SceneLoadBusy::failAny(const QString &error)
{
    if (m_busy)
        end(false, error);
}

void SceneLoadBusy::end(bool ok, const QString &error)
{
    m_timer.stop();
    m_busy = false;
    if (ok && m_maximum > 0) {
        m_value = m_maximum;
        emit progressChanged(m_value, m_maximum);
    }
    if (qGuiApp)
        QGuiApplication::restoreOverrideCursor();
    emit busyChanged(false, m_name);
    if (!ok)
        emit failed(error);
}

} // namespace obc
