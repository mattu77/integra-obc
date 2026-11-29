#include "LiveScene.h"

#include "LiveInputs.h"

#include "CustomGeometry.h"

#include "Animation.h"
#include "AssetLibrary.h"
#include "SceneEvaluator.h"
#include "TextGeometry.h"

#include "HostServices.h"

#include "codec/AssetData.h"
#include "codec/AssetId.h"
#include "codec/ElementStream.h"
#include "codec/SceneData.h"

#include "pluginhost/FaultGuard.h"
#include "pluginhost/Scratch.h"
#include "pluginhost/Ticks.h"

#include <QRegularExpression>

#include <chrono>
#include <QSet>
#include <QThreadPool>

#include <algorithm>
#include <cstring>
#include <atomic>
#include <cmath>
#include <limits>
#include <functional>
#include <utility>

namespace obc::render {

using codec::SceneChannel;
using codec::SceneContainer;

namespace {

Vec3d vec(const codec::Vec3 &v) { return {v[0], v[1], v[2]}; }

QString chopNewline(QString s)
{
    if (s.endsWith(u'\n'))
        s.chop(1);
    return s;
}

// Object-space corners of a box through a matrix, as an axis-aligned box.
BoundingBox transformBox(const BoundingBox &b, const Mat4d &m)
{
    BoundingBox out;
    if (!b.valid)
        return out;
    for (int i = 0; i < 8; ++i) {
        const Vec3d p = m.mapPoint({i & 1 ? b.max[0] : b.min[0], i & 2 ? b.max[1] : b.min[1], i & 4 ? b.max[2] : b.min[2]});
        out.add(p.x, p.y, p.z);
    }
    return out;
}

void unite(BoundingBox &a, const BoundingBox &b)
{
    if (!b.valid)
        return;
    a.add(b.min[0], b.min[1], b.min[2]);
    a.add(b.max[0], b.max[1], b.max[2]);
}

QList<double> numbers(const QString &value)
{
    QList<double> out;
    for (const QString &part : value.split(u' ', Qt::SkipEmptyParts)) {
        bool ok = false;
        const double v = part.toDouble(&ok);
        if (ok)
            out.append(v);
    }
    return out;
}

std::optional<Vec3d> vector3(const QString &value, double fill)
{
    const QList<double> n = numbers(value);
    if (n.isEmpty())
        return std::nullopt;
    if (n.size() == 1)
        return Vec3d{n[0], n[0], fill == 1 ? n[0] : fill}; // SCALING SET s: uniform
    return Vec3d{n[0], n.size() > 1 ? n[1] : fill, n.size() > 2 ? n[2] : fill};
}

// The 0410 value of key `key` in a key/value table (ES§6.3), or null.
const codec::Element *kvValue(const codec::Element *t, quint32 key)
{
    if (!t)
        return nullptr;
    for (const codec::Element &c : t->children) {
        const QByteArray p = c.id == 0x0007 ? c.payload() : QByteArray();
        if (p.size() == 4 && quint32(quint8(p[0]) | quint8(p[1]) << 8 | quint8(p[2]) << 16 | quint32(quint8(p[3])) << 24) == key)
            return c.child(0x0410);
    }
    return nullptr;
}

std::optional<quint32> u32Of(const codec::Element *e)
{
    const QByteArray p = e ? e->payload() : QByteArray();
    if (p.size() != 4)
        return std::nullopt;
    return quint32(quint8(p[0]) | quint8(p[1]) << 8 | quint8(p[2]) << 16 | quint32(quint8(p[3])) << 24);
}

// The FONT asset of a classic text (QUESTIONS R2k-1 [V]): `0760 { 0001 [u32 0,
// u32 link index] }` in the text's `0550` record; no `0760` = the default font.
int classicFontRef(const codec::Element *geo, const QList<codec::AssetId> &refs, AssetLibrary *assets)
{
    const codec::Element *body = geo ? geo->path({0x0500, 0x0550}) : nullptr;
    const codec::Element *f = body ? body->path({0x0760, 0x0001}) : nullptr;
    const QByteArray p = f ? f->payload() : QByteArray();
    if (p.size() < 8)
        return -1;
    const qsizetype i = qsizetype(quint8(p[4]) | quint8(p[5]) << 8 | quint8(p[6]) << 16 | quint32(quint8(p[7])) << 24);
    if (i >= refs.size())
        return -1;
    if (assets) {
        const auto it = assets->item(refs[i]);
        if (it && it->type != 51)
            return -1;
    }
    return int(i);
}

// V4 text (S§8.6, text-fix.md §1–2): the first used face (20F4 key 2), the font
// size, the layout keys and the per-character colours (as charFx tints).
void v4TextFont(const codec::Element *geo, LiveGeometry *g)
{
    const codec::Element *t3 = geo ? geo->path({0x0500, 0x20F3}) : nullptr;
    const codec::Element *v = kvValue(t3, 1);
    const codec::Element *props = v ? v->child(0x20F4) : nullptr;
    const codec::Element *faces = kvValue(props, 2);
    const codec::Element *list = faces ? faces->child(0x2005) : nullptr;
    g->fontRef = -1;
    if (auto i = u32Of(list ? list->child(0x0004) : nullptr))
        g->fontRef = int(*i);
    auto u8Of = [&](quint32 key, int fallback) {
        const codec::Element *e = kvValue(props, key);
        return e && e->payloadSize() >= 1 ? int(quint8(e->payload()[0])) : fallback;
    };
    auto f32Of = [](const codec::Element *e, int i, double fallback) {
        if (!e || e->payloadSize() < 4 * (i + 1))
            return fallback;
        float x = 0;
        std::memcpy(&x, e->payload().constData() + 4 * i, 4);
        return double(x);
    };
    g->v4HAlign = std::clamp(u8Of(0x2003, 1), 1, 3);
    g->v4VAlign = std::clamp(u8Of(0x2004, 1), 1, 3);
    g->v4Wrap = std::clamp(u8Of(0x1101, 1), 1, 4);
    g->v4Adjustment = std::clamp(u8Of(0x1003, 3), 1, 3);
    g->v4BoxWidth = std::max(0.0, f32Of(kvValue(props, 0x1001), 0, 0));
    g->v4BoxHeight = std::max(0.0, f32Of(kvValue(props, 0x1002), 0, 0));
    g->v4LineScale = f32Of(kvValue(props, 0x4001), 0, 1);
    g->v4LineRel = f32Of(kvValue(props, 0x4002), 0, 0);
    g->v4LineAbs = f32Of(kvValue(props, 0x4003), 0, 0);
    // Precedence (text-fix.md §2 [D]): a record's colour / size when it differs from
    // white / 600, else the editor style (key 4). Never the top-level 0x3001 (render method).
    const codec::Element *style = kvValue(props, 4);
    style = style ? style->child(0x20F5) : nullptr;
    std::array<double, 4> styleColor{1, 1, 1, 1};
    if (const codec::Element *c = kvValue(style, 0x3001))
        for (int i = 0; i < 4; ++i)
            styleColor[size_t(i)] = f32Of(c, i, 1);
    double styleSize = 600;
    if (auto size = u32Of(kvValue(style, 2)); size && *size > 0)
        styleSize = *size;
    g->v4FontSize = styleSize;
    g->v4LetterRel = f32Of(kvValue(style, 0x2002), 0, 0);
    g->v4LetterAbs = f32Of(kvValue(style, 0x2003), 0, 0);
    const codec::Element *recs = kvValue(props, 8);
    recs = recs ? recs->path({0x2003, 0x2005}) : nullptr;
    QList<std::array<double, 4>> colors;
    bool firstSize = true;
    if (recs)
        for (const codec::Element &r : recs->children) {
            if (r.id != 0x20F5)
                continue;
            std::array<double, 4> c{1, 1, 1, 1};
            if (const codec::Element *e = kvValue(&r, 0x3001))
                for (int i = 0; i < 4; ++i)
                    c[size_t(i)] = f32Of(e, i, 1);
            colors.append(c != std::array<double, 4>{1, 1, 1, 1} ? c : styleColor);
            if (firstSize) {
                firstSize = false;
                if (auto size = u32Of(kvValue(&r, 2)); size && *size > 0 && *size != 600)
                    g->v4FontSize = *size;
                if (const double rel = f32Of(kvValue(&r, 0x2002), 0, 0); rel != 0)
                    g->v4LetterRel = rel;
                if (const double abs = f32Of(kvValue(&r, 0x2003), 0, 0); abs != 0)
                    g->v4LetterAbs = abs;
            }
        }
    const qsizetype count = g->text.toUcs4().size();
    while (colors.size() < count)
        colors.append(styleColor);
    g->charFx.clear();
    g->storedCharFx = false;
    bool any = false;
    QList<CharFx> fx;
    for (qsizetype i = 0; i < count; ++i) {
        const auto &c = colors[i];
        CharFx f;
        if (c != std::array<double, 4>{1, 1, 1, 1}) {
            auto byte = [](double x) { return quint32(std::lround(std::clamp(x, 0.0, 1.0) * 255)); };
            f.used = CharFx::UseColorFg | CharFx::UseAlphaFg;
            f.color[0] = byte(c[0]) << 24 | byte(c[1]) << 16 | byte(c[2]) << 8 | 0xff;
            f.alpha[0] = std::clamp(c[3], 0.0, 1.0) * 100;
            any = true;
        }
        fx.append(f);
    }
    if (any) {
        g->charFx = fx;
        g->storedCharFx = true;
    }
}

TextLayoutOptions textOptions(const LiveGeometry &g, const QList<codec::AssetId> &refs, AssetLibrary *assets)
{
    TextLayoutOptions o;
    o.text = g.displayText.value_or(g.text);
    std::optional<FontAsset> fa;
    if (assets && g.fontRef >= 0 && g.fontRef < refs.size())
        fa = assets->font(refs[g.fontRef]);
    if (fa) {
        o.font = fa->font;
        o.fontFamily = fa->family;
        o.fontStyle = fa->style;
    }
    if (g.source == LiveGeometry::V4Text) {
        // V4 layout is not measured (R-X4): the classic rules with em = font size / 10 [I].
        o.emUnits = g.v4FontSize > 0 ? g.v4FontSize / 10 : 60;
        o.horizontal = g.v4HAlign == 2 ? 3 : g.v4HAlign == 3 ? 2 : 1; // text-fix.md §1.1 → the classic codes
        o.v4Vertical = g.v4VAlign;
        o.v4Adjustment = g.v4Adjustment;
        o.boxWidth = g.v4BoxWidth;
        o.boxHeight = g.v4BoxHeight;
        o.wrap = g.v4Wrap;
        o.frameWidth = g.v4BoxWidth;
        o.frameHeight = g.v4BoxHeight;
    } else {
        // em = upem · k / 80 (RX§1.4.1); without a base font the R1 value (RX§1.2).
        if (fa && o.font && fa->k > 0)
            o.emUnits = o.font->unitsPerEm() * fa->k / fa->unitsPerScene;
        o.horizontal = g.horizontal;
        o.vertical = g.vertical;
    }
    o.tracking = g.tracking;
    o.lineSpacing = g.lineSpacing;
    o.wordSpacing = g.wordSpacing;
    if (g.source == LiveGeometry::V4Text) {
        o.lineScale = g.v4LineScale; // RTS§5.5: SCALE · font pitch + EXTEND_REL · em + EXTEND_ABS
        o.lineSpacing = g.v4LineRel * o.emUnits + g.v4LineAbs;
        o.tracking = g.v4LetterRel * o.emUnits + g.v4LetterAbs; // as K (RTS§5.5) [I]
    } else if (g.tboxActive) {
        o.frameWidth = g.tboxWidth;
        o.frameHeight = g.tboxHeight;
        if (g.tboxScaling) { // SCALING off: no wrap, no justification (RTS§4.5)
            o.wrap = g.tboxAny ? 4 : 2;
            o.wrapWidth = g.tboxWidth;
            o.wrapHeight = g.tboxHeight;
        }
    }
    return o;
}

// The classic text's spacing properties by their command names (PB4D§5); false for other names.
static bool textSpacingField(LiveGeometry &g, const QString &name, double **field)
{
    if (!g.isText())
        return false;
    if (name == QLatin1String("KERNING"))
        *field = &g.tracking;
    else if (name == QLatin1String("LINE_SPACING"))
        *field = &g.lineSpacing;
    else if (name == QLatin1String("WORD_SPACING"))
        *field = &g.wordSpacing;
    else
        return false;
    return true;
}

// The stored per-character records of a classic text (PB4A§2.2): 0550 → 0552 → … → 0558,
// one per character plus one for the terminator (dropped here).
QList<CharFx> storedCharRecords(const codec::Element *geo)
{
    QList<CharFx> out;
    const codec::Element *list = geo ? geo->path({0x0500, 0x0550, 0x0552}) : nullptr;
    if (!list)
        return out;
    auto f32At = [](const codec::Element *e, int i, double fallback) {
        if (!e || e->payloadSize() < 4 * (i + 1))
            return fallback;
        float v = 0;
        std::memcpy(&v, e->payload().constData() + 4 * i, 4);
        return double(v);
    };
    auto vec3 = [&](const codec::Element *r, quint16 id, std::array<double, 3> &v) {
        if (const codec::Element *e = r->child(id); e && e->payloadSize() >= 12)
            for (int i = 0; i < 3; ++i)
                v[size_t(i)] = f32At(e, i, v[size_t(i)]);
    };
    std::function<void(const codec::Element &)> walk = [&](const codec::Element &e) {
        for (const codec::Element &x : e.children) {
            if (x.id != 0x0558) {
                walk(x);
                continue;
            }
            CharFx c;
            vec3(&x, 0x0563, c.scale);
            vec3(&x, 0x0561, c.position);
            vec3(&x, 0x0562, c.rotation);
            vec3(&x, 0x055A, c.anchorOffset);
            c.size = f32At(x.child(0x055E), 0, 1);
            c.anchor = u32Of(x.child(0x0567)).value_or(0);
            c.used = u32Of(x.child(0x0565)).value_or(0);
            if (const codec::Element *layers = x.child(0x055C)) {
                int layer = -1;
                for (const codec::Element &l : layers->children) {
                    if (l.id == 0x0001)
                        layer = int(u32Of(&l).value_or(0));
                    else if (layer >= 0 && layer < 2 && l.id == 0x0559)
                        c.alpha[size_t(layer)] = f32At(&l, 0, 0);
                    else if (layer >= 0 && layer < 2 && l.id == 0x055B)
                        c.color[size_t(layer)] = u32Of(&l).value_or(0);
                }
            }
            out.append(c);
        }
    };
    walk(*list);
    if (!out.isEmpty())
        out.removeLast(); // the terminator's record
    return out;
}

} // namespace

// --- LiveNode ---------------------------------------------------------------------------

Mat4d LiveNode::localMatrix() const
{
    return obc::render::localMatrix(position, rotation, scaling, -center, RotationOrder(std::clamp(rotationOrder, 0, 5)));
}

QString LiveNode::path() const
{
    return parent ? parent->path() + u'/' + name : name;
}

QString LiveNode::treePath() const
{
    return (parent ? parent->treePath() : QStringLiteral("T0")) + u'/' + QString::number(index + 1);
}

const QList<LiveNode *> &LiveNode::siblings(const LiveScene &scene) const
{
    if (parent && assetRoot) // a root of a geometry tree (R2i, MS§10)
        return parent->assetChildren;
    return parent ? parent->children : scene.roots();
}


// --- writes --------------------------------------------------------------------------------------

quint32 LiveScene::arena(QStringView s)
{
    const quint32 off = quint32(m_writeBytes.size());
    m_writeBytes.append(s.toUtf8());
    return off;
}

quint32 LiveScene::arena(const char *ptr, size_t len)
{
    const quint32 off = quint32(m_writeBytes.size());
    m_writeBytes.append(ptr, qsizetype(len));
    return off;
}

QString LiveScene::arenaText(quint32 off, quint32 len) const
{
    return QString::fromUtf8(m_writeBytes.constData() + off, qsizetype(len));
}

bool LiveScene::applyWrite(const PendingWrite &w)
{
    LiveNode *n = w.node;
    auto vec = [&](Vec3d &field) {
        if (field == w.v)
            return false;
        field = w.v;
        return true;
    };
    switch (w.kind) {
    case PendingWrite::Position:
        return vec(n->position);
    case PendingWrite::Rotation:
        return vec(n->rotation);
    case PendingWrite::Scaling:
        return vec(n->scaling);
    case PendingWrite::Center:
        return vec(n->center);
    case PendingWrite::RotationOrder: {
        const int order = std::clamp(int(w.d), 0, 5);
        if (n->rotationOrder == order)
            return false;
        n->rotationOrder = order;
        return true;
    }
    case PendingWrite::Active:
        if (n->active == (w.d != 0))
            return false;
        n->active = w.d != 0;
        return true;
    case PendingWrite::TextOverride: {
        // w.d: 1 set, 0 remove.
        std::optional<QString> t;
        if (w.d != 0)
            t = QString::fromUtf8(m_writeBytes.constData() + w.textOff, qsizetype(w.textLen));
        if (!n->geometry.isText() || n->geometry.displayText == t)
            return false;
        n->geometry.displayText = t;
        ++n->geometry.revision;
        geometryChanged(*n);
        return true;
    }
    case PendingWrite::CharEffect:
        if (w.textOff >= quint32(m_charWrites.size()))
            return false;
        return setCharFx(*n, w.index, m_charWrites[w.textOff].fields, m_charWrites[w.textOff].fx, m_charWrites[w.textOff].usedClear);
    case PendingWrite::CharEffectReset:
        return resetCharFx(*n);
    case PendingWrite::Alpha: {
        // SCEN.set_transform with OBC_TF_ALPHA (0 … 1): the container's alpha, switched on.
        const double a = std::clamp(w.d, 0.0, 1.0);
        if (n->alphaOn && n->alpha == a)
            return false;
        n->alphaOn = true;
        n->alpha = a;
        return true;
    }
    case PendingWrite::Text: {
        const QUtf8StringView text(m_writeBytes.constData() + w.textOff, qsizetype(w.textLen));
        if (!n->geometry.isText() || QAnyStringView::compare(QStringView(n->geometry.text), text) == 0)
            return false;
        n->geometry.text = text.toString();
        geometryChanged(*n);
        return true;
    }
    case PendingWrite::Skin: {
        QList<float> matrices(qsizetype(w.textLen / sizeof(float)));
        if (w.textLen)
            std::memcpy(matrices.data(), m_writeBytes.constData() + w.textOff, w.textLen);
        if (matrices == n->geometry.skin)
            return false;
        n->geometry.skin = std::move(matrices);
        skinChanged(*n);
        return true;
    }
    case PendingWrite::GeometryParam: {
        LiveGeometry &g = n->geometry;
        if (g.instance) {
            const int i = g.instance->pluginClass().paramIndexUtf8(m_writeBytes.constData() + w.nameOff, w.nameLen);
            if (g.instance->pluginClass().rawHostWrites()) {
                const InstanceRecord &p = *g.instance;
                if (i >= 0 && p.pluginClass().params[size_t(i)].numeric()) {
                    if (p.present(i) && p.numberAt(i) == w.d)
                        return false;
                    g.instance->setNumberAt(i, w.d);
                } else if (!g.instance->setExtraNumber(arenaText(w.nameOff, w.nameLen), w.d)) {
                    return false;
                }
                g.instance->touch();
                geometryChanged(*n);
                return true;
            }
            return i >= 0 ? setParamValue(*g.instance, i, w.d) : setParamValue(*g.instance, arenaText(w.nameOff, w.nameLen), w.d);
        }
        const QString name = arenaText(w.nameOff, w.nameLen);
        if (double *field = nullptr; textSpacingField(g, name, &field)) {
            if (*field == w.d)
                return false;
            *field = w.d;
            geometryChanged(*n);
            return true;
        }
        if (g.source != LiveGeometry::PluginGeometry || (g.params.hasNumber(name) && g.params.number(name, 0) == w.d))
            return false;
        g.params.setNumber(name, w.d);
        geometryChanged(*n);
        return true;
    }
    case PendingWrite::Param:
        return setParamValue(*w.plugin, w.index, w.d);
    case PendingWrite::ParamText:
        return setParamText(*w.plugin, w.index, arenaText(w.textOff, w.textLen));
    case PendingWrite::ParamColor: {
        InstanceRecord &p = *w.plugin;
        if (p.present(w.index) && p.colorAt(w.index) == w.color)
            return false;
        p.setColorAt(w.index, w.color);
        parameterChanged(p, w.index);
        return true;
    }
    case PendingWrite::Command: {
        QString e;
        const QString command = arenaText(w.textOff, w.textLen);
        if (!applyCommand(command, &e)) {
            // Commands the scene's own interpreter does not know (texture, material and
            // keyframe writes, SK-Q21) go to the command sink of the host that owns the scene.
            if (m_commandSink && m_commandSink(command))
                return true;
            warn(e);
            return false;
        }
        return true;
    }
    }
    return false;
}

// A raw value of a host-written geometry class (OBC_CLASS_RAW_HOST_WRITES): stored as
// given, as the built-in geometries' name-keyed values were (SKM§3.1).
bool LiveScene::setRawGeometryValue(LiveNode &n, const QString &name, double value)
{
    InstanceRecord &p = *n.geometry.instance;
    const int i = p.pluginClass().paramIndex(name);
    if (i >= 0 && p.pluginClass().params[size_t(i)].numeric()) {
        if (p.present(i) && p.numberAt(i) == value)
            return false;
        p.setNumberAt(i, value);
    } else if (!p.setExtraNumber(name, value)) {
        return false;
    }
    p.touch();
    return true;
}

// --- LiveScene: construction ----------------------------------------------------------------

LiveScene::LiveScene(codec::SceneDocument &doc, AssetLibrary *assets, const LiveOptions &options)
    : m_doc(doc), m_assets(assets), m_options(options)
{
    m_table = options.dataTable ? options.dataTable : std::make_shared<DataFieldTable>();
    pluginHost().addReloadListener(this);
    m_table->attach(this, m_options.dataGroup);
    for (const codec::ScenePlugin &sp : doc.scenePlugins) {
        const QString name = codec::fieldText(sp.name);
        if (auto p = instantiate(sp, OBC_KIND_SCENE_FUNCTION, nullptr, true))
            m_scenePlugins.push_back(std::move(p));
        else if (classifyUnimplemented(name) != UnimplementedClass::Neutral)
            approximate(QStringLiteral("scene plugin %1 not implemented").arg(name));
    }
    for (int i = 0; i < int(doc.containers.size()); ++i)
        m_roots.append(build(doc.containers[i], nullptr, i));

    // onLoad in tree order, then the inputs of every function plugin on the
    // scene as loaded (the reference of the gated modes).
    collectAnimation();
    reload();
    m_table->settled(this); // loaded: what an earlier host of this scene held is released (PC4C§10)
}

LiveScene::~LiveScene()
{
    pluginHost().removeReloadListener(this);
    m_table->detach(this);
    // Instances first (their destroy() may not see the scene, but the order is the tree's).
    m_slots.clear();
    for (auto &n : m_storage) {
        n->functions.clear();
        n->shader.reset();
        n->geometry.instance.reset();
    }
    m_scenePlugins.clear();
}

void LiveScene::reload()
{
    for (qsizetype i = 0; i < m_slots.size(); ++i)
        callLoad(*m_slots[i]);
    const QList<InstanceRecord *> &pass = passList();
    for (qsizetype i = 0; i < pass.size(); ++i)
        runPlugin(*pass[i], true, nullptr);
}

RenderEngine LiveScene::engine() const
{
    if (m_options.engine)
        return *m_options.engine;
    const auto &g = m_doc.globals;
    return g.renderEngine.present() && g.renderEngine.value >= 4 ? RenderEngine::V4 : RenderEngine::V3;
}

InstancePtr LiveScene::instantiate(const codec::ScenePlugin &stored, uint32_t kind, LiveNode *owner, bool function)
{
    const ClassRecord *cls = pluginHost().findClass(kind, codec::fieldText(stored.name));
    return cls ? instantiate(cls, &stored, owner, function) : InstancePtr();
}

InstancePtr LiveScene::instantiate(const ClassRecord *cls, const codec::ScenePlugin *stored, LiveNode *owner, bool function)
{
    InstancePtr p(new InstanceRecord(cls));
    pluginHost().instanceCreated(cls);
    if (stored) {
        // Stored values by name; undeclared ones are ignored, missing ones keep
        // their default (PL§3.1). Host-written classes keep every stored value
        // as the earlier name-keyed geometry values did.
        const PluginParams st = PluginParams::fromPlugin(*stored);
        if (cls->rawHostWrites()) {
            for (auto it = st.numbers().cbegin(); it != st.numbers().cend(); ++it) {
                const int i = cls->paramIndex(it.key());
                if (i >= 0 && cls->params[size_t(i)].numeric())
                    p->setNumberAt(i, it.value());
                else
                    p->setExtraNumber(it.key(), it.value());
            }
            for (auto it = st.texts().cbegin(); it != st.texts().cend(); ++it) {
                const int i = cls->paramIndex(it.key());
                if (i >= 0 && cls->params[size_t(i)].textual())
                    p->setTextAt(i, it.value());
                else
                    p->setExtraText(it.key(), it.value());
            }
            for (auto it = st.colors().cbegin(); it != st.colors().cend(); ++it) {
                const int i = cls->paramIndex(it.key());
                if (i >= 0 && cls->params[size_t(i)].isColor())
                    p->setColorAt(i, it.value());
                else
                    p->setExtraColor(it.key(), it.value());
            }
        } else {
            for (size_t i = 0; i < cls->params.size(); ++i) {
                const ParamInfo &d = cls->params[i];
                if (d.numeric() && st.hasNumber(d.name))
                    p->setNumberAt(int(i), st.number(d.name, d.def));
                else if (!d.numeric() && st.hasText(d.name)) {
                    if (d.textual())
                        p->setTextAt(int(i), st.text(d.name));
                    else
                        p->setExtraText(d.name, st.text(d.name));
                } else if (d.isColor() && st.hasColor(d.name))
                    p->setColorAt(int(i), st.color(d.name));
            }
        }
    }
    // Handle, owner, slot.
    size_t index = 0;
    while (index < m_byHandle.size() && m_byHandle[index])
        ++index;
    if (index == m_byHandle.size()) {
        m_byHandle.push_back(nullptr);
        m_handleGeneration.push_back(0);
    }
    m_byHandle[index] = p.get();
    p->handle = (quint64(m_handleGeneration[index]) << 32) | quint64(index + 1);
    p->owner = owner;
    p->stored = stored;
    p->function = function;
    // A deterministic random stream per instance (SKA§4.1): owner path, kind, class, slot.
    {
        QByteArray seed = (owner ? owner->treePath() : QStringLiteral("scene")).toUtf8() + '\0' + QByteArray::number(cls->kind) + '\0'
                        + cls->nameUtf8 + '\0' + QByteArray::number(int(owner ? owner->functions.size() : m_scenePlugins.size()));
        quint64 x = 1469598103934665603ull;
        for (char ch : seed) {
            x ^= quint8(ch);
            x *= 1099511628211ull;
        }
        for (uint64_t &r : p->rng) { // splitmix64
            x += 0x9E3779B97F4A7C15ull;
            quint64 z = x;
            z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
            z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
            r = z ^ (z >> 31);
        }
    }
    if (cls->cb.create && cls->alive()) {
        HostContext ctx = context(*p, false);
        void *self = nullptr;
        pluginhost::CallScope scope;
        const int sig = pluginhost::FaultGuard::run(cls->module, "create", [&] { self = cls->cb.create(&ctx); });
        if (sig)
            guard(*p, "create", OBC_OK, sig);
        else
            p->self = self;
    }
    m_slots.append(p.get());
    m_passDirty = true;
    return p;
}

namespace {

// The names a subscription / registration holds in the table: the base name and, for a path, the
// path itself (a structure's member, PB4K§9).
QStringList tableKeys(const QString &f)
{
    const QString base = DataFieldTable::baseOf(f);
    const qsizetype bracket = f.indexOf(u'[');
    const QString path = (bracket < 0 ? f : f.left(bracket)).trimmed();
    QStringList keys{base};
    if (path != base && !path.isEmpty())
        keys << path;
    return keys;
}

} // namespace

void LiveScene::removeInstance(InstanceRecord *p)
{
    if (!p)
        return;
    dataUnsubscribeAll(*p);
    shmUnsubscribeAll(*p);
    for (const QString &f : m_data.registrations.take(p))
        for (const QString &k : tableKeys(f))
            m_table->release(this, k);
    m_data.scoped.remove(p);
    m_charWriters.remove(p);
    m_slots.removeAll(p);
    m_passDirty = true;
    m_anims.removeIf([&](const Anim &a) { return a.plugin == p; });
    const size_t index = size_t(p->handle & 0xffffffffu);
    if (index >= 1 && index <= m_byHandle.size() && m_byHandle[index - 1] == p) {
        m_byHandle[index - 1] = nullptr;
        ++m_handleGeneration[index - 1];
    }
}

LiveNode *LiveScene::nodeOf(quint64 handle) const
{
    return handle >= 1 && handle <= m_storage.size() ? m_storage[size_t(handle - 1)].get() : nullptr;
}

InstanceRecord *LiveScene::instanceOf(quint64 handle) const
{
    const size_t index = size_t(handle & 0xffffffffu);
    if (index < 1 || index > m_byHandle.size())
        return nullptr;
    InstanceRecord *p = m_byHandle[index - 1];
    return p && p->handle == handle ? p : nullptr;
}

QSize LiveScene::textureImageSize(const LiveNode &n, const SceneContainer &c) const
{
    // Derived from the referenced image at load and on every re-read, never
    // stored (RP§13, S§8.2); AssetLibrary caches the size per image.
    if (c.texture && !c.texture->imageRef.present() && c.texture->liveChannel > 0)
        return live::resolution(c.texture->liveChannel); // a Live channel: its picture's size (LI§4.1)
    const QList<codec::AssetId> &refs = referencesOf(n);
    if (!m_assets || !c.texture || !c.texture->imageRef.present() || c.texture->imageRef.value >= quint32(refs.size()))
        return {};
    return m_assets->imageSize(refs[int(c.texture->imageRef.value)]);
}

const QList<codec::AssetId> &LiveScene::referencesOf(const LiveNode &n) const
{
    // An embedded tree (a merged geometry in the scene) indexes the scene's own link list.
    return n.assetOwner && n.assetOwner->geometry.source == LiveGeometry::Asset && n.assetOwner->assetModel
               ? n.assetOwner->assetModel->references
               : m_doc.references;
}

void LiveScene::setGeometryFromStored(LiveNode &n, const SceneContainer &c)
{
    LiveGeometry &g = n.geometry;
    if (!c.geometry) {
        // A classic texture without geometry: the file gets the kind-3 object
        // only when saved (RP§13); the native model holds just the texture.
        if (c.texture && c.texture->hasImage()) {
            g.source = LiveGeometry::ImageQuad;
            g.storedKind = codec::SceneGeometry::ImageQuad;
            g.imageSize = textureImageSize(n, c);
        }
        return;
    }
    const codec::SceneGeometry &sg = *c.geometry;
    g.on = !c.geometryActive.present() || c.geometryActive.value != 0;
    if (sg.kind == codec::SceneGeometry::AssetReference) {
        g.source = LiveGeometry::Asset;
        g.assetRef = sg.assetRef.value;
        return;
    }
    g.storedKind = sg.geometryKind.value;
    switch (sg.geometryKind.value) {
    case codec::SceneGeometry::Plugin:
        if (!sg.plugin)
            return;
        g.source = LiveGeometry::PluginGeometry;
        g.plugin = codec::fieldText(sg.plugin->name);
        // Every plugin geometry of a loaded class gets an instance (SKM§3.1);
        // without one the stored values are kept as data (opaque, NR§9.2).
        if (const ClassRecord *cls = pluginHost().findClass(OBC_KIND_GEOMETRY, g.plugin))
            g.instance = instantiate(cls, &*sg.plugin, &n, false);
        else
            g.params = PluginParams::fromPlugin(*sg.plugin);
        return;
    case codec::SceneGeometry::ClassicText:
        g.source = LiveGeometry::ClassicText;
        g.text = chopNewline(codec::fieldText(sg.classicText));
        if (sg.classicOrientation.present()) {
            g.horizontal = int(sg.classicOrientation.value[0]);
            g.vertical = int(sg.classicOrientation.value[1]);
        }
        g.fontRef = classicFontRef(sg.el, referencesOf(n), m_assets);
        if (g.fontRef >= 0)
            g.fontId = referencesOf(n)[g.fontRef];
        // Spacing and text box (RTS§1): whole-text values, from the default character record.
        if (const codec::Element *body = sg.el ? sg.el->path({0x0500, 0x0550}) : nullptr) {
            const auto number = [](const codec::Element *e, double fallback) {
                float v = float(fallback);
                if (const QByteArray p = e ? e->payload() : QByteArray(); p.size() >= 4)
                    std::memcpy(&v, p.constData(), 4);
                return double(v);
            };
            g.lineSpacing = number(body->child(0x0556), 0);
            const codec::Element *rec = body->path({0x0555, 0x0558});
            g.tracking = number(rec ? rec->child(0x0566) : nullptr, 0);
            g.wordSpacing = number(rec ? rec->child(0x056B) : nullptr, 0);
            const auto flag = [&](quint16 id, bool fallback) {
                const codec::Element *e = body->child(id);
                return e && e->payloadSize() >= 1 ? e->payload()[0] != 0 : fallback;
            };
            g.tboxActive = flag(0x0503, false);
            g.tboxScaling = !flag(0x057F, false); // stored inverted (RTS§1)
            g.tboxAny = flag(0x057B, false);
            g.tboxWidth = number(body->child(0x0504), 500);
            g.tboxHeight = number(body->child(0x0502), 500);
        }
        g.charFx = storedCharRecords(sg.el);
        g.storedCharFx = std::any_of(g.charFx.cbegin(), g.charFx.cend(), [](const CharFx &f) { return !f.neutral(); });
        if (!g.storedCharFx)
            g.charFx.clear();
        return;
    case codec::SceneGeometry::V4Text:
        g.source = LiveGeometry::V4Text;
        g.text = codec::fieldText(sg.text);
        v4TextFont(sg.el, &g);
        if (const QList<codec::AssetId> &refs = referencesOf(n); g.fontRef >= 0 && g.fontRef < refs.size())
            g.fontId = refs[g.fontRef];
        return;
    case codec::SceneGeometry::ImageQuad:
        g.source = LiveGeometry::ImageQuad;
        g.imageSize = textureImageSize(n, c);
        return;
    case codec::SceneGeometry::BuiltInRect:
        g.source = LiveGeometry::BuiltInRect;
        return;
    case codec::SceneGeometry::BuiltInQuad:
        g.source = LiveGeometry::BuiltInQuad;
        return;
    case codec::SceneGeometry::Merged:
    case codec::SceneGeometry::Imported:
        // An inline mesh (scene / FBX import) or a tree (AD§3, §3.5).
        g.source = sg.el ? LiveGeometry::Custom : LiveGeometry::Other;
        g.customElement = sg.el;
        return;
    default:
        g.source = LiveGeometry::Other;
        return;
    }
}

LiveNode *LiveScene::build(const SceneContainer &c, LiveNode *parent, int index, const LiveNode *assetOwner)
{
    m_storage.push_back(std::make_unique<LiveNode>());
    LiveNode *n = m_storage.back().get();
    n->handle = quint64(m_storage.size());
    m_order.append(n);
    n->source = &c;
    n->parent = parent;
    n->index = index;
    n->assetOwner = assetOwner ? assetOwner : parent ? parent->assetOwner : nullptr;
    readNode(*n);
    n->drawPath = parent ? parent->drawPath + u'/' + n->name : n->name;
    buildAssetNodes(*n);
    for (int i = 0; i < int(c.children.size()); ++i)
        n->children.append(build(c.children[i], n, i));
    return n;
}

void LiveScene::buildAssetNodes(LiveNode &n)
{
    // Merged / imported geometry (AD§3.3): the asset's containers are nodes
    // with their own geometry (meshes, plugins, texts), materials and
    // functions, drawn below n in place of n's geometry [I: R2i-6]. The same
    // for a tree embedded in the scene (MS§10), also inside another tree.
    const bool embedded = n.geometry.source == LiveGeometry::Custom;
    if ((n.geometry.source != LiveGeometry::Asset && !embedded) || (n.assetOwner && !embedded))
        return;
    auto model = geometryModel(n);
    if (!model || !model->tree())
        return;
    n.assetModel = model;
    const codec::Element *own = static_cast<const codec::Element *>(n.geometry.customElement);
    const bool live = embedded && own && own->child(0x7F07);
    const LiveNode *owner = n.assetOwner ? n.assetOwner : &n;
    for (int i = 0; i < int(model->containers.size()); ++i) {
        LiveNode *k = build(model->containers[i], &n, i, owner);
        k->assetRoot = true;
        n.assetChildren.append(k);
        if (live) {
            std::function<void(LiveNode *)> mark = [&](LiveNode *x) {
                x->assetAnimated = true;
                for (LiveNode *c : std::as_const(x->assetChildren))
                    mark(c);
                for (LiveNode *c : std::as_const(x->children))
                    mark(c);
            };
            mark(k);
        }
    }
}

void LiveScene::addAssetAnimations(LiveNode &owner)
{
    QSet<const void *> set;
    std::function<void(LiveNode *)> walk = [&](LiveNode *x) {
        if (x->assetAnimated) {
            addAnimations(*x);
            set.insert(x);
        }
        for (LiveNode *c : std::as_const(x->assetChildren))
            walk(c);
        for (LiveNode *c : std::as_const(x->children))
            walk(c);
    };
    for (LiveNode *k : std::as_const(owner.assetChildren))
        walk(k);
    for (InstanceRecord *p : std::as_const(m_slots))
        if (set.contains(p->owner))
            addAnimations(*p);
}

void LiveScene::dropAssetNodes(LiveNode &n)
{
    if (n.assetChildren.isEmpty())
        return;
    QList<LiveNode *> gone;
    std::function<void(LiveNode *)> collect = [&](LiveNode *k) {
        gone.append(k);
        for (LiveNode *c : std::as_const(k->assetChildren))
            collect(c);
        for (LiveNode *c : std::as_const(k->children))
            collect(c);
    };
    for (LiveNode *k : std::as_const(n.assetChildren))
        collect(k);
    const QSet<const void *> set(gone.cbegin(), gone.cend());
    QList<InstanceRecord *> mine;
    for (InstanceRecord *p : std::as_const(m_slots))
        if (set.contains(p->owner))
            mine.append(p);
    for (InstanceRecord *p : mine)
        removeInstance(p);
    m_anims.removeIf([&](const Anim &a) { return set.contains(a.node); });
    for (LiveNode *k : gone) {
        m_order.removeAll(k);
        m_meshes.remove(k);
        m_skinPoses.remove(k);
        m_models.remove(k);
        m_texts.remove(k);
        m_textBoxes.remove(k);
        k->functions.clear();
        k->shader.reset();
        k->geometry.instance.reset();
        k->active = false; // orphaned in m_storage (handles stay stable)
    }
    n.assetChildren.clear();
    n.assetModel.reset();
    m_passDirty = true;
}

void LiveScene::rebuildOrder()
{
    m_order.clear();
    std::function<void(LiveNode *)> walk = [&](LiveNode *n) {
        m_order.append(n);
        for (LiveNode *k : std::as_const(n->assetChildren))
            walk(k);
        for (LiveNode *k : std::as_const(n->children))
            walk(k);
    };
    for (LiveNode *r : std::as_const(m_roots))
        walk(r);
}

QString LiveScene::carryKey(const Anim &a) const
{
    const LiveNode *owner = a.node ? a.node : a.plugin ? ownerOf(*a.plugin) : nullptr;
    return QStringLiteral("%1|%2|%3|%4|%5|%6|%7")
        .arg(quintptr(owner))
        .arg(int(a.target))
        .arg(a.plugin ? QString::fromUtf8(a.plugin->pluginClass().nameUtf8) : QString())
        .arg(a.name, a.director)
        .arg(a.index)
        .arg(quint64(a.signature));
}

void LiveScene::carryTimes(const LiveNode &n)
{
    // Unchanged channels keep the time they were applied at: the values the node re-reads are
    // the interpreter's (with an unkeyed edit) and stay until their director's time changes.
    for (const Anim &a : std::as_const(m_anims))
        if (!std::isnan(a.lastTime) && (a.node == &n || (a.plugin && ownerOf(*a.plugin) == &n)))
            m_carriedTimes.insert(carryKey(a), a.lastTime);
}

void LiveScene::readNode(LiveNode &node)
{
    LiveNode *n = &node;
    carryTimes(*n);
    const SceneContainer &c = *n->source;
    n->name = c.nameText();
    const codec::SceneTransform &tf = c.transformCopy ? *c.transformCopy : c.transform; // slot 26 (S§6.2)
    n->position = vec(tf.position.value);
    n->rotation = vec(tf.rotation.value);
    n->scaling = tf.scaling.present() ? vec(tf.scaling.value) : Vec3d{1, 1, 1};
    n->center = -vec(tf.center.value);
    n->rotationOrder = c.rotationOrder.present() ? int(c.rotationOrder.value) : 0;
    n->active = !c.active.present() || c.active.value != 0;
    if (c.alpha && (!c.alphaActive.present() || c.alphaActive.value != 0)) {
        n->alphaOn = true;
        n->alpha = c.alpha->value.present() ? std::clamp(double(c.alpha->value.value), 0.0, 1.0) : 1.0;
    }
    setGeometryFromStored(*n, c);
    // EXTRUSION (PB4A§1): V3, and V4 as the OBC extension (PB4A§1.4).
    if (engine() == RenderEngine::V3 || m_options.v4Extrusion)
        n->geometry.extrusion = extrusionOf(c.el);
    for (const codec::ScenePlugin &f : c.functions) {
        const QString name = codec::fieldText(f.name);
        if (auto p = instantiate(f, OBC_KIND_CONTAINER_FUNCTION, n, true)) {
            n->functions.push_back(std::move(p));
            continue;
        }
        switch (classifyUnimplemented(name)) {
        case UnimplementedClass::Neutral:
            break;
        case UnimplementedClass::RenderEffect:
        case UnimplementedClass::PostEffect:
            approximate(QStringLiteral("function plugin %1 not implemented (changes the drawing)").arg(name));
            break;
        case UnimplementedClass::Layout:
            if (m_options.mode == PluginMode::Live || (m_options.mode == PluginMode::Animated && !f.channels.isEmpty()))
                approximate(QStringLiteral("function plugin %1 not implemented: stored state only").arg(name));
            break;
        }
    }
    if (c.shader) {
        const QString name = codec::fieldText(c.shader->name);
        n->shader = instantiate(*c.shader, OBC_KIND_SHADER, n, false);
        if (!n->shader && engine() == RenderEngine::V3)
            approximate(QStringLiteral("shader plugin %1 not implemented").arg(name));
    }
}

namespace {

// Whether two geometry states give the same mesh / text (the caches stay).
bool sameGeometryInputs(const LiveGeometry &a, const LiveGeometry &b)
{
    if (a.source != b.source || a.storedKind != b.storedKind || a.plugin != b.plugin || a.text != b.text
        || a.horizontal != b.horizontal || a.vertical != b.vertical || a.assetRef != b.assetRef || a.fontRef != b.fontRef || a.fontId != b.fontId
        || a.v4FontSize != b.v4FontSize || a.v4HAlign != b.v4HAlign || a.v4VAlign != b.v4VAlign || a.v4Wrap != b.v4Wrap
        || a.v4Adjustment != b.v4Adjustment
        || a.v4BoxWidth != b.v4BoxWidth || a.v4BoxHeight != b.v4BoxHeight || a.imageSize != b.imageSize
        || a.tracking != b.tracking || a.lineSpacing != b.lineSpacing || a.wordSpacing != b.wordSpacing
        || a.tboxActive != b.tboxActive || a.tboxAny != b.tboxAny || a.tboxScaling != b.tboxScaling
        || a.tboxWidth != b.tboxWidth || a.tboxHeight != b.tboxHeight
        || a.v4LineScale != b.v4LineScale || a.v4LineRel != b.v4LineRel || a.v4LineAbs != b.v4LineAbs
        || a.v4LetterRel != b.v4LetterRel || a.v4LetterAbs != b.v4LetterAbs
        || a.customElement != b.customElement || a.extrusion != b.extrusion
        || bool(a.instance) != bool(b.instance) || !(a.params == b.params))
        return false;
    return !a.instance || a.instance->sameValues(*b.instance);
}

} // namespace

void LiveScene::refreshValues(LiveNode &n)
{
    const SceneContainer &c = *n.source;
    const codec::SceneTransform &tf = c.transformCopy ? *c.transformCopy : c.transform; // slot 26 (S§6.2), as readNode
    n.position = vec(tf.position.value);
    n.rotation = vec(tf.rotation.value);
    n.scaling = tf.scaling.present() ? vec(tf.scaling.value) : Vec3d{1, 1, 1};
    n.center = -vec(tf.center.value);
    if (n.alphaOn && c.alpha)
        n.alpha = c.alpha->value.present() ? std::clamp(double(c.alpha->value.value), 0.0, 1.0) : 1.0;
}

void LiveScene::setGeometryParam(LiveNode &node, const QString &name, double value)
{
    PendingWrite w;
    w.kind = PendingWrite::GeometryParam;
    w.node = &node;
    w.d = value;
    const qsizetype mark = m_writeBytes.size();
    w.nameOff = arena(name);
    w.nameLen = quint32(m_writeBytes.size() - w.nameOff);
    applyWrite(w);
    m_writeBytes.truncate(mark);
}

void LiveScene::refresh(LiveNode &n)
{
    carryTimes(n);
    n.animTexture.reset();
    n.animWindowMask.reset();
    n.animV4Material.reset();
    ++n.animRevision;
    // The node's plugins, slots and animations are rebuilt from its
    // re-decoded container; its children and every other node stay.
    const QList<InstanceRecord *> mine = [&] {
        QList<InstanceRecord *> l;
        for (InstanceRecord *p : std::as_const(m_slots))
            if (p->owner == &n)
                l.append(p);
        return l;
    }();
    QSet<const ClassRecord *> charWriters; // classes whose per-character effects stay while they do
    for (InstanceRecord *p : mine)
        if (m_charWriters.remove(p))
            charWriters.insert(&p->pluginClass());
    // The gate's baseline is the scene as loaded: it outlives the instance, by class in slot order.
    QList<std::pair<const ClassRecord *, uint64_t>> baselines;
    for (InstanceRecord *p : mine)
        if (p->hasBaseline)
            baselines.append({&p->pluginClass(), p->baseline});
    for (InstanceRecord *p : mine)
        removeInstance(p);
    m_anims.removeIf([&](const Anim &a) { return a.node == &n; });
    LiveGeometry old = std::move(n.geometry);
    n.geometry = LiveGeometry{};
    n.functions.clear();
    n.shader.reset();
    n.alphaOn = false;
    n.alpha = 1;
    readNode(n);
    // Paths of the subtree (a rename).
    std::function<void(LiveNode &)> paths = [&](LiveNode &k) {
        k.drawPath = k.parent ? k.parent->drawPath + u'/' + k.name : k.name;
        for (LiveNode *c : k.children)
            paths(*c);
    };
    paths(n);
    // An embedded tree is rebuilt: its nodes point into the container decoded before.
    const bool embeddedTree = n.geometry.source == LiveGeometry::Custom && !n.assetChildren.isEmpty();
    if (!embeddedTree && sameGeometryInputs(old, n.geometry)) {
        n.geometry.revision = old.revision;
        n.geometry.generation = old.generation;
        const bool writerStays = std::any_of(n.functions.cbegin(), n.functions.cend(),
                                             [&](const InstancePtr &f) { return f && charWriters.contains(&f->pluginClass()); });
        if (!old.charFx.isEmpty() && n.geometry.charFx.isEmpty() && writerStays) {
            n.geometry.charFx = old.charFx; // a TFx state of the last pass stays until the next one
            n.geometry.charFxRevision = old.charFxRevision;
        } else {
            n.geometry.charFxRevision = old.charFxRevision + 1;
        }
    } else {
        n.geometry.generation = old.generation + 1;
        n.geometry.revision = old.revision; // readNode started again from 0: the next change would repeat a revision
        geometryChanged(n);
        if (!n.assetChildren.isEmpty() || n.geometry.source == LiveGeometry::Asset || n.geometry.source == LiveGeometry::Custom) {
            dropAssetNodes(n);
            buildAssetNodes(n);
            rebuildOrder();
            addAssetAnimations(n);
        }
    }
    addAnimations(n);
    for (InstanceRecord *s : std::as_const(m_slots))
        if (s->owner == &n) {
            addAnimations(*s);
            for (qsizetype i = 0; i < baselines.size(); ++i)
                if (baselines[i].first == &s->pluginClass()) {
                    s->baseline = baselines.takeAt(i).second;
                    s->hasBaseline = true;
                    break;
                }
        }
    m_refreshPending = true;
    if (m_refreshBatch == 0)
        endRefresh();
}

void LiveScene::endRefresh()
{
    if (m_refreshBatch > 0)
        --m_refreshBatch;
    if (m_refreshBatch > 0 || !m_refreshPending)
        return;
    m_refreshPending = false;
    // Slots in tree order (the function pass order, PL§3.3.2): scene plugins
    // first, then per container in pre-order, each container's own order kept.
    QHash<const LiveNode *, int> order;
    for (int i = 0; i < int(m_order.size()); ++i)
        order.insert(m_order[i], i);
    m_passDirty = true;
    std::stable_sort(m_slots.begin(), m_slots.end(), [&](const InstanceRecord *a, const InstanceRecord *b) {
        auto rank = [&](const InstanceRecord *p) { return p->owner ? order.value(static_cast<const LiveNode *>(p->owner)) : -1; };
        return rank(a) < rank(b);
    });
    // onLoad again, as a rebuilt host has it. The baselines stay those of the scene as loaded
    // (PL§2.1): a plugin added since has none, and live mode runs it without the gate.
    for (qsizetype i = 0; i < m_slots.size(); ++i)
        callLoad(*m_slots[i]);
    if (m_options.mode == PluginMode::Animated) {
        const QList<InstanceRecord *> &pass = passList();
        for (qsizetype i = 0; i < pass.size(); ++i)
            if (!pass[i]->hasBaseline)
                runPlugin(*pass[i], true, nullptr);
    }
}

// --- animation and the function pass ------------------------------------------------------

namespace {

// "POSITION*X" of a classic texture, "POSITION_UV*V" of a V4 material
// (S§12.3): 3·field + axis, -1 when not known.
int uvChannelField(const QString &property)
{
    static const QStringList fields{QStringLiteral("POSITION"), QStringLiteral("SCALING"), QStringLiteral("CENTER"), QStringLiteral("ROTATION"),
                                    QStringLiteral("POSITION_UV"), QStringLiteral("OFFSET_UV"), QStringLiteral("SCALE_UV")};
    const QString p = property.toUpper(), axis = p.section(u'*', 1);
    const int field = int(fields.indexOf(p.section(u'*', 0, 0)));
    const int a = axis == QLatin1String("X") || axis == QLatin1String("U") ? 0 : axis == QLatin1String("Y") || axis == QLatin1String("V") ? 1 : axis == QLatin1String("Z") ? 2 : -1;
    return field < 0 || a < 0 ? -1 : field * 3 + a;
}

template<typename F, typename O>
bool setAnimated(codec::Field<F> &f, O *owner, int axis, float value)
{
    if (f.present() && f.value[size_t(axis)] == value)
        return false;
    if (!f.present()) {
        // The element's default until now: the other axes keep it, not 0.
        f.el = owner->el;
    }
    f.value[size_t(axis)] = value;
    return true;
}

} // namespace

double LiveScene::channelTime(const SceneChannel &ch, double stageTime) const
{
    return SceneEvaluator::directorTime(m_doc, codec::fieldText(ch.director), stageTime);
}

void LiveScene::addAnimation(const SceneChannel &ch, int target, LiveNode *n, InstanceRecord *p)
{
    Anim a;
    a.channel = &ch;
    a.target = Anim::Target(target);
    a.node = n;
    a.plugin = p;
    a.name = codec::fieldText(ch.property);
    if (p)
        a.index = p->pluginClass().paramIndex(a.name);
    else if (a.target == Anim::Texture || a.target == Anim::V4Uv)
        a.index = uvChannelField(a.name);
    a.offset = channelTime(ch, 0); // director time = stage time + offset (RA§1)
    a.director = codec::fieldText(ch.director);
    a.directorSlot = int(m_directorPaths.indexOf(a.director));
    if (a.directorSlot < 0) {
        a.directorSlot = int(m_directorPaths.size());
        m_directorPaths.append(a.director);
    }
    a.prepared = std::make_shared<const PreparedChannel>(ch);
    if (ch.el) {
        QByteArray bytes;
        codec::ElementStream::serializeElement(*ch.el, bytes);
        a.signature = qHash(bytes);
    }
    if (!m_carriedTimes.isEmpty())
        a.lastTime = m_carriedTimes.value(carryKey(a), std::numeric_limits<double>::quiet_NaN());
    m_anims.append(a);
}

void LiveScene::addAnimations(LiveNode &node)
{
    LiveNode *n = &node;
    const SceneContainer &c = *n->source;
    const codec::SceneTransform &tf = c.transformCopy ? *c.transformCopy : c.transform;
    for (const SceneChannel &ch : tf.channels)
        addAnimation(ch, Anim::Transform, n, nullptr);
    for (const SceneChannel &ch : c.channels)
        if (codec::fieldText(ch.property).compare(QLatin1String("ACTIVE"), Qt::CaseInsensitive) == 0)
            addAnimation(ch, Anim::Active, n, nullptr);
    if (c.alpha && n->alphaOn)
        for (const SceneChannel &ch : c.alpha->channels)
            if (codec::fieldText(ch.property).compare(QLatin1String("ALPHA"), Qt::CaseInsensitive) == 0)
                addAnimation(ch, Anim::Alpha, n, nullptr);
    if (c.texture)
        for (const SceneChannel &ch : c.texture->channels)
            addAnimation(ch, Anim::Texture, n, nullptr);
    if (c.windowMask)
        for (const SceneChannel &ch : c.windowMask->channels)
            addAnimation(ch, Anim::WindowMask, n, nullptr);
    if (c.v4Material)
        for (const SceneChannel &ch : c.v4Material->channels)
            addAnimation(ch, Anim::V4Uv, n, nullptr);
    // Geometry values of opaque and host-written classes: stored as animated (SKM§3.1).
    const bool raw = !n->geometry.instance || n->geometry.instance->pluginClass().rawHostWrites();
    if (n->geometry.source == LiveGeometry::PluginGeometry && raw && c.geometry && c.geometry->plugin)
        for (const SceneChannel &ch : c.geometry->plugin->channels)
            addAnimation(ch, Anim::GeometryParam, n, nullptr);
}

void LiveScene::addAnimations(InstanceRecord &s)
{
    LiveNode *owner = static_cast<LiveNode *>(s.owner);
    if (owner && owner->geometry.instance.get() == &s && s.pluginClass().rawHostWrites())
        return; // GeometryParam channels (addAnimations(LiveNode &))
    if (s.stored)
        for (const SceneChannel &ch : static_cast<const codec::ScenePlugin *>(s.stored)->channels)
            addAnimation(ch, Anim::PluginParam, owner, &s);
}

void LiveScene::collectAnimation()
{
    // Every animated property once, with its target, director and decoded
    // keys, so that applyAnimation neither decodes nor walks directors per frame.
    // Unchanged channels keep their applied time across the rebuild (see readNode).
    for (const Anim &a : std::as_const(m_anims))
        if (!std::isnan(a.lastTime))
            m_carriedTimes.insert(carryKey(a), a.lastTime);
    m_anims.clear();
    // The nodes of a geometry asset's tree keep their stored values: their
    // channels name the asset's directors (0587), not the scene's [I: R2i-6].
    // A live merged tree (7F07, MS§10) names the scene's directors: animated.
    for (LiveNode *n : m_order)
        if (!n->assetOwner || n->assetAnimated)
            addAnimations(*n);
    for (InstanceRecord *s : std::as_const(m_slots))
        if (!s->owner || !static_cast<const LiveNode *>(s->owner)->assetOwner || static_cast<const LiveNode *>(s->owner)->assetAnimated)
            addAnimations(*s);
    m_carriedTimes.clear();
}

const QList<codec::LiveChannelSettings> &LiveScene::mediaChannels() const
{
    return m_mediaAnims.isEmpty() || m_mediaRevision != m_doc.globalsRevision ? m_doc.globals.live : m_media;
}

void LiveScene::prepareMediaAnimation()
{
    // The records' 0223 lists (CL§4.4): decoded again after every globals change.
    m_mediaRevision = m_doc.globalsRevision;
    m_mediaAnims.clear();
    m_media = m_doc.globals.live;
    static const char *const fields[] = {"POS_X",     "POS_Y",    "SIZE_X",   "SIZE_Y",   "CROP_LEFT", "CROP_RIGHT", "CROP_TOP",
                                         "CROP_BOTTOM", "CENTER_X", "CENTER_Y", "ALPHA",    "AUDIO_VOLUME", "PRIORITY"};
    for (int i = 0; i < m_media.size(); ++i) {
        const codec::LiveChannelSettings &m = m_media[i];
        if (!m.animation)
            continue;
        codec::Element *list = const_cast<codec::Element *>(m.animation);
        for (const codec::SceneChannel &ch : codec::decodeChannelList(list)) {
            if (ch.channelClass.value == codec::ClipChannelClass)
                continue;
            const QString prop = codec::fieldText(ch.property).toUpper();
            int field = -1;
            for (int f = 0; f < int(std::size(fields)); ++f)
                if (prop == QLatin1String(fields[f]))
                    field = f;
            if (field < 0 || ch.keys.isEmpty())
                continue;
            MediaAnim a;
            a.index = i;
            a.field = field;
            a.director = codec::fieldText(ch.director);
            a.prepared = std::make_shared<const PreparedChannel>(ch);
            m_mediaAnims.append(a);
        }
        if (m.kind == codec::MediaKind::Clip)
            for (const codec::ClipKeyChannel &c : codec::decodeClipKeyChannels(m.animation)) {
                if (c.keys.isEmpty())
                    continue;
                MediaAnim a;
                a.index = i;
                a.director = c.director;
                a.keys = c.keys;
                m_mediaAnims.append(a);
            }
    }
}

void LiveScene::applyMediaAnimation(const std::function<double(const QString &director)> &timeOf)
{
    if (m_mediaRevision != m_doc.globalsRevision)
        prepareMediaAnimation();
    if (m_mediaAnims.isEmpty())
        return;
    for (const MediaAnim &a : std::as_const(m_mediaAnims)) {
        codec::LiveChannelSettings &m = m_media[a.index];
        const double t = timeOf(a.director);
        if (a.field < 0) {
            // CL§4.3, OBC rule [I]: the clip frame is a function of the stage time.
            const codec::ClipKeyFrame f = codec::clipKeyFrameAt(a.keys, t);
            if (f.kind == codec::ClipKeyFrame::None)
                continue;
            live::StageClipDemand d;
            d.black = f.kind == codec::ClipKeyFrame::Black;
            d.clip = f.clip;
            d.clipTime = f.clipTime;
            live::stageClip(m.channel, d);
            continue;
        }
        const auto v = a.prepared->evaluate(t);
        if (!v)
            continue;
        const float x = float(v->kind == ChannelValue::Bool ? double(v->flag) : v->scalar);
        switch (a.field) {
        case 0: m.posX = x; break;
        case 1: m.posY = x; break;
        case 2: m.sizeX = x; break;
        case 3: m.sizeY = x; break;
        case 4: case 5: case 6: case 7: m.crop[size_t(a.field - 4)] = x; break;
        case 8: m.centerX = x; break;
        case 9: m.centerY = x; break;
        case 10: m.alpha = std::clamp(x, 0.f, 100.f); break;
        case 12: m.priority = qint32(std::lround(v->scalar)); break;
        default: break; // AUDIO_VOLUME: audio is out of scope
        }
    }
}

void LiveScene::applyAnimation(double t)
{
    // PL§3.3 step 1. Only values that change touch the caches.
    m_stageTime = t;
    applyMediaAnimation([&](const QString &director) { return SceneEvaluator::directorTime(m_doc, director, t); });
    for (Anim &a : m_anims) {
        const double at = t + a.offset - (a.node ? a.node->timeOffset : 0.0);
        if (at == a.lastTime)
            continue;
        a.lastTime = at;
        applyAnim(a, at);
    }
    // Path animations of plugins (SCEN v4, PathFinder PB4E§11) on the stage clock.
    for (LiveNode *n : m_order)
        if (n->pathAnimation)
            n->position = n->pathAnimation->at(t - n->timeOffset);
}

void LiveScene::applyAnimation(const QHash<QString, double> &directorTimes)
{
    // One lookup per director, not per channel.
    m_directorTimes.resize(m_directorPaths.size());
    for (qsizetype i = 0; i < m_directorPaths.size(); ++i) {
        const auto it = directorTimes.constFind(m_directorPaths[i]);
        m_directorTimes[i] = it != directorTimes.cend() ? *it : std::numeric_limits<double>::quiet_NaN();
    }
    for (Anim &a : m_anims) {
        const double t = m_directorTimes[a.directorSlot];
        const double at = (std::isnan(t) ? a.offset : t) - (a.node ? a.node->timeOffset : 0.0);
        if (at == a.lastTime)
            continue;
        a.lastTime = at;
        applyAnim(a, at);
    }
    applyMediaAnimation([&](const QString &director) {
        const auto it = directorTimes.constFind(director);
        return it != directorTimes.cend() ? *it : SceneEvaluator::directorTime(m_doc, director, 0);
    });
    const auto main = directorTimes.constFind(QString());
    const double t = main != directorTimes.cend() ? *main : m_stageTime; // the main director (path "") [I]
    for (LiveNode *n : m_order)
        if (n->pathAnimation)
            n->position = n->pathAnimation->at(t - n->timeOffset);
}

void LiveScene::applyAnim(const Anim &a, double channelTime)
{
    const auto v = a.prepared->evaluate(channelTime);
    if (!v)
        return;
    LiveNode *n = a.node;
    switch (a.target) {
    case Anim::Transform:
    {
        Vec3d *to = v->kind == ChannelValue::Position ? &n->position : v->kind == ChannelValue::Rotation ? &n->rotation
                  : v->kind == ChannelValue::Scaling  ? &n->scaling
                                                      : nullptr;
        if (to) {
            if (v->axes & 1)
                to->x = v->vector.x;
            if (v->axes & 2)
                to->y = v->vector.y;
            if (v->axes & 4)
                to->z = v->vector.z;
        }
        break;
    }
    case Anim::Active:
        if (v->kind == ChannelValue::Bool)
            n->active = v->flag;
        break;
    case Anim::Alpha:
        if (v->kind == ChannelValue::Float)
            n->alpha = std::clamp(v->scalar / 100.0, 0.0, 1.0); // keys hold percent (S§12.4)
        break;
    case Anim::Texture: {
        if (v->kind != ChannelValue::Float || a.index < 0 || !n->source->texture)
            break;
        if (!n->animTexture)
            n->animTexture = *n->source->texture;
        codec::SceneTexture &t = *n->animTexture;
        const float x = float(v->scalar);
        const int axis = a.index % 3;
        bool changed = false;
        switch (a.index / 3) {
        case 0: changed = axis < 2 && setAnimated(t.position, &t, axis, x); break;
        case 1:
            if (axis < 2) {
                if (!t.scale.present())
                    t.scale.value = {1, 1};
                changed = setAnimated(t.scale, &t, axis, x);
            }
            break;
        case 2: changed = axis < 2 && setAnimated(t.center, &t, axis, x); break;
        case 3: changed = setAnimated(t.rotation, &t, axis, x); break;
        default: break;
        }
        n->animRevision += changed;
        break;
    }
    case Anim::WindowMask: {
        if (v->kind != ChannelValue::Float || !n->source->windowMask)
            break;
        if (!n->animWindowMask)
            n->animWindowMask = *n->source->windowMask;
        codec::SceneContainer::WindowMask &w = *n->animWindowMask;
        float *f = a.name.compare(QLatin1String("WIDTH"), Qt::CaseInsensitive) == 0 ? &w.width
                   : a.name.compare(QLatin1String("HEIGHT"), Qt::CaseInsensitive) == 0 ? &w.height
                   : a.name.compare(QLatin1String("X"), Qt::CaseInsensitive) == 0 ? &w.x
                   : a.name.compare(QLatin1String("Y"), Qt::CaseInsensitive) == 0 ? &w.y : nullptr;
        if (f && *f != float(v->scalar)) {
            *f = float(v->scalar);
            ++n->animRevision;
        }
        break;
    }
    case Anim::V4Uv: {
        if (v->kind == ChannelValue::Color && n->source->v4Material) {
            // FX§8.2: split colour channels of a PBR material.
            const bool base = a.name.compare(QLatin1String("BASE_COLOR"), Qt::CaseInsensitive) == 0;
            if (!base && a.name.compare(QLatin1String("EMISSIVE_COLOR"), Qt::CaseInsensitive) != 0)
                break;
            if (!n->animV4Material)
                n->animV4Material = *n->source->v4Material;
            codec::SceneV4Material &m = *n->animV4Material;
            codec::Field<codec::Vec4> &f = base ? m.baseColor : m.emissiveColor;
            bool changed = false;
            for (int i = 0; i < 4; ++i)
                if (v->axes & (1u << i)) {
                    if (!f.present() && i == 3)
                        f.value[3] = 1;
                    changed = setAnimated(f, &m, i, float(v->color[i])) || changed;
                }
            n->animRevision += changed;
            break;
        }
        if (v->kind != ChannelValue::Float || a.index < 0 || !n->source->v4Material)
            break;
        if (!n->animV4Material)
            n->animV4Material = *n->source->v4Material;
        codec::SceneV4Material &m = *n->animV4Material;
        const float x = float(v->scalar);
        const int axis = a.index % 3;
        bool changed = false;
        if (axis < 2) {
            switch (a.index / 3) {
            case 4: changed = setAnimated(m.positionUV, &m, axis, x); break;
            case 5: changed = setAnimated(m.offsetUV, &m, axis, x); break;
            case 6:
                if (!m.scaleUV.present())
                    m.scaleUV.value = {1, 1};
                changed = setAnimated(m.scaleUV, &m, axis, x);
                break;
            default: break;
            }
        }
        n->animRevision += changed;
        break;
    }
    case Anim::GeometryParam:
        if (v->kind == ChannelValue::Float || v->kind == ChannelValue::Int) {
            if (n->geometry.instance) {
                if (setRawGeometryValue(*n, a.name, v->scalar))
                    geometryChanged(*n);
            } else if (!(n->geometry.params.hasNumber(a.name) && n->geometry.params.number(a.name, 0) == v->scalar)) {
                n->geometry.params.setNumber(a.name, v->scalar);
                geometryChanged(*n);
            }
        }
        break;
    case Anim::PluginParam:
        // Plugin parameters (PL§3.1): set from their channel before the pass.
        if (v->kind == ChannelValue::Float || v->kind == ChannelValue::Int) {
            if (a.index >= 0)
                setParamValue(*a.plugin, a.index, v->scalar);
            else
                setParamValue(*a.plugin, a.name, v->scalar);
        } else if (v->kind == ChannelValue::Bool) {
            if (a.index >= 0)
                setParamValue(*a.plugin, a.index, v->flag ? 1 : 0);
            else
                setParamValue(*a.plugin, a.name, v->flag ? 1 : 0);
        }
        break;
    }
}

HostContext LiveScene::context(InstanceRecord &s, bool buffer, int changeSet)
{
    HostContext ctx;
    ctx.instance = &s;
    ctx.sink = this;
    ctx.scene = this;
    ctx.self = static_cast<LiveNode *>(s.owner);
    ctx.ownerNode = ctx.self ? ctx.self->handle : 0;
    ctx.domain = OBC_DOMAIN_RENDER;
    ctx.engine = engine() == RenderEngine::V4 ? OBC_ENGINE_V4 : OBC_ENGINE_V3;
    ctx.mode = m_options.mode == PluginMode::Off ? OBC_MODE_OFF : (m_options.mode == PluginMode::Animated ? OBC_MODE_ANIMATED : OBC_MODE_LIVE);
    ctx.buffer = buffer;
    ctx.changeSet = changeSet;
    return ctx;
}

// The result of a callback (SK§7.4): a fault quarantines the module, three failures in a row suspend
// the instance until its parameters change.
bool LiveScene::guard(InstanceRecord &p, const char *callback, OBCResult result, int signal)
{
    const ClassRecord &c = p.pluginClass();
    if (signal) {
        pluginHost().quarantine(*c.module, QString::fromLatin1(callback), signal);
        approximate(QStringLiteral("plugin %1 not available (module %2 quarantined after a fault in %3)").arg(c.name, c.module->id, QLatin1String(callback)));
        return false;
    }
    if (result == OBC_OK) {
        p.failures = 0;
        return true;
    }
    if (++p.failures >= 3 && !p.suspended) {
        p.suspended = true;
        p.suspendedRevision = p.revision();
        approximate(QStringLiteral("plugin %1 failed: %2").arg(c.name, p.failMessage.empty() ? QStringLiteral("error %1").arg(result)
                                                                                            : QString::fromStdString(p.failMessage)));
    }
    return false;
}

bool LiveScene::callLoad(InstanceRecord &p)
{
    const ClassRecord &c = p.pluginClass();
    if (!c.cb.on_load || !c.alive())
        return false;
    HostContext ctx = context(p, false);
    OBCResult r = OBC_OK;
    pluginhost::CallScope scope;
    const int sig = pluginhost::FaultGuard::run(c.module, "on_load", [&] { r = c.cb.on_load(&ctx, p.self); });
    return guard(p, "on_load", r, sig);
}

void LiveScene::callButton(InstanceRecord &p, int index)
{
    const ClassRecord &c = p.pluginClass();
    if (!c.cb.on_button || !c.alive() || index < 0)
        return;
    HostContext ctx = context(p, false);
    OBCResult r = OBC_OK;
    pluginhost::CallScope scope;
    const int sig = pluginhost::FaultGuard::run(c.module, "on_button", [&] { r = c.cb.on_button(&ctx, p.self, uint32_t(index)); });
    guard(p, "on_button", r, sig);
}

std::vector<OBCGuiFlags> LiveScene::guiStatus(InstanceRecord &p)
{
    const ClassRecord &c = p.pluginClass();
    if (!c.cb.gui_status || !c.alive())
        return {};
    std::vector<OBCGuiFlags> flags(c.params.size(), OBCGuiFlags{1, 1, 1, 0});
    HostContext ctx = context(p, false);
    pluginhost::CallScope scope;
    pluginhost::FaultGuard::run(c.module, "gui_status", [&] { c.cb.gui_status(&ctx, p.self, flags.data()); });
    return flags;
}

bool LiveScene::runPlugin(InstanceRecord &s, bool baselineOnly, int *changes)
{
    const ClassRecord &c = s.pluginClass();
    if (!c.cb.execute || !c.alive())
        return false;
    if (s.suspended) {
        if (s.revision() == s.suspendedRevision)
            return false;
        s.suspended = false; // its parameters changed: try again
        s.failures = 0;
        s.slowFrames = 0;
    }
    HostContext ctx = context(s, true, InstanceRecord::ForExecute);
    m_writes.clear(); // keeps its capacity: no allocation per run once warm
    m_writeBytes.truncate(0); // keeps the capacity (clear() would free it)
    m_charWrites.clear();
    ctx.writes = &m_writes;
    const quint64 revision = s.revision();
    ctx.record(&revision, sizeof revision);
    OBCResult r = OBC_OK;
    const uint64_t t0 = pluginhost::ticks();
    int sig = 0;
    {
        pluginhost::CallScope scope(true);
        sig = pluginhost::FaultGuard::run(c.module, "execute", [&] { r = c.cb.execute(&ctx, s.self); });
    }
    const uint64_t elapsedTicks = pluginhost::ticks() - t0;
    s.lastExecuteNs = uint64_t(double(elapsedTicks) / pluginhost::ticksPerNs());
    const uint64_t elapsed = s.lastExecuteNs;
    s.clearChanged(InstanceRecord::ForExecute);
    if (!guard(s, "execute", r, sig))
        return false; // the writes of a failed callback are dropped
    // A callback that blocks the thread (SK§7.4.5): suspended after three slow frames.
    if (elapsed > 50'000'000ull) {
        if (++s.slowFrames >= 3 && !s.suspended) {
            s.suspended = true;
            s.suspendedRevision = s.revision();
            approximate(QStringLiteral("plugin %1 failed: execute over 50 ms in 3 frames").arg(c.name));
        }
    } else {
        s.slowFrames = 0;
    }
    s.lastReads = ctx.reads;
    if (baselineOnly) {
        s.baseline = ctx.reads;
        s.hasBaseline = true;
        return false;
    }
    // Animated: only when the inputs differ from the scene as loaded. Live:
    // always, except when the inputs include a system-font text measurement,
    // which would move the stored (engine) result (PMS§3) [I].
    const bool gated = m_options.mode == PluginMode::Animated
                    || (m_options.mode == PluginMode::Live && ctx.textMeasured);
    s.lastGated = gated && s.hasBaseline && ctx.reads == s.baseline;
    if (s.lastGated)
        return false;
    if (ctx.textMeasured)
        approximate(QStringLiteral("%1 measured a text laid out with a system font (RX§1.3)").arg(c.name));
    bool any = false;
    // Applying a write may run other plugins' callbacks (and their writes go
    // through applyWrite at once), so iterate over a stable copy-free index.
    for (qsizetype i = 0; i < m_writes.size(); ++i) {
        const PendingWrite w = m_writes[i];
        if (applyWrite(w)) {
            any = true;
            if (changes)
                ++*changes;
        }
    }
    return any;
}

int LiveScene::runFunctionPass()
{
    if (m_options.mode == PluginMode::Off)
        return 0;
    int changes = 0;
    // Slots are in tree order: a container's plugins in their stored order,
    // then its children (PL§3.3.2).
    const QList<InstanceRecord *> &pass = passList();
    m_frameClock = 0; // one wall-clock reading per pass (SKA§16)
    for (qsizetype i = 0; i < pass.size(); ++i)
        runPlugin(*pass[i], false, &changes);
    // DATA v2 (ABI 1.8): the field writes of the pass, in call order; a changed value is a change.
    const QList<std::pair<QString, QString>> deferred = std::exchange(m_data.deferred, {});
    for (const auto &[f, v] : deferred) {
        const std::optional<QString> old = m_table->value(f);
        if (m_table->accepts(f, v) && old != v)
            ++changes;
    }
    if (!deferred.isEmpty())
        dataStore(deferred);
    return changes;
}

qint64 LiveScene::wallClockNs()
{
    if (m_frameClock == 0)
        m_frameClock = m_wallClock.value_or(qint64(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::system_clock::now().time_since_epoch()).count()));
    return m_frameClock;
}


const QList<InstanceRecord *> &LiveScene::passList()
{
    if (m_passDirty) {
        m_pass.clear();
        for (InstanceRecord *p : std::as_const(m_slots))
            if (p->function)
                m_pass.append(p);
        m_passDirty = false;
    }
    return m_pass;
}

int LiveScene::settle(int maxPasses)
{
    int total = 0;
    for (int i = 0; i < maxPasses; ++i) {
        const int c = runFunctionPass();
        total += c;
        if (c == 0)
            break;
    }
    return total;
}

void LiveScene::prepareFrame(bool animate, double stageTime)
{
    if (animate)
        applyAnimation(stageTime);
    settle();
}

// --- parameters ----------------------------------------------------------------------------------

LiveNode *LiveScene::ownerOf(const InstanceRecord &p) const
{
    return static_cast<LiveNode *>(p.owner);
}

bool LiveScene::setParamValue(InstanceRecord &p, int index, double value)
{
    const ParamInfo &d = p.pluginClass().params[size_t(index)];
    if (!d.numeric()) {
        // Not a number parameter: kept by name, as the name-keyed values did.
        if (!p.setExtraNumber(d.name, value))
            return false;
        parameterChanged(p, -1);
        return true;
    }
    // Clamped to the declared range (FLOAT, INT, sliders); whole numbers for
    // INT / RADIO / LIST, RADIO within its items, BOOL as 0 / 1 (PL§3.1).
    const bool ranged = d.type == OBC_PARAM_FLOAT || d.type == OBC_PARAM_INT || d.type == OBC_PARAM_SLIDER_FLOAT
                     || d.type == OBC_PARAM_SLIDER_INT;
    if (ranged && d.hasRange() && !(d.flags & OBC_PF_NO_CLAMP))
        value = std::clamp(value, d.min, d.max);
    if (d.type == OBC_PARAM_INT || d.type == OBC_PARAM_RADIO || d.type == OBC_PARAM_LIST || d.type == OBC_PARAM_SLIDER_INT
        || d.type == OBC_PARAM_DROPDOWN || d.type == OBC_PARAM_STORED_DROPDOWN || d.type == OBC_PARAM_HLIST)
        value = std::round(value);
    if (d.type == OBC_PARAM_RADIO || (d.type == OBC_PARAM_STORED_DROPDOWN && !(d.flags & OBC_PF_NO_CLAMP)))
        value = std::clamp(value, 0.0, double(std::max<qsizetype>(1, d.items.size()) - 1)); // no items: 0 (PB4H§11)
    else if (d.type == OBC_PARAM_STORED_DROPDOWN)
        value = std::max(value, 0.0); // a list the plugin fills (Presets selected_preset, PC3§11)
    if (d.type == OBC_PARAM_BOOL)
        value = value == 1 ? 1 : 0; // only exactly 1 is true: 2 and −1 read back 0 [V PB4C§0, PB4A§1.2]
    if (p.present(index) && p.numberAt(index) == value)
        return false;
    p.setNumberAt(index, value);
    parameterChanged(p, index);
    return true;
}

bool LiveScene::setParamValue(InstanceRecord &p, const QString &name, double value)
{
    const int i = p.pluginClass().paramIndex(name);
    if (i >= 0)
        return setParamValue(p, i, value);
    if (!p.setExtraNumber(name, value))
        return false;
    parameterChanged(p, -1);
    return true;
}

bool LiveScene::setParamText(InstanceRecord &p, int index, const QString &value)
{
    const ParamInfo &d = p.pluginClass().params[size_t(index)];
    if (!d.textual()) {
        if (p.hasText(d.name) && p.text(d.name) == value)
            return false;
        p.setExtraText(d.name, value);
        parameterChanged(p, -1);
        return true;
    }
    if (p.present(index) && p.textAt(index) == value)
        return false;
    p.setTextAt(index, value);
    parameterChanged(p, index);
    return true;
}

bool LiveScene::setParamText(InstanceRecord &p, const QString &name, const QString &value)
{
    const int i = p.pluginClass().paramIndex(name);
    if (i >= 0)
        return setParamText(p, i, value);
    if (p.hasText(name) && p.text(name) == value)
        return false;
    p.setExtraText(name, value);
    parameterChanged(p, -1);
    return true;
}

bool LiveScene::notifyParamChanged(const LiveNode &n, const QString &plugin, const QString &param)
{
    InstanceRecord *p = function(n, plugin);
    const int i = p ? p->pluginClass().paramIndex(param) : -1;
    if (i < 0)
        return false;
    parameterChanged(*p, i);
    return true;
}

void LiveScene::parameterChanged(InstanceRecord &p, int index)
{
    if (!p.handle || !instanceOf(p.handle))
        return; // not hosted by this scene
    const ClassRecord &c = p.pluginClass();
    if (index >= 0 && c.cb.on_param_changed && c.alive()) {
        HostContext ctx = context(p, false);
        OBCResult r = OBC_OK;
        pluginhost::CallScope scope;
        const int sig = pluginhost::FaultGuard::run(c.module, "on_param_changed", [&] { r = c.cb.on_param_changed(&ctx, p.self, uint32_t(index)); });
        guard(p, "on_param_changed", r, sig);
    }
    p.touch();
    LiveNode *owner = ownerOf(p);
    if (owner && owner->geometry.instance.get() == &p)
        geometryChanged(*owner);
}

void LiveScene::setContainerParam(InstanceRecord &p, const QString &name, const LiveNode *target)
{
    setParamText(p, name, target ? QStringLiteral("CONTAINER|") + target->treePath() : QString());
}

InstanceRecord *LiveScene::function(const LiveNode &n, const QString &plugin) const
{
    for (const auto &f : n.functions)
        if (f->pluginClass().name == plugin)
            return f.get();
    return nullptr;
}

// --- queries -------------------------------------------------------------------------------------

void LiveScene::geometryChanged(const LiveNode &n)
{
    const_cast<LiveNode &>(n).geometry.revision++;
    if (m_options.asyncGeometry)
        if (auto it = m_meshes.constFind(&n); it != m_meshes.cend() && *it)
            m_lastMeshes.insert(&n, *it);
    m_meshes.remove(&n);
    m_skinPoses.remove(&n);
    m_models.remove(&n);
    if (n.geometry.instance && n.geometry.instance->pluginClass().pure())
        m_changedGeometry.append(&n);
    m_textBoxes.remove(&n);
    m_texts.remove(&n);
    m_extruded.remove(&n);
    m_textMeshes.remove(&n);
}

void LiveScene::skinChanged(const LiveNode &n)
{
    // Only the skinned result depends on the bone matrices: the decoded model,
    // the plugin's or asset's base mesh and its extrusion stay cached (a skin
    // written every frame re-decoded the whole geometry asset per frame).
    LiveGeometry &g = const_cast<LiveNode &>(n).geometry;
    const bool extrusionCurrent = m_extruded.contains(&n) && m_extruded.value(&n).revision == g.revision;
    g.revision++; // plugins that read the geometry see a new revision (HostServices)
    if (extrusionCurrent)
        m_extruded[&n].revision = g.revision; // the extrusion is of the unskinned base: still valid
    m_skinPoses.remove(&n); // the mesh before skinning (m_meshes) stays
}

std::shared_ptr<const TextGeometry> LiveScene::textGeometry(const LiveNode &n) const
{
    if (auto it = m_texts.constFind(&n); it != m_texts.cend())
        return it.value();
    std::shared_ptr<const TextGeometry> t;
    if (n.geometry.isText())
        t = sharedText(textOptions(n.geometry, referencesOf(n), m_assets));
    m_texts.insert(&n, t);
    return t;
}

bool LiveScene::textStandIn(const LiveNode &n) const
{
    if (!n.geometry.isText())
        return false;
    if (auto t = textGeometry(n))
        return t->approximate;
    return !textOptions(n.geometry, referencesOf(n), m_assets).font;
}

bool LiveScene::imageHasAlpha(const QImage &img) const
{
    if (auto it = m_imageAlpha.constFind(img.cacheKey()); it != m_imageAlpha.cend())
        return it.value();
    bool alpha = false;
    if (img.hasAlphaChannel()) {
        const QImage rgba = img.format() == QImage::Format_RGBA8888 ? img : img.convertToFormat(QImage::Format_RGBA8888);
        for (int y = 0; y < rgba.height() && !alpha; ++y) {
            const uchar *line = rgba.constScanLine(y);
            for (int x = 0; x < rgba.width(); ++x)
                if (line[4 * x + 3] != 255) {
                    alpha = true;
                    break;
                }
        }
    }
    m_imageAlpha.insert(img.cacheKey(), alpha);
    return alpha;
}

namespace {
QByteArray pureKey(const InstanceRecord &p);
} // namespace

std::shared_ptr<const GeometryModel> LiveScene::geometryModel(const LiveNode &n) const
{
    const LiveGeometry &g = n.geometry;
    if (g.source != LiveGeometry::Asset && g.source != LiveGeometry::Custom)
        return {};
    if (auto it = m_models.constFind(&n); it != m_models.cend())
        return it.value();
    std::shared_ptr<const GeometryModel> model;
    if (g.source == LiveGeometry::Asset) {
        if (const QList<codec::AssetId> &refs = referencesOf(n); m_assets && g.assetRef < quint32(refs.size()))
            model = m_assets->geometry(refs[g.assetRef]);
    } else if (n.source && n.source->geometry && n.source->geometry->el) {
        model = buildGeometryModel(n.source->geometry->el);
    }
    m_models.insert(&n, model);
    return model;
}

std::shared_ptr<const Mesh> LiveScene::drawMesh(const LiveNode &n, std::shared_ptr<const SkinPose> *pose) const
{
    std::shared_ptr<const Mesh> mesh = unskinnedMesh(n);
    if (pose)
        pose->reset();
    const LiveGeometry &g = n.geometry;
    if (!pose || !mesh || g.skin.isEmpty() || mesh->skinBones.isEmpty())
        return mesh;
    // One pose object per mesh and set of matrices: its CPU copy and the renderers' GPU
    // copies are made once however often it is asked for.
    std::shared_ptr<const SkinPose> &cached = m_skinPoses[&n];
    if (!cached || cached->base != mesh || cached->matrices.constData() != g.skin.constData()
        || cached->matrices.size() != g.skin.size()) {
        auto made = std::make_shared<SkinPose>();
        made->base = mesh;
        made->matrices = g.skin;
        cached = std::move(made);
    }
    *pose = cached;
    return mesh;
}

std::shared_ptr<const Mesh> LiveScene::geometryMesh(const LiveNode &n) const
{
    std::shared_ptr<const SkinPose> pose;
    std::shared_ptr<const Mesh> mesh = drawMesh(n, &pose);
    return pose ? pose->deformed() : mesh;
}

std::shared_ptr<const Mesh> LiveScene::unskinnedMesh(const LiveNode &n) const
{
    if (auto it = m_meshes.constFind(&n); it != m_meshes.cend())
        return it.value();
    std::shared_ptr<const Mesh> mesh;
    const LiveGeometry &g = n.geometry;
    switch (g.source) {
    case LiveGeometry::PluginGeometry:
        if (g.instance && m_options.asyncGeometry && g.instance->pluginClass().pure() && g.instance->pluginClass().alive()) {
            // A worker may be building this geometry's new mesh: the previous one until it is done.
            const QByteArray key = pureKey(*g.instance);
            if (auto it = m_pureMeshes.constFind(key); it != m_pureMeshes.cend()) {
                mesh = *it;
            } else if (auto done = collectBuild(key)) {
                mesh = done;
            } else if (m_pendingBuilds.contains(key)) {
                if (auto last = m_lastMeshes.value(&n))
                    return last; // not cached: asked again next frame
                mesh = buildInstanceMesh(*g.instance, n);
            } else {
                mesh = buildInstanceMesh(*g.instance, n);
            }
            m_lastMeshes.remove(&n);
        } else if (g.instance)
            mesh = buildInstanceMesh(*g.instance, n);
        else if (g.plugin == QLatin1String("QUAD") || g.plugin == QLatin1String("RECT"))
            mesh = std::make_shared<Mesh>(); // built-ins: a fresh one draws nothing (RP§11)
        break;
    case LiveGeometry::ImageQuad:
        mesh = std::make_shared<Mesh>(imageQuad(g.imageSize));
        break;
    case LiveGeometry::BuiltInRect: {
        Mesh q = imageQuad();
        for (MeshVertex &v : q.vertices) {
            v.px += 50;
            v.py += 50;
        }
        mesh = std::make_shared<Mesh>(std::move(q));
        break;
    }
    case LiveGeometry::Asset:
    case LiveGeometry::Custom:
        if (auto model = geometryModel(n))
            mesh = model->mesh;
        break;
    default:
        break;
    }
    if (mesh && g.extrusion
        && (g.source == LiveGeometry::PluginGeometry || g.source == LiveGeometry::Asset || g.source == LiveGeometry::Custom))
        mesh = extruded(n, mesh, nullptr);
    m_meshes.insert(&n, mesh);
    return mesh;
}

// The EXTRUSION of a flat mesh (PB4A§1.3); 3D meshes stay as they are (PB4A§1.3 item 1).
std::shared_ptr<const Mesh> LiveScene::extruded(const LiveNode &n, const std::shared_ptr<const Mesh> &base, const QList<int> *groups,
                                                const QList<int> **outGroups) const
{
    const LiveGeometry &g = n.geometry;
    if (!g.extrusion || !base || !isFlatMesh(*base))
        return base;
    auto it = m_extruded.find(&n);
    if (it == m_extruded.end() || it->base != base.get() || it->revision != g.revision) {
        DerivedMesh d;
        d.base = base.get();
        d.revision = g.revision;
        QString note;
        if (auto m = extrudeMesh(*base, *g.extrusion, groups, &d.groups, &note))
            d.mesh = std::make_shared<const Mesh>(std::move(*m));
        else
            d.mesh = base;
        if (engine() == RenderEngine::V4)
            const_cast<LiveScene *>(this)->approximate(QStringLiteral("EXTRUSION in a V4 scene: OBC extension active (PB4A§1.4)"));
        it = m_extruded.insert(&n, std::move(d));
    }
    if (outGroups)
        *outGroups = &it->groups;
    return it->mesh;
}

QList<TextChar> LiveScene::textChars(const LiveNode &n) const
{
    if (auto t = textGeometry(n))
        return t->chars;
    return {};
}

namespace {

// Per-character effects on a text mesh (PB4A§2.2, §2.6) [I]: about the anchor point
// (origin − anchor offset), size × scale, rotation X then Y then Z (degrees), then the
// offset (or the absolute origin, UseAbsolute); FG alpha / colour multiply the vertex colour.
Mesh applyCharEffects(const Mesh &in, const QList<int> &vertexChar, const QList<TextChar> &chars, const QList<CharFx> &fx, bool *tinted)
{
    Mesh out = in;
    *tinted = false;
    struct Prepared {
        bool transform = false, tint = false;
        Mat4d m;
        Mat4d normal;
        std::array<float, 4> color{1, 1, 1, 1};
    };
    QList<Prepared> prep(fx.size());
    for (qsizetype i = 0; i < fx.size() && i < chars.size(); ++i) {
        const CharFx &f = fx[i];
        Prepared &p = prep[i];
        // UseEffect (ABI 1.4): a vertex effect's record (TFxColorPerVertex / TFxVertexExplode, PB4D§11–12)
        // draws its transform and colour without the per-channel bits, which the original leaves clear [V].
        const bool effect = f.used & CharFx::UseEffect;
        if ((f.used & (CharFx::UseTransform | CharFx::UseAbsolute)) || f.size != 1
            || (effect && (f.position != std::array<double, 3>{0, 0, 0} || f.rotation != std::array<double, 3>{0, 0, 0}))) {
            const TextChar &c = chars[i];
            const Vec3d origin{c.x, c.y, 0};
            const Vec3d anchor = origin - Vec3d{f.anchorOffset[0], f.anchorOffset[1], f.anchorOffset[2]};
            const Vec3d s{f.scale[0] * f.size, f.scale[1] * f.size, f.scale[2] * f.size};
            const Mat4d rs = localMatrix({0, 0, 0}, {f.rotation[0], f.rotation[1], f.rotation[2]}, s, {0, 0, 0}, RotationOrder::XYZ);
            Vec3d target = anchor + Vec3d{f.position[0], f.position[1], f.position[2]};
            if (f.used & CharFx::UseAbsolute)
                target = Vec3d{f.position[0], f.position[1], f.position[2]} - (origin - anchor);
            p.m = Mat4d::translation(target) * rs * Mat4d::translation(-anchor);
            const Vec3d inv{s.x != 0 ? 1 / s.x : 0, s.y != 0 ? 1 / s.y : 0, s.z != 0 ? 1 / s.z : 0};
            p.normal = localMatrix({0, 0, 0}, {f.rotation[0], f.rotation[1], f.rotation[2]}, inv, {0, 0, 0}, RotationOrder::XYZ);
            p.transform = true;
        }
        if ((f.used & (CharFx::UseAlphaFg | CharFx::UseColorFg)) || (effect && f.color[0] != 0)) {
            if ((f.used & CharFx::UseColorFg) || (effect && f.color[0] != 0)) {
                const quint32 c = f.color[0];
                // An effect record's colour carries its alpha byte (TFxColorPerVertex "Color use Alpha").
                p.color = {float((c >> 24) & 0xff) / 255, float((c >> 16) & 0xff) / 255, float((c >> 8) & 0xff) / 255,
                           effect && !(f.used & CharFx::UseColorFg) ? float(c & 0xff) / 255 : 1.0f};
            }
            if (f.used & CharFx::UseAlphaFg)
                p.color[3] = float(std::clamp(f.alpha[0] / 100.0, 0.0, 1.0));
            p.tint = true;
        }
    }
    for (qsizetype v = 0; v < out.vertices.size() && v < vertexChar.size(); ++v) {
        const int ci = vertexChar[v];
        if (ci < 0 || ci >= prep.size())
            continue;
        const Prepared &p = prep[ci];
        MeshVertex &x = out.vertices[v];
        if (p.transform) {
            const Vec3d q = p.m.mapPoint({x.px, x.py, x.pz});
            x.px = float(q.x);
            x.py = float(q.y);
            x.pz = float(q.z);
            Vec3d nn = p.normal.mapVector({x.nx, x.ny, x.nz});
            const double l = nn.length();
            if (l > 0)
                nn = nn * (1 / l);
            x.nx = float(nn.x);
            x.ny = float(nn.y);
            x.nz = float(nn.z);
            if (v < out.tangents.size()) {
                const Vec3d t = p.m.mapVector({out.tangents[v][0], out.tangents[v][1], out.tangents[v][2]});
                out.tangents[v] = {float(t.x), float(t.y), float(t.z)};
            }
        }
        if (p.tint) {
            x.r *= p.color[0];
            x.g *= p.color[1];
            x.b *= p.color[2];
            x.a *= p.color[3];
            *tinted = true;
            if (x.a < 1)
                out.vertexAlpha = true;
        }
    }
    out.cachedKey = 0;
    return out;
}

} // namespace

std::shared_ptr<const Mesh> LiveScene::textMesh(const LiveNode &n) const
{
    const auto t = textGeometry(n);
    if (!t)
        return nullptr;
    const LiveGeometry &g = n.geometry;
    std::shared_ptr<const Mesh> mesh(t, &t->mesh);
    const QList<int> *groups = &t->vertexChar;
    if (g.extrusion)
        mesh = extruded(n, mesh, &t->vertexChar, &groups);
    const bool any = std::any_of(g.charFx.cbegin(), g.charFx.cend(), [](const CharFx &f) { return !f.neutral(); });
    if (!any)
        return mesh;
    auto it = m_textMeshes.find(&n);
    if (it != m_textMeshes.end() && it->base == mesh.get() && it->revision == g.charFxRevision)
        return it->mesh;
    DerivedMesh d;
    d.base = mesh.get();
    d.revision = g.charFxRevision;
    bool tinted = false;
    Mesh m = applyCharEffects(*mesh, *groups, t->chars, g.charFx, &tinted);
    m.vertexTint = tinted;
    m.note = mesh->note;
    d.mesh = std::make_shared<const Mesh>(std::move(m));
    return m_textMeshes.insert(&n, std::move(d))->mesh;
}

bool LiveScene::setCharFx(LiveNode &n, int index, quint32 fields, const CharFx &fx, quint32 usedClear)
{
    LiveGeometry &g = n.geometry;
    if (!g.isText() || index < 0)
        return false;
    const qsizetype count = std::max<qsizetype>(textChars(n).size(), index + 1);
    if (g.charFx.size() < count)
        g.charFx.resize(count);
    CharFx &c = g.charFx[index];
    const CharFx before = c;
    if (fields & OBC_CHARFX_SCALE)
        c.scale = fx.scale;
    if (fields & OBC_CHARFX_POSITION)
        c.position = fx.position;
    if (fields & OBC_CHARFX_ROTATION)
        c.rotation = fx.rotation;
    if (fields & OBC_CHARFX_SIZE)
        c.size = fx.size;
    if (fields & OBC_CHARFX_ANCHOR) {
        c.anchor = fx.anchor;
        c.anchorOffset = fx.anchorOffset;
    }
    if (fields & OBC_CHARFX_ALPHA_FG)
        c.alpha[0] = fx.alpha[0];
    if (fields & OBC_CHARFX_ALPHA_BG)
        c.alpha[1] = fx.alpha[1];
    if (fields & OBC_CHARFX_COLOR_FG)
        c.color[0] = fx.color[0];
    if (fields & OBC_CHARFX_COLOR_BG)
        c.color[1] = fx.color[1];
    if (fields & OBC_CHARFX_SHADOW)
        c.shadow = fx.shadow;
    if (fields & OBC_CHARFX_USED)
        c.used = (c.used & ~usedClear) | fx.used;
    if (c == before)
        return false;
    ++g.charFxRevision;
    return true;
}

bool LiveScene::resetCharFx(LiveNode &n)
{
    LiveGeometry &g = n.geometry;
    if (g.charFx.isEmpty())
        return false;
    g.charFx.clear();
    ++g.charFxRevision;
    return true;
}

namespace {

// The cache key of a pure geometry: its class and every value (SK§5.2.3).
QByteArray pureKey(const InstanceRecord &p)
{
    QByteArray k;
    const quint64 cls = p.pluginClass().handle;
    k.append(reinterpret_cast<const char *>(&cls), sizeof cls);
    const OBCParamBlock *b = p.block();
    for (uint32_t i = 0; i < b->count; ++i) {
        const ParamInfo &d = p.pluginClass().params[i];
        if (d.textual()) {
            k.append(b->values[i].s.ptr, qsizetype(b->values[i].s.len));
            k.append('\0');
        } else if (d.isColor()) {
            k.append(reinterpret_cast<const char *>(&b->values[i].color), sizeof(OBCColor));
        } else {
            k.append(reinterpret_cast<const char *>(&b->values[i].f), sizeof(double));
        }
    }
    return k;
}

} // namespace

std::shared_ptr<const Mesh> LiveScene::buildInstanceMesh(InstanceRecord &p, const LiveNode &n) const
{
    const ClassRecord &c = p.pluginClass();
    auto *self = const_cast<LiveScene *>(this);
    if (!c.alive()) {
        if (c.module && c.module->quarantined)
            self->approximate(QStringLiteral("plugin %1 not available (module %2 quarantined after a fault)").arg(c.name, c.module->id));
        return {};
    }
    QByteArray key;
    if (c.pure()) {
        key = pureKey(p);
        if (auto it = m_pureMeshes.constFind(key); it != m_pureMeshes.cend())
            return *it;
    }
    HostContext ctx;
    if (!c.pure())
        ctx = self->context(p, false);
    OBCGeomInput in{};
    in.struct_size = sizeof in;
    in.params = p.block(InstanceRecord::ForBuild);
    in.self = c.pure() ? nullptr : p.self;
    in.ctx = c.pure() ? nullptr : &ctx;
    std::optional<Mesh> built = buildWithClass(c, in, n.drawPath);
    p.clearChanged(InstanceRecord::ForBuild);
    if (!built) {
        if (c.module && c.module->quarantined)
            self->approximate(QStringLiteral("plugin %1 not available (module %2 quarantined after a fault)").arg(c.name, c.module->id));
        else
            self->guard(p, "build_geometry", OBC_ERR_GENERIC, 0);
        return {};
    }
    if (built->vertexCount() > MaxPluginVertices) {
        self->approximate(QStringLiteral("plugin %1 built %2 vertices (over %3): drawn empty").arg(c.name).arg(built->vertexCount()).arg(MaxPluginVertices));
        built = Mesh{};
    }
    auto mesh = std::make_shared<const Mesh>(std::move(*built));
    if (c.pure()) {
        if (m_pureMeshes.size() > 4096)
            m_pureMeshes.clear();
        m_pureMeshes.insert(key, mesh);
    }
    return mesh;
}

// A worker build of asyncGeometry: its own copy of the values (the scene may change them meanwhile).
struct LiveScene::AsyncBuild {
    const ClassRecord *cls = nullptr;
    QString where;
    std::vector<OBCValue> values;
    std::vector<QByteArray> strings;
    OBCParamBlock block{};
    std::optional<Mesh> mesh;
    std::atomic<bool> done{false};
};

std::shared_ptr<const Mesh> LiveScene::collectBuild(const QByteArray &key) const
{
    auto it = m_pendingBuilds.find(key);
    if (it == m_pendingBuilds.end() || !(*it)->done.load(std::memory_order_acquire))
        return {};
    std::shared_ptr<const Mesh> mesh;
    if ((*it)->mesh && (*it)->mesh->vertexCount() <= MaxPluginVertices) {
        mesh = std::make_shared<const Mesh>(std::move(*(*it)->mesh));
        if (m_pureMeshes.size() > 4096)
            m_pureMeshes.clear();
        m_pureMeshes.insert(key, mesh);
    }
    m_pendingBuilds.erase(it);
    return mesh;
}

void LiveScene::prebuildMeshes() const
{
    // Changed pure geometry (geometryChanged since the last call), built on workers: with
    // asyncGeometry the frame does not wait (finished builds are collected here and on
    // demand); otherwise fork-join.
    if (m_options.asyncGeometry)
        for (auto it = m_pendingBuilds.begin(); it != m_pendingBuilds.end();) {
            if (!it.value()->done.load(std::memory_order_acquire)) {
                ++it;
                continue;
            }
            const QByteArray key = it.key();
            ++it;
            collectBuild(key);
        }
    QList<const LiveNode *> todo;
    for (const LiveNode *n : std::as_const(m_changedGeometry)) {
        const LiveGeometry &g = n->geometry;
        if (g.source != LiveGeometry::PluginGeometry || !g.instance || !g.instance->pluginClass().pure() || !g.instance->pluginClass().alive()
            || m_meshes.contains(n))
            continue;
        if (m_options.asyncGeometry) {
            if (const auto it = m_submitted.constFind(n); it != m_submitted.cend() && *it == g.revision)
                continue; // its build is running
            m_submitted.insert(n, g.revision);
        }
        todo.append(n);
    }
    m_changedGeometry.clear();
    if (todo.isEmpty() || (!m_options.asyncGeometry && todo.size() < 2))
        return;
    struct Job {
        const LiveNode *node;
        QByteArray key;
        std::optional<Mesh> mesh;
    };
    std::vector<Job> jobs;
    QSet<QByteArray> keys;
    for (const LiveNode *n : todo) {
        QByteArray key = pureKey(*n->geometry.instance);
        if (m_pureMeshes.contains(key) || keys.contains(key) || m_pendingBuilds.contains(key))
            continue;
        keys.insert(key);
        jobs.push_back({n, std::move(key), std::nullopt});
    }
    if (m_options.asyncGeometry) {
        // One batch: a few workers pull the builds in turn (one task per worker, not per build).
        struct Batch {
            std::vector<std::shared_ptr<AsyncBuild>> builds;
            std::atomic<size_t> next{0};
        };
        auto batch = std::make_shared<Batch>();
        batch->builds.reserve(jobs.size());
        for (Job &j : jobs) {
            const InstanceRecord &p = *j.node->geometry.instance;
            auto b = std::make_shared<AsyncBuild>();
            b->cls = &p.pluginClass();
            b->where = j.node->drawPath;
            const OBCParamBlock *src = p.block();
            b->values.assign(src->values, src->values + src->count);
            for (uint32_t i = 0; i < src->count; ++i)
                if (b->cls->params[i].textual()) {
                    if (b->strings.empty())
                        b->strings.resize(src->count);
                    b->strings[i] = QByteArray(src->values[i].s.ptr, qsizetype(src->values[i].s.len));
                    b->values[i].s.ptr = b->strings[i].constData();
                }
            b->block = *src;
            b->block.values = b->values.data();
            b->block.changed = nullptr;
            b->block.nodes = nullptr;
            m_pendingBuilds.insert(j.key, b);
            batch->builds.push_back(std::move(b));
        }
        const int workers = std::min<int>(int(batch->builds.size()), std::max(1, QThreadPool::globalInstance()->maxThreadCount() - 1));
        for (int w = 0; w < workers; ++w)
            QThreadPool::globalInstance()->start([batch] {
                for (size_t i; (i = batch->next.fetch_add(1)) < batch->builds.size();) {
                    AsyncBuild &b = *batch->builds[i];
                    OBCGeomInput in{};
                    in.struct_size = sizeof in;
                    in.params = &b.block;
                    b.mesh = buildWithClass(*b.cls, in, b.where);
                    b.done.store(true, std::memory_order_release);
                }
            });
        return;
    }
    if (jobs.size() < 2)
        return;
    buildInParallel(jobs.size(), [&](size_t i) {
        const InstanceRecord &p = *jobs[i].node->geometry.instance;
        OBCGeomInput in{};
        in.struct_size = sizeof in;
        in.params = p.block();
        jobs[i].mesh = buildWithClass(p.pluginClass(), in, jobs[i].node->drawPath);
    });
    for (Job &j : jobs)
        if (j.mesh && j.mesh->vertexCount() <= MaxPluginVertices) {
            if (m_pureMeshes.size() > 4096)
                m_pureMeshes.clear();
            m_pureMeshes.insert(j.key, std::make_shared<const Mesh>(std::move(*j.mesh)));
        }
}

std::optional<StageBinding> LiveScene::shaderStage(const LiveNode &n)
{
    if (!n.shader || !n.shaderOn)
        return std::nullopt;
    InstanceRecord &p = *n.shader;
    const ClassRecord &c = p.pluginClass();
    if (!m_options.classicShaderGuess && m_options.guessedShaders.contains(c.name))
        return std::nullopt;
    const uint32_t engineBit = engine() == RenderEngine::V4 ? OBC_ENGINE_V4 : OBC_ENGINE_V3;
    if (c.enginesEffective && !(c.enginesEffective & engineBit))
        return std::nullopt; // classic shaders have no effect in V4 (PSH) [V]
    if (!c.alive() || !c.cb.shade || (p.suspended && p.revision() == p.suspendedRevision))
        return std::nullopt;
    p.suspended = false;
    HostContext ctx = context(p, false, InstanceRecord::ForShade);
    OBCStageParams out{};
    out.struct_size = sizeof out;
    obc_bool on = 0;
    int sig = 0;
    {
        pluginhost::CallScope scope(true);
        sig = pluginhost::FaultGuard::run(c.module, "shade", [&] { on = c.cb.shade(&ctx, p.self, &out); });
    }
    p.clearChanged(InstanceRecord::ForShade);
    if (!guard(p, "shade", OBC_OK, sig) || !on)
        return std::nullopt;
    StageBinding b;
    b.stageClass = &c;
    std::copy(std::begin(out.uniforms), std::end(out.uniforms), b.uniforms.begin());
    b.textureCount = int(std::min<uint32_t>(out.texture_count, 4));
    for (int k = 0; k < b.textureCount; ++k) {
        b.textures[size_t(k)] = stageImage(out.images[k].h);
        b.samplers[size_t(k)] = out.samplers[k];
    }
    b.scope = out.scope;
    return b;
}

// The draw-time hooks of a node: its own function plugins, then (ABI 1.1,
// OBC_CLASS_ADJUST_CHILDREN) those of its parent that ask for every child (SK-Q16).
template<typename F> void LiveScene::forHooks(const LiveNode &n, F &&call)
{
    for (const auto &f : n.functions)
        call(*f);
    if (n.parent)
        for (const auto &f : n.parent->functions)
            if (f->pluginClass().flags & OBC_CLASS_ADJUST_CHILDREN)
                call(*f);
}

void LiveScene::adjustMatrix(const LiveNode &n, Mat4d &local)
{
    forHooks(n, [&](InstanceRecord &f) {
        const ClassRecord &c = f.pluginClass();
        if (!c.cb.adjust_matrix || !c.alive())
            return;
        HostContext ctx = context(f, false);
        OBCMat4 m;
        std::copy(local.m.begin(), local.m.end(), m.m);
        pluginhost::CallScope scope(true);
        if (const int sig = pluginhost::FaultGuard::run(c.module, "adjust_matrix", [&] { c.cb.adjust_matrix(&ctx, f.self, OBCNode{n.handle}, &m); })) {
            guard(f, "adjust_matrix", OBC_OK, sig);
            return;
        }
        std::copy(std::begin(m.m), std::end(m.m), local.m.begin());
    });
}

void LiveScene::adjustAlpha(const LiveNode &n, double &alpha)
{
    forHooks(n, [&](InstanceRecord &f) {
        const ClassRecord &c = f.pluginClass();
        if (!c.cb.adjust_alpha || !c.alive())
            return;
        HostContext ctx = context(f, false);
        double a = alpha;
        pluginhost::CallScope scope(true);
        if (const int sig = pluginhost::FaultGuard::run(c.module, "adjust_alpha", [&] { c.cb.adjust_alpha(&ctx, f.self, OBCNode{n.handle}, &a); })) {
            guard(f, "adjust_alpha", OBC_OK, sig);
            return;
        }
        alpha = a;
    });
}

bool LiveScene::adjustColor(const LiveNode &n, std::array<float, 4> &color)
{
    if (engine() == RenderEngine::V4)
        return false; // the colour hooks act in the classic pipeline only [V PB4C§4, PB4C-Q4]
    bool any = false;
    forHooks(n, [&](InstanceRecord &f) {
        const ClassRecord &c = f.pluginClass();
        if (!c.cb.adjust_color || !c.alive())
            return;
        HostContext ctx = context(f, false);
        OBCColor col{color[0], color[1], color[2], color[3]};
        pluginhost::CallScope scope(true);
        if (const int sig = pluginhost::FaultGuard::run(c.module, "adjust_color", [&] { c.cb.adjust_color(&ctx, f.self, OBCNode{n.handle}, &col); })) {
            guard(f, "adjust_color", OBC_OK, sig);
            return;
        }
        if (col.r != color[0] || col.g != color[1] || col.b != color[2] || col.a != color[3]) {
            color = {col.r, col.g, col.b, col.a};
            any = true;
        }
    });
    return any;
}

bool LiveScene::adjustTexture(const LiveNode &n, std::array<double, 6> &affine)
{
    bool any = false;
    forHooks(n, [&](InstanceRecord &f) {
        const ClassRecord &c = f.pluginClass();
        if (!c.cb.adjust_texture || !c.alive())
            return;
        HostContext ctx = context(f, false);
        double a[6];
        std::copy(affine.begin(), affine.end(), a);
        pluginhost::CallScope scope(true);
        if (const int sig = pluginhost::FaultGuard::run(c.module, "adjust_texture", [&] { c.cb.adjust_texture(&ctx, f.self, OBCNode{n.handle}, a); })) {
            guard(f, "adjust_texture", OBC_OK, sig);
            return;
        }
        std::copy(std::begin(a), std::end(a), affine.begin());
        any = true;
    });
    return any;
}

quint64 LiveScene::textureHookState(const LiveNode &n) const
{
    quint64 h = 0;
    for (const auto &f : n.functions)
        if (f->pluginClass().cb.adjust_texture || f->pluginClass().cb.adjust_color)
            h = h * 1099511628211ull + f->revision() + 1;
    // The colour hooks of the parent's child-adjusting functions (CFxColor, ABI 1.3) re-colour the
    // drawing when their parameters change.
    if (n.parent)
        for (const auto &f : n.parent->functions)
            if ((f->pluginClass().flags & OBC_CLASS_ADJUST_CHILDREN) && f->pluginClass().cb.adjust_color)
                h = h * 1099511628211ull + f->revision() + 7;
    return h;
}

BoundingBox LiveScene::geometryBox(const LiveNode &n, bool *textMeasured) const
{
    if (n.boxOverride)
        return *n.boxOverride; // a plugin's box (SCEN.set_box_override, BoundingBox PB4E§1)
    const LiveGeometry &g = n.geometry;
    if (!g.on || g.source == LiveGeometry::None)
        return {};
    if (g.isText()) {
        if (textMeasured)
            *textMeasured = true;
        auto it = m_textBoxes.constFind(&n);
        if (it == m_textBoxes.cend()) {
            BoundingBox b = measureText(textOptions(g, referencesOf(n), m_assets));
            if (g.extrusion && b.valid) {
                // The layout box grown by the extruded outline (PB4A§1.3: left / right /
                // bottom by the bevel, the top only where the glyphs reach above it).
                if (auto t = textGeometry(n)) {
                    const QList<int> *groups = nullptr;
                    if (auto m = extruded(n, std::shared_ptr<const Mesh>(t, &t->mesh), &t->vertexChar, &groups))
                        unite(b, m->bounds());
                }
            }
            it = m_textBoxes.insert(&n, b);
        }
        return it.value();
    }
    if (!n.assetChildren.isEmpty()) {
        // A merged / imported tree (AD§3.4: BOUNDING_BOX of the geometry container).
        BoundingBox b;
        for (const LiveNode *k : n.assetChildren)
            if (k->active)
                unite(b, transformBox(box(*k, nullptr, textMeasured), k->localMatrix()));
        return b;
    }
    // A plugin's own box (OBCCallbacks.bounding_box, SKA§7: 2DRibbon with Show Spline off keeps
    // the ribbon's box without a mesh); false = the box of the built mesh.
    if (g.source == LiveGeometry::PluginGeometry && g.instance && g.instance->pluginClass().cb.bounding_box
        && g.instance->pluginClass().alive()) {
        InstanceRecord &p = *g.instance;
        const ClassRecord &c = p.pluginClass();
        HostContext ctx;
        if (!c.pure())
            ctx = const_cast<LiveScene *>(this)->context(p, false);
        OBCGeomInput in{};
        in.struct_size = sizeof in;
        in.params = p.block();
        in.self = c.pure() ? nullptr : p.self;
        in.ctx = c.pure() ? nullptr : &ctx;
        OBCBox box{};
        obc_bool own = 0;
        pluginhost::FaultGuard::run(c.module, "bounding_box", [&] { own = c.cb.bounding_box(&in, &box); });
        if (own && box.valid) {
            BoundingBox b;
            b.add(box.min[0], box.min[1], box.min[2]);
            b.add(box.max[0], box.max[1], box.max[2]);
            return b;
        }
    }
    const auto mesh = geometryMesh(n);
    if (!mesh)
        return {};
    // Plugins ask for subtree boxes every frame (Grid, Justifier…): a mesh's
    // bounds are computed once (meshes are immutable; the entry keeps it alive).
    auto it = m_meshBoxes.constFind(mesh.get());
    if (it == m_meshBoxes.cend()) {
        if (m_meshBoxes.size() > 8192)
            m_meshBoxes.clear();
        it = m_meshBoxes.insert(mesh.get(), {mesh, mesh->bounds()});
    }
    return it->second;
}

BoundingBox LiveScene::box(const LiveNode &n, const LiveNode *exclude, bool *textMeasured) const
{
    BoundingBox b;
    if (n.active)
        b = geometryBox(n, textMeasured);
    for (const LiveNode *k : n.children) {
        if (k == exclude || !k->active)
            continue;
        unite(b, transformBox(box(*k, exclude, textMeasured), k->localMatrix()));
    }
    return b;
}

LiveNode *LiveScene::findByName(const QString &name) const
{
    for (LiveNode *n : m_order)
        if (n->name == name)
            return n;
    return nullptr;
}

LiveNode *LiveScene::findByPath(const QString &path) const
{
    const QStringList parts = path.split(u'/', Qt::SkipEmptyParts);
    const QList<LiveNode *> *list = &m_roots;
    LiveNode *found = nullptr;
    for (const QString &part : parts) {
        found = nullptr;
        for (LiveNode *n : *list)
            if (n->name == part) {
                found = n;
                break;
            }
        if (!found)
            return nullptr;
        list = &found->children;
    }
    return found;
}

LiveNode *LiveScene::findByTreePath(const QString &ref, const LiveNode *context) const
{
    QString r = ref.trimmed();
    if (r.startsWith(QLatin1String("CONTAINER|")))
        r = r.mid(10);
    QStringList parts = r.split(u'/', Qt::SkipEmptyParts);
    if (parts.isEmpty() || parts.takeFirst() != QLatin1String("T0"))
        return nullptr;
    auto walk = [&](const QList<LiveNode *> *list) -> LiveNode * {
        LiveNode *found = nullptr;
        for (const QString &part : parts) {
            bool ok = false;
            const int i = part.toInt(&ok) - 1; // 1-based (S§8.5)
            if (!ok || i < 0 || i >= list->size())
                return nullptr;
            found = (*list)[i];
            list = found->children.isEmpty() && !found->assetChildren.isEmpty() ? &found->assetChildren : &found->children;
        }
        return found;
    };
    // Inside a merged geometry Viz stores the paths relative to the geometry's tree: a
    // VertexSkin's Root `T0/1/2` is the 2nd child of the tree's 1st root (MS-6).
    for (const LiveNode *x = context; x; x = x->parent)
        if (x->assetRoot && x->parent) {
            if (LiveNode *n = walk(&x->parent->assetChildren))
                return n;
            break;
        }
    return walk(&m_roots);
}
namespace {
quint64 textHash(const char *text, size_t len, quint64 kind)
{
    quint64 h = 1469598103934665603ull ^ kind;
    for (size_t i = 0; i < len; ++i) {
        h ^= static_cast<unsigned char>(text[i]);
        h *= 1099511628211ull;
    }
    return h;
}
} // namespace

void LiveScene::approximateUtf8(const char *text, size_t len)
{
    const quint64 h = textHash(text, len, 1);
    if (m_reported.contains(h))
        return;
    m_reported.insert(h);
    approximate(QString::fromUtf8(text, qsizetype(len)));
}

void LiveScene::warnUtf8(const char *text, size_t len)
{
    const quint64 h = textHash(text, len, 2);
    if (m_reported.contains(h))
        return;
    m_reported.insert(h);
    warn(QString::fromUtf8(text, qsizetype(len)));
}

void LiveScene::approximate(const QString &reason)
{
    if (!m_approximations.contains(reason))
        m_approximations << reason;
}

void LiveScene::warn(const QString &warning)
{
    if (!m_warnings.contains(warning))
        m_warnings << warning;
}

// --- property commands ---------------------------------------------------------------------------

// --- property commands ---------------------------------------------------------------------------

void LiveScene::replaceGeometry(LiveNode &n, const QString &plugin)
{
    LiveGeometry &g = n.geometry;
    if (g.instance)
        removeInstance(g.instance.get());
    m_anims.removeIf([&](const Anim &a) { return a.node == &n && a.target == Anim::GeometryParam; });
    const int generation = g.generation + 1;
    const quint64 revision = g.revision + 1;
    g = LiveGeometry{};
    g.generation = generation;
    g.revision = revision;
    g.source = LiveGeometry::PluginGeometry;
    g.storedKind = codec::SceneGeometry::Plugin;
    g.plugin = plugin;
    const ClassRecord *cls = pluginHost().findClass(OBC_KIND_GEOMETRY, plugin);
    if (cls)
        g.instance = instantiate(cls, nullptr, &n, false);
    // The planar built-ins start 100 × 100 (RP§1, §2, §5, §11).
    if (plugin == QLatin1String("Noggi") || plugin == QLatin1String("Rectangle") || plugin == QLatin1String("Fade_Rectangle")
        || plugin == QLatin1String("Filecard")) {
        if (g.instance && cls->rawHostWrites()) {
            setRawGeometryValue(n, QStringLiteral("width"), 100);
            setRawGeometryValue(n, QStringLiteral("height"), 100);
        } else if (!g.instance) {
            g.params.setNumber(QStringLiteral("width"), 100);
            g.params.setNumber(QStringLiteral("height"), 100);
        }
    }
    if (g.instance)
        callLoad(*g.instance);
    geometryChanged(n);
}

bool LiveScene::applyProperty(LiveNode &n, const QString &property, const QString &verb, const QString &value, QString *error)
{
    auto fail = [&](const QString &why) {
        if (error)
            *error = QStringLiteral("%1*%2 %3: %4").arg(n.path(), property, verb, why);
        return false;
    };
    const QStringList p = property.split(u'*');
    const QString head = p.value(0).toUpper();
    const bool set = verb.compare(QLatin1String("SET"), Qt::CaseInsensitive) == 0;

    if (head == QLatin1String("TRANSFORMATION") && set && p.size() == 2) {
        const QString f = p[1].toUpper();
        const auto v = vector3(value, f == QLatin1String("SCALING") ? 1 : 0);
        if (!v)
            return fail(QStringLiteral("expected numbers"));
        if (f == QLatin1String("POSITION"))
            n.position = *v;
        else if (f == QLatin1String("ROTATION"))
            n.rotation = *v;
        else if (f == QLatin1String("SCALING"))
            n.scaling = *v;
        else if (f == QLatin1String("CENTER")) {
            // "Keep position" (S§7): the drawn place stays, the position moves
            // by R·S·(c' − c).
            const Mat4d rs = rotationMatrix(n.rotation, RotationOrder(std::clamp(n.rotationOrder, 0, 5))) * Mat4d::scaling(n.scaling);
            n.position = n.position + rs.mapVector(*v - n.center);
            n.center = *v;
        } else
            return fail(QStringLiteral("unknown transformation field"));
        return true;
    }
    if (head == QLatin1String("ACTIVE") && set && p.size() == 1) {
        n.active = value.trimmed().toDouble() != 0;
        return true;
    }
    if (head == QLatin1String("GEOM")) {
        if (p.size() == 1 && set) {
            const QString v = value.trimmed();
            if (!v.startsWith(QLatin1String("BUILT_IN*GEOM*")))
                return fail(QStringLiteral("only BUILT_IN*GEOM*<name> is supported"));
            replaceGeometry(n, v.mid(14));
            return true;
        }
        if (p.size() == 2 && (set || verb.compare(QLatin1String("INVOKE"), Qt::CaseInsensitive) == 0)) {
            const QString f = p[1];
            if (!set)
                return n.geometry.instance && n.geometry.source == LiveGeometry::PluginGeometry
                           ? applyPluginProperty(*n.geometry.instance, f, verb, value, error)
                           : fail(QStringLiteral("not a plugin geometry"));
            if (f == QLatin1String("TEXT") || f == QLatin1String("UTF8_TEXT")) {
                if (!n.geometry.isText())
                    return fail(QStringLiteral("not a text geometry"));
                n.geometry.text = value;
                geometryChanged(n);
                return true;
            }
            if (double *field = nullptr; textSpacingField(n.geometry, f, &field)) {
                bool ok = false;
                const double v = value.trimmed().toDouble(&ok);
                if (!ok)
                    return fail(QStringLiteral("expected a number"));
                *field = v;
                geometryChanged(n);
                return true;
            }
            if (n.geometry.source != LiveGeometry::PluginGeometry)
                return fail(QStringLiteral("not a plugin geometry"));
            // A hosted geometry module: every parameter kind and INVOKE go the plugin way
            // (strings, images, containers, colours, push buttons; B4b).
            if (n.geometry.instance && !n.geometry.instance->pluginClass().rawHostWrites()) {
                if (!applyPluginProperty(*n.geometry.instance, f, verb, value, error))
                    return false;
                geometryChanged(n);
                return true;
            }
            bool ok = false;
            const double v = value.trimmed().toDouble(&ok);
            if (!ok)
                return fail(QStringLiteral("expected a number"));
            if (n.geometry.instance && n.geometry.instance->pluginClass().rawHostWrites())
                setRawGeometryValue(n, f, v); // the scene's property interpreter: stored as given
            else if (n.geometry.instance)
                setParamValue(*n.geometry.instance, f, v);
            else
                n.geometry.params.setNumber(f, v);
            geometryChanged(n);
            return true;
        }
        return fail(QStringLiteral("unsupported"));
    }
    if ((head == QLatin1String("FUNCTION") && p.size() == 3) || (head == QLatin1String("SHADER") && p.size() == 2)) {
        InstanceRecord *target = head == QLatin1String("FUNCTION") ? function(n, p[1]) : n.shader.get();
        const QString param = p.last();
        if (head == QLatin1String("SHADER") && param == QLatin1String("ACTIVE") && set) {
            n.shaderOn = value.trimmed().toDouble() != 0;
            return true;
        }
        if (!target)
            return fail(QStringLiteral("no such plugin on the container"));
        return applyPluginProperty(*target, param, verb, value, error) || fail(error ? *error : QString());
    }
    return fail(QStringLiteral("unsupported property"));
}


bool LiveScene::applyPluginProperty(InstanceRecord &target, const QString &param, const QString &verb, const QString &value,
                                    QString *error)
{
    auto fail = [&](const QString &why) {
        if (error)
            *error = why;
        return false;
    };
    const bool set = verb.compare(QLatin1String("SET"), Qt::CaseInsensitive) == 0;
    const bool invoke = verb.compare(QLatin1String("INVOKE"), Qt::CaseInsensitive) == 0;
    const int index = target.pluginClass().paramIndex(param);
    const ParamInfo *d = index >= 0 ? &target.pluginClass().params[size_t(index)] : nullptr;
    if (invoke || (d && d->type == OBC_PARAM_PUSHBUTTON)) {
        callButton(target, index);
        return true;
    }
    if (!set)
        return fail(QStringLiteral("unsupported verb"));
    if (d && d->isColor()) {
        // COLOR (PB4A§2.1): four 0–255 bytes (a fraction: a 0…1 value), or one 0xRRGGBBAA;
        // a bare decimal is the red byte (clamped).
        const QStringList parts = value.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
        std::array<float, 4> c{0, 0, 0, 0};
        if (parts.size() == 1) {
            bool ok = false;
            if (parts[0].startsWith(QLatin1String("0x"), Qt::CaseInsensitive)) {
                const quint32 x = parts[0].mid(2).toUInt(&ok, 16);
                if (!ok)
                    return fail(QStringLiteral("expected a colour"));
                c = {float((x >> 24) & 0xff) / 255, float((x >> 16) & 0xff) / 255, float((x >> 8) & 0xff) / 255, float(x & 0xff) / 255};
            } else {
                const double v = parts[0].toDouble(&ok);
                if (ok)
                    c[0] = float(std::clamp(std::round(v), 0.0, 255.0) / 255);
                // else: a word (`abc`) stores 0 0 0 0 [V PB4D§0]
            }
        } else if (parts.size() == 3 || parts.size() == 4) {
            for (qsizetype i = 0; i < parts.size(); ++i) {
                bool ok = false;
                const double v = parts[i].toDouble(&ok);
                if (!ok)
                    return fail(QStringLiteral("expected a colour"));
                const double x = v == std::trunc(v) ? v : v * 255;
                // A negative byte saturates to 255 (`300 -5 0 255` → 1 1 0 1 [V PB4D§0]).
                c[size_t(i)] = x < 0 ? 1.0f : float(std::clamp(std::lround(x), 0l, 255l)) / 255;
            }
        } else {
            return fail(QStringLiteral("expected a colour"));
        }
        if (!(target.present(index) && target.colorAt(index) == c)) {
            target.setColorAt(index, c);
            parameterChanged(target, index);
        }
        return true;
    }
    if (d && !d->numeric()) {
        // A SET of a command-like string (DataPool Data, ControlObject in) acts even when the
        // value is the stored one: the plugin hears every SET, as in the engine. A STRING is cut
        // to its declared length [V PB4D§0: FORMAT 40, TOKEN 20].
        QString v = value;
        if (d->type == OBC_PARAM_STRING && d->maxLength > 0 && v.size() > d->maxLength)
            v.truncate(d->maxLength);
        if (!setParamText(target, index, v) && d->textual())
            parameterChanged(target, index);
        return true;
    }
    const QString trimmed = value.trimmed();
    if (d && trimmed.isEmpty()) {
        // An empty SET restores the default [V PB4D§0: `zOffset SET ` → −0.5, `DefaultX SET ` → 1].
        setParamValue(target, param, d->def);
        return true;
    }
    if (d && d->type == OBC_PARAM_BOOL) {
        // BOOL: exactly 1 or `true` is true, anything else (2, −1, 0.5, abc) 0 [V PB4D§0].
        bool ok = false;
        const double b = trimmed.toDouble(&ok);
        setParamValue(target, param, (ok && b == 1) || trimmed.compare(QLatin1String("true"), Qt::CaseInsensitive) == 0 ? 1 : 0);
        return true;
    }
    bool ok = false;
    double v = trimmed.toDouble(&ok);
    if (!ok)
        return fail(QStringLiteral("expected a number"));
    if (d && (d->type == OBC_PARAM_INT || d->type == OBC_PARAM_RADIO || d->type == OBC_PARAM_LIST || d->type == OBC_PARAM_SLIDER_INT
              || d->type == OBC_PARAM_STORED_DROPDOWN)) {
        // ABI 1.7: a strict int32 parameter refuses any value outside int32, float literals too
        // (TextureFit reference size `2147483648.0` → ERROR, value kept [V PB4H§0]).
        if ((d->flags & OBC_PF_INT32_STRICT) && (v > 2147483647.0 || v < -2147483648.0))
            return fail(QStringLiteral("integer out of range"));
        // ABI 1.8: a wrapping int32 parameter takes the value modulo 2^32, then its range clamps it
        // (DataCounter `from SET 2147483648.0` → −2147483647 [V PB4I§0]).
        if ((d->flags & OBC_PF_INT32_WRAP) && std::isfinite(v) && (v > 2147483647.0 || v < -2147483648.0) && std::abs(v) < 9.2e18)
            v = double(qint32(quint32(quint64(qint64(std::trunc(v))))));
        // Whole kinds truncate (12.7 → 12, −2.5 → −2). An integer literal outside int32 is refused and
        // leaves the value when the declared range ends at the int32 limit (`Counter number SET
        // 2147483648` → ERROR [V PB4D§1]; a smaller range clamps it, SplinePath `Node` [V PB4B]), while
        // 2147483648.0 clamps [V PB4D§0].
        static const QRegularExpression integerLiteral(QStringLiteral("^[+-]?\\d+$"));
        if (integerLiteral.match(trimmed).hasMatch()
            && ((v > 2147483647.0 && d->max >= 2147483647.0) || (v < -2147483648.0 && d->min <= -2147483648.0)))
            return fail(QStringLiteral("integer out of range"));
        if (v > 2147483647.0 || v < -2147483648.0)
            v = 2147483647.0; // a float literal past int32 reads INT_MAX in either direction (−2147483649.0 → 2147483647 [V PB4D§0])
        v = std::trunc(v);
    }
    setParamValue(target, param, v);
    return true;
}

InstanceRecord *LiveScene::scenePlugin(const QString &name) const
{
    for (const InstancePtr &p : m_scenePlugins)
        if (p && p->pluginClass().name == name)
            return p.get();
    return nullptr;
}

bool LiveScene::applySceneProperty(const QString &property, const QString &verb, const QString &value, QString *error)
{
    const QStringList p = property.split(u'*');
    InstanceRecord *target = p.size() == 3 && p[0].compare(QLatin1String("FUNCTION"), Qt::CaseInsensitive) == 0 ? scenePlugin(p[1]) : nullptr;
    if (!target) {
        if (error)
            *error = QStringLiteral("%1 %2: no such scene plugin").arg(property, verb);
        return false;
    }
    return applyPluginProperty(*target, p[2], verb, value, error);
}


// --- the data fields (PDP§1, SK-Q20) ------------------------------------------------------------

namespace {

QString baseField(const QString &f)
{
    qsizetype i = 0;
    while (i < f.size() && f[i] != u'[' && f[i] != u'/')
        ++i;
    return f.left(i);
}

// The text up to the `;` that closes an assignment at brace depth 0.
qsizetype assignmentEnd(const QString &t, qsizetype from)
{
    int depth = 0;
    for (qsizetype i = from; i < t.size(); ++i) {
        if (t[i] == u'{')
            ++depth;
        else if (t[i] == u'}')
            depth = std::max(0, depth - 1);
        else if (t[i] == u';' && depth == 0)
            return i;
    }
    return t.size();
}

// The items of "{a}, {b}, " or "v0, v1" at depth 0.
QStringList splitItems(const QString &t)
{
    QStringList out;
    int depth = 0;
    QString cur;
    for (QChar ch : t) {
        if (ch == u'{')
            ++depth;
        else if (ch == u'}')
            depth = std::max(0, depth - 1);
        if (ch == u',' && depth == 0) {
            out << cur.trimmed();
            cur.clear();
            continue;
        }
        cur += ch;
    }
    if (!cur.trimmed().isEmpty())
        out << cur.trimmed();
    return out;
}

void appendAssignment(QList<std::pair<QString, QString>> &out, const QString &name, const QString &value);

// "{F1=a; F2=b;}" under `prefix/`.
void appendStructure(QList<std::pair<QString, QString>> &out, const QString &prefix, QString body)
{
    body = body.trimmed();
    if (body.startsWith(u'{') && body.endsWith(u'}'))
        body = body.mid(1, body.size() - 2);
    for (const auto &[f, v] : LiveScene::parseAssignments(body))
        out.append({prefix + u'/' + f, v});
}

void appendAssignment(QList<std::pair<QString, QString>> &out, const QString &name, const QString &value)
{
    static const QRegularExpression range(QStringLiteral("^(.*)\\[(\\d+)-(\\d+)\\]$"));
    const auto m = range.match(name);
    if (m.hasMatch()) {
        const QString base = m.captured(1);
        const int from = m.captured(2).toInt(), to = m.captured(3).toInt();
        QString list = value.trimmed();
        if (list.startsWith(u'{') && list.endsWith(u'}') && splitItems(list).size() == 1 && list.mid(1).trimmed().startsWith(u'{'))
            list = list.mid(1, list.size() - 2); // "{ {…}, {…}, }": an array of structures
        const QStringList items = splitItems(list);
        for (int i = from; i <= to && i - from < items.size(); ++i) {
            const QString &item = items[i - from];
            const QString field = QStringLiteral("%1[%2]").arg(base).arg(i);
            if (item.startsWith(u'{'))
                appendStructure(out, field, item);
            else
                out.append({field, item});
        }
        return;
    }
    if (value.startsWith(u'{'))
        appendStructure(out, name, value);
    else
        out.append({name, value});
}

} // namespace

QList<std::pair<QString, QString>> LiveScene::parseAssignments(const QString &text)
{
    QList<std::pair<QString, QString>> out;
    qsizetype i = 0;
    while (i < text.size()) {
        const qsizetype end = assignmentEnd(text, i);
        const QString item = text.mid(i, end - i);
        i = end + 1;
        const qsizetype eq = item.indexOf(u'=');
        if (eq < 0)
            continue;
        const QString name = item.left(eq).trimmed();
        if (name.isEmpty())
            continue;
        appendAssignment(out, name, item.mid(eq + 1).trimmed());
    }
    return out;
}

int LiveScene::dataAssign(const QString &assignments) { return dataStore(parseAssignments(assignments)); }

int LiveScene::dataStore(const QList<std::pair<QString, QString>> &pairs)
{
    // The table stores every registered field, then notifies the readers of every host in the
    // text's order (PDP§4, evaluation order; PC4C§10).
    return m_table->store(pairs);
}

void LiveScene::dataDeliver(const QList<std::pair<QString, QString>> &pairs, const QList<bool> &changed)
{
    for (qsizetype k = 0; k < pairs.size(); ++k) {
        const QString &f = pairs[k].first;
        const QString base = baseField(f);
        QList<InstanceRecord *> readers = m_data.readers.value(f);
        if (base != f)
            for (InstanceRecord *p : m_data.readers.value(base))
                if (!readers.contains(p))
                    readers << p;
        for (InstanceRecord *p : std::as_const(readers))
            if (m_data.subscriptions.contains(p)) { // still subscribed (an earlier reader may have changed that)
                // A reader below a DataStructure hears its field by its own name (PB4K§9).
                QString own = f;
                if (const auto s = m_data.scoped.constFind(p); s != m_data.scoped.cend())
                    for (auto it = s->cbegin(); it != s->cend(); ++it)
                        if (it.value() == f)
                            own = it.key();
                callData(*p, own, pairs[k].second, changed.value(k));
            }
    }
}

void LiveScene::dataSet(const QString &field, const QString &value)
{
    QString v = value;
    v.replace(u';', u' '); // a value ends at ';' (PDP§2); kept verbatim otherwise (" " stays " ", PB4I§0)
    dataStore({{field.trimmed(), v}});
}

int LiveScene::dataDefer(const QList<std::pair<QString, QString>> &fields)
{
    m_data.deferred << fields;
    return int(fields.size());
}

std::optional<QString> LiveScene::dataField(const QString &field) const
{
    return m_table->value(field.trimmed());
}

QString LiveScene::dataScope(const InstanceRecord &p) const
{
    // PB4K§9: the FieldNames of the DataStructure instances on the owner and its ancestors (another
    // instance than p itself), outermost first, each followed by '/'.
    QString scope;
    for (const LiveNode *n = static_cast<const LiveNode *>(p.owner); n; n = n->parent)
        for (const InstancePtr &q : n->functions)
            if (q && q.get() != &p && q->name() == QLatin1String("DataStructure")) {
                const QString name = q->text(QStringLiteral("FieldName")).trimmed();
                if (!name.isEmpty())
                    scope.prepend(name + u'/');
            }
    return scope;
}

QString LiveScene::dataScoped(const InstanceRecord *p, const QString &field) const
{
    if (!p)
        return field;
    const auto it = m_data.scoped.constFind(p);
    if (it == m_data.scoped.cend())
        return field;
    return it->value(field.trimmed(), field);
}

void LiveScene::dataSubscribe(InstanceRecord &p, const QString &field)
{
    QString f = field.trimmed();
    // A reader of an array names its size ("IMAGES[3]"): it hears the base name.
    static const QRegularExpression sized(QStringLiteral("^(\\w+)\\[\\d+\\]$"));
    if (const auto m = sized.match(f); m.hasMatch())
        f = m.captured(1);
    if (f.isEmpty())
        return;
    const QString raw = f;
    f = dataScope(p) + f; // relative to the enclosing DataStructures (PB4K§9)
    if (f != raw)
        m_data.scoped[&p].insert(raw, f);
    QStringList &mine = m_data.subscriptions[&p];
    if (mine.contains(f))
        return;
    mine << f;
    m_data.readers[f] << &p;
    for (const QString &k : tableKeys(f))
        m_table->acquire(this, k); // a reader registers its field (PB4I§0)
}

void LiveScene::dataUnsubscribeAll(InstanceRecord &p)
{
    const auto it = m_data.subscriptions.find(&p);
    if (it == m_data.subscriptions.end())
        return;
    const QStringList fields = *it;
    m_data.subscriptions.erase(it);
    for (const QString &f : fields) {
        auto r = m_data.readers.find(f);
        if (r != m_data.readers.end()) {
            r->removeAll(&p);
            if (r->isEmpty())
                m_data.readers.erase(r);
        }
        for (const QString &k : tableKeys(f))
            m_table->release(this, k); // the last registration removes the field
    }
    if (!m_data.registrations.contains(&p))
        m_data.scoped.remove(&p);
}

void LiveScene::dataRegister(InstanceRecord &p, const QString &field, bool structure)
{
    const QString raw = DataFieldTable::baseOf(field.trimmed());
    if (raw.isEmpty())
        return;
    const QString base = dataScope(p) + raw; // relative to the enclosing DataStructures (PB4K§9)
    if (base != raw)
        m_data.scoped[&p].insert(raw, base);
    QStringList &mine = m_data.registrations[&p];
    if (mine.contains(base))
        return;
    mine << base;
    for (const QString &k : tableKeys(base))
        m_table->acquire(this, k, structure && k == base);
}

void LiveScene::dataUnregister(InstanceRecord &p, const QString &field)
{
    const QString base = dataScoped(&p, DataFieldTable::baseOf(field.trimmed()));
    auto it = m_data.registrations.find(&p);
    if (it == m_data.registrations.end() || !it->removeOne(base))
        return;
    for (const QString &k : tableKeys(base))
        m_table->release(this, k);
}

void LiveScene::dataClear() { m_table->clear(); }

bool LiveScene::dataWritable() const { return scenePlugin(QStringLiteral("DataPool")) != nullptr; }

void LiveScene::shmSubscribe(InstanceRecord &p, uint32_t scope, const QString &key)
{
    if (key.isEmpty())
        return;
    QList<std::pair<uint32_t, QString>> &mine = m_data.shmSubscriptions[&p];
    const std::pair<uint32_t, QString> e{scope == 0 ? 0u : scope, key};
    if (mine.contains(e))
        return;
    mine << e;
    QList<InstanceRecord *> &r = m_data.shmReaders[key];
    if (!r.contains(&p))
        r << &p;
}

void LiveScene::shmUnsubscribeAll(InstanceRecord &p)
{
    const auto it = m_data.shmSubscriptions.find(&p);
    if (it == m_data.shmSubscriptions.end())
        return;
    for (const auto &[scope, key] : std::as_const(*it)) {
        auto r = m_data.shmReaders.find(key);
        if (r != m_data.shmReaders.end()) {
            r->removeAll(&p);
            if (r->isEmpty())
                m_data.shmReaders.erase(r);
        }
    }
    m_data.shmSubscriptions.erase(it);
}

void LiveScene::shmSet(uint32_t scope, const QString &key, const QString &value) { m_table->shmSet(this, scope, key, value); }

std::optional<QString> LiveScene::shmValue(uint32_t scope, const QString &key) const { return m_table->shmValue(this, scope, key); }

void LiveScene::shmDeliver(const QString &map, const QString &key, const QString &value, bool changed)
{
    const QList<InstanceRecord *> readers = m_data.shmReaders.value(key);
    for (InstanceRecord *p : readers) {
        const auto it = m_data.shmSubscriptions.constFind(p);
        if (it == m_data.shmSubscriptions.cend())
            continue; // unsubscribed meanwhile
        for (const auto &[scope, k] : *it)
            if (k == key && (map.startsWith(u'G') ? scope != 0 : scope == 0)) {
                callData(*p, key, value, changed, OBC_DATA_SHARED_MEMORY | (scope << 8));
                break;
            }
    }
}

void LiveScene::callData(InstanceRecord &p, const QString &field, const QString &value, bool changed, uint32_t extraFlags)
{
    const ClassRecord &c = p.pluginClass();
    if (!c.cb.on_data || !c.alive())
        return;
    HostContext ctx = context(p, false);
    const QByteArray f = field.toUtf8(), v = value.toUtf8();
    OBCResult r = OBC_OK;
    pluginhost::CallScope scope;
    const int sig = pluginhost::FaultGuard::run(c.module, "on_data", [&] {
        r = c.cb.on_data(&ctx, p.self, OBCStr{f.constData(), size_t(f.size())}, OBCStr{v.constData(), size_t(v.size())},
                         (changed ? uint32_t(OBC_DATA_CHANGED) : 0u) | extraFlags);
    });
    guard(p, "on_data", r, sig);
}


bool LiveScene::moveSibling(LiveNode &node, int newIndex)
{
    QList<LiveNode *> &list = node.parent ? node.parent->children : m_roots;
    const qsizetype from = list.indexOf(&node);
    if (from < 0 || newIndex < 0 || newIndex >= list.size())
        return false;
    if (from == newIndex)
        return true;
    list.move(from, newIndex);
    for (qsizetype i = 0; i < list.size(); ++i)
        list[i]->index = int(i);
    structureChanged();
    return true;
}

void LiveScene::structureChanged()
{
    ++m_structure;
    // Pre-order and the pass order (scene plugins first, then per container in tree order).
    rebuildOrder();
    QHash<const LiveNode *, int> order;
    for (int i = 0; i < int(m_order.size()); ++i)
        order.insert(m_order[i], i);
    std::stable_sort(m_slots.begin(), m_slots.end(), [&](const InstanceRecord *a, const InstanceRecord *b) {
        auto rank = [&](const InstanceRecord *p) { return p->owner ? order.value(static_cast<const LiveNode *>(p->owner)) : -1; };
        return rank(a) < rank(b);
    });
    m_passDirty = true;
}

// --- tree edits of the evaluated scene (SCEN v3, SK-Q14) -----------------------------------------

LiveNode *LiveScene::copyNode(const LiveNode &src, LiveNode *parent, int index)
{
    if (!src.source || src.assetOwner || (parent && parent->assetOwner))
        return nullptr;
    // The copy's container: the decoded values of every node of the source's live subtree (their
    // element pointers are shared and never re-decoded for a copy), with the live structure (copies
    // and removals of earlier tree edits); the live values are taken over below. The snapshot is
    // taken first, so a copy into the source's own subtree (Coco "down") copies the subtree as it was.
    QList<const LiveNode *> from;
    std::function<codec::SceneContainer(const LiveNode &)> snapshot = [&](const LiveNode &k) {
        from.append(&k);
        codec::SceneContainer c = *k.source;
        c.children.clear();
        // Only the stored function plugins still on the live node (SCEN.remove_function).
        QSet<QString> live;
        for (const auto &f : k.functions)
            live.insert(f->pluginClass().name);
        c.functions.removeIf([&](const codec::ScenePlugin &p) { return !live.contains(codec::fieldText(p.name).section(u'*', -1)); });
        for (const LiveNode *ch : std::as_const(k.children))
            if (ch->source)
                c.children.append(snapshot(*ch));
        return c;
    };
    m_copies.push_back(std::make_unique<codec::SceneContainer>(snapshot(src)));
    const codec::SceneContainer &c = *m_copies.back();
    QList<LiveNode *> &list = parent ? parent->children : m_roots;
    const int at = std::clamp(index, 0, int(list.size()));
    LiveNode *n = build(c, parent, at);
    list.insert(at, n);
    for (qsizetype i = 0; i < list.size(); ++i)
        list[i]->index = int(i);
    std::function<void(LiveNode &, const LiveNode &)> takeOver = [&](LiveNode &d, const LiveNode &s) {
        d.position = s.position;
        d.rotation = s.rotation;
        d.scaling = s.scaling;
        d.center = s.center;
        d.rotationOrder = s.rotationOrder;
        d.active = s.active;
        d.alphaOn = s.alphaOn;
        d.alpha = s.alpha;
        d.name = s.name;
        d.drawPath = d.parent ? d.parent->drawPath + u'/' + d.name : d.name;
        if (d.geometry.isText() && s.geometry.isText() && d.geometry.text != s.geometry.text) {
            d.geometry.text = s.geometry.text;
            geometryChanged(d);
        }
        if (d.geometry.instance && s.geometry.instance && d.geometry.instance->classRecord() == s.geometry.instance->classRecord()) {
            const InstanceRecord &from = *s.geometry.instance;
            InstanceRecord &to = *d.geometry.instance;
            const ClassRecord &cls = from.pluginClass();
            for (uint32_t i = 0; i < from.count() && i < to.count(); ++i) {
                if (!from.present(int(i)))
                    continue;
                const ParamInfo &pi = cls.params[i];
                if (pi.numeric())
                    to.setNumberAt(int(i), from.numberAt(int(i)));
                else if (pi.isColor())
                    to.setColorAt(int(i), from.colorAt(int(i)));
                else if (pi.textual())
                    to.setTextAt(int(i), from.textAt(int(i)));
            }
            to.touch();
            geometryChanged(d);
        }
    };
    QList<LiveNode *> to;
    std::function<void(LiveNode &)> collect = [&](LiveNode &k) {
        to.append(&k);
        for (LiveNode *ch : std::as_const(k.children))
            collect(*ch);
    };
    collect(*n);
    for (qsizetype i = 0; i < to.size() && i < from.size(); ++i)
        takeOver(*to[i], *from[i]);
    // The new instances load (on_load) as a loaded scene's do.
    std::function<void(LiveNode &)> load = [&](LiveNode &k) {
        if (k.geometry.instance)
            callLoad(*k.geometry.instance);
        for (const auto &f : k.functions)
            callLoad(*f);
        if (k.shader)
            callLoad(*k.shader);
        for (LiveNode *ch : std::as_const(k.children))
            load(*ch);
    };
    load(*n);
    structureChanged();
    return n;
}

// SCEN v9 (ABI 1.14, PB4M§2): an empty container a plugin makes (Dexter's Animation / Text_k, the
// TrioScroll element groups): no geometry, active, identity transformation. Its container is an
// empty decoded one (never stored: the document is not edited, as for copies).
LiveNode *LiveScene::createNode(LiveNode *parent, int index, const QString &name)
{
    if (parent && parent->assetOwner)
        return nullptr;
    m_copies.push_back(std::make_unique<codec::SceneContainer>());
    const codec::SceneContainer &c = *m_copies.back();
    QList<LiveNode *> &list = parent ? parent->children : m_roots;
    const int at = std::clamp(index, 0, int(list.size()));
    LiveNode *n = build(c, parent, at);
    n->name = name;
    n->drawPath = parent ? parent->drawPath + u'/' + name : name;
    list.insert(at, n);
    for (qsizetype i = 0; i < list.size(); ++i)
        list[i]->index = int(i);
    structureChanged();
    return n;
}

// SCEN v9: n's geometry becomes a classic text in `font` (a font asset the scene links: "<uuid>" or
// the bare uuid; otherwise the default font).
bool LiveScene::setClassicText(LiveNode &node, const QString &text, const QString &font)
{
    if (node.assetOwner)
        return false;
    LiveGeometry g;
    g.source = LiveGeometry::ClassicText;
    g.text = text;
    g.generation = node.geometry.generation + 1;
    g.revision = node.geometry.revision + 1;
    const QList<codec::AssetId> &refs = referencesOf(node);
    bool ok = false;
    const codec::AssetId id = codec::AssetId::parse(font.trimmed(), &ok);
    if (ok)
        for (qsizetype i = 0; i < refs.size(); ++i)
            if (refs[i] == id) {
                g.fontRef = int(i);
                g.fontId = id;
                break;
            }
    node.geometry = std::move(g);
    geometryChanged(node);
    m_passDirty = true;
    return true;
}

void LiveScene::orphanSubtree(LiveNode &n)
{
    QList<LiveNode *> gone;
    std::function<void(LiveNode *)> collect = [&](LiveNode *k) {
        gone.append(k);
        for (LiveNode *c : std::as_const(k->assetChildren))
            collect(c);
        for (LiveNode *c : std::as_const(k->children))
            collect(c);
    };
    collect(&n);
    const QSet<const void *> set(gone.cbegin(), gone.cend());
    QList<InstanceRecord *> mine;
    for (InstanceRecord *p : std::as_const(m_slots))
        if (set.contains(p->owner))
            mine.append(p);
    for (InstanceRecord *p : mine)
        removeInstance(p);
    m_anims.removeIf([&](const Anim &a) { return set.contains(a.node); });
    for (LiveNode *k : gone) {
        m_order.removeAll(k);
        m_meshes.remove(k);
        m_skinPoses.remove(k);
        m_models.remove(k);
        m_texts.remove(k);
        m_textBoxes.remove(k);
        m_extruded.remove(k);
        m_textMeshes.remove(k);
        k->functions.clear();
        k->shader.reset();
        k->geometry.instance.reset();
        k->assetChildren.clear();
        k->assetModel.reset();
        k->active = false; // orphaned in m_storage (handles stay stable, nodeOf still answers)
    }
    n.children.clear();
    n.parent = nullptr;
}

bool LiveScene::removeNode(LiveNode &node)
{
    if (node.assetOwner)
        return false;
    QList<LiveNode *> &list = node.parent ? node.parent->children : m_roots;
    if (!list.removeOne(&node))
        return false;
    for (qsizetype i = 0; i < list.size(); ++i)
        list[i]->index = int(i);
    orphanSubtree(node);
    structureChanged();
    return true;
}

void LiveScene::setName(LiveNode &node, const QString &name)
{
    if (node.name == name)
        return;
    node.name = name;
    std::function<void(LiveNode &)> paths = [&](LiveNode &k) {
        k.drawPath = k.parent ? k.parent->drawPath + u'/' + k.name : k.name;
        for (LiveNode *c : std::as_const(k.children))
            paths(*c);
    };
    paths(node);
    ++m_structure;
}

InstanceRecord *LiveScene::addFunction(LiveNode &node, const QString &className)
{
    const ClassRecord *cls = pluginHost().findClass(OBC_KIND_CONTAINER_FUNCTION, className);
    if (!cls || !cls->alive())
        return nullptr;
    if (InstanceRecord *existing = function(node, cls->name))
        return existing;
    InstancePtr p = instantiate(cls, nullptr, &node, true);
    if (!p)
        return nullptr;
    InstanceRecord *raw = p.get();
    node.functions.push_back(std::move(p));
    callLoad(*raw);
    structureChanged();
    return raw;
}

bool LiveScene::removeFunction(InstanceRecord &p)
{
    LiveNode *owner = ownerOf(p);
    if (!owner)
        return false;
    for (auto it = owner->functions.begin(); it != owner->functions.end(); ++it) {
        if (it->get() != &p)
            continue;
        removeInstance(&p);
        owner->functions.erase(it);
        structureChanged();
        return true;
    }
    return false;
}

// --- the developer reload (SK§3.4) ---------------------------------------------------------------

struct LiveScene::ReloadState {
    struct Saved {
        LiveNode *owner = nullptr;
        enum Where { Geometry, Function, Shader, Scene } where = Function;
        int position = 0; // in the function list
        uint32_t kind = 0;
        QString name;
        PluginParams values;
        const void *stored = nullptr;
    };
    QList<Saved> saved;
};

void LiveScene::beforeUnload(const pluginhost::ModuleRecord &module)
{
    if (!m_reload)
        m_reload = std::make_unique<ReloadState>();
    auto save = [&](InstanceRecord &p, LiveNode *owner, ReloadState::Saved::Where where, int position) {
        ReloadState::Saved s;
        s.owner = owner;
        s.where = where;
        s.position = position;
        s.kind = p.pluginClass().kind;
        s.name = p.pluginClass().name;
        s.stored = p.stored;
        for (size_t i = 0; i < p.pluginClass().params.size(); ++i) {
            if (!p.present(int(i)))
                continue;
            const ParamInfo &d = p.pluginClass().params[i];
            if (d.numeric())
                s.values.setNumber(d.name, p.numberAt(int(i)));
            else if (d.textual())
                s.values.setText(d.name, p.textAt(int(i)));
            else if (d.isColor())
                s.values.setColor(d.name, p.colorAt(int(i)));
        }
        m_reload->saved.append(s);
        removeInstance(&p);
    };
    for (auto &np : m_storage) {
        LiveNode &n = *np;
        if (n.geometry.instance && n.geometry.instance->pluginClass().module == &module) {
            save(*n.geometry.instance, &n, ReloadState::Saved::Geometry, 0);
            n.geometry.instance.reset();
            geometryChanged(n);
        }
        for (int i = int(n.functions.size()) - 1; i >= 0; --i)
            if (n.functions[size_t(i)]->pluginClass().module == &module) {
                save(*n.functions[size_t(i)], &n, ReloadState::Saved::Function, i);
                n.functions.erase(n.functions.begin() + i);
            }
        if (n.shader && n.shader->pluginClass().module == &module) {
            save(*n.shader, &n, ReloadState::Saved::Shader, 0);
            n.shader.reset();
        }
    }
    for (int i = int(m_scenePlugins.size()) - 1; i >= 0; --i)
        if (m_scenePlugins[size_t(i)]->pluginClass().module == &module) {
            save(*m_scenePlugins[size_t(i)], nullptr, ReloadState::Saved::Scene, i);
            m_scenePlugins.erase(m_scenePlugins.begin() + i);
        }
    m_pureMeshes.clear();
}

void LiveScene::afterLoad(const pluginhost::ModuleRecord &)
{
    if (!m_reload)
        return;
    // In reverse order of saving, so that function positions are restored.
    for (qsizetype k = m_reload->saved.size() - 1; k >= 0; --k) {
        const ReloadState::Saved &s = m_reload->saved[k];
        const ClassRecord *cls = pluginHost().findClass(s.kind, s.name);
        InstancePtr p;
        if (cls) {
            p = instantiate(cls, static_cast<const codec::ScenePlugin *>(s.stored), s.owner, s.where == ReloadState::Saved::Function || s.where == ReloadState::Saved::Scene);
            for (auto it = s.values.numbers().cbegin(); it != s.values.numbers().cend(); ++it)
                if (const int i = cls->paramIndex(it.key()); i >= 0 && cls->params[size_t(i)].numeric())
                    p->setNumberAt(i, it.value());
            for (auto it = s.values.texts().cbegin(); it != s.values.texts().cend(); ++it)
                if (const int i = cls->paramIndex(it.key()); i >= 0 && cls->params[size_t(i)].textual())
                    p->setTextAt(i, it.value());
            for (auto it = s.values.colors().cbegin(); it != s.values.colors().cend(); ++it)
                if (const int i = cls->paramIndex(it.key()); i >= 0 && cls->params[size_t(i)].isColor())
                    p->setColorAt(i, it.value());
        }
        switch (s.where) {
        case ReloadState::Saved::Geometry:
            if (p)
                s.owner->geometry.instance = std::move(p);
            else
                s.owner->geometry.params = s.values; // no class any more: opaque
            geometryChanged(*s.owner);
            break;
        case ReloadState::Saved::Function:
            if (p)
                s.owner->functions.insert(s.owner->functions.begin() + std::min<size_t>(size_t(s.position), s.owner->functions.size()), std::move(p));
            break;
        case ReloadState::Saved::Shader:
            s.owner->shader = std::move(p);
            break;
        case ReloadState::Saved::Scene:
            if (p)
                m_scenePlugins.insert(m_scenePlugins.begin() + std::min<size_t>(size_t(s.position), m_scenePlugins.size()), std::move(p));
            break;
        }
    }
    m_reload.reset();
    // Slots in pass order, animation targets, on_load and the gate's baselines again.
    m_slots.clear();
    for (const auto &p : m_scenePlugins)
        m_slots.append(p.get());
    for (LiveNode *n : std::as_const(m_order)) {
        if (n->geometry.instance)
            m_slots.append(n->geometry.instance.get());
        for (const auto &f : n->functions)
            m_slots.append(f.get());
        if (n->shader)
            m_slots.append(n->shader.get());
    }
    m_passDirty = true;
    collectAnimation();
    reload();
}

// --- images of plugins (ASST, SKA§8.2) -----------------------------------------------------------

CameraParams LiveScene::camera() const
{
    if (m_camera)
        return *m_camera;
    const codec::SceneGlobals &g = m_doc.globals;
    int index = int(g.defaultCamera.present() ? g.defaultCamera.value : 0);
    if (index < 0 || index >= m_doc.cameras.size())
        index = 0;
    return m_doc.cameras.isEmpty() ? CameraParams{} : CameraParams::fromScene(m_doc.cameras[index], g);
}

bool LiveScene::hasAnimation(const LiveNode &n) const
{
    if (n.pathAnimation)
        return true;
    for (const Anim &a : m_anims)
        if (a.node == &n && !a.plugin)
            return true;
    return false;
}

void LiveScene::setPathAnimation(LiveNode &n, std::shared_ptr<const PathAnimation> path)
{
    n.pathAnimation = std::move(path);
    if (n.pathAnimation)
        n.position = n.pathAnimation->at(m_stageTime - n.timeOffset);
}

void LiveScene::registerImage(const QString &reference, const QImage &image)
{
    m_images.push_back(image.convertToFormat(QImage::Format_RGBA8888));
    m_imageRefs.insert(reference.trimmed(), quint64(m_images.size()));
}

quint64 LiveScene::resolveImage(QStringView reference)
{
    // An IMAGE parameter value: the asset uuid after the last '*' (C-S4).
    QString ref = reference.trimmed().toString();
    if (auto it = m_imageRefs.constFind(ref); it != m_imageRefs.cend())
        return *it;
    QString id = ref;
    if (const qsizetype star = id.lastIndexOf(u'*'); star >= 0)
        id = id.mid(star + 1);
    bool ok = false;
    const codec::AssetId asset = codec::AssetId::parse(id, &ok);
    QImage img = ok && m_assets && !ref.isEmpty() ? m_assets->image(asset) : QImage();
    if (img.isNull() && !ref.isEmpty() && m_link.image)
        img = m_link.image(ref); // a path reference, or an image not loaded with the scene (PB4J§11)
    quint64 h = 0;
    if (!img.isNull()) {
        m_images.push_back(img.convertToFormat(QImage::Format_RGBA8888));
        h = quint64(m_images.size());
    }
    m_imageRefs.insert(ref, h);
    return h;
}

bool LiveScene::hasTexture(const LiveNode &n) const
{
    if (n.texture && n.texture->removed)
        return false;
    if (n.texture && n.texture->hasImage)
        return true;
    const codec::SceneContainer *c = n.source;
    return c && c->texture && c->texture->hasImage() && (!c->textureActive.present() || c->textureActive.value != 0);
}

QImage LiveScene::textureImage(const LiveNode &n, int depth)
{
    if (!hasTexture(n))
        return {};
    if (n.texture && n.texture->hasImage)
        return n.texture->image;
    if (n.texture && n.texture->imageOf && depth < 8)
        if (LiveNode *src = nodeOf(n.texture->imageOf); src && src != &n && hasTexture(*src))
            return textureImage(*src, depth + 1);
    const codec::SceneContainer *c = n.source;
    if (!c->texture->imageRef.present())
        return live::frame(c->texture->liveChannel).image; // a Live channel (plugins read its newest frame)
    const QList<codec::AssetId> &refs = referencesOf(n);
    const quint32 i = c->texture->imageRef.value;
    if (i >= quint32(refs.size()))
        return {};
    const codec::AssetId &id = refs[i];
    const QImage r = registeredImage(id);
    return !r.isNull() ? r : m_assets ? m_assets->image(id) : QImage();
}

QImage LiveScene::registeredImage(const codec::AssetId &id) const
{
    if (m_imageRefs.isEmpty())
        return {};
    auto it = m_imageRefs.constFind(id.toEngineString());
    return it != m_imageRefs.cend() ? stageImage(*it) : QImage();
}

QImage LiveScene::derivedImage(quint64 key, const std::function<QImage()> &make) const
{
    if (auto it = m_derivedImages.constFind(key); it != m_derivedImages.cend())
        return *it;
    if (m_derivedImages.size() > 64)
        m_derivedImages.clear();
    const QImage img = make();
    m_derivedImages.insert(key, img);
    return img;
}

void LiveScene::setSceneBackground(const QString &reference, bool key)
{
    if (reference.trimmed().isEmpty()) {
        m_background.reset();
        return;
    }
    if (m_background && m_background->reference == reference && m_background->key == key)
        return;
    SceneBackground b;
    b.reference = reference;
    b.key = key;
    b.image = stageImage(resolveImage(reference));
    m_background = b;
}

QImage LiveScene::stageImage(quint64 handle) const
{
    return handle >= 1 && handle <= m_images.size() ? m_images[size_t(handle - 1)] : QImage();
}

bool LiveScene::applyCommand(const QString &command, QString *error)
{
    const QString c = command.trimmed();
    const qsizetype space = c.indexOf(u' ');
    const QString path = space < 0 ? c : c.left(space);
    const QString rest = space < 0 ? QString() : c.mid(space + 1);
    const qsizetype vs = rest.indexOf(u' ');
    const QString verb = vs < 0 ? rest : rest.left(vs);
    const QString value = vs < 0 ? QString() : rest.mid(vs + 1);
    static const QLatin1String prefix("THIS_SCENE*TREE*");
    if (!path.startsWith(prefix, Qt::CaseInsensitive) || path.size() <= prefix.size() || path[prefix.size()] != u'$') {
        if (error)
            *error = QStringLiteral("unsupported command (only THIS_SCENE*TREE*$name…): ") + c;
        return false;
    }
    const QString tail = path.mid(prefix.size());
    const qsizetype star = tail.indexOf(u'*');
    const QString names = star < 0 ? tail : tail.left(star);
    const QString property = star < 0 ? QString() : tail.mid(star + 1);
    LiveNode *node = nullptr;
    for (const QString &name : names.split(u'$', Qt::SkipEmptyParts)) {
        LiveNode *found = nullptr;
        const QList<LiveNode *> &scope = m_order;
        for (LiveNode *n : scope) {
            if (n->name != name)
                continue;
            bool below = !node;
            for (const LiveNode *a = n->parent; !below && a; a = a->parent)
                below = a == node;
            if (below) {
                found = n;
                break;
            }
        }
        if (!found) {
            if (error)
                *error = QStringLiteral("no container named %1: ").arg(name) + c;
            return false;
        }
        node = found;
    }
    if (!node || property.isEmpty()) {
        if (error)
            *error = QStringLiteral("no property: ") + c;
        return false;
    }
    return applyProperty(*node, property, verb, value, error);
}

} // namespace obc::render
