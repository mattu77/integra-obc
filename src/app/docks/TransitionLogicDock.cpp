// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 INTEGRA Mateusz Ryczko
#include "TransitionLogicDock.h"

#include "Theme.h"
#include "Widgets.h"

#include <QApplication>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSplitter>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <cmath>

namespace obc {

namespace {

constexpr int kNameRole = Qt::UserRole;
constexpr int kContainerRole = Qt::UserRole + 1;

// A name is being edited in the list: its line edit (a child of the list) has the focus.
bool editing(const QListWidget *l)
{
    const QWidget *f = QApplication::focusWidget();
    return f && f != l && l->isAncestorOf(f);
}

// A titled column: a header bar with the title and its buttons, then the list.
QWidget *column(const QString &title, QListWidget *list, const QList<QToolButton *> &buttons, QWidget *parent)
{
    auto *w = new QWidget(parent);
    auto *v = new QVBoxLayout(w);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    QWidget *bar = ui::bar(QStringLiteral("dockToolbar"), w, 26);
    auto *h = static_cast<QHBoxLayout *>(bar->layout());
    auto *label = new QLabel(title, bar);
    label->setContentsMargins(4, 0, 4, 0);
    h->addWidget(label);
    h->addStretch(1);
    for (QToolButton *b : buttons) {
        b->setParent(bar);
        h->addWidget(b);
    }
    v->addWidget(bar);
    v->addWidget(list, 1);
    return w;
}

QColor kindColour(tl::SceneKind k)
{
    switch (k) {
    case tl::SceneKind::Valid:
        return theme::kText;
    case tl::SceneKind::Unsuitable:
        return QColor(0xe0, 0x5a, 0x5a);
    case tl::SceneKind::Legacy:
        return QColor(0xe8, 0x9a, 0x3c);
    case tl::SceneKind::Unrelated:
        return QColor(0x6a, 0x6e, 0x73);
    case tl::SceneKind::Unknown:
        break;
    }
    return theme::kTextDim;
}

} // namespace

TransitionLogicDock::TransitionLogicDock(CommandBackend *link, QWidget *parent)
    : QWidget(parent)
    , m_session(new tl::Session(link, this))
{
    setObjectName(QStringLiteral("transitionLogicDock"));
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);

    QWidget *top = ui::bar(QStringLiteral("dockToolbar"), this, 28);
    auto *tlay = static_cast<QHBoxLayout *>(top->layout());
    auto *refresh = ui::toolButton(top, QStringLiteral("refresh"), tr("Read the scene again"));
    tlay->addWidget(refresh);
    m_master = new QLabel(top);
    m_master->setContentsMargins(6, 0, 6, 0);
    m_master->setTextInteractionFlags(Qt::TextSelectableByMouse);
    tlay->addWidget(m_master, 1);
    lay->addWidget(top);

    m_layers = new QListWidget(this);
    m_layers->setObjectName(QStringLiteral("tlLayers"));
    m_layers->setEditTriggers(QAbstractItemView::EditKeyPressed | QAbstractItemView::SelectedClicked);
    m_layers->setContextMenuPolicy(Qt::CustomContextMenu);
    m_states = new QListWidget(this);
    m_states->setObjectName(QStringLiteral("tlStates"));
    m_states->setEditTriggers(QAbstractItemView::EditKeyPressed | QAbstractItemView::SelectedClicked);
    m_states->setContextMenuPolicy(Qt::CustomContextMenu);
    m_states->setToolTip(tr("Double-click: animate the layer to the state. Shift+double-click: jump to it."));
    m_scenes = new QListWidget(this);
    m_scenes->setObjectName(QStringLiteral("tlScenes"));
    m_scenes->setToolTip(tr("The scenes of the background scene's folder. Click a scene to take it: it is loaded into "
                            "its layer and the layer animates to its state."));

    m_addLayer = ui::toolButton(this, QStringLiteral("tl-layer-add"), tr("Add a layer"));
    m_delLayer = ui::toolButton(this, QStringLiteral("trash"), tr("Delete the layer"));
    m_addState = ui::toolButton(this, QStringLiteral("tl-state-add"), tr("Add a state to the layer"));
    m_delState = ui::toolButton(this, QStringLiteral("trash"), tr("Delete the state"));
    m_check = ui::toolButton(this, QStringLiteral("check"), tr("Check the scene again"));
    m_newObject = ui::toolButton(this, QStringLiteral("tl-object-scene"), tr("Create an object scene for the selected layer and state"));

    auto *lists = new QSplitter(Qt::Horizontal, this);
    lists->setChildrenCollapsible(false);
    lists->addWidget(column(tr("Layers"), m_layers, {m_addLayer, m_delLayer}, lists));
    lists->addWidget(column(tr("States"), m_states, {m_addState, m_delState}, lists));
    lists->addWidget(column(tr("Scenes"), m_scenes, {m_newObject, m_check}, lists));
    lists->setStretchFactor(2, 2);

    m_graph = new tl::StateGraph(this);
    m_graph->setObjectName(QStringLiteral("tlGraph"));
    auto *outer = new QSplitter(Qt::Vertical, this);
    outer->setChildrenCollapsible(false);
    outer->addWidget(lists);
    outer->addWidget(m_graph);
    outer->setStretchFactor(0, 3);
    outer->setStretchFactor(1, 2);
    lay->addWidget(outer, 1);

    m_status = new QLabel(this);
    m_status->setContentsMargins(6, 2, 6, 2);
    m_status->setWordWrap(true);
    lay->addWidget(m_status);

    connect(refresh, &QToolButton::clicked, this, &TransitionLogicDock::refresh);
    connect(m_session, &tl::Session::changed, this, &TransitionLogicDock::rebuildLayersWhenIdle);
    connect(m_session, &tl::Session::currentChanged, this, [this](const QString &layer) {
        if (layer == currentLayer())
            rebuildStatesWhenIdle(); // the stage moved the layer director onto a stop
    });
    connect(m_session, &tl::Session::scenesChanged, this, &TransitionLogicDock::rebuildScenes);
    connect(m_session, &tl::Session::errorMessage, this, [this](const QString &t) { showMessage(t, true); });
    connect(m_session, &tl::Session::statusMessage, this, [this](const QString &t) { showMessage(t, false); });
    connect(m_session, &tl::Session::edited, this, &TransitionLogicDock::sceneEdited);
    connect(m_session, &tl::Session::played, this, [this] {
        rebuildStates(); // the current state in bold, in the graph filled
        emit played();
    });
    connect(m_layers, &QListWidget::currentRowChanged, this, [this] {
        if (m_rebuilding)
            return;
        m_wantLayer = currentLayer();
        rebuildStates();
    });
    connect(m_states, &QListWidget::currentRowChanged, this, [this] {
        if (!m_rebuilding)
            m_wantState = currentState();
        updateButtons();
    });
    connect(m_layers, &QListWidget::itemChanged, this, &TransitionLogicDock::layerRenamed);
    connect(m_states, &QListWidget::itemChanged, this, &TransitionLogicDock::stateRenamed);
    connect(m_states, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *it) {
        const QString s = it->data(kNameRole).toString();
        if (QApplication::keyboardModifiers() & Qt::ShiftModifier)
            m_session->jump(currentLayer(), s);
        else
            m_session->animate(currentLayer(), s);
    });
    connect(m_graph, &tl::StateGraph::stateClicked, this, [this](const QString &s, bool jump) {
        if (jump)
            m_session->jump(currentLayer(), s);
        else
            m_session->animate(currentLayer(), s);
    });
    connect(m_scenes, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
        const QString name = it->data(kNameRole).toString();
        const tl::TlScene *s = m_session->sceneByName(name);
        updateButtons();
        if (!s || s->kind != tl::SceneKind::Valid)
            return;
        selectLayer(s->layer);
        m_session->take(name);
    });
    connect(m_scenes, &QListWidget::currentRowChanged, this, &TransitionLogicDock::updateButtons);
    connect(m_addLayer, &QToolButton::clicked, this, &TransitionLogicDock::addLayer);
    connect(m_delLayer, &QToolButton::clicked, this, &TransitionLogicDock::deleteLayer);
    connect(m_addState, &QToolButton::clicked, this, &TransitionLogicDock::addState);
    connect(m_delState, &QToolButton::clicked, this, &TransitionLogicDock::deleteState);
    connect(m_check, &QToolButton::clicked, this, &TransitionLogicDock::checkScene);
    connect(m_newObject, &QToolButton::clicked, this, &TransitionLogicDock::createObjectScene);
    connect(m_layers, &QWidget::customContextMenuRequested, this, [this](const QPoint &p) {
        QMenu m;
        m.addAction(theme::icon(QStringLiteral("tl-layer-add")), tr("Add Layer…"), this, &TransitionLogicDock::addLayer);
        if (QListWidgetItem *it = m_layers->itemAt(p)) {
            m.addAction(tr("Rename"), this, [this, it] { m_layers->editItem(it); });
            m.addAction(theme::icon(QStringLiteral("trash")), tr("Delete Layer"), this, &TransitionLogicDock::deleteLayer);
        }
        m.exec(m_layers->viewport()->mapToGlobal(p));
    });
    connect(m_states, &QWidget::customContextMenuRequested, this, [this](const QPoint &p) {
        if (currentLayer().isEmpty())
            return;
        QMenu m;
        m.addAction(theme::icon(QStringLiteral("tl-state-add")), tr("Add State…"), this, &TransitionLogicDock::addState);
        if (QListWidgetItem *it = m_states->itemAt(p); it && it->data(kNameRole).toString() != QLatin1String("O")) {
            const QString s = it->data(kNameRole).toString();
            m.addAction(tr("Animate To"), this, [this, s] { m_session->animate(currentLayer(), s); });
            m.addAction(tr("Jump To"), this, [this, s] { m_session->jump(currentLayer(), s); });
            m.addAction(tr("Rename"), this, [this, it] { m_states->editItem(it); });
            m.addAction(theme::icon(QStringLiteral("trash")), tr("Delete State"), this, &TransitionLogicDock::deleteState);
        } else if (it) {
            m.addAction(tr("Take Out"), this, [this] { m_session->animate(currentLayer(), QStringLiteral("O")); });
        }
        m.exec(m_states->viewport()->mapToGlobal(p));
    });
    rebuildLayers();
    rebuildScenes();
}

void TransitionLogicDock::setScene(const QString &scene)
{
    if (scene == m_session->scene())
        return;
    m_session->setScene(scene);
    m_status->clear();
    refresh();
}

void TransitionLogicDock::setActive(bool on)
{
    const bool was = m_active;
    m_active = on;
    m_session->setFollowing(on);
    if (on && !was)
        refresh();
}

void TransitionLogicDock::follow(SceneSession *tree, anim::StageSession *stage)
{
    m_session->followEditor(tree, stage);
}

void TransitionLogicDock::rebuildLayersWhenIdle()
{
    // A read that comes while a name is being edited in a list waits for the editor to close.
    if (editing(m_layers) || editing(m_states)) {
        QTimer::singleShot(250, this, &TransitionLogicDock::rebuildLayersWhenIdle);
        return;
    }
    rebuildLayers();
}

void TransitionLogicDock::rebuildStatesWhenIdle()
{
    if (editing(m_layers) || editing(m_states)) {
        QTimer::singleShot(250, this, &TransitionLogicDock::rebuildStatesWhenIdle);
        return;
    }
    rebuildStates();
}

void TransitionLogicDock::refresh()
{
    if (!m_active || m_session->scene().isEmpty())
        return;
    m_session->refresh([this] { m_session->refreshScenes(); });
}

QString TransitionLogicDock::currentLayer() const
{
    const QListWidgetItem *it = m_layers->currentItem();
    return it ? it->data(kNameRole).toString() : QString();
}

QString TransitionLogicDock::currentState() const
{
    const QListWidgetItem *it = m_states->currentItem();
    return it ? it->data(kNameRole).toString() : QString();
}

void TransitionLogicDock::selectLayer(const QString &name)
{
    for (int i = 0; i < m_layers->count(); ++i)
        if (m_layers->item(i)->data(kNameRole).toString() == name)
            m_layers->setCurrentRow(i);
}

void TransitionLogicDock::selectState(const QString &name)
{
    for (int i = 0; i < m_states->count(); ++i)
        if (m_states->item(i)->data(kNameRole).toString() == name)
            m_states->setCurrentRow(i);
}

QString TransitionLogicDock::statusText() const
{
    return m_status->text();
}

void TransitionLogicDock::showMessage(const QString &text, bool error)
{
    QPalette p = m_status->palette();
    p.setColor(QPalette::WindowText, error ? QColor(0xe0, 0x5a, 0x5a) : theme::kTextDim);
    m_status->setPalette(p);
    m_status->setText(text);
}

void TransitionLogicDock::rebuildLayers()
{
    const QString want = m_wantLayer.isEmpty() ? currentLayer() : m_wantLayer;
    // The layer's container: a layer renamed in the scene tree stays selected.
    const QListWidgetItem *cur = m_layers->currentItem();
    const int wantContainer = cur ? cur->data(kContainerRole).toInt() : 0;
    m_rebuilding = true;
    m_layers->clear();
    for (const tl::TlLayer &l : m_session->layers()) {
        auto *it = new QListWidgetItem(theme::icon(QStringLiteral("function-plugin")), l.name, m_layers);
        it->setData(kNameRole, l.name);
        it->setData(kContainerRole, l.container);
        it->setFlags(it->flags() | Qt::ItemIsEditable);
        if (l.director.isEmpty())
            it->setToolTip(tr("This layer has no director of its name: add one on the stage, or delete and add the layer again."));
    }
    int row = -1;
    for (int i = 0; i < m_layers->count(); ++i)
        if (m_layers->item(i)->data(kNameRole).toString() == want)
            row = i;
    for (int i = 0; row < 0 && wantContainer && i < m_layers->count(); ++i)
        if (m_layers->item(i)->data(kContainerRole).toInt() == wantContainer) {
            row = i;
            m_wantLayer = m_layers->item(i)->data(kNameRole).toString();
        }
    if (row < 0 && m_layers->count())
        row = 0;
    m_layers->setCurrentRow(row);
    m_rebuilding = false;
    if (m_session->scene().isEmpty())
        m_master->setText(tr("No scene"));
    else if (m_session->masterPath().isEmpty())
        m_master->setText(tr("Background scene: not saved yet"));
    else
        m_master->setText(tr("Background scene: %1").arg(m_session->masterPath()));
    rebuildStates();
}

void TransitionLogicDock::rebuildStates()
{
    const tl::TlLayer *l = m_session->layer(currentLayer());
    const QString want = m_wantState.isEmpty() ? currentState() : m_wantState;
    m_rebuilding = true;
    m_states->clear();
    if (l) {
        const QString cur = m_session->currentState(l->name);
        for (const QString &s : l->stateNames()) {
            auto *it = new QListWidgetItem(s == QLatin1String("O") ? tr("O (out)") : s, m_states);
            it->setData(kNameRole, s);
            if (s != QLatin1String("O"))
                it->setFlags(it->flags() | Qt::ItemIsEditable);
            QStringList times;
            for (const tl::TlEvent &e : l->events)
                if (e.isStop() && e.name == s)
                    times << QString::number(e.time, 'f', 2);
            it->setToolTip(tr("Stop at %1 s on director %2").arg(times.join(QStringLiteral(", ")), l->name));
            if (s == cur) {
                QFont f = it->font();
                f.setBold(true);
                it->setFont(f);
            }
        }
    }
    int row = -1;
    for (int i = 0; i < m_states->count(); ++i)
        if (m_states->item(i)->data(kNameRole).toString() == want)
            row = i;
    m_states->setCurrentRow(row);
    m_rebuilding = false;
    m_graph->setLayer(l, l ? m_session->currentState(l->name) : QString());
    updateButtons();
}

void TransitionLogicDock::rebuildScenes()
{
    const QListWidgetItem *cur = m_scenes->currentItem();
    const QString want = cur ? cur->data(kNameRole).toString() : QString();
    m_scenes->clear();
    for (const tl::TlScene &s : m_session->scenes()) {
        QString text = s.name;
        if (s.kind == tl::SceneKind::Valid)
            text += QStringLiteral("   %1 · %2").arg(s.layer, s.state);
        auto *it = new QListWidgetItem(theme::icon(QStringLiteral("scene")), text, m_scenes);
        it->setData(kNameRole, s.name);
        it->setForeground(kindColour(s.kind));
        if (s.kind == tl::SceneKind::Unknown) {
            QFont f = it->font();
            f.setItalic(true);
            it->setFont(f);
        }
        QString tip;
        switch (s.kind) {
        case tl::SceneKind::Valid:
            tip = tr("Object scene of layer \"%1\", state \"%2\". Click to take it.").arg(s.layer, s.state);
            break;
        case tl::SceneKind::Unsuitable:
            tip = tr("An object scene that does not fit this background scene: %1").arg(s.reason);
            break;
        case tl::SceneKind::Legacy:
            tip = tr("An object scene of the older kind, not supported here: %1").arg(s.reason);
            break;
        case tl::SceneKind::Unrelated:
            tip = tr("Not an object scene: %1").arg(s.reason);
            break;
        case tl::SceneKind::Unknown:
            tip = s.reason.isEmpty() ? tr("Reading…") : s.reason;
            break;
        }
        it->setToolTip(tip);
        if (s.name == want)
            m_scenes->setCurrentItem(it);
    }
    updateButtons();
}

void TransitionLogicDock::updateButtons()
{
    const bool scene = !m_session->scene().isEmpty();
    const QString layer = currentLayer(), state = currentState();
    m_addLayer->setEnabled(scene);
    m_delLayer->setEnabled(!layer.isEmpty());
    m_addState->setEnabled(m_session->layer(layer) && !m_session->layer(layer)->director.isEmpty());
    m_delState->setEnabled(!state.isEmpty() && state != QLatin1String("O"));
    m_check->setEnabled(m_scenes->currentItem() != nullptr);
    m_newObject->setEnabled(!layer.isEmpty() && !state.isEmpty() && !m_session->masterPath().isEmpty());
    m_newObject->setToolTip(m_session->masterPath().isEmpty()
                                ? tr("Create an object scene (save the background scene first: object scenes go into its folder)")
                                : tr("Create an object scene for the selected layer and state"));
}

void TransitionLogicDock::addLayer()
{
    bool ok = false;
    const QString name = QInputDialog::getText(this, tr("Add Layer"),
                                               tr("Layer name (also the name of its container and its director):"),
                                               QLineEdit::Normal, QString(), &ok);
    if (!ok || name.trimmed().isEmpty())
        return;
    m_wantLayer = tl::validName(name);
    m_wantState.clear();
    m_session->addLayer(name);
}

void TransitionLogicDock::deleteLayer()
{
    const QString l = currentLayer();
    if (l.isEmpty())
        return;
    if (QMessageBox::question(this, tr("Delete Layer"),
                              tr("Delete layer \"%1\" with its container, its director and the directors of its Toggle?").arg(l))
        != QMessageBox::Yes)
        return;
    m_wantLayer.clear();
    m_session->deleteLayer(l);
}

void TransitionLogicDock::addState()
{
    const QString l = currentLayer();
    if (l.isEmpty())
        return;
    bool ok = false;
    const QString name = QInputDialog::getText(this, tr("Add State"),
                                               tr("State name (a stop on director \"%1\"; \"O\" is the out state):").arg(l),
                                               QLineEdit::Normal, QString(), &ok);
    if (!ok || name.trimmed().isEmpty())
        return;
    m_wantState = tl::validName(name);
    m_session->addState(l, name);
}

void TransitionLogicDock::deleteState()
{
    const QString l = currentLayer(), s = currentState();
    if (l.isEmpty() || s.isEmpty() || s == QLatin1String("O"))
        return;
    m_wantState.clear();
    m_session->deleteState(l, s);
}

void TransitionLogicDock::layerRenamed(QListWidgetItem *it)
{
    if (m_rebuilding || !it)
        return;
    const QString old = it->data(kNameRole).toString(), now = it->text().trimmed();
    if (now == old)
        return;
    m_wantLayer = tl::validName(now);
    m_session->renameLayer(old, now, [this, old](bool ok, const QString &) {
        if (!ok) {
            m_wantLayer = old;
            rebuildLayers();
        }
    });
}

void TransitionLogicDock::stateRenamed(QListWidgetItem *it)
{
    if (m_rebuilding || !it)
        return;
    const QString old = it->data(kNameRole).toString(), now = it->text().trimmed();
    if (now == old)
        return;
    m_wantState = tl::validName(now);
    m_session->renameState(currentLayer(), old, now, [this, old](bool ok, const QString &) {
        if (!ok) {
            m_wantState = old;
            rebuildStates();
        }
    });
}

void TransitionLogicDock::createObjectScene()
{
    const QString l = currentLayer(), s = currentState();
    if (l.isEmpty() || s.isEmpty())
        return;
    bool ok = false;
    const QString name = QInputDialog::getText(this, tr("Create Object Scene"),
                                               tr("Name of the new scene in %1 (layer \"%2\", state \"%3\"):").arg(m_session->folder(), l, s),
                                               QLineEdit::Normal, QStringLiteral("%1_%2").arg(l, s), &ok);
    if (!ok || name.trimmed().isEmpty())
        return;
    m_session->createObjectScene(l, s, name);
}

void TransitionLogicDock::checkScene()
{
    const QListWidgetItem *it = m_scenes->currentItem();
    if (!it)
        return;
    m_session->checkScene(it->data(kNameRole).toString(), [this](const tl::TlScene &s) {
        if (s.kind == tl::SceneKind::Valid)
            showMessage(tr("\"%1\" is an object scene of layer \"%2\", state \"%3\".").arg(s.name, s.layer, s.state), false);
        else
            showMessage(tr("\"%1\": %2").arg(s.name, s.reason), s.kind != tl::SceneKind::Unrelated);
    });
}

// ---------------------------------------------------------------------------
// StateGraph

namespace tl {

StateGraph::StateGraph(QWidget *parent)
    : QWidget(parent)
{
    setMouseTracking(true);
    setToolTip(tr("Click a state to animate the layer to it, Shift+click to jump to it. Arcs are the transitions."));
}

void StateGraph::setLayer(const TlLayer *layer, const QString &current)
{
    m_states = layer ? layer->stateNames() : QStringList();
    m_edges = layer ? transitions(layer->events) : QList<QPair<QString, QString>>();
    m_current = current;
    update();
}

double StateGraph::radius() const
{
    const int n = std::max<int>(1, int(m_states.size()));
    return std::clamp(width() / (n * 3.0), 9.0, 22.0);
}

QPointF StateGraph::nodeCentre(const QString &state) const
{
    const int i = int(m_states.indexOf(state));
    if (i < 0)
        return {};
    const int n = int(m_states.size());
    const double step = double(width()) / n;
    // The row low in the widget, the names under it, the arcs above.
    return {step * (i + 0.5), height() - radius() - fontMetrics().height() - 8};
}

QString StateGraph::nodeAt(const QPointF &p) const
{
    const double r = radius() + 3;
    for (const QString &s : m_states) {
        const QPointF c = nodeCentre(s);
        if (std::hypot(p.x() - c.x(), p.y() - c.y()) <= r)
            return s;
    }
    return {};
}

void StateGraph::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), theme::kBase);
    if (m_states.isEmpty()) {
        p.setPen(theme::kTextDim);
        p.drawText(rect(), Qt::AlignCenter | Qt::TextWordWrap, tr("Select a layer to see its states"));
        return;
    }
    const double r = radius();
    // Transitions: arcs above the row, from the earlier state to the later one.
    for (const auto &e : std::as_const(m_edges)) {
        QPointF a = nodeCentre(e.first), b = nodeCentre(e.second);
        if (a.x() > b.x())
            std::swap(a, b);
        const bool live = e.first == m_current || e.second == m_current;
        QPen pen(live ? theme::kAccent : theme::kTextDim, live ? 1.6 : 1.1);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        const double h = std::min((b.x() - a.x()) * 0.45, a.y() - r - 8);
        QPainterPath path(QPointF(a.x(), a.y() - r));
        path.cubicTo(QPointF(a.x(), a.y() - r - h), QPointF(b.x(), b.y() - r - h), QPointF(b.x(), b.y() - r));
        p.drawPath(path);
    }
    QFont f = font();
    for (const QString &s : std::as_const(m_states)) {
        const QPointF c = nodeCentre(s);
        const bool cur = s == m_current;
        const bool canGo = cur || std::any_of(m_edges.cbegin(), m_edges.cend(), [&](const auto &e) {
            return (e.first == m_current && e.second == s) || (e.second == m_current && e.first == s);
        });
        p.setPen(QPen(s == m_hover ? theme::kSelection : (canGo ? theme::kAccent : theme::kTextDim), cur ? 2.0 : 1.3));
        p.setBrush(cur ? theme::kAccent.darker(160) : theme::kPanel);
        p.drawEllipse(c, r, r);
        f.setBold(cur);
        p.setFont(f);
        p.setPen(theme::kText);
        const QRectF box(c.x() - r * 2.5, c.y() + r + 2, r * 5, p.fontMetrics().height());
        p.drawText(box, Qt::AlignHCenter | Qt::AlignTop, p.fontMetrics().elidedText(s, Qt::ElideRight, int(box.width())));
    }
}

void StateGraph::mousePressEvent(QMouseEvent *e)
{
    const QString s = nodeAt(e->position());
    if (!s.isEmpty() && e->button() == Qt::LeftButton)
        emit stateClicked(s, e->modifiers() & Qt::ShiftModifier);
}

void StateGraph::mouseMoveEvent(QMouseEvent *e)
{
    const QString s = nodeAt(e->position());
    if (s != m_hover) {
        m_hover = s;
        setCursor(s.isEmpty() ? Qt::ArrowCursor : Qt::PointingHandCursor);
        update();
    }
}

void StateGraph::leaveEvent(QEvent *)
{
    m_hover.clear();
    update();
}

} // namespace tl

} // namespace obc
