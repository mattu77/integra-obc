// The editor's load-busy state while a scene is being loaded (ui/editor-m6.md §2.8).
#pragma once

#include <QObject>
#include <QString>
#include <QTimer>

namespace obc {

// One scene load at a time: begin() supersedes a running one. Progress is
// the engine's "INFORMATION Loading <TYPE> <name>" lines counted against the
// scene's asset references + 1 (the scene itself); maximum() is 0 (an
// indeterminate bar) while the total is unknown. Holds the wait cursor
// (QGuiApplication override cursor) exactly once while busy.
class SceneLoadBusy : public QObject
{
    Q_OBJECT
public:
    static constexpr int DefaultTimeoutMs = 120000;

    explicit SceneLoadBusy(QObject *parent = nullptr);
    ~SceneLoadBusy() override;

    void setTimeout(int ms) { m_timer.setInterval(ms); }
    int timeout() const { return m_timer.interval(); }

    bool isBusy() const { return m_busy; }
    int generation() const { return m_generation; }
    QString name() const { return m_name; }
    int value() const { return m_value; }
    int maximum() const { return m_maximum; }

    // Starts a load (superseding any running one); returns its generation.
    int begin(const QString &name);
    // What the hub knows about the scene: its name (empty = keep) and the
    // number of assets it uses (< 0 = unknown).
    void setDetails(int generation, const QString &name, int references);
    // An INFORMATION line from the engine (text after "INFORMATION").
    void information(const QString &text);
    // The scene is shown and its tree read: the load ends.
    void finish(int generation);
    // The load failed (or the engine went away): ends with `error`.
    void fail(int generation, const QString &error);
    // Ends whatever load runs (disconnect, shutdown).
    void failAny(const QString &error);

signals:
    void busyChanged(bool busy, const QString &name);
    void progressChanged(int value, int maximum);
    void failed(const QString &error);

private:
    void end(bool ok, const QString &error);

    QTimer m_timer;
    bool m_busy = false;
    int m_generation = 0;
    QString m_name;
    int m_value = 0;
    int m_maximum = 0;
};

} // namespace obc
