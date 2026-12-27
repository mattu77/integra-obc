#include "PluginEditorModel.h"

#include "PropertyModel.h"
#include "TreeCommands.h"
#include "engine/CommandBackend.h"

namespace obc::props {

namespace {
QHash<QString, PluginEditorModel::ClassInfo> &classCache()
{
    static QHash<QString, PluginEditorModel::ClassInfo> cache;
    return cache;
}

bool sameStructure(const QList<plugin::ParamDescriptor> &a, const QList<plugin::ParamDescriptor> &b)
{
    if (a.size() != b.size())
        return false;
    for (qsizetype i = 0; i < a.size(); ++i)
        if (a[i].name != b[i].name || a[i].type != b[i].type || a[i].rawLabel != b[i].rawLabel || a[i].items != b[i].items)
            return false;
    return true;
}
} // namespace

PluginEditorModel::PluginEditorModel(CommandBackend *link, QObject *parent)
    : QObject(parent)
    , m_link(link)
{
    m_dragTimer.setSingleShot(true);
    connect(&m_dragTimer, &QTimer::timeout, this, &PluginEditorModel::flushGesture);
    m_stackRefresher = [this] {
        if (m_link)
            m_link->send(cmd::stackGet());
    };
    if (m_link)
        connect(m_link, &CommandBackend::engineCommand, this, &PluginEditorModel::handleEngineCommand);
}

void PluginEditorModel::handleEngineCommand(const QString &textIn)
{
    if (m_instance.isEmpty() || !m_ready)
        return;
    const QString text = textIn.trimmed();
    // The script GUI's refresh requests carry no location: they apply to the
    // shown page (sg.md VSG§2.3).
    QString name;
    plugin::ParamState state;
    if (plugin::parseRecomputeParameter(text, &name, &state)) {
        // A plugin page cannot tell whose entry it is: it re-reads.
        const int i = m_scriptMode ? indexOf(name) : -1;
        if (i < 0 || i >= m_states.size() || m_gesture.active) {
            refresh(true);
            return;
        }
        m_states[i] = state;
        bool structure = false;
        if (state.hasInlineDescriptor && state.inlineDescriptor.name == name) {
            structure = state.inlineDescriptor.items != m_params[i].items || state.inlineDescriptor.type != m_params[i].type;
            m_params[i] = state.inlineDescriptor;
        }
        emit refreshed(structure);
        return;
    }
    if (text == QLatin1String("PLUGIN_EDITOR RECOMPUTE")) {
        refresh(true);
        return;
    }
    // A compile, stop or cancel of the shown script (M6§8.3): registrations
    // may have changed (VSG§3.2).
    if (m_scriptMode && text.startsWith(QLatin1String("NO_DELAY SCRIPT REFRESH")))
        reloadClass();
}

void PluginEditorModel::clearClassCache()
{
    classCache().clear();
}

void PluginEditorModel::setInstance(const QString &container, const QString &instance, const QString &pluginId)
{
    if (container == m_container && instance == m_instance && pluginId == m_pluginId)
        return;
    if (m_gesture.active)
        endGesture();
    m_container = container;
    m_instance = instance;
    m_pluginId = pluginId;
    ++m_gen;
    m_class = classCache().value(pluginId);
    m_dynamic.clear();
    m_params.clear();
    m_states.clear();
    m_ready = false;
    m_inFlight = false;
    m_hasActive = false;
}

QString PluginEditorModel::displayName() const
{
    if (!m_class.displayName.isEmpty())
        return m_class.displayName;
    return m_pluginId.section(u'*', -1);
}

void PluginEditorModel::loadClass(std::function<void()> then)
{
    if (m_class.loaded || m_pluginId.isEmpty() || !m_link) {
        then();
        return;
    }
    if (m_scriptMode) {
        // Script parameters (E§8.6): only the PARAMETER read is verified, and
        // registrations change with every compile: never cached.
        const int gen = m_gen;
        m_link->send(plugin::parameterGet(m_pluginId), this, [this, gen, then](const EngineReply &r) {
            if (gen != m_gen)
                return;
            ClassInfo info;
            info.loaded = true;
            info.guiType = QStringLiteral("PLUGIN_GUI_TYPE_GENERATED");
            info.displayName = tr("Script parameters");
            if (r.ok()) {
                info.params = plugin::parseDescriptors(r.payload);
                info.hasDescriptor = true;
            }
            m_class = info;
            then();
        });
        return;
    }
    const int gen = m_gen;
    const QString id = m_pluginId;
    auto info = std::make_shared<ClassInfo>();
    // G10: the class is complete on the last of the four replies, whatever
    // their order (both backends answer in order, NB§1.2; we do not rely on it).
    auto remaining = std::make_shared<int>(4);
    auto oneDone = [this, info, id, gen, then, remaining] {
        if (--*remaining > 0)
            return;
        info->loaded = true;
        classCache().insert(id, *info);
        if (gen != m_gen)
            return;
        m_class = *info;
        then();
    };
    m_link->send(plugin::guiTypeGet(id), this, [info, oneDone](const EngineReply &r) {
        // `invalid command GET` for built-ins without a descriptor (TEXT, QUAD, RECT).
        if (r.ok())
            info->guiType = r.trimmed();
        oneDone();
    });
    m_link->send(plugin::tabsGet(id), this, [info, oneDone](const EngineReply &r) {
        if (r.ok())
            info->tabs = ReplyParser::words(r.payload);
        oneDone();
    });
    m_link->send(plugin::parameterGet(id), this, [info, oneDone](const EngineReply &r) {
        if (r.ok()) {
            info->params = plugin::parseDescriptors(r.payload);
            info->hasDescriptor = true;
        }
        oneDone();
    });
    m_link->send(plugin::displayNameGet(id), this, [info, oneDone](const EngineReply &r) {
        if (r.ok())
            info->displayName = r.trimmed();
        oneDone();
    });
}

void PluginEditorModel::open()
{
    if (!m_link || m_instance.isEmpty())
        return;
    const int gen = m_gen;
    loadClass([this, gen] {
        if (gen != m_gen)
            return;
        // Ask the plugin to recompute its UI states once when the editor opens ([I] P§11.2).
        if (!m_scriptMode)
            m_link->send(plugin::recomputeStatus(m_instance));
        refresh(true);
    });
}

void PluginEditorModel::refresh(bool withDescriptors)
{
    if (!m_link || m_instance.isEmpty())
        return;
    if (m_gesture.active)
        return; // the gesture end re-reads
    if (m_inFlight) {
        m_again = true;
        m_againDescriptors = m_againDescriptors || withDescriptors;
        return;
    }
    m_inFlight = true;
    const int gen = m_gen;
    auto dynamic = std::make_shared<QList<plugin::ParamDescriptor>>(m_dynamic);
    auto states = std::make_shared<QList<plugin::ParamState>>();
    auto dataOk = std::make_shared<bool>(false);
    auto finish = [this, gen, dynamic, states, dataOk](bool hasActive, bool active) {
        if (gen != m_gen)
            return;
        m_inFlight = false;
        m_hasActive = hasActive;
        if (hasActive)
            m_active = active;
        const QList<plugin::ParamDescriptor> old = m_params;
        m_dynamic = *dynamic;
        if (*dataOk) {
            m_states = *states;
            m_params = plugin::chooseDescriptors(m_class.params, m_dynamic, int(m_states.size()));
            // Changed entries carry their current descriptor inline (P§11.2, VSG§2.1).
            for (qsizetype i = 0; i < m_states.size() && i < m_params.size(); ++i)
                if (m_states[i].hasInlineDescriptor && m_states[i].inlineDescriptor.name == m_params[i].name)
                    m_params[i] = m_states[i].inlineDescriptor;
        } else {
            m_states.clear();
            m_params.clear();
        }
        m_ready = true;
        emit refreshed(!sameStructure(old, m_params));
        if (m_again) {
            const bool d = m_againDescriptors;
            m_again = false;
            m_againDescriptors = false;
            refresh(d);
        }
    };
    const bool scriptMode = m_scriptMode;
    // G10: the read completes on its last reply, whatever the order.
    auto remaining = std::make_shared<int>((scriptMode ? 1 : 2) + (withDescriptors ? 1 : 0));
    auto activeState = std::make_shared<std::pair<bool, bool>>(false, true);
    auto oneDone = [remaining, activeState, finish] {
        if (--*remaining == 0)
            finish(activeState->first, activeState->second);
    };
    m_link->send(plugin::dataGet(m_instance), this, [states, dataOk, oneDone](const EngineReply &r) {
        // Script instances without parameters answer empty or ERROR (E§8.6).
        if (r.ok()) {
            *states = plugin::parseData(r.payload);
            *dataOk = true;
        }
        oneDone();
    });
    if (withDescriptors) {
        // Scripts too: UpdateGui* change it (VSG§2.1).
        m_link->send(plugin::dynamicParameterGet(m_instance), this, [dynamic, oneDone](const EngineReply &r) {
            dynamic->clear();
            if (r.ok())
                *dynamic = plugin::parseDescriptors(r.payload);
            oneDone();
        });
    }
    if (scriptMode)
        return;
    m_link->send(plugin::activeGet(m_instance), this, [activeState, oneDone](const EngineReply &r) {
        *activeState = {r.ok(), r.ok() && r.trimmed() != QLatin1String("0")};
        oneDone();
    });
}

const plugin::ParamDescriptor *PluginEditorModel::param(const QString &name) const
{
    const int i = indexOf(name);
    return i < 0 ? nullptr : &m_params[i];
}

int PluginEditorModel::indexOf(const QString &name) const
{
    for (int i = 0; i < m_params.size(); ++i)
        if (m_params[i].name == name)
            return i;
    return -1;
}

QVariant PluginEditorModel::value(const QString &name) const
{
    const int i = indexOf(name);
    if (i < 0 || i >= m_states.size())
        return {};
    return m_states[i].value(m_params[i]);
}

bool PluginEditorModel::isNonDefault(const QString &name) const
{
    const plugin::ParamDescriptor *d = param(name);
    if (!d || !d->hasDefault())
        return false;
    const QVariant v = value(name);
    if (!v.isValid())
        return false;
    QVariant def = d->defaultValue();
    if (d->type == plugin::ParamType::Bool)
        return v.toBool() != def.toBool();
    if (d->isIndexType())
        return v.toInt() != def.toInt();
    return !PropertyModel::sameValue(v, def);
}

bool PluginEditorModel::commit(const QString &name, const QVariant &v)
{
    const plugin::ParamDescriptor *d = param(name);
    if (!d || !m_link)
        return false;
    if (m_gesture.active)
        endGesture();
    const int i = indexOf(name);
    if (i < m_states.size() && (!m_states[i].enabled || !m_states[i].show))
        return false; // greyed (ENABLED 0) or hidden (SHOW 0): no widget to edit
    const QVariant cur = value(name);
    if (cur.isValid() && PropertyModel::sameValue(cur, v)
        && !(d->type == plugin::ParamType::Bool && cur.toBool() != v.toBool()))
        return false;
    const QString c = plugin::setCommand(m_instance, *d, v);
    if (c.isEmpty())
        return false;
    const QString label = d->label().isEmpty() ? d->name : d->label();
    m_link->send(cmd::rememberStart({m_instance}, label));
    m_link->post(c);
    closeBracket(label);
    return true;
}

bool PluginEditorModel::commitMany(const QList<QPair<QString, QVariant>> &values, const QString &label)
{
    if (!m_link)
        return false;
    if (m_gesture.active)
        endGesture();
    QStringList commands;
    for (const auto &[name, v] : values) {
        const plugin::ParamDescriptor *d = param(name);
        if (!d)
            continue;
        const int i = indexOf(name);
        if (i < m_states.size() && (!m_states[i].enabled || !m_states[i].show))
            continue;
        const QVariant cur = value(name);
        if (cur.isValid() && PropertyModel::sameValue(cur, v))
            continue;
        const QString c = plugin::setCommand(m_instance, *d, v);
        if (!c.isEmpty())
            commands << c;
    }
    if (commands.isEmpty())
        return false;
    m_link->send(cmd::rememberStart({m_instance}, label));
    for (const QString &c : std::as_const(commands))
        m_link->post(c);
    closeBracket(label);
    return true;
}

bool PluginEditorModel::resetToDefault(const QString &name)
{
    const plugin::ParamDescriptor *d = param(name);
    if (!d || !d->hasDefault())
        return false;
    return commit(name, d->defaultValue());
}

void PluginEditorModel::beginGesture(const QString &name)
{
    if (m_gesture.active)
        endGesture();
    m_gesture = Gesture{};
    m_gesture.active = true;
    m_gesture.name = name;
    m_lastSend.invalidate();
}

void PluginEditorModel::gestureValue(const QString &name, const QVariant &v)
{
    if (!m_gesture.active || m_gesture.name != name)
        beginGesture(name);
    m_gesture.pending = v;
    m_gesture.hasPending = true;
    if (!m_lastSend.isValid() || m_lastSend.elapsed() >= 33)
        flushGesture();
    else if (!m_dragTimer.isActive())
        m_dragTimer.start(int(33 - m_lastSend.elapsed()));
}

void PluginEditorModel::flushGesture()
{
    m_dragTimer.stop();
    if (!m_gesture.active || !m_gesture.hasPending || !m_link)
        return;
    const plugin::ParamDescriptor *d = param(m_gesture.name);
    m_gesture.hasPending = false;
    if (!d)
        return;
    const QVariant v = m_gesture.pending;
    const QVariant ref = m_gesture.hasSent ? m_gesture.sent : value(m_gesture.name);
    if (ref.isValid() && PropertyModel::sameValue(ref, v))
        return;
    const QString c = plugin::setCommand(m_instance, *d, v);
    if (c.isEmpty())
        return;
    if (!m_gesture.opened) {
        m_link->send(cmd::rememberStart({m_instance}, d->label().isEmpty() ? d->name : d->label()));
        m_gesture.opened = true;
    }
    m_link->post(c);
    m_gesture.sent = v;
    m_gesture.hasSent = true;
    m_lastSend.restart();
}

void PluginEditorModel::endGesture()
{
    if (!m_gesture.active)
        return;
    flushGesture();
    const bool opened = m_gesture.opened;
    const plugin::ParamDescriptor *d = param(m_gesture.name);
    const QString label = d ? (d->label().isEmpty() ? d->name : d->label()) : m_gesture.name;
    m_gesture = Gesture{};
    if (opened)
        closeBracket(label);
}

void PluginEditorModel::closeBracket(const QString &label)
{
    m_link->post(cmd::rememberEnd());
    if (m_stackRefresher)
        m_stackRefresher();
    emit bracketClosed(label);
    // Flags change right after a SET and nothing is broadcast: re-read (P§11.4).
    refresh(true);
}

bool PluginEditorModel::invoke(const QString &name)
{
    const plugin::ParamDescriptor *d = param(name);
    const int i = indexOf(name);
    if (!d || !m_link || d->type != plugin::ParamType::PushButton)
        return false;
    if (i < m_states.size() && !m_states[i].enabled)
        return false;
    if (m_gesture.active)
        endGesture();
    // No bracket: a plugin may record its own undo step (P§11.6).
    m_link->post(plugin::invokeCommand(m_instance, *d));
    m_link->send(cmd::loc(m_container.mid(1).toInt()) + QStringLiteral("*DATA_EX GET 1"));
    emit invoked(name);
    refresh(true);
    return true;
}

void PluginEditorModel::setActive(bool on)
{
    if (!m_link || (m_hasActive && on == m_active))
        return;
    const QString label = (on ? QStringLiteral("Activating ") : QStringLiteral("Deactivating ")) + displayName();
    m_link->send(cmd::rememberStart({m_instance}, label));
    m_link->post(m_instance + QStringLiteral("*ACTIVE SET ") + (on ? u'1' : u'0'));
    m_active = on;
    closeBracket(label);
}

} // namespace obc::props
