// Scripted end-to-end check of the Stage and the per-field key buttons
// against a live engine (`obc-editor --anim-selftest`). Like the property
// self-test it drives the UI's own paths in-process (key buttons, editor
// forms, the dopesheet's drag path, the playback controller; no synthetic
// input) and verifies every edit with an independent GET. Run it only on a
// scene you own (a Save-As copy): it edits the scene, and deletes what it
// created at the end. It also answers QUESTIONS.md M5-Q4 (does playback
// advance in OBC's own view?) and logs curve samples for M5-Q8.
#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>

namespace obc {

class ContainerPanel;
class EngineController;

namespace stage {
class StageController;
class StageDock;
} // namespace stage

class AnimSelfTest : public QObject
{
    Q_OBJECT
public:
    struct Panels {
        ContainerPanel *container = nullptr;
        stage::StageDock *stage = nullptr;
        stage::StageController *controller = nullptr;
        std::function<void(const QString &dockId)> showDock;
        std::function<void(const QString &name)> grab; // PNG of the Stage dock next to --screenshot
        std::function<quint64()> viewXid;              // the embedded engine view (for kwincap)
        QString shotBase;                              // --screenshot without ".png"
    };
    AnimSelfTest(EngineController *engine, Panels panels, QObject *parent = nullptr);

    void run(int holdMs, std::function<void(bool ok, const QString &summary)> done);

private:
    using Next = std::function<void()>;
    struct Step {
        QString name;
        std::function<void(Next)> run;
    };
    void runStep(int i);
    void waitIdle(Next next, int extraMs = 300);
    void check(bool ok, const QString &what);
    void info(const QString &what);
    void expect(const QString &what, const QString &location, std::function<bool(const QString &)> pred, Next next);
    void expectNum(const QString &what, const QString &location, double expected, Next next, double tol = 1e-3);
    int stackPos() const;
    QString stackLabel() const;
    void select(int handle, const QString &path, Next next, int tries = 0);
    void seek(double t, Next next);
    QString keyAt(const QString &channel, double localTime) const;
    void capture(const QString &name, std::function<void(const QString &path)> done);

    EngineController *m_engine;
    Panels m_p;
    QList<Step> m_steps;
    std::function<void(bool, const QString &)> m_done;
    QStringList m_failures;
    int m_checks = 0;

    QString m_scene;
    int m_rect = 0;
    QString m_dir;           // our director
    QString m_posChannel;    // Position channel in our director
    QString m_widthChannel;  // Rectangle width channel
    QString m_sceneDirector; // the scene's own director (vs2: "Director")
    double m_sceneDirectorTime = 0;
    int m_initialDirectors = 0;
    int m_initialChannels = 0;
    QStringList m_q4;        // Q4 findings for the summary
    QStringList m_q8;        // curve samples
    QStringList m_shots;
};

} // namespace obc
