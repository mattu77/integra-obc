// Embedding the engine's render view in a Qt widget (one implementation per platform).
// See specs/arch/render-host.md.
#pragma once

#include <QObject>
#include <QSize>
#include <QString>

#include <functional>
#include <memory>

class QWidget;

namespace obc {

class EngineLink;

class EngineHost : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;
    ~EngineHost() override = default;

    // Widget placed in the Scene Editor dock. Call once, before start().
    virtual QWidget *createViewContainer(QWidget *parent) = 0;
    // "0x…" handle for WINDOW_OPEN_ON_PARENT / WINDOW_REPARENT; empty until ready().
    virtual QString nativeHandleForEngine() const = 0;
    // Resizes the native view and sends `<editor> WINDOW_RESIZE w h` (physical pixels).
    virtual void resize(QSize logicalSize) = 0;

    // Creates the native window (may be asynchronous: wait for ready()).
    virtual void start() = 0;
    // Destroys native windows / helper processes. With keepWindows the native
    // windows are left alive (the engine did not confirm it released them).
    virtual void shutdown(bool keepWindows = false) = 0;
    virtual bool isReady() const = 0;
    // Human readable mode, e.g. "embedded (obchost/Wine)".
    virtual QString description() const = 0;

    // After WINDOW_OPEN_ON_PARENT the host forwards resizes to this editor.
    void attachEditor(EngineLink *link, const QString &editorLocation)
    {
        m_link = link;
        m_editor = editorLocation;
    }
    void detachEditor() { m_editor.clear(); }
    QString editorLocation() const { return m_editor; }
    // Current view size in physical pixels (what the engine should render).
    virtual QSize viewPixelSize() const = 0;

    // An extra native window that is never shown, e.g. the parent of the
    // on-air RENDERER editor that a fresh engine needs before any scene editor
    // (engine-command-link.md, "Editors"). `done` gets the handle for
    // WINDOW_OPEN_ON_PARENT, or an empty string on failure.
    virtual void createHiddenWindow(const QString &id, QSize size, QObject *context,
                                    std::function<void(const QString &handle)> done)
    {
        Q_UNUSED(id);
        Q_UNUSED(size);
        Q_UNUSED(context);
        if (done)
            done(QString());
    }
    virtual void destroyHiddenWindow(const QString &id) { Q_UNUSED(id); }
    // Makes sure the embedded view is actually visible (render-host.md,
    // "Known bug: embedded host window left unmapped").
    virtual void ensureViewMapped() {}
    // Map state of the embedded view (0 unmapped, 1 unviewable, 2 viewable, -1 unknown).
    virtual int viewMapState() const { return -1; }
    virtual int remapCount() const { return 0; }
    // Native id of the embedded view (X11 window on Linux), for diagnostics.
    virtual quint64 viewNativeId() const { return 0; }

    static std::unique_ptr<EngineHost> create(QObject *parent = nullptr);

signals:
    void ready(const QString &nativeHandle);
    void failed(const QString &message);
    void statusMessage(const QString &message);

protected:
    EngineLink *m_link = nullptr;
    QString m_editor;
};

} // namespace obc
