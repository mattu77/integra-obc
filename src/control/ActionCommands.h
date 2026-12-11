// The Viz command sequences of OBC Control's action types (specs/control/README.md
// CT§4, §5): which verbs a type supports, the commands each verb sends and the
// commands that depend on a reply (followUp). Pure functions, so the sequences
// are tested without an engine (CT§10).
#pragma once

#include "ControlProject.h"

#include <QString>
#include <QStringList>

namespace obc::control {

// True when `v` does something for `a` (Preview: when Execute does). A group
// supports a verb when one of its children does (Execute: when it has children).
bool supports(const Action &a, Verb v);

// The commands of `v` (Preview counts as Execute) for an action that is not a
// group, without request ids. Empty with `error` set when the action cannot
// run (no scene, an unsupported verb …).
QStringList commandsFor(const Action &a, Verb v, QString *error = nullptr);

// The commands that follow one reply of a running verb (CT§4 TOGGLE, Text, §5): an
// empty result for most commands. `commands` are sent next (before the rest of the
// verb's list); `error` fails the verb there.
//   Visibility TOGGLE: `<C>*ACTIVE GET` → `<C>*ACTIVE SET <the other state>`;
//   Text: `<C>*GEOM*OBJECT_TYPE GET` → `…*GEOM*UTF8_TEXT SET <t>` (`FusionText`, V4)
//         or `…*GEOM*TEXT SET <t>` (classic);
//   Template: a non-empty answer to `<CO>*error GET` is the error.
struct FollowUp
{
    QStringList commands;
    QString error;
};
FollowUp followUp(const Action &a, Verb v, const QString &command, const QString &reply);

// A short description of what the action does, for the tile (`Text · $Group$Title`).
QString summary(const Action &a);

// Container paths (CT§4 `<C>`): stored as a list of names (`data.container`, a
// template's `data.controlObject`), sent as the name path `$a$b` below `TREE`.
QStringList containerNames(const Action &a, const char *key = "container");
void setContainerNames(Action &a, const QStringList &names, const char *key = "container");
QString containerPathText(const QStringList &names); // "$a$b"
// What the user typed: `$a$b`, `a/b`, `a$b`, `$a*$b` → {a, b}.
QStringList parseContainerPath(const QString &typed);
// `RENDERER*<L>*TREE*$a$b`; empty without names.
QString containerLocation(const QString &layer, const QStringList &names);

// `IMAGE*<folder>/<name>` from `folder/name`, `/folder/name`, `IMAGE*/folder/name`;
// a uuid (`<…>`) is kept.
QString imagePath(const QString &typed);

// `SCENE*<folder>/<name>` from what the user typed: `folder/name`, `/folder/name`,
// `SCENE*/folder/name`; a uuid (`<…>`) or a handle (`#n`) is kept.
QString scenePath(const QString &typed);

// An argument as the engine's tokenizer reads it: bare when safe, else "…" with " and \ escaped.
QString quoteArg(const QString &arg);

// The layer word of an action ("MAIN_LAYER" when unset), for on-air bookkeeping.
QString layerOf(const Action &a);
// True when a successful `v` puts the action's scene on its layer (Scene Loader take,
// Template with *Load scene on Execute*).
bool takesLayer(const Action &a, Verb v);
// The layers a successful `v` empties: the Out of a Scene Loader / Template (its
// layer), a Scene Out's Execute (its layer or all three), Cleanup Renderer (all three).
QStringList clearedLayers(const Action &a, Verb v);

// Cleanup Renderer (notes C2.1): empties the three layers, then frees what is no
// longer used (PO-25: scenes not on a layer, their geometries, materials, images and
// fonts; the path cache), so the next load reads every scene from storage again.
QStringList cleanupCommands();

// The icon of an action type (`:/icons/<name>.svg`: tiles, the editor's type list,
// group lists, the web panel).
QString actionIconName(ActionType t);
// The icon of a Director operation (START play, STOP stop, CONTINUE continue, …).
QString directorOpIconName(const QString &op);

} // namespace obc::control
