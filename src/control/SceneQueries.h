// Reads OBC Control needs from an engine while the operator builds actions
// (specs/control/README.md CT§4 Director, CT§6): the directors of a scene and the
// stop / tag names of each, with Viz commands only (PO§4):
//   scene given:  `SCENE LOAD <S>` → `#h` (PO-20: into memory, on no layer),
//                 `#h*STAGE GET_ALL_DIRECTORS` (PO-64, A§2.1);
//   no scene:     `RENDERER*<L>*STAGE GET_ALL_DIRECTORS` (the scene on that layer, PO-46);
//   per director: `#d*EVENT GET` (A§7: id, time, type per event), then
//                 `#d*EVENT_CHANNEL*KEYN*<i>*DATA GET` for the names (ST-13).
// The engine asked is the Preview channel's first connected engine, else the
// Program channel's.
//
// C2 (CT§5, §6): the container tree of a scene for *Pick…* and a template's fields:
//   tree:         `SCENE LOAD <S>` → `#h`, `#h*TREE GET_EX 1 1 0 1` (NC T-01: the
//                 containers in pre-order with their properties); no scene:
//                 `RENDERER*<L>*TREE GET_EX 1 1 0 1`;
//   template:     the tree as above when no ControlObject container is given (the
//                 first container in tree order with `FUNCTION*ControlObject`), then
//                 `<CO>*in SET LIST` + `<CO>*result GET` (PCT§2.2, one job) and per
//                 field `<CO>*in SET ON <id> GET` + `<CO>*result GET` (its value).
#pragma once

#include "ControlExecutor.h"
#include "TemplateFields.h"
#include "TlTemplate.h"

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>

namespace obc::control {

struct DirectorInfo
{
    QString handle; // "#33054"
    QString path;   // director-only index path "1/0"
    QString name;   // as the Director action stores it: "Alpha"; a sub-director "$Alpha$Sub"
    int depth = 0;  // 0 = top level
    QStringList stops; // STOP / LOCAL_STOP event names, in time order
    QStringList tags;  // TAG event names
};

// `{#33052 0 Default} {#33054 1 Alpha} {#33157 1/0 Alpha$Sub}` (A§2.1).
QList<DirectorInfo> parseAllDirectors(const QString &reply);
// `{33764 1.000 0 33765 2.000 1 }` → 2 (the number of id/time/type triples).
int parseEventCount(const QString &reply);
// `KEYFRAME CKeyframeEvent {name} 4.4  PAUSE   NORMAL   0.5` → name, type.
bool parseEventKey(const QString &reply, QString *name, QString *type);

// The engine to ask: the Preview channel's first connected engine, else the
// Program channel's; nullptr (and `why`) when none is connected.
EngineConnection *queryEngine(const EnginePool *pool, QString *why = nullptr);

struct DirectorList
{
    bool ok = false;
    QString error;  // when !ok
    QString engine; // the engine's name
    QString source; // the scene handle or `RENDERER*<L>`
    QList<DirectorInfo> directors;
};

// Reads the directors of `scene` (any form scenePath() takes; empty = the scene on
// `layer` of the engine) with their stop / tag names. `done` is called once, in
// the context of `ctx` (not when `ctx` is gone).
void readDirectors(EnginePool *pool, const QString &scene, const QString &layer, QObject *ctx,
                   std::function<void(const DirectorList &)> done);

// One container of a scene tree (NC T-01 / T-03 rows).
struct TreeNode
{
    QString path;      // index path "1/2"
    QString handle;    // "#10211"
    QString name;
    QStringList names; // the name path from the root: {"Group", "Title"}
    int depth = 0;
    QStringList functions; // the container's function plugins ("ControlObject", "Omo")
    bool hasGeometry = false;
};

// ` {1 10205 Group 1 0 {1 0 #10205*TRANSFORMATION #10205*FUNCTION*ControlObject}} …`
// (GET_EX) or ` {1 10205 Group 1} {1/1 10207 Omo}` (TREE GET).
QList<TreeNode> parseTree(const QString &reply);

struct SceneTree
{
    bool ok = false;
    QString error;
    QString engine;
    QString source; // the scene handle or `RENDERER*<L>`
    QList<TreeNode> nodes;
};

// Reads the container tree of `scene` (empty = the scene on `layer`).
void readTree(EnginePool *pool, const QString &scene, const QString &layer, QObject *ctx,
              std::function<void(const SceneTree &)> done);

struct TemplateRead
{
    bool ok = false;
    QString error;
    QString engine;
    QStringList controlObject; // the container's name path
    QList<TemplateField> fields;
    QHash<QString, QString> values; // the scene's current value per field id (ON <id> GET)
    QString description;            // the ControlObject's `description` parameter
    // CT§12.1: the ControlObject's Transition Logic parameters and, when it is on, the master's
    // layers and the layer director's events; `tlError` when the master could not be read.
    tl::Info tl;
    QString tlError;
};

// Stores what *Read fields* read into a Template action (CT§5, §12.1): the ControlObject path
// when it had none, the fields, values (the action's own for fields still listed, the scene's
// for new ones), the scene values for *Reset to scene values* and the Transition Logic data.
void applyTemplateRead(Action &a, const TemplateRead &r);
// The editor's line after a read ("3 fields of $object read from Local.").
QString templateReadStatus(const TemplateRead &r);
// The Transition Logic line of a template (CT§12.1): layer, state, master and the problems, as
// rich text; empty when it is not a TL template.
QString tlStatusHtml(const Action &a);

// `KEYFRAME CKeyframeEvent {name} 4.4  PAUSE …` → name, time, type.
bool parseEventKeyFull(const QString &reply, QString *name, double *time, QString *type);
// CT§12.1: a LIST location `#<h>*<property>` as the field's target: the container's name path
// (from `nodes`, the object scene's tree) and the property (V4 `GEOM*FUSION_TEXT*UTF8_TEXT` →
// `GEOM*UTF8_TEXT`). False when the location has no handle of the tree.
bool fieldTarget(const QString &location, const QList<TreeNode> &nodes, QStringList *names, QString *property);

// Discovers a template (CT§5 *Read fields*): `controlObject` empty = the first container
// with a ControlObject. Never touches a layer.
void readTemplate(EnginePool *pool, const QString &scene, const QStringList &controlObject, QObject *ctx,
                  std::function<void(const TemplateRead &)> done);

} // namespace obc::control
