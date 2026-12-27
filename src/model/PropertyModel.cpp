#include "PropertyModel.h"

#include "TreeCommands.h"
#include "engine/CommandBackend.h"
#include "engine/ReplyParser.h"

#include <QLoggingCategory>

#include <algorithm>
#include <cmath>

namespace obc::props {

Q_LOGGING_CATEGORY(lcProps, "obc.props")

namespace {

constexpr int kDragIntervalMs = 33; // at most ~30 SETs per second while dragging (P§2.2)

// Image objects (TEXTURE_IMAGE*#n) are shared between slots and materials
// (P§5.2); their uuid / name / size never change, so they are read once.
QHash<QString, AssetRef> &imageCache()
{
    static QHash<QString, AssetRef> cache;
    return cache;
}

QList<double> toList(const QVariant &v)
{
    // Defaults of the Floats fields are often written as text ("0 0 0").
    if (v.metaType() == QMetaType::fromType<QString>())
        return pv::parseNumbers(v.toString()).value_or(QList<double>{});
    return v.value<QList<double>>();
}

PropertyModel::AssetNameResolver &nameResolver()
{
    static PropertyModel::AssetNameResolver r;
    return r;
}

bool nearlyEqual(double a, double b)
{
    // Engine floats are 32-bit (P§1.1): 60 reads back as 60.000004.
    const double tol = 1e-5 * std::max({1.0, std::abs(a), std::abs(b)});
    return std::abs(a - b) <= tol;
}

} // namespace

// ---------------------------------------------------------------------------
// FieldDef helpers

FieldDef FieldDef::number(const QString &path, const QString &label, QVariant def, double min, double max)
{
    FieldDef f;
    f.key = path;
    f.path = path;
    f.kind = FieldKind::Float;
    f.label = label;
    f.def = def;
    f.min = min;
    f.max = max;
    return f;
}

FieldDef FieldDef::integer(const QString &path, const QString &label, QVariant def, double min, double max)
{
    FieldDef f = number(path, label, def, min, max);
    f.kind = FieldKind::Int;
    f.integerDisplay = true;
    return f;
}

FieldDef FieldDef::boolean(const QString &path, const QString &label, QVariant def)
{
    FieldDef f;
    f.key = path;
    f.path = path;
    f.kind = FieldKind::Bool;
    f.label = label;
    f.def = def;
    return f;
}

FieldDef FieldDef::enumeration(const QString &path, const QString &label, const pv::EnumItems &items, QVariant def)
{
    FieldDef f;
    f.key = path;
    f.path = path;
    f.kind = FieldKind::Enum;
    f.label = label;
    f.items = items;
    f.def = def;
    return f;
}

FieldDef FieldDef::color(const QString &path, const QString &label, QVariant def, bool alpha)
{
    FieldDef f;
    f.key = path;
    f.path = path;
    f.kind = FieldKind::EngineColor;
    f.label = label;
    f.def = def;
    f.alpha = alpha;
    return f;
}

FieldDef FieldDef::byteColor(const QString &path, const QString &label, QVariant def)
{
    FieldDef f = color(path, label, def, true);
    f.kind = FieldKind::ByteColor;
    return f;
}

FieldDef FieldDef::floats(const QString &path, const QString &label, int n, QVariant def)
{
    FieldDef f;
    f.key = path;
    f.path = path;
    f.kind = FieldKind::Floats;
    f.label = label;
    f.components = n;
    f.def = def;
    return f;
}

FieldDef FieldDef::engineString(const QString &path, const QString &label)
{
    FieldDef f;
    f.key = path;
    f.path = path;
    f.kind = FieldKind::EngineString;
    f.label = label;
    return f;
}

FieldDef FieldDef::rawString(const QString &path, const QString &label)
{
    FieldDef f = engineString(path, label);
    f.kind = FieldKind::RawString;
    return f;
}

FieldDef FieldDef::imageSlot(const QString &path, const QString &label)
{
    FieldDef f = engineString(path, label);
    f.kind = FieldKind::ImageSlot;
    return f;
}

FieldDef FieldDef::textureImage(const QString &path, const QString &label)
{
    FieldDef f = engineString(path, label);
    f.kind = FieldKind::TextureImage;
    return f;
}

FieldDef FieldDef::fontSlot(const QString &path, const QString &label)
{
    FieldDef f = engineString(path, label);
    f.kind = FieldKind::FontSlot;
    return f;
}

FieldDef FieldDef::track(const QString &path, const QString &label)
{
    FieldDef f = engineString(path, label);
    f.kind = FieldKind::TrackObject;
    return f;
}

FieldDef FieldDef::text(const QString &path, const QString &label)
{
    FieldDef f = engineString(path, label);
    f.kind = FieldKind::Text;
    f.readOnly = true;
    return f;
}

// ---------------------------------------------------------------------------
// Pure helpers

bool PropertyModel::sameValue(const QVariant &a, const QVariant &b)
{
    if (!a.isValid() || !b.isValid())
        return a.isValid() == b.isValid();
    if (a.canConvert<QList<double>>() && a.metaType() == QMetaType::fromType<QList<double>>()) {
        const QList<double> x = toList(a), y = toList(b);
        if (x.size() != y.size())
            return false;
        for (qsizetype i = 0; i < x.size(); ++i)
            if (!nearlyEqual(x[i], y[i]))
                return false;
        return true;
    }
    if (a.metaType() == QMetaType::fromType<AssetRef>())
        return b.metaType() == QMetaType::fromType<AssetRef>() && a.value<AssetRef>() == b.value<AssetRef>();
    if (a.metaType() == QMetaType::fromType<double>() || b.metaType() == QMetaType::fromType<double>()) {
        bool okA = false, okB = false;
        const double x = a.toDouble(&okA), y = b.toDouble(&okB);
        return okA && okB && nearlyEqual(x, y);
    }
    if (a.metaType() == QMetaType::fromType<bool>() || b.metaType() == QMetaType::fromType<bool>())
        return a.toBool() == b.toBool();
    return a.toString() == b.toString();
}

bool PropertyModel::parseReply(const FieldDef &f, const QString &payload, QVariant *out)
{
    const QString t = payload.trimmed();
    switch (f.kind) {
    case FieldKind::Float:
    case FieldKind::Int: {
        const auto v = pv::parseNumber(t);
        if (!v)
            return false;
        double d = *v * f.scale;
        if (f.kind == FieldKind::Int)
            d = std::round(d * 1e6) / 1e6;
        *out = d;
        return true;
    }
    case FieldKind::Bool: {
        bool on;
        if (t == QLatin1String("true"))
            on = true;
        else if (t == QLatin1String("false"))
            on = false;
        else {
            const auto v = pv::parseNumber(t);
            if (!v)
                return false;
            on = *v != 0;
        }
        if (f.invertRead || f.invert)
            on = !on;
        *out = on;
        return true;
    }
    case FieldKind::Enum: {
        // A value with a warning (`GFX2 { ERROR {Channel not set to Texture}}`, the GUI's
        // pattern `.* { .* {(?'warning'[^}]*)}}`, ui/global-media-assets.md GMA§2.4): the value.
        QString v = t;
        if (const qsizetype w = v.indexOf(QLatin1String(" { ")); w > 0 && v.endsWith(QLatin1String("}}")))
            v = v.left(w);
        // A GET of -1 means "invalid": show an empty selection (P§1.3).
        // (An enum whose table lists "-1", e.g. DRAW_LAYER "Any", keeps it.)
        *out = pv::enumIndex(f.items, v) < 0 ? QString() : v;
        return !v.isEmpty() || f.items.isEmpty();
    }
    case FieldKind::EngineColor:
    case FieldKind::ByteColor: {
        const auto c = pv::parseColor(t);
        if (!c)
            return false;
        *out = QVariant::fromValue(QList<double>{c->r, c->g, c->b, c->a});
        return true;
    }
    case FieldKind::Floats: {
        const auto n = pv::parseNumbers(t);
        if (!n || n->size() < f.components)
            return false;
        QList<double> l = n->mid(0, f.components);
        for (double &d : l)
            d *= f.scale;
        *out = QVariant::fromValue(l);
        return true;
    }
    case FieldKind::EngineString:
    case FieldKind::ContainerName:
    case FieldKind::TrackObject:
        *out = t;
        return true;
    case FieldKind::RawString:
        *out = pv::rawStringFromReply(payload, f.stripNewline);
        return true;
    case FieldKind::Text:
        *out = payload;
        return true;
    case FieldKind::ImageSlot: {
        AssetRef a;
        if (t.startsWith(QLatin1String("TEXTURE_IMAGE*")))
            a.object = t.mid(14);
        else if (!t.isEmpty())
            a.object = t;
        *out = QVariant::fromValue(a);
        return true;
    }
    case FieldKind::FontSlot: {
        // GET -> "#f" (classic, MA-1) / "#<id>" (V4 face) or "" (default font).
        AssetRef a;
        for (const QString &tok : t.split(u' ', Qt::SkipEmptyParts)) {
            if (tok.startsWith(u'<') && tok.endsWith(u'>'))
                a.uuid = tok;
            else if (a.object.isEmpty())
                a.object = tok.startsWith(QLatin1String("FONT*")) ? tok.mid(5) : tok;
        }
        *out = QVariant::fromValue(a);
        return true;
    }
    case FieldKind::TextureImage: {
        AssetRef a;
        if (!t.isEmpty()) {
            a.object = t; // "IMAGE*Library/refmaps/bleu1"
            a.name = t.section(u'/', -1);
            if (a.name.startsWith(QLatin1String("IMAGE*")))
                a.name = a.name.mid(6);
        }
        *out = QVariant::fromValue(a);
        return true;
    }
    }
    return false;
}

QStringList PropertyModel::setCommands(const FieldDef &f, const QString &loc, const QString &objectLoc,
                                       const QVariant &valueIn)
{
    if (f.readOnly)
        return {};
    QStringList out;
    if (!f.pre.isEmpty())
        out << objectLoc + f.pre;
    QString cmd;
    switch (f.kind) {
    case FieldKind::Float:
    case FieldKind::Int: {
        double v = std::clamp(valueIn.toDouble(), f.min, f.max);
        v /= f.scale;
        if (f.kind == FieldKind::Int)
            v = std::round(v);
        cmd = loc + QStringLiteral(" SET ") + pv::num(v);
        break;
    }
    case FieldKind::Bool: {
        bool on = valueIn.toBool();
        if (f.invert)
            on = !on;
        // invertRead only affects reading: SET 1 switches ALPHA on (P§4.2).
        cmd = loc + QStringLiteral(" SET ") + (on ? u'1' : u'0');
        break;
    }
    case FieldKind::Enum: {
        const QString name = valueIn.toString();
        if (pv::enumIndex(f.items, name) < 0)
            return {}; // never send a name outside the table (a number stores -1, P§1.3)
        cmd = loc + QStringLiteral(" SET ") + name;
        break;
    }
    case FieldKind::EngineColor: {
        const QList<double> c = toList(valueIn);
        if (c.size() < 3)
            return {};
        // Alpha-less fields (classic material, lights, FOG*COLOR) send "r g b";
        // a missing alpha means 1 for engine colours (P§1.4).
        cmd = loc + QStringLiteral(" SET ") + pv::engineColorArgs({c[0], c[1], c[2], c.value(3, 1.0)}, f.alpha);
        break;
    }
    case FieldKind::ByteColor: {
        const QList<double> c = toList(valueIn);
        if (c.size() < 3)
            return {};
        cmd = loc + QStringLiteral(" SET ") + pv::byteColorArgs({c[0], c[1], c[2], c.value(3, 1.0)});
        break;
    }
    case FieldKind::Floats: {
        const QList<double> l = toList(valueIn);
        if (l.size() < f.components)
            return {}; // all components are required (P§1.1)
        QStringList parts;
        for (int i = 0; i < f.components; ++i)
            parts << pv::num(std::clamp(l[i], f.min, f.max) / f.scale);
        cmd = loc + QStringLiteral(" SET ") + parts.join(u' ');
        break;
    }
    case FieldKind::EngineString:
        cmd = pv::engineStringSet(loc, valueIn.toString());
        break;
    case FieldKind::ContainerName: {
        const QString n = cmd::sanitizeName(valueIn.toString());
        if (n.isEmpty())
            return {};
        cmd = loc + QStringLiteral(" SET ") + ReplyParser::quote(n);
        break;
    }
    case FieldKind::RawString:
        cmd = pv::rawStringSet(loc, valueIn.toString());
        break;
    case FieldKind::ImageSlot: {
        const AssetRef a = valueIn.value<AssetRef>();
        const QString uuid = a.uuid.isEmpty() ? valueIn.toString() : a.uuid;
        // Clear with SET "" (RESET and DELETE are invalid on a slot, P§5.2).
        cmd = loc + QStringLiteral(" SET ") + (uuid.isEmpty() ? QStringLiteral("\"\"") : uuid);
        // A GFX channel in a V4 slot: the GUI switches the slot's mip filter off (GFX§6, LI§2.1).
        if (uuid.startsWith(QLatin1String("BUILT_IN*IMAGE*GFX")) && loc.contains(QLatin1String("MATERIAL_DEFINITION"))) {
            out << cmd;
            cmd = loc + QStringLiteral("*FILTER_MIP SET NONE");
        }
        break;
    }
    case FieldKind::FontSlot: {
        // `#c*GEOM*FONT SET <FONT uuid>` / `…EDITOR*FONT_FACE SET <face uuid>` (MA-1 [V]).
        // No clear form is verified, so an empty value sends nothing.
        const AssetRef a = valueIn.value<AssetRef>();
        const QString uuid = a.uuid.isEmpty() ? valueIn.toString().trimmed() : a.uuid;
        if (uuid.isEmpty())
            return {};
        cmd = loc + QStringLiteral(" SET ") + uuid;
        break;
    }
    case FieldKind::TextureImage: {
        const AssetRef a = valueIn.value<AssetRef>();
        const QString uuid = a.uuid.isEmpty() ? valueIn.toString() : a.uuid;
        cmd = uuid.isEmpty() ? loc + QStringLiteral(" RESET") : loc + QStringLiteral(" SET ") + uuid;
        break;
    }
    case FieldKind::TrackObject: {
        // "#10843 noname" -> "#10843"; empty clears with a bare SET ([I] P§7).
        const QString h = valueIn.toString().section(u' ', 0, 0).trimmed();
        cmd = h.isEmpty() ? loc + QStringLiteral(" SET") : loc + QStringLiteral(" SET ") + h;
        break;
    }
    case FieldKind::Text:
        return {};
    }
    if (!f.argument.isEmpty() && f.argumentLast && cmd.startsWith(loc + QStringLiteral(" SET ")))
        cmd += u' ' + f.argument;
    else if (!f.argument.isEmpty() && cmd.startsWith(loc + QStringLiteral(" SET ")))
        cmd.insert(loc.size() + 5, f.argument + u' ');
    out << cmd;
    return out;
}

// ---------------------------------------------------------------------------
// Model

PropertyModel::PropertyModel(CommandBackend *link, QObject *parent)
    : QObject(parent)
    , m_link(link)
{
    qRegisterMetaType<obc::props::AssetRef>();
    m_dragTimer.setSingleShot(true);
    connect(&m_dragTimer, &QTimer::timeout, this, &PropertyModel::flushGesture);
    m_stackRefresher = [this] {
        if (m_link)
            m_link->send(cmd::stackGet());
    };
}

PropertyModel::~PropertyModel() = default;

void PropertyModel::setFields(const QList<FieldDef> &fields)
{
    m_fields.clear();
    m_index.clear();
    for (const FieldDef &f : fields)
        addField(f);
}

void PropertyModel::addField(const FieldDef &fIn)
{
    FieldDef f = fIn;
    if (f.key.isEmpty())
        f.key = f.path;
    if (m_index.contains(f.key)) {
        m_fields[m_index.value(f.key)] = f;
        return;
    }
    m_index.insert(f.key, int(m_fields.size()));
    m_fields.append(f);
}

const FieldDef *PropertyModel::field(const QString &key) const
{
    auto it = m_index.constFind(key);
    return it == m_index.constEnd() ? nullptr : &m_fields[*it];
}

void PropertyModel::setFieldPre(const QString &key, const QString &pre)
{
    const auto it = m_index.constFind(key);
    if (it != m_index.constEnd())
        m_fields[*it].pre = pre;
}

void PropertyModel::setFieldArgument(const QString &key, const QString &argument)
{
    const auto it = m_index.constFind(key);
    if (it == m_index.constEnd() || m_fields[*it].argument == argument)
        return;
    // A running gesture stays open: the text box moves its cursor at every keystroke of the
    // one undo step that typing is.
    m_fields[*it].argument = argument;
    for (auto &values : m_values)
        values.remove(key);
    ++m_gen; // a reply for the old argument is dropped
    m_inFlight = false;
    m_again = false;
}

void PropertyModel::setTargets(const QList<Target> &targets)
{
    const bool same = [&] {
        if (targets.size() != m_targets.size())
            return false;
        for (qsizetype i = 0; i < targets.size(); ++i)
            if (targets[i].object != m_targets[i].object || targets[i].container != m_targets[i].container
                || targets[i].scene != m_targets[i].scene)
                return false;
        return true;
    }();
    if (same)
        return;
    if (m_gesture.active)
        endGesture();
    m_targets = targets;
    ++m_gen; // replies for the old targets are dropped
    m_inFlight = false;
    m_again = false;
    m_values.clear();
    m_hasData = false;
}

void PropertyModel::setPathRewrite(std::function<QString(const QString &)> fn)
{
    m_rewrite = std::move(fn);
    ++m_gen;
    m_inFlight = false;
}

QString PropertyModel::location(const Target &t, const FieldDef &f) const
{
    const QString path = m_rewrite ? m_rewrite(f.path) : f.path;
    QString base;
    switch (f.base) {
    case Base::Object:
        base = t.object;
        break;
    case Base::Container:
        base = t.container;
        break;
    case Base::Scene:
        base = t.scene;
        break;
    }
    return path.isEmpty() ? base : base + u'*' + path;
}

QString PropertyModel::undoLocation(const Target &t, const FieldDef &f) const
{
    switch (f.undo) {
    case UndoScope::Object:
        return f.base == Base::Scene ? t.scene : (f.base == Base::Container ? t.container : t.object);
    case UndoScope::Container:
        return t.container;
    case UndoScope::Exact:
        return location(t, f);
    case UndoScope::Custom: {
        const QString base = f.base == Base::Scene ? t.scene : (f.base == Base::Container ? t.container : t.object);
        return f.undoPath.isEmpty() ? base : base + u'*' + f.undoPath;
    }
    }
    return t.object;
}

// --- reading ---------------------------------------------------------------

void PropertyModel::refresh()
{
    if (!m_link)
        return;
    if (m_gesture.active) {
        m_refreshAfterGesture = true; // never overwrite a running drag
        return;
    }
    if (m_inFlight) {
        m_again = true;
        return;
    }
    const int gen = ++m_gen;
    m_inFlight = true;
    m_again = false;
    m_incoming.clear();
    m_incoming.resize(m_targets.size());
    m_pending = 1; // guard until every request is out
    for (int ti = 0; ti < m_targets.size(); ++ti)
        for (const FieldDef &f : std::as_const(m_fields))
            readField(gen, ti, f);
    requestDone(gen);
}

void PropertyModel::readField(int gen, int ti, const FieldDef &f)
{
    const QString loc = location(m_targets[ti], f);
    ++m_pending;
    const FieldDef def = f;
    m_link->send(loc + (def.argument.isEmpty() ? QStringLiteral(" GET") : QStringLiteral(" GET ") + def.argument), this, [this, gen, ti, def](const EngineReply &r) {
        if (gen != m_gen)
            return;
        QVariant v;
        if (r.ok() && def.emptyIsMixed && r.payload.trimmed().isEmpty()) {
            storeValue(gen, ti, def.key, true, QVariant::fromValue(MixedReply{}));
            requestDone(gen);
            return;
        }
        const bool ok = r.ok() && parseReply(def, r.payload, &v);
        storeValue(gen, ti, def.key, ok, v);
        if (ok && (def.kind == FieldKind::ImageSlot || def.kind == FieldKind::FontSlot)) {
            const AssetRef a = v.value<AssetRef>();
            if (!a.object.isEmpty() && (def.kind == FieldKind::ImageSlot || a.uuid.isEmpty()))
                followImageSlot(gen, ti, def, a.object);
        } else if (ok && def.kind == FieldKind::TextureImage && def.path == QLatin1String("IMAGE")) {
            AssetRef a = v.value<AssetRef>();
            if (!a.isEmpty()) {
                // INFO GET -> "512 512 0" (width, height, then probably memory [I]).
                ++m_pending;
                m_link->send(m_targets[ti].object + QStringLiteral("*INFO GET"), this,
                             [this, gen, ti, key = def.key, a](const EngineReply &info) mutable {
                                 if (gen != m_gen)
                                     return;
                                 const auto n = pv::parseNumbers(info.trimmed());
                                 if (info.ok() && n && n->size() >= 2)
                                     a.size = QSize(int(n->at(0)), int(n->at(1)));
                                 storeValue(gen, ti, key, true, QVariant::fromValue(a));
                                 requestDone(gen);
                             });
                if (a.name.startsWith(u'#')) {
                    // A Live / Clip channel answers `IMAGE*#h`; its name is `#c*TEXTURE*NAME` (LI§2.2).
                    ++m_pending;
                    m_link->send(m_targets[ti].object + QStringLiteral("*NAME GET"), this,
                                 [this, gen, ti, key = def.key](const EngineReply &n) {
                                     if (gen != m_gen)
                                         return;
                                     if (n.ok() && !n.trimmed().isEmpty() && m_incoming.value(ti).contains(key)) {
                                         AssetRef cur = m_incoming[ti].value(key).value<AssetRef>();
                                         cur.name = n.trimmed();
                                         storeValue(gen, ti, key, true, QVariant::fromValue(cur));
                                     }
                                     requestDone(gen);
                                 });
                }
            }
        }
        requestDone(gen);
    });
}

void PropertyModel::followImageSlot(int gen, int ti, const FieldDef &f, const QString &object)
{
    const bool font = f.kind == FieldKind::FontSlot;
    const QString cacheKey = font ? QStringLiteral("FONT:") + object : object;
    auto cached = imageCache().constFind(cacheKey);
    if (cached != imageCache().constEnd()) {
        storeValue(gen, ti, f.key, true, QVariant::fromValue(*cached));
        return;
    }
    // Image: #t*UUID GET -> <uuid>; <uuid>*NAME GET -> bleu1; <uuid>*SIZE GET -> 512 512 (P§5.2).
    // Font: #f*UUID GET -> asset uuid; #f*NAME GET -> arial-regular (MA-1 [V]); no SIZE.
    ++m_pending;
    const QString key = f.key;
    // Last step: resolve a handle-only name through the asset server, cache, store.
    auto finish = [this, gen, ti, key, cacheKey](AssetRef a) {
        auto done = [this, gen, ti, key, cacheKey](AssetRef a) {
            if (!a.name.startsWith(u'#'))
                imageCache().insert(cacheKey, a);
            if (gen != m_gen)
                return;
            storeValue(gen, ti, key, true, QVariant::fromValue(a));
            requestDone(gen);
        };
        if ((a.name.isEmpty() || a.name.startsWith(u'#')) && nameResolver()) {
            nameResolver()(a.uuid, this, [a, done](const QString &name) mutable {
                if (!name.isEmpty())
                    a.name = name;
                done(a);
            });
            return;
        }
        done(a);
    };
    m_link->send(object + QStringLiteral("*UUID GET"), this, [this, gen, ti, key, object, font, finish](const EngineReply &r) {
        if (gen != m_gen)
            return;
        const auto uuid = reply::toUuid(r);
        if (!uuid) {
            requestDone(gen);
            return;
        }
        AssetRef a;
        a.object = object;
        // A Live / Clip channel's image answers the null uuid; its name and size are the
        // handle's own (LI§2.2).
        const bool channel = !font && uuid->startsWith(QLatin1String("<00000000-0000-0000-0000"));
        if (!channel)
            a.uuid = *uuid;
        storeValue(gen, ti, key, true, QVariant::fromValue(a));
        ++m_pending;
        const QString nameLoc = (font || channel ? object : *uuid) + QStringLiteral("*NAME GET");
        m_link->send(nameLoc, this, [this, gen, font, finish, a](const EngineReply &n) mutable {
            if (gen != m_gen)
                return;
            if (n.ok())
                a.name = n.trimmed();
            if (font) {
                finish(a);
                return;
            }
            m_link->send((a.uuid.isEmpty() ? a.object : a.uuid) + QStringLiteral("*SIZE GET"), this, [this, gen, finish, a](const EngineReply &s) mutable {
                if (gen != m_gen)
                    return;
                const auto wh = pv::parseNumbers(s.trimmed());
                if (s.ok() && wh && wh->size() >= 2)
                    a.size = QSize(int(wh->at(0)), int(wh->at(1)));
                finish(a);
            });
        });
        requestDone(gen);
    });
}

void PropertyModel::storeValue(int gen, int ti, const QString &key, bool ok, const QVariant &v)
{
    if (gen != m_gen || ti >= m_incoming.size())
        return;
    if (ok)
        m_incoming[ti].insert(key, v);
    else
        m_incoming[ti].remove(key);
}

void PropertyModel::requestDone(int gen)
{
    if (gen != m_gen)
        return;
    if (--m_pending > 0)
        return;
    finishRefresh(gen);
}

void PropertyModel::finishRefresh(int gen)
{
    if (gen != m_gen)
        return;
    m_values = m_incoming;
    m_incoming.clear();
    m_inFlight = false;
    m_hasData = true;
    emit refreshed();
    if (m_again) {
        m_again = false;
        refresh();
    }
}

FieldValue PropertyModel::value(const QString &key) const
{
    FieldValue fv;
    bool first = true;
    for (const auto &t : m_values) {
        auto it = t.constFind(key);
        if (it == t.constEnd())
            continue;
        if (it->metaType() == QMetaType::fromType<MixedReply>()) { // the target's own values differ
            fv.available = true;
            fv.mixed = true;
            continue;
        }
        if (first) {
            fv.available = true;
            fv.value = *it;
            first = false;
        } else if (!sameValue(fv.value, *it)) {
            fv.mixed = true;
        }
    }
    if (!fv.available && m_pictureMode)
        if (const FieldDef *f = field(key); f && f->def.isValid()) {
            fv.available = true; // pictures of the manual: the field at its default
            fv.value = f->def;
        }
    return fv;
}

QVariant PropertyModel::targetValue(int targetIndex, const QString &key) const
{
    if (targetIndex < 0 || targetIndex >= m_values.size())
        return {};
    return m_values[targetIndex].value(key);
}

bool PropertyModel::targetHas(int targetIndex, const QString &key) const
{
    return targetIndex >= 0 && targetIndex < m_values.size() && m_values[targetIndex].contains(key);
}

bool PropertyModel::isNonDefault(const QString &key) const
{
    const FieldDef *f = field(key);
    if (!f || !f->def.isValid())
        return false;
    const FieldValue v = value(key);
    if (!v.available)
        return false;
    if (v.mixed)
        return true;
    return !sameValue(v.value, f->def);
}

// --- writing ---------------------------------------------------------------

QStringList PropertyModel::undoLocationsFor(const QStringList &keys) const
{
    QStringList locs;
    for (const QString &k : keys) {
        const FieldDef *f = field(k);
        if (!f)
            continue;
        for (const Target &t : m_targets) {
            const QString l = undoLocation(t, *f);
            if (!l.isEmpty() && !locs.contains(l))
                locs << l;
        }
    }
    return locs;
}

QStringList PropertyModel::commandsFor(const Write &w, bool onlyChanged, bool *changed)
{
    QStringList out;
    const FieldDef *f = field(w.key);
    if (!f || f->readOnly)
        return out;
    bool any = false;
    QList<int> targets;
    // Compare what will actually be sent: numbers are clamped to the UI range
    // first (typing 150 into a 0..100 field already at 100 changes nothing).
    QVariant sent = w.value;
    if (f->kind == FieldKind::Float || f->kind == FieldKind::Int)
        sent = std::clamp(w.value.toDouble(), f->min, f->max);
    for (int i = 0; i < m_targets.size(); ++i) {
        // Fields the engine reported missing for a target are not sent there.
        if (m_hasData && i < m_values.size() && !m_values[i].contains(w.key))
            continue;
        targets << i;
        if (!m_hasData || i >= m_values.size() || !sameValue(m_values[i].value(w.key), sent))
            any = true;
    }
    if (changed)
        *changed = any;
    if (onlyChanged && !any)
        return out;
    for (int i : std::as_const(targets))
        out += setCommands(*f, location(m_targets[i], *f), m_targets[i].object, w.value);
    return out;
}

void PropertyModel::applyLocal(const Write &w)
{
    const FieldDef *f = field(w.key);
    if (!f)
        return;
    QVariant v = w.value;
    if (f->kind == FieldKind::Float || f->kind == FieldKind::Int)
        v = std::clamp(v.toDouble(), f->min, f->max);
    for (int i = 0; i < m_values.size(); ++i)
        if (m_values[i].contains(w.key))
            m_values[i].insert(w.key, v);
}

void PropertyModel::openBracket(const QStringList &locs, const QString &label)
{
    if (!m_link)
        return;
    // REMEMBER_START with an id (the original's form), mutations with -1.
    m_link->send(cmd::rememberStart(locs, label));
}

void PropertyModel::closeBracket(const QString &label)
{
    if (!m_link)
        return;
    m_link->post(cmd::rememberEnd());
    if (m_stackRefresher)
        m_stackRefresher();
    emit bracketClosed(label);
    // Re-read the edited fields with ids: picks up clamping (P§2.4).
    refresh();
}

bool PropertyModel::commit(const QList<Write> &writes, const QString &label)
{
    if (!m_link || m_targets.isEmpty())
        return false;
    if (m_gesture.active)
        endGesture();
    QStringList cmds;
    QStringList keys;
    bool any = false;
    for (const Write &w : writes) {
        bool changed = false;
        const QStringList c = commandsFor(w, false, &changed);
        if (c.isEmpty())
            continue;
        any = any || changed;
        cmds += c;
        keys << w.key;
    }
    if (!any || cmds.isEmpty())
        return false; // no change: no bracket (an empty bracket still records a step)
    openBracket(undoLocationsFor(keys), label);
    for (const QString &c : std::as_const(cmds)) {
        if (cmd::isImageAssignment(c))
            cmd::sendImageAssignment(m_link, c, this); // G11
        else
            m_link->post(c);
    }
    for (const Write &w : writes)
        applyLocal(w);
    closeBracket(label);
    return true;
}

bool PropertyModel::commit(const QString &key, const QVariant &v)
{
    const FieldDef *f = field(key);
    if (!f)
        return false;
    QList<Write> writes;
    writes.append(Write{key, v});
    return commit(writes, f->gestureLabel());
}

bool PropertyModel::commitRelative(const QString &key, double delta, const QString &label)
{
    const FieldDef *f = field(key);
    if (!f || !m_link || delta == 0 || m_targets.isEmpty())
        return false;
    if (m_gesture.active)
        endGesture();
    openBracket(undoLocationsFor({key}), label);
    for (int i = 0; i < m_targets.size(); ++i) {
        if (m_hasData && i < m_values.size() && !m_values[i].contains(key))
            continue;
        m_link->post(location(m_targets[i], *f) + QStringLiteral(" SET_RELATIVE ") + pv::num(delta / f->scale));
    }
    closeBracket(label);
    return true;
}

bool PropertyModel::resetToDefault(const QStringList &keys, const QString &label)
{
    QList<Write> writes;
    for (const QString &k : keys) {
        const FieldDef *f = field(k);
        if (f && f->def.isValid() && !f->readOnly)
            writes.append({k, f->def});
    }
    return commit(writes, label);
}

void PropertyModel::runBracket(const QString &label, const QStringList &undoLocations, const QStringList &commands,
                               bool reread)
{
    if (!m_link || commands.isEmpty())
        return;
    if (m_gesture.active)
        endGesture();
    m_link->send(cmd::rememberStart(undoLocations, label));
    for (const QString &c : commands)
        m_link->post(c);
    m_link->post(cmd::rememberEnd());
    if (m_stackRefresher)
        m_stackRefresher();
    emit bracketClosed(label);
    if (reread)
        refresh();
}

void PropertyModel::beginGesture(const QString &label)
{
    if (m_gesture.active)
        endGesture();
    m_gesture = Gesture{};
    m_gesture.active = true;
    m_gesture.label = label;
    m_lastDragSend.invalidate();
}

void PropertyModel::gestureValues(const QList<Write> &writes)
{
    if (!m_gesture.active)
        beginGesture(writes.isEmpty() || !field(writes.first().key) ? QString() : field(writes.first().key)->label);
    for (const Write &w : writes)
        m_gesture.pending.insert(w.key, w.value);
    if (!m_lastDragSend.isValid() || m_lastDragSend.elapsed() >= kDragIntervalMs) {
        flushGesture();
    } else if (!m_dragTimer.isActive()) {
        m_dragTimer.start(int(kDragIntervalMs - m_lastDragSend.elapsed()));
    }
}

void PropertyModel::gestureRelative(const QString &key, double totalDelta)
{
    if (!m_gesture.active)
        beginGesture(field(key) ? field(key)->label : QString());
    m_gesture.relPending.insert(key, totalDelta);
    if (!m_lastDragSend.isValid() || m_lastDragSend.elapsed() >= kDragIntervalMs) {
        flushGesture();
    } else if (!m_dragTimer.isActive()) {
        m_dragTimer.start(int(kDragIntervalMs - m_lastDragSend.elapsed()));
    }
}

void PropertyModel::flushGesture()
{
    m_dragTimer.stop();
    if (!m_gesture.active || !m_link)
        return;
    QStringList cmds;
    QStringList keys;
    // Absolute values: only what differs from the last value sent (or, for
    // the first send, from the engine's value).
    for (const FieldDef &f : std::as_const(m_fields)) {
        auto it = m_gesture.pending.constFind(f.key);
        if (it == m_gesture.pending.constEnd())
            continue;
        const Write w{f.key, *it};
        QStringList c;
        if (m_gesture.sent.contains(f.key)) {
            if (sameValue(m_gesture.sent.value(f.key), w.value))
                continue;
            c = commandsFor(w, false, nullptr);
        } else {
            bool changed = false;
            c = commandsFor(w, true, &changed);
            if (!changed)
                continue;
        }
        if (c.isEmpty())
            continue;
        cmds += c;
        keys << f.key;
        m_gesture.sent.insert(f.key, w.value);
        applyLocal(w);
    }
    m_gesture.pending.clear();
    // Relative values: the delta since the last send.
    for (auto it = m_gesture.relPending.constBegin(); it != m_gesture.relPending.constEnd(); ++it) {
        const FieldDef *f = field(it.key());
        if (!f)
            continue;
        const double delta = *it - m_gesture.relSent.value(it.key(), 0.0);
        if (delta == 0)
            continue;
        for (int i = 0; i < m_targets.size(); ++i) {
            if (m_hasData && i < m_values.size() && !m_values[i].contains(it.key()))
                continue;
            cmds << location(m_targets[i], *f) + QStringLiteral(" SET_RELATIVE ") + pv::num(delta / f->scale);
        }
        keys << it.key();
        m_gesture.relSent.insert(it.key(), *it);
    }
    if (cmds.isEmpty())
        return;
    if (!m_gesture.opened) {
        // Opened lazily at the first real change of the gesture (P§2.2).
        openBracket(undoLocationsFor(keys), m_gesture.label);
        m_gesture.opened = true;
    }
    for (const QString &c : std::as_const(cmds))
        m_link->post(c);
    m_lastDragSend.restart();
}

void PropertyModel::endGesture()
{
    if (!m_gesture.active)
        return;
    flushGesture();
    const bool opened = m_gesture.opened;
    const QString label = m_gesture.label;
    m_gesture = Gesture{};
    if (opened) {
        closeBracket(label); // re-reads
        m_refreshAfterGesture = false;
    } else if (m_refreshAfterGesture) {
        m_refreshAfterGesture = false;
        refresh();
    }
}

} // namespace obc::props

namespace obc::props {
void PropertyModel::setAssetNameResolver(AssetNameResolver r)
{
    nameResolver() = std::move(r);
}

const PropertyModel::AssetNameResolver &PropertyModel::assetNameResolver()
{
    return nameResolver();
}

CommandBackend *PropertyModel::link() const
{
    return m_link.data();
}
} // namespace obc::props
