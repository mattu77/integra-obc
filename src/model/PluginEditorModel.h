// Model of a generated plugin page (geometry or function plugin,
// specs/protocol/property-commands.md §11, ui/property-editors.md §5) and of
// a script's parameter page (editor-commands-m6.md §8.6, script/sg.md VSG§5).
//
// Class reads (GUI_TYPE, TABS, PARAMETER, DISPLAY_NAME) are cached per plugin
// id. Instance reads are one `DATA GET_WITH_ESCAPED_CHARS` (values + SHOW /
// ENABLED / UPDATE flags), the instance's DYNAMIC_PARAMETER list and ACTIVE.
// Edits use one REMEMBER bracket on the instance per gesture (opened at the
// first real change); push buttons are INVOKEd without a bracket (P§11.6).
#pragma once

#include "PluginParams.h"

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QTimer>

#include <functional>

namespace obc {
class CommandBackend;
}

namespace obc::props {

class PluginEditorModel : public QObject
{
    Q_OBJECT
public:
    struct ClassInfo {
        bool loaded = false;
        QString guiType;    // PLUGIN_GUI_TYPE_GENERATED / PLUGIN_GUI_TYPE_JAVASCRIPT / "" (no descriptor)
        QStringList tabs;   // empty for every catalogue plugin (P§11.2)
        QList<plugin::ParamDescriptor> params;
        QString displayName;
        bool hasDescriptor = false;
    };

    explicit PluginEditorModel(CommandBackend *link, QObject *parent = nullptr);

    // container "#c", instance "#c*GEOM" or "#c*FUNCTION*Grid", plugin id
    // "BUILT_IN*GEOM*Rectangle".
    void setInstance(const QString &container, const QString &instance, const QString &pluginId);
    QString container() const { return m_container; }
    QString instance() const { return m_instance; }
    QString pluginId() const { return m_pluginId; }
    void setUndoStackRefresher(std::function<void()> fn) { m_stackRefresher = std::move(fn); }
    // Script parameters (editor-commands-m6.md §8.6, VSG§5): base
    // `#o*SCRIPT*INSTANCE`, descriptors from `#o*SCRIPT*PLUGIN*PARAMETER` and
    // the instance's DYNAMIC_PARAMETER; nothing is cached. The page re-reads on
    // `PLUGIN_EDITOR RECOMPUTE`, applies `RECOMPUTE_PARAMETER <p>{…}` and
    // reloads the descriptors on `SCRIPT REFRESH` (VSG§2.3). Call before open().
    void setScriptMode(bool on) { m_scriptMode = on; }
    // Re-reads the descriptors (after a compile, E§8.6).
    void reloadClass()
    {
        m_class = {};
        open();
    }

    // Class reads (once per plugin id), RECOMPUTE_STATUS, then refresh().
    void open();
    // DATA (+ DYNAMIC_PARAMETER when `withDescriptors`) + ACTIVE.
    void refresh(bool withDescriptors = false);
    bool isRefreshing() const { return m_inFlight; }
    bool ready() const { return m_ready; }

    const ClassInfo &classInfo() const { return m_class; }
    QString displayName() const;
    bool isJavaScriptGui() const { return m_class.guiType == QLatin1String("PLUGIN_GUI_TYPE_JAVASCRIPT"); }
    // The descriptor list paired with states() by index.
    const QList<plugin::ParamDescriptor> &params() const { return m_params; }
    const QList<plugin::ParamState> &states() const { return m_states; }
    int indexOf(const QString &name) const;
    QVariant value(const QString &name) const;
    bool isNonDefault(const QString &name) const;
    bool hasActive() const { return m_hasActive; }
    bool active() const { return m_active; }

    // Edits (one undo step each; nothing is sent when the value is unchanged).
    bool commit(const QString &name, const QVariant &value);
    // Several parameters in one undo step (`label`): a mirrored envelope edit sets both strings.
    bool commitMany(const QList<QPair<QString, QVariant>> &values, const QString &label);
    bool resetToDefault(const QString &name);
    void beginGesture(const QString &name);
    void gestureValue(const QString &name, const QVariant &value);
    void endGesture();
    bool gestureActive() const { return m_gesture.active; }
    // Push button: only when its ENABLED flag is 1.
    bool invoke(const QString &name);
    void setActive(bool on);

    static void clearClassCache();

signals:
    // structureChanged: the parameter list (names / types / labels) changed.
    void refreshed(bool structureChanged);
    void invoked(const QString &name);
    void bracketClosed(const QString &label);

private:
    struct Gesture {
        bool active = false;
        bool opened = false;
        QString name;
        bool hasPending = false;
        QVariant pending;
        bool hasSent = false;
        QVariant sent;
    };
    void handleEngineCommand(const QString &text);
    void loadClass(std::function<void()> then);
    void flushGesture();
    void closeBracket(const QString &label);
    const plugin::ParamDescriptor *param(const QString &name) const;

    QPointer<CommandBackend> m_link;
    QString m_container, m_instance, m_pluginId;
    std::function<void()> m_stackRefresher;
    ClassInfo m_class;
    QList<plugin::ParamDescriptor> m_dynamic;
    QList<plugin::ParamDescriptor> m_params;
    QList<plugin::ParamState> m_states;
    bool m_hasActive = false;
    bool m_active = true;
    bool m_ready = false;
    bool m_scriptMode = false;
    bool m_inFlight = false;
    bool m_again = false;
    bool m_againDescriptors = false;
    int m_gen = 0;
    Gesture m_gesture;
    QTimer m_dragTimer;
    QElapsedTimer m_lastSend;
};

} // namespace obc::props
