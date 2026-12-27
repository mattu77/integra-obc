// Generic, data-driven model behind every property editor
// (specs/protocol/property-commands.md; ui/property-editors.md).
//
// An editor is a list of FieldDefs (location suffix, value kind, default,
// range, enum table …) applied to one or more targets (one per selected
// container). The model
//  - reads every field of every target with pipelined GETs and merges them
//    (common value, "mixed" when they differ, unavailable when the engine
//    answers ERROR → the field is hidden, P§1.7);
//  - writes with the exact wire forms of P§1 (C-locale numbers, enum names,
//    the three colour conventions, verbatim raw strings);
//  - wraps every user gesture in one REMEMBER bracket that lists one location
//    per target (P§2.1), opened only at the first real change (an empty
//    bracket would still record a step, P§2.2); drags are coalesced to at most
//    one SET per 33 ms, and only gesture end re-reads (P§2.4).
// No widgets: unit-tested against FakeEngine.
#pragma once

#include "PropertyValues.h"

#include <QElapsedTimer>
#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVariant>

#include <functional>

namespace obc {
class CommandBackend;
struct EngineReply;
} // namespace obc

namespace obc::props {

enum class FieldKind {
    Float,         // double; display = engine × scale
    Int,           // double holding an integer
    Bool,          // bool
    Enum,          // QString engine name ("" = invalid / -1)
    EngineColor,   // QList<double> {r,g,b,a}, SET in 0..1
    ByteColor,     // QList<double> {r,g,b,a}, SET in 0..255
    Floats,        // QList<double>, `components` values in one SET
    EngineString,  // QString, SET "quoted"
    ContainerName, // QString, container NAME rules (scene-tree-commands.md §8)
    RawString,     // QString, everything after "SET " verbatim (P§1.5)
    ImageSlot,     // AssetRef: V4 material map (TEXTURE_IMAGE*#n), SET <uuid> / SET ""
    TextureImage,  // AssetRef: classic TEXTURE*IMAGE / IMAGE2, SET <uuid> / RESET
    FontSlot,      // AssetRef: text font (classic FONT / V4 EDITOR*FONT_FACE), GET #f, SET <uuid>
    TrackObject,   // QString "#c name" or "", SET #c / bare SET
    Text,          // read-only text (INFO_STATE, OBJECT_TYPE, …)
};

enum class Base { Object, Container, Scene };

// Which location the REMEMBER bracket lists for a field (P§2.1 table).
enum class UndoScope {
    Object,    // the target object (#c*TRANSFORMATION, #S*CAMERA3, #c*LIGHT …)
    Container, // the container (#c)
    Exact,     // the field's own location
    Custom,    // base + "*" + undoPath (#S*GLOBALS, #S*BACKGROUND*COLOR)
};

struct FieldDef {
    QString key;  // unique within an editor (defaults to path)
    QString path; // location suffix, e.g. "POSITION*X", "GLOBALS*BLOOM"
    Base base = Base::Object;
    FieldKind kind = FieldKind::Float;
    QString label; // UI label, also the undo label (ui §2)
    QVariant def;  // default in display units; invalid = no default (never blue)
    double min = -1e12, max = 1e12; // UI range in display units (clamped before sending)
    double scale = 1.0;             // display = engine × scale (V4 text font size: 0.1)
    int components = 1;             // Floats
    pv::EnumItems items;            // Enum: only these names are ever sent
    bool alpha = true;              // colours: alpha editable in the UI
    bool invertRead = false;        // ALPHA*ACTIVE: shown on when GET = 0; SET 1 = on (P§4.2)
    bool invert = false;            // read and write inverted ("Specify Viewport" = !INHERIT)
    bool stripNewline = false;      // classic text: one trailing '\n'
    QString pre;                    // sent before each SET, relative to the object ("*EDITOR*SELECT ALL")
    bool emptyIsMixed = false;      // a GET that answers nothing means "the values differ": a style of a V4
                                    // text over a selection that is not uniform (TV§3.1) — shown as mixed
    QString argument;               // sent after GET and before the value of a SET: the position of a classic
                                    // text's kerning (`PROP*KERNING GET 1.2`, `PROP*KERNING SET 1.2 5`)
    bool argumentLast = false;      // the argument follows the value of a SET: the face index of a V4 text's font
                                    // effect (`FONT_EFFECT*/0*BOLD GET 0`, `… SET 0.1 0 0`, TV§8)
    UndoScope undo = UndoScope::Object;
    QString undoPath;               // UndoScope::Custom
    bool readOnly = false;
    bool integerDisplay = false;    // show without decimals
    QString undoLabel;              // undo label when it differs from the UI label (stage editors, A§9)
    // Animation descriptor (ui/stage-editor.md §8.1): fields with an
    // animProperty get a key button. animOwner is the location suffix of the
    // CREATE_ANIMATION_CHANNEL owner relative to the container
    // ("TRANSFORMATION", "ALPHA", "MATERIAL_DEFINITION"; empty = the container
    // itself); "*" means the target object itself (cameras, scene lights).
    QString animOwner;
    QString animProperty;           // "POSITION", "BASE_COLOR" …; empty = not animatable
    QStringList animComponents;     // field keys that share the channel (POSITION*X/Y/Z)

    // Fluent helpers.
    static FieldDef number(const QString &path, const QString &label, QVariant def = {}, double min = -1e12,
                           double max = 1e12);
    static FieldDef integer(const QString &path, const QString &label, QVariant def = {}, double min = -1e12,
                            double max = 1e12);
    static FieldDef boolean(const QString &path, const QString &label, QVariant def = {});
    static FieldDef enumeration(const QString &path, const QString &label, const pv::EnumItems &items,
                                QVariant def = {});
    static FieldDef color(const QString &path, const QString &label, QVariant def = {}, bool alpha = true);
    static FieldDef byteColor(const QString &path, const QString &label, QVariant def = {});
    static FieldDef floats(const QString &path, const QString &label, int n, QVariant def = {});
    static FieldDef engineString(const QString &path, const QString &label);
    static FieldDef rawString(const QString &path, const QString &label);
    static FieldDef imageSlot(const QString &path, const QString &label);
    static FieldDef textureImage(const QString &path, const QString &label);
    static FieldDef track(const QString &path, const QString &label);
    static FieldDef fontSlot(const QString &path, const QString &label);
    static FieldDef text(const QString &path, const QString &label);

    FieldDef &withKey(const QString &k) { key = k; return *this; }
    FieldDef &on(Base b) { base = b; return *this; }
    FieldDef &undoAt(UndoScope s, const QString &p = {}) { undo = s; undoPath = p; return *this; }
    FieldDef &scaled(double s) { scale = s; return *this; }
    FieldDef &before(const QString &cmd) { pre = cmd; return *this; }
    FieldDef &mixedWhenEmpty() { emptyIsMixed = true; return *this; }
    FieldDef &withArgument(const QString &a) { argument = a; return *this; }
    FieldDef &withArgumentLast(const QString &a) { argument = a; argumentLast = true; return *this; }
    FieldDef &inverted() { invert = true; return *this; }
    FieldDef &invertedRead() { invertRead = true; return *this; }
    FieldDef &stripTrailingNewline() { stripNewline = true; return *this; }
    FieldDef &readonly() { readOnly = true; return *this; }
    FieldDef &undoAs(const QString &l) { undoLabel = l; return *this; }
    FieldDef &animated(const QString &owner, const QString &property, const QStringList &components = {})
    {
        animOwner = owner;
        animProperty = property;
        animComponents = components;
        return *this;
    }
    bool animatable() const { return !animProperty.isEmpty(); }
    QString gestureLabel() const { return undoLabel.isEmpty() ? label : undoLabel; }
};

// An image (or other asset) shown in a slot.
struct AssetRef {
    QString object; // "#11373" (V4 TEXTURE_IMAGE) or the pool path for classic textures
    QString uuid;   // "<7730131C-…>" when known
    QString name;   // "bleu1"
    QSize size;     // 512 x 512 when known
    bool isEmpty() const { return object.isEmpty() && uuid.isEmpty() && name.isEmpty(); }
    bool operator==(const AssetRef &o) const { return object == o.object && uuid == o.uuid && name == o.name; }
};

// One editor target. `object` is the full location of the edited object
// ("#12*TRANSFORMATION", "#12*ALPHA", "#S*CAMERA3", "#S").
struct Target {
    QString scene;
    QString container;
    QString object;
};

// What a field with FieldDef::emptyIsMixed holds after an empty reply.
struct MixedReply {
};

struct FieldValue {
    bool available = false; // false: the engine answered ERROR for every target (hide the field)
    bool mixed = false;     // targets differ (multi-selection, ui §1.3)
    QVariant value;         // display representation (see FieldKind)
};

class PropertyModel : public QObject
{
    Q_OBJECT
public:
    struct Write {
        QString key;
        QVariant value;
    };

    explicit PropertyModel(CommandBackend *link, QObject *parent = nullptr);
    ~PropertyModel() override;

    CommandBackend *link() const;

    void setFields(const QList<FieldDef> &fields);
    void addField(const FieldDef &f);
    const QList<FieldDef> &fields() const { return m_fields; }
    const FieldDef *field(const QString &key) const;
    // Changes a field's argument (FieldDef::argument); the value read for the old one is dropped.
    // The caller refreshes.
    void setFieldArgument(const QString &key, const QString &argument);
    // Changes what is sent before a field's SET (FieldDef::pre): the selection a style of a V4
    // text acts on. Values already read stay.
    void setFieldPre(const QString &key, const QString &pre);

    void setTargets(const QList<Target> &targets);
    const QList<Target> &targets() const { return m_targets; }
    // Rewrites field paths for coordinate spaces (POSITION*X -> W_POSITION*X, P§3.5).
    void setPathRewrite(std::function<QString(const QString &)> fn);
    // Called after every REMEMBER_END (default: @UNDOREDO*STACK GET).
    void setUndoStackRefresher(std::function<void()> fn) { m_stackRefresher = std::move(fn); }

    QString location(const Target &t, const FieldDef &f) const;
    QString undoLocation(const Target &t, const FieldDef &f) const;

    // Reading
    void refresh();
    bool isRefreshing() const { return m_inFlight; }
    bool hasData() const { return m_hasData && !m_pictureMode; }
    // Pictures of the manual: the model reports no data and gives each field's default as
    // its value, so that a form shows every field (a page for an object the renderer does
    // not have).
    void setPictureMode(bool on) { m_pictureMode = on; }
    FieldValue value(const QString &key) const;
    QVariant targetValue(int targetIndex, const QString &key) const;
    bool targetHas(int targetIndex, const QString &key) const;
    // True when the field has a default and the (common) value differs from it.
    bool isNonDefault(const QString &key) const;

    // Writing: one gesture = one undo step. Returns false when nothing changed
    // (then nothing is sent, not even a bracket).
    bool commit(const QList<Write> &writes, const QString &label);
    bool commit(const QString &key, const QVariant &value);
    // Relative mode (Transformation editor): SET_RELATIVE on every target.
    bool commitRelative(const QString &key, double delta, const QString &label);
    // Clicking a blue label: every key back to its default, one step "Reset <label>".
    bool resetToDefault(const QStringList &keys, const QString &label);
    // A bracket around arbitrary commands (LIGHT CREATE, built-in add, on/off dots …).
    void runBracket(const QString &label, const QStringList &undoLocations, const QStringList &commands,
                    bool reread = true);

    // Drags and live previews (spin-box drag, colour dialog).
    void beginGesture(const QString &label);
    void gestureValues(const QList<Write> &writes);
    void gestureValue(const QString &key, const QVariant &v) { gestureValues({{key, v}}); }
    void gestureRelative(const QString &key, double totalDelta);
    void endGesture();
    bool gestureActive() const { return m_gesture.active; }
    bool gestureOpened() const { return m_gesture.opened; }

    // Name of an asset by uuid, when the engine cannot tell it: `<uuid>*NAME GET`
    // answers the loaded image object's handle ("#27125", seen live) instead
    // of "bleu1". The app plugs the asset server in here.
    using AssetNameResolver =
        std::function<void(const QString &uuid, QObject *context, std::function<void(const QString &name)> done)>;
    static void setAssetNameResolver(AssetNameResolver r);
    static const AssetNameResolver &assetNameResolver(); // empty until the app sets one

    // Pure helpers (unit-tested).
    static QStringList setCommands(const FieldDef &f, const QString &location, const QString &objectLocation,
                                   const QVariant &value);
    static bool parseReply(const FieldDef &f, const QString &payload, QVariant *out);
    static bool sameValue(const QVariant &a, const QVariant &b);

signals:
    void refreshed();
    // Sent after the bracket was closed (END + stack refresh).
    void bracketClosed(const QString &label);
    void message(const QString &text);

private:
    struct Gesture {
        bool active = false;
        bool opened = false;
        QString label;
        QHash<QString, QVariant> pending;   // key -> latest value
        QHash<QString, QVariant> sent;      // key -> last value sent
        QHash<QString, double> relPending;  // key -> latest total delta
        QHash<QString, double> relSent;     // key -> total delta sent
    };

    void finishRefresh(int gen);
    void readField(int gen, int ti, const FieldDef &f);
    void followImageSlot(int gen, int ti, const FieldDef &f, const QString &object);
    void storeValue(int gen, int ti, const QString &key, bool ok, const QVariant &v);
    void requestDone(int gen);
    QStringList undoLocationsFor(const QStringList &keys) const;
    QStringList commandsFor(const Write &w, bool onlyChanged, bool *changed);
    void openBracket(const QStringList &locs, const QString &label);
    void closeBracket(const QString &label);
    void flushGesture();
    void applyLocal(const Write &w);
    QVariant toDisplay(const FieldDef &f, const QVariant &engineValue) const;

    QPointer<CommandBackend> m_link;
    QList<FieldDef> m_fields;
    QHash<QString, int> m_index;
    QList<Target> m_targets;
    std::function<QString(const QString &)> m_rewrite;
    std::function<void()> m_stackRefresher;

    // Values per target (key -> value; missing = unavailable).
    QList<QHash<QString, QVariant>> m_values;
    QList<QHash<QString, QVariant>> m_incoming;
    int m_gen = 0;
    int m_pending = 0;
    bool m_inFlight = false;
    bool m_again = false;
    bool m_hasData = false;
    bool m_pictureMode = false;
    bool m_refreshAfterGesture = false;

    Gesture m_gesture;
    QTimer m_dragTimer;
    QElapsedTimer m_lastDragSend;
};

} // namespace obc::props

Q_DECLARE_METATYPE(obc::props::AssetRef)
