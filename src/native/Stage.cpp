#include "Stage.h"

#include "codec/LiveChannels.h"

#include "Elements.h"
#include "Model.h"

#include "codec/SceneData.h"
#include "render/Animation.h"

#include <cmath>
#include <limits>
#include <numeric>

namespace obc::native::stage {

using namespace el;

QList<DirNode> directors(Scene &s)
{
    QList<DirNode> out;
    Element *list = path(s.document(), {0x0740, 0x0740, 0x0744});
    if (!list)
        return out;
    QList<int> stack;       // indices of open parents
    QList<quint32> remaining;
    int idx = 0;
    for (size_t i = 0; i < list->children.size(); ++i) {
        Element &e = list->children[i];
        if (e.id != 0x042F)
            continue;
        DirNode n;
        n.index = idx;
        n.handle = idx < s.directors.size() ? s.directors[idx].handle : 0;
        n.entry = &e;
        n.dir = kid(&e, 0x0429);
        quint32 count = 0;
        if (i + 1 < list->children.size() && list->children[i + 1].id == 0x0430)
            count = getU32(&list->children[i + 1]);
        while (!remaining.isEmpty() && remaining.last() == 0) {
            remaining.removeLast();
            stack.removeLast();
        }
        n.depth = int(stack.size());
        n.parent = stack.isEmpty() ? -1 : stack.last();
        if (!remaining.isEmpty())
            --remaining.last();
        if (n.parent >= 0) {
            DirNode &p = out[n.parent];
            const int sib = int(p.children.size());
            p.children.append(idx);
            n.path = p.depth == 0 ? QString::number(sib) : p.path + u'/' + QString::number(sib);
            const QString name = getString(kid(n.dir, 0x0422));
            n.namePath = p.depth == 0 ? name : p.namePath + u'$' + name;
        }
        out.append(n);
        stack.append(idx);
        remaining.append(count);
        ++idx;
    }
    return out;
}

const DirNode *director(const QList<DirNode> &tree, Handle h)
{
    for (const DirNode &d : tree)
        if (d.handle == h && d.depth > 0)
            return &d;
    return nullptr;
}

const DirNode *directorByPath(const QList<DirNode> &tree, const QString &p)
{
    for (const DirNode &d : tree)
        if (d.depth > 0 && d.path == p)
            return &d;
    return nullptr;
}

const DirNode *directorByName(const QList<DirNode> &tree, const QString &namePath)
{
    for (const DirNode &d : tree)
        if (d.depth > 0 && d.namePath == namePath)
            return &d;
    return nullptr;
}

EditTree editTree(Scene &s)
{
    EditTree t;
    const QList<DirNode> tree = directors(s);
    for (const DirNode &d : tree) {
        EditTree::Node n;
        n.entry = *d.entry;
        n.id = d.index < s.directors.size() ? s.directors[d.index] : DirectorId{};
        n.children = d.children;
        t.nodes.append(n);
    }
    return t;
}

void commitTree(Runtime &rt, Scene &s, const EditTree &t)
{
    // Old paths by handle, to rewrite the channels' 02C0 (S§12.3).
    QHash<Handle, QString> oldPath;
    for (const DirNode &d : directors(s))
        oldPath.insert(d.handle, d.path);
    Element *list = path(s.document(), {0x0740, 0x0740, 0x0744});
    if (!list)
        return;
    // Keep the list's trailing non-entry children (trailer) after the entries.
    QList<Element> tail;
    for (const Element &e : list->children)
        if (e.id != 0x042F && e.id != 0x0430)
            tail.append(e);
    list->children.clear();
    list->parts.clear();
    s.directors.clear();
    std::function<void(int)> putNode = [&](int i) {
        const EditTree::Node &n = t.nodes[i];
        list->appendChild(n.entry);
        list->appendChild(Element::leaf(0x0430, u32Bytes(quint32(n.children.size()))));
        s.directors.append(n.id);
        for (int k : n.children)
            putNode(k);
    };
    if (!t.nodes.isEmpty())
        putNode(0);
    for (const Element &e : tail)
        list->appendChild(e);
    // Rewrite the channel paths of directors whose path changed.
    QHash<QString, QString> remap;
    for (const DirNode &d : directors(s))
        if (oldPath.contains(d.handle) && oldPath.value(d.handle) != d.path)
            remap.insert(oldPath.value(d.handle), d.path);
    if (!remap.isEmpty()) {
        for (Container *k : rt.preorder(s, true)) {
            bool touched = false;
            for (const QString &owner : model::channelOwners(&k->get().el)) {
                Element *l = model::channelList(const_cast<Element *>(&k->get().el), owner);
                if (!l)
                    continue;
                for (Element &ch : l->children)
                    if (ch.id == 0x02A0 && remap.contains(channelDirector(&ch)))
                        touched = true;
            }
            if (!touched)
                continue;
            Element *el = &k->mut().el;
            for (const QString &owner : model::channelOwners(el))
                if (Element *l = model::channelList(el, owner))
                    for (Element &ch : l->children)
                        if (ch.id == 0x02A0)
                            if (const QString p = channelDirector(&ch); remap.contains(p))
                                setString(kid(&ch, 0x02C0), remap.value(p));
            model::syncTransformCopy(el);
            rt.containerChanged(*k);
        }
    }
    s.directorLengths.clear();
    s.directorExtents.clear();
    for (const DirectorId &d : s.directors) {
        rt.bind(d.handle, Obj::Director, s.handle);
        for (Handle e : d.events)
            rt.bind(e, Obj::Event, s.handle, d.handle);
        for (const ActionId &a : d.actions) {
            rt.bind(a.handle, Obj::ActionChannel, s.handle, d.handle);
            for (Handle k : a.keys)
                rt.bind(k, Obj::ActionKey, s.handle, d.handle);
        }
        if (!s.runs.contains(d.handle))
            s.runs.insert(d.handle, DirectorRun{});
    }
    rt.touch(s);
    rt.structureChanged(s);
}

Element *channelBody(Element *ch)
{
    if (!ch)
        return nullptr;
    if (ch->id == 0x02A9)
        return ch; // a sub-channel of a split channel (S§12.3)
    for (Element &k : ch->children)
        if (k.id != 0x02C0 && k.id != 0x02A4 && k.id != 0x02A5 && k.id != 0x02A1)
            return &k;
    return nullptr;
}

QString channelName(Element *ch)
{
    return getString(kid(channelBody(ch), 0x02B1));
}

QString channelDirector(Element *ch)
{
    return getString(kid(ch, 0x02C0));
}

quint32 channelClassId(Element *ch)
{
    if (ch && ch->id == 0x02A9)
        return 1; // a sub-channel: a float curve (CChannelFloat, keys 05B9)
    return ch ? u32(ch->payload()) : 0;
}

QList<Element *> subChannels(Element *ch)
{
    return model::subChannels(ch);
}

const MediaAnimProp *mediaAnimProp(const QString &p)
{
    static const MediaAnimProp props[] = {
        {"POS_X", "PosX", 0x1103, false, 0},          {"POS_Y", "PosY", 0x1104, false, 0},
        {"SIZE_X", "SizeX", 0x1105, false, 100},      {"SIZE_Y", "SizeY", 0x1106, false, 100},
        {"CROP_LEFT", "CropLeft", 0x1107, false, 0},  {"CROP_RIGHT", "CropRight", 0x1108, false, 0},
        {"CROP_TOP", "CropTop", 0x1109, false, 0},    {"CROP_BOTTOM", "CropBottom", 0x110A, false, 0},
        {"CENTER_X", "CenterX", 0x1153, false, 0},    {"CENTER_Y", "CenterY", 0x1154, false, 0},
        {"ALPHA", "Alpha", 0x110B, false, 100},       {"AUDIO_VOLUME", "AudioVolume", 0x110E, false, 100},
        {"PRIORITY", "Priority", 0x110C, true, 0},
    };
    for (const MediaAnimProp &m : props)
        if (p.compare(QLatin1String(m.property), Qt::CaseInsensitive) == 0 || p == QLatin1String(m.name))
            return &m;
    return nullptr;
}

int mediaActorChannel(const QString &actor, bool *clip)
{
    if (actor.startsWith(QLatin1String("GFX"))) { // a GFX channel (GFX§2.7)
        if (clip)
            *clip = false;
        return actor.mid(3).toInt();
    }
    const bool c = actor.startsWith(QLatin1String("CLIPIN"));
    if (!c && !actor.startsWith(QLatin1String("VIDEOIN")))
        return 0;
    if (clip)
        *clip = c;
    return actor.mid(c ? 6 : 7).toInt();
}

QString channelClassName(Element *ch)
{
    switch (channelClassId(ch)) {
    case 30: return QStringLiteral("CVChannelTarga3200Clip"); // the Clip channel (CL§4.1)
    case 5: return QStringLiteral("CChannelPos");
    case 6: return QStringLiteral("CChannelRot");
    case 7: return QStringLiteral("CChannelScale");
    case 3: return QStringLiteral("CChannelBool");
    case 2: return QStringLiteral("CChannelInt");
    case 29: return QStringLiteral("CVChannelPushButton"); // 02BB: a plugin button (TL§1.5, S§12.3)
    case 24: return QStringLiteral("CChannelMaterialPtr");
    case 28: return QStringLiteral("CChannelMaterial");
    default: break;
    }
    if (Element *b = channelBody(ch); b && b->id == 0x02AC)
        return QStringLiteral("CChannelInt");
    return QStringLiteral("CChannelFloat");
}

QString keyClassName(Element *ch)
{
    QString c = channelClassName(ch);
    if (channelClassId(ch) == 30)
        return QStringLiteral("CVKeyframeTarga3200Clip");
    if (channelClassId(ch) == 29)
        return QStringLiteral("CVKeyframePushButton");
    if (c.startsWith(QLatin1String("CChannelMaterial")))
        return QStringLiteral("CKeyframeMaterial"); // A§4.1
    return c.replace(QLatin1String("CChannel"), QLatin1String("CKeyframe"));
}

Element *keyList(Element *ch)
{
    return kid(channelBody(ch), 0x02AE);
}

QList<Element *> keys(Element *ch)
{
    QList<Element *> out;
    if (Element *l = keyList(ch))
        for (Element &k : l->children)
            out.append(&k);
    return out;
}

double keyTime(const Element *k)
{
    return getF64(kid(k, 0x05C6));
}

ChannelRef findChannel(Runtime &rt, Handle h, bool forWrite)
{
    ChannelRef r;
    const HandleRef *ref = rt.ref(h);
    if (!ref)
        return r;
    Container *k = rt.container(ref->container);
    if (!k)
        return r;
    const auto &chs = k->get().channels;
    for (auto it = chs.begin(); it != chs.end(); ++it)
        for (int i = 0; i < it.value().size(); ++i) {
            const ChannelId &id = it.value()[i];
            int sub = -1;
            if (id.handle != h) {
                for (int j = 0; j < id.subs.size() && sub < 0; ++j)
                    if (id.subs[j].handle == h)
                        sub = j;
                if (sub < 0)
                    continue;
            }
            r.container = k;
            r.owner = it.key();
            r.index = i;
            ContainerData &d = forWrite ? k->mut() : *k->data;
            Element *list = model::channelList(&d.el, r.owner);
            int n = 0;
            Element *top = nullptr;
            if (list)
                for (Element &ch : list->children)
                    if (ch.id == 0x02A0 && n++ == i)
                        top = &ch;
            ChannelId *topId = &d.channels[r.owner][i];
            if (sub < 0) {
                r.channel = top;
                r.id = topId;
                return r;
            }
            const QList<Element *> subs = subChannels(top);
            if (sub >= subs.size() || sub >= topId->subs.size())
                return ChannelRef{};
            r.parent = top;
            r.parentId = topId;
            r.sub = sub;
            r.channel = subs[sub];
            r.id = &topId->subs[sub];
            return r;
        }
    return r;
}

namespace {

// channelsOf per (scene, director path), valid while the scene's structure
// and every stage object's data stay (animation of every field: NS-1).
struct ChannelsCache {
    quint64 revision = 0;
    QList<QPair<const ContainerData *, quint64>> signature;
    QList<ChannelRef> refs;
};
// A container without channels is only checked for still having none.
QPair<const ContainerData *, quint64> signatureOf(const Container &k)
{
    if (k.data->channels.isEmpty())
        return {nullptr, 0};
    return {k.data.get(), k.data->version};
}

QHash<QPair<Handle, QString>, ChannelsCache> &channelsCaches()
{
    static QHash<QPair<Handle, QString>, ChannelsCache> c;
    return c;
}

} // namespace

QList<ChannelRef> channelsOf(Runtime &rt, Scene &s, const QString &dirPath)
{
    const QList<Container *> objects = rt.stageObjects(s);
    auto &caches = channelsCaches();
    const QPair<Handle, QString> key{s.handle, dirPath};
    if (auto it = caches.find(key); it != caches.end() && it->revision == s.revision && it->signature.size() == objects.size()) {
        bool same = true;
        for (qsizetype i = 0; i < objects.size() && same; ++i)
            same = it->signature[i] == signatureOf(*objects[i]);
        if (same)
            return it->refs;
    }
    QList<ChannelRef> out;
    for (Container *k : objects) {
        ContainerData &d = *k->data; // read only
        if (d.channels.isEmpty())
            continue; // most containers are not animated
        for (const QString &owner : model::channelOwners(&d.el)) {
            auto it = d.channels.find(owner);
            if (it == d.channels.end())
                continue;
            Element *list = model::channelList(&d.el, it.key());
            int n = 0;
            if (!list)
                continue;
            for (Element &ch : list->children) {
                if (ch.id != 0x02A0)
                    continue;
                const int i = n++;
                // A channel seen for the first time, or in another director: it joins now (a
                // loaded scene's in tree order).
                if (i < it.value().size()) {
                    ChannelId &id = it.value()[i];
                    if (const QString path = channelDirector(&ch); id.joined == 0 || id.joinedPath != path) {
                        id.joined = ++s.joinSequence;
                        id.joinedPath = path;
                    }
                }
                if (!dirPath.isNull() && channelDirector(&ch) != dirPath)
                    continue;
                ChannelRef r;
                r.container = k;
                r.owner = it.key();
                r.index = i;
                r.channel = &ch;
                r.id = i < it.value().size() ? &it.value()[i] : nullptr;
                out.append(r);
            }
        }
    }
    // Stage order (VR§5.3 [V m02_anim_edits]): actors in the order their first channel joined the
    // director (creation, or a move: appended after the rows there, MS§4.3), within one actor the
    // owner groups as listed, the channels of a plugin by name.
    {
        QHash<QPair<Container *, QString>, quint64> first;
        QList<QString> dirs;
        dirs.reserve(out.size());
        for (const ChannelRef &r : std::as_const(out)) {
            dirs << channelDirector(r.channel);
            const quint64 h = r.id ? r.id->joined : std::numeric_limits<quint64>::max();
            auto it = first.find({r.container, dirs.last()});
            if (it == first.end())
                first.insert({r.container, dirs.last()}, h);
            else
                *it = std::min(*it, h);
        }
        struct Item {
            quint64 actor;
            int pos;  // the walk's position: owner groups and their lists
            int group; // the first position of the owner group
            QString name;
        };
        QList<Item> items;
        items.reserve(out.size());
        for (int i = 0; i < out.size(); ++i) {
            const ChannelRef &r = out[i];
            int group = i;
            while (group > 0 && out[group - 1].container == r.container && out[group - 1].owner == r.owner)
                --group;
            const bool byName = !r.owner.isEmpty() && r.owner != QLatin1String("TRANSFORMATION");
            items.append({first.value({r.container, dirs[i]}), i, group, byName ? channelName(r.channel) : QString()});
        }
        QList<int> order(out.size());
        std::iota(order.begin(), order.end(), 0);
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
            const Item &x = items[a], &y = items[b];
            if (x.actor != y.actor)
                return x.actor < y.actor;
            if (x.group != y.group)
                return x.group < y.group;
            if (x.name != y.name)
                return x.name < y.name;
            return x.pos < y.pos;
        });
        QList<ChannelRef> sorted;
        sorted.reserve(out.size());
        for (int i : std::as_const(order))
            sorted.append(out[i]);
        out = std::move(sorted);
    }
    if (caches.size() > 256)
        caches.clear();
    ChannelsCache &c = caches[key];
    c.revision = s.revision;
    c.signature.clear();
    for (Container *k : objects)
        c.signature.append(signatureOf(*k));
    c.refs = out;
    return out;
}

double offsetChain(const QList<DirNode> &tree, const DirNode &d)
{
    double o = 0;
    for (const DirNode *p = &d; p && p->depth > 0; p = p->parent >= 0 ? &tree[p->parent] : nullptr)
        o += getF64(kid(p->dir, 0x0423));
    return o;
}

double directorTime(Runtime &rt, Scene &s, Handle d)
{
    const DirectorRun r = s.runs.value(d);
    if (r.direction == 0)
        return r.time;
    DirectorClock c;
    c.baseTime = r.time;
    c.baseNs = r.baseNs;
    c.direction = r.direction;
    c.stopAt = r.stopAt;
    c.fieldRate = rt.fieldRate;
    return c.timeAt(rt.clock.nsecsElapsed());
}

void touchLength(Scene &s, const QString &dirPath)
{
    Q_UNUSED(dirPath);
    s.directorLengths.clear();
    s.directorExtents.clear();
}

double directorLength(Runtime &rt, Scene &s, const DirNode &d, bool *infinite, double *innerEnd)
{
    if (auto it = s.directorLengths.find(d.path); it != s.directorLengths.end()) {
        if (auto e = s.directorExtents.find(d.path); e != s.directorExtents.end()) {
            if (infinite)
                *infinite = e->infinite;
            if (innerEnd)
                *innerEnd = e->innerEnd;
            return *it;
        }
    }
    double end = 0, total = 0;
    bool inf = false;
    const auto extend = [&](Element *b) {
        double last = 0, first = 1e300;
        if (Element *list = kid(b, 0x02AE))
            for (Element &k : list->children) {
                last = std::max(last, keyTime(&k));
                first = std::min(first, keyTime(&k));
            }
        end = std::max(end, last);
        const bool loop = getU8(kid(b, 0x02B4)) != 0, swing = getU8(kid(b, 0x02B6)) != 0;
        const double period = getU32(kid(b, 0x02D5)) == 1 && first < 1e300 ? last - first : last;
        double len = last;
        if (loop)
            len = last + period * std::max<quint32>(1, getU32(kid(b, 0x02B5), 1));
        else if (swing)
            len = last + period; // one backward pass (RA§2.3): the counter and Infinite need Loop
        inf = inf || (loop && getU8(kid(b, 0x02C9)) != 0);
        total = std::max(total, len);
    };
    for (const ChannelRef &c : channelsOf(rt, s, d.path)) {
        Element *b = channelBody(c.channel);
        if (channelClassId(c.channel) == codec::ClipChannelClass) {
            // Clip keys (CL§4.2, CL-Q8 [V]): from the first key's time to the end of the last key.
            double first = 1e300, last = 0;
            if (Element *list = kid(b, 0x02AE))
                for (Element &k : list->children) {
                    const codec::ClipKey ck = codec::decodeClipKey(&k);
                    first = std::min(first, ck.time);
                    last = std::max(last, ck.time + ck.length);
                    end = std::max(end, ck.time);
                }
            if (first < 1e300)
                total = std::max(total, last - first);
            continue;
        }
        extend(b);
        if (Element *split = kid(b, 0x02D8)) // X, Y, Z of a split channel (S§12.3)
            for (Element &axis : split->children)
                if (axis.id == 0x02A9)
                    extend(&axis);
    }
    if (Element *actions = kid(d.dir, 0x042B)) // action keys count: the last one may be past every channel
        for (Element &a : actions->children)
            if (a.id == 0x02CB)
                extend(&a);
    if (Element *ev = path(d.dir, {0x042A, 0x02CE, 0x02AE}))
        for (Element &k : ev->children) {
            end = std::max(end, keyTime(&k));
            total = std::max(total, keyTime(&k));
        }
    if (infinite)
        *infinite = inf;
    if (innerEnd)
        *innerEnd = end;
    s.directorExtents.insert(d.path, {inf, end});
    auto it = s.directorLengths.find(d.path);
    if (it != s.directorLengths.end())
        return *it;
    s.directorLengths.insert(d.path, total);
    return total;
}

namespace {

// The prepared channel of a channel element of `k`, decoded once per channel
// content (keyed by a hash of the element: value writes and other edits of
// the container keep it).
const render::PreparedChannel *prepared(Container &k, const Element *ch)
{
    if (k.preparedData != k.data.get() || k.preparedVersion != k.data->version) {
        k.preparedByElement.clear();
        k.preparedData = k.data.get();
        k.preparedVersion = k.data->version;
    } else if (auto it = k.preparedByElement.constFind(ch); it != k.preparedByElement.constEnd()) {
        return *it;
    }
    QByteArray bytes;
    codec::ElementStream::serializeElement(*ch, bytes);
    const size_t h = qHash(bytes);
    if (auto it = k.prepared.constFind(h); it != k.prepared.constEnd()) {
        k.preparedByElement.insert(ch, it->get());
        return it->get();
    }
    if (k.prepared.size() > 64) {
        k.prepared.clear();
        k.preparedByElement.clear();
    }
    Element tmp(0x0223);
    tmp.setPayload(u32Bytes(1));
    tmp.appendChild(*ch);
    const QList<codec::SceneChannel> decoded = codec::decodeChannelList(&tmp);
    std::shared_ptr<const render::PreparedChannel> p;
    if (!decoded.isEmpty() && (!decoded.first().keys.isEmpty() || decoded.first().axes.size() >= 3))
        p = std::make_shared<const render::PreparedChannel>(decoded.first());
    k.prepared.insert(h, p);
    k.preparedByElement.insert(ch, p.get());
    return p.get();
}

// Writes one channel's value; true when a script callback ran (VR§5.3: right after the write).
bool writeValue(Runtime &rt, Container &k, const QString &owner, Element *ch, const render::ChannelValue &v,
                ScriptHooks::Callback mode = ScriptHooks::Callback::IfChanged)
{
    if (owner == QLatin1String("SCRIPT")) {
        // A script parameter (VR§5.3): the script host stores the value and calls
        // OnParameterChanged before the next channel is written.
        if (rt.scripts) {
            const QByteArray p = kid(channelBody(ch), 0x02A3) ? kid(channelBody(ch), 0x02A3)->payload() : QByteArray();
            const QByteArray name = p.size() >= 2 ? p.mid(2, qMin(int(u16(p)), int(p.size()) - 2)) : QByteArray();
            return rt.scripts->parameterWritten(k, name, v.kind == render::ChannelValue::Bool ? double(v.flag) : v.scalar, mode);
        }
        return false;
    }
    const QString prop = getString(kid(channelBody(ch), 0x02A3)).toUpper();
    auto put3 = [&](Element *e, const render::Vec3d &x) {
        const float f[3] = {float(x.x), float(x.y), float(x.z)};
        setVec(e, f, 3);
    };
    if (!k.actor.isEmpty()) {
        // Scene-level actors (A§4.3): camera fields, scene light position, currentCamera.
        Scene *s = rt.scene(k.scene);
        Element *e = s ? rt.actorElement(*s, k.actor) : nullptr;
        if (!e)
            return false;
        if (mediaActorChannel(k.actor)) {
            // A Live / Clip channel's DVE floats and Priority (CL§4.1): the record fields a GET
            // reads; the renderers animate their own copies (LiveScene::mediaChannels).
            if (const MediaAnimProp *m = mediaAnimProp(prop); m && (v.kind == render::ChannelValue::Float || v.kind == render::ChannelValue::Int)) {
                if (Element *f = kid(e, m->field)) {
                    if (m->integer)
                        setU32(f, quint32(qint32(std::lround(v.scalar))));
                    else
                        setF32(f, float(v.scalar));
                }
                rt.globalsChanged(*s, false);
            }
            return false;
        }
        if (k.actor == QLatin1String("SCENE")) {
            if (prop == QLatin1String("CURRENT_CAMERA") || prop == QLatin1String("CURRENTCAMERA"))
                s->currentCamera = std::clamp(int(std::lround(v.scalar)), 1, 16);
            return false;
        }
        if (v.kind == render::ChannelValue::Position)
            put3(boxed(e, 0x0650, 0x0650), v.vector);
        else if (k.actor.startsWith(QLatin1String("CAMERA")) && v.kind == render::ChannelValue::Float) {
            if (prop == QLatin1String("PAN") || prop == QLatin1String("TILT") || prop == QLatin1String("TWIST")) {
                // 0275 = (tilt, pan, twist) (S§10).
                Element *r = boxed(e, 0x0275, 0x0670);
                auto x = getVec(r, 3);
                x[prop == QLatin1String("TILT") ? 0 : prop == QLatin1String("PAN") ? 1 : 2] = float(v.scalar);
                const float f[3] = {x[0], x[1], x[2]};
                setVec(r, f, 3);
            } else if (prop == QLatin1String("ZOOM")) {
                Element *fov = kid(e, 0x0278);
                auto x = getVec(fov, 2, {72.734f, 45, 0, 0});
                x[1] = float(v.scalar);
                const float f[2] = {x[0], x[1]};
                setVec(fov, f, 2);
            }
        }
        if (k.actor.startsWith(QLatin1String("CAMERA")))
            rt.cameraChanged(*s, k.actor.mid(6).toInt() - 1, false);
        else
            rt.lightChanged(*s, k.actor.mid(5).toInt() - 1, false);
        return false;
    }
    Element *c = &k.mutValues().el;
    if (owner == QLatin1String("TRANSFORMATION")) {
        Element *t = model::transformation(c);
        Element *to = v.kind == render::ChannelValue::Position   ? boxed(t, 0x0650, 0x0650)
                      : v.kind == render::ChannelValue::Rotation ? boxed(t, 0x0670, 0x0670)
                      : v.kind == render::ChannelValue::Scaling  ? path(t, {0x0680, 0x0680, 0x0410})
                                                                 : nullptr;
        if (to) {
            render::Vec3d value = v.vector; // a split channel keeps the axes without keys (S§12.3)
            if (v.axes != 7 && to->payloadSize() >= 12) {
                float now[3];
                std::memcpy(now, to->payload().constData(), sizeof now);
                value = render::Vec3d{v.axes & 1 ? v.vector.x : double(now[0]), v.axes & 2 ? v.vector.y : double(now[1]), v.axes & 4 ? v.vector.z : double(now[2])};
            }
            put3(to, value);
        }
        model::syncTransformCopy(c);
        rt.containerValuesChanged(k, false);
        return false;
    } else if (owner == QLatin1String("MATERIAL_DEFINITION") && v.kind == render::ChannelValue::Color) {
        // FX§8.2: BASE_COLOR (PBR key 11), EMISSIVE_COLOR (key 12); a component without keys stays.
        const quint32 key = prop == QLatin1String("BASE_COLOR") ? 11 : prop == QLatin1String("EMISSIVE_COLOR") ? 12 : 0;
        Element *md = kid(tableValue(c, 1), 0x0600);
        if (Element *e = key ? path(tableValue(md, key), {0x0001, 0x0410}) : nullptr) {
            auto x = getVec(e, 4, {0, 0, 0, 1});
            for (int i = 0; i < 4; ++i)
                if (v.axes & (1u << i))
                    x[size_t(i)] = float(v.color[i]);
            setVec(e, x.data(), 4);
        }
        rt.containerAnimated(k);
        return false;
    } else if (owner == QLatin1String("ALPHA") && v.kind == render::ChannelValue::Float) {
        setF32(path(c, {0x0302, 0x0220, 0x0226}), float(v.scalar / 100.0));
        rt.containerValuesChanged(k, false);
        return false;
    } else if (owner == QLatin1String("TEXTURE") && v.kind == render::ChannelValue::Float) {
        // POSITION*X … (S§12.3): the value a GET reads; LiveScene draws its own.
        static const struct { const char *name; quint16 id; int n; float def; } fields[] = {
            {"POSITION", 0x077A, 2, 0}, {"CENTER", 0x0772, 2, 0}, {"ROTATION", 0x077C, 3, 0}, {"SCALING", 0x077D, 2, 1}};
        Element *t = kid(kid(c, 0x0322), 0x0770);
        const int axis = prop.endsWith(QLatin1String("*X")) ? 0 : prop.endsWith(QLatin1String("*Y")) ? 1 : prop.endsWith(QLatin1String("*Z")) ? 2 : -1;
        for (const auto &f : fields)
            if (prop.section(u'*', 0, 0) == QLatin1String(f.name) && axis >= 0 && axis < f.n) {
                if (Element *e = kid(t, f.id)) {
                    auto x = getVec(e, f.n, {f.def, f.def, f.def, f.def});
                    x[size_t(axis)] = float(v.scalar);
                    setVec(e, x.data(), f.n);
                }
                rt.containerValuesChanged(k, false);
            }
        return false;
    } else if (owner == QLatin1String("WINDOW_MASK") && v.kind == render::ChannelValue::Float) {
        const quint16 id = prop == QLatin1String("X") ? 0x0A01 : prop == QLatin1String("Y") ? 0x0A02
                           : prop == QLatin1String("WIDTH") ? 0x0A03 : prop == QLatin1String("HEIGHT") ? 0x0A04 : 0;
        if (Element *e = id ? path(c, {0x0331, 0x0A00, id}) : nullptr)
            setF32(e, float(v.scalar));
        rt.containerValuesChanged(k, false);
        return false;
    } else if (owner.isEmpty() && prop == QLatin1String("ACTIVE")) {
        setU8(kid(c, 0x0301), v.flag || v.scalar != 0);
    } else if (owner == QLatin1String("GEOM") || owner.startsWith(QLatin1String("FUNCTION*")) || owner == QLatin1String("SHADER")) {
        Element *inst = owner == QLatin1String("GEOM") ? model::geometryPlugin(c)
                        : owner == QLatin1String("SHADER") ? path(c, {0x0335, 0x0A80}) : model::functionItem(c, owner.mid(9));
        Element *block = kid(inst, 0x0624);
        if (!block)
            return false;
        const QString name = getString(kid(channelBody(ch), 0x02A3));
        for (size_t i = 0; i + 2 < block->children.size(); ++i) {
            if (block->children[i].id != 0x062E || getString(&block->children[i]) != name)
                continue;
            Element &val = block->children[i + 2];
            if (val.id == 0x062A)
                setF32(&val, float(v.scalar));
            else if (val.id == 0x062D)
                setU32(&val, quint32(qint32(std::lround(v.scalar))));
            else if (val.id == 0x0625)
                setU8(&val, v.flag || v.scalar != 0);
            break;
        }
        rt.containerAnimated(k);
        return false;
    }
    rt.containerChanged(k, false);
    return false;
}

} // namespace

void evaluate(Runtime &rt, Scene &s, Handle d)
{
    const QList<DirNode> tree = directors(s);
    const DirNode *dn = director(tree, d);
    if (!dn)
        return;
    const double t = directorTime(rt, s, d) - offsetChain(tree, *dn);
    // Also the sub-directors (SHOW moves them too, A§6.1). The jobs first: a callback may change
    // the scene (VR§5.3), the channels are then found again by handle.
    struct Job {
        ChannelRef ref;
        Handle channel = 0;
        double local = 0;
    };
    QList<Job> jobs;
    QList<const DirNode *> todo{dn};
    for (int i = 0; i < todo.size(); ++i)
        for (int c : todo[i]->children)
            todo.append(&tree[c]);
    for (const DirNode *x : todo) {
        const double local = x == dn ? t : t - (offsetChain(tree, *x) - offsetChain(tree, *dn));
        s.evaluatedTimes.insert(x->handle, local + offsetChain(tree, *x));
        for (const ChannelRef &c : channelsOf(rt, s, x->path))
            if (channelClassId(c.channel) != codec::ClipChannelClass) // clip keys drive the players from the renderers (CL§4.3)
                jobs.append({c, c.id ? c.id->handle : 0, local});
    }
    s.runs[d].evaluatedAt = directorTime(rt, s, d);
    bool moved = false; // a callback ran: the refs may point into replaced data
    for (const Job &j : std::as_const(jobs)) {
        ChannelRef c = j.ref;
        if (moved) {
            if (!j.channel)
                continue;
            c = findChannel(rt, j.channel, false);
            if (!c.valid() || c.isSub())
                continue;
        }
        const render::PreparedChannel *p = prepared(*c.container, c.channel);
        if (!p)
            continue;
        if (const auto v = p->evaluate(j.local))
            moved = writeValue(rt, *c.container, c.owner, c.channel, *v) || moved;
    }
}

void evaluateChannel(Runtime &rt, Scene &s, Handle channel, ScriptHooks::Callback mode)
{
    ChannelRef c = findChannel(rt, channel, false);
    if (c.valid() && c.isSub() && c.parentId) // an axis of a split channel: the whole channel
        c = findChannel(rt, c.parentId->handle, false);
    if (!c.valid() || c.isSub() || channelClassId(c.channel) == codec::ClipChannelClass)
        return;
    const QList<DirNode> tree = directors(s);
    const DirNode *x = directorByPath(tree, channelDirector(c.channel));
    if (!x || x->depth == 0)
        return;
    // The director's current time: its own, or that of the director whose run or SHOW moves it.
    double time = directorTime(rt, s, drivingDirector(rt, tree, s, *x));
    if (s.runs.value(x->handle).direction == 0 && drivingDirector(rt, tree, s, *x) == x->handle)
        if (const auto it = s.evaluatedTimes.constFind(x->handle); it != s.evaluatedTimes.cend())
            time = *it;
    const render::PreparedChannel *p = prepared(*c.container, c.channel);
    if (!p)
        return;
    if (const auto v = p->evaluate(time - offsetChain(tree, *x)))
        writeValue(rt, *c.container, c.owner, c.channel, *v, mode);
}

void evaluateObject(Runtime &rt, Scene &s, Container &k, const QString &owner)
{
    if (k.get().channels.isEmpty())
        return;
    if (!owner.isNull()) {
        // Only a read of an animated owner needs its values (a material read does not).
        bool animated = false;
        for (auto it = k.get().channels.cbegin(); it != k.get().channels.cend() && !animated; ++it)
            animated = it.key() == owner || (owner == QLatin1String("FUNCTION") && it.key().startsWith(QLatin1String("FUNCTION*")));
        if (!animated)
            return;
    }
    // A cheap first check: the field of the run clock and the run states.
    bool anyRunning = false;
    double quick = std::floor(double(rt.clock.nsecsElapsed()) * 1e-9 * rt.fieldRate);
    for (auto it = s.runs.cbegin(); it != s.runs.cend(); ++it) {
        anyRunning = anyRunning || it->direction != 0;
        quick = quick * 1.0000007 + it->direction * 3 + it->time + double(it->baseNs % 1000003) + double(it.key() % 101);
    }
    if (!anyRunning || (k.evaluatedQuick == quick && k.evaluatedData == k.data.get()))
        return;
    k.evaluatedQuick = quick;
    k.evaluatedData = k.data.get();
    const QList<DirNode> tree = directors(s);
    // The object's channels with the running director that drives each.
    struct Job {
        ChannelRef ref;
        double local = 0;
    };
    QList<Job> jobs;
    double stamp = 0;
    for (const QString &owner : model::channelOwners(&k.get().el))
        if (Element *list = model::channelList(const_cast<Element *>(&k.get().el), owner))
            for (Element &ch : list->children) {
                if (ch.id != 0x02A0 || owner == QLatin1String("SCRIPT") || channelClassId(&ch) == codec::ClipChannelClass)
                    continue; // script parameters change with the logic tick only (VR§6.1); clip keys: the renderers
                const QString path = channelDirector(&ch);
                for (const DirNode &d : tree) {
                    if (s.runs.value(d.handle).direction == 0 || (path != d.path && !path.startsWith(d.path + u'/')))
                        continue;
                    const DirNode *x = directorByPath(tree, path);
                    Job j;
                    j.ref.container = &k;
                    j.ref.owner = owner;
                    j.ref.channel = &ch;
                    j.local = directorTime(rt, s, d.handle) - offsetChain(tree, x ? *x : d);
                    stamp = stamp * 1.000003 + j.local + double(jobs.size());
                    jobs << j;
                    break;
                }
            }
    // Times snap to fields while running: reads within one field reuse the values.
    if (jobs.isEmpty() || k.evaluatedStamp == stamp)
        return;
    k.evaluatedStamp = stamp;
    for (const Job &j : std::as_const(jobs)) {
        const render::PreparedChannel *p = prepared(k, j.ref.channel);
        if (!p)
            continue;
        if (const auto v = p->evaluate(j.local))
            writeValue(rt, k, j.ref.owner, j.ref.channel, *v);
    }
}

void evaluateRunning(Runtime &rt, Scene &s)
{
    for (const DirectorId &d : s.directors) {
        const DirectorRun &r = s.runs.value(d.handle);
        if (r.direction != 0 && directorTime(rt, s, d.handle) != r.evaluatedAt)
            evaluate(rt, s, d.handle);
    }
}

QSet<Handle> mergedDirectors(Runtime &rt, const Scene &s)
{
    // Every change of a merged director is a structure change (merge, split, load, undo).
    if (s.mergedDirectorsRevision == s.revision)
        return s.mergedDirectorsCache;
    QSet<Handle> out;
    for (Container *k : rt.preorder(s, true))
        if (const Handle m = k->get().mergedDirector)
            out.insert(m);
    s.mergedDirectorsCache = out;
    s.mergedDirectorsRevision = s.revision;
    return out;
}

double runLength(Runtime &rt, Scene &s, const QList<DirNode> &tree, const DirNode &d, bool *infinite)
{
    bool inf = false;
    double len = directorLength(rt, s, d, &inf);
    const QSet<Handle> merged = mergedDirectors(rt, s);
    if (!merged.isEmpty()) {
        QList<QPair<int, bool>> inside;
        for (int ci : d.children)
            inside.append({ci, merged.contains(d.handle) || merged.contains(tree[ci].handle)});
        for (int i = 0; i < inside.size(); ++i) {
            const auto [index, in] = inside[i];
            if (in) {
                bool sub = false;
                len = std::max(len, directorLength(rt, s, tree[index], &sub));
                inf = inf || sub;
            }
            for (int ci : tree[index].children)
                inside.append({ci, in || merged.contains(tree[ci].handle)});
        }
    }
    if (infinite)
        *infinite = inf;
    return len;
}

Handle drivingDirector(Runtime &rt, const QList<DirNode> &tree, const Scene &s, const DirNode &d)
{
    if (s.runs.value(d.handle).direction != 0)
        return d.handle;
    for (int p = d.parent; p > 0; p = tree[p].parent)
        if (s.runs.value(tree[p].handle).direction != 0)
            return tree[p].handle;
    // MS§10 [I]: the directors inside a merged geometry have the time of its merged
    // director, also while it stands.
    const QSet<Handle> merged = mergedDirectors(rt, s);
    if (!merged.isEmpty())
        for (int p = d.parent; p > 0; p = tree[p].parent)
            if (merged.contains(tree[p].handle))
                return tree[p].handle;
    return d.handle;
}

QList<DirectorClock> clocks(Runtime &rt, Scene &s)
{
    QList<DirectorClock> out;
    const QList<DirNode> tree = directors(s);
    for (const DirNode &d : tree) {
        if (d.depth == 0)
            continue;
        // The run that moves this director's channels (evaluate()): its own, else that of the
        // nearest running director above it (a director drives its sub-directors; MS§10 [I]:
        // also the directors inside a merged geometry under its merged director).
        DirectorRun r = s.runs.value(drivingDirector(rt, tree, s, d));
        // Standing: where its channels were last put (a SHOW or the end of a run of a
        // director above it moved them without a run of its own).
        if (r.direction == 0)
            if (const auto it = s.evaluatedTimes.constFind(d.handle); it != s.evaluatedTimes.cend())
                r.time = *it;
        // A channel's time is the run's time less the offsets of the director and of those
        // above it (evaluate(): local = time − offsetChain): the views and the program apply
        // the clock's time as it is.
        const double off = offsetChain(tree, d);
        DirectorClock c;
        c.path = d.path;
        c.handle = d.handle;
        c.baseTime = r.time - off;
        c.baseNs = r.baseNs;
        c.direction = r.direction;
        c.stopAt = r.stopAt - off; // NaN stays NaN
        c.fieldRate = rt.fieldRate;
        out.append(c);
    }
    return out;
}

} // namespace obc::native::stage
