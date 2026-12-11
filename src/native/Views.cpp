// The native views on the interpreter side (specs/native/view.md NV§n,
// performance.md NF§2): publishing scene changes to the view feeds, the
// ViewHost of a SceneView, CPU picking, and the view commands of NC§24.
#include "Views.h"

#include "Commands.h"
#include "Elements.h"
#include "Model.h"
#include "SceneMirror.h"
#include "V4Scene.h"
#include "Stage.h"

#include "render/Camera.h"
#include "render/LiveScene.h"

#include <cmath>
#include <limits>

namespace obc::native {

using namespace el;

namespace {

constexpr qsizetype kLargeTransaction = 64; // container deltas per publish before a rebuild

const char *const kViewFlags[] = {"SHOW_POSTPROCESSING", "SHOW_CAMERAS", "SHOW_LIGHTS", "USE_DEFAULT_LIGHTING",
                                  "SHOW_TITLE_AREA", "SHOW_SAFE_AREA", "SHOW_BB", "SHOW_WIREFRAME",
                                  "SHOW_GRID", "KEY", "HANDLE_EVENTS"}; // KEY: key preview (NV§2); SHOW_GRID: an OBC addition (the grid of the scene editor, off by default)

bool sameClocks(const QList<DirectorClock> &a, const QList<DirectorClock> &b)
{
    if (a.size() != b.size())
        return false;
    for (qsizetype i = 0; i < a.size(); ++i) {
        const DirectorClock &x = a[i], &y = b[i];
        const bool stops = (std::isnan(x.stopAt) && std::isnan(y.stopAt)) || x.stopAt == y.stopAt;
        if (x.path != y.path || x.handle != y.handle || x.baseTime != y.baseTime || x.direction != y.direction || !stops
            || x.fieldRate != y.fieldRate || (x.direction != 0 && x.baseNs != y.baseNs))
            return false;
    }
    return true;
}

bool sameState(const ViewState &a, const ViewState &b)
{
    return a.scene == b.scene && a.camera == b.camera && a.selection == b.selection && a.cameraSelected == b.cameraSelected
        && a.hover == b.hover && a.showPostprocessing == b.showPostprocessing && a.showCameras == b.showCameras
        && a.showLights == b.showLights && a.defaultLighting == b.defaultLighting && a.showTitleArea == b.showTitleArea
        && a.showSafeArea == b.showSafeArea && a.showBoundingBoxes == b.showBoundingBoxes && a.wireframe == b.wireframe && a.showGrid == b.showGrid && a.showKey == b.showKey && a.handleEvents == b.handleEvents
        && a.outputSize == b.outputSize && a.outputAspect == b.outputAspect && a.fieldRate == b.fieldRate;
}

ViewState stateOf(Runtime &rt, const Runtime::View &v)
{
    ViewState st = v.state;
    st.scene = v.scene;
    st.hover = v.hover;
    st.fieldRate = rt.fieldRate;
    st.outputSize = rt.outputSize;
    st.outputAspect = rt.outputAspect;
    if (Scene *s = v.scene ? rt.scene(v.scene) : nullptr) {
        st.camera = s->currentCamera;
        st.selection.clear();
        for (Handle h : s->edited)
            st.selection << h;
        st.cameraSelected = s->editedCamera > 0;
    } else {
        st.selection.clear();
        st.cameraSelected = false;
    }
    st.showPostprocessing = v.flags.value(QStringLiteral("SHOW_POSTPROCESSING"));
    st.showCameras = v.flags.value(QStringLiteral("SHOW_CAMERAS"));
    st.showLights = v.flags.value(QStringLiteral("SHOW_LIGHTS"));
    st.defaultLighting = v.flags.value(QStringLiteral("USE_DEFAULT_LIGHTING"));
    st.showTitleArea = v.flags.value(QStringLiteral("SHOW_TITLE_AREA"));
    st.showSafeArea = v.flags.value(QStringLiteral("SHOW_SAFE_AREA"));
    st.showBoundingBoxes = v.flags.value(QStringLiteral("SHOW_BB"));
    st.wireframe = v.flags.value(QStringLiteral("SHOW_WIREFRAME"));
    st.showGrid = v.flags.value(QStringLiteral("SHOW_GRID"));
    st.showKey = v.flags.value(QStringLiteral("KEY"));
    st.handleEvents = v.flags.value(QStringLiteral("HANDLE_EVENTS"));
    return st;
}

std::shared_ptr<const Element> shared(const Element &e)
{
    return std::make_shared<const Element>(e);
}

ContainerValues containerValues(Container &c)
{
    ContainerValues v;
    v.container = c.handle;
    // The renderer reads the transformation copy (slot 26) when there is one.
    const Container::ValueSlots &s = model::valueSlots(c);
    Element *const *tf = s.copyRoot ? s.copy : s.tf;
    model::readVec3(tf[0], v.position.data(), 0);
    model::readVec3(tf[1], v.rotation.data(), 0);
    model::readVec3(tf[2], v.scaling.data(), 1);
    model::readVec3(tf[3], v.center.data(), 0);
    if (s.alpha)
        v.alpha = model::readF32(s.alpha, 1);
    return v;
}

// The camera the view looks through (NV§2: the current camera), with the
// output frame's aspect.
std::optional<render::CameraParams> viewCamera(Runtime &rt, Scene &s, const Runtime::View &v)
{
    auto cam = rt.mirror(s).camera(s.currentCamera);
    const QSize shape = v.state.displaySize();
    if (cam && shape.height() > 0)
        cam->aspect = double(shape.width()) / shape.height();
    return cam;
}

// Möller–Trumbore; the distance along the (normalised) ray, or NaN.
double rayTriangle(const render::Vec3d &o, const render::Vec3d &d, const render::Vec3d &a, const render::Vec3d &b,
                   const render::Vec3d &c)
{
    const render::Vec3d e1 = b - a, e2 = c - a;
    const render::Vec3d p = render::cross(d, e2);
    const double det = render::dot(e1, p);
    if (std::fabs(det) < 1e-12)
        return std::numeric_limits<double>::quiet_NaN();
    const double inv = 1.0 / det;
    const render::Vec3d t = o - a;
    const double u = render::dot(t, p) * inv;
    if (u < 0 || u > 1)
        return std::numeric_limits<double>::quiet_NaN();
    const render::Vec3d q = render::cross(t, e1);
    const double w = render::dot(d, q) * inv;
    if (w < 0 || u + w > 1)
        return std::numeric_limits<double>::quiet_NaN();
    const double dist = render::dot(e2, q) * inv;
    return dist >= 0 ? dist : std::numeric_limits<double>::quiet_NaN();
}

// Slab test against a box in the container's space (the ray mapped into it).
double rayBox(const render::Vec3d &o, const render::Vec3d &d, const render::BoundingBox &b)
{
    double t0 = 0, t1 = std::numeric_limits<double>::max();
    for (int i = 0; i < 3; ++i) {
        const double oi = o[i], di = d[i];
        if (std::fabs(di) < 1e-15) {
            if (oi < b.min[size_t(i)] || oi > b.max[size_t(i)])
                return std::numeric_limits<double>::quiet_NaN();
            continue;
        }
        double a = (b.min[size_t(i)] - oi) / di, c = (b.max[size_t(i)] - oi) / di;
        if (a > c)
            std::swap(a, c);
        t0 = std::max(t0, a);
        t1 = std::min(t1, c);
        if (t0 > t1)
            return std::numeric_limits<double>::quiet_NaN();
    }
    return t0;
}

} // namespace

// --- placement and rays -------------------------------------------------------------

bool viewPixelToNdc(QPointF pixel, QSize view, QSize output, bool v4, double ndc[2])
{
    if (view.isEmpty() || output.isEmpty())
        return false;
    // The rectangle the view draws the frame into (the SceneView's rule):
    // V3 the whole view; V4 the output frame scaled to fit, centred.
    int x = 0, y = 0, w = view.width(), h = view.height();
    if (v4) {
        const double s = std::min(double(view.width()) / output.width(), double(view.height()) / output.height());
        w = std::max(1, int(std::lround(output.width() * s)));
        h = std::max(1, int(std::lround(output.height() * s)));
        x = (view.width() - w) / 2;
        y = (view.height() - h) / 2;
    }
    ndc[0] = (pixel.x() - x) / w * 2 - 1;
    ndc[1] = 1 - (pixel.y() - y) / h * 2;
    return true;
}

bool viewRay(const render::CameraParams &camera, QPointF pixel, QSize view, QSize output, bool v4, render::Vec3d *origin,
             render::Vec3d *direction)
{
    double ndc[2];
    if (!viewPixelToNdc(pixel, view, output, v4, ndc))
        return false;
    bool ok = false;
    const render::Mat4d inv = camera.viewProjection().inverted(&ok);
    if (!ok)
        return false;
    const render::Vec3d a = inv.mapPoint({ndc[0], ndc[1], -1});
    const render::Vec3d b = inv.mapPoint({ndc[0], ndc[1], 1});
    *origin = a;
    *direction = (b - a).normalized();
    return direction->length() > 0;
}

Handle pickContainer(Runtime &rt, Scene &s, const Runtime::View &v, QPointF pixel)
{
    const auto cam = viewCamera(rt, s, v);
    render::Vec3d o, d;
    if (!cam || !viewRay(*cam, pixel, v.pixels, v.state.displaySize(), s.v4, &o, &d))
        return 0;
    SceneMirror &m = rt.mirror(s);
    Handle best = 0;
    double bestT = std::numeric_limits<double>::max();
    // Pre-order; inactive containers hide their subtrees, locked ones are
    // skipped themselves (NV§4.1 [I]).
    std::function<void(const QList<Container *> &)> walk = [&](const QList<Container *> &items) {
        for (Container *k : items) {
            const Element *el = &k->get().el;
            if (!getU8(kid(el, 0x0301), 1))
                continue;
            if (!getU8(kid(el, 0x0313)) && model::hasGeometry(el)) {
                render::LiveNode *n = m.node(k->handle);
                if (n) {
                    const render::Mat4d world = m.worldMatrix(k->handle);
                    double t = std::numeric_limits<double>::quiet_NaN();
                    if (auto mesh = m.live().geometryMesh(*n)) {
                        const QList<quint32> tri = mesh->triangleIndices();
                        auto vtx = [&](quint32 i) {
                            const render::MeshVertex &mv = mesh->vertices[qsizetype(i)];
                            return world.mapPoint({mv.px, mv.py, mv.pz});
                        };
                        for (qsizetype i = 0; i + 2 < tri.size(); i += 3) {
                            const double h = rayTriangle(o, d, vtx(tri[i]), vtx(tri[i + 1]), vtx(tri[i + 2]));
                            if (!std::isnan(h) && (std::isnan(t) || h < t))
                                t = h;
                        }
                    } else if (n->children.isEmpty()) {
                        // Texts and other generated geometry without a mesh here:
                        // the box of the container in its own space [I].
                        bool ok = false;
                        const render::Mat4d inv = world.inverted(&ok);
                        const render::BoundingBox box = m.live().box(*n);
                        if (ok && box.valid) {
                            const render::Vec3d lo = inv.mapPoint(o), ld = inv.mapVector(d);
                            const double h = rayBox(lo, ld, box);
                            if (!std::isnan(h))
                                t = (world.mapPoint(lo + ld * h) - o).length();
                        }
                    }
                    if (!std::isnan(t) && t < bestT) {
                        bestT = t;
                        best = k->handle;
                    }
                }
            }
            walk(k->children);
        }
    };
    walk(s.roots);
    return best;
}

bool unprojectZ0(Runtime &rt, Scene &s, const Runtime::View &v, QPointF pixel, double out[3])
{
    const auto cam = viewCamera(rt, s, v);
    render::Vec3d o, d;
    if (!cam || !viewRay(*cam, pixel, v.pixels, v.state.displaySize(), s.v4, &o, &d) || std::fabs(d.z) < 1e-12)
        return false;
    const double t = -o.z / d.z;
    const render::Vec3d p = o + d * t;
    out[0] = p.x;
    out[1] = p.y;
    out[2] = 0;
    return true;
}

// --- views in the runtime ----------------------------------------------------------

Runtime::View &Runtime::ensureView(int number)
{
    if (View *v = view(number))
        return *v;
    View nv;
    nv.number = number;
    nv.feed = std::make_shared<ViewFeed>();
    nv.flags.insert(QStringLiteral("SHOW_POSTPROCESSING"), false);
    views.append(nv);
    return views.last();
}

void Runtime::removeView(int number)
{
    for (qsizetype i = 0; i < views.size(); ++i)
        if (views[i].number == number) {
            views.removeAt(i);
            return;
        }
}

void Runtime::publish()
{
    if (!steadyOffsetNs)
        steadyOffsetNs = steadyNowNs() - clock.nsecsElapsed();
    for (View &v : views) {
        if (!v.feed)
            continue;
        bool pushed = false;
        auto push = [&](ViewDelta d) {
            v.feed->push(std::move(d));
            pushed = true;
        };
        Scene *s = v.scene ? scene(v.scene) : nullptr;
        if (s) {
            // A transaction touching many objects (a director stop writing its
            // evaluated values, a large undo) is sent as a rebuild built on a
            // worker, not as hundreds of in-place deltas on the render thread
            // (NF§2.2: "rebuild this subtree" for large transactions).
            const bool large = s->viewChanges.containers.size() > kLargeTransaction;
            if (v.sentScene != v.scene || v.sentRevision != s->revision || large) {
                // NF§2.3: a rebuild for loads, structure edits and scene switches.
                qCDebug(lcNative) << "view" << v.number << "structure delta, revision" << s->revision;
                ViewDelta d;
                d.kind = ViewDelta::Structure;
                d.scene = s->handle;
                d.source = sceneSource(*s);
                push(std::move(d));
                v.sentScene = v.scene;
                v.sentRevision = s->revision;
            } else if (!s->viewChanges.isEmpty()) {
                for (Handle h : std::as_const(s->viewChanges.containers))
                    if (Container *c = container(h)) {
                        ViewDelta d;
                        d.kind = ViewDelta::Container;
                        d.scene = s->handle;
                        d.container = h;
                        d.element = shared(c->inner.isEmpty() ? c->get().el : viewElement(*c));
                        d.references = s->references;
                        d.assets = s->assets;
                        push(std::move(d));
                    }
                ViewDelta values;
                for (Handle h : std::as_const(s->viewChanges.values))
                    if (Container *c = container(h); c && !s->viewChanges.containers.contains(h))
                        values.values.append(containerValues(*c));
                // Repeats are rare (Runtime::containerParamChanged lists a
                // container's parameter once per publish); one is harmless.
                for (const auto &[h, name] : std::as_const(s->viewChanges.geometryParams)) {
                    Container *c = container(h);
                    if (!c || s->viewChanges.containers.contains(h))
                        continue;
                    // The element the last numeric write resolved (Commands::setPluginNumber).
                    const Container::ParamHint &hint = c->paramHint;
                    if (hint.value && hint.data == c->data.get() && hint.version == c->data->version && hint.name == name
                        && hint.slot == QLatin1String("GEOM")) {
                        values.params.append({h, name, hint.value->payload()});
                        continue;
                    }
                    const Element *block = kid(model::geometryPlugin(const_cast<Element *>(&c->get().el)), 0x0624);
                    for (size_t i = 0; block && i + 2 < block->children.size(); ++i)
                        if (block->children[i].id == 0x062E && getString(&block->children[i]) == name) {
                            values.params.append({h, name, block->children[i + 2].payload()});
                            break;
                        }
                }
                if (!values.values.isEmpty() || !values.params.isEmpty()) {
                    values.kind = ViewDelta::Values;
                    values.scene = s->handle;
                    push(std::move(values));
                }
                for (int i : std::as_const(s->viewChanges.cameras))
                    if (const Element *e = sceneListItem(*s, 0x06A9, 0x0270, i)) {
                        ViewDelta d;
                        d.kind = ViewDelta::Camera;
                        d.scene = s->handle;
                        d.index = i;
                        d.element = shared(*e);
                        push(std::move(d));
                    }
                for (int i : std::as_const(s->viewChanges.lights))
                    if (const Element *e = sceneListItem(*s, 0x06A0, 0x05E0, i)) {
                        ViewDelta d;
                        d.kind = ViewDelta::Light;
                        d.scene = s->handle;
                        d.index = i;
                        d.element = shared(*e);
                        push(std::move(d));
                    }
                if (s->viewChanges.globals)
                    if (s->document() && s->document()->child(0x06B0)) {
                        ViewDelta d;
                        d.kind = ViewDelta::Globals;
                        d.scene = s->handle;
                        d.element = shared(globalsElement(s->document()));
                        d.references = s->references;
                        d.assets = s->assets;
                        d.channelImages = s->channelImages;
                        d.v4 = std::make_shared<const render::V4Settings>(v4Settings(*s));
                        push(std::move(d));
                    }
            }
            QList<DirectorClock> clocks = stage::clocks(*this, *s);
            for (DirectorClock &c : clocks)
                c.baseNs += steadyOffsetNs;
            if (!sameClocks(clocks, v.sentClocks)) {
                ViewDelta d;
                d.kind = ViewDelta::Clocks;
                d.scene = s->handle;
                d.clocks = clocks;
                push(std::move(d));
                v.sentClocks = clocks;
            }
        } else if (v.sentScene) {
            ViewDelta d;
            d.kind = ViewDelta::Structure; // no source: the empty view (grid only)
            push(std::move(d));
            v.sentScene = 0;
            v.sentRevision = 0;
            v.sentClocks.clear();
        }
        const ViewState st = stateOf(*this, v);
        if (v.stateDirty || !sameState(st, v.sentState)) {
            ViewDelta d;
            d.kind = ViewDelta::View;
            d.scene = v.scene;
            d.view = st;
            push(std::move(d));
            v.sentState = st;
            v.stateDirty = false;
        }
        if (pushed)
            v.feed->commit(steadyNowNs());
    }
    // Every view showing a scene got its changes (two program layers may show
    // the same scene, PO-54); scenes no view shows rebuild from scratch when shown.
    for (Scene *s : scenes())
        s->viewChanges.clear();
    publishGfx(); // the GFX channels' scenes to the renderers (GFX§8.2, GfxChannels.h)
}

// --- the ViewHost ------------------------------------------------------------------

NativeViewHost::NativeViewHost(Interpreter &in, int number, ClientContext *client)
    : m_in(in)
    , m_number(number)
    , m_client(client)
{
    m_own.name = QStringLiteral("view");
}

Runtime::View *NativeViewHost::view() const
{
    return m_in.runtime().view(m_number);
}

Scene *NativeViewHost::shown() const
{
    Runtime::View *v = view();
    return v && v->scene ? m_in.runtime().scene(v->scene) : nullptr;
}

QString NativeViewHost::editorLocation() const
{
    return QStringLiteral("EDITOR*%1").arg(m_number);
}

QString NativeViewHost::execute(const QString &command, bool *error)
{
    // The view is part of the backend: its commands run as the editor's
    // client (its undo instance, NV§4.2), between the queued commands.
    const Reply r = m_in.run(command, m_client ? *m_client : m_own);
    if (error)
        *error = r.error;
    m_in.runtime().publish();
    return r.wire(command);
}

void NativeViewHost::broadcast(const QString &payload)
{
    emit m_in.broadcast(payload);
}

qint64 NativeViewHost::pick(QPointF devicePixel, QSize viewPixels)
{
    Runtime::View *v = view();
    Scene *s = shown();
    if (!v || !s)
        return 0;
    if (!viewPixels.isEmpty())
        v->pixels = viewPixels;
    return pickContainer(m_in.runtime(), *s, *v, devicePixel);
}

bool NativeViewHost::unproject(QPointF devicePixel, QSize viewPixels, double out[3])
{
    Runtime::View *v = view();
    Scene *s = shown();
    if (!v || !s)
        return false;
    if (!viewPixels.isEmpty())
        v->pixels = viewPixels;
    return unprojectZ0(m_in.runtime(), *s, *v, devicePixel, out);
}

bool NativeViewHost::camera(render::CameraParams *out)
{
    Runtime::View *v = view();
    Scene *s = shown();
    if (!v || !s)
        return false;
    const auto c = viewCamera(m_in.runtime(), *s, *v);
    if (c && out)
        *out = *c;
    return bool(c);
}

bool NativeViewHost::worldMatrix(qint64 container, double out[16])
{
    Container *k = m_in.runtime().container(Handle(container));
    Scene *s = k ? m_in.runtime().scene(k->scene) : nullptr;
    if (!s)
        return false;
    const render::Mat4d m = m_in.runtime().mirror(*s).worldMatrix(container);
    std::copy(m.m.begin(), m.m.end(), out);
    return true;
}

bool NativeViewHost::parentWorldMatrix(qint64 container, double out[16])
{
    Container *k = m_in.runtime().container(Handle(container));
    if (!k)
        return false;
    if (k->parent)
        return worldMatrix(k->parent->handle, out);
    const render::Mat4d id = render::Mat4d::identity();
    std::copy(id.m.begin(), id.m.end(), out);
    return true;
}

bool NativeViewHost::boundingBox(qint64 container, double min[3], double max[3])
{
    Container *k = m_in.runtime().container(Handle(container));
    Scene *s = k ? m_in.runtime().scene(k->scene) : nullptr;
    if (!s)
        return false;
    const render::BoundingBox b = m_in.runtime().mirror(*s).subtreeBox(container);
    if (!b.valid)
        return false;
    for (int i = 0; i < 3; ++i) {
        min[i] = b.min[size_t(i)];
        max[i] = b.max[size_t(i)];
    }
    return true;
}

bool NativeViewHost::sceneBounds(bool withCameras, double min[3], double max[3])
{
    Scene *s = shown();
    if (!s)
        return false;
    SceneMirror &m = m_in.runtime().mirror(*s);
    render::LiveScene &live = m.live();
    render::BoundingBox world;
    // Each active root's subtree box (inactive children are left out by LiveScene::box),
    // its eight corners in world space.
    for (const render::LiveNode *root : live.roots()) {
        if (!root->active)
            continue;
        const render::BoundingBox b = live.box(*root);
        if (!b.valid)
            continue;
        const render::Mat4d w = m.worldMatrix(m.handleOf(root));
        for (int i = 0; i < 8; ++i) {
            const render::Vec3d c = w.mapPoint({b.min[0] + (i & 1 ? b.max[0] - b.min[0] : 0), b.min[1] + (i & 2 ? b.max[1] - b.min[1] : 0),
                                                b.min[2] + (i & 4 ? b.max[2] - b.min[2] : 0)});
            world.add(c.x, c.y, c.z);
        }
    }
    if (!world.valid)
        return false; // an empty scene: nothing to show (the cameras alone are no scene)
    if (withCameras)
        for (int i = 1; i <= int(m.document().cameras.size()); ++i)
            if (i != s->currentCamera)
                if (const auto c = m.camera(i))
                    world.add(c->position.x, c->position.y, c->position.z);
    for (int i = 0; i < 3; ++i) {
        min[i] = world.min[size_t(i)];
        max[i] = world.max[size_t(i)];
    }
    return true;
}

bool NativeViewHost::isLocked(qint64 container)
{
    Container *k = m_in.runtime().container(Handle(container));
    return k && getU8(kid(&k->get().el, 0x0313));
}

QString NativeViewHost::containerLocation(qint64 container) const
{
    return u'#' + QString::number(container);
}

void NativeViewHost::setViewStatus(const QString &text)
{
    emit m_in.viewStatus(m_number, text);
}

void NativeViewHost::viewResized(QSize devicePixels)
{
    if (Runtime::View *v = view(); v && !devicePixels.isEmpty())
        v->pixels = devicePixels;
}

// --- NC§24 view commands -------------------------------------------------------------

Reply Commands::viewObject(int number, ParsedCommand &c, int first)
{
    Runtime::View *v = m_rt.view(number);
    if (!v && number == 1)
        v = &m_rt.ensureView(1);
    if (!v)
        return fail(why::invalidLocation());
    const QStringList steps = c.steps.mid(first);
    const QString prop = steps.join(u'*');
    const QString &verb = c.verb;
    const bool get = verb == QLatin1String("GET"), set = verb == QLatin1String("SET");
    if (prop == QLatin1String("MAIN_LAYER") && verb == QLatin1String("SET_OBJECT")) {
        // V-01: the scene shown → its uuid (null when unsaved); "NULL" clears.
        const QString arg = c.args.value(0);
        if (arg.isEmpty() || arg == QLatin1String("NULL")) {
            v->scene = 0;
            v->hover = 0;
            v->stateDirty = true;
            return ok();
        }
        Scene *s = sceneOf(arg);
        if (!s)
            return fail(why::invalidParameter());
        v->scene = s->handle;
        v->hover = 0;
        v->stateDirty = true;
        startAutoDirectors(*s);
        return ok(s->uuid.isEmpty() ? QStringLiteral("<00000000-0000-0000-0000000000000000>") : s->uuid);
    }
    if ((prop == QLatin1String("FRONT_LAYER") || prop == QLatin1String("BACK_LAYER")) && verb == QLatin1String("SET_OBJECT")) {
        const QString arg = c.args.value(0);
        if (arg.isEmpty() || arg == QLatin1String("NULL"))
            return ok(); // V-02
        return fail(why::notAvailable()); // V-03 D
    }
    for (const char *f : kViewFlags)
        if (prop == QLatin1String(f)) {
            if (get)
                return ok(v->flags.value(prop) ? QStringLiteral("1") : QStringLiteral("0"));
            if (set) {
                if (c.args.isEmpty())
                    return fail(why::arguments());
                v->flags.insert(prop, c.args.value(0) != QLatin1String("0"));
                v->stateDirty = true;
                return ok();
            }
            return fail(why::invalidCommand(verb));
        }
    if (steps.isEmpty() && verb == QLatin1String("DROP")) {
        // V-05 / V-06: hover pick at a view pixel.
        bool okX = false, okY = false;
        const double x = c.args.value(0).toDouble(&okX), y = c.args.value(1).toDouble(&okY);
        if (!okX || !okY)
            return fail(why::arguments());
        if (x < 0 || y < 0) {
            v->hover = 0;
            return ok();
        }
        Scene *s = v->scene ? m_rt.scene(v->scene) : nullptr;
        const Handle h = s ? pickContainer(m_rt, *s, *v, QPointF(x, y)) : 0;
        v->hover = h;
        return ok(h ? loc(h) : QString());
    }
    if (steps.isEmpty() && verb == QLatin1String("UNPROJECT")) {
        bool okX = false, okY = false;
        const double x = c.args.value(0).toDouble(&okX), y = c.args.value(1).toDouble(&okY);
        if (!okX || !okY)
            return fail(why::arguments());
        Scene *s = v->scene ? m_rt.scene(v->scene) : nullptr;
        double p[3] = {0, 0, 0};
        if (s && !unprojectZ0(m_rt, *s, *v, QPointF(x, y), p))
            p[0] = p[1] = p[2] = 0;
        return ok(QStringLiteral("%1 %2 %3").arg(fmt::fixed(p[0]), fmt::fixed(p[1]), fmt::fixed(p[2])));
    }
    // V-08 and anything else of the engine's editor object: deferred.
    return fail(why::notAvailable());
}

} // namespace obc::native
