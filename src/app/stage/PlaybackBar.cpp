#include "PlaybackBar.h"

#include "EngineController.h"
#include "StageController.h"
#include "Theme.h"
#include "Widgets.h"
#include "model/Playback.h"
#include "model/StageSession.h"
#include "props/PropWidgets.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QSettings>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QWidgetAction>

#include <cmath>

namespace obc::stage {

using namespace obc::anim;

PlaybackBar::PlaybackBar(StageController *controller, QWidget *parent)
    : QWidget(parent)
    , m_c(controller)
{
    setObjectName(QStringLiteral("playbackBar"));
    setAttribute(Qt::WA_StyledBackground, true);
    setFixedHeight(30);
    auto *pl = new QHBoxLayout(this);
    pl->setContentsMargins(36, 2, 6, 2);
    pl->setSpacing(1);
    auto add = [&](const char *icon, const QString &tip, bool checkable = false) {
        auto *b = ui::toolButton(this, QString::fromLatin1(icon), tip, checkable);
        pl->addWidget(b);
        return b;
    };
    // 1. layer indicator: Classic Pipeline only (guide); OBC shows the main layer.
    m_layer = new QLabel(tr("Main"), this);
    m_layer->setContentsMargins(4, 0, 8, 0);
    m_layer->hide();
    pl->addWidget(m_layer);
    // 2. Director button + popup (§6.1)
    m_director = new QToolButton(this);
    m_director->setObjectName(QStringLiteral("directorButton"));
    m_director->setText(tr("(none)"));
    m_director->setToolTip(tr("Directors the playback bar acts on"));
    m_director->setAutoRaise(true);
    m_director->setMinimumWidth(90);
    connect(m_director, &QToolButton::clicked, this, &PlaybackBar::showDirectorPopup);
    pl->addWidget(m_director);
    // 3. Lock Selection
    m_lock = add("lock", tr("Lock Selection: keep the selected directors; clicks and the Director popup do not change them"), true);
    connect(m_lock, &QToolButton::toggled, this, [this](bool on) { m_c->setLockSelection(on); });
    pl->addStretch(1);
    // 4. Reverse (check button: START / CONTINUE get REVERSE while on), 5–9
    m_reverse = add("reverse", tr("Reverse"), true);
    m_reverse->setObjectName(QStringLiteral("reverseButton"));
    m_reverse->setChecked(m_c->reverse());
    connect(m_reverse, &QToolButton::toggled, this, [this](bool on) { m_c->setReverse(on); });
    connect(m_c, &StageController::reverseChanged, m_reverse, &QToolButton::setChecked); // Enter / Shift+Enter
    m_toStart = add("to-start", tr("Go to start"));
    connect(m_toStart, &QToolButton::clicked, m_c, &StageController::toStart);
    m_play = add("play", tr("Start (right-click: only the active director)"));
    m_play->setObjectName(QStringLiteral("playButton"));
    m_play->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_play, &QToolButton::clicked, m_c, &StageController::play);
    connect(m_play, &QToolButton::customContextMenuRequested, m_c, &StageController::playActiveOnly);
    m_stop = add("stop", tr("Stop (right-click: only the active director)"));
    m_stop->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_stop, &QToolButton::clicked, m_c, &StageController::stop);
    connect(m_stop, &QToolButton::customContextMenuRequested, m_c, &StageController::stopActiveOnly);
    m_continue = add("continue", tr("Continue after a stop point"));
    connect(m_continue, &QToolButton::clicked, m_c, &StageController::continuePlay);
    m_toEnd = add("to-end", tr("Go to end"));
    connect(m_toEnd, &QToolButton::clicked, m_c, &StageController::toEnd);
    pl->addStretch(1);
    // 10–14
    m_prevKey = add("step-back", tr("Previous key frame of the selected container"));
    connect(m_prevKey, &QToolButton::clicked, m_c, &StageController::prevKey);
    m_minus = add("minus", tr("Jump back by the jump amount"));
    connect(m_minus, &QToolButton::clicked, this, [this] { m_c->jump(-1); });
    m_unitLabel = new QLabel(QStringLiteral("f"), this);
    m_unitLabel->setContentsMargins(4, 0, 2, 0);
    pl->addWidget(m_unitLabel);
    m_frame = new ui::NumberField(this);
    m_frame->setObjectName(QStringLiteral("frameField"));
    m_frame->setFixedWidth(84);
    m_frame->setRange(0, 1e9);
    m_frame->setToolTip(tr("The active director's time; type to seek, drag to scrub"));
    pl->addWidget(m_frame);
    connect(m_frame, &ui::NumberField::committed, this, [this](double v) { m_c->seekSelected(fromUnit(v)); });
    connect(m_frame, &ui::NumberField::dragged, this, [this](double v) { m_c->seekSelected(fromUnit(v), true); });
    connect(m_frame, &ui::NumberField::dragFinished, this, [this] { m_c->seekSelected(fromUnit(m_frame->value())); });
    m_plus = add("plus", tr("Jump forward by the jump amount"));
    connect(m_plus, &QToolButton::clicked, this, [this] { m_c->jump(+1); });
    m_nextKey = add("step-fwd", tr("Next key frame of the selected container"));
    connect(m_nextKey, &QToolButton::clicked, m_c, &StageController::nextKey);
    // 15. Create Keyframe (Set Key)
    m_createKey = new QToolButton(this);
    m_createKey->setObjectName(QStringLiteral("createKeyframeButton"));
    m_createKey->setIcon(theme::icon(QStringLiteral("keyframe")));
    m_createKey->setToolTip(tr("Create Keyframe: Set Key on the selected container"));
    m_createKey->setFixedSize(72, 24);
    m_createKey->setStyleSheet(QStringLiteral("QToolButton { border: 1px solid #70a5e0; }"));
    connect(m_createKey, &QToolButton::clicked, m_c, &StageController::createKeyframe);
    pl->addSpacing(8);
    pl->addWidget(m_createKey);
    pl->addSpacing(8);
    // 16. Advance, 17. jump amount
    m_advance = add("gizmo", tr("Advance: Create Keyframe also moves the marker by the jump amount"), true);
    connect(m_advance, &QToolButton::toggled, this, [this](bool on) { m_c->setAdvance(on); });
    m_jumpLabel = new QLabel(QStringLiteral("f"), this);
    m_jumpLabel->setContentsMargins(4, 0, 2, 0);
    pl->addWidget(m_jumpLabel);
    m_jump = new ui::NumberField(this);
    m_jump->setFloat(false);
    m_jump->setRange(1, 1e6);
    m_jump->setFixedWidth(64);
    m_jump->setToolTip(tr("Set Time-line Jump (fields)"));
    const int jump = QSettings().value(QStringLiteral("stage/jumpFields"), 50).toInt();
    m_jump->setValue(jump);
    m_c->setJumpFields(jump);
    connect(m_jump, &ui::NumberField::committed, this, [this](double v) {
        m_c->setJumpFields(int(std::lround(v)));
        QSettings().setValue(QStringLiteral("stage/jumpFields"), int(std::lround(v)));
    });
    pl->addWidget(m_jump);

    StageSession *ss = m_c->session();
    connect(ss, &StageSession::timeChanged, this, [this](const QString &d) {
        if (d == m_c->session()->activeDirector())
            updateFrame();
    });
    connect(ss, &StageSession::activeDirectorChanged, this, [this] {
        updateFrame();
        updateEnabled();
    });
    connect(ss, &StageSession::refreshed, this, &PlaybackBar::updateEnabled);
    connect(m_c, &StageController::directorsChanged, this, &PlaybackBar::updateEnabled);
    connect(m_c, &StageController::unitChanged, this, &PlaybackBar::updateFrame);
    connect(m_c->playback(), &PlaybackController::stateChanged, this, &PlaybackBar::updateEnabled);
    if (EngineController *e = m_c->engine())
        connect(e, &EngineController::editorReady, this, &PlaybackBar::updateEnabled);
    updateFrame();
    updateEnabled();
}

double PlaybackBar::fromUnit(double v) const
{
    const FieldRate &r = m_c->session()->rate();
    switch (m_c->unit()) {
    case TimeUnit::Seconds:
        return v;
    case TimeUnit::Frames:
        return v / r.framesPerSecond;
    case TimeUnit::Fields:
        return v / r.fieldsPerSecond;
    }
    return v;
}

double PlaybackBar::toUnit(double s) const
{
    const FieldRate &r = m_c->session()->rate();
    switch (m_c->unit()) {
    case TimeUnit::Seconds:
        return s;
    case TimeUnit::Frames:
        return std::round(s * r.framesPerSecond);
    case TimeUnit::Fields:
        return std::round(s * r.fieldsPerSecond);
    }
    return s;
}

void PlaybackBar::updateFrame()
{
    const TimeUnit u = m_c->unit();
    m_unitLabel->setText(u == TimeUnit::Seconds ? QStringLiteral("s") : u == TimeUnit::Frames ? QStringLiteral("F") : QStringLiteral("f"));
    m_frame->setFloat(u == TimeUnit::Seconds);
    if (!m_frame->isEditing())
        m_frame->setValue(toUnit(m_c->markerTime()));
}

void PlaybackBar::updateEnabled()
{
    StageSession *ss = m_c->session();
    const bool scene = !ss->scene().isEmpty();
    const bool hasStage = scene && !ss->model().isEmpty();
    const bool canPlay = hasStage && m_c->canPlay(); // A§6.3: only the scene in OBC's view
    for (QToolButton *b : {m_toStart, m_stop, m_toEnd, m_prevKey, m_minus, m_plus, m_nextKey, m_director, m_lock})
        b->setEnabled(hasStage);
    m_frame->setEnabled(hasStage);
    for (QToolButton *b : {m_play, m_continue, m_reverse})
        b->setEnabled(canPlay);
    m_createKey->setEnabled(scene);
    m_director->setText(m_c->selectionLabel());
    m_play->setChecked(m_c->playback()->isPlaying());
}

void PlaybackBar::setRenderEngine(const QString &re)
{
    m_layer->setVisible(re == QLatin1String("V3"));
}

void PlaybackBar::showDirectorPopup()
{
    // A simplified Director Control Panel: the Main column only (§6.1).
    StageSession *ss = m_c->session();
    QMenu menu;
    auto *host = new QWidget(&menu);
    auto *v = new QVBoxLayout(host);
    v->setContentsMargins(6, 6, 6, 6);
    auto *tree = new QTreeWidget(host);
    tree->setHeaderHidden(true);
    tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
    tree->setMinimumSize(220, 160);
    QHash<QString, QTreeWidgetItem *> items;
    const QStringList selected = m_c->selectedDirectors();
    for (const QString &d : ss->model().directorHandles()) {
        const Director *dir = ss->model().director(d);
        if (!dir)
            continue;
        QTreeWidgetItem *parentItem = items.value(dir->parent);
        auto *it = parentItem ? new QTreeWidgetItem(parentItem) : new QTreeWidgetItem(tree);
        it->setText(0, dir->name + (dir->data.infinite() ? QStringLiteral(" ∞") : QString()));
        it->setData(0, Qt::UserRole, d);
        it->setSelected(selected.contains(d));
        items.insert(d, it);
    }
    tree->expandAll();
    v->addWidget(tree);
    auto *row = new QHBoxLayout;
    auto *all = new QPushButton(tr("All"), host);
    auto *play = new QPushButton(tr("Play"), host);
    auto *stop = new QPushButton(tr("Stop"), host);
    auto *cont = new QPushButton(tr("Continue"), host);
    for (QPushButton *b : {all, play, stop, cont})
        row->addWidget(b);
    v->addLayout(row);
    tree->setEnabled(!m_c->lockSelection());
    all->setEnabled(!m_c->lockSelection());
    connect(tree, &QTreeWidget::itemSelectionChanged, this, [this, tree] {
        QStringList ds;
        for (QTreeWidgetItem *it : tree->selectedItems())
            ds << it->data(0, Qt::UserRole).toString();
        if (!ds.isEmpty())
            m_c->setSelectedDirectors(ds);
    });
    connect(all, &QPushButton::clicked, &menu, [this, &menu] {
        m_c->selectAllDirectors();
        menu.close();
    });
    connect(play, &QPushButton::clicked, m_c, &StageController::play);
    connect(stop, &QPushButton::clicked, m_c, &StageController::stop);
    connect(cont, &QPushButton::clicked, m_c, &StageController::continuePlay);
    auto *wa = new QWidgetAction(&menu);
    wa->setDefaultWidget(host);
    menu.addAction(wa);
    menu.exec(m_director->mapToGlobal(QPoint(0, -host->sizeHint().height() - 8)));
    updateEnabled();
}

} // namespace obc::stage
