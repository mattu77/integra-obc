// FBX scene import (specs/protocol/fbx-import.md, cited FX§n): the ImportFBXTask of
// `IMPORTER*TASKS NEW|GET_OR_CREATE|NEW_NAMED_TASK "<file>.fbx"` (FX§1.2), `SCENE IMPORT`
// (FX§1.3) and the scene they write (FX§2–§11) from a fbximport::Plan. The file is read by
// our own reader (codec/FbxFile.h); embedded media is decoded from memory, nothing is
// written beside the source (FX§1.7).
#include "AssetStore.h"
#include "Commands.h"
#include "Elements.h"
#include "FbxImport.h"
#include "Model.h"
#include "Persistence.h"
#include "ScriptBridge.h"
#include "Stage.h"
#include "Templates.h"

#include "codec/FbxFile.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>

#include <cmath>

namespace obc::native {

using namespace el;

namespace {

QString folderPath(QString f)
{
    f = fmt::engineString(f).trimmed();
    if (!f.startsWith(u'/'))
        f.prepend(u'/');
    while (f.size() > 1 && f.endsWith(u'/'))
        f.chop(1);
    return f;
}

QString joined(const QString &folder, const QString &name)
{
    return (folder == QLatin1String("/") ? QString() : folder) + u'/' + name;
}

void set3(Element *e, const std::array<double, 3> &v)
{
    const float f[3] = {float(v[0]), float(v[1]), float(v[2])};
    setVec(e, f, 3);
}

// The key/value entry `key` of a table, appended when the template has none.
Element *ensureValue(Element *table, quint32 key, const QByteArray &payload)
{
    if (Element *v = tableValue(table, key))
        return v;
    if (!table)
        return nullptr;
    Element e(0x0007);
    e.appendPayload(u32Bytes(key));
    e.appendChild(Element::leaf(0x0410, payload));
    // Before the channel list and the trailer (S§12.3).
    int at = -1;
    for (quint16 id : {quint16(0x0223), quint16(0x2101)})
        if (at < 0)
            at = table->childIndex(id);
    if (at >= 0)
        table->insertChild(table->partOfChild(at), std::move(e));
    else
        table->appendChild(std::move(e));
    return tableValue(table, key);
}

struct SceneBuilder {
    Commands &cmd;
    Runtime &rt;
    Scene &s;
    const fbximport::Plan &plan;
    const fbximport::Options &options;
    QList<codec::AssetId> imageIds; // aligned with plan.images; null: not imported
    QHash<qint64, Container *> byFbxId;
    QList<QPair<Container *, qint64>> skins;
    QStringList errors;

    QString run(const QString &text)
    {
        Commands sub(cmd.interp(), cmd.client());
        Interpreter::Outcome o = sub.run(text);
        Reply r = o.reply;
        if (o.async) {
            bool done = false;
            o.async([&](Reply x) {
                r = x;
                done = true;
            });
            while (!done)
                QCoreApplication::processEvents(QEventLoop::AllEvents | QEventLoop::WaitForMoreEvents, 50);
        }
        if (r.error)
            errors << text.left(120) + QStringLiteral(": ") + r.reason;
        return r.payload;
    }

    QString imageRef(int index) const
    {
        return index >= 0 && index < imageIds.size() && !imageIds[index].isNull() ? imageIds[index].toEngineString(true) : QString();
    }

    Element floatKey(const fbximport::Key &k)
    {
        Element key = importKeyElement(rt, 1, 0x05B9);
        setF64(kid(&key, 0x05C6), k.time);
        setF32(kid(&key, 0x05C7), k.value);
        if (Element *h = path(&key, {0x0240, 0x0240})) {
            setF32(kid(h, 0x0241), k.leftBias);
            setF32(kid(h, 0x0243), k.leftWeight);
            setU32(kid(h, 0x0242), 0);
            setF32(kid(h, 0x0245), k.rightBias);
            setF32(kid(h, 0x0247), k.rightWeight);
            setU32(kid(h, 0x0246), 0);
            setU32(kid(h, 0x0244), 1); // lock mode 1 (single), FX§8.3
        }
        return key;
    }

    // FX§8.2: the split form, one float curve per axis.
    Element splitChannel(const fbximport::Channel &ch)
    {
        struct Form {
            quint32 classId;
            quint16 body;
            const char *name, *property;
            int axes;
            const char *axisNames;
        };
        static const Form forms[] = {{5, 0x02B2, "Position", "POSITION", 3, "XYZ"},
                                     {6, 0x02BC, "Rotation", "ROTATION", 3, "XYZ"},
                                     {7, 0x02C7, "Scaling", "SCALING", 3, "XYZ"},
                                     {38, 0x02DE, "BaseColor", "BASE_COLOR", 4, "RGBA"},
                                     {37, 0x02DD, "EmissiveColor", "EMISSIVE_COLOR", 3, "RGB"}};
        const Form &f = forms[int(ch.kind)];
        const QString dir = QString::number(ch.director); // top-level directors: Default, then one per further take
        Element e = importChannelElement(rt, f.classId, f.body, QString::fromLatin1(f.name), QString::fromLatin1(f.property), dir);
        Element *body = stage::channelBody(&e);
        if (!body)
            return e;
        const bool colour = f.classId == 37 || f.classId == 38;
        if (colour || f.classId != 5) // only float channels carry the range fields
            for (quint16 id : {quint16(0x02AB), quint16(0x02B0), quint16(0x02AA), quint16(0x02AF)})
                removeChildren(body, id);
        Element *split = splitFields(body, f.axes);
        for (int a = 0; a < f.axes; ++a) {
            Element axis = splitAxisElement(rt, QString(QChar::fromLatin1(f.axisNames[a])), dir, colour);
            if (Element *keys = kid(&axis, 0x02AE)) {
                keys->setPayload(u32Bytes(quint32(ch.axes[a].size())));
                for (const fbximport::Key &k : ch.axes[a])
                    keys->appendChild(floatKey(k));
            }
            split->appendChild(std::move(axis));
        }
        return e;
    }

    void addChannels(Container *k, const QString &owner, const QList<fbximport::Channel> &channels)
    {
        if (channels.isEmpty())
            return;
        ContainerData &d = k->mut();
        Element *list = model::channelList(&d.el, owner, true);
        if (!list) {
            errors << QStringLiteral("no channel list for ") + owner;
            return;
        }
        for (const fbximport::Channel &ch : channels)
            if (ch.kind != fbximport::Channel::Active)
                list->appendChild(splitChannel(ch));
        quint32 n = 0;
        for (const Element &c : list->children)
            n += c.id == 0x02A0;
        setU32(list, n);
    }

    void material(Container *k, const fbximport::Material &m)
    {
        const QString C = Commands::loc(k->handle);
        if (options.v4) {
            run(C + QStringLiteral("*MATERIAL_DEFINITION CREATE RenderSystemMaterialPBR"));
            {
                Element *md = kid(tableValue(&k->mut().el, 1), 0x0600);
                if (!md) {
                    errors << QStringLiteral("no PBR material template");
                    return;
                }
                setVec(path(tableValue(md, 11), {0x0001, 0x0410}), m.baseColor.data(), 4);
                setVec(path(tableValue(md, 12), {0x0001, 0x0410}), m.emissiveColor.data(), 4);
                setF32(tableValue(md, 8), m.emissiveIntensity);
                // FX§6.1: SCALE_UV is key 18 in the original's file.
                if (Element *v = ensureValue(md, 18, f32Bytes({1.0f, 1.0f})))
                    setVec(v, m.scaleUv.data(), 2);
            }
            static const char *const slotNames[3] = {"COLOR", "EMISSIVE", "AMBIENT_OCCLUSION"};
            const int images[3] = {m.colorImage, m.emissiveImage, m.aoImage};
            for (int i = 0; i < 3; ++i)
                if (const QString ref = imageRef(images[i]); !ref.isEmpty())
                    run(QStringLiteral("%1*MATERIAL_DEFINITION*%2 SET %3").arg(C, QString::fromLatin1(slotNames[i]), ref));
            addChannels(k, QStringLiteral("MATERIAL_DEFINITION"), m.channels);
            return;
        }
        installClassicMaterial(rt, *k);
        renewObject(rt, *k, QStringLiteral("MATERIAL"), Obj::Material);
        if (Element *cm = path(&k->mut().el, {0x0314, 0x0600})) {
            const std::array<float, 4> grey{0.8f, 0.8f, 0.8f, 1};
            setVec(boxedColor(cm, 0x0602), m.ambient.data(), 4);
            setVec(boxedColor(cm, 0x0604), m.diffuse.data(), 4);
            setVec(boxedColor(cm, 0x0605), m.emission.data(), 4);
            setVec(boxedColor(cm, 0x0608), m.specular.data(), 4);
            setVec(boxedColor(cm, 0x0603), grey.data(), 4);
            setF32(kid(cm, 0x0607), m.shininess * 1.28f);
            setF32(kid(cm, 0x0601), m.alpha);
            setU8(kid(cm, 0x0606), 1);
        }
        if (!m.classicTexture)
            return;
        // FX§7: a classic texture, mapping VERTEX, modulate, mipmap, repeat; without an image
        // when the file is missing.
        const Element *tpl = rt.templates().partsContainer(QStringLiteral("parts_v3b"), QStringLiteral("tex"));
        const Element *src = tpl ? tpl->child(0x0322) : nullptr;
        Element *c = &k->mut().el;
        if (!src || c->childIndex(0x0323) < 0) {
            errors << QStringLiteral("no classic texture template");
            return;
        }
        removeChildren(c, 0x0322);
        c->insertChild(c->partOfChild(c->childIndex(0x0323) + 1), *src);
        setU8(kid(c, 0x0323), 1);
        Element *t = path(c, {0x0322, 0x0770});
        setU32(kid(t, 0x077F), 2);
        setU32(kid(t, 0x0776), 8448);
        setU32(kid(t, 0x077B), 3);
        setU32(kid(t, 0x0780), 10497);
        const float zero[2] = {0, 0};
        setVec(kid(t, 0x077D), m.texScaling.data(), 2);
        setVec(kid(t, 0x077A), zero, 2);
        setVec(kid(t, 0x0772), m.texCenter.data(), 2);
        setVec(kid(t, 0x077C), m.texRotation.data(), 3);
        renewObject(rt, *k, QStringLiteral("TEXTURE"), Obj::Texture);
        const codec::AssetId id = m.classicImage >= 0 && m.classicImage < imageIds.size() ? imageIds[m.classicImage] : codec::AssetId();
        if (id.isNull()) {
            removeChildren(t, 0x078B);
        } else {
            setU32(path(t, {0x078B, 0x0004}), quint32(cmd.referenceIndex(s, id)));
            const Handle img = cmd.imageHandle(s, id);
            k->mut().objects.insert(QStringLiteral("IMAGE"), img);
            rt.bind(img, Obj::TextureImage, s.handle, k->handle, QStringLiteral("IMAGE"));
        }
    }

    Container *container(const fbximport::Node &n, Container *parent)
    {
        Container *k = rt.createContainer(s, freshContainer(rt));
        k->parent = parent;
        if (parent)
            parent->children.append(k);
        else
            s.roots.append(k);
        byFbxId.insert(n.fbxId, k);
        {
            Element *c = &k->mut().el;
            setString(kid(c, 0x0317), n.name);
            if (!n.uuid.isEmpty()) {
                bool okId = false;
                const codec::AssetId id = codec::AssetId::parse(n.uuid, &okId);
                if (okId && !id.isNull())
                    setString(kid(c, 0x0349), id.toEngineString()); // FX§1.6: VizUUID is the container uuid
            }
            if (Element *ro = kid(c, 0x034E))
                setU32(ro, n.rotationOrder);
            else
                errors << QStringLiteral("no rotation order field");
            Element *t = model::transformation(c);
            set3(boxed(t, 0x0650, 0x0650), n.position);
            set3(boxed(t, 0x0670, 0x0670), n.rotation);
            set3(path(t, {0x0680, 0x0680, 0x0410}), n.scaling);
            if (n.hasMesh) {
                Element holder(0x030D);
                Element inner(0x030D);
                inner.appendChild(inlineMeshGeometry(n.mesh, n.level0));
                holder.appendChild(std::move(inner));
                removeChildren(c, 0x030D);
                const int f = c->childIndex(0x030E);
                if (f >= 0 && f + 1 < int(c->children.size()))
                    c->insertChild(c->partOfChild(f + 1), std::move(holder));
                else
                    c->appendChild(std::move(holder));
                setU8(kid(c, 0x030E), 1);
            }
        }
        if (n.hasMesh)
            renewObject(rt, *k, QStringLiteral("GEOM"), Obj::Geometry);
        addChannels(k, QStringLiteral("TRANSFORMATION"), n.channels);
        const QString C = Commands::loc(k->handle);
        if (n.material.present)
            material(k, n.material);
        if (n.light) {
            static const char *const classes[4] = {"PointLight", "DirectionalLight", "SpotLight", "AreaLight"};
            const int type = std::clamp(n.light->type, 0, 3);
            run(QStringLiteral("%1*LIGHT CREATE %2").arg(C, QString::fromLatin1(classes[type])));
            if (Element *lt = kid(tableValue(&k->mut().el, 3), 0x05E0)) {
                const float col[4] = {n.light->color[0], n.light->color[1], n.light->color[2], 1};
                setVec(path(tableValue(lt, 1), {0x0001, 0x0410}), col, 4);
                setF32(tableValue(lt, 2), float(n.light->intensity / 100.0));
                if (type == 2) { // radians (S§11.2)
                    setF32(tableValue(lt, 6), float(n.light->innerAngle * 3.14159265358979323846 / 180.0));
                    setF32(tableValue(lt, 7), float(n.light->outerAngle * 3.14159265358979323846 / 180.0));
                }
            }
        }
        if (n.bone) {
            run(C + QStringLiteral("*FUNCTION SET BUILT_IN*FUNCTION*VertexBone"));
            const QString slot = QStringLiteral("FUNCTION*VertexBone");
            bool okAll = cmd.setPluginNumber(*k, slot, QStringLiteral("boneIndex"), n.boneIndex);
            okAll = cmd.setPluginNumber(*k, slot, QStringLiteral("parentIndex"), n.parentIndex) && okAll;
            for (int i = 0; i < 16; ++i)
                okAll = cmd.setPluginNumber(*k, slot, QStringLiteral("invBindPose_M%1%2").arg(i / 4 + 1).arg(i % 4 + 1), float(n.invBindPose[size_t(i)])) && okAll;
            if (!okAll)
                errors << QStringLiteral("VertexBone parameters of ") + n.name;
        }
        if (n.skin)
            skins.append({k, n.skinRoot});
        model::syncTransformCopy(&k->mut().el);
        {
            ContainerData &d = k->mut();
            model::allocateChannels(rt, s.handle, d);
        }
        // OBC extension (OBC_IMPORT_VISIBILITY): the container's ACTIVE, static and as a bool channel.
        if (!n.active)
            setU8(kid(&k->mut().el, 0x0301), 0);
        for (const fbximport::Channel &ch : n.channels) {
            if (ch.kind != fbximport::Channel::Active || ch.axes[0].isEmpty())
                continue;
            Commands::ChannelSpec spec{3, 0x02D0, QStringLiteral("Active"), QStringLiteral("ACTIVE")};
            const Handle h = cmd.createChannel(*k, QString(), spec, QString::number(ch.director));
            if (!h) {
                errors << QStringLiteral("no ACTIVE channel for ") + n.name;
                continue;
            }
            for (const fbximport::Key &key : ch.axes[0])
                cmd.addKey(*k, QString(), h, key.time, {double(key.value)}, true);
        }
        rt.containerChanged(*k);
        for (const fbximport::Node &child : n.children)
            container(child, k);
        return k;
    }

    void finishSkins(const QHash<Container *, const fbximport::Node *> &nodes)
    {
        for (const auto &[k, rootId] : std::as_const(skins)) {
            Container *root = byFbxId.value(rootId);
            const fbximport::Node *n = nodes.value(k);
            if (!root || !n)
                continue;
            const QString C = Commands::loc(k->handle);
            run(C + QStringLiteral("*FUNCTION SET BUILT_IN*FUNCTION*VertexSkin"));
            run(QStringLiteral("%1*FUNCTION*VertexSkin*Root SET %2").arg(C, Commands::loc(root->handle)));
            const QString slot = QStringLiteral("FUNCTION*VertexSkin");
            bool okAll = cmd.setPluginNumber(*k, slot, QStringLiteral("IgnoreMeshTransformation"), 1);
            for (int i = 0; i < 16; ++i)
                okAll = cmd.setPluginNumber(*k, slot, QStringLiteral("M_%1%2").arg(i / 4 + 1).arg(i % 4 + 1), float(n->skinMatrix[size_t(i)])) && okAll;
            if (!okAll)
                errors << QStringLiteral("VertexSkin parameters of ") + n->name;
            rt.containerChanged(*k);
        }
    }

    void collect(const fbximport::Node &n, QHash<Container *, const fbximport::Node *> &out)
    {
        if (Container *k = byFbxId.value(n.fbxId))
            out.insert(k, &n);
        for (const fbximport::Node &c : n.children)
            collect(c, out);
    }

    void cameraAndLights()
    {
        if (plan.camera.present)
            if (Element *e = const_cast<Element *>(sceneListItem(s, 0x06A9, 0x0270, 0))) {
                set3(boxed(e, 0x0650, 0x0650), plan.camera.position);
                set3(boxed(e, 0x0275, 0x0670), {plan.camera.tilt, plan.camera.pan, plan.camera.twist});
                if (Element *fov = kid(e, 0x0278)) {
                    auto x = getVec(fov, 2, {72.734f, 45, 0, 0});
                    const double aspect = rt.outputAspect > 0 ? rt.outputAspect : 16.0 / 9.0;
                    const double v = plan.camera.fovY * 3.14159265358979323846 / 180.0;
                    x[0] = float(2 * std::atan(std::tan(v / 2) * aspect) * 180.0 / 3.14159265358979323846);
                    x[1] = float(plan.camera.fovY);
                    setVec(fov, x.data(), 2);
                }
                rt.cameraChanged(s, 0);
            }
        for (int i = 0; i < plan.sceneLights.size() && i < 8; ++i) {
            const fbximport::SceneLight &l = plan.sceneLights[i];
            Element *e = const_cast<Element *>(sceneListItem(s, 0x06A0, 0x05E0, i));
            if (!e)
                continue;
            setU8(kid(e, 0x05E1), 1);
            setU32(kid(e, 0x05E5), l.type == 0 ? 1 : l.type == 1 ? 3 : 2); // S§11.1: point 1, directional 3, spot 2
            set3(boxed(e, 0x0650, 0x0650), l.position);
            set3(boxed(e, 0x0670, 0x0670), l.direction);
            if (l.type == 2)
                setF32(kid(e, 0x05E2), float(l.cutoff));
            if (Element *m = path(e, {0x0600, 0x0600})) {
                const float col[4] = {l.color[0], l.color[1], l.color[2], 1};
                setVec(boxedColor(m, 0x0603), col, 4);
            }
            rt.lightChanged(s, i);
        }
    }

    void build(const QString &sceneName)
    {
        // FX§8.1: one director `Default` (director path "0"), also in a static scene.
        run(Commands::loc(s.handle) + QStringLiteral("*STAGE ADD Default"));
        for (const QString &d : plan.directors) // OBC_IMPORT_ALL_TAKES
            run(Commands::loc(s.handle) + QStringLiteral("*STAGE ADD ") + d);
        Container *root = rt.createContainer(s, freshContainer(rt));
        s.roots.append(root);
        setString(kid(&root->mut().el, 0x0317), sceneName);
        if (Element *ro = kid(&root->mut().el, 0x034E))
            setU32(ro, 0); // XYZ
        Container *rootNode = container(plan.root, root);
        byFbxId.insert(0, rootNode);
        QHash<Container *, const fbximport::Node *> nodes;
        collect(plan.root, nodes);
        rt.structureChanged(s);
        finishSkins(nodes);
        cameraAndLights();
        s.directorLengths.clear();
        s.directorExtents.clear();
        rt.structureChanged(s);
    }
};

QString boolText(bool b) { return b ? QStringLiteral("1") : QStringLiteral("0"); }

} // namespace

Reply Commands::fbxTaskObject(Handle h, ParsedCommand &c, int first)
{
    auto it = m_rt.fbxTasks.find(h);
    if (it == m_rt.fbxTasks.end())
        return fail(why::notInitialized());
    FbxImportTask &t = *it;
    const QString prop = c.steps.mid(first).join(u'*');
    const QString &v = c.verb;
    const bool get = v == QLatin1String("GET"), set = v == QLatin1String("SET");
    if (prop.isEmpty()) {
        if (v == QLatin1String("START"))
            return fbxImport(t, t.wireFile, false);
        if (v == QLatin1String("CANCEL"))
            return ok(); // FX§1.2: no import is running while a command is read
        return fail(why::invalidCommand(v));
    }
    if (prop == QLatin1String("DB_LOCATION")) {
        if (get) // with a trailing slash once set
            return ok(t.location.isEmpty() ? QString() : (folderPath(t.location) == QLatin1String("/") ? QStringLiteral("/") : folderPath(t.location) + u'/'));
        if (set) {
            t.location = fmt::engineString(c.raw.trimmed());
            return ok();
        }
    }
    if (prop == QLatin1String("DB_NAME")) {
        if (get)
            return ok(t.name);
        if (set) {
            t.name = fmt::engineString(c.raw.trimmed());
            return ok();
        }
    }
    if (prop == QLatin1String("DB_NAME_SUGGESTION") && get)
        return ok(QFileInfo(t.file).completeBaseName());
    if (prop == QLatin1String("FILE_PATH") && get)
        return ok(t.wireFile);
    if (prop == QLatin1String("TASK_NAME") && get)
        return ok(t.taskName);
    if (prop == QLatin1String("OBJECT_TYPE") && get)
        return ok(QStringLiteral("ImportFBXTask"));
    if ((prop == QLatin1String("NAME") || prop == QLatin1String("LOCATION_PATH")) && get)
        return ok(loc(h));
    if (prop == QLatin1String("UUID") && get)
        return ok(fmt::nullUuid());
    if (prop == QLatin1String("IMPORT_RENDERENGINE_VERSION")) {
        if (get)
            return ok(t.v4 ? QStringLiteral("V4") : QStringLiteral("V3"));
        if (set) {
            const QString a = c.args.value(0);
            if (a != QLatin1String("V3") && a != QLatin1String("V4"))
                return fail(why::invalidParameter());
            t.v4 = a == QLatin1String("V4");
            return ok();
        }
    }
    struct Flag {
        const char *name;
        bool FbxImportTask::*member;
    };
    static const Flag flags[] = {{"IMPORT_TEXTURE", &FbxImportTask::textures},
                                 {"IMPORT_VERTEX_SKINNING", &FbxImportTask::skinning},
                                 {"REIMPORT*REPLACE_TEXTURE", &FbxImportTask::replaceTexture},
                                 {"REIMPORT*REPLACE_TRANSFORM", &FbxImportTask::replaceTransform},
                                 {"LOG*ACTIVE", &FbxImportTask::log},
                                 {"UI*PROGRESS_UPDATES*ACTIVE", &FbxImportTask::progress},
                                 // OBC extensions (FX "OBC extensions"): off unless set.
                                 {"OBC_CONVERT_AXES", &FbxImportTask::obcAxes},
                                 {"OBC_CONVERT_UNITS", &FbxImportTask::obcUnits},
                                 {"OBC_IMPORT_VERTEX_COLORS", &FbxImportTask::obcVertexColors},
                                 {"OBC_IMPORT_VISIBILITY", &FbxImportTask::obcVisibility},
                                 {"OBC_IMPORT_ALL_TAKES", &FbxImportTask::obcAllTakes}};
    for (const Flag &f : flags) {
        if (prop != QLatin1String(f.name))
            continue;
        if (get)
            return ok(boolText(t.*(f.member)));
        if (set) {
            const QString a = c.args.value(0).toUpper();
            if (a == QLatin1String("1") || a == QLatin1String("ON") || a == QLatin1String("TRUE"))
                t.*(f.member) = true;
            else if (a == QLatin1String("0") || a == QLatin1String("OFF") || a == QLatin1String("FALSE"))
                t.*(f.member) = false;
            else
                return fail(why::invalidParameter());
            return ok();
        }
    }
    return fail(why::invalidCommand(get || set ? prop.section(u'*', 0, 0) : v));
}

Reply Commands::fbxImport(FbxImportTask t, const QString &wireFile, bool routeB)
{
    AssetStore *store = m_in.assetStore();
    broadcast(QStringLiteral("MESSAGE Loading: ") + wireFile);
    auto notImportable = [&]() -> Reply {
        if (routeB) // FX§1.3: one Loading line, no MESSAGE_END, an empty reply
            return ok();
        const QString text = QStringLiteral("File %1 is not importable!").arg(wireFile);
        command(QStringLiteral("MESSAGE_BOX ") + text);
        broadcast(QStringLiteral("MESSAGE_END "));
        return ok(text);
    };
    QFile f(t.file);
    if (!f.open(QIODevice::ReadOnly))
        return notImportable();
    const QByteArray bytes = f.readAll();
    f.close();
    auto fbxScene = std::make_shared<codec::fbx::Scene>();
    QString err;
    if (!codec::fbx::isFbx(bytes) || !codec::fbx::load(bytes, fbxScene.get(), &err))
        return notImportable();
    if (!store || !store->isOnline()) {
        broadcast(QStringLiteral("MESSAGE_END "));
        return fail(QStringLiteral("not logged in to the asset server"));
    }
    const QString location = folderPath(t.location);
    const QString name = t.name.isEmpty() ? QFileInfo(t.file).completeBaseName() : t.name; // FX-9: START without DB_NAME [I]
    if (name.contains(u'/') || name.contains(u'*')) {
        broadcast(QStringLiteral("MESSAGE_END "));
        return fail(why::invalidParameter());
    }
    const QString target = joined(location, name);
    broadcast(QStringLiteral("MESSAGE Importing to: ") + (routeB ? QStringLiteral("SCENE*") : QString()) + target);

    fbximport::Options options;
    options.v4 = t.v4;
    options.textures = t.textures;
    options.skinning = t.skinning;
    options.convertAxes = t.obcAxes;
    options.convertUnits = t.obcUnits;
    options.vertexColors = t.obcVertexColors;
    options.visibility = t.obcVisibility;
    options.allTakes = t.obcAllTakes;
    auto plan = std::make_shared<fbximport::Plan>(fbximport::build(*fbxScene, t.file, location, name, options));

    // The images, decoded now (embedded media from memory, FX§1.7).
    struct Work {
        QList<codec::AssetItem> items; // aligned with plan->images; type 0: not readable
        QList<codec::AssetId> ids;
        int next = 0;
        std::function<void()> step;
    };
    auto w = std::make_shared<Work>();
    for (const fbximport::Image &img : std::as_const(plan->images)) {
        QImage image;
        if (!img.content.isEmpty()) {
            image = QImage::fromData(img.content);
        } else {
            QImageReader reader(img.file);
            reader.setAutoTransform(true);
            image = reader.read();
        }
        std::optional<codec::AssetItem> item;
        if (!image.isNull())
            item = importImageItem(m_rt, image.convertToFormat(QImage::Format_RGB888), img.name); // FX§7: uncompressed RGB
        codec::AssetItem it = item.value_or(codec::AssetItem());
        if (!item)
            it.type = 0;
        w->items.append(it);
        w->ids.append(codec::AssetId());
    }

    Interpreter *in = &m_in;
    ClientContext *client = &m_client;
    return later([=](std::function<void(Reply)> done) {
        auto finishError = [in, done](const QString &e) {
            emit in->broadcast(QStringLiteral("MESSAGE_END "));
            done(fail(e));
        };
        auto buildAndSave = [=] {
            Commands cmd(*in, *client);
            Runtime &rt = cmd.rt();
            if (!rt.templates().isValid())
                return finishError(rt.templates().error());
            QString e;
            auto fresh = model::build(rt, rt.templates().scene(options.v4), &e);
            if (!fresh)
                return finishError(e);
            fresh->session = false;
            fresh->muxSession = client->muxSession;
            fresh->dirty = false;
            fresh->versionText = QStringLiteral("0.0.0.0");
            Scene *s = rt.addScene(std::move(fresh));
            rt.bind(s->handle, Obj::Scene, s->handle);
            in->scripts().sceneCreated(*s);
            const Handle sh = s->handle;
            QStringList errors;
            {
                // The original sends its own unsolicited lines while it builds (FX§1.5); ours
                // are the four MESSAGE lines only.
                const bool blocked = in->blockSignals(true);
                SceneBuilder b{cmd, rt, *s, *plan, options, w->ids, {}, {}, {}};
                b.build(name);
                errors = b.errors;
                in->blockSignals(blocked);
            }
            auto close = [in, client, sh] {
                Commands c2(*in, *client);
                if (Scene *x = c2.rt().scene(sh)) {
                    in->scripts().sceneClosing(*x);
                    closeScene(c2.rt(), *x);
                }
            };
            if (!errors.isEmpty()) {
                close();
                return finishError(QStringLiteral("FBX import failed: ") + errors.join(QStringLiteral("; ")));
            }
            emit in->broadcast(routeB ? QStringLiteral("MESSAGE Saving scene ") + name : QStringLiteral("MESSAGE Saving scene to ") + target);
            QStringList notSaved;
            const codec::AssetItem item = persist::buildItem(cmd, *s, &notSaved);
            auto saved = [=](const QString &e2) {
                close();
                if (!e2.isEmpty())
                    return finishError(e2);
                emit in->broadcast(QStringLiteral("MESSAGE_END "));
                done(ok(routeB ? QStringLiteral("1") : QStringLiteral("Saving scene to %1 success").arg(target)));
            };
            store->findFile(target, 48, [=](std::optional<codec::AssetId> existing) {
                if (existing) // FX§1.5: an existing scene is replaced (same object)
                    return store->overwrite(*existing, item, saved);
                store->create(location, name, item, {}, [saved](codec::AssetId, QString e2) { saved(e2); });
            });
        };
        w->step = [=] {
            if (w->next >= w->items.size()) {
                // Clearing the step destroys this closure: only locals from here on.
                const auto go = buildAndSave;
                const auto keep = w;
                keep->step = nullptr;
                return go();
            }
            const int i = w->next++;
            if (w->items[i].type == 0)
                return w->step();
            const fbximport::Image &img = plan->images[i];
            const QString folder = img.folder, imageName = img.name;
            store->ensureFolder(folder, [=](const QString &e) {
                if (!e.isEmpty())
                    return finishError(e);
                store->findFile(joined(folder, imageName), 49, [=](std::optional<codec::AssetId> existing) {
                    auto stored = [=](const codec::AssetId &id, const QString &e2) {
                        if (!e2.isEmpty())
                            return finishError(e2);
                        w->ids[i] = id;
                        codec::AssetItem cached = w->items[i];
                        cached.id = id;
                        cached.name = imageName.toUtf8();
                        cached.path = joined(folder, imageName).mid(1);
                        cacheItem(in->runtime(), cached);
                        w->step();
                    };
                    if (existing) // FX§1.6: an image of the same name is replaced
                        return store->overwrite(*existing, w->items[i], [=](const QString &e2) { stored(*existing, e2); });
                    store->create(folder, imageName, w->items[i], {}, [=](codec::AssetId id, QString e2) { stored(id, e2); });
                });
            });
        };
        store->ensureFolder(location, [=](const QString &e) {
            if (!e.isEmpty())
                return finishError(e);
            w->step();
        });
    });
}

} // namespace obc::native
