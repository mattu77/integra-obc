// Scripted end-to-end check of the Scene Tree against a live engine
// (`obc-editor --tree-selftest`). It drives the same SceneSession calls the
// UI uses and verifies every step from the engine's own TREE GET_EX.
// Run it only on a scene you own (a Save-As copy): it edits the scene.
#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>

namespace obc {

class EngineController;
class EngineHost;
namespace gh {
class AssetServerClient;
}

class TreeSelfTest : public QObject
{
    Q_OBJECT
public:
    // The view size in device pixels when there is no engine host (the native view).
    void setViewPixels(std::function<QSize()> f) { m_viewPixels = std::move(f); }
    TreeSelfTest(EngineController *engine, gh::AssetServerClient *gh, EngineHost *host, QObject *parent = nullptr);

    // imagePath: "/folder/name" of an image on the asset server (optional).
    // holdMs: pause before the clean-up (so the scene can be inspected with obcctl).
    void run(const QString &imagePath, int holdMs, std::function<void(bool ok, const QString &summary)> done);

private:
    using Next = std::function<void()>;
    struct Step {
        QString name;
        std::function<void(Next)> run;
    };
    void runStep(int i);
    void waitIdle(Next next, int extraMs = 350);
    void check(bool ok, const QString &what);
    int newHandle(const QList<int> &before) const;
    int findByName(const QString &name) const;

    EngineController *m_engine = nullptr;
    gh::AssetServerClient *m_gh = nullptr;
    std::function<QSize()> m_viewPixels;
    EngineHost *m_host = nullptr;
    QList<Step> m_steps;
    std::function<void(bool, const QString &)> m_done;
    QStringList m_failures;
    int m_checks = 0;

    // State shared by the steps.
    QList<int> m_before;
    int m_baseline = 0;
    int m_a = 0, m_child = 0, m_b = 0, m_imageContainer = 0, m_extra = 0, m_undoExtra = 0;
    QString m_imageUuid, m_imageName;
};

} // namespace obc
