// Shared code of the data-binding and template-control modules (B3: specs/plugins/
// datapool.md PDP, control.md PCT): the common reader parameters (PDP§3), the target
// container, the linear value map, number parsing and formatting, and writes of a
// property path relative to a container (ControlParameter, DataParameter). No Qt.
#pragma once

#include <obc/plugin.hpp>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace obc::datakit {

// The seven parameters every Data* reader declares first, in this order (PDP§3).
enum ReaderParam : uint32_t { R_FieldName, R_ValChangeNotify, R_IsOther, R_WhichOther, R_RemoteContainer, R_UseConvTable, R_ConvTableName };

// The reader's target: its own container, or with IsOther the parent / grandparent /
// great-grandparent / the REMOTE container parameter.
OBCNode target(const obc::Context &ctx);

// PDP§3: v' = clamp ? clamp(v, dmin, dmax) : v; out = vmin + (v' − dmin)·(vmax − vmin)/(dmax − dmin).
double mapValue(double v, double dmin, double dmax, double vmin, double vmax, bool clamp);

// A number at the start of `s` (after white space), C locale (std::from_chars: no locale
// dependence); false if none.
bool parseNumber(std::string_view s, double *out);
// The same, consuming the number from `s`.
bool nextNumber(std::string_view &s, double *out);
// Fixed-point text with `digits` decimals (std::to_chars, round-half-even like "%.*f").
std::string fixed(double v, int digits);
// "%.<digits>g" without the C locale (std::to_chars).
std::string general(double v, int digits);
std::string trim(std::string_view s);
std::vector<std::string> split(std::string_view s, std::string_view delimiter);
// ASCII case conversions (PDP§4 DataText ConvertCase: 1 lower, 2 upper, 3 word, 4 sentence).
std::string convertCase(std::string_view s, int mode);
// UTF-8 code points [from, to) of `s` (0-based); `to` past the end is clamped.
std::string utf8Slice(std::string_view s, size_t from, size_t to);
size_t utf8Length(std::string_view s);

// Writes `value` to the property `path` relative to container `n` (P§: TRANSFORMATION*
// POSITION|ROTATION|SCALING|CENTER[*X|Y|Z], ACTIVE, ALPHA*ALPHA, GEOM*TEXT|UTF8_TEXT|
// FUSION_TEXT*UTF8_TEXT, GEOM*<param>, FUNCTION*<plugin>*<param>); other paths go through
// CMND.post_command as THIS_SCENE*TREE*$a$b*<path> SET <value>. Returns false when the
// path is not understood.
bool setProperty(const obc::Context &ctx, OBCNode n, std::string_view path, std::string_view value);
// The current value of such a property as text ("" if not readable).
std::string getProperty(const obc::Context &ctx, OBCNode n, std::string_view path);

// The engine handle form of a container in field locations ("#<n>"): the owning interpreter's
// handle (SCEN.location, ABI 1.10), else the plugin host's own.
std::string handleOf(OBCNode n);
std::string handleOf(const obc::Context &ctx, OBCNode n);

// CMND.execute_command (SKA§22): true when an interpreter answered (the reply in *reply);
// false in a draw-only host (writes then go through the SCEN / CMND.post_command paths).
bool executeCommand(const obc::Context &ctx, std::string_view command, std::string *reply = nullptr);
// An "ERROR <… > : reason" reply, and its reason ("" for any other reply).
bool isError(std::string_view reply);
std::string errorReason(std::string_view reply);

// --- the DataPool plugins of B4i (specs/plugins/b4i.md PB4I) ----------------------------------

// The reader's target with the reader block at `isOther` (IsOther, WhichOther, RemoteContainer).
OBCNode target(const obc::Context &ctx, uint32_t isOther);
// atof: the leading number of `s`, 0 when there is none (`3x` → 3, `abc` / "" → 0, PB4I§2).
double leadingNumber(std::string_view s);
// Fixed-point text rounded half away from zero (2.5 → 3, −2.5 → −3, 0.125 → 0.13; PB4I§2, §12).
std::string fixedAway(double v, int digits);
// A field write with the scope radios of PB4I§0: Global (true) writes the DataPool field (which
// notifies its readers); Local writes nothing visible through the DataPool.
void writeField(const obc::Context &ctx, std::string_view name, std::string_view value, bool global = true);
// Registers an output field as a writer does (PB4I§0): absent fields start as " " (one space).
void registerField(const obc::Context &ctx, std::string_view name);
// `$(F)` → the value of field F (empty when unknown), PB4I§8.
std::string substituteFields(const obc::Context &ctx, std::string_view text);
// An action text (DataCondition, DataCountdown, DataTimer; PB4I§16): `;`-separated items with
// `$(F)` substituted; an item starting with `0 ` goes to the command interpreter
// (CMND.post_command), anything else is a DataPool assignment. Bounded: one pass over the text.
void runAction(const obc::Context &ctx, std::string_view text);
// The action runner of DataAction and DataActionTable (PB4K§3, §4): `$(NAME)` → the value of field
// NAME ("" when unknown) and the special variables `$(CONTAINER)` (the container's `#<handle>`),
// `$(CONTNAME)`, `$(SCENE)` / `$(THIS_SCENE)` (the scene's `#<handle>`), `$(FIELD_NAME)` (the last
// path component of `field`), `$(FIELD_FULL_NAME)`, `$(FIELD_DATA)` (= `value`), `$(PARENT_NAME)` (the
// enclosing structure, `DataPool` for a top-level field), `$(INDEX)` = 0, `$(DATA)` / `$(CHILD)` = "";
// then the text is split at ';', every item trimmed: `0 <command>` runs the command synchronously
// (CMND.execute_command; posted in a draw-only host), another numeric prefix (`1 `, `-1 `) or a bare
// command does nothing, `name=value` is a DataPool assignment (the value trimmed). An instance whose
// action is running does not run again from inside it (an action assigning its own field).
void runFieldAction(const obc::Context &ctx, std::string_view text, std::string_view field, std::string_view value);
// The `#<handle>` of the plugin's scene in the owning interpreter ("" in a draw-only host).
std::string sceneHandle(const obc::Context &ctx);
// The trim pipeline of DataText / DataMathObject TEXT (PDP§4): remove until, remove from, choose
// entry, choose characters, choose lines.
struct TrimOptions {
    bool empty = false, removeUntil = false, removeFrom = false, chooseEntry = false, chooseBytes = false, chooseLines = false;
    std::string_view until, from, delimiter, range, linesRange;
    long number = 1;
};
std::string trimValue(std::string value, const TrimOptions &o);
// Civil dates (proleptic Gregorian, days since 1970-01-01).
int64_t daysFromCivil(int64_t y, unsigned m, unsigned d);
void civilFromDays(int64_t z, int64_t *y, unsigned *m, unsigned *d);
int64_t floorDiv(int64_t a, int64_t b);
// The host zone's UTC offset in seconds at the instant `utcSeconds` (0 without ANIM 2).
int localOffset(const obc::Context &ctx, int64_t utcSeconds);
// The instant of a host-local wall time given as seconds since 1970-01-01 00:00 of that wall clock.
int64_t localToUtc(const obc::Context &ctx, int64_t wallSeconds);
// Zero-padded to two digits when `pad`.
std::string two(long long v, bool pad);
extern const char *const kDayNames[7];   // Sunday … Saturday
extern const char *const kMonthNames[12]; // January … December

// --- the DataPool plugins II of B4j (specs/plugins/b4j.md PB4J) ---------------------------------

// PB4J§1: a strtod prefix of `s` (C locale, no locale dependence): leading white space, sign, decimal
// or `0x` hex digits, exponent, inf / nan; consumed from `s`. False when `s` does not start with a
// number (`abc`, ""), `s` unchanged.
bool scanNumber(std::string_view &s, double *out);
// The white-space separated numbers at the start of `s`, up to the first token that is not one
// (`1 2 3` → 1 2 3, `1,2,3` → 1, `3x` → 3, `abc` → none).
std::vector<double> leadingNumbers(std::string_view s);
// PB4J§1 / §2: the reader mapping in single precision, v = vMin + (x − dataMin)·((vMax − vMin) /
// (dataMax − dataMin)), each step rounded to float; `clamp` clamps v to [vMin, vMax] after the map.
// An empty data range maps to vMin.
float mapSingle(double x, double dmin, double dmax, double vmin, double vmax, bool clamp);
// A float as command text that reads back as the same float ("%.9g", C locale).
std::string floatText(float v);
// `<location of n>*<path> <verb> <args>` through the owning interpreter (SKA§22.1). Returns false in a
// draw-only host (no interpreter answered); *reply is the full answer ("ERROR <… > : …" on refusal).
bool command(const obc::Context &ctx, OBCNode n, std::string_view path, std::string_view verbAndArgs, std::string *reply = nullptr);
// The answer of `<n>*<path> GET` when it is not an error.
std::optional<std::string> query(const obc::Context &ctx, OBCNode n, std::string_view path);
// The axis writer of PB4J§3–§5 (DataPosition, DataScale, DataCenter): the numbers of `value` go to the
// axes of `format` (0 X, 1 Y, 2 Z, 3 X Y, 4 X Z, 5 Y Z, 6 X Y Z) in order, each mapped by the range of
// its axis; missing numbers repeat the last mapped one, extra ones are ignored. Absolute: the axis =
// the mapped value; incremental: axis += mapped and every axis outside the format doubles (the
// measured engine rule). Scale: results < 0 → 0; Center: the property is −(mapped) (incremental:
// c −= mapped). `property` is POSITION, SCALING or CENTER. No number → nothing.
enum class AxisKind { Position, Scale, Center };
struct AxisRange {
    double dmin = 0, dmax = 100, vmin = 0, vmax = 100;
};
void writeAxes(const obc::Context &ctx, OBCNode n, AxisKind kind, std::string_view value, long format, bool incremental, const AxisRange ranges[3], bool clamp);
// The location of the director that animates container `n` (its channels' director in
// `THIS_SCENE*STAGE*ANIMATION GET_DIRECTOR_DATA`), "" when none.
std::string directorOf(const obc::Context &ctx, OBCNode n);

// The readers of B4i: the reader block starts at `Derived::kFieldName` (FieldName, then
// ValChangeNotify); Derived::apply(ctx, value) runs on every notification (with ValChangeNotify
// only on a changed value) and, when Derived::kReapply, again when another parameter changes.
template<typename Derived> class FieldReader
{
public:
    void onLoad(obc::Context &ctx)
    {
        m_loaded = true;
        resubscribe(ctx);
        static_cast<Derived *>(this)->loaded(ctx);
    }
    void loaded(obc::Context &) {}
    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (!m_loaded)
            return;
        if (index == Derived::kFieldName) {
            resubscribe(ctx);
            return;
        }
        static_cast<Derived *>(this)->changed(ctx, index);
        if (!Derived::kReapply)
            return;
        std::string_view v;
        const std::string field = trim(ctx.params().str(Derived::kFieldName));
        if (!field.empty() && ctx.field(field, &v))
            static_cast<Derived *>(this)->apply(ctx, v);
    }
    void changed(obc::Context &, uint32_t) {}
    OBCResult onData(obc::Context &ctx, std::string_view, std::string_view value, uint32_t flags)
    {
        if (ctx.params().b(Derived::kFieldName + 1) && !(flags & OBC_DATA_CHANGED))
            return OBC_OK;
        static_cast<Derived *>(this)->apply(ctx, value);
        return OBC_OK;
    }

protected:
    void resubscribe(obc::Context &ctx)
    {
        ctx.unsubscribeAll();
        const std::string field = trim(ctx.params().str(Derived::kFieldName));
        if (!field.empty())
            ctx.subscribe(field);
    }
    bool m_loaded = false;
};

// Readers: subscribe to FieldName at load and when it changes; re-apply the current value
// when one of their own parameters changes (PDP§1: a change of `clamp` re-mapped the value).
template<typename Derived> class Reader
{
public:
    void onLoad(obc::Context &ctx)
    {
        m_loaded = true;
        resubscribe(ctx);
    }
    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (!m_loaded)
            return;
        if (index == R_FieldName) {
            resubscribe(ctx);
            return;
        }
        std::string_view v;
        const obc::Params p = ctx.params();
        const std::string field = trim(p.str(R_FieldName));
        if (!field.empty() && ctx.field(field, &v))
            static_cast<Derived *>(this)->apply(ctx, v);
    }
    OBCResult onData(obc::Context &ctx, std::string_view, std::string_view value, uint32_t flags)
    {
        if (ctx.params().b(R_ValChangeNotify) && !(flags & OBC_DATA_CHANGED))
            return OBC_OK;
        static_cast<Derived *>(this)->apply(ctx, value);
        return OBC_OK;
    }

protected:
    void resubscribe(obc::Context &ctx)
    {
        ctx.unsubscribeAll();
        const std::string field = trim(ctx.params().str(R_FieldName));
        if (!field.empty())
            ctx.subscribe(field);
        if (ctx.params().b(R_UseConvTable))
            ctx.approximate("conversion tables (DP_ConvTable.csv) are not read");
    }
    bool m_loaded = false;
};

} // namespace obc::datakit
