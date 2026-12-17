// NC§9 (adding, removing, switching properties), §10 (transformation),
// §11 (Alpha, Key, Expert).
#include "Commands.h"
#include "Elements.h"
#include "Model.h"
#include "Props.h"
#include "SceneMirror.h"
#include "Templates.h"

#include "render/RenderMath.h"

#include <QRegularExpression>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>

namespace obc::native {

using namespace el;

namespace {

const Prop kExpertProps[] = {
    {"ACTIVE", Prop::Bool, "1"},
    {"DRAW_MODE", Prop::Enum, "NORMAL", -1e300, 1e300, "NORMAL WIREFRAME OUTLINE"},
    {"WIREFRAME_WIDTH", Prop::Float, "1"},
    {"BACKSIDE", Prop::Bool, "0"},
    {"TWOSIDED_LIGHTING", Prop::Bool, "0"},
    {"TRANSPARENT_MULTISAMPLE_MASK", Prop::Bool, "0"},
    {"ZBUFFER_DRAW", Prop::Bool, "1"},
    {"ZBUFFER_READ", Prop::Bool, "0"},
    {"GBUFFER_WRITE_ENABLED", Prop::Bool, "1"},
    {"BLENDING_ENABLED", Prop::Bool, "1"},
    {"RENDER_MODE", Prop::Enum, "BLEND", -1e300, 1e300,
     "ADD BLEND REV_SUBTRACT SUBTRACT MULTIPLY REV_MULTIPLY MIN MAX BLEND_PMA ADV_MULTIPLY ADV_SCREEN ADV_OVERLAY ADV_DARKEN "
     "ADV_LIGHTEN ADV_COLORDODGE ADV_COLORBURN ADV_HARDLIGHT ADV_SOFTLIGHT ADV_DIFFERENCE ADV_EXCLUSION ADV_LINEARDODGE ADV_LINEARBURN "
     "ADV_VIVIDLIGHT ADV_LINEARLIGHT ADV_PINLIGHT ADV_HARDMIX ADV_SUBTRACT ADV_HSLHUE ADV_HSLSATURATION ADV_HSLCOLOR ADV_HSLLUMINOSITY"},
    {"MIRROR", Prop::Enum, "MIRROR_NONE", -1e300, 1e300, "MIRROR_NONE MIRROR_X MIRROR_Y MIRROR_Z"},
    {"DRAW_LAYER", Prop::Int, "-1"},
    {"LIGHTS", Prop::IntList, "1 2 3 4 5 6 7 8"},
    {"LINE_ANTIA", Prop::Bool, "1"},
    {"EXACT_PICKING", Prop::Bool, "1"},
    {"SEPARATE_SPECULAR", Prop::Bool, "0"},
    {"SHADE_MODEL", Prop::Enum, "SMOOTH", -1e300, 1e300, "SMOOTH FLAT"},
    {"TRANSPARENCY_MODE", Prop::Enum, "BLEND", -1e300, 1e300, "BLEND MASK FASTEST HIGH_QUALITY"},
    {"USE_PROGRAM_POINT_SIZE", Prop::Bool, "0"},
    {"WIREFRAME", Prop::Bool, "0"}, // legacy forms of DRAW_MODE (PRX§2)
    {"OUTLINE", Prop::Bool, "0"},
};

// Where an Expert property lives in 0308 › 0460 (S§9.5, PRX§2) [V]: a u8 / u32 / f32 field, a
// table key (› 0410 u8), or DRAW_MODE (0465 WIREFRAME, 0464 OUTLINE); ACTIVE is the 0309 flag.
struct ExpertField {
    const char *name;
    enum Kind : quint8 { U8, U32, F32, Table, Enum, Lights, Shade, DrawMode, Active } kind;
    quint16 id;
};
const ExpertField kExpertFields[] = {
    {"ACTIVE", ExpertField::Active, 0x0309},
    {"DRAW_MODE", ExpertField::DrawMode, 0},
    {"WIREFRAME", ExpertField::U8, 0x0465},
    {"OUTLINE", ExpertField::U8, 0x0464},
    {"WIREFRAME_WIDTH", ExpertField::F32, 0x0466},
    {"BACKSIDE", ExpertField::U8, 0x0461},
    {"TWOSIDED_LIGHTING", ExpertField::U8, 0x0222},
    {"TRANSPARENT_MULTISAMPLE_MASK", ExpertField::U32, 0x046F},
    {"ZBUFFER_DRAW", ExpertField::U8, 0x0467},
    {"ZBUFFER_READ", ExpertField::U8, 0x046D},
    {"GBUFFER_WRITE_ENABLED", ExpertField::Table, 4},
    {"BLENDING_ENABLED", ExpertField::Table, 1},
    {"USE_PROGRAM_POINT_SIZE", ExpertField::Table, 3},
    {"RENDER_MODE", ExpertField::Enum, 0x0469},
    {"MIRROR", ExpertField::Enum, 0x0221},
    {"DRAW_LAYER", ExpertField::U32, 0x046E},
    {"LIGHTS", ExpertField::Lights, 0x0462},
    {"LINE_ANTIA", ExpertField::U8, 0x0463},
    {"EXACT_PICKING", ExpertField::U8, 0x046C},
    {"SEPARATE_SPECULAR", ExpertField::U8, 0x0468},
    {"SHADE_MODEL", ExpertField::Shade, 0x046B},
    {"TRANSPARENCY_MODE", ExpertField::Enum, 0x046A},
};

// The canonical GET text of an Expert field (the table's formatting).
QString expertText(const Element *c, const ExpertField &f, const Prop &p)
{
    const Element *x = path(c, {0x0308, 0x0460});
    auto enumAt = [&](quint32 i) {
        const QStringList names = QString::fromLatin1(p.enums).split(u' ');
        return i < quint32(names.size()) ? names[int(i)] : QStringLiteral("-1");
    };
    switch (f.kind) {
    case ExpertField::Active:
        return getU8(kid(c, f.id), 1) ? QStringLiteral("1") : QStringLiteral("0");
    case ExpertField::DrawMode:
        return getU8(kid(x, 0x0465)) ? QStringLiteral("WIREFRAME") : getU8(kid(x, 0x0464)) ? QStringLiteral("OUTLINE") : QStringLiteral("NORMAL");
    case ExpertField::U8:
        return getU8(kid(x, f.id), quint8(QByteArray(p.def).toInt())) ? QStringLiteral("1") : QStringLiteral("0");
    case ExpertField::U32:
        return p.kind == Prop::Bool ? (getU32(kid(x, f.id)) ? QStringLiteral("1") : QStringLiteral("0"))
                                    : QString::number(qint32(getU32(kid(x, f.id), quint32(QByteArray(p.def).toInt()))));
    case ExpertField::F32:
        return fmt::shortFloat(getF32(kid(x, f.id), QByteArray(p.def).toFloat()));
    case ExpertField::Table:
        return getU8(tableValue(x, f.id), quint8(QByteArray(p.def).toInt())) ? QStringLiteral("1") : QStringLiteral("0");
    case ExpertField::Enum:
        return enumAt(getU32(kid(x, f.id), f.id == 0x0469 ? 1 : 0));
    case ExpertField::Lights:
        return formatLayerSet(getU32(kid(x, f.id), 0xFF));
    case ExpertField::Shade:
        return (getU32(kid(x, f.id), 0x1D01) & 0xFF) ? QStringLiteral("SMOOTH") : QStringLiteral("FLAT");
    }
    return QString::fromLatin1(p.def);
}

// Writes the canonical text of a SET into the Expert's elements.
void setExpertText(Element *c, const ExpertField &f, const Prop &p, const QString &text)
{
    Element *x = path(c, {0x0308, 0x0460});
    switch (f.kind) {
    case ExpertField::Active:
        setU8(kid(c, f.id), text == QLatin1String("1") ? 1 : 0);
        return;
    case ExpertField::DrawMode:
        setU8(kid(x, 0x0465), text == QLatin1String("WIREFRAME") ? 1 : 0);
        setU8(kid(x, 0x0464), text == QLatin1String("OUTLINE") ? 1 : 0);
        return;
    case ExpertField::U8:
        setU8(kid(x, f.id), text == QLatin1String("1") ? 1 : 0);
        return;
    case ExpertField::U32:
        setU32(kid(x, f.id), p.kind == Prop::Bool ? (text == QLatin1String("1") ? 1u : 0u) : quint32(qint32(text.toLongLong())));
        return;
    case ExpertField::F32:
        setF32(kid(x, f.id), text.toFloat());
        return;
    case ExpertField::Table:
        setU8(tableValue(x, f.id), text == QLatin1String("1") ? 1 : 0);
        return;
    case ExpertField::Enum: {
        const qsizetype i = QString::fromLatin1(p.enums).split(u' ').indexOf(text);
        setU32(kid(x, f.id), i < 0 ? 0xFFFFFFFFu : quint32(i));
        return;
    }
    case ExpertField::Lights:
        setU32(kid(x, f.id), parseLayerSet(text.split(u' ', Qt::SkipEmptyParts)));
        return;
    case ExpertField::Shade:
        if (Element *e = kid(x, f.id))
            setU32(e, (getU32(e, 0x1D01) & ~0xFFu) | (text == QLatin1String("SMOOTH") ? 1u : 0u));
        return;
    }
}

const Prop kGiProps[] = {
    {"ACTIVE", Prop::Bool, "1"},
};

const Prop kBoxProps[] = {
    {"X", Prop::Float, "0"}, {"Y", Prop::Float, "0"}, {"Z", Prop::Float, "0"},
    {"WIDTH", Prop::Float, "1920"}, {"HEIGHT", Prop::Float, "1080"}, {"DEPTH", Prop::Float, "2"},
    {"Z_INDEX", Prop::Int, "0"}, {"VIEWPORT*INHERIT", Prop::Bool, "1"},
    {"VIEWPORT*WIDTH", Prop::Float, "1920"}, {"VIEWPORT*HEIGHT", Prop::Float, "1080"}, {"VIEWPORT*DEPTH", Prop::Float, "2"},
    {"SOURCE_BOX*AUTO", Prop::Bool, "1"}, {"GEOMETRY_AWARE_SCALING", Prop::Bool, "1"},
};

render::Vec3d vec(const std::array<float, 4> &v) { return {v[0], v[1], v[2]}; }

struct Tf {
    Element *pos, *rot, *scale, *lock, *center;
};

Tf tfOf(Element *c)
{
    Element *t = model::transformation(c);
    return {boxed(t, 0x0650, 0x0650), boxed(t, 0x0670, 0x0670), path(t, {0x0680, 0x0680, 0x0410}), path(t, {0x0680, 0x0680, 0x0681}),
            boxed(t, 0x0290, 0x0290)};
}

} // namespace

render::Mat4d localMatrixOf(const Element *cIn)
{
    Element *c = const_cast<Element *>(cIn);
    const Tf t = tfOf(c);
    const int order = int(getU32(kid(c, 0x034E), 0));
    return render::localMatrix(vec(getVec(t.pos, 3)), vec(getVec(t.rot, 3)), vec(getVec(t.scale, 3, {1, 1, 1, 0})),
                               vec(getVec(t.center, 3)), render::RotationOrder(std::clamp(order, 0, 5)));
}

ContainerFrame containerFrame(Runtime &rt, Scene &s, const Container &k)
{
    ContainerFrame f;
    SceneMirror &m = rt.mirror(s);
    f.box = m.measuredBox(k.handle);
    f.world = m.worldMatrix(k.handle);
    for (const Container *p = &k; p; p = p->parent) {
        const auto sc = getVec(tfOf(const_cast<Element *>(&p->get().el)).scale, 3, {1, 1, 1, 0});
        f.scaling = {f.scaling.x * sc[0], f.scaling.y * sc[1], f.scaling.z * sc[2]};
    }
    return f;
}

render::Mat4d Commands::worldMatrixOf(const Container &k)
{
    render::Mat4d m = render::Mat4d::identity();
    QList<const Container *> chain;
    for (const Container *p = &k; p; p = p->parent)
        chain.prepend(p);
    for (const Container *p : chain)
        m = m * localMatrixOf(&p->get().el);
    return m;
}

void Commands::keepWorld(Container &k, const render::Mat4d &world)
{
    // T-24: new local = inverse(parent world) · world. The position follows
    // exactly; rotation and scaling are kept as stored when the new parent
    // has none (the decomposition for a rotated or scaled parent is [I]).
    const render::Mat4d parent = k.parent ? worldMatrixOf(*k.parent) : render::Mat4d::identity();
    const render::Mat4d local = parent.inverted() * world;
    const render::Mat4d own = localMatrixOf(&k.get().el);
    const render::Vec3d delta = local.mapPoint({0, 0, 0}) - own.mapPoint({0, 0, 0});
    Element *c = &k.mut().el;
    Tf t = tfOf(c);
    auto p = getVec(t.pos, 3);
    const float np[3] = {float(p[0] + delta.x), float(p[1] + delta.y), float(p[2] + delta.z)};
    setVec(t.pos, np, 3);
    model::syncTransformCopy(c);
    m_rt.containerChanged(k);
}

void Commands::commitTransform(Container &k)
{
    model::syncTransformCopy(&k.mutValues().el);
    k.valueSlots.data = nullptr; // the copy's elements were replaced: resolved again, in sync
    model::valueSlots(k);
    m_rt.containerValuesChanged(k);
}

void Commands::commitTransformVectors(Container &k)
{
    // After a write of the four vectors only: the copy (slot 26) gets their
    // payloads (shared, no element copy) when it was equal before the write;
    // a full sync otherwise.
    k.mutValues();
    const Container::ValueSlots &vs = model::valueSlots(k);
    if (!vs.copyRoot) {
        m_rt.containerValuesChanged(k);
        return;
    }
    bool same = vs.copyInSync;
    auto payloadOnly = [](const Element *e) {
        return std::all_of(e->parts.begin(), e->parts.end(), [](const Element::Part &p) { return p.kind == Element::Part::Payload; });
    };
    for (int i = 0; i < 4 && same; ++i)
        same = (vs.tf[i] == nullptr) == (vs.copy[i] == nullptr) && (!vs.tf[i] || (payloadOnly(vs.tf[i]) && payloadOnly(vs.copy[i])));
    if (!same)
        return commitTransform(k);
    for (int i = 0; i < 4; ++i)
        if (vs.tf[i])
            vs.copy[i]->parts = vs.tf[i]->parts;
    m_rt.containerValuesChanged(k);
}

Reply Commands::transformation(Container &k, ParsedCommand &c, int first)
{
    const QStringList steps = c.steps.mid(first);
    const QString prop = steps.join(u'*');
    const QString &v = c.verb;
    const bool get = v == QLatin1String("GET");
    const bool set = v == QLatin1String("SET");
    const bool rel = v == QLatin1String("SET_RELATIVE");
    Element *rd = const_cast<Element *>(&k.get().el);
    auto commit = [&] { commitTransform(k); };
    if (steps.isEmpty()) {
        if (v == QLatin1String("CREATE_ANIMATION_CHANNEL"))
            return animationOf(k, QStringLiteral("TRANSFORMATION"), c, first);
        if (v == QLatin1String("CREATE"))
            return fail(why::notAvailable()); // P-16 (Box transformation) is D
        if (set && c.args.size() == 1 && c.args.value(0).endsWith(QLatin1String("*TRANSFORMATION"))) {
            // OBC rule (user 2026-11-02, like P-03): the transformation icon dragged
            // from another container copies position, rotation, scaling, lock and
            // centre (not the animation channels).
            Container *src = containerOf(c.args.value(0).section(u'*', 0, 0));
            if (!src)
                return fail(why::invalidParameter());
            if (src == &k)
                return ok();
            const Tf from = tfOf(const_cast<Element *>(&src->get().el));
            const Tf to = tfOf(&k.mutValues().el);
            for (auto [a, b] : {std::pair{from.pos, to.pos}, std::pair{from.rot, to.rot}, std::pair{from.center, to.center}}) {
                const auto vals = getVec(a, 3);
                const float f[3] = {float(vals[0]), float(vals[1]), float(vals[2])};
                setVec(b, f, 3);
            }
            const auto sc = getVec(from.scale, 3, {1, 1, 1, 0});
            const float fs[3] = {float(sc[0]), float(sc[1]), float(sc[2])};
            setVec(to.scale, fs, 3);
            setU32(to.lock, getU32(from.lock, 0));
            commit();
            return ok();
        }
        return fail(why::invalidCommand(v));
    }
    const QString head = steps.first();
    if (head == QLatin1String("ANIMATION"))
        return animationOf(k, QStringLiteral("TRANSFORMATION"), c, first);
    // Screen Transformations (ST§2): the screen fields, DATA and the two camera buttons.
    if (head == QLatin1String("SCREEN_POSITION") || head == QLatin1String("SCREEN_SIZE") || prop == QLatin1String("DATA")
        || (prop == QLatin1String("ROTATION") && v == QLatin1String("FACE_CAMERA"))
        || (prop == QLatin1String("POSITION") && v == QLatin1String("CENTER_TO_CAMERA"))) {
        Scene *s = m_rt.scene(k.scene);
        if (!s)
            return fail(why::notInitialized());
        return screenTransform(*s, {&k}, c, steps, false);
    }
    if (steps.size() >= 4 && steps[1] == QLatin1String("ANIMATION") && steps[2] == QLatin1String("KEY")
        && (head == QLatin1String("POSITION") || head == QLatin1String("ROTATION") || head == QLatin1String("SCALING")))
        return namedKey(k, QStringLiteral("TRANSFORMATION"), head, steps[3], c, steps.mid(4)); // a stop key (PC2§4.2)
    if (prop == QLatin1String("OBJECT_TYPE") && get)
        return ok(QStringLiteral("TRANSFORMATION"));
    if (prop == QLatin1String("ROTATION_ORDER"))
        return fail(why::invalidCommand(v));
    if (prop == QLatin1String("POSROTSCALING") && get) {
        const Tf t = tfOf(rd);
        const auto p = getVec(t.pos, 3), r = getVec(t.rot, 3), s = getVec(t.scale, 3, {1, 1, 1, 0});
        return ok(fmt::fixedList({p[0], p[1], p[2], r[0], r[1], r[2], s[0], s[1], s[2]}));
    }
    if (prop == QLatin1String("SCALING*LOCK")) {
        if (get)
            return ok(QString::number(qint32(getU32(tfOf(rd).lock, 0))));
        if (set) {
            QString r;
            const auto n = parseFloat(c.args, &r);
            if (!n)
                return fail(r);
            setU32(tfOf(&k.mut().el).lock, quint32(qint32(*n)));
            commit();
            return ok();
        }
        return fail(why::invalidCommand(v));
    }
    if (prop == QLatin1String("CENTER*XYZ")) {
        // X-08: the pivot snap from the bounding box; "C" centres it.
        if (!set)
            return fail(why::invalidCommand(v));
        const QString code = c.args.value(0).toUpper();
        const bool lockPos = c.args.value(1) != QLatin1String("NO_LOCK_POS");
        Scene *s = m_rt.scene(k.scene);
        ParsedCommand bb = ParsedCommand::parse(loc(k.handle) + QStringLiteral("*BOUNDING_BOX GET"));
        const Reply box = containerObject(k, bb, 1);
        const QStringList w = box.payload.split(u' ');
        if (!s || w.size() < 6)
            return ok();
        double cen[3];
        for (int i = 0; i < 3; ++i) {
            const double lo = w[i].toDouble(), hi = w[i + 3].toDouble();
            cen[i] = (lo + hi) / 2;
            const QChar want = i == 0 ? (code.contains(u'L') ? u'L' : code.contains(u'R') ? u'R' : u'C')
                                      : (i == 1 ? (code.contains(u'B') ? u'B' : code.contains(u'T') ? u'T' : u'C') : u'C');
            if (want == u'L' || want == u'B')
                cen[i] = lo;
            else if (want == u'R' || want == u'T')
                cen[i] = hi;
        }
        ParsedCommand cs = ParsedCommand::parse(QStringLiteral("%1*TRANSFORMATION*CENTER SET %2 %3 %4")
                                                    .arg(loc(k.handle), fmt::shortDouble(cen[0]), fmt::shortDouble(cen[1]), fmt::shortDouble(cen[2])));
        if (!lockPos) {
            Element *ce = tfOf(&k.mutValues().el).center;
            const float f[3] = {float(-cen[0]), float(-cen[1]), float(-cen[2])};
            setVec(ce, f, 3);
            commit();
            return ok();
        }
        return transformation(k, cs, first);
    }

    // Vector properties and their components.
    const bool world = head.startsWith(QLatin1String("W_"));
    const bool localSpace = head.startsWith(QLatin1String("L_"));
    const QString base = (world || localSpace) ? head.mid(2) : head;
    Element *Tf::*member = nullptr;
    if (base == QLatin1String("POSITION"))
        member = &Tf::pos;
    else if (base == QLatin1String("ROTATION"))
        member = &Tf::rot;
    else if (base == QLatin1String("SCALING"))
        member = &Tf::scale;
    else if (base == QLatin1String("CENTER"))
        member = &Tf::center;
    if (!member) {
        if (const Prop *p = findProp(kBoxProps, prop)) {
            ContainerData &d = k.mut();
            bool changed = false;
            Reply r = sideProperty(*p, d.side, QStringLiteral("TRANSFORMATION*") + prop, c, &changed);
            if (changed)
                m_rt.containerChanged(k);
            return r;
        }
        return fail(why::invalidCommand(v));
    }
    const int memberIndex = member == &Tf::pos ? 0 : member == &Tf::rot ? 1 : member == &Tf::scale ? 2 : 3;
    const bool center = base == QLatin1String("CENTER");
    const std::array<float, 4> defv = base == QLatin1String("SCALING") ? std::array<float, 4>{1, 1, 1, 0} : std::array<float, 4>{0, 0, 0, 0};

    if (world) {
        // X-12: world values from the live model (X5); SETs convert back into parent space.
        const render::Mat4d wm = worldMatrixOf(k);
        const int axis = steps.value(1) == QLatin1String("X") ? 0 : steps.value(1) == QLatin1String("Y") ? 1 : steps.value(1) == QLatin1String("Z") ? 2 : -1;
        // W_POSITION is the world image of −centre, W·f with f the stored centre 0290 (QUESTIONS
        // `af_x2_ref_center`: 7 for position 67, centre 30; m01_bbox a5).
        const auto fc = getVec(tfOf(rd).center, 3);
        const render::Vec3d fw{fc[0], fc[1], fc[2]};
        const auto pc = getVec(tfOf(rd).pos, 3);
        const render::Vec3d posOffset = localMatrixOf(rd).mapPoint(fw) - render::Vec3d{pc[0], pc[1], pc[2]}; // local·f − position
        if (get && steps.size() == 1 && base == QLatin1String("POSITION")) {
            // The vector form (GET) [V script/vectors/measured m01_bbox a2–a5].
            const render::Vec3d p = wm.mapPoint(fw);
            return ok(fmt::fixedList({float(p.x), float(p.y), float(p.z)}));
        }
        if (axis < 0 || steps.size() != 2)
            return fail(why::invalidCommand(v));
        double val = 0;
        if (base == QLatin1String("POSITION")) {
            const render::Vec3d p = wm.mapPoint(fw);
            val = axis == 0 ? p.x : axis == 1 ? p.y : p.z;
        } else if (base == QLatin1String("SCALING")) {
            const render::Vec3d a = wm.mapVector({axis == 0 ? 1.0 : 0.0, axis == 1 ? 1.0 : 0.0, axis == 2 ? 1.0 : 0.0});
            val = std::sqrt(dot(a, a));
        } else {
            // Rotation and centre: the parent chain's contribution is added for
            // rotation about the same axis [I]; centre is stored in object space.
            val = getVec(tfOf(rd).*member, 3, defv)[size_t(axis)] * (center ? -1 : 1);
            for (const Container *p = k.parent; p && base == QLatin1String("ROTATION"); p = p->parent)
                val += getVec(tfOf(const_cast<Element *>(&p->get().el)).rot, 3)[size_t(axis)];
        }
        if (get)
            return ok(fmt::shortFloat(float(val)));
        if (set || rel) {
            QString r;
            const auto f = parseFloat(c.args, &r);
            if (!f)
                return fail(r);
            const double target = set ? double(*f) : val + double(*f);
            Element *e = tfOf(&k.mutValues().el).*member;
            auto cur = getVec(e, 3, defv);
            if (base == QLatin1String("POSITION")) {
                render::Vec3d wp = wm.mapPoint(fw);
                (axis == 0 ? wp.x : axis == 1 ? wp.y : wp.z) = target;
                const render::Mat4d parent = k.parent ? worldMatrixOf(*k.parent) : render::Mat4d::identity();
                // The position that puts W·f there.
                const render::Vec3d lp = parent.inverted().mapPoint(wp) - posOffset;
                cur = {float(lp.x), float(lp.y), float(lp.z), 0};
            } else if (base == QLatin1String("SCALING")) {
                cur[size_t(axis)] = val != 0 ? float(cur[size_t(axis)] * target / val) : float(target);
            } else {
                cur[size_t(axis)] += float(target - val) * (center ? -1.0f : 1.0f);
            }
            setVec(e, cur.data(), 3);
            commitTransformVectors(k);
            return ok();
        }
        return fail(why::invalidCommand(v));
    }

    if (steps.size() == 1) {
        // The vector form.
        Element *e = tfOf(rd).*member;
        if (get) {
            const auto a = getVec(e, 3, defv);
            if (center) // X-06: short form, opposite sign of the stored value
                return ok(fmt::shortList({-a[0] == 0 ? 0.0f : -a[0], -a[1] == 0 ? 0.0f : -a[1], -a[2] == 0 ? 0.0f : -a[2]}));
            return ok(fmt::fixedList({a[0], a[1], a[2]}));
        }
        if (rel)
            return fail(why::invalidCommand(v));
        if (set)
            return transformationSet(k, memberIndex, -1, false, c.args);
        return fail(why::invalidCommand(v));
    }
    const int axis = steps[1] == QLatin1String("X") ? 0 : steps[1] == QLatin1String("Y") ? 1 : steps[1] == QLatin1String("Z") ? 2 : -1;
    if (axis < 0 || steps.size() != 2)
        return fail(why::invalidCommand(v));
    Element *e = tfOf(rd).*member;
    if (get)
        return ok(fmt::shortFloat(getVec(e, 3, defv)[size_t(axis)]));
    if (set || rel)
        return transformationSet(k, memberIndex, axis, rel, c.args);
    return fail(why::invalidCommand(v));
}

Reply Commands::transformationSet(Container &k, int memberIndex, int axis, bool relative, const QStringList &args)
{
    // The local SETs of the transformation vectors (TRANSFORMATION*<V> SET x y z,
    // TRANSFORMATION*<V>*<X|Y|Z> SET|SET_RELATIVE v), shared with the script
    // SendCommand fast path (VR§7).
    Element *Tf::*member = memberIndex == 0 ? &Tf::pos : memberIndex == 1 ? &Tf::rot : memberIndex == 2 ? &Tf::scale : &Tf::center;
    const bool center = memberIndex == 3;
    const bool set = !relative;
    const std::array<float, 4> defv = memberIndex == 2 ? std::array<float, 4>{1, 1, 1, 0} : std::array<float, 4>{0, 0, 0, 0};
    if (axis < 0) {
        QString r;
        const auto f = parseFloats(args, 3, &r);
        if (!f)
            return fail(r);
        Element *c0 = &k.mutValues().el;
        Tf t = tfOf(c0);
        if (center) {
            // P§3.3: the vector form keeps the object in place (moves POSITION).
            const auto f0 = getVec(t.center, 3);
            const float f1[3] = {-(*f)[0], -(*f)[1], -(*f)[2]};
            const int order = int(getU32(kid(c0, 0x034E), 0));
            const render::Mat4d rs = render::rotationMatrix(vec(getVec(t.rot, 3)), render::RotationOrder(std::clamp(order, 0, 5)))
                                     * render::Mat4d::scaling(vec(getVec(t.scale, 3, {1, 1, 1, 0})));
            const render::Vec3d d = rs.mapVector({f0[0] - f1[0], f0[1] - f1[1], f0[2] - f1[2]});
            auto p = getVec(t.pos, 3);
            const float np[3] = {float(p[0] + d.x), float(p[1] + d.y), float(p[2] + d.z)};
            setVec(t.pos, np, 3);
            setVec(t.center, f1, 3);
        } else {
            setVec(t.*member, f->constData(), 3);
        }
        commitTransformVectors(k);
        return ok();
    }
    QString r;
    const auto f = parseFloat(args, &r);
    if (!f)
        return fail(r);
    Element *c0 = &k.mutValues().el;
    Tf t = tfOf(c0);
    Element *we = t.*member;
    auto a = getVec(we, 3, defv);
    const float old = a[size_t(axis)];
    const float nv = set ? *f : old + *f;
    if (memberIndex == 2) {
        // X-04: the engine applies the scaling lock (V:10).
        const int lock = int(qint32(getU32(t.lock, 0)));
        if (lock == 0) {
            a = {nv, nv, nv, 0};
        } else if (lock == 2 && old != 0) {
            const float ratio = nv / old;
            for (int i = 0; i < 3; ++i)
                a[size_t(i)] = i == axis ? nv : a[size_t(i)] * ratio;
        } else {
            a[size_t(axis)] = nv;
        }
    } else {
        a[size_t(axis)] = nv;
    }
    setVec(we, a.data(), 3);
    commitTransformVectors(k);
    return ok();
}

Reply Commands::builtIn(Container &k, const QString &kind, ParsedCommand &c, int first)
{
    const QStringList steps = c.steps.mid(first);
    const QString prop = steps.join(u'*');
    const QString &v = c.verb;
    if (kind == QLatin1String("ALPHA")) {
        Element *a = path(const_cast<Element *>(&k.get().el), {0x0302, 0x0220});
        if (steps.isEmpty() && v == QLatin1String("CREATE_ANIMATION_CHANNEL"))
            return animationOf(k, QStringLiteral("ALPHA"), c, first);
        if (!steps.isEmpty() && steps.first() == QLatin1String("ANIMATION"))
            return animationOf(k, QStringLiteral("ALPHA"), c, first);
        if (prop == QLatin1String("OBJECT_TYPE") && v == QLatin1String("GET"))
            return ok(QStringLiteral("ALPHA")); // PB4F§0
        if (prop == QLatin1String("ALPHA")) {
            if (v == QLatin1String("GET"))
                return ok(fmt::shortFloat(getF32(kid(a, 0x0226), 1) * 100.0f));
            if (v == QLatin1String("SET") || v == QLatin1String("SET_RELATIVE")) {
                QString r;
                const auto f = parseFloat(c.args, &r);
                if (!f)
                    return fail(r);
                Element *w = path(&k.mutValues().el, {0x0302, 0x0220, 0x0226});
                const double cur = getF32(w, 1) * 100.0;
                const double val = std::clamp(v == QLatin1String("SET") ? double(*f) : cur + *f, 0.0, 100.0);
                setF32(w, float(val / 100.0));
                m_rt.containerValuesChanged(k);
                return ok();
            }
        }
        return fail(why::invalidCommand(v));
    }
    if (kind == QLatin1String("EXTRUSION")) {
        // The EXTRUSION built-in (specs/plugins/b4a.md PB4A§1.2, §1.5): the 030A → 0470
        // object, flag 030B. PATH*DEPTH is −z of the last point of the 0479 path.
        auto depthPoint = [](Element *c, quint16 pathId) -> Element * {
            // The path's points are nested by their legacy endings: the last
            // 12-byte point below the path in pre-order.
            Element *last = nullptr;
            std::function<void(Element *)> walk = [&](Element *e) {
                for (Element &x : e->children) {
                    if (x.id == 0x0737 && x.payloadSize() == 12)
                        last = &x;
                    walk(&x);
                }
            };
            if (Element *p = path(c, {0x030A, 0x0470, pathId}))
                walk(p);
            return last;
        };
        Element *x = path(const_cast<Element *>(&k.get().el), {0x030A, 0x0470});
        const bool get = v == QLatin1String("GET"), set = v == QLatin1String("SET");
        auto object = [&]() { return path(&k.mut().el, {0x030A, 0x0470}); };
        auto done = [&]() {
            m_rt.containerChanged(k);
            return ok();
        };
        // Bools read back 1 only for exactly 1 (−5, 0.5, 1000, 1e9 → 0, PB4A§1.2).
        auto boolArg = [&]() {
            bool okNum = false;
            const double d = c.args.value(0).toDouble(&okNum);
            return okNum && d == 1.0;
        };
        static const QList<std::pair<const char *, quint32>> flagBits = {
            {"BACKFACE", 0x01}, {"MODE", 0x02}, {"BBACK", 0x10}, {"USE_COLOR_PER_VERTEX", 0x20}};
        if (prop == QLatin1String("PATH*DEPTH")) {
            if (get) // the shortest f32 digits, never an exponent (census: 54.74; live: 1000000000)
                return ok(fmt::plainFloat(-getF32(depthPoint(const_cast<Element *>(&k.get().el), 0x0479), 0, 2)));
            if (set) {
                QString r;
                const auto f = parseFloat(c.args, &r);
                if (!f)
                    return fail(r);
                Element *pt = depthPoint(&k.mut().el, 0x0479);
                if (!pt)
                    return fail(why::atLocation(kind));
                QByteArray b = pt->payload();
                const float z = -float(*f);
                std::memcpy(b.data() + 8, &z, 4);
                pt->setPayload(b);
                return done();
            }
        }
        for (const auto &[name, bit] : flagBits) {
            if (prop != QLatin1String(name))
                continue;
            const quint32 flags = getU32(kid(x, 0x047A), 0x11);
            if (get)
                return ok(flags & bit ? QStringLiteral("1") : QStringLiteral("0"));
            if (set) {
                Element *o = object();
                Element *f = kid(o, 0x047A);
                if (!f)
                    return fail(why::atLocation(kind));
                setU32(f, boolArg() ? (flags | bit) : (flags & ~bit));
                return done();
            }
        }
        // EDIT_MODE / FOLLOW_PATH: path editing (outside B4a, PB4A-Q2); their bits are not
        // known, so they live in the side table (not stored).
        if (prop == QLatin1String("EDIT_MODE") || prop == QLatin1String("FOLLOW_PATH")) {
            const QString key = QStringLiteral("EXTRUSION*") + prop;
            if (get)
                return ok(k.get().side.value(key, QStringLiteral("0")));
            if (set) {
                k.mut().side.insert(key, boolArg() ? QStringLiteral("1") : QStringLiteral("0"));
                return ok();
            }
        }
        if (prop == QLatin1String("ACTIVE")) {
            if (get)
                return ok(getU8(kid(&k.get().el, 0x030B), 0) ? QStringLiteral("1") : QStringLiteral("0"));
            if (set) {
                setU8(kid(&k.mut().el, 0x030B), boolArg() ? 1 : 0);
                return done();
            }
        }
        static const QList<std::pair<const char *, std::pair<quint16, float>>> floats = {
            {"BSIZE", {0x0473, 0.0f}}, {"BCLOSENESS", {0x0472, 2.0f}}, {"SHADING_ANGLE", {0x0477, 30.0f}}};
        for (const auto &[name, f] : floats) {
            if (prop != QLatin1String(name))
                continue;
            if (get)
                return ok(fmt::plainFloat(getF32(kid(x, f.first), f.second)));
            if (set) {
                QString r;
                const auto val = parseFloat(c.args, &r);
                if (!val)
                    return fail(r);
                Element *e = kid(object(), f.first);
                if (!e)
                    return fail(why::atLocation(kind));
                setF32(e, float(*val)); // kept unclamped (PB4A§1.2)
                return done();
            }
        }
        if (prop == QLatin1String("BTYPE")) {
            const quint32 t = getU32(kid(x, 0x0474), 0);
            if (get)
                return ok(t <= 8 ? QStringLiteral("TYPE%1").arg(t + 1) : QStringLiteral("-1"));
            if (set) {
                // Names only: TYPE1 … TYPE9; anything else reads back −1 (PB4A§1.2).
                const QString a = c.args.value(0);
                static const QRegularExpression re(QStringLiteral("^TYPE([1-9])$"));
                const auto m = re.match(a);
                Element *e = kid(object(), 0x0474);
                if (!e)
                    return fail(why::atLocation(kind));
                setU32(e, m.hasMatch() ? quint32(m.captured(1).toInt() - 1) : 0xFFFFFFFFu);
                return done();
            }
        }
        static const QList<std::pair<const char *, quint16>> colors = {
            {"FRONT*COLOR", 0x0475}, {"BACK*COLOR", 0x0471}, {"SIDE*COLOR", 0x0478}};
        for (const auto &[name, id] : colors) {
            if (prop != QLatin1String(name))
                continue;
            if (get) {
                const auto col = getVec(boxedColor(x, id), 4, {1, 1, 1, 1});
                return ok(QStringLiteral("%1 %2 %3 %4").arg(fmt::fixed(col[0]), fmt::fixed(col[1]), fmt::fixed(col[2]), fmt::fixed(col[3])));
            }
            if (set) {
                if (c.args.size() < 4)
                    return fail(why::invalidParameter());
                float rgba[4];
                for (int i = 0; i < 4; ++i) {
                    bool okNum = false;
                    const double d = c.args.value(i).toDouble(&okNum);
                    if (!okNum)
                        return fail(why::invalidParameter());
                    rgba[i] = float(std::clamp(d, 0.0, 1.0)); // each component clamped (PB4A§1.2)
                }
                Element *e = boxedColor(object(), id);
                if (!e)
                    return fail(why::atLocation(kind));
                setVec(e, rgba, 4);
                return done();
            }
        }
        return fail(why::invalidCommand(v));
    }
    if (kind == QLatin1String("KEY"))
        return keyBuiltIn(k, c, first); // the 05A0 fields (PB4F§5)
    if (kind == QLatin1String("EXPERT")) {
        // The 0460 fields (PRX§2): parsed and formatted by the table, stored in the file.
        const Prop *p = findProp(kExpertProps, prop);
        const auto f = std::find_if(std::begin(kExpertFields), std::end(kExpertFields),
                                    [&](const ExpertField &e) { return prop == QLatin1String(e.name); });
        if (!p || f == std::end(kExpertFields))
            return fail(why::invalidCommand(v));
        const QString key = kind + u'*' + prop;
        QHash<QString, QString> cur{{key, expertText(&k.get().el, *f, *p)}};
        if (v == QLatin1String("GET"))
            return ok(cur.value(key));
        bool changed = false;
        Reply r = sideProperty(*p, cur, key, c, &changed);
        if (changed) {
            setExpertText(&k.mut().el, *f, *p, cur.value(key));
            m_rt.containerChanged(k);
        }
        return r;
    }
    const Prop *p = findProp(kGiProps, prop);
    if (!p)
        return fail(why::invalidCommand(v));
    // The fields are not mapped in the file: side table (NR§3.3).
    if (v == QLatin1String("GET"))
        return ok(k.get().side.value(kind + u'*' + prop, QString::fromLatin1(p->def)));
    bool changed = false;
    Reply r = sideProperty(*p, k.mut().side, kind + u'*' + prop, c, &changed);
    if (changed)
        m_rt.containerChanged(k);
    return r;
}

} // namespace obc::native
