// Scripted end-to-end check of the property editors against a live engine
// (`obc-editor --prop-selftest`). It drives the same panel / form / model
// paths the UI uses (in-process; no synthetic input) on test containers it
// creates in the opened scene, and verifies every edit with an independent
// GET. Run it only on a scene you own (a Save-As copy): it edits the scene.
#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>

namespace obc {

class CameraPanel;
class ContainerPanel;
class EngineController;
class LightPanel;
class ScenePanel;
namespace gh {
class AssetServerClient;
}

class PropSelfTest : public QObject
{
    Q_OBJECT
public:
    struct Panels {
        ContainerPanel *container = nullptr;
        CameraPanel *camera = nullptr;
        LightPanel *light = nullptr;
        ScenePanel *scene = nullptr;
        std::function<void(const QString &dockId)> showDock; // raise a property tab
        std::function<void(const QString &path)> openAssetFolder; // the Asset View's folder
        std::function<QString()> selectedAsset;                   // uuid of its one selected file, else ""
        std::function<void(const QString &name)> grab;       // save a PNG of the property dock
    };
    PropSelfTest(EngineController *engine, gh::AssetServerClient *gh, Panels panels, QObject *parent = nullptr);

    void run(const QString &imagePath, int holdMs, std::function<void(bool ok, const QString &summary)> done);

private:
    using Next = std::function<void()>;
    struct Step {
        QString name;
        std::function<void(Next)> run;
    };
    void runStep(int i);
    void waitIdle(Next next, int extraMs = 300);
    // Double-clicks the slot's box with the Asset View in another folder: the test image gets selected there.
    void checkReveal(QWidget *slot, const QString &what, Next next);
    void waitPage(const QString &path, Next next, int tries = 0);
    void check(bool ok, const QString &what);
    void skip(const QString &what, const QString &why);
    // GET `location` and check the payload with `pred`.
    void expect(const QString &what, const QString &location, std::function<bool(const QString &)> pred, Next next);
    void expectEq(const QString &what, const QString &location, const QString &expected, Next next);
    void expectNum(const QString &what, const QString &location, double expected, Next next);
    int stackPos() const;
    QString stackLabel() const;
    int newHandle(const QList<int> &before) const;
    void makeContainer(const QString &name, const QStringList &adds, std::function<void(int)> then);
    void select(int handle, const QString &path, Next next);

    EngineController *m_engine;
    gh::AssetServerClient *m_gh;
    Panels m_p;
    QList<Step> m_steps;
    std::function<void(bool, const QString &)> m_done;
    QStringList m_failures;
    QStringList m_skipped;
    int m_checks = 0;

    QString m_scene;
    int m_rect = 0, m_screen = 0, m_pbr = 0, m_invisible = 0, m_classic = 0, m_light = 0, m_text = 0, m_ctext = 0, m_line = 0;
    QList<int> m_created;
    QString m_imageUuid;
    int m_stackBefore = 0;
};

// The scene editor looks through the current camera after a load
// (engine-command-link.md "Scene editor view setup"): `EDITED_OBJECTS GET`
// answers with the camera's object handle (`{#8924}`), not its location, so
// the check accepts a location naming CAMERA or a single handle whose
// OBJECT_TYPE is Rendercamera (P§7). If OBJECT_TYPE cannot be read, a handle
// that is not a container of the tree is tolerated (QUESTIONS.md M4-I1).
void checkEditedObjectsIsCamera(EngineController *engine, QObject *context,
                                std::function<void(bool ok, const QString &detail)> done);

} // namespace obc
