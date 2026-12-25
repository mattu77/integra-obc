// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 INTEGRA Mateusz Ryczko
//
// Transition Logic templates of OBC Control (specs/control/README.md CT§12, after
// specs/plugins/transition-logic.md TL§3.2, §6.4): a Template action whose ControlObject has
// Transition Logic on is played into a layer of its master scene with Toggle. Pure functions:
// the stored TL data of an action, the command sequences of each verb and the commands that
// follow a reply (the master reset, the loaded copy's containers, the field SETs). Only Viz
// Engine commands (CT§1).
#pragma once

#include "ControlProject.h"

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

namespace obc::control::tl {

inline const QString kOut = QStringLiteral("O");
// The renderer layer of a master (TL§6.5; TL-Q13 open).
inline const QString kRendererLayer = QStringLiteral("MAIN_LAYER");

// An event of a layer director (TL§1.3): stops are the states; tags and pauses separate them.
struct Event
{
    QString name;
    QString type; // STOP, LOCAL_STOP, TAG, PAUSE
    double time = 0;
    bool isStop() const { return type == QLatin1String("STOP") || type == QLatin1String("LOCAL_STOP"); }
    bool operator==(const Event &o) const { return name == o.name && type == o.type && qFuzzyCompare(time + 1, o.time + 1); }
};

// `data.tl` of a Template action (CT§12.1).
struct Info
{
    bool on = false;          // the ControlObject's trio_loadable
    QString layer;            // its layer identifier
    QString state;            // its state identifier
    QString background;       // its background scene ("" = default)
    QString master;           // "folder/name" of the master
    bool cancelContinues = false;
    QStringList layers;       // the master's Toggle layers (when read)
    QList<Event> events;      // the layer director's events in time order (when read)
    QJsonObject extra;        // unknown keys

    QStringList stateNames() const; // the stops, each name once
    QJsonObject toJson() const;
    static Info fromJson(const QJsonObject &o);
};

Info info(const Action &a);
void setInfo(Action &a, const Info &i);
void clearInfo(Action &a);
// A Template action with Transition Logic on.
bool isTlTemplate(const Action &a);

// The master of an object scene (TL§1.1, CT§12.1): the object scene's folder and `background`
// (empty = `default`). Empty with `error` when the scene is not given by a path.
QString masterPath(const QString &objectScene, const QString &background, QString *error = nullptr);
// `SCENE*/folder/name` (TL§1.6 [V]); a uuid is kept as `SCENE*<uuid>`.
QString objectLocation(const QString &scene);
// `RENDERER*MAIN_LAYER*TREE*$<L>*FUNCTION*Toggle`, `RENDERER*MAIN_LAYER*STAGE*DIRECTOR*$<L>`.
QString toggleLocation(const QString &layer);
QString directorLocation(const QString &layer);
// TL§1.4: the pair must be neighbours among all events (tags and pauses separate), either way.
bool canAnimate(const QList<Event> &events, const QString &from, const QString &to);
// The problems found at Read fields (CT§12.1): unknown layer, unknown state, a state that cannot
// be reached from `O` or not back. Empty = fine (or not read).
QStringList problems(const Info &i);
// "TL · <layer> · <state>" for tiles and lists.
QString summary(const Info &i);

// --- the sequences (CT§12.2) ---------------------------------------------------------------
// `RENDERER*MAIN_LAYER SET_OBJECT <M>` and the tree read whose reply resets the layers.
QStringList masterCommands(const QString &master);
// The take: object SET, (when fields have values) the tree read whose reply leads to the field
// SETs, then GOTO_TRIO or SHOW + switch.
QStringList takeCommands(const Action &a, const QString &from);
QStringList animateCommands(const QString &layer, const QString &from, const QString &to);
QStringList outCommands(const QString &layer, const QString &from);
QStringList continueCommands(const QString &layer);
// Update: the tree read only (the field SETs follow on `current`); empty with `error` without
// values.
QStringList updateCommands(const Action &a, QString *error = nullptr);
// Whether the action has a field value that a take can set (a value and a target).
bool hasFieldSets(const Action &a);

// The tree read of the layer scene (also the first step of every field part).
QString treeRead();
// From `RENDERER*MAIN_LAYER*TREE GET_EX` of the master: the reset of every Toggle layer
// (`#t*FUNCTION*Toggle*reset INVOKE`, `D SHOW $O`); `layers` gets their names.
QStringList resetCommands(const QString &treeReply, QStringList *layers = nullptr);
// From the same reply: the handle of the container named `side` (`other` / `current`) two
// levels below the Toggle container of `layer`; empty when there is none.
QString sideHandle(const QString &treeReply, const QString &layer, const QString &side);
// `#o*SUBSCENE*TREE GET`.
QString copyTreeRead(const QString &sideHandle);
// From the copy's tree: `<#c>*<property> SET <value>` per field with a value and a target, in
// field order; `error` when a field's container is not in the copy.
QStringList fieldSets(const Action &a, const QString &copyTreeReply, QString *error);

// The step of a running TL job (EngineConnection::StepFn): the reply-dependent commands.
struct Steps
{
    bool resetPending = false; // the next tree read is the master's reset
    QString side = QStringLiteral("other");
    QString layer;
    Action action;
    QStringList layersFound; // the master's layers (the reset)
    void step(const QString &command, const QString &reply, QStringList *next, QString *error);
};

} // namespace obc::control::tl
