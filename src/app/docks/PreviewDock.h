// "OBC Renderer Preview" (specs/native/view.md NV§7, split/view-transport.md
// SV§6.3): next to Viz.exe, the shown scene rendered by an OBC renderer next
// to the engine's own. A second EngineBackend on a private local obc-renderer
// (spawned on free ports, `--mode edit`, owned by the dock; not the engine
// indicator's) loads the same scene from the hub and receives a tee of every
// command the editor sends to the engine for that scene (handles translated;
// its replies are discarded); the dock's view is a surface of that renderer. After Save / Save As / Reload, or
// on a divergence, it reloads from the hub; every 2 s while the dock is
// visible it compares both trees and the selected container's
// transformation. It never writes anything to the engine.
#pragma once

#include "engine/CommandBackend.h"

#include <QHash>
#include <QPointer>
#include <QWidget>

#include <memory>

class QLabel;
class QPushButton;
class QTimer;
class QVBoxLayout;

namespace obc {

class EngineController;
class EngineBackend;

class PreviewDock : public QWidget
{
    Q_OBJECT
public:
    // The instance number of the private renderer (its log, config and view socket).
    static constexpr int RendererInstance = 90;

    PreviewDock(EngineController *engine, EngineBackend *viz, QWidget *parent = nullptr);
    ~PreviewDock() override;

    // The dock became visible / hidden (the shadow runs only while visible).
    void setActive(bool on);
    bool inSync() const { return m_inSync; }
    // Translates an engine command into the shadow's handles; empty when a
    // handle is unknown (the command is then not forwarded). For tests.
    QString translate(const QString &command) const;
    void mapHandle(const QString &engine, const QString &shadow) { m_toShadow.insert(engine, shadow); }
    // The second link (null until the dock was first shown) and its scene. For tests.
    EngineBackend *shadow() const { return m_shadow.get(); }
    QString shadowScene() const { return m_shadowScene; }
    QString statusText() const;

signals:
    void divergence(const QString &what); // logged under obc.preview

private:
    void ensureShadow();
    void resync();
    void onCommand(qint64 tee, const QString &command, bool expectsReply);
    void onReply(qint64 tee, const EngineReply &reply);
    void mapTrees();
    void checkDivergence();
    void setInSync(bool on, const QString &why = {});
    void showShadowScene();

    EngineController *m_engine;
    QPointer<EngineBackend> m_viz;
    std::unique_ptr<EngineBackend> m_shadow;
    QString m_shadowEditor; // the shadow's view editor ("EDITOR*n") once it exists
    QWidget *m_view = nullptr;
    QLabel *m_status = nullptr;
    QPushButton *m_resync = nullptr;
    QVBoxLayout *m_layout = nullptr;
    QTimer *m_check = nullptr;
    bool m_active = false;
    bool m_inSync = false;
    bool m_loading = false;
    QString m_engineScene;  // the editor's scene in the engine ("#S")
    QString m_shadowScene;  // the same scene in the shadow
    QHash<QString, QString> m_toShadow;          // engine handle → shadow handle
    QHash<qint64, QString> m_pendingShadowReply; // tee → the shadow's reply to the same command
    QHash<qint64, bool> m_awaitingShadow;        // tee → the shadow has not answered yet
    QHash<qint64, EngineReply> m_engineReplies;  // tee → engine reply waiting for the shadow's
};

} // namespace obc
