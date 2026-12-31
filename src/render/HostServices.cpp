#include "HostServices.h"

#include "AssetLibrary.h"
#include "LiveScene.h"
#include "SceneEvaluator.h"
#include "TextGeometry.h"

#include "codec/SceneData.h"

#include "pluginhost/FaultGuard.h"
#include "pluginhost/Scratch.h"

#include <QDateTime>
#include <QLoggingCategory>
#include <QPainterPath>
#include <QTimeZone>
#include <QSemaphore>
#include <QThread>
#include <QThreadPool>
#include <QTransform>
#include <QtGui/private/qtriangulator_p.h>

#include <atomic>
#include <cmath>
#include <cstring>
#include <map>
#include <thread>

Q_LOGGING_CATEGORY(lcHost, "obc.plugin.host")

// The mesh builder of the ABI (SKA§7.2): builds a render::Mesh directly.
struct OBCMeshBuilder {
    obc::render::Mesh mesh;
    std::vector<double> triangles;
};

namespace obc::render {

OBCResult particleParallelFor(pluginhost::ModuleRecord *module, uint32_t count, uint32_t chunk, void (*fn)(void *, uint32_t, uint32_t), void *user);

static_assert(sizeof(OBCVertex) == sizeof(MeshVertex), "OBCVertex is render::MeshVertex");
static_assert(offsetof(OBCVertex, r) == offsetof(MeshVertex, r), "OBCVertex is render::MeshVertex");
static_assert(int(OBC_PRIM_TRIANGLE_FAN) == int(MeshPrimitive::TriangleFan) && int(OBC_PRIM_TRIANGLES) == int(MeshPrimitive::Triangles),
              "primitive types");

class HostServices
{
public:
    static HostContext &hc(OBCCtx *c) { return *static_cast<HostContext *>(c); }
    static const HostContext &hc(const OBCCtx *c) { return *static_cast<const HostContext *>(c); }

    // A host function used outside its callback's thread does nothing (SKA§11).
    static bool ok(OBCCtx *c)
    {
        if (!c)
            return false;
        HostContext &h = hc(c);
        if (h.thread != std::this_thread::get_id()) {
            static std::atomic<bool> once{false};
            if (!once.exchange(true))
                qCWarning(lcHost) << "a plugin called a host function from another thread (OBC_ERR_WRONG_THREAD)";
            return false;
        }
        return true;
    }

    static LiveNode *node(OBCCtx *c, OBCNode n) { return hc(c).scene->nodeOf(n.h); }

    static void record(OBCCtx *c, const QString &text) { c->record(text.constData(), size_t(text.size()) * sizeof(QChar)); }
    static void record(OBCCtx *c, const Vec3d &v)
    {
        const double a[3] = {v.x, v.y, v.z};
        c->record(a, sizeof a); // one value of three words
    }
    // The UTF-16 bytes of a UTF-8 string, as record(QString) would see them, without allocating.
    static void recordUtf8AsUtf16(OBCCtx *c, OBCStr s)
    {
        uint64_t &h = c->reads;
        auto unit = [&h](char16_t u) {
            const unsigned char b[2] = {static_cast<unsigned char>(u & 0xff), static_cast<unsigned char>(u >> 8)};
            for (unsigned char x : b) {
                h ^= x;
                h *= 1099511628211ull;
            }
        };
        const auto *p = reinterpret_cast<const unsigned char *>(s.ptr);
        size_t i = 0;
        while (i < s.len) {
            char32_t cp = p[i];
            int extra = cp < 0x80 ? 0 : cp < 0xE0 ? 1 : cp < 0xF0 ? 2 : 3;
            cp = extra == 0 ? cp : extra == 1 ? (cp & 0x1F) : extra == 2 ? (cp & 0x0F) : (cp & 0x07);
            for (int k = 1; k <= extra && i + size_t(k) < s.len; ++k)
                cp = (cp << 6) | (p[i + size_t(k)] & 0x3F);
            i += size_t(extra) + 1;
            if (cp >= 0x10000) {
                unit(char16_t(0xD800 + ((cp - 0x10000) >> 10)));
                unit(char16_t(0xDC00 + ((cp - 0x10000) & 0x3FF)));
            } else {
                unit(char16_t(cp));
            }
        }
        h ^= 0x1e;
        h *= 1099511628211ull;
    }

    // UTF-8 of a host string in the callback's scratch memory (valid until it returns).
    static OBCStr scratchUtf8(QStringView s)
    {
        const size_t cap = size_t(s.size()) * 3 + 1;
        return utf8Into(s, static_cast<char *>(pluginhost::Scratch::allocate(cap, 1)));
    }

    // UTF-8 of a host string into `out` (room for 3 bytes per UTF-16 unit).
    static OBCStr utf8Into(QStringView s, char *out)
    {
        size_t n = 0;
        for (qsizetype i = 0; i < s.size(); ++i) {
            char32_t cp = s[i].unicode();
            if (QChar::isHighSurrogate(cp) && i + 1 < s.size() && s[i + 1].isLowSurrogate())
                cp = QChar::surrogateToUcs4(char16_t(cp), s[++i].unicode());
            if (cp < 0x80) {
                out[n++] = char(cp);
            } else if (cp < 0x800) {
                out[n++] = char(0xC0 | (cp >> 6));
                out[n++] = char(0x80 | (cp & 0x3F));
            } else if (cp < 0x10000) {
                out[n++] = char(0xE0 | (cp >> 12));
                out[n++] = char(0x80 | ((cp >> 6) & 0x3F));
                out[n++] = char(0x80 | (cp & 0x3F));
            } else {
                out[n++] = char(0xF0 | (cp >> 18));
                out[n++] = char(0x80 | ((cp >> 12) & 0x3F));
                out[n++] = char(0x80 | ((cp >> 6) & 0x3F));
                out[n++] = char(0x80 | (cp & 0x3F));
            }
        }
        return OBCStr{out, n};
    }

    static bool equalsUtf8(const QString &a, OBCStr b)
    {
        return QAnyStringView::compare(QStringView(a), QUtf8StringView(b.ptr, qsizetype(b.len))) == 0;
    }

    static void write(OBCCtx *c, const PendingWrite &w)
    {
        HostContext &h = hc(c);
        if (h.buffer && h.writes)
            h.writes->append(w);
        else
            h.scene->applyWrite(w);
    }

    // A string for a write: in the scene's arena (deferred writes keep it until the pass ends).
    static std::pair<quint32, quint32> text(OBCCtx *c, OBCStr s)
    {
        LiveScene &sc = *hc(c).scene;
        const quint32 off = sc.arena(s.ptr ? s.ptr : "", s.ptr ? s.len : 0);
        return {off, quint32(s.ptr ? s.len : 0)};
    }
    static void immediateDone(OBCCtx *c, quint32 off)
    {
        HostContext &h = hc(c);
        if (!(h.buffer && h.writes))
            h.scene->m_writeBytes.truncate(off);
    }

    static bool finite(const Vec3d &v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

    // --- SCEN ------------------------------------------------------------------------------------

    static void getTransform(OBCCtx *c, OBCNode nh, uint32_t fields, OBCTransform *out)
    {
        if (!out)
            return;
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        if (!n)
            return;
        if (fields & OBC_TF_POSITION) {
            record(c, n->position);
            out->position = {n->position.x, n->position.y, n->position.z};
        }
        if (fields & OBC_TF_ROTATION) {
            record(c, n->rotation);
            out->rotation = {n->rotation.x, n->rotation.y, n->rotation.z};
        }
        if (fields & OBC_TF_SCALING) {
            record(c, n->scaling);
            out->scaling = {n->scaling.x, n->scaling.y, n->scaling.z};
        }
        if (fields & OBC_TF_CENTER) {
            record(c, n->center);
            out->center = {n->center.x, n->center.y, n->center.z};
        }
        if (fields & OBC_TF_ACTIVE) {
            c->record(n->active ? 1.0 : 0.0);
            out->active = n->active ? 1 : 0;
        }
        if (fields & OBC_TF_ALPHA) {
            c->record(n->alpha);
            out->alpha = n->alpha;
            out->alpha_on = n->alphaOn ? 1 : 0;
        }
        if (fields & OBC_TF_ROTATION_ORDER) {
            c->record(double(n->rotationOrder));
            out->rotation_order = uint32_t(n->rotationOrder);
        }
    }

    static obc_bool getActive(OBCCtx *c, OBCNode nh)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        if (!n)
            return 0;
        c->record(n->active ? 1.0 : 0.0);
        return n->active ? 1 : 0;
    }

    static OBCBox toBox(OBCCtx *c, const BoundingBox &b)
    {
        c->record(b.valid ? 1.0 : 0.0);
        c->record(b.min.data(), sizeof b.min);
        c->record(b.max.data(), sizeof b.max);
        OBCBox o{};
        for (int i = 0; i < 3; ++i) {
            o.min[i] = b.min[size_t(i)];
            o.max[i] = b.max[size_t(i)];
        }
        o.valid = b.valid ? 1 : 0;
        return o;
    }

    static OBCBox geometryBox(OBCCtx *c, OBCNode nh)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        if (!n)
            return OBCBox{};
        bool measured = false, standIn = false;
        const BoundingBox b = hc(c).scene->geometryBox(*n, &measured, &standIn);
        c->textMeasured |= measured;
        c->textStandIn |= standIn;
        return toBox(c, b);
    }

    static OBCBox box(OBCCtx *c, OBCNode nh, OBCNode exclude)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        if (!n)
            return OBCBox{};
        bool measured = false, standIn = false;
        const BoundingBox b = hc(c).scene->box(*n, exclude.h ? node(c, exclude) : nullptr, &measured, &standIn);
        c->textMeasured |= measured;
        c->textStandIn |= standIn;
        return toBox(c, b);
    }

    static OBCResult worldMatrix(OBCCtx *c, OBCNode nh, OBCMat4 *out)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        if (!n || !out)
            return OBC_ERR_STALE_HANDLE;
        HostContext &h = hc(c);
        Mat4d m;
        if (h.buffer) {
            const std::function<Mat4d(const LiveNode *)> world = [&](const LiveNode *x) -> Mat4d {
                if (auto it = h.worldMatrices.constFind(x); it != h.worldMatrices.cend())
                    return *it;
                const Mat4d w = x->parent ? world(x->parent) * x->localMatrix() : x->localMatrix();
                h.worldMatrices.insert(x, w);
                return w;
            };
            m = world(n);
        } else {
            m = n->localMatrix();
            for (const LiveNode *p = n->parent; p; p = p->parent)
                m = p->localMatrix() * m;
        }
        std::copy(m.m.begin(), m.m.end(), out->m);
        return OBC_OK;
    }

    static obc_bool hasText(OBCCtx *c, OBCNode nh)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        return n && n->geometry.isText() ? 1 : 0;
    }

    static OBCStr text(OBCCtx *c, OBCNode nh)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        if (!n)
            return OBCStr{"", 0};
        const LiveGeometry &g = n->geometry;
        record(c, g.text);
        if (g.textUtf8Revision != g.revision) {
            // Into the node's buffer: no allocation once it is large enough.
            const qsizetype cap = g.text.size() * 3;
            if (g.textUtf8.capacity() < cap || g.textUtf8.isDetached() == false)
                g.textUtf8.reserve(std::max<qsizetype>(cap, 64));
            g.textUtf8.resize(cap);
            const OBCStr u = utf8Into(g.text, g.textUtf8.data());
            g.textUtf8.resize(qsizetype(u.len));
            g.textUtf8Revision = g.revision;
        }
        return OBCStr{g.textUtf8.constData(), size_t(g.textUtf8.size())};
    }

    static void geometryInfo(OBCCtx *c, OBCNode nh, OBCGeometryInfo *out)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        if (!n || !out)
            return;
        const LiveGeometry &g = n->geometry;
        static const uint32_t sources[] = {OBC_GEOMETRY_NONE,       OBC_GEOMETRY_PLUGIN, OBC_GEOMETRY_CLASSIC_TEXT,
                                           OBC_GEOMETRY_V4_TEXT,    OBC_GEOMETRY_IMAGE_QUAD, OBC_GEOMETRY_RECT,
                                           OBC_GEOMETRY_QUAD,       OBC_GEOMETRY_ASSET,  OBC_GEOMETRY_OTHER};
        out->source = sources[int(g.source)];
        out->cls = OBCClass{g.instance ? g.instance->pluginClass().handle : 0};
        out->plugin_name = g.source == LiveGeometry::PluginGeometry ? scratchUtf8(g.plugin) : OBCStr{"", 0};
        out->instance = OBCInstance{g.instance ? g.instance->handle : 0};
        out->generation = g.generation;
        out->on = g.on ? 1 : 0;
        out->is_text = g.isText() ? 1 : 0;
        out->revision = g.revision;
    }

    static const OBCParamBlock *geometryParams(OBCCtx *c, OBCNode nh)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        if (!n)
            return nullptr;
        const LiveGeometry &g = n->geometry;
        record(c, g.plugin);
        c->record(double(g.revision));
        c->record(double(g.instance ? g.instance->revision() : 0));
        return g.instance ? g.instance->block() : nullptr;
    }

    static double geometryParam(OBCCtx *c, OBCNode nh, OBCStr name, double fallback)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        if (!n)
            return fallback;
        const QString key = QString::fromUtf8(name.ptr, qsizetype(name.len));
        double v = fallback;
        const LiveGeometry &g = n->geometry;
        if (g.isText() && key == QLatin1String("KERNING")) // the classic text's spacing (PB4D§5)
            v = g.tracking;
        else if (g.isText() && key == QLatin1String("LINE_SPACING"))
            v = g.lineSpacing;
        else if (g.isText() && key == QLatin1String("WORD_SPACING"))
            v = g.wordSpacing;
        else
            v = g.instance ? g.instance->number(key, fallback) : g.params.number(key, fallback);
        c->record(v);
        return v;
    }

    static OBCNode parent(OBCCtx *c, OBCNode nh)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        return OBCNode{n && n->parent ? n->parent->handle : 0};
    }
    static uint32_t childCount(OBCCtx *c, OBCNode nh)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        return n ? uint32_t(n->children.size()) : 0;
    }
    static OBCNode child(OBCCtx *c, OBCNode nh, uint32_t i)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        return OBCNode{n && i < uint32_t(n->children.size()) ? n->children[qsizetype(i)]->handle : 0};
    }
    static uint32_t rootCount(OBCCtx *c) { return ok(c) ? uint32_t(hc(c).scene->roots().size()) : 0; }
    static OBCNode root(OBCCtx *c, uint32_t i)
    {
        if (!ok(c))
            return OBCNode{0};
        const auto &r = hc(c).scene->roots();
        return OBCNode{i < uint32_t(r.size()) ? r[qsizetype(i)]->handle : 0};
    }
    static uint32_t index(OBCCtx *c, OBCNode nh)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        return n ? uint32_t(n->index) : 0;
    }
    static uint32_t siblingCount(OBCCtx *c, OBCNode nh)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        return n ? uint32_t(n->siblings(*hc(c).scene).size()) : 0;
    }
    static OBCNode sibling(OBCCtx *c, OBCNode nh, uint32_t i)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        if (!n)
            return OBCNode{0};
        const auto &s = n->siblings(*hc(c).scene);
        return OBCNode{i < uint32_t(s.size()) ? s[qsizetype(i)]->handle : 0};
    }
    static OBCStr name(OBCCtx *c, OBCNode nh)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        return n ? scratchUtf8(n->name) : OBCStr{"", 0};
    }
    static OBCStr treePath(OBCCtx *c, OBCNode nh)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        return n ? scratchUtf8(n->treePath()) : OBCStr{"", 0};
    }

    static OBCNode findByName(OBCCtx *c, OBCStr name)
    {
        if (!ok(c))
            return OBCNode{0};
        recordUtf8AsUtf16(c, name);
        for (LiveNode *n : hc(c).scene->nodes())
            if (equalsUtf8(n->name, name))
                return OBCNode{n->handle};
        return OBCNode{0};
    }

    static OBCNode findByPath(OBCCtx *c, OBCStr path)
    {
        if (!ok(c))
            return OBCNode{0};
        recordUtf8AsUtf16(c, path);
        const QString p = QString::fromUtf8(path.ptr, qsizetype(path.len));
        const QString t = p.trimmed();
        LiveScene &sc = *hc(c).scene;
        LiveNode *n = t.startsWith(QLatin1String("CONTAINER|")) || t.startsWith(QLatin1String("T0/")) || t == QLatin1String("T0")
                          ? sc.findByTreePath(p, c->instance ? sc.ownerOf(*c->instance) : nullptr)
                          : sc.findByPath(p);
        return OBCNode{n ? n->handle : 0};
    }

    static OBCNode containerParam(OBCCtx *c, uint32_t i)
    {
        if (!ok(c) || !c->instance || i >= c->instance->count())
            return OBCNode{0};
        InstanceRecord &p = *c->instance;
        const ParamInfo &d = p.pluginClass().params[i];
        if (!d.textual())
            return OBCNode{0};
        const QString &ref = p.present(int(i)) ? p.textAt(int(i)) : d.defText;
        record(c, ref);
        if (ref.isEmpty())
            return OBCNode{0};
        if (!p.nodeResolved(int(i))) {
            LiveNode *n = hc(c).scene->findByTreePath(ref, hc(c).scene->ownerOf(p));
            p.setResolvedNode(int(i), OBCNode{n ? n->handle : 0});
        }
        return p.resolvedNode(int(i));
    }

    static OBCInstance functionInstance(OBCCtx *c, OBCNode nh, OBCStr className)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        if (!n)
            return OBCInstance{0};
        for (const auto &f : n->functions)
            if (f->pluginClass().nameUtf8 == QByteArrayView(className.ptr, qsizetype(className.len)))
                return OBCInstance{f->handle};
        return OBCInstance{0};
    }
    static OBCInstance shaderInstance(OBCCtx *c, OBCNode nh)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        return OBCInstance{n && n->shader ? n->shader->handle : 0};
    }
    static OBCInstance sceneInstance(OBCCtx *c, OBCStr className)
    {
        if (!ok(c))
            return OBCInstance{0};
        for (const auto &p : hc(c).scene->m_scenePlugins)
            if (p->pluginClass().nameUtf8 == QByteArrayView(className.ptr, qsizetype(className.len)))
                return OBCInstance{p->handle};
        return OBCInstance{0};
    }
    static OBCNode owner(OBCCtx *c, OBCInstance i)
    {
        InstanceRecord *p = ok(c) ? hc(c).scene->instanceOf(i.h) : nullptr;
        const LiveNode *n = p ? static_cast<const LiveNode *>(p->owner) : nullptr;
        return OBCNode{n ? n->handle : 0};
    }
    static OBCClass instanceClass(OBCCtx *c, OBCInstance i)
    {
        InstanceRecord *p = ok(c) ? hc(c).scene->instanceOf(i.h) : nullptr;
        return OBCClass{p ? p->pluginClass().handle : 0};
    }

    static void setTransform(OBCCtx *c, OBCNode nh, uint32_t fields, const OBCTransform *v)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        if (!n || !v)
            return;
        auto put = [&](PendingWrite::Kind kind, const OBCVec3 &x) {
            PendingWrite w;
            w.kind = kind;
            w.node = n;
            w.v = Vec3d{x.x, x.y, x.z};
            if (!finite(w.v)) {
                static std::atomic<bool> once{false};
                if (!once.exchange(true))
                    qCWarning(lcHost) << "plugin" << c->instance->name() << "wrote a non-finite transformation";
                if (hc(c).scene->options().strict)
                    return;
            }
            write(c, w);
        };
        if (fields & OBC_TF_POSITION)
            put(PendingWrite::Position, v->position);
        if (fields & OBC_TF_ROTATION)
            put(PendingWrite::Rotation, v->rotation);
        if (fields & OBC_TF_SCALING)
            put(PendingWrite::Scaling, v->scaling);
        if (fields & OBC_TF_CENTER)
            put(PendingWrite::Center, v->center);
        if (fields & OBC_TF_ROTATION_ORDER) { // ABI 1.5 (RotationsOrder, PB4E§7)
            PendingWrite w;
            w.kind = PendingWrite::RotationOrder;
            w.node = n;
            w.d = double(std::min<uint32_t>(v->rotation_order, 5));
            write(c, w);
        }
        if (fields & OBC_TF_ACTIVE) {
            PendingWrite w;
            w.kind = PendingWrite::Active;
            w.node = n;
            w.d = v->active ? 1 : 0;
            write(c, w);
        }
        if ((fields & OBC_TF_ALPHA) && std::isfinite(v->alpha)) {
            PendingWrite w;
            w.kind = PendingWrite::Alpha;
            w.node = n;
            w.d = v->alpha;
            write(c, w);
        }
    }

    static void setActive(OBCCtx *c, OBCNode nh, obc_bool on)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        if (!n)
            return;
        PendingWrite w;
        w.kind = PendingWrite::Active;
        w.node = n;
        w.d = on ? 1 : 0;
        write(c, w);
    }

    static void setText(OBCCtx *c, OBCNode nh, OBCStr s)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        if (!n)
            return;
        PendingWrite w;
        w.kind = PendingWrite::Text;
        w.node = n;
        std::tie(w.textOff, w.textLen) = text(c, s);
        write(c, w);
        immediateDone(c, w.textOff);
    }

    static void setTextOverride(OBCCtx *c, OBCNode nh, OBCStr s, obc_bool on)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        if (!n)
            return;
        PendingWrite w;
        w.kind = PendingWrite::TextOverride;
        w.node = n;
        w.d = on ? 1 : 0;
        std::tie(w.textOff, w.textLen) = text(c, s);
        write(c, w);
        immediateDone(c, w.textOff);
    }

    static OBCResult moveSibling(OBCCtx *c, OBCNode nh, uint32_t index)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        if (!n)
            return OBC_ERR_STALE_HANDLE;
        if (c->buffer)
            return OBC_ERR_WRONG_DOMAIN;
        return hc(c).scene->moveSibling(*n, int(index)) ? OBC_OK : OBC_ERR_INVALID_ARG;
    }

    // --- SCEN version 3 (ABI 1.3): tree edits of the evaluated scene (SK-Q14) -----------------
    // --- SCEN v4 (ABI 1.5, SKA§17, PB4E) ---
    static OBCResult setBoxOverride(OBCCtx *c, OBCNode nh, const OBCBox *b)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        if (!n)
            return OBC_ERR_STALE_HANDLE;
        std::optional<BoundingBox> box;
        if (b) {
            BoundingBox x;
            for (int k = 0; k < 3; ++k) {
                x.min[size_t(k)] = b->min[k];
                x.max[size_t(k)] = b->max[k];
            }
            x.valid = true;
            box = x;
        }
        const bool same = n->boxOverride.has_value() == box.has_value()
                       && (!box || (n->boxOverride->min == box->min && n->boxOverride->max == box->max));
        if (!same) {
            n->boxOverride = box;
            hc(c).scene->geometryChanged(*n);
        }
        return OBC_OK;
    }
    static OBCResult camera(OBCCtx *c, OBCCameraInfo *out)
    {
        if (!ok(c) || !out || out->struct_size < sizeof(OBCCameraInfo))
            return OBC_ERR_INVALID_ARG;
        const CameraParams cam = hc(c).scene->camera();
        const Mat4d m = cam.cameraToWorld();
        auto v3 = [](const Vec3d &v) { return OBCVec3{v.x, v.y, v.z}; };
        out->view = uint32_t(cam.view);
        out->position = v3(cam.position);
        out->pan = cam.pan;
        out->tilt = cam.tilt;
        out->twist = cam.twist;
        out->fovy = cam.fovy;
        out->right = v3(m.mapVector({1, 0, 0}).normalized());
        out->up = v3(m.mapVector({0, 1, 0}).normalized());
        out->forward = v3(m.mapVector({0, 0, -1}).normalized());
        return OBC_OK;
    }
    // SCEN version 11 (ABI 1.17, SKA§29).
    static double frameAspect(OBCCtx *c)
    {
        return ok(c) ? hc(c).scene->camera().aspect : 16.0 / 9.0;
    }
    static OBCResult framePosition(OBCCtx *c, const OBCVec3 *world, double *out)
    {
        if (!ok(c) || !world || !out)
            return OBC_ERR_INVALID_ARG;
        bool inFront = true;
        const Vec3d ndc = hc(c).scene->camera().projectNdc({world->x, world->y, world->z}, &inFront);
        if (!inFront || !std::isfinite(ndc.x) || !std::isfinite(ndc.y))
            return OBC_ERR_GENERIC;
        out[0] = (ndc.x + 1.0) * 0.5;
        out[1] = (1.0 - ndc.y) * 0.5;
        return OBC_OK;
    }
    static obc_bool hasMaterial(OBCCtx *c, OBCNode nh)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        return n && n->source && n->source->material ? 1 : 0;
    }
    static OBCResult setMaterial(OBCCtx *c, OBCNode nh, const OBCMaterial *m)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        if (!n)
            return OBC_ERR_STALE_HANDLE;
        if (!m) {
            n->material.reset();
            return OBC_OK;
        }
        auto a4 = [](const OBCColor &x) { return std::array<float, 4>{x.r, x.g, x.b, x.a}; };
        MaterialOverride o;
        o.ambient = a4(m->ambient);
        o.diffuse = a4(m->diffuse);
        o.specular = a4(m->specular);
        o.emission = a4(m->emission);
        o.shininess = std::clamp(m->shininess, 0.0, 128.0);
        o.alpha = std::clamp(m->alpha, 0.0, 1.0);
        n->material = o;
        return OBC_OK;
    }
    static obc_bool hasAnimation(OBCCtx *c, OBCNode nh)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        return n && hc(c).scene->hasAnimation(*n) ? 1 : 0;
    }
    static OBCResult setTimeOffset(OBCCtx *c, OBCNode nh, double seconds)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        if (!n)
            return OBC_ERR_STALE_HANDLE;
        if (!std::isfinite(seconds))
            return OBC_ERR_INVALID_ARG;
        n->timeOffset = seconds;
        return OBC_OK;
    }
    static OBCResult setPathAnimation(OBCCtx *c, OBCNode nh, const OBCPathAnimation *a)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        if (!n)
            return OBC_ERR_STALE_HANDLE;
        if (!a) {
            hc(c).scene->setPathAnimation(*n, nullptr);
            return OBC_OK;
        }
        if (a->struct_size < sizeof(OBCPathAnimation) || (a->point_count && !a->points) || (a->key_count && !a->keys))
            return OBC_ERR_INVALID_ARG;
        auto p = std::make_shared<PathAnimation>();
        p->smooth = a->spline != OBC_PATH_LINEAR;
        for (uint32_t i = 0; i < a->point_count; ++i)
            p->points.push_back(Vec3d{a->points[i].x, a->points[i].y, a->points[i].z});
        for (uint32_t i = 0; i < a->key_count; ++i)
            p->keys.emplace_back(a->keys[2 * i], a->keys[2 * i + 1]);
        p->prepare();
        hc(c).scene->setPathAnimation(*n, std::move(p));
        return OBC_OK;
    }
    static OBCResult pathAnimation(OBCCtx *c, OBCNode nh, OBCPathAnimation *out, uint32_t capacity)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        if (!n)
            return OBC_ERR_STALE_HANDLE;
        if (!out || out->struct_size < sizeof(OBCPathAnimation))
            return OBC_ERR_INVALID_ARG;
        if (!n->pathAnimation)
            return OBC_ERR_GENERIC;
        const PathAnimation &p = *n->pathAnimation;
        out->spline = p.smooth ? OBC_PATH_SMOOTH : OBC_PATH_LINEAR;
        out->point_count = uint32_t(p.points.size());
        out->key_count = uint32_t(p.keys.size());
        if (auto *pts = const_cast<OBCVec3 *>(out->points))
            for (uint32_t i = 0; i < out->point_count && i < capacity; ++i)
                pts[i] = OBCVec3{p.points[i].x, p.points[i].y, p.points[i].z};
        if (auto *keys = const_cast<double *>(out->keys))
            for (uint32_t i = 0; i < out->key_count && i < capacity; ++i) {
                keys[2 * i] = p.keys[i].first;
                keys[2 * i + 1] = p.keys[i].second;
            }
        return OBC_OK;
    }
    static OBCResult removeFunction(OBCCtx *c, OBCInstance ih)
    {
        InstanceRecord *p = ok(c) ? hc(c).scene->instanceOf(ih.h) : nullptr;
        if (!p)
            return OBC_ERR_STALE_HANDLE;
        if (c->buffer)
            return OBC_ERR_WRONG_DOMAIN;
        if (p == c->instance)
            return OBC_ERR_INVALID_ARG;
        return hc(c).scene->removeFunction(*p) ? OBC_OK : OBC_ERR_INVALID_ARG;
    }

    // --- SCEN v5 (ABI 1.7, SKA§19, PB4H): texture services ---
    static OBCResult setTextureOverride(OBCCtx *c, OBCNode nh, const OBCTextureOverride *o)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        if (!n)
            return OBC_ERR_STALE_HANDLE;
        if (!o) {
            n->texture.reset();
            return OBC_OK;
        }
        if (o->struct_size < sizeof(OBCTextureOverride))
            return OBC_ERR_INVALID_ARG;
        TextureOverride t = n->texture.value_or(TextureOverride{});
        if (o->fields & OBC_TEX_IMAGE) {
            if (o->width <= 0 || o->height <= 0) {
                t.hasImage = false;
                t.image = QImage();
            } else {
                if (!o->pixels || o->stride < size_t(o->width) * 4 || o->width > 16384 || o->height > 16384)
                    return OBC_ERR_INVALID_ARG;
                QImage img(o->width, o->height, QImage::Format_RGBA8888);
                for (int y = 0; y < o->height; ++y)
                    std::memcpy(img.scanLine(y), o->pixels + size_t(y) * o->stride, size_t(o->width) * 4);
                t.hasImage = true;
                t.image = img;
            }
        }
        if (o->fields & OBC_TEX_REMOVED)
            t.removed = o->removed != 0;
        if (o->fields & OBC_TEX_QUALITY)
            t.quality = int(std::clamp<uint32_t>(o->quality, 1, 3));
        if (o->fields & OBC_TEX_MAPPING) {
            if (!std::isfinite(o->scaling[0]) || !std::isfinite(o->scaling[1]) || !std::isfinite(o->position[0]) || !std::isfinite(o->position[1]))
                return OBC_ERR_INVALID_ARG;
            t.mapping = o->mapping == 2 ? 2 : 1;
            t.scaling = {o->scaling[0], o->scaling[1]};
            t.position = {o->position[0], o->position[1]};
        }
        if (o->fields & OBC_TEX_BORDER)
            t.border = std::array<float, 4>{o->border.r, o->border.g, o->border.b, o->border.a};
        if (o->fields & OBC_TEX_COMPONENT) {
            t.component = int(std::min<uint32_t>(o->component, 2));
            t.grey = std::clamp(o->grey, 0.0f, 1.0f);
            t.alpha = std::clamp(o->alpha, 0.0f, 1.0f);
        }
        if (o->fields & OBC_TEX_IMAGE_OF)
            t.imageOf = o->image_of.h && node(c, o->image_of) ? o->image_of.h : 0;
        t.revision = (n->texture ? n->texture->revision : 0) + 1;
        n->texture = std::move(t);
        return OBC_OK;
    }
    static OBCResult textureState(OBCCtx *c, OBCNode nh, OBCTextureState *out)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        if (!n)
            return OBC_ERR_STALE_HANDLE;
        if (!out || out->struct_size < sizeof(OBCTextureState))
            return OBC_ERR_INVALID_ARG;
        LiveScene &sc = *hc(c).scene;
        out->has_texture = sc.hasTexture(*n) ? 1 : 0;
        out->overridden = n->texture ? 1 : 0;
        const QImage img = out->has_texture ? sc.textureImage(*n) : QImage();
        out->width = img.width();
        out->height = img.height();
        const codec::SceneTexture *st = n->source && n->source->texture ? &*n->source->texture : nullptr;
        out->mapping = st && st->mapping.present() ? st->mapping.value : 1;
        out->quality = st && st->quality.present() ? st->quality.value : 3;
        out->scaling[0] = st && st->scale.present() ? st->scale.value[0] : 1;
        out->scaling[1] = st && st->scale.present() ? st->scale.value[1] : 1;
        out->position[0] = st && st->position.present() ? st->position.value[0] : 0;
        out->position[1] = st && st->position.present() ? st->position.value[1] : 0;
        if (n->texture && n->texture->quality)
            out->quality = uint32_t(*n->texture->quality);
        if (n->texture && n->texture->mapping) {
            out->mapping = uint32_t(*n->texture->mapping);
            out->scaling[0] = n->texture->scaling[0];
            out->scaling[1] = n->texture->scaling[1];
            out->position[0] = n->texture->position[0];
            out->position[1] = n->texture->position[1];
        }
        return OBC_OK;
    }
    static OBCResult setSceneBackground(OBCCtx *c, OBCStr reference, obc_bool key)
    {
        if (!ok(c))
            return OBC_ERR_INVALID_ARG;
        hc(c).scene->setSceneBackground(QString::fromUtf8(reference.ptr, qsizetype(reference.len)), key != 0);
        return OBC_OK;
    }

    // SCEN v6 (ABI 1.9, SKA§21, PTS§6): an image property of a container built-in, written
    // through the scene's command path with the OBC-internal verb SET_IMAGE (the interpreter
    // keeps the current image when the reference does not resolve).
    static OBCResult setImageProperty(OBCCtx *c, OBCNode nh, OBCStr property, OBCStr image)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        if (!n)
            return OBC_ERR_STALE_HANDLE;
        const QString prop = qs(property).trimmed();
        const QString ref = qs(image).trimmed();
        if (ref.isEmpty())
            return OBC_ERR_INVALID_ARG;
        static const QLatin1String slotsPrefix("TEXTURE_SLOT_PLUGIN*SLOTS*");
        if (prop.startsWith(slotsPrefix) && prop.endsWith(QLatin1String("*TEXTURE"))) {
            QString name = prop.mid(slotsPrefix.size(), prop.size() - slotsPrefix.size() - 8);
            if (name.startsWith(u'$'))
                name = name.mid(1);
            bool found = false;
            if (n->source && n->source->hasTextureSlots)
                for (const codec::SceneContainer::TextureSlot &t : n->source->textureSlots)
                    found = found || codec::fieldText(t.name) == name;
            if (!found)
                return OBC_ERR_GENERIC; // a missing slot: nothing changes (PTS§6)
        } else if (prop == QLatin1String("MATERIAL_DEFINITION*COLOR") || prop == QLatin1String("MATERIAL_DEFINITION*EMISSIVE")) {
            if (!n->source || (!n->source->v4Material && !n->source->v4MaterialRef.present()))
                return OBC_ERR_GENERIC;
        } else {
            return OBC_ERR_INVALID_ARG;
        }
        QString names;
        for (const LiveNode *k = n; k; k = k->parent)
            names.prepend(u'$' + k->name);
        const QByteArray cmd = (QStringLiteral("THIS_SCENE*TREE*") + names + u'*' + prop + QStringLiteral(" SET_IMAGE ") + ref).toUtf8();
        PendingWrite w;
        w.kind = PendingWrite::Command;
        std::tie(w.textOff, w.textLen) = text(c, OBCStr{cmd.constData(), size_t(cmd.size())});
        write(c, w);
        immediateDone(c, w.textOff);
        return OBC_OK;
    }

    // SCEN v7 (ABI 1.10, SKA§22): the container's command-language location.
    static OBCStr location(OBCCtx *c, OBCNode nh)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        if (!n)
            return OBCStr{"", 0};
        const LiveScene::InterpreterLink &link = hc(c).scene->interpreterLink();
        const qint64 h = link.handle ? link.handle(*n) : 0;
        return scratchUtf8(u'#' + QString::number(h > 0 ? h : qint64(n->handle)));
    }

    // SCEN v8 (ABI 1.11, SKA§23): a function instance's command-language location.
    static OBCStr instanceLocation(OBCCtx *c, OBCInstance i)
    {
        InstanceRecord *p = ok(c) ? hc(c).scene->instanceOf(i.h) : nullptr;
        const LiveNode *n = p ? static_cast<const LiveNode *>(p->owner) : nullptr;
        const LiveScene::InterpreterLink &link = hc(c).scene->interpreterLink();
        const qint64 h = n && link.instance ? link.instance(*n, p->pluginClass().name) : 0;
        return h > 0 ? scratchUtf8(u'#' + QString::number(h)) : OBCStr{"", 0};
    }

    static OBCNode copyNode(OBCCtx *c, OBCNode src, OBCNode parent, uint32_t index)
    {
        LiveNode *s = ok(c) ? node(c, src) : nullptr;
        LiveNode *p = s && parent.h ? node(c, parent) : nullptr; // a null parent: a root (ABI 1.5)
        if (!s || (parent.h && !p) || c->buffer)
            return OBCNode{0};
        LiveNode *n = hc(c).scene->copyNode(*s, p, int(index));
        return OBCNode{n ? n->handle : 0};
    }
    // SCEN v9 (ABI 1.14, SKA§26).
    static OBCNode createNode(OBCCtx *c, OBCNode parent, uint32_t index, OBCStr name)
    {
        LiveNode *p = ok(c) && parent.h ? node(c, parent) : nullptr; // a null parent: a root
        if (!ok(c) || (parent.h && !p) || c->buffer)
            return OBCNode{0};
        LiveNode *n = hc(c).scene->createNode(p, int(std::min<uint32_t>(index, 1u << 30)), QString::fromUtf8(name.ptr ? name.ptr : "", qsizetype(name.len)));
        return OBCNode{n ? n->handle : 0};
    }
    static OBCResult setClassicText(OBCCtx *c, OBCNode nh, OBCStr text, OBCStr font)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        if (!n)
            return OBC_ERR_STALE_HANDLE;
        if (c->buffer)
            return OBC_ERR_WRONG_DOMAIN;
        return hc(c).scene->setClassicText(*n, QString::fromUtf8(text.ptr ? text.ptr : "", qsizetype(text.len)),
                                           QString::fromUtf8(font.ptr ? font.ptr : "", qsizetype(font.len)))
                   ? OBC_OK
                   : OBC_ERR_INVALID_ARG;
    }
    static OBCResult removeNode(OBCCtx *c, OBCNode nh)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        if (!n)
            return OBC_ERR_STALE_HANDLE;
        if (c->buffer)
            return OBC_ERR_WRONG_DOMAIN;
        return hc(c).scene->removeNode(*n) ? OBC_OK : OBC_ERR_INVALID_ARG;
    }
    static OBCResult setName(OBCCtx *c, OBCNode nh, OBCStr name)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        if (!n)
            return OBC_ERR_STALE_HANDLE;
        if (c->buffer)
            return OBC_ERR_WRONG_DOMAIN;
        hc(c).scene->setName(*n, QString::fromUtf8(name.ptr ? name.ptr : "", qsizetype(name.len)));
        return OBC_OK;
    }
    static OBCInstance addFunction(OBCCtx *c, OBCNode nh, OBCStr className)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        if (!n || c->buffer)
            return OBCInstance{0};
        InstanceRecord *p = hc(c).scene->addFunction(*n, QString::fromUtf8(className.ptr ? className.ptr : "", qsizetype(className.len)));
        return OBCInstance{p ? p->handle : 0};
    }

    static void setGeometryParam(OBCCtx *c, OBCNode nh, OBCStr name, double v)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        if (!n)
            return;
        PendingWrite w;
        w.kind = PendingWrite::GeometryParam;
        w.node = n;
        w.d = v;
        std::tie(w.nameOff, w.nameLen) = text(c, name);
        write(c, w);
        immediateDone(c, w.nameOff);
    }

    static void setSkin(OBCCtx *c, OBCNode nh, const float *matrices, uint32_t bones)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        if (!n)
            return;
        PendingWrite w;
        w.kind = PendingWrite::Skin;
        w.node = n;
        std::tie(w.textOff, w.textLen) = text(c, OBCStr{reinterpret_cast<const char *>(matrices), matrices ? size_t(bones) * 64 : 0});
        write(c, w);
        immediateDone(c, w.textOff);
    }

    // SCEN version 12 (ABI 1.22, SKA§34.3): the container-function instances of a class, tree order.
    static uint32_t functionInstances(OBCCtx *c, OBCStr className, OBCInstance *out, uint32_t capacity)
    {
        if (!ok(c))
            return 0;
        const QByteArrayView want(className.ptr, qsizetype(className.len));
        uint32_t count = 0;
        for (const LiveNode *n : hc(c).scene->nodes()) {
            for (const auto &f : n->functions)
                if (f->active && f->pluginClass().nameUtf8 == want) { // a switched-off modifier does nothing (PRT§1.4 [I])
                    if (out && count < capacity)
                        out[count] = OBCInstance{f->handle};
                    ++count;
                    c->record(&f->handle, sizeof f->handle);
                }
        }
        c->record(&count, sizeof count);
        return count;
    }

    // SCEN version 13 (ABI 1.23, SKA§35): the boundary of n's mesh, edges of exactly one triangle with the
    // vertices joined by position (within 10⁻⁵ of the extent), object space. One result per mesh (the mesh is cached until the
    // container's geometry changes): a few recent ones per thread.
    static const QList<OBCVec3> &outlineOf(const std::shared_ptr<const Mesh> &mesh)
    {
        struct Entry {
            std::weak_ptr<const Mesh> mesh;
            QList<OBCVec3> points;
        };
        thread_local std::array<Entry, 8> cache;
        thread_local size_t next = 0;
        for (Entry &e : cache)
            if (!e.mesh.expired() && e.mesh.lock() == mesh)
                return e.points;
        Entry &e = cache[next++ % cache.size()];
        e.mesh = mesh;
        e.points.clear();
        // Joined on a grid of 10⁻⁵ of the mesh's extent (a generator's seam: sin 2π is not 0).
        const BoundingBox bb = mesh->bounds();
        const double extent = std::max({bb.max[0] - bb.min[0], bb.max[1] - bb.min[1], bb.max[2] - bb.min[2], 1e-9});
        const double grid = extent * 1e-5;
        std::map<std::array<qint64, 3>, quint32> ids;
        QList<quint32> id(mesh->vertices.size());
        for (qsizetype i = 0; i < mesh->vertices.size(); ++i) {
            const MeshVertex &v = mesh->vertices[i];
            const std::array<qint64, 3> key{qint64(std::llround(v.px / grid)), qint64(std::llround(v.py / grid)), qint64(std::llround(v.pz / grid))};
            id[i] = ids.try_emplace(key, quint32(ids.size())).first->second;
        }
        const QList<quint32> tri = mesh->triangleIndices();
        QHash<quint64, std::pair<int, std::pair<quint32, quint32>>> edges; // welded edge → uses, a stored pair
        QList<quint64> order;
        auto add = [&](quint32 a, quint32 b) {
            const quint32 ia = id[a], ib = id[b];
            if (ia == ib)
                return;
            const quint64 key = (quint64(std::min(ia, ib)) << 32) | std::max(ia, ib);
            auto it = edges.find(key);
            if (it == edges.end()) {
                edges.insert(key, {1, {a, b}});
                order << key;
            } else {
                ++it->first;
            }
        };
        for (qsizetype i = 0; i + 2 < tri.size(); i += 3) {
            add(tri[i], tri[i + 1]);
            add(tri[i + 1], tri[i + 2]);
            add(tri[i + 2], tri[i]);
        }
        for (quint64 key : std::as_const(order)) {
            const auto &u = edges[key];
            if (u.first != 1)
                continue;
            const MeshVertex &va = mesh->vertices[u.second.first], &vb = mesh->vertices[u.second.second];
            e.points << OBCVec3{va.px, va.py, va.pz} << OBCVec3{vb.px, vb.py, vb.pz};
        }
        return e.points;
    }

    static uint32_t geometryOutline(OBCCtx *c, OBCNode nh, OBCVec3 *out, uint32_t capacity)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        uint32_t count = 0;
        if (n) {
            if (const std::shared_ptr<const Mesh> mesh = hc(c).scene->geometryMesh(*n)) {
                const QList<OBCVec3> &pts = outlineOf(mesh);
                count = uint32_t(pts.size() / 2);
                if (out)
                    std::memcpy(out, pts.constData(), sizeof(OBCVec3) * 2 * std::min(count, capacity));
                c->record(pts.constData(), size_t(pts.size()) * sizeof(OBCVec3));
            }
        }
        c->record(&count, sizeof count);
        return count;
    }

    // --- PRTC (ABI 1.22, SKA§34.1) -----------------------------------------------------------------

    static OBCParticle *particlesBegin(OBCCtx *c, uint32_t capacity)
    {
        if (!ok(c) || !c->instance)
            return nullptr;
        return hc(c).scene->beginParticles(*c->instance, capacity);
    }
    static OBCResult particlesPublish(OBCCtx *c, uint32_t count, const OBCParticleSettings *s)
    {
        if (!ok(c) || !c->instance || !s)
            return OBC_ERR_INVALID_ARG;
        return hc(c).scene->publishParticles(*c->instance, count, *s);
    }
    static void particlesClear(OBCCtx *c)
    {
        if (ok(c) && c->instance)
            hc(c).scene->clearParticles(*c->instance);
    }
    static OBCResult particlesParallelFor(OBCCtx *c, uint32_t count, uint32_t chunk, void (*fn)(void *, uint32_t, uint32_t), void *user)
    {
        if (!ok(c) || !c->instance || !fn)
            return OBC_ERR_INVALID_ARG;
        return particleParallelFor(c->instance->pluginClass().module, count, chunk, fn, user);
    }
    static void particlesRequestReset(OBCCtx *c)
    {
        if (ok(c) && c->instance)
            hc(c).scene->requestParticleReset(*c->instance);
    }

    // --- PARM ------------------------------------------------------------------------------------

    static const OBCParamBlock *block(OBCCtx *c)
    {
        if (!ok(c) || !c->instance)
            return nullptr;
        return c->instance->block(InstanceRecord::ChangeSet(hc(c).changeSet));
    }

    static const OBCParamBlock *blockOf(OBCCtx *c, OBCInstance other)
    {
        InstanceRecord *p = ok(c) ? hc(c).scene->instanceOf(other.h) : nullptr;
        if (!p)
            return nullptr;
        const uint64_t r = p->revision();
        c->record(&r, sizeof r);
        return p->block();
    }

    static InstanceRecord *target(OBCCtx *c, OBCInstance t)
    {
        if (!ok(c))
            return nullptr;
        return t.h == 0 ? c->instance : hc(c).scene->instanceOf(t.h);
    }

    static OBCResult setNumber(OBCCtx *c, OBCInstance t, uint32_t index, double v)
    {
        InstanceRecord *p = target(c, t);
        if (!p)
            return OBC_ERR_STALE_HANDLE;
        if (index >= p->count())
            return OBC_ERR_INVALID_ARG;
        if (!p->pluginClass().params[index].numeric())
            return OBC_ERR_TYPE;
        PendingWrite w;
        w.kind = PendingWrite::Param;
        w.plugin = p;
        w.index = int(index);
        w.d = v;
        write(c, w);
        return OBC_OK;
    }

    static OBCResult setColor(OBCCtx *c, OBCInstance t, uint32_t index, OBCColor v)
    {
        InstanceRecord *p = target(c, t);
        if (!p)
            return OBC_ERR_STALE_HANDLE;
        if (index >= p->count())
            return OBC_ERR_INVALID_ARG;
        if (!p->pluginClass().params[index].isColor())
            return OBC_ERR_TYPE;
        PendingWrite w;
        w.kind = PendingWrite::ParamColor;
        w.plugin = p;
        w.index = int(index);
        w.color = {v.r, v.g, v.b, v.a};
        write(c, w);
        return OBC_OK;
    }

    static OBCResult setParamText(OBCCtx *c, OBCInstance t, uint32_t index, OBCStr v)
    {
        InstanceRecord *p = target(c, t);
        if (!p)
            return OBC_ERR_STALE_HANDLE;
        if (index >= p->count())
            return OBC_ERR_INVALID_ARG;
        if (!p->pluginClass().params[index].textual())
            return OBC_ERR_TYPE;
        PendingWrite w;
        w.kind = PendingWrite::ParamText;
        w.plugin = p;
        w.index = int(index);
        std::tie(w.textOff, w.textLen) = text(c, v);
        write(c, w);
        immediateDone(c, w.textOff);
        return OBC_OK;
    }

    static OBCResult setContainer(OBCCtx *c, OBCInstance t, uint32_t index, OBCNode nh)
    {
        LiveNode *n = nh.h ? (ok(c) ? node(c, nh) : nullptr) : nullptr;
        const QString ref = n ? QStringLiteral("CONTAINER|") + n->treePath() : QString();
        const QByteArray u = ref.toUtf8();
        return setParamText(c, t, index, OBCStr{u.constData(), size_t(u.size())});
    }

    static OBCClass findClass(OBCCtx *, uint32_t kind, OBCStr name)
    {
        const ClassRecord *cls = pluginHost().findClass(kind, QString::fromUtf8(name.ptr, qsizetype(name.len)));
        return OBCClass{cls ? cls->handle : 0};
    }

    static int32_t paramIndex(OBCClass cls, OBCStr name)
    {
        const ClassRecord *c = pluginHost().classByHandle(cls.h);
        return c ? c->paramIndexUtf8(name.ptr, name.len) : -1;
    }

    static uint32_t paramCount(OBCClass cls)
    {
        const ClassRecord *c = pluginHost().classByHandle(cls.h);
        return c ? uint32_t(c->params.size()) : 0;
    }

    // PARM version 2 (ABI 1.13, SKA§25).
    static uint32_t paramType(OBCClass cls, uint32_t index)
    {
        const ClassRecord *c = pluginHost().classByHandle(cls.h);
        return c && index < c->params.size() ? c->params[index].type : 0u;
    }

    // PARM version 3 (ABI 1.17, SKA§29).
    static OBCResult setSavedNumber(OBCCtx *c, uint32_t index, double v, obc_bool on)
    {
        if (!ok(c) || !c->instance)
            return OBC_ERR_STALE_HANDLE;
        InstanceRecord &p = *c->instance;
        if (index >= p.count())
            return OBC_ERR_INVALID_ARG;
        const uint32_t type = p.pluginClass().params[index].type;
        if (type != OBC_PARAM_FLOAT && type != OBC_PARAM_SLIDER_FLOAT && type != OBC_PARAM_INT && type != OBC_PARAM_BOOL)
            return OBC_ERR_TYPE;
        if (on)
            p.savedNumbers.insert(int(index), v);
        else
            p.savedNumbers.remove(int(index));
        return OBC_OK;
    }

    static void guiRefresh(OBCCtx *) {} // the renderer shows no plugin pages

    static obc_bool isAnimated(OBCCtx *c, OBCInstance i, uint32_t index)
    {
        InstanceRecord *p = target(c, i);
        if (!p)
            return 0;
        for (const LiveScene::Anim &a : hc(c).scene->m_anims)
            if (a.plugin == p && a.index == int(index))
                return 1;
        return 0;
    }

    // --- TEXT, ASST, ANIM, CMND ----------------------------------------------------------------

    static obc_bool systemFontMeasured(OBCCtx *c, OBCNode nh)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        return n && hc(c).scene->textStandIn(*n) ? 1 : 0;
    }

    // TEXT v2 (ABI 1.2, SK-Q22): characters and their per-character effect state.
    static const TextGeometry *layout(OBCCtx *c, LiveNode *n)
    {
        if (!n || !n->geometry.isText())
            return nullptr;
        auto t = hc(c).scene->textLayout(*n);
        // The text a classic record set was computed for: its measurement gates the run like a
        // measured box (PMS§3), so a scene as loaded draws its stored records (PB4A§2.2).
        if (n->geometry.storedCharFx)
            c->textMeasured = true;
        return t.get(); // kept alive by the scene's cache until the geometry changes
    }

    static uint32_t charCount(OBCCtx *c, OBCNode nh)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        if (!n || !n->geometry.isText())
            return 0;
        record(c, n->geometry.displayText.value_or(n->geometry.text));
        const TextGeometry *t = layout(c, n);
        if (t)
            return uint32_t(t->chars.size());
        // No font at all: the characters without a layout.
        return uint32_t(n->geometry.displayText.value_or(n->geometry.text).toUcs4().size());
    }

    static OBCResult charInfo(OBCCtx *c, OBCNode nh, uint32_t index, OBCCharInfo *out)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        if (!n || !out)
            return OBC_ERR_INVALID_ARG;
        if (!n->geometry.isText())
            return OBC_ERR_NOT_AVAILABLE;
        const TextGeometry *t = layout(c, n);
        OBCCharInfo o{};
        o.struct_size = sizeof o;
        if (t && index < uint32_t(t->chars.size())) {
            const TextChar &ch = t->chars[index];
            o.code = uint32_t(ch.code);
            o.line = uint32_t(std::max(0, ch.line));
            o.has_outline = ch.ink.valid ? 1 : 0;
            o.origin = {ch.x, ch.y, 0};
            o.advance = ch.advance;
            for (int i = 0; i < 3; ++i) {
                o.ink.min[i] = ch.ink.min[size_t(i)];
                o.ink.max[i] = ch.ink.max[size_t(i)];
            }
            o.ink.valid = ch.ink.valid ? 1 : 0;
        } else {
            const QList<uint> u = n->geometry.displayText.value_or(n->geometry.text).toUcs4();
            if (index >= uint32_t(u.size()))
                return OBC_ERR_INVALID_ARG;
            o.code = u[index];
        }
        const double rec[6] = {double(o.code), o.origin.x, o.origin.y, o.advance, o.ink.min[0], o.ink.max[1]};
        c->record(rec, sizeof rec);
        const size_t n0 = std::min<size_t>(out->struct_size ? out->struct_size : sizeof o, sizeof o);
        std::memcpy(out, &o, n0);
        out->struct_size = uint32_t(n0);
        return OBC_OK;
    }

    static CharFx fromAbi(const OBCCharFx &f)
    {
        CharFx x;
        x.scale = {f.scale.x, f.scale.y, f.scale.z};
        x.position = {f.position.x, f.position.y, f.position.z};
        x.rotation = {f.rotation.x, f.rotation.y, f.rotation.z};
        x.size = f.size;
        x.anchorOffset = {f.anchor_offset.x, f.anchor_offset.y, f.anchor_offset.z};
        x.anchor = f.anchor;
        x.used = f.used;
        x.alpha = {f.alpha[0], f.alpha[1]};
        x.color = {f.color[0], f.color[1]};
        if (f.struct_size >= offsetof(OBCCharFx, shadow) + sizeof(f.shadow)) // ABI 1.4
            x.shadow = {f.shadow.x, f.shadow.y, f.shadow.z};
        return x;
    }

    static OBCResult getCharFx(OBCCtx *c, OBCNode nh, uint32_t index, OBCCharFx *out)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        if (!n || !out)
            return OBC_ERR_INVALID_ARG;
        if (!n->geometry.isText())
            return OBC_ERR_NOT_AVAILABLE;
        const CharFx x = index < uint32_t(n->geometry.charFx.size()) ? n->geometry.charFx[index] : CharFx{};
        OBCCharFx o{};
        o.struct_size = sizeof o;
        o.fields = 0x7FF;
        o.scale = {x.scale[0], x.scale[1], x.scale[2]};
        o.position = {x.position[0], x.position[1], x.position[2]};
        o.rotation = {x.rotation[0], x.rotation[1], x.rotation[2]};
        o.size = x.size;
        o.anchor_offset = {x.anchorOffset[0], x.anchorOffset[1], x.anchorOffset[2]};
        o.anchor = x.anchor;
        o.used = x.used;
        o.alpha[0] = x.alpha[0];
        o.alpha[1] = x.alpha[1];
        o.color[0] = x.color[0];
        o.color[1] = x.color[1];
        o.shadow = {x.shadow[0], x.shadow[1], x.shadow[2]};
        c->record(&o.scale, sizeof(OBCCharFx) - offsetof(OBCCharFx, scale));
        const size_t n0 = std::min<size_t>(out->struct_size ? out->struct_size : sizeof o, sizeof o);
        std::memcpy(out, &o, n0);
        out->struct_size = uint32_t(n0);
        return OBC_OK;
    }

    static OBCResult setCharFx(OBCCtx *c, OBCNode nh, uint32_t index, const OBCCharFx *fx)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        if (!n || !fx || fx->struct_size < offsetof(OBCCharFx, shadow)) // the 1.2 record or longer
            return OBC_ERR_INVALID_ARG;
        if (!n->geometry.isText())
            return OBC_ERR_NOT_AVAILABLE;
        if (index > 1u << 20)
            return OBC_ERR_INVALID_ARG;
        HostContext &h = hc(c);
        h.scene->m_charWriters.insert(h.instance);
        if (h.buffer && h.writes) {
            PendingWrite w;
            w.kind = PendingWrite::CharEffect;
            w.node = n;
            w.index = int(index);
            w.textOff = quint32(h.scene->m_charWrites.size());
            h.scene->m_charWrites.append({fx->fields, fx->used_clear, fromAbi(*fx)});
            h.writes->append(w);
        } else {
            h.scene->setCharFx(*n, int(index), fx->fields, fromAbi(*fx), fx->used_clear);
        }
        return OBC_OK;
    }

    static void resetCharFx(OBCCtx *c, OBCNode nh)
    {
        LiveNode *n = ok(c) ? node(c, nh) : nullptr;
        if (!n || !n->geometry.isText())
            return;
        PendingWrite w;
        w.kind = PendingWrite::CharEffectReset;
        w.node = n;
        write(c, w);
    }

    static OBCImage resolveImage(OBCCtx *c, OBCStr reference)
    {
        if (!ok(c))
            return OBCImage{0};
        return OBCImage{hc(c).scene->resolveImage(QString::fromUtf8(reference.ptr, qsizetype(reference.len)))};
    }

    static OBCResult imageInfo(OBCCtx *c, OBCImage img, OBCImageInfo *out)
    {
        if (!ok(c) || !out)
            return OBC_ERR_INVALID_ARG;
        const QImage i = hc(c).scene->stageImage(img.h);
        if (i.isNull())
            return OBC_ERR_STALE_HANDLE;
        out->width = i.width();
        out->height = i.height();
        out->has_alpha = hc(c).scene->imageHasAlpha(i) ? 1 : 0;
        return OBC_OK;
    }

    static const uint8_t *imagePixels(OBCCtx *c, OBCImage img, uint32_t format, size_t *stride)
    {
        if (!ok(c) || format != OBC_PIXELS_RGBA8)
            return nullptr;
        LiveScene &sc = *hc(c).scene;
        if (img.h < 1 || img.h > sc.m_images.size())
            return nullptr;
        const QImage &i = sc.m_images[size_t(img.h - 1)];
        if (stride)
            *stride = size_t(i.bytesPerLine());
        return i.constBits();
    }

    static void releasePixels(OBCCtx *, OBCImage) {}

    static double stageTime(OBCCtx *c) { return ok(c) ? hc(c).scene->stageTime() : 0.0; }
    static double directorTime(OBCCtx *c, OBCStr director)
    {
        if (!ok(c))
            return 0;
        LiveScene &sc = *hc(c).scene;
        return SceneEvaluator::directorTime(sc.document(), QString::fromUtf8(director.ptr, qsizetype(director.len)), sc.stageTime());
    }
    static obc_bool directorRunning(OBCCtx *, OBCStr) { return 0; } // the renderer evaluates given times
    static int64_t fieldNumber(OBCCtx *c) { return ok(c) ? hc(c).scene->m_field : 0; }
    static double fieldRate(OBCCtx *) { return 60.0; }

    // --- ANIM version 2 (ABI 1.4): the wall clock (SKA§16, PB4D§0) ---------------------------------
    static int64_t wallClockNs(OBCCtx *c) { return ok(c) ? hc(c).scene->wallClockNs() : 0; }

    // A POSIX TZ string "std offset[dst[offset][,rule]]" (PB4D§2): the standard offset and, with a
    // dst name, the US daylight rule the C runtime applies when no rule is given (second Sunday of
    // March 02:00 → first Sunday of November 02:00); explicit ",M…" rules are ignored (approximate).
    struct PosixZone {
        QString stdName, dstName;
        int stdOffset = 0; // seconds east of UTC
        bool valid = false;
    };
    static PosixZone parsePosixZone(const QString &tz)
    {
        PosixZone z;
        qsizetype i = 0;
        auto name = [&]() {
            QString n;
            if (i < tz.size() && tz[i] == u'<') {
                ++i;
                while (i < tz.size() && tz[i] != u'>')
                    n += tz[i++];
                if (i < tz.size())
                    ++i;
            } else {
                while (i < tz.size() && tz[i].isLetter())
                    n += tz[i++];
            }
            return n;
        };
        auto offset = [&](int *out) {
            if (i >= tz.size() || !(tz[i] == u'+' || tz[i] == u'-' || tz[i].isDigit()))
                return false;
            int sign = 1;
            if (tz[i] == u'+' || tz[i] == u'-')
                sign = tz[i++] == u'-' ? -1 : 1;
            int parts[3] = {0, 0, 0};
            for (int k = 0; k < 3; ++k) {
                if (i >= tz.size() || !tz[i].isDigit())
                    return k > 0;
                int v = 0;
                while (i < tz.size() && tz[i].isDigit())
                    v = v * 10 + tz[i++].digitValue();
                parts[k] = v;
                if (i < tz.size() && tz[i] == u':')
                    ++i;
                else
                    break;
            }
            *out = -sign * (parts[0] * 3600 + parts[1] * 60 + parts[2]); // POSIX: west is positive
            return true;
        };
        z.stdName = name();
        if (z.stdName.size() < 3 || !offset(&z.stdOffset))
            return z;
        z.dstName = name();
        if (!z.dstName.isEmpty()) {
            int dstOffset = 0;
            offset(&dstOffset); // the dst offset is implied (std + 1 h); an explicit one is accepted and ignored
        }
        z.valid = i >= tz.size() || tz[i] == u',';
        return z;
    }
    static bool usDaylight(const QDateTime &local)
    {
        const QDate d = local.date();
        auto nthSunday = [&](int month, int n) {
            QDate first(d.year(), month, 1);
            int day = 1 + (7 - first.dayOfWeek()) % 7; // the first Sunday (Qt: Sunday = 7)
            return QDate(d.year(), month, day + 7 * (n - 1));
        };
        const QDateTime start(nthSunday(3, 2), QTime(2, 0), QTimeZone::UTC), end(nthSunday(11, 1), QTime(2, 0), QTimeZone::UTC);
        const QDateTime l(d, local.time(), QTimeZone::UTC);
        return l >= start && l < end;
    }
    static OBCResult localTime(OBCCtx *c, int64_t unixNs, OBCStr zone, OBCLocalTime *out)
    {
        if (!ok(c) || !out || out->struct_size < sizeof(OBCLocalTime))
            return OBC_ERR_INVALID_ARG;
        const QString z = QString::fromUtf8(zone.ptr ? zone.ptr : "", qsizetype(zone.len)).trimmed();
        const qint64 secs = qint64(unixNs >= 0 ? unixNs / 1000000000 : -((-unixNs + 999999999) / 1000000000));
        const int nanos = int(unixNs - secs * 1000000000);
        const QDateTime utc = QDateTime::fromSecsSinceEpoch(secs, QTimeZone::UTC);
        QDateTime local;
        QString abbrev;
        int offset = 0;
        bool dst = false;
        QTimeZone tz = z.isEmpty() ? QTimeZone::systemTimeZone() : QTimeZone(z.toUtf8());
#if defined(Q_OS_WIN) || defined(Q_OS_DARWIN)
        // The Windows zones have no abbreviations ("GMT-07:00"), nor macOS's for a POSIX id such
        // as PST8PDT ("GMT-7"): a POSIX rule keeps its own names.
        const bool usePosix = !z.isEmpty() && parsePosixZone(z).valid;
#else
        const bool usePosix = false;
#endif
        if (!usePosix && tz.isValid() && (z.isEmpty() || QTimeZone::isTimeZoneIdAvailable(z.toUtf8()))) {
            local = utc.toTimeZone(tz);
            offset = tz.offsetFromUtc(utc);
            dst = tz.isDaylightTime(utc);
            abbrev = tz.abbreviation(utc);
        } else {
            const PosixZone p = parsePosixZone(z);
            if (!p.valid)
                return OBC_ERR_INVALID_ARG;
            offset = p.stdOffset;
            abbrev = p.stdName;
            if (!p.dstName.isEmpty()) {
                const QDateTime std = utc.addSecs(offset);
                if (usDaylight(std)) {
                    offset += 3600;
                    dst = true;
                    abbrev = p.dstName;
                }
            }
            local = utc.addSecs(offset);
        }
        OBCLocalTime o{};
        o.struct_size = sizeof o;
        const QDate d = local.date();
        const QTime t = local.time();
        o.year = d.year();
        o.month = d.month();
        o.day = d.day();
        o.hour = t.hour();
        o.minute = t.minute();
        o.second = t.second();
        o.nanosecond = nanos;
        o.weekday = d.dayOfWeek() % 7;
        o.yearday = d.dayOfYear() - 1;
        o.utc_offset = offset;
        o.dst = dst ? 1 : 0;
        const QByteArray a = abbrev.toUtf8().left(int(sizeof o.zone) - 1);
        std::memcpy(o.zone, a.constData(), size_t(a.size()));
        std::memcpy(out, &o, sizeof o);
        return OBC_OK;
    }

    static OBCResult postCommand(OBCCtx *c, OBCStr command)
    {
        if (!ok(c))
            return OBC_ERR_WRONG_THREAD;
        PendingWrite w;
        w.kind = PendingWrite::Command;
        std::tie(w.textOff, w.textLen) = text(c, command);
        write(c, w);
        immediateDone(c, w.textOff);
        return OBC_OK;
    }

    // --- DATA (ABI 1.1, SKA§13) ---------------------------------------------------------------
    static QString qs(OBCStr s) { return QString::fromUtf8(s.ptr, qsizetype(s.len)); }
    static OBCResult dataSubscribe(OBCCtx *c, OBCStr field)
    {
        if (!ok(c))
            return OBC_ERR_WRONG_THREAD;
        if (!c->instance)
            return OBC_ERR_INVALID_ARG;
        hc(c).scene->dataSubscribe(*c->instance, qs(field));
        return OBC_OK;
    }
    static void dataUnsubscribeAll(OBCCtx *c)
    {
        if (ok(c) && c->instance)
            hc(c).scene->dataUnsubscribeAll(*c->instance);
    }
    // A plugin's writes need a DataPool scene plugin in its own scene (PC4C§2, §10 [V]): dropped otherwise.
    static int32_t dataAssign(OBCCtx *c, OBCStr text)
    {
        if (!ok(c))
            return OBC_ERR_WRONG_THREAD;
        if (!hc(c).scene->dataWritable())
            return 0;
        if (c->buffer) // DATA v2 (ABI 1.8): applied after the function pass, in call order
            return hc(c).scene->dataDefer(LiveScene::parseAssignments(qs(text)));
        return hc(c).scene->dataAssign(qs(text));
    }
    static OBCResult dataSetField(OBCCtx *c, OBCStr field, OBCStr value)
    {
        if (!ok(c))
            return OBC_ERR_WRONG_THREAD;
        if (!hc(c).scene->dataWritable())
            return OBC_OK;
        QString v = qs(value);
        // A field the instance registered by its own name is its scoped one (PB4K§9).
        const QString f = hc(c).scene->dataScoped(c->instance, qs(field));
        if (c->buffer) { // DATA v2 (ABI 1.8): applied after the function pass
            v.replace(u';', u' ');
            hc(c).scene->dataDefer({{f.trimmed(), v}});
            return OBC_OK;
        }
        hc(c).scene->dataSet(f, v);
        return OBC_OK;
    }
    static obc_bool dataGetField(OBCCtx *c, OBCStr field, OBCStr *out)
    {
        if (!ok(c) || !out)
            return 0;
        const auto v = hc(c).scene->dataField(hc(c).scene->dataScoped(c->instance, qs(field)));
        if (!v)
            return 0;
        *out = scratchUtf8(*v);
        return 1;
    }
    static void dataClear(OBCCtx *c)
    {
        if (ok(c))
            hc(c).scene->dataClear();
    }
    // DATA v3 (ABI 1.12, SKA§24): writer / structure registrations (PC4C§10).
    static OBCResult dataRegisterField(OBCCtx *c, OBCStr field, uint32_t flags)
    {
        if (!ok(c))
            return OBC_ERR_WRONG_THREAD;
        if (!c->instance)
            return OBC_ERR_INVALID_ARG;
        hc(c).scene->dataRegister(*c->instance, qs(field), (flags & OBC_DATA_STRUCTURE) != 0);
        return OBC_OK;
    }
    static void dataUnregisterField(OBCCtx *c, OBCStr field)
    {
        if (ok(c) && c->instance)
            hc(c).scene->dataUnregister(*c->instance, qs(field));
    }
    // DATA v4 (ABI 1.15, SKA§27): the shared-memory maps (PB4N§3, §16).
    static OBCResult shmSubscribe(OBCCtx *c, uint32_t scope, OBCStr key)
    {
        if (!ok(c))
            return OBC_ERR_WRONG_THREAD;
        if (!c->instance || scope > OBC_SHM_DISTRIBUTED || key.len == 0)
            return OBC_ERR_INVALID_ARG;
        hc(c).scene->shmSubscribe(*c->instance, scope, qs(key));
        return OBC_OK;
    }
    static void shmUnsubscribeAll(OBCCtx *c)
    {
        if (ok(c) && c->instance)
            hc(c).scene->shmUnsubscribeAll(*c->instance);
    }
    static OBCResult shmSet(OBCCtx *c, uint32_t scope, OBCStr key, OBCStr value)
    {
        if (!ok(c))
            return OBC_ERR_WRONG_THREAD;
        if (scope > OBC_SHM_DISTRIBUTED || key.len == 0)
            return OBC_ERR_INVALID_ARG;
        if (c->buffer)
            return OBC_ERR_WRONG_DOMAIN;
        hc(c).scene->shmSet(scope, qs(key), qs(value));
        return OBC_OK;
    }
    static obc_bool shmGet(OBCCtx *c, uint32_t scope, OBCStr key, OBCStr *out)
    {
        if (!ok(c) || !out || scope > OBC_SHM_DISTRIBUTED)
            return 0;
        const auto v = hc(c).scene->shmValue(scope, qs(key));
        if (!v)
            return 0;
        *out = scratchUtf8(*v);
        return 1;
    }

    // CMND.execute_command (SKA§9.2, §22): answered by the scene's owning interpreter outside
    // execute; a truncated reply is kept for the retry with the same command text.
    static OBCResult executeCommand(OBCCtx *c, OBCStr command, OBCReplyBuf *reply)
    {
        if (!ok(c))
            return OBC_ERR_WRONG_THREAD;
        const LiveScene::InterpreterLink &link = hc(c).scene->interpreterLink();
        if (c->buffer || !link.execute)
            return OBC_ERR_WRONG_DOMAIN; // a draw-only host: the plugin falls back to its SCEN / posted writes
        static thread_local QByteArray keptCommand, keptReply;
        const QByteArray cmd(command.ptr ? command.ptr : "", qsizetype(command.len));
        QByteArray answer;
        if (!keptCommand.isNull() && keptCommand == cmd) {
            answer = keptReply;
        } else {
            answer = link.execute(QString::fromUtf8(cmd)).toUtf8();
        }
        keptCommand = QByteArray();
        keptReply = QByteArray();
        if (!reply)
            return OBC_OK;
        reply->length = size_t(answer.size());
        if (size_t(answer.size()) > reply->capacity || !reply->data) {
            keptCommand = cmd.isNull() ? QByteArray("") : cmd;
            keptReply = answer;
            return OBC_ERR_TRUNCATED;
        }
        if (!answer.isEmpty())
            std::memcpy(reply->data, answer.constData(), size_t(answer.size()));
        return OBC_OK;
    }
    // CMND v2 (ABI 1.10, SKA§22): the error of the parameter change being handled.
    static void reportError(OBCCtx *c, OBCStr message)
    {
        if (!ok(c))
            return;
        const LiveScene::InterpreterLink &link = hc(c).scene->interpreterLink();
        if (link.error)
            link.error(qs(message));
    }
};

namespace {

// --- GEOM ----------------------------------------------------------------------------------------

void geomReserve(OBCMeshBuilder *b, uint32_t vertices, uint32_t primitives)
{
    b->mesh.vertices.reserve(qsizetype(vertices));
    b->mesh.primitives.reserve(qsizetype(primitives));
}

void geomBegin(OBCMeshBuilder *b, uint32_t type)
{
    b->mesh.beginPrimitive(MeshPrimitive::Type(type <= uint32_t(OBC_PRIM_TRIANGLES) ? type : uint32_t(OBC_PRIM_TRIANGLES)));
}

uint32_t geomAdd(OBCMeshBuilder *b, const OBCVertex *v)
{
    MeshVertex m;
    m.px = v->px;
    m.py = v->py;
    m.pz = v->pz;
    m.nx = v->nx;
    m.ny = v->ny;
    m.nz = v->nz;
    m.u = v->u;
    m.v = v->v;
    m.r = v->r;
    m.g = v->g;
    m.b = v->b;
    m.a = v->a;
    return uint32_t(b->mesh.add(m));
}

void geomAddN(OBCMeshBuilder *b, const OBCVertex *v, uint32_t n)
{
    for (uint32_t i = 0; i < n; ++i)
        geomAdd(b, v + i);
}

void geomEnd(OBCMeshBuilder *b)
{
    b->mesh.endPrimitive();
}

void geomSetFlags(OBCMeshBuilder *b, uint32_t flags)
{
    b->mesh.vertexColors = flags & OBC_MESH_VERTEX_COLORS;
    if (flags & OBC_MESH_VERTEX_ALPHA)
        b->mesh.vertexAlpha = true;
    b->mesh.layoutKnown = !(flags & OBC_MESH_LAYOUT_UNKNOWN);
}

void geomSetNote(OBCMeshBuilder *b, OBCStr note)
{
    b->mesh.note = QString::fromUtf8(note.ptr, qsizetype(note.len));
}

uint32_t geomVertexCount(const OBCMeshBuilder *b)
{
    return uint32_t(b->mesh.vertices.size());
}

OBCVertex *geomVertexAt(OBCMeshBuilder *b, uint32_t i)
{
    if (i >= uint32_t(b->mesh.vertices.size()))
        return nullptr;
    return reinterpret_cast<OBCVertex *>(&b->mesh.vertices[qsizetype(i)]);
}

// Triangles of a closed outline that may cross itself (the Filled Area of a
// curve with a loop), with Qt's triangulator: odd-even fill [I].
const double *geomTriangulate(OBCMeshBuilder *b, const double *xy, uint32_t points, uint32_t *outPoints)
{
    b->triangles.clear();
    if (outPoints)
        *outPoints = 0;
    if (points < 3)
        return b->triangles.data();
    QPainterPath path;
    path.setFillRule(Qt::OddEvenFill);
    path.moveTo(xy[0], xy[1]);
    for (uint32_t i = 1; i < points; ++i)
        path.lineTo(xy[2 * i], xy[2 * i + 1]);
    path.closeSubpath();
    // The triangulator works in fixed point: scale up for precision.
    constexpr double Scale = 64;
    const QTriangleSet set = qTriangulate(path, QTransform::fromScale(Scale, Scale));
    const void *data = set.indices.data();
    for (int i = 0; i < set.indices.size(); ++i) {
        const quint32 k = set.indices.type() == QVertexIndexVector::UnsignedInt ? static_cast<const quint32 *>(data)[i]
                                                                                : static_cast<const quint16 *>(data)[i];
        b->triangles.push_back(set.vertices[2 * k] / Scale);
        b->triangles.push_back(set.vertices[2 * k + 1] / Scale);
    }
    if (outPoints)
        *outPoints = uint32_t(b->triangles.size() / 2);
    return b->triangles.data();
}

using H = HostServices;

const OBCSceneApi g_scene = {
    sizeof(OBCSceneApi), 13,
    H::getTransform, H::getActive, H::geometryBox, H::box, H::worldMatrix, H::hasText, H::text, H::geometryInfo, H::geometryParams,
    H::geometryParam, H::parent, H::childCount, H::child, H::rootCount, H::root, H::index, H::siblingCount, H::sibling, H::name,
    H::treePath, H::findByName, H::findByPath, H::containerParam, H::functionInstance, H::shaderInstance, H::sceneInstance,
    H::owner, H::instanceClass, H::setTransform, H::setActive, H::setText, H::setGeometryParam,
    H::setTextOverride, H::moveSibling, // version 2 (ABI 1.1)
    H::copyNode, H::removeNode, H::setName, H::addFunction, // version 3 (ABI 1.3)
    H::setBoxOverride, H::camera, H::hasMaterial, H::setMaterial, H::hasAnimation, H::setTimeOffset, H::setPathAnimation,
    H::pathAnimation, H::removeFunction, // version 4 (ABI 1.5)
    H::setTextureOverride, H::textureState, H::setSceneBackground, // version 5 (ABI 1.7)
    H::setImageProperty, // version 6 (ABI 1.9)
    H::location, // version 7 (ABI 1.10)
    H::instanceLocation, // version 8 (ABI 1.11)
    H::createNode, H::setClassicText, // version 9 (ABI 1.14)
    H::setSkin, // version 10 (ABI 1.16)
    H::frameAspect, H::framePosition, // version 11 (ABI 1.17)
    H::functionInstances, // version 12 (ABI 1.22)
    H::geometryOutline, // version 13 (ABI 1.23)
};

const OBCParticleApi g_particles = {sizeof(OBCParticleApi), 1, H::particlesBegin, H::particlesPublish, H::particlesClear,
                                    H::particlesRequestReset, H::particlesParallelFor}; // ABI 1.22 (SKA§34.1)

const OBCParamApi g_params = {
    sizeof(OBCParamApi), 3, H::block, H::blockOf, H::setNumber, H::setColor, H::setParamText, H::setContainer,
    H::findClass, H::paramIndex, H::paramCount, H::guiRefresh, H::isAnimated,
    H::paramType, // version 2 (ABI 1.13)
    H::setSavedNumber, // version 3 (ABI 1.17)
};

const OBCGeomApi g_geom = {
    sizeof(OBCGeomApi), 1, geomReserve, geomBegin, geomAdd, geomAddN, geomEnd, geomSetFlags, geomSetNote, geomVertexCount,
    geomVertexAt, geomTriangulate,
};

const OBCTextApi g_text = {sizeof(OBCTextApi), 2, H::geometryBox, H::systemFontMeasured,
                           H::charCount, H::charInfo, H::getCharFx, H::setCharFx, H::resetCharFx}; // version 2 (ABI 1.2)
const OBCAssetApi g_assets = {sizeof(OBCAssetApi), 1, H::resolveImage, H::imageInfo, H::imagePixels, H::releasePixels};
const OBCAnimApi g_anim = {sizeof(OBCAnimApi), 2, H::stageTime, H::directorTime, H::directorRunning, H::fieldNumber, H::fieldRate,
                           H::wallClockNs, H::localTime}; // version 2 (ABI 1.4)
const OBCCommandApi g_commands = {sizeof(OBCCommandApi), 2, H::postCommand, H::executeCommand, H::reportError}; // version 2 (ABI 1.10)
const OBCDataApi g_data = {sizeof(OBCDataApi), 4, H::dataSubscribe, H::dataUnsubscribeAll, H::dataAssign, H::dataSetField, H::dataGetField, H::dataClear,
                            H::dataRegisterField, H::dataUnregisterField, H::shmSubscribe, H::shmUnsubscribeAll, H::shmSet, H::shmGet};

} // namespace

void provideSceneInterfaces(pluginhost::PluginHost &host)
{
    host.provide(OBC_IFACE_SCEN, 13, &g_scene); // the table's own version (a class may require SCEN 13)
    host.provide(OBC_IFACE_PARM, 2, &g_params); // version 2 (ABI 1.13): param_type
    host.provide(OBC_IFACE_GEOM, 1, &g_geom);
    host.provide(OBC_IFACE_TEXT, 2, &g_text);
    host.provide(OBC_IFACE_ASST, 1, &g_assets);
    host.provide(OBC_IFACE_ANIM, 2, &g_anim);
    host.provide(OBC_IFACE_CMND, 1, &g_commands);
    host.provide(OBC_IFACE_DATA, 3, &g_data);
    host.provide(OBC_IFACE_PRTC, 1, &g_particles); // ABI 1.22 (SKA§34.1) // version 2 (ABI 1.8): writes inside execute; 3 (ABI 1.12): registrations
}

pluginhost::PluginHost &pluginHost()
{
    static pluginhost::PluginHost &h = [] () -> pluginhost::PluginHost & {
        pluginhost::PluginHost &host = pluginhost::PluginHost::instance();
        provideSceneInterfaces(host);
        host.ensureLoaded();
        return host;
    }();
    if (!h.loaded())
        h.ensureLoaded(); // after an unloadAll()
    return h;
}

std::optional<Mesh> buildWithClass(const ClassRecord &cls, const OBCGeomInput &in, const QString &where)
{
    if (!cls.cb.build_geometry || !cls.alive())
        return std::nullopt;
    OBCMeshBuilder b;
    OBCResult r = OBC_OK;
    pluginhost::CallScope scope;
    const int sig = pluginhost::FaultGuard::run(cls.module, "build_geometry", [&] { r = cls.cb.build_geometry(&in, &b); });
    if (sig) {
        pluginHost().quarantine(*cls.module, QStringLiteral("build_geometry"), sig);
        return std::nullopt;
    }
    if (r != OBC_OK) {
        qCWarning(lcHost).noquote() << QStringLiteral("%1: plugin %2 build_geometry failed (%3)").arg(where, cls.name).arg(r);
        return std::nullopt;
    }
    return std::move(b.mesh);
}

// PRTC.parallel_for (SKA§34.1): chunks of a plugin's range on a pool of its own (not the global pool, which
// builds geometry and may be the caller's), the calling thread taking part; serial inside a chunk.
OBCResult particleParallelFor(pluginhost::ModuleRecord *module, uint32_t count, uint32_t chunk, void (*fn)(void *, uint32_t, uint32_t), void *user)
{
    if (count == 0)
        return OBC_OK;
    static QThreadPool *pool = [] {
        auto *p = new QThreadPool;
        p->setObjectName(QStringLiteral("obc-particles"));
        p->setMaxThreadCount(std::clamp(QThread::idealThreadCount() - 1, 0, 15));
        return p;
    }();
    static thread_local bool inChunk = false;
    const uint32_t workers = inChunk ? 0u : uint32_t(std::max(0, pool->maxThreadCount()));
    if (chunk == 0)
        chunk = std::max<uint32_t>(1, (count + workers) / (workers + 1));
    const uint32_t chunks = (count + chunk - 1) / chunk;
    std::atomic<uint32_t> next{0};
    std::atomic<int> faults{0};
    auto work = [&] {
        const bool was = inChunk;
        inChunk = true;
        for (uint32_t k; (k = next.fetch_add(1)) < chunks;) {
            const uint32_t b = k * chunk, e = std::min(count, b + chunk);
            if (pluginhost::FaultGuard::run(module, "parallel_for", [&] { fn(user, b, e); }) != 0)
                faults.fetch_add(1);
        }
        inChunk = was;
    };
    const int helpers = int(std::min<uint32_t>(chunks - 1, workers));
    QSemaphore done;
    for (int k = 0; k < helpers; ++k)
        pool->start([&] {
            work();
            done.release();
        });
    work();
    done.acquire(helpers);
    return faults.load() ? OBC_ERR_GENERIC : OBC_OK;
}

void buildInParallel(size_t count, const std::function<void(size_t)> &fn)
{
    std::atomic<size_t> next{0};
    auto work = [&] {
        for (size_t i; (i = next.fetch_add(1)) < count;)
            fn(i);
    };
    QThreadPool *pool = QThreadPool::globalInstance();
    const int helpers = std::min<int>(int(count) - 1, std::max(0, pool->maxThreadCount() - 1));
    QSemaphore done;
    for (int k = 0; k < helpers; ++k)
        pool->start([&] {
            work();
            done.release();
        });
    work();
    done.acquire(helpers);
}

std::optional<Mesh> buildPluginGeometry(const QString &plugin, const PluginParams &params)
{
    if (plugin == QLatin1String("QUAD") || plugin == QLatin1String("RECT"))
        return Mesh{}; // built-ins: a fresh one draws nothing (RP§11)
    const ClassRecord *cls = pluginHost().findClass(OBC_KIND_GEOMETRY, plugin);
    if (!cls || !cls->pure())
        return std::nullopt;
    InstanceRecord p(cls);
    for (auto it = params.numbers().cbegin(); it != params.numbers().cend(); ++it)
        if (const int i = cls->paramIndex(it.key()); i >= 0 && cls->params[size_t(i)].numeric())
            p.setNumberAt(i, it.value());
    for (auto it = params.texts().cbegin(); it != params.texts().cend(); ++it)
        if (const int i = cls->paramIndex(it.key()); i >= 0 && cls->params[size_t(i)].textual())
            p.setTextAt(i, it.value());
    for (auto it = params.colors().cbegin(); it != params.colors().cend(); ++it)
        if (const int i = cls->paramIndex(it.key()); i >= 0 && cls->params[size_t(i)].isColor())
            p.setColorAt(i, it.value());
    OBCGeomInput in{};
    in.struct_size = sizeof in;
    in.params = p.block(InstanceRecord::ForBuild);
    return buildWithClass(*cls, in, plugin);
}

bool isKnownPlugin(const QString &plugin)
{
    return plugin == QLatin1String("QUAD") || plugin == QLatin1String("RECT") || pluginHost().findClass(OBC_KIND_GEOMETRY, plugin);
}

} // namespace obc::render
