#include "SceneOverviewDock.h"

#include "Theme.h"
#include "Widgets.h"
#include "engine/CommandBackend.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QToolButton>
#include <QVBoxLayout>

namespace obc {

SceneOverviewDock::SceneOverviewDock(CommandBackend *link, QWidget *parent)
    : QWidget(parent)
    , m_link(link)
{
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);
    QWidget *top = ui::bar(QStringLiteral("dockToolbar"), this, 28);
    auto *tl = static_cast<QHBoxLayout *>(top->layout());
    auto *refresh = ui::toolButton(top, QStringLiteral("refresh"), tr("Refresh"));
    tl->addWidget(refresh);
    tl->addStretch(1);
    lay->addWidget(top);
    m_back = new QLabel(tr("<a href=\"back\">«  Go back to Main Scene</a>"), this);
    m_back->setContentsMargins(6, 3, 6, 3);
    m_back->hide();
    lay->addWidget(m_back);
    m_list = new QListWidget(this);
    m_list->setObjectName(QStringLiteral("overviewList"));
    m_list->setIconSize(QSize(16, 16));
    lay->addWidget(m_list, 1);
    connect(refresh, &QToolButton::clicked, this, &SceneOverviewDock::refresh);
    connect(m_back, &QLabel::linkActivated, this, &SceneOverviewDock::goBackToMainRequested);
    connect(m_list, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *it) {
        const int i = m_list->row(it);
        if (i < 0 || i >= m_entries.size())
            return;
        const OverviewEntry &e = m_entries[i];
        if (e.isSubsceneHost()) {
            emit revealContainerRequested(e.object.mid(1).toInt());
            return;
        }
        // A subscene template cannot be edited here (guide: "except for subscenes").
        if (e.isScene() && i > 0 && m_entries.value(i - 1).isSubsceneHost())
            return;
        if (e.isScene() && e.handle != m_scene)
            emit openSceneRequested(e.object.startsWith(u'<') ? e.object : QString(), e.handle);
    });
}

void SceneOverviewDock::setScene(const QString &scene, const QString &mainScene)
{
    m_scene = scene;
    m_main = mainScene;
    m_back->setVisible(!m_main.isEmpty() && m_main != m_scene);
    refresh();
}

void SceneOverviewDock::refresh()
{
    const int gen = ++m_gen;
    if (!m_link || m_scene.isEmpty()) {
        m_entries.clear();
        rebuild();
        return;
    }
    m_busy = true;
    m_link->send(overviewGet(m_scene), this, [this, gen](const EngineReply &r) {
        if (gen != m_gen)
            return;
        m_busy = false;
        m_entries = r.ok() ? parseOverview(r.payload) : QList<OverviewEntry>{};
        rebuild();
    });
}

void SceneOverviewDock::rebuild()
{
    m_list->clear();
    for (int i = 0; i < m_entries.size(); ++i) {
        const OverviewEntry &e = m_entries[i];
        const bool tmpl = e.isScene() && i > 0 && m_entries[i - 1].isSubsceneHost();
        QString text = e.isSubsceneHost() ? tr("%1  (subscene host)").arg(e.name)
                       : e.isScene()      ? e.name
                                          : QStringLiteral("%1 %2").arg(e.kind, e.name);
        if (e.isScene() && e.name.startsWith(u'#'))
            text = tr("New scene (%1)").arg(e.name);
        auto *it = new QListWidgetItem(QStringLiteral("%1%2").arg(QString(2 * (e.depth - 1), u' '), text), m_list);
        it->setIcon(theme::icon(e.isSubsceneHost() ? QStringLiteral("subscene") : e.isScene() ? QStringLiteral("scene") : QStringLiteral("plugin")));
        // Active scene: blue outline; other scenes: green (ui §6) -> text colour here.
        if (e.isScene())
            it->setForeground(e.handle == m_scene ? theme::kSelection : QColor(0x8c, 0xd8, 0x6c));
        it->setToolTip(tmpl ? tr("Subscene template %1 %2. Ungroup the subscene to edit it here, or open its asset from the Asset View.")
                                  .arg(e.name, e.object)
                       : e.isSubsceneHost() ? tr("Double-click: select the host container in the Scene Tree")
                                            : tr("%1 %2 (%3)").arg(e.name, e.object, e.handle));
    }
}

} // namespace obc
