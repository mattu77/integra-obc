// The VizScript object model over the native runtime (object-model.md VO§2):
// T1 members read and write the live model directly or through the same
// command rows the editor uses (dirty flag, journal, broadcasts; no undo
// entries: the script client opens no REMEMBER brackets). Members without an
// implementation here are T3 stubs (the VM answers their defaults).
#include "Commands.h"
#include "Elements.h"
#include "Model.h"
#include "ScriptBridge.h"
#include "Stage.h"

#include "script/Format.h"

#include <QHostInfo>
#include <QNetworkInterface>
#include <QSysInfo>

#include <cmath>

namespace obc::native {

using namespace el;
using vs::ObjRef;
using vs::Value;

struct ObjectModel {
    using B = ScriptBridge;

    static Value obj(qint64 h, quint32 cls) { return Value::fromObject({h, cls}); }
    static Value nullOf(quint32 cls) { return Value::fromObject({0, cls}); }
    static QString L(qint64 h) { return Commands::loc(h); }
    static QString str(const Value &v) { return QString::fromUtf8(v.kind() == vs::VK::String ? v.str() : vs::fcstr(v)); }
    static const Value &arg(Value *a, int i) { return a[i].kind() == vs::VK::Ref ? *a[i].ref() : a[i]; }
    static QString sarg(Value *a, int i) { return str(arg(a, i)); }
    static QString num(double d) { return QString::fromUtf8(vs::fcstr(d)); }

    static Container *cont(B &b, ObjRef o) { return b.rt().container(o.handle); }
    static Scene *sceneOf(B &b, ObjRef o)
    {
        if (Scene *s = b.rt().scene(o.handle))
            return s;
        if (Container *k = b.rt().container(o.handle))
            return b.rt().scene(k->scene);
        if (const HandleRef *r = b.rt().ref(o.handle))
            return b.rt().scene(r->scene);
        return nullptr;
    }

    // --- transformation sub-objects (Position, Rotation, Scaling, Center) -----------------
    static Element *tfElement(Element *c, quint32 cls, const B::Classes &k) { return tfIn(model::transformation(c), cls, k); }
    // The vector of a transformation element 07B0 (the container's or its copy).
    static Element *tfIn(Element *t, quint32 cls, const B::Classes &k)
    {
        if (cls == k.position)
            return boxed(t, 0x0650, 0x0650);
        if (cls == k.rotation)
            return boxed(t, 0x0670, 0x0670);
        if (cls == k.scaling)
            return path(t, {0x0680, 0x0680, 0x0410});
        return boxed(t, 0x0290, 0x0290);
    }
    static int tfIndex(quint32 cls, const B::Classes &k)
    {
        return cls == k.position ? 0 : cls == k.rotation ? 1 : cls == k.scaling ? 2 : 3;
    }
    template<int I>
    static Value tfGet(B &b, ObjRef o, const vs::MemberInfo *)
    {
        Container *k = cont(b, o);
        if (!k)
            return Value::fromDouble(0);
        const int i = tfIndex(o.cls, b.cls());
        float v[3];
        model::readVec3(model::valueSlots(*k).tf[i], v, i == 2 ? 1.0f : 0.0f);
        if (I == 3)
            return Value::fromVertex(v[0], v[1], v[2]);
        return Value::fromDouble(v[I]);
    }
    // Writes component `comp` (3: all, from `x` or the scalar `d`) of vector
    // `i` (0 position … 3 center) of container `k`, both copies (S§6.2).
    static void tfWrite(B &b, Container *k, int i, int comp, double d, const float *x)
    {
        k->mutValues(); // a value: the derived caches stay
        const auto &vals = model::valueSlots(*k);
        Element *e = vals.tf[i];
        if (!e)
            return;
        float f[3];
        if (comp == 3) {
            for (int j = 0; j < 3; ++j)
                f[j] = x ? x[j] : float(d);
            setVec(e, f, 3);
        } else {
            model::writeVecComponent(e, comp, float(d));
        }
        // The transformation copy (slot 26): the same vector, else the whole element.
        Element *c = &k->data->el;
        if (vals.copyRoot) {
            Element *e2 = vals.copy[i];
            if (e2 && e2->payloadSize() == e->payloadSize()) {
                if (comp == 3)
                    setVec(e2, f, 3);
                else
                    model::writeVecComponent(e2, comp, float(d));
            } else {
                model::syncTransformCopy(c);
                k->valueSlots.data = nullptr; // the copy's elements were replaced
            }
        }
        b.rt().containerValuesChanged(*k);
    }
    template<int I>
    static void tfSet(B &b, ObjRef o, const vs::MemberInfo *, const Value &val)
    {
        Container *k = cont(b, o);
        if (!k)
            return;
        const float *x = I == 3 && val.kind() == vs::VK::Vertex ? val.v() : nullptr;
        tfWrite(b, k, tfIndex(o.cls, b.cls()), I, val.toDouble(), x);
    }

    // --- containers -------------------------------------------------------------------------
    static Value cName(B &b, ObjRef o, const vs::MemberInfo *)
    {
        if (Container *k = cont(b, o))
            return Value::fromString(getString(kid(&k->get().el, 0x0317)).toUtf8());
        if (Scene *s = b.rt().scene(o.handle))
            return Value::fromString((s->name.isEmpty() ? L(s->handle) : s->name).toUtf8());
        return Value::fromString({});
    }
    static void cSetName(B &b, ObjRef o, const vs::MemberInfo *, const Value &v)
    {
        if (cont(b, o))
            b.run(L(o.handle) + QStringLiteral("*NAME SET ") + str(v));
    }
    static Value cActive(B &b, ObjRef o, const vs::MemberInfo *)
    {
        return Value::fromBool(b.run(L(o.handle) + QStringLiteral("*ACTIVE GET")) == QLatin1String("1"));
    }
    static void cSetActive(B &b, ObjRef o, const vs::MemberInfo *, const Value &v)
    {
        b.run(L(o.handle) + QStringLiteral("*ACTIVE SET ") + (v.b() ? u'1' : u'0'));
    }
    static Value cOpen(B &b, ObjRef o, const vs::MemberInfo *)
    {
        Container *k = cont(b, o);
        return Value::fromBool(k && k->open);
    }
    static void cSetOpen(B &b, ObjRef o, const vs::MemberInfo *, const Value &v)
    {
        if (Container *k = cont(b, o))
            k->open = v.b();
    }
    template<quint32 B::Classes::*C>
    static Value cView(B &b, ObjRef o, const vs::MemberInfo *)
    {
        return obj(cont(b, o) ? o.handle : 0, b.cls().*C);
    }
    template<quint32 B::Classes::*C, quint16 Flag>
    static Value cOptional(B &b, ObjRef o, const vs::MemberInfo *)
    {
        Container *k = cont(b, o);
        return obj(k && model::has(&k->get().el, Flag) ? o.handle : 0, b.cls().*C);
    }
    // InvisibleMaterial (PIM§2; VizScript Reflective, Roughness, ShadowColor):
    // the container's definition when it is of that class.
    static Value cInvisible(B &b, ObjRef o, const vs::MemberInfo *)
    {
        Container *k = cont(b, o);
        return obj(k && model::slotObjectClass(const_cast<Element *>(&k->get().el), 1) == model::kMdInvisible ? o.handle : 0, b.cls().invisible);
    }
    static QString imProp(ObjRef o, const char *prop) { return L(o.handle) + QStringLiteral("*MATERIAL_DEFINITION*") + QLatin1String(prop); }
    static Value imReflective(B &b, ObjRef o, const vs::MemberInfo *)
    {
        return Value::fromBool(b.run(imProp(o, "REFLECTIVE") + QStringLiteral(" GET")) == QLatin1String("1"));
    }
    static void imSetReflective(B &b, ObjRef o, const vs::MemberInfo *, const Value &v)
    {
        b.run(imProp(o, "REFLECTIVE") + (v.toDouble() != 0 ? QStringLiteral(" SET 1") : QStringLiteral(" SET 0")));
    }
    static Value imRoughness(B &b, ObjRef o, const vs::MemberInfo *)
    {
        return Value::fromDouble(b.run(imProp(o, "ROUGHNESS") + QStringLiteral(" GET")).toDouble());
    }
    static void imSetRoughness(B &b, ObjRef o, const vs::MemberInfo *, const Value &v)
    {
        b.run(imProp(o, "ROUGHNESS") + QStringLiteral(" SET ") + QString::number(v.toDouble(), 'g', 9));
    }
    static Value imShadowColor(B &b, ObjRef o, const vs::MemberInfo *)
    {
        const QStringList w = b.run(imProp(o, "SHADOW_COLOR") + QStringLiteral(" GET")).simplified().split(u' ');
        return Value::fromColor(w.value(0).toDouble(), w.value(1).toDouble(), w.value(2).toDouble(), w.size() > 3 ? w.value(3).toDouble() : 1.0);
    }
    static void imSetShadowColor(B &b, ObjRef o, const vs::MemberInfo *, const Value &v)
    {
        if (v.kind() != vs::VK::Color)
            return;
        const auto &c = v.color();
        b.run(imProp(o, "SHADOW_COLOR") + QStringLiteral(" SET %1 %2 %3 %4").arg(c[0]).arg(c[1]).arg(c[2]).arg(c[3]));
    }
    static Value cGeometry(B &b, ObjRef o, const vs::MemberInfo *)
    {
        Container *k = cont(b, o);
        return obj(k && model::hasGeometry(const_cast<Element *>(&k->get().el)) ? o.handle : 0, b.cls().geometry);
    }
    static Value cParent(B &b, ObjRef o, const vs::MemberInfo *)
    {
        Container *k = cont(b, o);
        return obj(k && k->parent ? k->parent->handle : 0, b.cls().container);
    }
    static Value cFirstChild(B &b, ObjRef o, const vs::MemberInfo *)
    {
        Container *k = cont(b, o);
        return obj(k && !k->children.isEmpty() ? k->children.first()->handle : 0, b.cls().container);
    }
    static Value cLastChild(B &b, ObjRef o, const vs::MemberInfo *)
    {
        Container *k = cont(b, o);
        return obj(k && !k->children.isEmpty() ? k->children.last()->handle : 0, b.cls().container);
    }
    static Container *sibling(B &b, ObjRef o, int delta)
    {
        Container *k = cont(b, o);
        Scene *s = k ? b.rt().scene(k->scene) : nullptr;
        if (!s)
            return nullptr;
        const QList<Container *> &sib = b.rt().siblings(*s, k);
        const qsizetype i = sib.indexOf(k) + delta;
        return i >= 0 && i < sib.size() ? sib[i] : nullptr;
    }
    static Value cNext(B &b, ObjRef o, const vs::MemberInfo *)
    {
        Container *x = sibling(b, o, 1);
        return obj(x ? x->handle : 0, b.cls().container);
    }
    static Value cPrevious(B &b, ObjRef o, const vs::MemberInfo *)
    {
        Container *x = sibling(b, o, -1);
        return obj(x ? x->handle : 0, b.cls().container);
    }
    static Value cChildCount(B &b, ObjRef o, const vs::MemberInfo *)
    {
        Container *k = cont(b, o);
        return Value::fromInt(k ? qint32(k->children.size()) : 0);
    }
    // --- bounding box, matrix and coordinates (VO§2.2.1 [V m01_bbox]) -------------------------
    static bool frameOf(B &b, ObjRef o, ContainerFrame *f)
    {
        Container *k = cont(b, o);
        Scene *s = k ? b.rt().scene(k->scene) : nullptr;
        if (!s)
            return false;
        *f = containerFrame(b.rt(), *s, *k);
        return true;
    }
    static Value vertex(const render::Vec3d &v) { return Value::fromVertex(float(v.x), float(v.y), float(v.z)); }
    static void put(Value *a, int i, const Value &v)
    {
        if (a[i].kind() == vs::VK::Ref)
            *a[i].ref() = v;
    }
    static render::Vec3d corner(const render::BoundingBox &b, bool max)
    {
        // An empty box: min = max = 0.
        if (!b.valid)
            return {0, 0, 0};
        const auto &c = max ? b.max : b.min;
        return {c[0], c[1], c[2]};
    }
    static Value cMatrix(B &b, ObjRef o, const vs::MemberInfo *)
    {
        // W(c), the world matrix (column-major, translation in 12…14).
        Value m = vs::defaultValue(vs::Types::instance().matrix());
        ContainerFrame f;
        if (frameOf(b, o, &f)) {
            auto &x = m.matrixMut();
            for (int i = 0; i < 16; ++i)
                x[size_t(i)] = float(f.world.m[size_t(i)]);
        }
        return m;
    }
    static Value cBoundingBox(B &b, ObjRef o, const vs::MemberInfo *m, Value *a, int)
    {
        ContainerFrame f;
        if (!frameOf(b, o, &f))
            f = {};
        const render::Vec3d lo = corner(f.box, false), hi = corner(f.box, true);
        if (m->name == "GetBoundingBox") {
            put(a, 0, vertex(lo));
            put(a, 1, vertex(hi));
        } else if (m->name == "GetTransformedBoundingBox") {
            // The two corners mapped by W(c), neither re-sorted nor enclosed.
            put(a, 0, vertex(f.world.mapPoint(lo)));
            put(a, 1, vertex(f.world.mapPoint(hi)));
        } else if (m->name == "GetBoundingBoxDimensions") {
            return vertex(hi - lo);
        } else if (m->name == "GetTransformedBoundingBoxDimensions") {
            const render::Vec3d d = hi - lo;
            return vertex({d.x * f.scaling.x, d.y * f.scaling.y, d.z * f.scaling.z});
        }
        return {};
    }
    static Value cVertexInBox(B &b, ObjRef o, const vs::MemberInfo *, Value *a, int)
    {
        // A world point against the oriented box: W(c)⁻¹·v inside [min, max], inclusive, in f32.
        ContainerFrame f;
        const Value &v = arg(a, 0);
        if (v.kind() != vs::VK::Vertex || !frameOf(b, o, &f) || !f.box.valid)
            return Value::fromBool(false);
        bool okInv = false;
        const render::Mat4d inv = f.world.inverted(&okInv);
        if (!okInv)
            return Value::fromBool(false);
        const render::Vec3d p = inv.mapPoint({v.v()[0], v.v()[1], v.v()[2]});
        const float q[3] = {float(p.x), float(p.y), float(p.z)};
        for (int i = 0; i < 3; ++i)
            if (q[i] < float(f.box.min[size_t(i)]) || q[i] > float(f.box.max[size_t(i)]))
                return Value::fromBool(false);
        return Value::fromBool(true);
    }
    static Value cLocalToWorld(B &b, ObjRef o, const vs::MemberInfo *m, Value *a, int)
    {
        // `p` is a point of the space c's Position is expressed in: W(parent(c)), the identity for a
        // root container.
        Container *k = cont(b, o);
        const Value &v = arg(a, 0);
        if (!k || v.kind() != vs::VK::Vertex)
            return Value::fromVertex(0, 0, 0);
        render::Mat4d w = render::Mat4d::identity();
        ContainerFrame f;
        if (k->parent && frameOf(b, obj(k->parent->handle, b.cls().container).obj(), &f))
            w = f.world;
        if (m->name == "WorldPosToLocalPos")
            w = w.inverted();
        return vertex(w.mapPoint({v.v()[0], v.v()[1], v.v()[2]}));
    }
    static Value cUuid(B &b, ObjRef o, const vs::MemberInfo *)
    {
        const QString r = b.run(L(o.handle) + QStringLiteral("*UUID GET"));
        auto *u = new vs::UuidBox;
        const QByteArray hex = QByteArray::fromHex(r.toLatin1().replace('-', "").replace('<', "").replace('>', ""));
        if (hex.size() == 16)
            std::memcpy(u->b.data(), hex.constData(), 16);
        return Value::fromBox(vs::VK::Uuid, u);
    }
    static Value cScript(B &b, ObjRef o, const vs::MemberInfo *)
    {
        return obj(o.handle, b.cls().script);
    }
    static Value cScriptInstance(B &b, ObjRef o, const vs::MemberInfo *)
    {
        return obj(b.existing(o.handle) ? o.handle : 0, b.cls().plugin);
    }

    // Breadth-first search below `roots` by exact name; `a$b` searches b below a (VO§2.2).
    static Container *findBelow(const QList<Container *> &roots, const QString &name)
    {
        const QStringList parts = name.split(u'$');
        QList<Container *> level = roots;
        Container *found = nullptr;
        for (const QString &p : parts) {
            found = nullptr;
            QList<Container *> queue = level;
            for (qsizetype i = 0; i < queue.size() && !found; ++i) {
                if (getString(kid(&queue[i]->get().el, 0x0317)) == p)
                    found = queue[i];
                else
                    queue += queue[i]->children;
            }
            if (!found)
                return nullptr;
            level = found->children;
        }
        return found;
    }
    static Value cFindSub(B &b, ObjRef o, const vs::MemberInfo *, Value *a, int)
    {
        Container *k = cont(b, o);
        Container *f = k ? findBelow(k->children, sarg(a, 0)) : nullptr;
        return obj(f ? f->handle : 0, b.cls().container);
    }
    static Value cFindSuper(B &b, ObjRef o, const vs::MemberInfo *, Value *a, int)
    {
        const QString n = sarg(a, 0);
        for (Container *p = cont(b, o) ? cont(b, o)->parent : nullptr; p; p = p->parent)
            if (getString(kid(&p->get().el, 0x0317)) == n)
                return obj(p->handle, b.cls().container);
        return nullOf(b.cls().container);
    }
    static Value cFindSiblingSub(B &b, ObjRef o, const vs::MemberInfo *, Value *a, int)
    {
        Container *k = cont(b, o);
        Scene *s = k ? b.rt().scene(k->scene) : nullptr;
        Container *f = s ? findBelow(b.rt().siblings(*s, k), sarg(a, 0)) : nullptr;
        return obj(f ? f->handle : 0, b.cls().container);
    }
    static void showChildren(B &b, ObjRef o, int only, bool all)
    {
        Container *k = cont(b, o);
        if (!k)
            return;
        int i = 0;
        for (Container *c : QList<Container *>(k->children)) {
            const bool on = all ? only != 0 : i == only;
            b.run(L(c->handle) + QStringLiteral("*ACTIVE SET ") + (on ? u'1' : u'0'));
            ++i;
        }
    }
    static Value cShowAll(B &b, ObjRef o, const vs::MemberInfo *, Value *, int)
    {
        showChildren(b, o, 1, true);
        return {};
    }
    static Value cHideAll(B &b, ObjRef o, const vs::MemberInfo *, Value *, int)
    {
        showChildren(b, o, 0, true);
        return {};
    }
    static Value cShowOne(B &b, ObjRef o, const vs::MemberInfo *, Value *a, int)
    {
        showChildren(b, o, arg(a, 0).toInt(), false);
        return {};
    }
    static Value cChildByIndex(B &b, ObjRef o, const vs::MemberInfo *, Value *a, int)
    {
        Container *k = cont(b, o);
        const int i = arg(a, 0).toInt();
        return obj(k && i >= 0 && i < k->children.size() ? k->children[i]->handle : 0, b.cls().container);
    }
    static Value cLocalIndex(B &b, ObjRef o, const vs::MemberInfo *, Value *, int)
    {
        Container *k = cont(b, o);
        Scene *s = k ? b.rt().scene(k->scene) : nullptr;
        return Value::fromInt(s ? qint32(b.rt().siblings(*s, k).indexOf(k)) : -1);
    }
    static int firstActive(B &b, ObjRef o)
    {
        Container *k = cont(b, o);
        if (!k)
            return -1;
        for (int i = 0; i < k->children.size(); ++i)
            if (getU8(kid(&k->children[i]->get().el, 0x0301), 1))
                return i;
        return -1;
    }
    static Value cFirstActive(B &b, ObjRef o, const vs::MemberInfo *, Value *, int)
    {
        const int i = firstActive(b, o);
        return obj(i >= 0 ? cont(b, o)->children[i]->handle : 0, b.cls().container);
    }
    static Value cFirstActiveIndex(B &b, ObjRef o, const vs::MemberInfo *, Value *, int)
    {
        return Value::fromInt(firstActive(b, o));
    }
    static Value cAddContainer(B &b, ObjRef o, const vs::MemberInfo *, Value *a, int)
    {
        // TL_NEXT 1, TL_PREVIOUS 2, TL_DOWN 3, TL_UP 4: the TREE CREATE positions.
        Container *k = cont(b, o);
        if (!k)
            return nullOf(b.cls().container);
        bool err = false;
        const QString r = b.run(QStringLiteral("%1*TREE CREATE %2 %3").arg(L(k->scene)).arg(arg(a, 0).toInt()).arg(L(k->handle)), &err);
        return obj(err ? 0 : Commands::handleOf(r), b.cls().container);
    }
    static Value cDelete(B &b, ObjRef o, const vs::MemberInfo *, Value *, int)
    {
        b.run(L(o.handle) + QStringLiteral(" DELETE"));
        return Value::fromBool(true);
    }
    static Value cDeleteChildren(B &b, ObjRef o, const vs::MemberInfo *, Value *, int)
    {
        if (Container *k = cont(b, o))
            for (Container *c : QList<Container *>(k->children))
                b.run(L(c->handle) + QStringLiteral(" DELETE"));
        return {};
    }
    static Value cMoveCopy(B &b, ObjRef o, const vs::MemberInfo *m, Value *a, int n)
    {
        const ObjRef dst = arg(a, 0).obj();
        Container *k = cont(b, o);
        if (!k || dst.isNull())
            return nullOf(b.cls().container);
        const int where = n > 1 ? arg(a, 1).toInt() : 3;
        const QString verb = m->name == "CopyTo" ? QStringLiteral("COPY") : m->name == "MoveTo" ? QStringLiteral("MOVE") : QStringLiteral("ACCUM_TRANS_MOVE");
        const QString r = b.run(QStringLiteral("%1*TREE %2 %3 %4 %5").arg(L(k->scene), verb, L(k->handle), L(dst.handle)).arg(where));
        if (m->name == "CopyTo")
            return obj(Commands::handleOf(r), b.cls().container);
        return Value::fromBool(true);
    }
    static Value cCreate(B &b, ObjRef o, const vs::MemberInfo *m, Value *a, int n)
    {
        // CreateGeometry("BUILT_IN*GEOM*Rectangle"), CreateAlpha(), … : the property SET rows (NC§9).
        Container *k = cont(b, o);
        if (!k)
            return vs::defaultValue(m->type);
        const QString &name = QString::fromLatin1(m->name);
        const QString C = L(k->handle);
        auto with = [&](quint32 cls) { return obj(k->handle, cls); };
        if (name == QLatin1String("CreateGeometry")) {
            b.run(C + QStringLiteral("*GEOM SET ") + sarg(a, 0));
            return with(b.cls().geometry);
        }
        if (name == QLatin1String("CreateAlpha")) {
            b.run(C + QStringLiteral("*ALPHA SET ALPHA*ALPHA"));
            return with(b.cls().alpha);
        }
        if (name == QLatin1String("CreateKey")) {
            b.run(C + QStringLiteral("*KEY SET KEY*KEY"));
            return with(b.cls().key);
        }
        if (name == QLatin1String("CreateExpert")) {
            b.run(C + QStringLiteral("*EXPERT SET EXPERT*EXPERT"));
            return with(b.cls().expert);
        }
        if (name == QLatin1String("CreateMaterial")) {
            b.run(C + QStringLiteral("*MATERIAL SET ") + (n > 0 ? sarg(a, 0) : QStringLiteral("MATERIAL*MATERIAL")));
            return with(b.cls().material);
        }
        if (name == QLatin1String("CreateInvisibleMaterial")) {
            // PIM§1: a fresh definition, or an asset by reference.
            b.run(C + (n > 0 ? QStringLiteral("*MATERIAL_DEFINITION SET ") + sarg(a, 0)
                             : QStringLiteral("*MATERIAL_DEFINITION CREATE RenderSystemMaterialInvisible")));
            return obj(model::slotObjectClass(&k->mut().el, 1) == model::kMdInvisible ? k->handle : 0, b.cls().invisible);
        }
        if (name == QLatin1String("CreateTexture")) {
            b.run(C + QStringLiteral("*IMAGE SET ") + sarg(a, 0));
            return with(b.cls().texture);
        }
        if (name == QLatin1String("CreateFunction")) {
            const QString loc = sarg(a, 0);
            b.run(C + QStringLiteral("*FUNCTION SET ") + loc);
            const Handle h = k->get().objects.value(QStringLiteral("FUNCTION*") + loc.section(u'*', -1));
            return obj(h, b.cls().plugin);
        }
        if (name.startsWith(QLatin1String("Delete"))) {
            static const QHash<QString, QString> deletable = {
                {QStringLiteral("DeleteGeometry"), QStringLiteral("GEOM")},  {QStringLiteral("DeleteAlpha"), QStringLiteral("ALPHA")},
                {QStringLiteral("DeleteKey"), QStringLiteral("KEY")},        {QStringLiteral("DeleteExpert"), QStringLiteral("EXPERT")},
                {QStringLiteral("DeleteMaterial"), QStringLiteral("MATERIAL")}, {QStringLiteral("DeleteTexture"), QStringLiteral("TEXTURE")},
                {QStringLiteral("DeleteMaterialDefinition"), QStringLiteral("MATERIAL_DEFINITION")},
                {QStringLiteral("DeleteInfoText"), QStringLiteral("INFOTEXT")},
            };
            if (name == QLatin1String("DeleteFunction"))
                b.run(C + QStringLiteral("*FUNCTION*") + sarg(a, 0).section(u'*', -1) + QStringLiteral(" DELETE"));
            else if (deletable.contains(name))
                b.run(C + u'*' + deletable.value(name) + QStringLiteral(" DELETE"));
            return vs::defaultValue(m->type);
        }
        return vs::defaultValue(m->type);
    }
    static Value cGeometryPlugin(B &b, ObjRef o, const vs::MemberInfo *, Value *, int)
    {
        Container *k = cont(b, o);
        return obj(k ? k->get().objects.value(QStringLiteral("GEOM_PLUGIN")) : 0, b.cls().plugin);
    }
    static Value cFunctionPlugin(B &b, ObjRef o, const vs::MemberInfo *, Value *a, int)
    {
        Container *k = cont(b, o);
        return obj(k ? k->get().objects.value(QStringLiteral("FUNCTION*") + sarg(a, 0)) : 0, b.cls().plugin);
    }
    static Value cFunctionPlugins(B &b, ObjRef o, const vs::MemberInfo *, Value *a, int)
    {
        Container *k = cont(b, o);
        auto *arr = new vs::ArrayBox;
        arr->elem = vs::Types::instance().objectNamed("PluginInstance");
        if (k)
            for (const QString &f : model::functionNames(&k->get().el))
                arr->items.push_back(obj(k->get().objects.value(QStringLiteral("FUNCTION*") + f), b.cls().plugin));
        const qint32 count = qint32(arr->items.size());
        if (a[0].kind() == vs::VK::Ref)
            *a[0].ref() = Value::fromBox(vs::VK::Array, arr);
        else
            delete arr;
        return Value::fromInt(count);
    }
    static Value cShaderPlugin(B &b, ObjRef o, const vs::MemberInfo *, Value *, int)
    {
        Container *k = cont(b, o);
        return obj(k ? k->get().objects.value(QStringLiteral("SHADER")) : 0, b.cls().plugin);
    }
    static ClientContext &dummyClient()
    {
        static ClientContext c;
        return c;
    }

    // --- alpha ---------------------------------------------------------------------------------
    static Value aValue(B &b, ObjRef o, const vs::MemberInfo *)
    {
        // VO§2.2: a missing alpha reads 100.
        Container *k = cont(b, o);
        const Element *a = k ? model::valueSlots(*k).alpha : nullptr;
        return Value::fromDouble(a ? double(model::readF32(a, 1)) * 100.0 : 100.0);
    }
    static void alphaWrite(B &b, Container *k, double v)
    {
        if (!model::valueSlots(*k).alpha)
            return;
        const double d = std::clamp(v, 0.0, 100.0);
        k->mutValues();
        model::writeF32(model::valueSlots(*k).alpha, float(d / 100.0));
        b.rt().containerValuesChanged(*k);
    }
    static void aSetValue(B &b, ObjRef o, const vs::MemberInfo *, const Value &v)
    {
        if (Container *k = cont(b, o))
            alphaWrite(b, k, v.toDouble());
    }
    static Value aActive(B &b, ObjRef o, const vs::MemberInfo *)
    {
        return Value::fromBool(b.run(L(o.handle) + QStringLiteral("*ALPHA*ACTIVE GET")) == QLatin1String("1"));
    }
    static void aSetActive(B &b, ObjRef o, const vs::MemberInfo *, const Value &v)
    {
        b.run(L(o.handle) + QStringLiteral("*ALPHA*ACTIVE SET ") + (v.b() ? u'1' : u'0'));
    }

    // --- geometry and plugin instances ---------------------------------------------------------------
    static Value gText(B &b, ObjRef o, const vs::MemberInfo *)
    {
        bool err = false;
        QString r = b.run(L(o.handle) + QStringLiteral("*GEOM*TEXT GET"), &err);
        // A classic text stores (and GET answers) its line end; the string has none [V m04].
        if (r.endsWith(u'\n'))
            r.chop(1);
        return Value::fromString(err ? QByteArray() : r.toUtf8());
    }
    static void gSetText(B &b, ObjRef o, const vs::MemberInfo *, const Value &v)
    {
        b.run(L(o.handle) + QStringLiteral("*GEOM*TEXT SET ") + str(v));
    }
    static Value gPlugin(B &b, ObjRef o, const vs::MemberInfo *)
    {
        Container *k = cont(b, o);
        return obj(k ? k->get().objects.value(QStringLiteral("GEOM_PLUGIN")) : 0, b.cls().plugin);
    }
    static Value gName(B &b, ObjRef o, const vs::MemberInfo *)
    {
        Container *k = cont(b, o);
        return Value::fromString(k ? model::geometryPluginName(&k->get().el).toUtf8() : QByteArray());
    }
    // The command location of a plugin instance's parameters, or empty for a
    // script instance (its parameters are the host's).
    static QString pluginLocation(B &b, ObjRef o, Container **owner)
    {
        *owner = nullptr;
        if (Container *k = cont(b, o)) {
            *owner = k; // ScriptPluginInstance
            return {};
        }
        const HandleRef *r = b.rt().ref(o.handle);
        if (!r)
            return {};
        Container *k = b.rt().container(r->container);
        if (!k)
            return {};
        if (r->kind == Obj::GeometryPlugin)
            return L(k->handle) + QStringLiteral("*GEOM");
        if (r->kind == Obj::Function)
            return L(k->handle) + u'*' + r->slot;
        if (r->kind == Obj::Shader)
            return L(k->handle) + QStringLiteral("*SHADER");
        return {};
    }
    static Value pName(B &b, ObjRef o, const vs::MemberInfo *)
    {
        Container *k = nullptr;
        const QString loc = pluginLocation(b, o, &k);
        if (k)
            return Value::fromString("Script");
        const HandleRef *r = b.rt().ref(o.handle);
        if (!r)
            return Value::fromString({});
        if (r->kind == Obj::GeometryPlugin)
            if (Container *c = b.rt().container(r->container))
                return Value::fromString(model::geometryPluginName(&c->get().el).toUtf8());
        return Value::fromString(r->slot.section(u'*', 1).toUtf8());
    }
    static Value pGetParam(B &b, ObjRef o, const vs::MemberInfo *m, Value *a, int)
    {
        const QString name = sarg(a, 0);
        Container *k = nullptr;
        QString loc = pluginLocation(b, o, &k);
        if (o.cls == b.cls().geometry) {
            loc = L(o.handle) + QStringLiteral("*GEOM");
            k = nullptr;
        }
        QString text;
        if (k) {
            // A script instance: the host's typed read (VSG§1.5).
            vs::Holder *h = b.existing(k->handle);
            if (!h || !h->instance)
                return vs::defaultValue(m->type);
            return b.host().getParameterValue(*h->instance, name.toUtf8(), m->type);
        } else {
            if (loc.isEmpty())
                return vs::defaultValue(m->type);
            bool err = false;
            text = b.run(loc + u'*' + name + QStringLiteral(" GET"), &err);
            if (err)
                return vs::defaultValue(m->type);
        }
        switch (m->type->kind) {
        case vs::TK::Integer:
            return Value::fromInt(vs::cAtoi(text.toUtf8()));
        case vs::TK::Double:
            return Value::fromDouble(vs::cStrtod(text.toUtf8()));
        case vs::TK::Boolean:
            return Value::fromBool(vs::cAtoi(text.toUtf8()) != 0);
        case vs::TK::Object:
            return obj(Commands::handleOf(text), b.cls().container);
        case vs::TK::Color: {
            const QStringList w = text.simplified().split(u' ');
            const double div = text.contains(u'.') ? 1.0 : 255.0;
            return Value::fromColor(w.value(0).toDouble() / div, w.value(1).toDouble() / div, w.value(2).toDouble() / div,
                                    w.size() > 3 ? w.value(3).toDouble() / div : 1.0);
        }
        default:
            return Value::fromString(text.toUtf8());
        }
    }
    static Value pSetParam(B &b, ObjRef o, const vs::MemberInfo *, Value *a, int)
    {
        const QString name = sarg(a, 0);
        const Value &v = arg(a, 1);
        // Numbers on a geometry plugin directly (NS-1: no command text per field).
        const bool number = v.kind() == vs::VK::Int || v.kind() == vs::VK::Double || v.kind() == vs::VK::Bool;
        if (number) {
            Container *owner = nullptr;
            if (o.cls == b.cls().geometry) {
                owner = cont(b, o);
            } else if (const HandleRef *r = cont(b, o) ? nullptr : b.rt().ref(o.handle); r && r->kind == Obj::GeometryPlugin) {
                owner = b.rt().container(r->container);
            }
            Commands cmd(b.interpreter(), dummyClient());
            if (owner && cmd.setPluginNumber(*owner, QStringLiteral("GEOM"), name, v.toDouble()))
                return {};
        }
        QString text;
        switch (v.kind()) {
        case vs::VK::Bool:
            text = v.b() ? QStringLiteral("1") : QStringLiteral("0");
            break;
        case vs::VK::Object:
            text = v.obj().handle ? L(v.obj().handle) : QString();
            break;
        case vs::VK::Color: {
            const auto &c = v.color();
            text = QStringLiteral("%1 %2 %3 %4").arg(std::lround(c[0] * 255)).arg(std::lround(c[1] * 255)).arg(std::lround(c[2] * 255)).arg(std::lround(c[3] * 255));
            break;
        }
        default:
            text = str(v);
            break;
        }
        Container *k = nullptr;
        QString loc = pluginLocation(b, o, &k);
        if (o.cls == b.cls().geometry) {
            loc = L(o.handle) + QStringLiteral("*GEOM");
            k = nullptr;
        }
        if (k) {
            // No clamping, STRING truncated, nested callback on change (VSG§1.5).
            if (vs::Holder *h = b.existing(k->handle); h && h->instance)
                b.host().setParameterValue(*h->instance, name.toUtf8(), v);
        } else if (!loc.isEmpty()) {
            b.run(loc + u'*' + name + QStringLiteral(" SET ") + text);
        }
        return {};
    }
    static Value pPushButton(B &b, ObjRef o, const vs::MemberInfo *, Value *a, int)
    {
        Container *k = nullptr;
        const QString loc = pluginLocation(b, o, &k);
        if (k) {
            if (vs::Holder *h = b.existing(k->handle); h && h->instance)
                b.host().pushButtonNested(*h->instance, sarg(a, 0).toUtf8());
        } else if (!loc.isEmpty()) {
            b.run(loc + u'*' + sarg(a, 0) + QStringLiteral(" INVOKE"));
        }
        return {};
    }

    // --- scenes ----------------------------------------------------------------------------------
    static Value sLocation(B &b, ObjRef o, const vs::MemberInfo *)
    {
        Scene *s = b.rt().scene(o.handle);
        return Value::fromString(s ? L(s->handle).toUtf8() : QByteArray());
    }
    static Value sRoot(B &b, ObjRef o, const vs::MemberInfo *)
    {
        Scene *s = b.rt().scene(o.handle);
        return obj(s && !s->roots.isEmpty() ? s->roots.first()->handle : 0, b.cls().container);
    }
    static Value sMap(B &, ObjRef o, const vs::MemberInfo *m)
    {
        return obj(o.handle, m->type->cls->id);
    }
    static Value sStage(B &b, ObjRef o, const vs::MemberInfo *)
    {
        Scene *s = sceneOf(b, o);
        return obj(s ? s->stageHandle : 0, b.cls().stage);
    }
    static Value sScene(B &b, ObjRef o, const vs::MemberInfo *)
    {
        Scene *s = sceneOf(b, o);
        return obj(s ? s->handle : 0, b.cls().scene);
    }
    static Value sFindContainer(B &b, ObjRef o, const vs::MemberInfo *, Value *a, int)
    {
        Scene *s = b.rt().scene(o.handle);
        Container *f = s ? findBelow(s->roots, sarg(a, 0)) : nullptr;
        return obj(f ? f->handle : 0, b.cls().container);
    }
    static Value sIsRendered(B &b, ObjRef o, const vs::MemberInfo *, Value *, int)
    {
        return Value::fromBool(b.rt().viewShowing(o.handle) != nullptr);
    }
    static Value sIsFalse(B &, ObjRef, const vs::MemberInfo *, Value *, int)
    {
        return Value::fromBool(false);
    }
    static Value sVersion(B &b, ObjRef o, const vs::MemberInfo *, Value *, int)
    {
        Scene *s = b.rt().scene(o.handle);
        return Value::fromInt(s && !s->v4 ? 3 : 4);
    }
    static Value sCreateRoot(B &b, ObjRef o, const vs::MemberInfo *, Value *, int)
    {
        const QString r = b.run(L(o.handle) + QStringLiteral("*TREE CREATE BOTTOM"));
        return obj(Commands::handleOf(r), b.cls().container);
    }
    static Value sLog(B &b, ObjRef o, const vs::MemberInfo *, Value *a, int)
    {
        qCInfo(vs::lcScript).noquote() << QString::fromUtf8(b.describe(o.handle)) << ":" << sarg(a, 0);
        return {};
    }

    // --- system (VO§2.4) ---------------------------------------------------------------------------
    static Value sysMap(B &b, ObjRef o, const vs::MemberInfo *)
    {
        return obj(o.handle == B::SystemHandle ? B::SystemMap : B::VizCommunicationMap, b.cls().shm);
    }
    static Value sysSystem(B &b, ObjRef, const vs::MemberInfo *)
    {
        return obj(B::SystemHandle, b.cls().system);
    }
    static Value sysViz(B &b, ObjRef, const vs::MemberInfo *)
    {
        return obj(B::VizCommunicationHandle, b.cls().viz);
    }
    static Value sysHost(B &, ObjRef, const vs::MemberInfo *)
    {
        return Value::fromString(QSysInfo::machineHostName().toUtf8());
    }
    static Value sysIp(B &, ObjRef, const vs::MemberInfo *)
    {
        for (const QHostAddress &a : QNetworkInterface::allAddresses())
            if (a.protocol() == QAbstractSocket::IPv4Protocol && !a.isLoopback())
                return Value::fromString(a.toString().toUtf8());
        return Value::fromString("127.0.0.1");
    }
    static Value sysElapsed(B &, ObjRef, const vs::MemberInfo *, Value *, int)
    {
        static QElapsedTimer start = [] {
            QElapsedTimer t;
            t.start();
            return t;
        }();
        return Value::fromDouble(double(start.nsecsElapsed()) * 1e-9);
    }
    static Value sysRefresh(B &b, ObjRef, const vs::MemberInfo *)
    {
        return Value::fromDouble(1.0 / (b.rt().fieldRate > 0 ? b.rt().fieldRate : 50.0));
    }
    static Value sysInterlaced(B &b, ObjRef, const vs::MemberInfo *)
    {
        return Value::fromBool(b.run(QStringLiteral("CONFIGURATION*VIDEO*OUTPUT_INTERLACED GET")) == QLatin1String("1"));
    }
    static QSize outputSize(B &b)
    {
        const QStringList w = b.run(QStringLiteral("MAIN*SYSTEM_GLOBALS*OUTPUT_SIZE GET")).split(u' ', Qt::SkipEmptyParts);
        return w.size() >= 2 ? QSize(w[0].toInt(), w[1].toInt()) : QSize(1920, 1080);
    }
    static Value sysWidth(B &b, ObjRef, const vs::MemberInfo *)
    {
        return Value::fromInt(outputSize(b).width());
    }
    static Value sysHeight(B &b, ObjRef o, const vs::MemberInfo *m)
    {
        // The field height when interlaced (o16: 540).
        const int h = outputSize(b).height();
        return Value::fromInt(sysInterlaced(b, o, m).b() ? h / 2 : h);
    }
    static Value sysOutputSystem(B &b, ObjRef, const vs::MemberInfo *)
    {
        const QString f = b.run(QStringLiteral("CONFIGURATION*VIDEO*OUTPUT GET"));
        const vs::Types::Constant *c = vs::Types::instance().constant(("viz_sdi_" + f.toUtf8()).toLower());
        return Value::fromInt(c ? c->value.toInt() : 10);
    }
    static Value sysDominance(B &b, ObjRef o, const vs::MemberInfo *m)
    {
        // 0 = first field or progressive, 1 = second field (public docs). In
        // the logic tick: the parity of the field; outside of it (commands,
        // INVOKE) the engine answered 1 (probe o16) [I].
        if (!sysInterlaced(b, o, m).b())
            return Value::fromInt(0);
        return Value::fromInt(b.m_tickField >= 0 ? int(b.m_tickField & 1) : 1);
    }
    static Value sysRetrace(B &b, ObjRef, const vs::MemberInfo *)
    {
        return Value::fromInt(qint32(std::floor(double(b.rt().clock.nsecsElapsed()) * 1e-9 * b.rt().fieldRate)));
    }
    static Value sysMainScene(B &b, ObjRef, const vs::MemberInfo *)
    {
        const Runtime::View *v = b.rt().views.isEmpty() ? nullptr : &b.rt().views.first();
        return obj(v ? v->scene : 0, b.cls().scene);
    }
    static Value sysRefused(B &b, ObjRef, const vs::MemberInfo *m, Value *, int)
    {
        // VR§10 (deviation D2): no files, processes or network for scripts.
        const QString key = QString::fromLatin1(m->qualified);
        if (!b.m_refused.contains(key)) {
            b.m_refused.insert(key);
            qCInfo(vs::lcScript).noquote() << "sandbox: refused" << key;
        }
        return vs::defaultValue(m->type);
    }

    // --- stage and directors ------------------------------------------------------------------------
    static const stage::DirNode *dirNode(B &b, ObjRef o, Scene **sOut, QList<stage::DirNode> &tree)
    {
        Scene *s = sceneOf(b, o);
        *sOut = s;
        if (!s)
            return nullptr;
        tree = stage::directors(*s);
        return stage::director(tree, o.handle);
    }
    static Value stFindDirector(B &b, ObjRef o, const vs::MemberInfo *, Value *a, int)
    {
        Scene *s = sceneOf(b, o);
        if (!s)
            return nullOf(b.cls().director);
        const QList<stage::DirNode> tree = stage::directors(*s);
        const stage::DirNode *d = stage::directorByName(tree, sarg(a, 0));
        return obj(d ? d->handle : 0, b.cls().director);
    }
    static Value stRoot(B &b, ObjRef o, const vs::MemberInfo *)
    {
        Scene *s = sceneOf(b, o);
        if (!s)
            return nullOf(b.cls().director);
        const QList<stage::DirNode> tree = stage::directors(*s);
        // The first top-level director (o17: Null on a fresh scene).
        const int first = tree.isEmpty() || tree.first().children.isEmpty() ? -1 : tree.first().children.first();
        return obj(first >= 0 ? tree[first].handle : 0, b.cls().director);
    }
    static Value stAll(B &b, ObjRef o, const vs::MemberInfo *m, Value *, int)
    {
        Scene *s = sceneOf(b, o);
        if (!s)
            return vs::defaultValue(m->type);
        const QString verb = m->name == "StartAnimation" ? QStringLiteral("START") : m->name == "StopAnimation" ? QStringLiteral("STOP") : QStringLiteral("CONTINUE");
        bool running = false;
        for (const stage::DirNode &d : stage::directors(*s)) {
            if (d.depth != 1)
                continue;
            if (m->name == "IsAnimationRunning")
                running = running || b.run(L(d.handle) + QStringLiteral("*STATUS GET")) == QLatin1String("RUNNING");
            else
                b.run(L(d.handle) + u' ' + verb);
        }
        return m->name == "IsAnimationRunning" ? Value::fromBool(running) : Value();
    }
    static Value dName(B &b, ObjRef o, const vs::MemberInfo *)
    {
        Scene *s = nullptr;
        QList<stage::DirNode> tree;
        const stage::DirNode *d = dirNode(b, o, &s, tree);
        return Value::fromString(d ? getString(kid(d->dir, 0x0422)).toUtf8() : QByteArray());
    }
    static Value dTime(B &b, ObjRef o, const vs::MemberInfo *)
    {
        Scene *s = sceneOf(b, o);
        return Value::fromDouble(s ? stage::directorTime(b.rt(), *s, o.handle) : 0.0);
    }
    static void dSetTime(B &b, ObjRef o, const vs::MemberInfo *, const Value &v)
    {
        b.run(L(o.handle) + QStringLiteral(" SHOW ") + num(v.toDouble()));
    }
    static Value dReverse(B &b, ObjRef o, const vs::MemberInfo *)
    {
        Scene *s = sceneOf(b, o);
        return Value::fromBool(s && s->runs.value(o.handle).reverse);
    }
    static void dSetReverse(B &b, ObjRef o, const vs::MemberInfo *, const Value &v)
    {
        if (Scene *s = sceneOf(b, o))
            s->runs[o.handle].reverse = v.b();
    }
    static Value dShow(B &b, ObjRef o, const vs::MemberInfo *, Value *a, int)
    {
        b.run(L(o.handle) + QStringLiteral(" SHOW ") + num(arg(a, 0).toDouble()));
        return {};
    }
    static Value dRun(B &b, ObjRef o, const vs::MemberInfo *m, Value *, int)
    {
        const QByteArray &n = m->name;
        if (n == "StartAnimation")
            b.run(L(o.handle) + QStringLiteral(" START"));
        else if (n == "StartAnimationReverse")
            b.run(L(o.handle) + QStringLiteral(" START REVERSE"));
        else if (n == "StopAnimation")
            b.run(L(o.handle) + QStringLiteral(" STOP"));
        else if (n == "ContinueAnimation")
            b.run(L(o.handle) + QStringLiteral(" CONTINUE"));
        else if (n == "ContinueAnimationReverse")
            b.run(L(o.handle) + QStringLiteral(" CONTINUE REVERSE"));
        return {};
    }
    static Value dIsRunning(B &b, ObjRef o, const vs::MemberInfo *, Value *, int)
    {
        Scene *s = sceneOf(b, o);
        if (!s)
            return Value::fromBool(false);
        const DirectorRun r = s->runs.value(o.handle);
        if (r.direction == 0)
            return Value::fromBool(false);
        DirectorClock c;
        c.baseTime = r.time;
        c.baseNs = r.baseNs;
        c.direction = r.direction;
        c.stopAt = r.stopAt;
        c.fieldRate = b.rt().fieldRate;
        return Value::fromBool(c.runningAt(b.rt().clock.nsecsElapsed()));
    }
    static Value dFindKeyframe(B &b, ObjRef o, const vs::MemberInfo *, Value *a, int)
    {
        // A named key of a channel in this director (A§5.6 names).
        Scene *s = nullptr;
        QList<stage::DirNode> tree;
        const stage::DirNode *d = dirNode(b, o, &s, tree);
        const QString name = sarg(a, 0);
        if (d)
            for (const stage::ChannelRef &c : stage::channelsOf(b.rt(), *s, d->path)) {
                const QList<Element *> keys = stage::keys(c.channel);
                for (int i = 0; i < keys.size(); ++i)
                    if (getString(kid(keys[i], 0x05BF)) == name && c.id && i < c.id->keys.size())
                        return obj(c.id->keys[i], b.cls().keyframe);
            }
        return nullOf(b.cls().keyframe);
    }
    static Value kTime(B &b, ObjRef o, const vs::MemberInfo *)
    {
        const HandleRef *r = b.rt().ref(o.handle);
        if (!r)
            return Value::fromDouble(0);
        const stage::ChannelRef c = stage::findChannel(b.rt(), r->slot.toLongLong(), false);
        if (!c.valid())
            return Value::fromDouble(0);
        const int i = int(c.id->keys.indexOf(o.handle));
        const QList<Element *> keys = stage::keys(c.channel);
        return Value::fromDouble(i >= 0 && i < keys.size() ? stage::keyTime(keys[i]) : 0.0);
    }
    static void kSetTime(B &b, ObjRef o, const vs::MemberInfo *, const Value &v)
    {
        // The key moves and its director's length follows (VO§2.5.1 [V b2]; the command keeps the
        // cached length, A§3.3).
        keyEdit(b, L(o.handle) + QStringLiteral("*TIME SET ") + num(v.toDouble()));
        if (Scene *s = keyClass(b, o) ? sceneOf(b, o) : nullptr)
            stage::touchLength(*s, QString());
    }
    // --- keys reached from scripts (VO§2.5.1 [V m02_anim_edits]) ---------------------------------
    static Value bFindKeyframe(B &b, ObjRef o, const vs::MemberInfo *, Value *a, int)
    {
        // The first key named exactly `name` among the channels animating this container itself
        // (transformation, geometry, function and script plugins, alpha), in stage order; on the
        // Alpha view its alpha keys only; on the other views none.
        Container *k = cont(b, o);
        Scene *s = sceneOf(b, o);
        const bool alphaOnly = o.cls == b.cls().alpha;
        if (!k || !s || (o.cls != b.cls().container && !alphaOnly))
            return nullOf(b.cls().keyframe);
        const QString name = sarg(a, 0);
        for (const stage::ChannelRef &c : stage::channelsOf(b.rt(), *s, QString())) {
            if (c.container != k || !c.id)
                continue;
            const QString &w = c.owner;
            const bool own = w.isEmpty() || w == QLatin1String("TRANSFORMATION") || w == QLatin1String("GEOM") || w == QLatin1String("SCRIPT")
                             || w.startsWith(QLatin1String("FUNCTION*")) || w == QLatin1String("ALPHA");
            if (!own || (alphaOnly && w != QLatin1String("ALPHA")))
                continue;
            const QList<Element *> keys = stage::keys(c.channel);
            for (int i = 0; i < keys.size() && i < c.id->keys.size(); ++i)
                if (getString(kid(keys[i], 0x05BF)) == name)
                    return obj(c.id->keys[i], b.cls().keyframe);
        }
        return nullOf(b.cls().keyframe);
    }
    // The class of a key's channel (5 position, 6 rotation, 7 scaling, else a value), 0: no key.
    static quint32 keyClass(B &b, ObjRef o)
    {
        const HandleRef *r = o.handle ? b.rt().ref(o.handle) : nullptr;
        if (!r)
            return 0;
        const stage::ChannelRef c = stage::findChannel(b.rt(), r->slot.toLongLong(), false);
        if (!c.valid() || !c.id->keys.contains(o.handle))
            return 0;
        return c.isSub() ? 1 : std::max<quint32>(1, stage::channelClassId(c.channel));
    }
    static double replyNumber(const QString &t, int i = 0) { return t.split(u' ', Qt::SkipEmptyParts).value(i).toDouble(); }
    // A Keyframe write: the key only, no re-evaluation and no callback.
    static void keyEdit(B &b, const QString &command)
    {
        ++b.rt().keyEditsOnly;
        b.run(command);
        --b.rt().keyEditsOnly;
    }
    static Value kFloatValue(B &b, ObjRef o, const vs::MemberInfo *)
    {
        switch (keyClass(b, o)) {
        case 0:
        case 6:
            return Value::fromDouble(0);
        case 5: // the path distance in percent
            return Value::fromDouble(replyNumber(b.run(L(o.handle) + QStringLiteral("*DISTANCE GET"))));
        case 7:
            return Value::fromDouble(replyNumber(b.run(L(o.handle) + QStringLiteral("*XYZ GET"))));
        default:
            return Value::fromDouble(replyNumber(b.run(L(o.handle) + QStringLiteral("*VALUE GET"))));
        }
    }
    static void kSetFloatValue(B &b, ObjRef o, const vs::MemberInfo *, const Value &v)
    {
        const quint32 cls = keyClass(b, o);
        if (cls == 0 || cls == 6 || cls == 7) // a rotation or scaling key: unchanged [I]
            return;
        if (cls == 5) {
            // The distance field (05C7) [I]; the point stays.
            const HandleRef *r = b.rt().ref(o.handle);
            const stage::ChannelRef c = stage::findChannel(b.rt(), r->slot.toLongLong(), false);
            Container *k = c.container;
            const int i = int(c.id->keys.indexOf(o.handle));
            const stage::ChannelRef w = stage::findChannel(b.rt(), r->slot.toLongLong(), true);
            if (Element *key = stage::keys(w.channel).value(i)) {
                setF32(kid(key, 0x05C7), float(v.toDouble()));
                b.rt().containerChanged(*k);
            }
            return;
        }
        keyEdit(b, L(o.handle) + QStringLiteral("*VALUE SET ") + num(v.toDouble()));
    }
    static Value kXyzValue(B &b, ObjRef o, const vs::MemberInfo *)
    {
        const quint32 cls = keyClass(b, o);
        if (cls == 0)
            return Value::fromVertex(0, 0, 0);
        if (cls == 5 || cls == 6 || cls == 7) {
            const QString t = b.run(L(o.handle) + QStringLiteral("*XYZ GET"));
            return Value::fromVertex(float(replyNumber(t, 0)), float(replyNumber(t, 1)), float(replyNumber(t, 2)));
        }
        const float x = float(replyNumber(b.run(L(o.handle) + QStringLiteral("*VALUE GET"))));
        return Value::fromVertex(x, x, x);
    }
    static void kSetXyzValue(B &b, ObjRef o, const vs::MemberInfo *, const Value &v)
    {
        const quint32 cls = keyClass(b, o);
        if (cls == 0 || v.kind() != vs::VK::Vertex)
            return;
        const float *x = v.v();
        if (cls == 5 || cls == 6 || cls == 7)
            keyEdit(b, L(o.handle) + QStringLiteral("*XYZ SET %1 %2 %3").arg(num(x[0]), num(x[1]), num(x[2])));
        else // a value key stores z
            keyEdit(b, L(o.handle) + QStringLiteral("*VALUE SET ") + num(x[2]));
    }
    static Value kUpdateAnimation(B &b, ObjRef o, const vs::MemberInfo *, Value *, int)
    {
        // The key's channel at its director's current time, without OnParameterChanged.
        const HandleRef *r = keyClass(b, o) ? b.rt().ref(o.handle) : nullptr;
        if (!r)
            return {};
        const stage::ChannelRef c = stage::findChannel(b.rt(), r->slot.toLongLong(), false);
        if (Scene *s = c.container ? b.rt().scene(c.container->scene) : nullptr)
            stage::evaluateChannel(b.rt(), *s, r->slot.toLongLong(), ScriptHooks::Callback::Never);
        return {};
    }
    static Value kName(B &b, ObjRef o, const vs::MemberInfo *)
    {
        return Value::fromString(b.run(L(o.handle) + QStringLiteral("*NAME GET")).toUtf8());
    }
    static void kSetName(B &b, ObjRef o, const vs::MemberInfo *, const Value &v)
    {
        b.run(L(o.handle) + QStringLiteral("*NAME SET ") + str(v));
    }
    static Value chKeyCount(B &b, ObjRef o, const vs::MemberInfo *)
    {
        const stage::ChannelRef c = stage::findChannel(b.rt(), o.handle, false);
        return Value::fromInt(c.valid() ? qint32(stage::keys(c.channel).size()) : 0);
    }
    static Value chName(B &b, ObjRef o, const vs::MemberInfo *)
    {
        const stage::ChannelRef c = stage::findChannel(b.rt(), o.handle, false);
        return Value::fromString(c.valid() ? stage::channelName(c.channel).toUtf8() : QByteArray());
    }
    static Value bFindChannel(B &b, ObjRef o, const vs::MemberInfo *, Value *a, int)
    {
        // A channel animating this object, by name or "director$name" (VO§2.1).
        Container *k = cont(b, o);
        Scene *s = sceneOf(b, o);
        if (!k || !s)
            return nullOf(b.cls().channel);
        const QString spec = sarg(a, 0);
        const QString name = spec.section(u'$', -1), dir = spec.contains(u'$') ? spec.section(u'$', 0, -2) : QString();
        const QList<stage::DirNode> tree = stage::directors(*s);
        for (const stage::ChannelRef &c : stage::channelsOf(b.rt(), *s, QString())) {
            if (c.container != k || stage::channelName(c.channel) != name)
                continue;
            if (!dir.isEmpty()) {
                const stage::DirNode *d = stage::directorByName(tree, dir);
                if (!d || stage::channelDirector(c.channel) != d->path)
                    continue;
            }
            return obj(c.id ? c.id->handle : 0, b.cls().channel);
        }
        return nullOf(b.cls().channel);
    }
    static Value bIsAnimated(B &b, ObjRef o, const vs::MemberInfo *, Value *, int)
    {
        Container *k = cont(b, o);
        return Value::fromBool(k && !k->get().channels.isEmpty());
    }

    static void install(B &b);
};

void ScriptBridge::registerMembers()
{
    ObjectModel::install(*this);
}

Container *ScriptBridge::slotContainer(vs::ObjRef o, vs::PropSlot &slot)
{
    if (slot.handle == o.handle && slot.tag == rt().containersRemoved + 1)
        return static_cast<Container *>(slot.target);
    Container *k = rt().container(o.handle);
    slot.handle = o.handle;
    slot.target = k;
    slot.tag = k ? rt().containersRemoved + 1 : 0;
    return k;
}

bool ScriptBridge::getNumber(vs::ObjRef o, const vs::MemberInfo *m, double *out, vs::PropSlot &slot)
{
    const NumericMember n = size_t(m->id) < m_numeric.size() ? m_numeric[size_t(m->id)] : NumericMember{};
    if (n.kind < 0)
        return false;
    Container *k = slotContainer(o, slot);
    if (n.kind == 4) {
        // VO§2.2: a missing alpha reads 100.
        const Element *a = k ? model::valueSlots(*k).alpha : nullptr;
        *out = a ? double(model::readF32(a, 1)) * 100.0 : 100.0;
        return true;
    }
    if (!k) {
        *out = 0;
        return true;
    }
    float v[3];
    model::readVec3(model::valueSlots(*k).tf[n.kind], v, n.kind == 2 ? 1.0f : 0.0f);
    *out = v[n.component];
    return true;
}

bool ScriptBridge::getObject(vs::ObjRef o, const vs::MemberInfo *m, vs::ObjRef *out, vs::PropSlot &slot)
{
    // As cView / cOptional (Container.Alpha is Null without an alpha).
    const qint8 part = size_t(m->id) < m_partMember.size() ? m_partMember[size_t(m->id)] : qint8(-1);
    if (part == 8) { // sMap
        *out = {o.handle, m->type->cls->id};
        return true;
    }
    if (part < 0 || o.cls != (part == 6 ? m_cls.geometry : m_cls.container))
        return false;
    Container *k = slotContainer(o, slot);
    if (part == 7) { // sScene of a container
        Scene *s = k ? rt().scene(k->scene) : nullptr;
        if (!k)
            return false; // sceneOf's other lookups: the general path
        *out = {s ? s->handle : 0, m_cls.scene};
        return true;
    }
    if (part == 5) { // cGeometry
        *out = {k && model::valueSlots(*k).hasGeometry ? o.handle : 0, m_cls.geometry};
        return true;
    }
    if (part == 6) { // gPlugin
        *out = {k ? model::valueSlots(*k).geometryPlugin : 0, m_cls.plugin};
        return true;
    }
    const quint32 cls = part == 0 ? m_cls.position : part == 1 ? m_cls.rotation : part == 2 ? m_cls.scaling : part == 3 ? m_cls.center : m_cls.alpha;
    const bool present = k && (part < 4 || model::valueSlots(*k).hasAlpha);
    *out = {present ? o.handle : 0, cls};
    return true;
}

bool ScriptBridge::callFast(vs::ObjRef o, const vs::MemberInfo *m, vs::Value *args, int n, vs::Value *result, vs::PropSlot &slot)
{
    // pSetParam's numeric path: a number on a container's geometry plugin.
    if (size_t(m->id) >= m_setParameterNumber.size() || !m_setParameterNumber[size_t(m->id)] || n < 2)
        return false;
    const vs::Value &name = args[0].kind() == vs::VK::Ref ? *args[0].ref() : args[0];
    const vs::Value &v = args[1].kind() == vs::VK::Ref ? *args[1].ref() : args[1];
    if (name.kind() != vs::VK::String || (v.kind() != vs::VK::Int && v.kind() != vs::VK::Double && v.kind() != vs::VK::Bool))
        return false;
    Container *owner = nullptr;
    if (slot.handle == o.handle && slot.target && slot.tag == rt().containersRemoved + 1) {
        // The container of this site's last call: still the plugin's (its
        // value slots name the current geometry plugin).
        Container *k = static_cast<Container *>(slot.target);
        if (o.cls == m_cls.geometry || model::valueSlots(*k).geometryPlugin == o.handle)
            owner = k;
    }
    if (!owner) {
        if (o.cls == m_cls.geometry) {
            owner = rt().container(o.handle);
        } else if (const HandleRef *r = rt().ref(o.handle); r && r->kind == Obj::GeometryPlugin && !rt().container(o.handle)) {
            owner = rt().container(r->container);
        }
        if (!owner)
            return false;
        slot = {o.handle, owner, rt().containersRemoved + 1};
    }
    Commands cmd(m_in, m_client);
    if (!cmd.setGeometryNumber(*owner, name.str(), v.toDouble()))
        return false;
    *result = vs::Value();
    return true;
}

bool ScriptBridge::setNumber(vs::ObjRef o, const vs::MemberInfo *m, double v, vs::PropSlot &slot)
{
    const NumericMember n = size_t(m->id) < m_numeric.size() ? m_numeric[size_t(m->id)] : NumericMember{};
    if (n.kind < 0)
        return false;
    if (Container *k = slotContainer(o, slot)) {
        if (n.kind == 4)
            ObjectModel::alphaWrite(*this, k, v);
        else
            ObjectModel::tfWrite(*this, k, n.kind, n.component, v, nullptr);
    }
    return true;
}

void ObjectModel::install(B &b)
{
    const vs::Types &t = vs::Types::instance();
    auto forEach = [&](const char *qualified, auto &&f) {
        const vs::MemberInfo *m = t.memberNamed(qualified);
        if (!m)
            qFatal("VizScript binding: unknown member %s", qualified);
        for (const vs::MemberInfo *x : *m->owner->find(m->name.toLower()))
            if (x->owner == m->owner)
                f(x);
    };
    auto get = [&](const char *q, B::Getter g) { forEach(q, [&](const vs::MemberInfo *m) { b.m_get[size_t(m->id)] = g; }); };
    auto set = [&](const char *q, B::Setter s) { forEach(q, [&](const vs::MemberInfo *m) { b.m_set[size_t(m->id)] = s; }); };
    auto call = [&](const char *q, B::Method f) { forEach(q, [&](const vs::MemberInfo *m) { b.m_call[size_t(m->id)] = f; }); };

    // Base (VO§2.1).
    get("Base.Scene", sScene);
    get("Base.Stage", sStage);
    get("Base.System", sysSystem);
    get("Base.VizCommunication", sysViz);
    call("Base.FindChannelOfObject", bFindChannel);
    call("Base.FindChannel", bFindChannel);
    call("Base.IsAnimated", bIsAnimated);

    // Container (VO§2.2).
    get("Container.Name", cName), set("Container.Name", cSetName);
    get("Container.Active", cActive), set("Container.Active", cSetActive);
    get("Container.Open", cOpen), set("Container.Open", cSetOpen);
    get("Container.Position", cView<&B::Classes::position>);
    get("Container.Rotation", cView<&B::Classes::rotation>);
    get("Container.Scaling", cView<&B::Classes::scaling>);
    get("Container.Center", cView<&B::Classes::center>);
    get("Container.Alpha", cOptional<&B::Classes::alpha, 0x0302>);
    get("Container.Key", cOptional<&B::Classes::key, 0x0311>);
    get("Container.Expert", cOptional<&B::Classes::expert, 0x0308>);
    get("Container.Material", cOptional<&B::Classes::material, 0x0314>);
    get("Container.Texture", cOptional<&B::Classes::texture, 0x0322>);
    get("Container.Geometry", cGeometry);
    get("Container.InvisibleMaterial", cInvisible);
    get("InvisibleMaterial.Reflective", imReflective), set("InvisibleMaterial.Reflective", imSetReflective);
    get("InvisibleMaterial.Roughness", imRoughness), set("InvisibleMaterial.Roughness", imSetRoughness);
    get("InvisibleMaterial.ShadowColor", imShadowColor), set("InvisibleMaterial.ShadowColor", imSetShadowColor);
    get("Container.ParentContainer", cParent);
    get("Container.ChildContainer", cFirstChild);
    get("Container.FirstChildContainer", cFirstChild);
    get("Container.LastChildContainer", cLastChild);
    get("Container.NextContainer", cNext);
    get("Container.PreviousContainer", cPrevious);
    get("Container.ChildContainerCount", cChildCount);
    get("Container.NumChildContainers", cChildCount);
    get("Container.Matrix", cMatrix);
    get("Container.Uuid", cUuid);
    get("Container.Script", cScript);
    get("Container.ScriptPluginInstance", cScriptInstance);
    call("Container.FindSubContainer", cFindSub);
    call("Container.FindSuperContainer", cFindSuper);
    call("Container.FindSiblingSubContainer", cFindSiblingSub);
    call("Container.ShowAllChildContainers", cShowAll);
    call("Container.HideAllChildContainers", cHideAll);
    call("Container.ShowOneChildContainer", cShowOne);
    call("Container.GetChildContainerByIndex", cChildByIndex);
    call("Container.GetLocalIndex", cLocalIndex);
    call("Container.GetFirstActiveChildContainer", cFirstActive);
    call("Container.GetIndexOfFirstActiveChildContainer", cFirstActiveIndex);
    call("Container.AddContainer", cAddContainer);
    call("Container.Delete", cDelete);
    call("Container.DeleteChildren", cDeleteChildren);
    call("Container.CopyTo", cMoveCopy);
    call("Container.MoveTo", cMoveCopy);
    call("Container.MoveToKeepTransformation", cMoveCopy);
    for (const char *n : {"Container.CreateGeometry", "Container.CreateAlpha", "Container.CreateKey", "Container.CreateExpert",
                          "Container.CreateMaterial", "Container.CreateTexture", "Container.CreateFunction", "Container.CreateInvisibleMaterial", "Container.DeleteGeometry",
                          "Container.DeleteAlpha", "Container.DeleteKey", "Container.DeleteExpert", "Container.DeleteMaterial",
                          "Container.DeleteTexture", "Container.DeleteFunction", "Container.DeleteMaterialDefinition",
                          "Container.DeleteInfoText"})
        call(n, cCreate);
    call("Container.GetGeometryPluginInstance", cGeometryPlugin);
    call("Container.GetFunctionPluginInstance", cFunctionPlugin);
    call("Container.GetFunctionPluginInstances", cFunctionPlugins);
    call("Container.GetShaderPluginInstance", cShaderPlugin);
    call("Container.LocalPosToWorldPos", cLocalToWorld);
    call("Container.WorldPosToLocalPos", cLocalToWorld);
    for (const char *n : {"Container.GetBoundingBox", "Container.GetBoundingBoxDimensions", "Container.GetTransformedBoundingBox",
                          "Container.GetTransformedBoundingBoxDimensions"})
        call(n, cBoundingBox);
    call("Container.IsVertexInBoundingBox", cVertexInBox);
    // Always fresh (deviation D7): nothing to recompute.
    call("Container.RecomputeMatrix", [](B &, ObjRef, const vs::MemberInfo *, Value *, int) { return Value(); });
    call("Container.Update", [](B &, ObjRef, const vs::MemberInfo *, Value *, int) { return Value(); });

    for (const char *c : {"Position", "Rotation", "Scaling", "Center"}) {
        const QByteArray C(c);
        get((C + ".x").constData(), tfGet<0>), set((C + ".x").constData(), tfSet<0>);
        get((C + ".y").constData(), tfGet<1>), set((C + ".y").constData(), tfSet<1>);
        get((C + ".z").constData(), tfGet<2>), set((C + ".z").constData(), tfSet<2>);
        get((C + ".xyz").constData(), tfGet<3>), set((C + ".xyz").constData(), tfSet<3>);
    }
    get("Alpha.Value", aValue), set("Alpha.Value", aSetValue);
    // Direct property slots (ScriptModel::getNumber / setNumber).
    b.m_numeric.assign(b.m_get.size(), {});
    {
        const char *vecs[] = {"Position", "Rotation", "Scaling", "Center"};
        for (int v = 0; v < 4; ++v)
            for (int c = 0; c < 3; ++c) {
                const QByteArray q = QByteArray(vecs[v]) + '.' + "xyz"[c];
                forEach(q.constData(), [&](const vs::MemberInfo *m) { b.m_numeric[size_t(m->id)] = {qint8(v), qint8(c)}; });
            }
        forEach("Alpha.Value", [&](const vs::MemberInfo *m) { b.m_numeric[size_t(m->id)] = {4, 0}; });
        b.m_partMember.assign(b.m_get.size(), -1);
        const char *parts[] = {"Container.Position", "Container.Rotation",      "Container.Scaling", "Container.Center", "Container.Alpha",
                               "Container.Geometry", "Geometry.PluginInstance", "Base.Scene",        "Scene.Map"};
        for (int v = 0; v < 9; ++v)
            forEach(parts[v], [&](const vs::MemberInfo *m) { b.m_partMember[size_t(m->id)] = qint8(v); });
        b.m_setParameterNumber.assign(b.m_get.size(), false);
        for (const char *n : {"Geometry.SetParameterDouble", "Geometry.SetParameterInt", "Geometry.SetParameterBool",
                              "PluginInstance.SetParameterDouble", "PluginInstance.SetParameterInt", "PluginInstance.SetParameterBool"})
            forEach(n, [&](const vs::MemberInfo *m) { b.m_setParameterNumber[size_t(m->id)] = true; });
    }
    get("Alpha.Active", aActive), set("Alpha.Active", aSetActive);

    get("Geometry.Text", gText), set("Geometry.Text", gSetText);
    get("Geometry.PluginInstance", gPlugin);
    get("Geometry.Name", gName);
    for (const char *n : {"Geometry.GetParameterBool", "Geometry.GetParameterColor", "Geometry.GetParameterContainer",
                          "Geometry.GetParameterDouble", "Geometry.GetParameterInt", "Geometry.GetParameterString",
                          "PluginInstance.GetParameterBool", "PluginInstance.GetParameterColor", "PluginInstance.GetParameterContainer",
                          "PluginInstance.GetParameterDouble", "PluginInstance.GetParameterInt", "PluginInstance.GetParameterString"})
        call(n, pGetParam);
    for (const char *n : {"Geometry.SetParameterBool", "Geometry.SetParameterColor", "Geometry.SetParameterContainer",
                          "Geometry.SetParameterDouble", "Geometry.SetParameterInt", "Geometry.SetParameterString",
                          "PluginInstance.SetParameterBool", "PluginInstance.SetParameterColor", "PluginInstance.SetParameterContainer",
                          "PluginInstance.SetParameterDouble", "PluginInstance.SetParameterInt", "PluginInstance.SetParameterString"})
        call(n, pSetParam);
    get("PluginInstance.PluginName", pName);
    call("PluginInstance.PushButton", pPushButton);

    // Scene (VO§2.3).
    get("Scene.Name", cName);
    get("Scene.Location", sLocation);
    get("Scene.RootContainer", sRoot);
    get("Scene.Map", sMap);
    get("Scene.Script", cScript);
    get("Scene.ScriptPluginInstance", cScriptInstance);
    call("Scene.FindContainer", sFindContainer);
    call("Scene.IsRendered", sIsRendered);
    call("Scene.IsMainlayer", sIsRendered);
    call("Scene.IsBacklayer", sIsFalse);
    call("Scene.IsFrontlayer", sIsFalse);
    call("Scene.GetRenderEngineVersion", sVersion);
    call("Scene.CreateRootContainer", sCreateRoot);
    call("Scene.AddLogMessage", sLog);
    call("Scene.UpdateSceneTree", [](B &, ObjRef, const vs::MemberInfo *, Value *, int) { return Value(); });

    // System (VO§2.4) and the sandbox (VR§10).
    get("System.Map", sysMap);
    get("VizCommunication.Map", sysMap);
    get("System.HostName", sysHost);
    get("System.IPAddressString", sysIp);
    call("System.GetElapsedTime", sysElapsed);
    get("System.OutputRefreshRate", sysRefresh);
    get("System.CurrentRefreshRate", sysRefresh);
    get("System.RefreshRate", sysRefresh);
    get("System.OutputInterlaced", sysInterlaced);
    get("System.VideoWidth", sysWidth);
    get("System.VideoHeight", sysHeight);
    get("System.OutputSystem", sysOutputSystem);
    get("System.OutputFieldDominance", sysDominance);
    get("System.OutputRetraceCounter", sysRetrace);
    get("System.MainScene", sysMainScene);
    for (const char *n : {"System.LoadTextFile", "System.SaveTextFile", "System.DeleteFile", "System.FileExists", "System.DirectoryExists",
                          "System.GetDirectoryContent", "System.SendRemoteCommand", "System.TcpSend", "System.TcpSendAsync",
                          "System.TcpSendRaw", "System.TcpSendRawAsync", "System.TcpSendAsyncStatus", "System.TcpSendRawAsyncStatus",
                          "System.StartApplication", "System.OpenDocument", "System.ExploreDocument", "System.PlaySound", "System.StopSound",
                          "VizCommunication.AddHostToGroup", "VizCommunication.ClearHostGroup", "VizCommunication.SendVizCommandToHostGroup",
                          "Json.LoadFile", "Json.WriteFile"})
        if (t.memberNamed(n))
            call(n, sysRefused);
    get("System.CurrentDirectoryPath", [](B &b, ObjRef o, const vs::MemberInfo *m) { return sysRefused(b, o, m, nullptr, 0); });

    // Stage, directors, channels, keys (VO§2.5).
    call("Stage.FindDirector", stFindDirector);
    get("Stage.RootDirector", stRoot);
    call("Stage.StartAnimation", stAll);
    call("Stage.StopAnimation", stAll);
    call("Stage.ContinueAnimation", stAll);
    call("Stage.IsAnimationRunning", stAll);
    get("Director.Name", dName);
    get("Director.Time", dTime), set("Director.Time", dSetTime);
    get("Director.Reverse", dReverse), set("Director.Reverse", dSetReverse);
    call("Director.Show", dShow);
    for (const char *n : {"Director.StartAnimation", "Director.StartAnimationReverse", "Director.StopAnimation", "Director.ContinueAnimation",
                          "Director.ContinueAnimationReverse"})
        call(n, dRun);
    call("Director.IsAnimationRunning", dIsRunning);
    call("Director.FindKeyframe", dFindKeyframe);
    get("Keyframe.Time", kTime), set("Keyframe.Time", kSetTime);
    get("Keyframe.FloatValue", kFloatValue), set("Keyframe.FloatValue", kSetFloatValue);
    get("Keyframe.XyzValue", kXyzValue), set("Keyframe.XyzValue", kSetXyzValue);
    call("Keyframe.UpdateAnimation", kUpdateAnimation);
    call("Base.FindKeyframeOfObject", bFindKeyframe);
    // VR§4.6: a script subscribes to a container's geometry (another container's too).
    call("Geometry.RegisterTextChangedCallback", [](B &b, ObjRef o, const vs::MemberInfo *, Value *, int) {
        b.subscribeGeometry(o.handle, 1);
        return Value();
    });
    call("Geometry.RegisterChangedCallback", [](B &b, ObjRef o, const vs::MemberInfo *, Value *, int) {
        b.subscribeGeometry(o.handle, 2);
        return Value();
    });
    call("Geometry.UnregisterChangedCallback", [](B &b, ObjRef o, const vs::MemberInfo *, Value *, int) {
        b.subscribeGeometry(o.handle, 0);
        return Value();
    });
    get("Keyframe.Name", kName), set("Keyframe.Name", kSetName);
    get("Channel.KeyframeCount", chKeyCount);
    get("Channel.Name", chName);
}

} // namespace obc::native
