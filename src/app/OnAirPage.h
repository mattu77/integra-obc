// The editor's On Air panel over the wire (specs/output/onair-mode.md OA§2.3,
// specs/native/split/lifecycle.md SL§7.3): a full-window page that replaces the
// workspace while obc-renderer is on air. Everything on it comes from commands
// to the renderer (the program monitor from the view channel, SV§6.2): the header
// and Performance from `MAIN*ONAIR*STATISTICS GET` (1 s), On Air Information from
// `MAIN*ONAIR GET_INFO` / `GET_PEER_INFO` / `MAIN*OBC_CLIENTS GET`, the outputs from
// `MAIN*OBC_OUTPUTS`, the directors from `RENDERER*<layer>*STAGE GET DIRECTOR_TREE`
// and `#d GET_STATUS` (5 Hz while the panel is shown). The page never polls while
// it is not active.
#pragma once

#include <QHash>
#include <QPointer>
#include <QStringList>
#include <QVariantMap>
#include <QWidget>

class QAction;
class QComboBox;
class QLabel;
class QListWidget;
class QPlainTextEdit;
class QSplitter;
class QStackedWidget;
class QTableWidget;
class QTabWidget;
class QTimer;
class QToolButton;
class QVBoxLayout;

namespace obc {

class EngineBackend;
struct EngineReply;

namespace viewclient {
class SurfaceView;
}

class OnAirTimeline;

class OnAirPage : public QWidget
{
    Q_OBJECT
public:
    explicit OnAirPage(EngineBackend *engine, QWidget *parent = nullptr);
    ~OnAirPage() override;

    // Starts / stops the polling and the program monitor surface.
    void activate();
    void deactivate();
    bool isActive() const { return m_active; }

    // Self-test / SA21: which sources answered at least once since activate().
    struct Seen {
        bool statistics = false, info = false, clients = false, outputs = false, directors = false, format = false;
        quint64 monitorFrames = 0;
    };
    Seen seen() const;
    QString headerText() const;
    // The panels by name ("directors", "info", "outputs", "performance"): shown / hidden.
    void showPanel(const QString &name, bool on);
    // The animation buttons (tests): "back", "play", "stop", "continue".
    void animation(const QString &what);
    // The program monitor's picture: "none", "fill", "key", "both"; the fill shaped or unshaped.
    void setPreview(const QString &what, bool unshaped);
    // The page's layout (OA§2.6): the shown panels, the splitter, the monitor's picture. It is
    // kept in the settings as the current layout, and a copy with each user workspace.
    QVariantMap layoutState() const;
    void applyLayoutState(const QVariantMap &state); // a missing key: its default
    static QVariantMap storedLayout();               // the current layout as the settings have it
    static void storeLayout(const QVariantMap &state);
    // Statistics as last read (key=value).
    QHash<QString, QString> statistics() const { return m_stats; }

signals:
    // Esc / Ctrl+Q / the Workspace button: go back to the workspace (OA§2.5).
    void leaveRequested();
    // Alt+C on the page: the renderer console (SC§4).
    void showCommandsRequested();

protected:
    void keyPressEvent(QKeyEvent *e) override;

private:
    void build();
    QWidget *buildDirectors();
    QWidget *buildInfo();
    QWidget *buildOutputs();
    QWidget *buildPerformance();
    void pollStatistics();
    void pollInfo();
    void pollClients();
    void pollOutputs();
    void pollDirectors();
    void pollDirectorStatus();
    void onStatistics(const EngineReply &r);
    void outputsChanged(const QString &payload);
    void setOverlay(bool on);
    void sendToWindows(const QString &assignment);
    void editOutput();
    void addOutput();
    void removeOutput();
    void toggleOutput();
    QStringList selectedDirectors() const;
    void updatePanelsVisibility();
    void applyPreview();
    void sendPreviewMode();
    void closeMonitor();
    void layoutChanged();

    EngineBackend *m_engine = nullptr;
    bool m_active = false;
    Seen m_seen;
    QHash<QString, QString> m_stats;
    QString m_version;
    // Header.
    QLabel *m_format = nullptr;
    QLabel *m_clock = nullptr;
    QLabel *m_product = nullptr;
    QLabel *m_badge = nullptr;
    // Toolbar.
    QToolButton *m_directorsButton = nullptr;
    QToolButton *m_infoButton = nullptr;
    QToolButton *m_outputsButton = nullptr;
    QToolButton *m_performanceButton = nullptr;
    QAction *m_overlayPerformance = nullptr;
    QComboBox *m_preview = nullptr;
    QComboBox *m_fillMode = nullptr;
    // Body.
    QSplitter *m_split = nullptr;
    bool m_applyingLayout = false;
    QList<int> m_splitSizes{420, 1100};
    QWidget *m_side = nullptr;
    QWidget *m_directorsPanel = nullptr;
    QWidget *m_infoPanel = nullptr;
    QWidget *m_outputsPanel = nullptr;
    QWidget *m_performancePanel = nullptr;
    QVBoxLayout *m_monitorLayout = nullptr;
    QWidget *m_monitorHolder = nullptr;
    class MonitorFrame *m_monitorFrame = nullptr; // keeps the monitor at the output's size and aspect
    QLabel *m_monitorNote = nullptr;
    QPointer<viewclient::SurfaceView> m_monitor;
    // Directors.
    QListWidget *m_layerLists[3] = {nullptr, nullptr, nullptr};
    QLabel *m_layerScenes[3] = {nullptr, nullptr, nullptr};
    // Info.
    QTabWidget *m_infoTabs = nullptr;
    QPlainTextEdit *m_infoText = nullptr;
    QTableWidget *m_clients = nullptr;
    QLabel *m_counters = nullptr;
    QComboBox *m_infoInterval = nullptr;
    QLabel *m_infoStatus = nullptr;
    // Outputs.
    QTableWidget *m_outputs = nullptr;
    QPlainTextEdit *m_outputDetail = nullptr;
    QStringList m_windowOutputs; // ids of the window outputs (the Overlays menu)
    // Performance.
    QLabel *m_perfHeader = nullptr;
    QTableWidget *m_perfTable = nullptr;
    OnAirTimeline *m_timeline = nullptr;
    qint64 m_lastDropped = -1;
    // Timers.
    QTimer *m_statsTimer = nullptr;
    QTimer *m_infoTimer = nullptr;
    QTimer *m_outputsTimer = nullptr;
    QTimer *m_directorTimer = nullptr;
};

} // namespace obc
