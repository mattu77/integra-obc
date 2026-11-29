#include "SceneEditorDock.h"

#include "Theme.h"
#include "Widgets.h"

#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QActionGroup>
#include <QMenu>
#include <QToolButton>

#include <algorithm>
#include <QVBoxLayout>

namespace obc {

SceneEditorDock::SceneEditorDock(QWidget *parent)
    : QWidget(parent)
{
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    m_banner = new QLabel(this);
    m_banner->setObjectName(QStringLiteral("editorBanner"));
    m_banner->setWordWrap(true);
    m_banner->setStyleSheet(QStringLiteral("QLabel#editorBanner { background: #6b3a1e; color: #f2e6dc; padding: 8px 12px; }"));
    m_banner->hide();
    outer->addWidget(m_banner);

    // The notice bar (SL§6.2): text on the left, action buttons on the right.
    m_notice = new QWidget(this);
    m_notice->setObjectName(QStringLiteral("editorNotice"));
    m_notice->setAttribute(Qt::WA_StyledBackground, true);
    m_notice->setStyleSheet(QStringLiteral("QWidget#editorNotice { background: #5a2a2a; } QWidget#editorNotice QLabel { color: #f2e6dc; }"));
    m_noticeLayout = new QHBoxLayout(m_notice);
    m_noticeLayout->setContentsMargins(12, 6, 12, 6);
    m_noticeLayout->setSpacing(8);
    m_noticeText = new QLabel(m_notice);
    m_noticeText->setWordWrap(true);
    m_noticeLayout->addWidget(m_noticeText, 1);
    m_notice->hide();
    outer->addWidget(m_notice);

    auto *middle = new QHBoxLayout;
    middle->setContentsMargins(0, 0, 0, 0);
    middle->setSpacing(0);

    // --- tool column -------------------------------------------------------
    auto *column = new QWidget(this);
    column->setObjectName(QStringLiteral("editorToolColumn"));
    column->setAttribute(Qt::WA_StyledBackground, true);
    column->setFixedWidth(30);
    auto *cl = new QVBoxLayout(column);
    cl->setContentsMargins(3, 4, 3, 4);
    cl->setSpacing(2);
    // The camera the view looks through: the button shows it, its menu switches it.
    m_camera = new QToolButton(column);
    m_camera->setObjectName(QStringLiteral("viewNumber"));
    m_camera->setText(QStringLiteral("1"));
    m_camera->setToolTip(tr("Camera"));
    m_camera->setFixedSize(24, 20);
    m_camera->setPopupMode(QToolButton::InstantPopup);
    m_camera->setStyleSheet(QStringLiteral("QToolButton::menu-indicator { image: none; width: 0; }"));
    m_camera->setEnabled(false);
    auto *cameras = new QMenu(m_camera);
    auto *group = new QActionGroup(cameras);
    for (int n = 1; n <= 16; ++n) {
        QAction *a = cameras->addAction(QString::number(n));
        a->setCheckable(true);
        a->setData(n);
        group->addAction(a);
        connect(a, &QAction::triggered, this, [this, n] { emit cameraPicked(n); });
    }
    m_camera->setMenu(cameras);
    cl->addWidget(m_camera, 0, Qt::AlignHCenter);
    // The original's View information and view-mode buttons and its Statistics button are left
    // out (OBC: removed, user decision 2026-11-20).
    cl->addStretch(1);

    struct Tool {
        const char *icon;
        const char *tip;
        const char *property; // editor property toggled, or nullptr
    };
    const Tool tools[] = {
        {"snapshot", "Snap: save a snapshot of the scene to the asset server", nullptr},
        {"camera", "Show cameras", "SHOW_CAMERAS"},
        {"light", "Show lights", "SHOW_LIGHTS"},
        {"postprocess", "Use default lighting", "USE_DEFAULT_LIGHTING"},
        {"show-key", "Show key", "KEY"},
        {"title-area", "Show title area", "SHOW_TITLE_AREA"},
        {"safe-area", "Show safe area", "SHOW_SAFE_AREA"},
        {"bounding-box", "Show the selection's bounding box and handles", "SHOW_BB"},
        {"wireframe", "Show wireframe", "SHOW_WIREFRAME"},
        {"sliders", "Show post-processing (remembered per workspace)", "SHOW_POSTPROCESSING"},
        {"grid", "Grid", "SHOW_GRID"},
        // The original's "E" button (NV§2 HANDLE_EVENTS): mouse events in the view go to plugins —
        // 2D Ribbon's Interactive Mode edits its control points (specs/plugins/2dribbon.md PRB§8).
        {"events", "Events: the mouse edits plugins in the view (2D Ribbon Interactive Mode)", "HANDLE_EVENTS"},
    };
    for (const Tool &t : tools) {
        const bool toggle = t.property != nullptr;
        auto *b = ui::toolButton(column, QString::fromLatin1(t.icon), tr(t.tip), toggle);
        b->setEnabled(false); // until the editor exists / a scene is open
        if (toggle) {
            const QString prop = QString::fromLatin1(t.property);
            m_toggles.insert(prop, b);
            connect(b, &QToolButton::toggled, this, [this, prop](bool on) { emit editorFlagToggled(prop, on); });
        } else {
            m_snap = b; // the snapshot button
            connect(b, &QToolButton::clicked, this, &SceneEditorDock::snapshotRequested);
        }
        cl->addWidget(b);
    }
    middle->addWidget(column);

    // --- the view (setView) -----------------------------------------------------
    m_view = ui::placeholder(tr("No scene view."), this);
    m_view->setAutoFillBackground(true);
    middle->addWidget(m_view, 1);
    m_middle = middle;
    outer->addLayout(middle, 1);

    // The playback bar (ui/stage-editor.md §6) is added by setPlaybackBar().
    m_outer = outer;
}

void SceneEditorDock::setView(QWidget *view)
{
    if (!view || view == m_view)
        return;
    view->setParent(this);
    m_middle->replaceWidget(m_view, view);
    m_view->deleteLater();
    m_view = view;
    m_middle->setStretchFactor(m_view, 1);
    m_view->show();
}

void SceneEditorDock::setPlaybackBar(QWidget *bar)
{
    if (!bar || !m_outer)
        return;
    bar->setParent(this);
    m_outer->addWidget(bar);
}

void SceneEditorDock::setCurrentCamera(int camera)
{
    m_camera->setEnabled(camera >= 1);
    const int shown = std::clamp(camera, 1, 16);
    m_camera->setText(QString::number(shown));
    m_camera->setToolTip(tr("Camera %1").arg(shown));
    for (QAction *a : m_camera->menu()->actions())
        a->setChecked(a->data().toInt() == camera);
}

void SceneEditorDock::setToggleState(const QString &property, bool on)
{
    if (QToolButton *b = m_toggles.value(property)) {
        const QSignalBlocker block(b);
        b->setEnabled(true);
        b->setChecked(on);
    }
}

void SceneEditorDock::setSnapshotEnabled(bool on)
{
    if (m_snap)
        m_snap->setEnabled(on);
}

void SceneEditorDock::setBanner(const QString &text)
{
    m_banner->setText(text);
    m_banner->setVisible(!text.isEmpty());
}

void SceneEditorDock::setNotice(const QString &text, const QList<NoticeAction> &actions)
{
    for (QWidget *b : std::as_const(m_noticeButtons))
        delete b;
    m_noticeButtons.clear();
    m_noticeText->setText(text);
    for (const NoticeAction &a : actions) {
        auto *b = new QToolButton(m_notice);
        b->setText(a.text);
        b->setToolButtonStyle(Qt::ToolButtonTextOnly);
        b->setAutoRaise(false);
        connect(b, &QToolButton::clicked, this, [run = a.run] {
            if (run)
                run();
        });
        m_noticeLayout->addWidget(b);
        m_noticeButtons << b;
    }
    m_notice->setVisible(!text.isEmpty());
}

bool SceneEditorDock::toggleState(const QString &property) const
{
    const QToolButton *b = m_toggles.value(property);
    return b && b->isChecked();
}

void SceneEditorDock::setOverlayMessage(const QString &text)
{
    if (!m_view)
        return;
    m_view->setToolTip(text);
}

} // namespace obc
