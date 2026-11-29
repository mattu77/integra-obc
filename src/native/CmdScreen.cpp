// Screen Transformations (specs/protocol/screen-transformations.md, cited
// ST§n): SCREEN_POSITION / SCREEN_SIZE reads and writes, the transformation
// DATA read with its screen values, ROTATION FACE_CAMERA, POSITION
// CENTER_TO_CAMERA, and the selection object's per-axis forms (ST§2.3, §8).
// The OBC Renderer computes everything on demand for any scene it holds,
// shown or not (ST§3.2), with the scene's current camera and the output size.
#include "Commands.h"
#include "Elements.h"
#include "Format.h"
#include "Model.h"
#include "SceneMirror.h"

#include "render/LiveScene.h"
#include "render/ScreenTransform.h"

#include <QRegularExpression>

#include <cmath>

namespace obc::native {

using namespace el;

namespace {

struct TfFields {
    Element *pos, *rot, *scale, *lock, *center;
};

TfFields tfFields(Element *c)
{
    Element *t = model::transformation(c);
    return {boxed(t, 0x0650, 0x0650), boxed(t, 0x0670, 0x0670), path(t, {0x0680, 0x0680, 0x0410}), path(t, {0x0680, 0x0680, 0x0681}),
            boxed(t, 0x0290, 0x0290)};
}

render::Vec3d vec3(const std::array<float, 4> &v) { return {v[0], v[1], v[2]}; }

// C atof rules (ST§2.2): the longest numeric prefix, 0 when there is none.
double cAtof(const QString &s)
{
    static const QRegularExpression re(QStringLiteral("^\\s*[+-]?(?:\\d+\\.?\\d*|\\.\\d+)(?:[eE][+-]?\\d+)?"));
    const auto m = re.match(s);
    return m.hasMatch() ? m.captured(0).trimmed().toDouble() : 0.0;
}

QString f6(double v) { return fmt::fixed(v == 0 ? 0.0 : v); }

void addTransformed(render::BoundingBox &out, const render::BoundingBox &b, const render::Mat4d &m)
{
    if (!b.valid)
        return;
    for (int i = 0; i < 8; ++i) {
        const render::Vec3d p = m.mapPoint({(i & 1) ? b.max[0] : b.min[0], (i & 2) ? b.max[1] : b.min[1], (i & 4) ? b.max[2] : b.min[2]});
        out.add(p.x, p.y, p.z);
    }
}

} // namespace

// The measured object: one container (its M, box and pivot) or the union of a
// selection's world boxes (M = identity, ST§8).
struct Commands::ScreenTarget {
    Scene *scene = nullptr;
    QList<Container *> containers; // moved / scaled (no container below another one of the list)
    render::ScreenFrame frame;
    bool frameOk = false;
    render::Mat4d world = render::Mat4d::identity();
    render::BoundingBox box;
    render::Vec3d pivot;
    bool active = true;
    bool single = true;

    render::ScreenBox measure(const render::Vec3d &delta = {}) const
    {
        if (!frameOk || !active)
            return {};
        return render::screenBox(frame, render::Mat4d::translation(delta) * world, box, pivot + delta);
    }
};

bool Commands::screenTarget(Scene &s, const QList<Container *> &list, ScreenTarget &t)
{
    t.scene = &s;
    for (Container *k : list) {
        bool below = false;
        for (const Container *p = k->parent; p && !below; p = p->parent)
            below = list.contains(const_cast<Container *>(p));
        if (!below && !t.containers.contains(k))
            t.containers << k;
    }
    if (t.containers.isEmpty())
        return false;
    // ST§4: W, H from OUTPUT_SIZE; the camera as the view draws it (Views.cpp
    // viewCamera: the output frame's display aspect).
    ParsedCommand size = ParsedCommand::parse(QStringLiteral("MAIN*SYSTEM_GLOBALS*OUTPUT_SIZE GET"));
    const QStringList wh = mainGroup(size).payload.split(u' ', Qt::SkipEmptyParts);
    t.frame.width = wh.value(0).toDouble();
    t.frame.height = wh.value(1).toDouble();
    if (t.frame.width <= 0 || t.frame.height <= 0)
        t.frame.width = 1920, t.frame.height = 1080;
    SceneMirror &m = m_rt.mirror(s);
    if (auto cam = m.camera(s.currentCamera)) {
        const QSize out = m_rt.outputSize;
        if (out.height() > 0)
            cam->aspect = m_rt.outputAspect > 0 ? double(std::max(1, int(out.height() * m_rt.outputAspect + 0.5))) / out.height()
                                                 : double(out.width()) / out.height();
        t.frame.camera = *cam;
        t.frameOk = true;
    }
    t.single = t.containers.size() == 1;
    for (Container *k : t.containers) {
        const render::Mat4d wm = worldMatrixOf(*k);
        const render::Mat4d parent = k->parent ? worldMatrixOf(*k->parent) : render::Mat4d::identity();
        const render::Vec3d pivot = parent.mapPoint(vec3(getVec(tfFields(const_cast<Element *>(&k->get().el)).pos, 3)));
        const render::BoundingBox b = m.subtreeBox(k->handle);
        if (t.single) {
            t.world = wm;
            t.box = b;
            t.pivot = pivot;
            t.active = getU8(kid(const_cast<Element *>(&k->get().el), 0x0301), 1) != 0; // ST§2.4: switched off
        } else {
            if (k == t.containers.first())
                t.pivot = pivot; // [I] the selection's pivot: the first container's
            if (getU8(kid(const_cast<Element *>(&k->get().el), 0x0301), 1) != 0)
                addTransformed(t.box, b, wm);
        }
    }
    return true;
}

void Commands::screenMove(ScreenTarget &t, const render::Vec3d &delta)
{
    // ST§4.4 step 3: position += L⁻¹ · delta, per container in its own parent space.
    for (Container *k : t.containers) {
        const render::Mat4d parent = k->parent ? worldMatrixOf(*k->parent) : render::Mat4d::identity();
        const render::Vec3d d = parent.inverted().mapVector(delta);
        Element *pos = tfFields(&k->mutValues().el).pos;
        const auto p = getVec(pos, 3);
        const float np[3] = {float(p[0] + d.x), float(p[1] + d.y), float(p[2] + d.z)};
        setVec(pos, np, 3);
        commitTransformVectors(*k);
    }
}

void Commands::screenScale(ScreenTarget &t, double fx, double fy)
{
    // ST§4.5: scaling.x *= w'/w, scaling.y *= h'/h, z unchanged; the vector write (no lock).
    for (Container *k : t.containers) {
        Element *sc = tfFields(&k->mutValues().el).scale;
        const auto s = getVec(sc, 3, {1, 1, 1, 0});
        const float ns[3] = {float(s[0] * fx), float(s[1] * fy), s[2]};
        setVec(sc, ns, 3);
        commitTransformVectors(*k);
    }
}

QSize Commands::screenImageSize(ScreenTarget &t)
{
    if (!t.single)
        return {};
    SceneMirror &m = m_rt.mirror(*t.scene);
    render::LiveNode *n = m.node(t.containers.first()->handle);
    if (!n)
        return {};
    render::LiveScene &live = m.live();
    if (!live.hasTexture(*n))
        return {};
    if (n->geometry.source == render::LiveGeometry::ImageQuad && n->geometry.imageSize.isValid() && !n->geometry.imageSize.isEmpty())
        return n->geometry.imageSize;
    const QImage img = live.textureImage(*n);
    return img.isNull() ? QSize() : img.size();
}

QString Commands::screenStatus(ScreenTarget &t, const render::ScreenBox &b)
{
    // ST§2.4.
    if (!b.valid)
        return QStringLiteral("INVALID");
    if (t.single) {
        SceneMirror &m = m_rt.mirror(*t.scene);
        if (render::LiveNode *n = m.node(t.containers.first()->handle)) {
            // [I] (SCR-2): every text geometry reports TEXT.
            if (n->geometry.source == render::LiveGeometry::ClassicText || n->geometry.source == render::LiveGeometry::V4Text)
                return QStringLiteral("TEXT");
            if (!screenImageSize(t).isEmpty())
                return QStringLiteral("IMAGE");
        }
    }
    return QStringLiteral("OK");
}

// `#c*TRANSFORMATION*<steps>` for SCREEN_POSITION…, SCREEN_SIZE…, DATA,
// ROTATION FACE_CAMERA and POSITION CENTER_TO_CAMERA; `selection`: the
// selection object (ST§2.3: per-axis forms and DATA only).
Reply Commands::screenTransform(Scene &s, const QList<Container *> &list, ParsedCommand &c, const QStringList &steps, bool selection)
{
    const QString &v = c.verb;
    const QString head = steps.value(0);
    const bool get = v == QLatin1String("GET");
    ScreenTarget t;
    const bool any = screenTarget(s, list, t);

    if (head == QLatin1String("DATA") && steps.size() == 1) {
        if (!get && v != QLatin1String("GET_RELATIVE"))
            return fail(why::invalidCommand(v));
        // ST§2.1: 15 floats, the lock, then box x y, pivot x y, status, w h.
        // Indices 0–14 [I]: position, centre (per-axis form), rotation, 0 0 0, scaling.
        QStringList out;
        if (!t.containers.isEmpty()) {
            const Container *k = t.containers.first();
            const TfFields f = tfFields(const_cast<Element *>(&k->get().el));
            const auto p = getVec(f.pos, 3), r = getVec(f.rot, 3), sc = getVec(f.scale, 3, {1, 1, 1, 0}), ce = getVec(f.center, 3);
            for (const auto &a : {p, ce, r, std::array<float, 4>{}, sc})
                for (int i = 0; i < 3; ++i)
                    out << f6(a[size_t(i)]);
            out << QString::number(qint32(getU32(f.lock, 0)));
        } else {
            for (int i = 0; i < 15; ++i)
                out << f6(0);
            out << QStringLiteral("0");
        }
        const bool relative = v == QLatin1String("GET_RELATIVE") || cAtof(c.args.value(1)) != 0;
        const render::ScreenBox b = any && !relative ? t.measure() : render::ScreenBox{};
        out << f6(b.valid ? b.x : 0) << f6(b.valid ? b.y : 0) << f6(b.valid ? b.pivotX : 0) << f6(b.valid ? b.pivotY : 0)
            << (any ? screenStatus(t, b) : QStringLiteral("INVALID")) << f6(b.valid ? b.w : 0) << f6(b.valid ? b.h : 0);
        return ok(out.join(u' '));
    }

    if (!selection && steps.size() == 1 && head == QLatin1String("ROTATION") && v == QLatin1String("FACE_CAMERA")) {
        // ST§4.7: the current camera (1–16); nothing otherwise.
        if (!any || !t.frameOk)
            return ok();
        for (Container *k : t.containers) {
            const render::Mat4d parent = k->parent ? worldMatrixOf(*k->parent) : render::Mat4d::identity();
            const int order = std::clamp(int(getU32(kid(const_cast<Element *>(&k->get().el), 0x034E), 0)), 0, 5);
            const render::Vec3d r = render::faceCameraRotation(t.frame.camera, parent, render::RotationOrder(order));
            const float nr[3] = {float(r.x), float(r.y), float(r.z)};
            setVec(tfFields(&k->mutValues().el).rot, nr, 3);
            commitTransformVectors(*k);
        }
        return ok();
    }
    if (!selection && steps.size() == 1 && head == QLatin1String("POSITION") && v == QLatin1String("CENTER_TO_CAMERA")) {
        // ST§4.8.
        if (!any || !t.frameOk)
            return ok();
        for (Container *k : t.containers) {
            const render::Mat4d parent = k->parent ? worldMatrixOf(*k->parent) : render::Mat4d::identity();
            Element *pos = tfFields(&k->mutValues().el).pos;
            const render::Vec3d pivot = parent.mapPoint(vec3(getVec(pos, 3)));
            const render::Vec3d np = render::centerToCameraPosition(t.frame.camera, parent, pivot);
            const float f[3] = {float(np.x), float(np.y), float(np.z)};
            setVec(pos, f, 3);
            commitTransformVectors(*k);
        }
        return ok();
    }

    const bool position = head == QLatin1String("SCREEN_POSITION"), size = head == QLatin1String("SCREEN_SIZE");
    if ((!position && !size) || steps.size() > 2)
        return fail(why::invalidCommand(v));
    int axis = -1;
    if (steps.size() == 2) {
        axis = steps[1] == QLatin1String("X") ? 0 : steps[1] == QLatin1String("Y") ? 1 : -1;
        if (axis < 0)
            return fail(why::invalidCommand(v));
    } else if (selection) {
        return fail(why::invalidCommand(v)); // ST§2.3: no vector forms on the selection
    }
    const render::ScreenBox b = any ? t.measure() : render::ScreenBox{};

    if (get) {
        const QString valid = b.valid ? QStringLiteral("1") : QStringLiteral("0");
        const double x = !b.valid ? 0 : position ? b.x : b.w, y = !b.valid ? 0 : position ? b.y : b.h;
        if (axis < 0)
            return ok(QStringLiteral("%1 %2 %3").arg(f6(x), f6(y), valid));
        return ok(QStringLiteral("%1 %2").arg(f6(axis == 0 ? x : y), valid));
    }
    const bool set = v == QLatin1String("SET"), rel = v == QLatin1String("SET_RELATIVE"), reset = v == QLatin1String("RESET");
    if (!set && !rel && !(reset && size))
        return fail(why::invalidCommand(v));
    // Argument checks first (an unknown enum fails even on an invalid box, ST§7).
    const int need = reset ? 0 : axis < 0 ? 2 : 1;
    if (c.args.size() < need)
        return fail(why::arguments());

    if (position) {
        bool usePivot = false;
        bool align = false;
        QChar letter;
        if (set && axis >= 0) {
            const QString a = c.args.value(0).toLower();
            if (a.size() == 1 && (axis == 0 ? QStringLiteral("lcr") : QStringLiteral("tcb")).contains(a[0])) {
                align = true;
                letter = a[0];
            }
        }
        if (set && !align) {
            const QString e = c.args.value(axis < 0 ? 2 : 1);
            if (e == QLatin1String("USE_AXIS_ORIGIN"))
                usePivot = true;
            else if (!e.isEmpty() && e != QLatin1String("DONT_USE_AXIS_ORIGIN"))
                return fail(why::arguments());
        }
        if (!b.valid)
            return ok(); // ST§2.2: silent no-op
        double tx = b.x, ty = b.y;
        bool pivotX = false, pivotY = false;
        if (axis < 0) {
            tx = cAtof(c.args.value(0));
            ty = cAtof(c.args.value(1));
            pivotX = pivotY = usePivot;
        } else if (rel) {
            (axis == 0 ? tx : ty) += cAtof(c.args.value(0)); // always the box (ST§4.4)
        } else if (align) {
            // ST§4.4: alignment letters, always the box.
            const double W = t.frame.width, H = t.frame.height;
            if (axis == 0)
                tx = letter == u'l' ? 0 : letter == u'c' ? W * 0.5 - b.w * 0.5 : W - b.w;
            else
                ty = letter == u't' ? 0 : letter == u'c' ? H * 0.5 - b.h * 0.5 : H - b.h;
        } else if (axis == 0) {
            tx = cAtof(c.args.value(0));
            pivotX = usePivot;
        } else {
            ty = cAtof(c.args.value(0));
            pivotY = usePivot;
        }
        render::Vec3d delta;
        if (!render::solveScreenPosition(t.frame, [&](const render::Vec3d &d) { return t.measure(d); }, tx, ty, pivotX, pivotY, &delta))
            return ok();
        if (delta.length() > 0)
            screenMove(t, delta);
        return ok();
    }

    // SCREEN_SIZE (ST§4.5, §4.6).
    if (!b.valid)
        return ok();
    double w = b.w, h = b.h;
    if (reset) {
        QSize img = screenImageSize(t);
        if (img.isEmpty())
            img = QSize(int(t.frame.width), int(t.frame.height));
        if (axis != 1)
            w = img.width();
        if (axis != 0)
            h = img.height();
    } else if (axis < 0) {
        w = cAtof(c.args.value(0));
        h = cAtof(c.args.value(1));
    } else {
        const double a = cAtof(c.args.value(0));
        (axis == 0 ? w : h) = rel ? (axis == 0 ? b.w : b.h) + a : a;
    }
    screenScale(t, w / b.w, h / b.h);
    return ok();
}

} // namespace obc::native
