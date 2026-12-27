// Builders for the exact command texts of scene tree editing
// (specs/protocol/scene-tree-commands.md). Pure functions, no I/O; the
// sequences that combine them live in SceneSession.
#pragma once

#include <QList>
#include <QString>
#include <QStringList>

#include <functional>

class QObject;

namespace obc {

class CommandBackend;

// Insert positions for TREE CREATE / MOVE / COPY (§4.1).
enum class TreePos { Top, Bottom, Right, Left };
QString treePosWord(TreePos p); // TOP, BOTTOM, RIGHT, LEFT

// What can be added to a container as a property (§5.1).
struct PropertySource {
    // MediaAsset: a Live or Clip channel `BUILT_IN*IMAGE*LIVE<n>` / `…*CLIP<n>` (LI§2.1, CL§1.4), applied as a texture.
    // Shader: a classic shader plugin `BUILT_IN*SHADER*<Name>` (specs/plugins/shaders.md PSH§2.5).
    enum class Kind { Geometry, Function, Shader, RendererShader, BuiltIn, MaterialDefinition, MediaAsset, Unsupported };
    Kind kind = Kind::Unsupported;
    QString id;          // catalogue id: "BUILT_IN*GEOM*Cube", "BUILT_IN*FUNCTION*BoundingBox", "ALPHA",
                         // "MATERIAL_DEFINITION*RenderSystemMaterialPBR"
    QString displayName; // optional; used for tooltips only

    // Classifies a catalogue id (see PluginCatalog).
    static PropertySource fromId(const QString &id, const QString &displayName = {});
    bool valid() const { return kind != Kind::Unsupported && !id.isEmpty(); }
    // Undo label as the original GUI writes it: "Add Cube", "Add BoundingBox",
    // "Add Alpha", "Add Global Illum Settings", "Add PBR Material".
    QString undoLabel() const;
};

// Parsed `@UNDOREDO*STACK GET` (§3.2): position = number of steps that can be
// undone; labels = all recorded steps, oldest first.
struct UndoStackState {
    int position = 0;
    QStringList labels;
    bool canUndo() const { return position > 0; }
    bool canRedo() const { return position < labels.size(); }
    QString undoLabel() const { return canUndo() ? labels.value(position - 1) : QString(); }
    QString redoLabel() const { return canRedo() ? labels.value(position) : QString(); }
    static UndoStackState parse(const QString &payload);
    bool operator==(const UndoStackState &o) const { return position == o.position && labels == o.labels; }
};

// Parsed `@UNDOREDO*STATE GET` (E§1.1): `<canUndo> <canRedo>  {<undo text>}  {<redo text>}`.
// The undo text may carry the object name in front ("bb Position X"); use it
// for tooltips only.
struct UndoStateInfo {
    bool canUndo = false;
    bool canRedo = false;
    QString undoText;
    QString redoText;
    static UndoStateInfo parse(const QString &payload);
};

// Classes named by an UNDO / REDO / STACK GOTO reply (P§2.3, E§1.2):
// `{SCENETREE #S*TREE {}} {CONTAINER #c {#c}}` -> {"SCENETREE", "CONTAINER"}.
QStringList undoReplyClasses(const QString &payload);

namespace cmd {

QString loc(int handle); // "#4114"

// Undo brackets (§3.1)
QString beginTree(const QString &label);   // @UNDOREDO BEGIN_TREE_OPERATION "Create Containers" | Group
QString endTree();                         // @UNDOREDO END_TREE_OPERATION
QString rememberStart(const QStringList &locations, const QString &label); // …REMEMBER_START #a #b  &<label
QString rememberEnd();
QString stackGet();
QString undo();
QString redo();
QString stackGoto(int position); // @UNDOREDO*STACK GOTO <n> (E§1.2; one integer)
QString stateGet();               // @UNDOREDO*STATE GET
QString objectTypeGet(int handle); // #c*OBJECT_TYPE GET (clipboard validity, E§2.5)
QString instancePush(const QString &instance);
QString instancePop(const QString &instance);

// Reading
QString treeGetEx(const QString &scene); // #S*TREE GET_EX 1 1 0 1
QString dataEx(int handle);              // #c*DATA_EX GET 1
QString shaderGet(int handle);           // #c*SHADER GET -> #c*SHADER*<Name> (PSH§2.5)
QString shaderClassOf(const QString &reply); // "#c*SHADER*SoftMask" -> "SoftMask"; empty without shader
QString editedObjectsGet(const QString &scene);
QString editedObjectGet(const QString &scene);

// Structure (§4)
QString treeCreate(const QString &scene, TreePos pos, int target = 0);
QString treeMove(const QString &scene, int src, int dst, TreePos pos);
QString treeCopy(const QString &scene, int src, int dst, TreePos pos);
QString treeAccumMove(const QString &scene, int src, int dst, TreePos pos);
QString deleteContainers(const QString &scene, const QList<int> &handles); // "…DELETE_CONTAINERS \"#a #b \""
QString group(const QString &scene, const QList<int> &handles);
QString ungroup(const QString &scene, int handle); // two spaces: empty first argument
QString merge(int handle, bool actionsAndEvents = true, bool newDirector = true);  // #c*GEOM MERGE 1 1
QString split(int handle, bool toExistingDirectors = false); // #c*GEOM SPLIT 0|1 (MS§4.1)
// MS§7.1: the geometry object's pool save, `GEOM SAVE_TO_DATABASE "#g" "/folder/name"`.
QString geometrySave(const QString &objectId, const QString &path);
QString treeOpenAll(const QString &scene);
QString treeCollapseAll(const QString &scene);
QString openSet(int handle, bool open);

// Properties
QString sanitizeName(const QString &name); // drops $ / \ @ * ? % " { } and control characters
QString nameSet(int handle, const QString &name);
QString activeSet(int handle, bool on);
QString lockSet(int handle, bool on);
QStringList addProperty(int handle, const PropertySource &src); // mutations only (no brackets)
QString deleteProperty(int handle, const QString &propertyPath);   // #c*MATERIAL_DEFINITION DELETE
QString copyProperty(int dst, int src, const QString &propertyPath); // #dst*GEOM SET #src*GEOM

// Selection (§6.1)
QString editedObjectsSet(const QString &scene, const QList<int> &handles); // #c | "#a #b" | {}
QString editCamera(const QString &scene, int camera); // #S*EDITED_OBJECTS SET #S*CAMERA<n>
QString currentCameraGet(const QString &scene);

// Images from the asset server (§5.2, V4 scenes)
QStringList imageMaterial(int handle, const QString &uuid); // Phong + COLOR + LIT 0
QString classicImage(int handle, const QString &uuid);      // the classic texture (P§6.1)
// An image assignment (`<loc> SET <uuid>`, `IMAGE SET IMAGE*<path>`): sent with a
// reply id, never posted (G11: posted ones sometimes had no effect, ND§6 F5).
bool isImageAssignment(const QString &command);
// Sends an image assignment with an id and checks that it took: a classic
// `#c*IMAGE SET` must make the texture appear in `#c*DATA_EX GET 1`, a V4 slot
// must answer a TEXTURE_IMAGE. One retry; `done(ok)` (optional) at the end.
void sendImageAssignment(CommandBackend *link, const QString &command, QObject *context,
                         std::function<void(bool ok, const QString &error)> done = {});
QStringList imageScaling(int handle, int width, int height); // SCALING / CENTER / POSITION as the GUI sends them

// Search (§4.10)
QString searchReset(const QString &scene);
QString searchRegex(const QString &scene, const QString &mode, const QString &pattern, bool ignoreCase);
QString searchResultGet(const QString &scene);
// Translates the search field text to the regex the GUI sends: "caf" ->
// ".*caf.*"; '*' is a wildcard; `exact` matches the whole name; `regex` passes
// the text through.
QString searchPattern(const QString &text, bool exact, bool regex);

// Scene editor drops (§5.4)
QString editorDrop(const QString &editor, int x, int y, const QString &typeId, bool selection = false);
QString editorDropEnd(const QString &editor);
QString editorUnproject(const QString &editor, int x, int y);

} // namespace cmd
} // namespace obc
