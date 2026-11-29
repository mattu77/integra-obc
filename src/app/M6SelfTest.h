// Scripted end-to-end check of the M6 flows against a live engine
// (`obc-editor --m6-selftest`, ui/editor-m6.md §0). Like the other self-tests
// it drives the editor's own paths in-process (no synthetic input) and checks
// each step with an independent read. Run it only on a Save-As copy of your
// own: it edits and saves that scene, creates scratch assets under
// `restrictRoot`, exports an archive into `scratchDir` and imports only that
// archive back (refusing unless every item lies under `restrictRoot`). It
// never sends a CONFIGURATION SET.
#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>

namespace obc {

class EngineController;
class HistoryDock;
class MediaAssetsPanel;
class ScenePanel;
class SceneOverviewDock;
class ScriptEditorDock;
class SubscenePage;

namespace gh {
class AssetServerClient;
}

class M6SelfTest : public QObject
{
    Q_OBJECT
public:
    struct Panels {
        HistoryDock *history = nullptr;
        ScriptEditorDock *script = nullptr;
        SubscenePage *subscene = nullptr;
        SceneOverviewDock *overview = nullptr;
        MediaAssetsPanel *media = nullptr; // the Media dock (live-inputs.md LI§5)
        ScenePanel *scene = nullptr;       // the Scene tab (Global Media Assets, Global Settings zones)
        // Opens the selected container's script tab in the left column.
        std::function<void()> openScriptTab;
        // The parameter names on that tab; `found` false when it is not shown.
        std::function<QStringList(bool *found)> scriptTabParams;
        std::function<void(const QString &dockId)> showDock;
        std::function<void(const QString &dockId, const QString &name)> grab; // PNG of a dock next to --screenshot
        QString scratchDir;   // archive exports and import sources (local)
        QString restrictRoot; // "/vizartist-qt-test"
    };
    M6SelfTest(EngineController *engine, gh::AssetServerClient *client, Panels panels, QObject *parent = nullptr);

    void run(int holdMs, std::function<void(bool ok, const QString &summary)> done);

private:
    using Next = std::function<void()>;
    struct Step {
        QString name;
        std::function<void(Next)> run;
    };
    void runStep(int i);
    void waitIdle(Next next, int extraMs = 250);
    void waitFor(const QString &what, std::function<bool()> pred, Next next, int timeoutMs = 8000);
    void check(bool ok, const QString &what);
    void info(const QString &what);
    void skip(const QString &what);
    void get(const QString &command, std::function<void(bool ok, const QString &payload)> cb);
    int rowByName(const QString &name) const;
    // A scratch scene asset (never shown): NEW, one container, SAVE_AS, CLOSE.
    void makeSceneAsset(const QString &path, const QString &containerName, std::function<void(const QString &uuid)> done);

    EngineController *m_engine;
    gh::AssetServerClient *m_gh;
    Panels m_p;
    QList<Step> m_steps;
    std::function<void(bool, const QString &)> m_done;
    QStringList m_failures;
    QStringList m_results; // "PASS|FAIL check"
    int m_checks = 0;
    bool m_abort = false;
    QString m_stamp;

    QString m_scene;      // the Save-As copy (S)
    QString m_newScene;   // the scratch scene for the cross-scene paste (N)
    int m_a = 0;          // container A in S
    int m_host = 0;       // subscene host in S
    int m_scripted = 0;   // container with a script in S
    int m_baseStack = 0;
    QString m_subUuid;
    QString m_subPath;
    QString m_archUuid;
    QString m_archPath;
    QString m_archiveFile;
    QString m_imgName, m_geoName, m_importDir;
};

} // namespace obc
