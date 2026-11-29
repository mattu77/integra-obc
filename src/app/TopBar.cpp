#include "TopBar.h"

#include "Theme.h"
#include "Widgets.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QToolButton>


namespace obc {

TopBar::TopBar(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("topBar"));
    setAttribute(Qt::WA_StyledBackground, true);
    setFixedHeight(26);
    auto *l = new QHBoxLayout(this);
    l->setContentsMargins(2, 2, 6, 2);
    l->setSpacing(4);

    m_workspace = new QToolButton(this);
    m_workspace->setObjectName(QStringLiteral("workspaceButton"));
    m_workspace->setIcon(theme::icon(QStringLiteral("obc-editor")));
    m_workspace->setIconSize(QSize(14, 14));
    m_workspace->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_workspace->setText(tr("Workspace - Default"));
    m_workspace->setToolTip(tr("Current workspace"));
    l->addWidget(m_workspace);

    m_settings = ui::toolButton(this, QStringLiteral("gear"), tr("Menu"));
    m_settings->setPopupMode(QToolButton::InstantPopup);
    connect(m_settings, &QToolButton::clicked, this, &TopBar::settingsClicked);
    l->addWidget(m_settings);
    auto *sep = new QFrame(this);
    sep->setObjectName(QStringLiteral("topBarSeparator"));
    l->addWidget(sep);

    auto add = [&](const char *icon, const QString &text, const QString &tip, void (TopBar::*sig)()) {
        auto *b = new QToolButton(this);
        b->setObjectName(QStringLiteral("topBarButton"));
        b->setIcon(theme::icon(QString::fromLatin1(icon)));
        b->setIconSize(QSize(12, 12));
        b->setText(text);
        b->setToolTip(tip);
        b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        connect(b, &QToolButton::clicked, this, sig);
        l->addWidget(b);
        return b;
    };
    add("import", tr("Import"), tr("Import (F8)"), &TopBar::importClicked);
    add("archive", tr("Archive"), tr("Archive (F9)"), &TopBar::archiveClicked);
    m_post = add("post", tr("Post"), tr("Post render (F10)"), &TopBar::postClicked);
    add("gear", tr("Config"), tr("Configuration (F12)"), &TopBar::configClicked);
    m_onAir = add("onair", tr("On Air"), tr("On Air (F11)"), &TopBar::onAirClicked);
    setModesAvailable(false, false); // until a renderer reports them
    l->addStretch(1);

    m_gh = ui::toolButton(this, QStringLiteral("database-off"), tr("Asset server: not logged in"), false, 14);
    connect(m_gh, &QToolButton::clicked, this, &TopBar::assetServerClicked);
    l->addWidget(m_gh);
    m_db = ui::toolButton(this, QStringLiteral("server"), tr("Engine: not connected"), false, 14);
    connect(m_db, &QToolButton::clicked, this, &TopBar::engineClicked);
    l->addWidget(m_db);
    // Show Commands only: the original's layout, plugin and warning buttons are left out
    // (OBC: removed, user decision 2026-11-20).
    m_console = ui::toolButton(this, QStringLiteral("console"), tr("Show Commands (Alt+C): the engine's console window"), true, 14);
    connect(m_console, &QToolButton::clicked, this, &TopBar::showCommandsClicked);
    l->addWidget(m_console);
}

void TopBar::setOnAir(bool on)
{
    m_onAirActive = on;
    if (!m_onAir)
        return;
    if (on)
        m_onAir->show();
    m_onAir->setStyleSheet(on ? QStringLiteral("QToolButton { background: #c50f1f; color: white; }") : QString());
    m_onAir->setToolTip(on ? tr("On air (Esc, Ctrl+Q or the Workspace button go back)") : tr("On Air (F11)"));
}

void TopBar::setPost(bool on)
{
    if (!m_post)
        return;
    // Like On Air (OA§1.1), in blue: post mode holds the renderer (PR§2).
    m_post->setCheckable(true);
    const QSignalBlocker block(m_post);
    m_post->setChecked(on);
    m_post->setStyleSheet(on ? QStringLiteral("QToolButton { background: #1f5fa8; color: white; }") : QString());
    m_post->setToolTip(on ? tr("Post mode (F10, Esc or the Workspace button go back)") : tr("Post render (F10)"));
}

void TopBar::setModesAvailable(bool post, bool onAir)
{
    // A mode that is active stays reachable (its button leaves it).
    if (m_post)
        m_post->setVisible(post || m_post->isChecked());
    if (m_onAir)
        m_onAir->setVisible(onAir || m_onAirActive);
}

void TopBar::setShowCommandsOn(bool on)
{
    if (!m_console)
        return;
    const QSignalBlocker block(m_console);
    m_console->setChecked(on);
}

void TopBar::setWorkspaceName(const QString &name)
{
    m_workspace->setText(tr("Workspace - %1").arg(name));
}

void TopBar::setConnectionState(bool connected, const QString &details)
{
    m_db->setStyleSheet(connected ? QString() : QStringLiteral("QToolButton { background: #5a2a2a; }"));
    m_connectionDetails = details;
    m_db->setToolTip(m_backendName.isEmpty() ? tr("Engine: %1").arg(details) : tr("%1: %2").arg(m_backendName, details));
}

void TopBar::setBackendName(const QString &name)
{
    m_backendName = name;
    m_db->setToolTip(m_backendName.isEmpty() ? tr("Engine: %1").arg(m_connectionDetails)
                                             : tr("%1: %2").arg(m_backendName, m_connectionDetails));
}

void TopBar::setAssetServerState(bool loggedIn, const QString &details)
{
    m_gh->setIcon(theme::icon(loggedIn ? QStringLiteral("database-ok") : QStringLiteral("database-off")));
    m_gh->setToolTip(tr("Asset server: %1").arg(details));
}

} // namespace obc
