// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 INTEGRA Mateusz Ryczko
//
// "Transition Logic" (specs/plugins/transition-logic.md TL§4, §6.3): builds and tests the background
// scene of a Transition Logic design. Layers (containers with Toggle and their director), the
// states of a layer (the stops of its director), the scenes of the background scene's folder with
// their fit, and the state graph of a layer to play its transitions. An added dock, hidden by
// default, listed in the Docks menu. Every command it sends is one the original renderer knows.
#pragma once

#include "model/TransitionLogic.h"

#include <QWidget>

class QLabel;
class QListWidget;
class QListWidgetItem;
class QToolButton;

namespace obc {

class CommandBackend;
class SceneSession;

namespace anim {
class StageSession;
}

namespace tl {
class StateGraph;
}

class TransitionLogicDock : public QWidget
{
    Q_OBJECT
public:
    explicit TransitionLogicDock(CommandBackend *link, QWidget *parent = nullptr);

    tl::Session *session() { return m_session; }
    // The scene on the editor (empty = none) and a new read of it.
    void setScene(const QString &scene);
    void refresh();
    // The dock is shown: reads are made only while it is.
    void setActive(bool on);
    // Follows the editor's scene tree and stage: their edits, undo / redo and the layer
    // directors' times (§6.5b). Either may be null.
    void follow(SceneSession *tree, anim::StageSession *stage);

    QString currentLayer() const;
    QString currentState() const;
    void selectLayer(const QString &name);
    void selectState(const QString &name);
    QListWidget *layerList() const { return m_layers; }
    QListWidget *stateList() const { return m_states; }
    QListWidget *sceneList() const { return m_scenes; }
    tl::StateGraph *graph() const { return m_graph; }
    QString statusText() const;

signals:
    // The scene was changed by the dock (tree, stage): the other views read it again.
    void sceneEdited();
    // A director moved: the stage shows the new times.
    void played();

private:
    void rebuildLayers();
    void rebuildStates();
    void rebuildLayersWhenIdle();
    void rebuildStatesWhenIdle();
    void rebuildScenes();
    void updateButtons();
    void showMessage(const QString &text, bool error);
    void addLayer();
    void deleteLayer();
    void addState();
    void deleteState();
    void createObjectScene();
    void checkScene();
    void layerRenamed(QListWidgetItem *it);
    void stateRenamed(QListWidgetItem *it);

    tl::Session *m_session = nullptr;
    QListWidget *m_layers = nullptr, *m_states = nullptr, *m_scenes = nullptr;
    tl::StateGraph *m_graph = nullptr;
    QToolButton *m_addLayer = nullptr, *m_delLayer = nullptr, *m_addState = nullptr, *m_delState = nullptr;
    QToolButton *m_check = nullptr, *m_newObject = nullptr;
    QLabel *m_status = nullptr, *m_master = nullptr;
    bool m_active = false;
    bool m_rebuilding = false;
    QString m_wantLayer, m_wantState;
};

namespace tl {

// The states of a layer as nodes in time order, its transitions as arcs between them. Click:
// animate to the state; Shift+click: jump.
class StateGraph : public QWidget
{
    Q_OBJECT
public:
    explicit StateGraph(QWidget *parent = nullptr);
    void setLayer(const TlLayer *layer, const QString &current);
    QSize sizeHint() const override { return {320, 120}; }
    QSize minimumSizeHint() const override { return {120, 80}; }
    // The node's centre (tests, pictures); null point = no such state.
    QPointF nodeCentre(const QString &state) const;

signals:
    void stateClicked(const QString &state, bool jump);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void leaveEvent(QEvent *) override;

private:
    QString nodeAt(const QPointF &p) const;
    double radius() const;

    QStringList m_states;
    QList<QPair<QString, QString>> m_edges;
    QString m_current, m_hover;
};

} // namespace tl

} // namespace obc
