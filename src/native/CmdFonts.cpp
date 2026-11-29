// Viz Engine font import (specs/format/asset-data.md §5.5, cited AD§n; R2k):
//   IMPORTER*TASKS NEW "<file>"          -> #t (an ImportFontTask for a .ttf/.otf/.ttc)
//   #t*IMPORT_DATA*FONT_FACES COUNT|LIST -> n / "<family>\t<style>" per line
//   #t*DB_LOCATION GET|SET, #t*DB_NAME GET|SET, #t*DB_NAME_SUGGESTION GET
//   #t START                              -> "<face uuid>\t<family>\t<style>\t[NEW_IMPORTED]"
//   #t*IMPORT_RESULT*FONT_FILE STATUS, #t*IMPORT_RESULT*FONT_FACES LIST
// START writes one FONT_FILE (319, `Original` = the file byte for byte, AD§5.1)
// named DB_NAME and one FONT_FACE (321, AD§5.2) per face, named
// <Family>_<Style>, into DB_LOCATION.
#include "AssetStore.h"
#include "Commands.h"
#include "Templates.h"

#include "codec/Bytes.h"
#include "codec/ElementStream.h"
#include "render/Font.h"

#include <QFile>
#include <QFileInfo>

namespace obc::native {

namespace {

using codec::Element;

QString localFile(QString p)
{
    p = fmt::engineString(p);
    if (p.size() >= 2 && (p.startsWith(QLatin1String("Z:")) || p.startsWith(QLatin1String("z:")))) {
        p = p.mid(2);
        p.replace(u'\\', u'/');
    }
    return p;
}

QString folderPath(QString f)
{
    f = fmt::engineString(f).trimmed();
    if (!f.startsWith(u'/'))
        f.prepend(u'/');
    while (f.size() > 1 && f.endsWith(u'/'))
        f.chop(1);
    return f;
}

QString suggestion(const FontImportTask &t)
{
    const QFileInfo fi(t.file);
    return fi.completeBaseName() + u'[' + fi.suffix().toLower() + u']';
}

QByteArray str(const QString &s)
{
    const QByteArray u = s.toUtf8();
    return QByteArray(1, char(u.size() & 0xFF)) + char((u.size() >> 8) & 0xFF) + u;
}

Element entry(quint32 key, Element value)
{
    Element e(0x0007);
    e.appendPayload(codec::u32Bytes(key));
    Element v(0x0410);
    v.appendChild(std::move(value));
    e.appendChild(std::move(v));
    return e;
}

Element leafEntry(quint32 key, const QByteArray &payload)
{
    Element e(0x0007);
    e.appendPayload(codec::u32Bytes(key));
    e.appendChild(Element::leaf(0x0410, payload));
    return e;
}

// `<2003 <2004 [u32 n, 0]> <2005 items>>` (ES§6.3 lists).
Element list(QList<Element> items)
{
    Element l(0x2003);
    l.appendChild(Element::leaf(0x2004, codec::u32Bytes(quint32(items.size())) + codec::u32Bytes(0)));
    Element body(0x2005);
    for (Element &i : items)
        body.appendChild(std::move(i));
    l.appendChild(std::move(body));
    return l;
}

QByteArray stream(Element top)
{
    Element root;
    root.appendChild(std::move(top));
    return codec::ElementStream::serialize(root);
}

void addUnit(codec::AssetItem &item, const QByteArray &name, const QByteArray &content)
{
    codec::AssetUnit u;
    u.index = quint16(item.units.size());
    u.attributes = {name, QByteArrayLiteral("-1")};
    item.units.append(u);
    item.setUnitStream(name, content);
}

codec::AssetItem baseItem(Runtime &rt, quint16 type, const QString &name)
{
    codec::AssetItem item;
    item.type = type;
    item.name = name.toUtf8();
    // VERSION as the store's other new items carry it (the image template's).
    for (const codec::AssetUnit &u : rt.templates().image().units)
        if (u.name() == "VERSION") {
            codec::AssetUnit v = u;
            v.index = 0;
            item.units.append(v);
        }
    return item;
}

QByteArray typeInfo(quint16 type)
{
    // <0006 [00 00 lo hi 00 00]> (AD§5.1, §5.2).
    const QByteArray p = QByteArray(2, '\0') + char(type & 0xFF) + char(type >> 8) + QByteArray(2, '\0');
    return stream(Element::leaf(0x0006, p));
}

codec::AssetItem fontFileItem(Runtime &rt, const FontImportTask &t, const QByteArray &bytes)
{
    codec::AssetItem item = baseItem(rt, 319, t.name);
    {
        Element tbl(0x20F0);
        QList<Element> one;
        one.append(Element::blobElement(bytes));
        tbl.appendChild(entry(1, list(std::move(one))));
        addUnit(item, "Original", stream(std::move(tbl)));
    }
    {
        // Key 3 / 4: (family, style) per face; the pair's element form is
        // not decoded (AD§5.1 [I]): two string leaves 0001 per face.
        Element tbl(0x20F0);
        tbl.appendChild(leafEntry(0xFFFF, codec::u32Bytes(0x00050101)));
        tbl.appendChild(leafEntry(2, codec::u32Bytes(quint32(bytes.size()))));
        for (quint32 key : {3u, 4u}) {
            QList<Element> faces;
            for (const auto &f : t.faces) {
                Element pair(0x0001);
                pair.appendChild(Element::leaf(0x0001, str(f.first)));
                pair.appendChild(Element::leaf(0x0001, str(f.second)));
                faces.append(std::move(pair));
            }
            tbl.appendChild(entry(key, list(std::move(faces))));
        }
        QList<Element> zeros;
        for (qsizetype i = 0; i < t.faces.size(); ++i)
            zeros.append(Element::leaf(0x0001, QByteArray(8, '\0')));
        tbl.appendChild(entry(5, list(std::move(zeros))));
        addUnit(item, "Data", stream(std::move(tbl)));
    }
    addUnit(item, "TypeInfo", typeInfo(319));
    return item;
}

codec::AssetItem fontFaceItem(Runtime &rt, const QString &name, int index, const QString &family, const QString &style,
                              const codec::AssetId &file)
{
    codec::AssetItem item = baseItem(rt, 321, name);
    item.references.append({file, {}, 319});
    Element tbl(0x20F1);
    tbl.appendChild(leafEntry(0xFFFF, codec::u32Bytes(0x00050101)));
    tbl.appendChild(leafEntry(1, codec::u32Bytes(quint32(index))));
    tbl.appendChild(leafEntry(2, codec::u32Bytes(0)));
    tbl.appendChild(leafEntry(5, codec::u32Bytes(0)));
    tbl.appendChild(leafEntry(3, str(family)));
    tbl.appendChild(leafEntry(4, str(style)));
    for (quint32 key : {0x2001u, 0x2002u, 0x2003u})
        tbl.appendChild(entry(key, list({})));
    addUnit(item, "Data", stream(std::move(tbl)));
    addUnit(item, "TypeInfo", typeInfo(321));
    return item;
}

} // namespace

Reply Commands::importerGroup(ParsedCommand &c)
{
    // IMPORTER*TASKS NEW | GET_OR_CREATE "<file>", NEW_NAMED_TASK <name> "<file>"; other forms
    // answer as the original (AD§5.5, FX§1.2).
    if (c.steps.size() >= 2 && c.steps[1] != QLatin1String("TASKS"))
        return fail(QStringLiteral("no object named: %1").arg(c.steps[1]));
    const bool named = c.verb == QLatin1String("NEW_NAMED_TASK"), getOrCreate = c.verb == QLatin1String("GET_OR_CREATE");
    if (c.steps.size() != 2 || (c.verb != QLatin1String("NEW") && !named && !getOrCreate))
        return fail(QStringLiteral("no object named: TASKS"));
    const QString wire = fmt::engineString(named ? c.args.value(1) : c.raw.trimmed());
    const QString file = localFile(named ? c.args.value(1) : c.raw.trimmed());
    const QString suffix = QFileInfo(file).suffix().toLower();
    if (suffix == QLatin1String("fbx")) {
        // FX§1.2: one task per source path; the file is not opened here.
        for (auto it = m_rt.fbxTasks.begin(); it != m_rt.fbxTasks.end(); ++it)
            if (it->file == file)
                return ok(getOrCreate ? loc(it.key()) : QStringLiteral("-1"));
        if (!QFileInfo(file).isFile())
            return ok(QStringLiteral("-1"));
        FbxImportTask t;
        t.file = file;
        t.wireFile = wire;
        t.taskName = named ? fmt::engineString(c.args.value(0)) : wire;
        const Handle h = m_rt.allocate(Obj::ImportTask, 0);
        m_rt.fbxTasks.insert(h, t);
        return ok(loc(h));
    }
    // FX§1.2, §13: a missing file and a type without an import task (.png, .obj) answer -1.
    if (!QFileInfo(file).isFile())
        return ok(QStringLiteral("-1"));
    FontImportTask t;
    t.file = file;
    QFile f(t.file);
    if (!f.open(QIODevice::ReadOnly))
        return ok(QStringLiteral("-1"));
    for (const render::Font::FaceName &n : render::Font::faces(f.readAll()))
        t.faces.append({n.family, n.style});
    if (t.faces.isEmpty())
        return ok(QStringLiteral("-1"));
    t.name = suggestion(t);
    const Handle h = m_rt.allocate(Obj::ImportTask, 0);
    m_rt.importTasks.insert(h, t);
    return ok(loc(h));
}

Reply Commands::importTaskObject(Handle h, ParsedCommand &c, int first)
{
    if (m_rt.fbxTasks.contains(h))
        return fbxTaskObject(h, c, first);
    auto it = m_rt.importTasks.find(h);
    if (it == m_rt.importTasks.end())
        return fail(why::notInitialized());
    FontImportTask &t = *it;
    const QString prop = c.steps.mid(first).join(u'*');
    const QString &v = c.verb;
    const bool get = v == QLatin1String("GET"), set = v == QLatin1String("SET");
    if (prop == QLatin1String("IMPORT_DATA*FONT_FACES")) {
        if (v == QLatin1String("COUNT"))
            return ok(QString::number(t.faces.size()));
        if (v == QLatin1String("LIST")) {
            QStringList rows;
            for (const auto &f : t.faces)
                rows << f.first + u'\t' + f.second;
            return ok(rows.join(u'\n'));
        }
    }
    if (prop == QLatin1String("DB_LOCATION") && (get || set)) {
        if (get)
            return ok(t.location);
        t.location = fmt::engineString(c.raw.trimmed());
        return ok();
    }
    if (prop == QLatin1String("DB_NAME") && (get || set)) {
        if (get)
            return ok(t.name);
        const QString n = fmt::engineString(c.raw.trimmed());
        if (n.isEmpty() || n.contains(u'/'))
            return fail(why::invalidParameter());
        t.name = n;
        return ok();
    }
    if (prop == QLatin1String("DB_NAME_SUGGESTION") && get)
        return ok(suggestion(t));
    if (prop == QLatin1String("IMPORT_RESULT*FONT_FILE") && v == QLatin1String("STATUS"))
        return ok(t.fileStatus);
    if (prop == QLatin1String("IMPORT_RESULT*FONT_FACES") && v == QLatin1String("LIST"))
        return ok(t.resultFaces.join(u'\n'));
    if (prop.isEmpty() && v == QLatin1String("START")) {
        AssetStore *store = m_in.assetStore();
        if (!store || !store->isOnline())
            return fail(QStringLiteral("not logged in to the asset server"));
        QFile f(t.file);
        if (!f.open(QIODevice::ReadOnly))
            return fail(QStringLiteral("could not open %1").arg(t.file));
        const QByteArray bytes = f.readAll();
        const QString dest = folderPath(t.location);
        const codec::AssetId fileId = codec::AssetId::createRandom();
        const codec::AssetItem file = fontFileItem(m_rt, t, bytes);
        QList<codec::AssetItem> faces;
        QList<codec::AssetId> faceIds;
        QStringList rows;
        for (int i = 0; i < t.faces.size(); ++i) {
            const auto &fn = t.faces[i];
            QString name = (fn.first + u'_' + fn.second);
            name.replace(u' ', u'_');
            faceIds.append(codec::AssetId::createRandom());
            faces.append(fontFaceItem(m_rt, name, i, fn.first, fn.second, fileId));
            rows << faceIds.last().toEngineString(true) + u'\t' + fn.first + u'\t' + fn.second;
        }
        const Handle th = h;
        Runtime *rt = &m_rt;
        const QString fileName = t.name;
        return later([store, dest, fileName, file, fileId, faces, faceIds, rows, th, rt](std::function<void(Reply)> done) {
            store->ensureFolder(dest, [=](const QString &e) {
                if (!e.isEmpty())
                    return done(fail(e));
                store->create(dest, fileName, file, fileId, [=](codec::AssetId, const QString &e2) {
                    if (!e2.isEmpty())
                        return done(fail(e2));
                    auto remaining = std::make_shared<int>(int(faces.size()));
                    auto error = std::make_shared<QString>();
                    auto finish = [=] {
                        if (--*remaining > 0)
                            return;
                        if (!error->isEmpty())
                            return done(fail(*error));
                        if (auto ti = rt->importTasks.find(th); ti != rt->importTasks.end()) {
                            ti->fileStatus = QStringLiteral("NEW_IMPORTED");
                            ti->resultFaces = rows;
                        }
                        QStringList reply;
                        for (const QString &r : rows)
                            reply << r + QStringLiteral("\t[NEW_IMPORTED]");
                        done(ok(reply.join(u'\n')));
                    };
                    for (int i = 0; i < faces.size(); ++i)
                        store->create(dest, QString::fromUtf8(faces[i].name), faces[i], faceIds[i], [=](codec::AssetId, const QString &e3) {
                            if (!e3.isEmpty())
                                *error = e3;
                            finish();
                        });
                });
            });
        });
    }
    if (prop == QLatin1String("OBJECT_TYPE") && get)
        return ok(QStringLiteral("ImportFontTask"));
    return fail(why::invalidCommand(v));
}

} // namespace obc::native
