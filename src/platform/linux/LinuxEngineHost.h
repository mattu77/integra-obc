// Linux render host: the engine runs under Wine, so the view window is a Wine
// window created by our helper obchost.exe, embedded via its X11 id.
// See specs/arch/render-host.md, "Linux".
#pragma once

#include <QProcessEnvironment>

#include "platform/EngineHost.h"

#include <QPointer>
#include <QProcess>
#include <QRect>
#include <QHash>
#include <QTimer>

class QWindow;

namespace obc {

class LinuxEngineHost : public EngineHost
{
    Q_OBJECT
public:
    enum class Mode { Embed, Overlay };

    explicit LinuxEngineHost(QObject *parent = nullptr);
    ~LinuxEngineHost() override;

    QWidget *createViewContainer(QWidget *parent) override;
    QString nativeHandleForEngine() const override { return m_hwnd; }
    void resize(QSize logicalSize) override;
    void start() override;
    void shutdown(bool keepWindows = false) override;
    bool isReady() const override { return !m_hwnd.isEmpty(); }
    QString description() const override;
    QSize viewPixelSize() const override;
    void createHiddenWindow(const QString &id, QSize size, QObject *context,
                            std::function<void(const QString &)> done) override;
    void destroyHiddenWindow(const QString &id) override;
    void ensureViewMapped() override;
    // Map state of the embedded X window: 0 unmapped, 1 unviewable, 2 viewable, -1 unknown.
    int viewMapState() const override;
    int remapCount() const override { return m_remaps; }
    quint64 viewNativeId() const override { return m_x11; }

    Mode mode() const { return m_mode; }
    quint32 x11Window() const { return m_x11; }

    static QString defaultWinePrefix();
    static QString findBchost();
    // The Wine to start obchost with (Viz.exe's own, as the viz-wine launcher picks
    // it); adjusts PATH / WINELOADER / WINESERVER in `env` to match.
    static QString wineProgram(QProcessEnvironment &env);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void onStdout();
    void onFinished(int code, QProcess::ExitStatus status);
    void handleViewLine(const QString &line);
    void embed();
    void syncOverlay();
    void flushResize();
    void writeCommand(const QString &line);
    void checkMapped();
    void scheduleMapCheck();
    struct AuxRequest {
        QPointer<QObject> context;
        std::function<void(const QString &)> done;
    };
    QHash<QString, QList<AuxRequest>> m_auxPending;
    QHash<QString, QString> m_auxHwnd;
    QTimer m_mapTimer;
    int m_mapChecks = 0;
    int m_remaps = 0;
    quint32 m_embedder = 0;

    Mode m_mode = Mode::Embed;
    QProcess *m_proc = nullptr;
    QPointer<QWidget> m_container;
    QPointer<QWidget> m_embedded;
    QWindow *m_foreign = nullptr;
    QString m_viewId = QStringLiteral("1");
    QString m_hwnd;
    quint32 m_x11 = 0;
    QByteArray m_stdout;
    QSize m_lastSent;
    QTimer m_resizeTimer;
    QTimer m_overlayTimer;
    QRect m_overlayRect;
    bool m_shuttingDown = false;
};

} // namespace obc
