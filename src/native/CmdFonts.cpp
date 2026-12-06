// Viz Engine font import (specs/format/asset-data.md §5.5, cited AD§n; R2k):
//   IMPORTER*TASKS NEW "<file>"          -> #t (an ImportFontTask for a .ttf/.otf/.ttc)
//   #t*IMPORT_DATA*FONT_FACES COUNT|LIST -> n / "<family>\t<style>" per line
//   #t*DB_LOCATION GET|SET, #t*DB_NAME GET|SET, #t*DB_NAME_SUGGESTION GET
//   #t START                              -> "<face uuid>\t<family>\t<style>\t[NEW_IMPORTED]"
//   #t*IMPORT_RESULT*FONT_FILE STATUS, #t*IMPORT_RESULT*FONT_FACES LIST
// START writes one FONT_FILE (319, `Original` = the file byte for byte, AD§5.1)
// named DB_NAME and one FONT_FACE (321, AD§5.2) per face, named
// <Family>_<Style>, into DB_LOCATION; a file whose bytes are already in the hub
// is not written again (status ALREADY_IMPORTED [I], QUESTIONS "font import").
// Also the font library listing (AD§5.2):
//   FONT_LIBRARY*FONT_FACE SEARCH "<family>" "<style>"
//     -> "<face uuid>\t<family>\t<style>\t<file uuid>\t<file name>\t<hash>" per face
// and the classic import (AD§5.3, §5.4):
//   FONT IMPORT "/<folder>" <name> "<file>" -> BASE_FONT <name> in the root folder,
//     FONT <name>[-Blur-n|-Outline-n] in <folder> (CONFIGURATION*FONT_IMPORT_BLUR / _OUTLINE)
#include "AssetStore.h"
#include "Commands.h"
#include "Templates.h"

#include "codec/Bytes.h"
#include "codec/ElementStream.h"
#include "render/Font.h"

#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>

#include <algorithm>
#include <cmath>
#include <memory>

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


// --- reading stored font assets ------------------------------------------------------------

const Element *findBlob(const Element &e)
{
    for (const Element &c : e.children) {
        if (c.id == Element::BlobId && c.hasBlob)
            return &c;
        if (const Element *f = findBlob(c))
            return f;
    }
    return nullptr;
}

// The font file inside an `Original` unit (AD§5.1, §5.3).
QByteArray storedFontFile(const codec::AssetItem &item)
{
    const codec::AssetUnit *u = item.unit("Original");
    if (!u)
        return {};
    const codec::ParseResult r = codec::ElementStream::parse(u->decoded().raw);
    if (!r.ok)
        return {};
    const Element *b = findBlob(r.root);
    return b ? b->blob : QByteArray();
}

// A FONT_FACE's `Data` table (AD§5.2): face index, family, style.
struct StoredFace {
    int index = 0;
    QString family, style;
};

StoredFace storedFace(const codec::AssetItem &item)
{
    StoredFace f;
    const codec::AssetUnit *u = item.unit("Data");
    if (!u)
        return f;
    const codec::ParseResult r = codec::ElementStream::parse(u->decoded().raw);
    const Element *t = r.ok ? r.root.child(0x20F1) : nullptr;
    if (!t)
        return f;
    auto text = [](const QByteArray &p) {
        return p.size() >= 2 && codec::readU16(p.constData()) == p.size() - 2 ? QString::fromUtf8(p.mid(2)) : QString();
    };
    for (const Element &e : t->children) {
        const QByteArray k = e.id == 0x0007 ? e.payload() : QByteArray();
        const Element *v = e.child(0x0410);
        if (k.size() != 4 || !v)
            continue;
        const quint32 key = codec::readU32(k.constData());
        const QByteArray p = v->payload();
        if (key == 1 && p.size() == 4)
            f.index = int(codec::readU32(p.constData()));
        else if (key == 3)
            f.family = text(p);
        else if (key == 4)
            f.style = text(p);
    }
    return f;
}

QString fontHash(const QByteArray &bytes)
{
    // The 32-hex column of the font library [I: MD5 of the font file].
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Md5).toHex().toUpper());
}

// Runs asynchronous steps one after the other; the first error stops the chain.
using Step = std::function<void(std::function<void(QString)>)>;
void runSteps(std::shared_ptr<QList<Step>> steps, int i, std::function<void(QString)> done)
{
    if (i >= steps->size())
        return done({});
    (*steps)[i]([steps, i, done](const QString &e) {
        if (!e.isEmpty())
            return done(e);
        runSteps(steps, i + 1, done);
    });
}

// The FONT_FILE in the hub that holds these bytes, with its faces (face index → id).
struct ExistingFont {
    codec::AssetId file;
    QString fileName;
    QHash<int, codec::AssetId> faces;
};

void findImportedFont(AssetStore *store, const QByteArray &bytes, std::function<void(std::optional<ExistingFont>)> cb)
{
    store->listType(319, [store, bytes, cb](const QList<AssetInfo> &files) {
        auto i = std::make_shared<int>(0);
        auto next = std::make_shared<std::function<void()>>();
        std::weak_ptr<std::function<void()>> weak = next;
        *next = [store, bytes, cb, files, i, weak] {
            auto self = weak.lock();
            if (*i >= files.size())
                return cb(std::nullopt);
            const AssetInfo info = files[(*i)++];
            store->fetchClosure(info.id, [store, bytes, cb, info, self](const QList<codec::AssetItem> &items, const QString &) {
                if (items.isEmpty() || storedFontFile(items.first()) != bytes)
                    return (*self)();
                ExistingFont found;
                found.file = info.id;
                found.fileName = info.name;
                store->listType(321, [store, found, cb](const QList<AssetInfo> &faces) {
                    auto out = std::make_shared<ExistingFont>(found);
                    auto left = std::make_shared<int>(int(faces.size()));
                    if (*left == 0)
                        return cb(*out);
                    for (const AssetInfo &f : faces)
                        store->fetchClosure(f.id, [out, left, cb, id = f.id](const QList<codec::AssetItem> &items, const QString &) {
                            if (!items.isEmpty() && items.first().referenceIds().contains(out->file)) {
                                const int index = storedFace(items.first()).index;
                                if (!out->faces.contains(index))
                                    out->faces.insert(index, id);
                            }
                            if (--*left == 0)
                                cb(*out);
                        });
                });
            });
        };
        (*next)();
    });
}

// --- classic fonts (AD§5.3, §5.4) ------------------------------------------------------------

QByteArray i16Bytes(int v)
{
    const quint16 u = quint16(qint16(std::clamp(v, -32768, 32767)));
    return QByteArray(1, char(u & 0xFF)) + char(u >> 8);
}

QByteArray u16Bytes(int v)
{
    return QByteArray(1, char(v & 0xFF)) + char((v >> 8) & 0xFF);
}

// k (0499), internal units per font unit: 4096 / upem [I: the store's TrueType/OpenType base
// fonts lie within 0.02 % of it, DejaVu exactly 2.0; QUESTIONS "font import"].
double classicK(int upem)
{
    return upem > 0 ? 4096.0 / upem : 4.096;
}

codec::AssetItem baseFontItem(Runtime &rt, const QString &name, const QString &wireFile, const QByteArray &bytes,
                              const render::Font &font)
{
    codec::AssetItem item = baseItem(rt, 148, name);
    {
        // <04B8 <04AD [u32 file size] <0005 file>>> (AD§5.3).
        Element orig(0x04AD);
        orig.appendPayload(codec::u32Bytes(quint32(bytes.size())));
        orig.appendChild(Element::blobElement(bytes));
        Element top(0x04B8);
        top.appendChild(std::move(orig));
        addUnit(item, "Original", stream(std::move(top)));
    }
    const render::Font::Header h = font.header();
    const double k = classicK(font.unitsPerEm());
    auto f = [k](double units) { return codec::f32Bytes(float(units * k)); };
    Element d(0x04B8);
    d.appendChild(Element::leaf(0x0498, str(wireFile)));
    d.appendChild(Element::leaf(0x04A9, str(font.family())));
    d.appendChild(Element::leaf(0x0497, str(QString(h.typographicFamily).replace(u' ', u'-'))));
    d.appendChild(Element::leaf(0x049A, str(font.style())));
    d.appendChild(Element::leaf(0x04AB, codec::u32Bytes(quint32(h.glyphCount))));
    d.appendChild(Element::leaf(0x04BF, codec::u32Bytes(quint32(font.unitsPerEm()))));
    d.appendChild(Element::leaf(0x0496, codec::f32Bytes(80)));
    d.appendChild(Element::leaf(0x0499, codec::f32Bytes(float(k))));
    d.appendChild(Element::leaf(0x04A1, f(font.lineHeight())));
    d.appendChild(Element::leaf(0x0481, f(font.ascender())));
    d.appendChild(Element::leaf(0x0490, f(font.descender())));
    d.appendChild(Element::leaf(0x04A5, f(h.maxAdvance)));
    d.appendChild(Element::leaf(0x04A4, f(font.lineHeight())));
    d.appendChild(Element::leaf(0x04BD, i16Bytes(int(std::trunc(h.underlinePosition * k)))));
    d.appendChild(Element::leaf(0x04BE, i16Bytes(int(std::trunc(h.underlineThickness * k)))));
    d.appendChild(Element::leaf(0x0494, u16Bytes(32)));
    d.appendChild(Element::leaf(0x04A0, u16Bytes(254)));
    {
        const auto cmap = font.characterMap();
        QByteArray p = u16Bytes(int(cmap.size()));
        for (const auto &e : cmap)
            p += u16Bytes(e.first) + u16Bytes(e.second);
        d.appendChild(Element::leaf(0x0484, p));
    }
    {
        // Every 8-bit code 32–254 (DejaVu: 223 names); the codes 0x80–0x9F as Windows-1252,
        // a code the font lacks names glyph 0 [I].
        static const char16_t cp1252[32] = {0x20AC, 0, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160,
                                            0x2039, 0x0152, 0, 0x017D, 0, 0, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022,
                                            0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0, 0x017E, 0x0178};
        Element names(0x0486);
        for (int c = 32; c <= 254; ++c) {
            const char32_t u = c >= 0x80 && c < 0xA0 ? char32_t(cp1252[c - 0x80]) : char32_t(c);
            const QString n = font.glyphName(u ? font.glyphIndex(u) : 0);
            if (!n.isEmpty())
                names.appendChild(Element::leaf(0x0001, u16Bytes(c) + str(n)));
        }
        d.appendChild(std::move(names));
    }
    d.appendChild(Element::leaf(0x04A7, f(h.xMin) + f(h.yMin) + f(h.xMax) + f(h.yMax)));
    addUnit(item, "Data", stream(std::move(d)));
    return item;
}

// A FONT (51) variant: `<0480 [u32 2] …>` with the fields whose meaning is known enough to
// write (AD§5.4); the glyph meshes, texture and style records are not written [I].
codec::AssetItem classicFontItem(Runtime &rt, const QString &name, const codec::AssetId &base, int glyphCount)
{
    codec::AssetItem item = baseItem(rt, 51, name);
    item.references.append({base, {}, 148});
    Element d(0x0480);
    d.appendPayload(codec::u32Bytes(2));
    d.appendChild(Element::leaf(0x0495, codec::u32Bytes(7)));
    d.appendChild(Element::leaf(0x0487, u16Bytes(glyphCount)));
    addUnit(item, "Data", stream(std::move(d)));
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
        const FontImportTask task = t;
        const Handle th = h;
        Runtime *rt = &m_rt;
        Interpreter *in = &m_in;
        return later([store, dest, task, bytes, th, rt, in](std::function<void(Reply)> done) {
            auto finish = [th, rt, done](const QString &status, const QStringList &rows) {
                if (auto ti = rt->importTasks.find(th); ti != rt->importTasks.end()) {
                    ti->fileStatus = status;
                    ti->resultFaces = rows;
                }
                QStringList reply;
                for (const QString &r : rows)
                    reply << r + QStringLiteral("\t[") + status + u']';
                done(ok(reply.join(u'\n')));
            };
            // The same bytes imported before (the engine compares checksums): the stored
            // file and faces are kept; a face the file lacks is added.
            findImportedFont(store, bytes, [=](std::optional<ExistingFont> existing) {
                const codec::AssetId fileId = existing ? existing->file : codec::AssetId::createRandom();
                auto steps = std::make_shared<QList<Step>>();
                QStringList rows;
                if (!existing) {
                    const codec::AssetItem file = fontFileItem(*rt, task, bytes);
                    const QString fileName = task.name;
                    steps->append([store, dest](std::function<void(QString)> next) { store->ensureFolder(dest, next); });
                    steps->append([store, dest, fileName, file, fileId](std::function<void(QString)> next) {
                        store->create(dest, fileName, file, fileId, [next](codec::AssetId, const QString &e) { next(e); });
                    });
                }
                bool added = !existing;
                for (int i = 0; i < task.faces.size(); ++i) {
                    const auto &fn = task.faces[i];
                    codec::AssetId faceId = existing ? existing->faces.value(i) : codec::AssetId();
                    if (faceId.isNull()) {
                        faceId = codec::AssetId::createRandom();
                        QString name = fn.first + u'_' + fn.second;
                        name.replace(u' ', u'_');
                        const codec::AssetItem face = fontFaceItem(*rt, name, i, fn.first, fn.second, fileId);
                        if (existing && !added)
                            steps->append([store, dest](std::function<void(QString)> next) { store->ensureFolder(dest, next); });
                        added = true;
                        steps->append([store, dest, name, face, faceId](std::function<void(QString)> next) {
                            store->create(dest, name, face, faceId, [next](codec::AssetId, const QString &e) { next(e); });
                        });
                    }
                    rows << faceId.toEngineString(true) + u'\t' + fn.first + u'\t' + fn.second;
                }
                const QString status = existing ? QStringLiteral("ALREADY_IMPORTED") : QStringLiteral("NEW_IMPORTED");
                runSteps(steps, 0, [=](const QString &e) {
                    if (!e.isEmpty())
                        return done(fail(e));
                    if (added)
                        emit in->broadcast(QStringLiteral("COMMAND FONT_MANAGEMENT UPDATE_FONTS"));
                    finish(status, rows);
                });
            });
        });
    }
    if (prop == QLatin1String("OBJECT_TYPE") && get)
        return ok(QStringLiteral("ImportFontTask"));
    return fail(why::invalidCommand(v));
}

Reply Commands::fontLibraryGroup(ParsedCommand &c)
{
    // FONT_LIBRARY*FONT_FACE SEARCH "<family>" "<style>" (AD§5.2): every face in the hub;
    // the two strings filter by family and style (case-blind parts) [I: "" "" lists all].
    if (c.steps.size() != 2 || c.steps[1] != QLatin1String("FONT_FACE"))
        return fail(why::invalidLocation());
    if (c.verb != QLatin1String("SEARCH"))
        return fail(why::invalidCommand(c.verb));
    AssetStore *store = m_in.assetStore();
    if (!store || !store->isOnline())
        return ok();
    const QString family = fmt::engineString(c.args.value(0)), style = fmt::engineString(c.args.value(1));
    return later([store, family, style](std::function<void(Reply)> done) {
        store->listType(321, [store, family, style, done](const QList<AssetInfo> &faces) {
            auto rows = std::make_shared<QList<QString>>(faces.size());
            auto left = std::make_shared<int>(int(faces.size()));
            auto finish = [rows, done] {
                QStringList out;
                for (const QString &r : std::as_const(*rows))
                    if (!r.isEmpty())
                        out << r;
                done(ok(out.join(u'\n')));
            };
            if (faces.isEmpty())
                return finish();
            for (int i = 0; i < faces.size(); ++i)
                store->fetchClosure(faces[i].id, [=, id = faces[i].id](const QList<codec::AssetItem> &items, const QString &) {
                    if (!items.isEmpty()) {
                        const StoredFace f = storedFace(items.first());
                        const codec::AssetItem *file = nullptr;
                        for (const codec::AssetItem &it : items)
                            if (it.type == 319 && items.first().referenceIds().contains(it.id))
                                file = &it;
                        if (f.family.contains(family, Qt::CaseInsensitive) && f.style.contains(style, Qt::CaseInsensitive))
                            (*rows)[i] = QStringList{id.toEngineString(true), f.family, f.style,
                                                     file ? file->id.toEngineString(true) : QString(),
                                                     file ? QString::fromUtf8(file->name) : QString(),
                                                     file ? fontHash(storedFontFile(*file)) : QString()}
                                             .join(u'\t');
                    }
                    if (--*left == 0)
                        finish();
                });
        });
    });
}

Reply Commands::fontImport(ParsedCommand &c)
{
    // FONT IMPORT "/<folder>" <name> "<file>" (AD§5.5 "Classic import"): one BASE_FONT <name>
    // in the root folder, FONT <name> and its Blur / Outline variants in <folder>; an
    // existing asset of a name is replaced (the editor asked, E§6.4).
    if (c.args.size() < 3)
        return fail(why::arguments());
    AssetStore *store = m_in.assetStore();
    if (!store || !store->isOnline())
        return fail(QStringLiteral("not logged in to the asset server"));
    const QString dest = folderPath(c.args.value(0));
    const QString name = fmt::engineString(c.args.value(1));
    const QString wire = fmt::engineString(c.args.value(2));
    const QString file = localFile(c.args.value(2));
    if (name.isEmpty() || name.contains(u'/') || name.contains(u'*') || name.contains(u' ') || name.contains(u'"'))
        return fail(why::invalidParameter());
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly))
        return fail(QStringLiteral("could not open %1").arg(wire));
    const QByteArray bytes = f.readAll();
    QString error;
    const std::shared_ptr<render::Font> font = render::Font::fromData(bytes, 0, &error);
    if (!font)
        return fail(QStringLiteral("%1 is not a font file").arg(wire));

    // The variants the configuration asks for (E§9: FONT_IMPORT_BLUR `1 1 1 1`, _OUTLINE `1 1 1`).
    QStringList names{name};
    const QStringList blur = engineConfigValue(QStringLiteral("FONT_IMPORT_BLUR")).split(u' ', Qt::SkipEmptyParts);
    const QStringList outline = engineConfigValue(QStringLiteral("FONT_IMPORT_OUTLINE")).split(u' ', Qt::SkipEmptyParts);
    for (int i = 0; i < 4; ++i)
        if (blur.value(i) == QLatin1String("1"))
            names << QStringLiteral("%1-Blur-%2").arg(name).arg(i + 1);
    for (int i = 0; i < 3; ++i)
        if (outline.value(i) == QLatin1String("1"))
            names << QStringLiteral("%1-Outline-%2").arg(name).arg(i + 1);

    // Progress as the engine reports it; the outline pass is the reading of the glyph
    // table (the outlines themselves are not stored, QUESTIONS "font import").
    for (int p : {0, 50, 100})
        broadcast(QStringLiteral("MESSAGE Generating Font Outline %1%").arg(p));
    const codec::AssetItem base = baseFontItem(m_rt, name, wire, bytes, *font);
    const int glyphs = font->header().glyphCount;
    Runtime *rt = &m_rt;
    Interpreter *in = &m_in;
    QStringList locations;
    for (const QString &n : names)
        locations << QStringLiteral("FONT*") + (dest == QLatin1String("/") ? QString() : dest.mid(1) + u'/') + n;
    return later([=](std::function<void(Reply)> done) {
        auto baseId = std::make_shared<codec::AssetId>();
        auto steps = std::make_shared<QList<Step>>();
        steps->append([store, in, name, base, baseId](std::function<void(QString)> next) {
            emit in->broadcast(QStringLiteral("MESSAGE Saving base font"));
            store->findFile(u'/' + name, 148, [store, name, base, baseId, next](std::optional<codec::AssetId> existing) {
                if (existing) {
                    *baseId = *existing;
                    return store->overwrite(*existing, base, next);
                }
                store->create(QStringLiteral("/"), name, base, {}, [baseId, next](codec::AssetId id, const QString &e) {
                    *baseId = id;
                    next(e);
                });
            });
        });
        steps->append([store, dest](std::function<void(QString)> next) { store->ensureFolder(dest, next); });
        for (const QString &n : names)
            steps->append([store, in, rt, dest, n, baseId, glyphs](std::function<void(QString)> next) {
                emit in->broadcast(QStringLiteral("MESSAGE Saving font"));
                const codec::AssetItem item = classicFontItem(*rt, n, *baseId, glyphs);
                store->findFile(dest + u'/' + n, 51, [store, dest, n, item, next](std::optional<codec::AssetId> existing) {
                    if (existing)
                        return store->overwrite(*existing, item, next);
                    store->create(dest, n, item, {}, [next](codec::AssetId, const QString &e) { next(e); });
                });
            });
        runSteps(steps, 0, [in, locations, done](const QString &e) {
            emit in->broadcast(QStringLiteral("MESSAGE_END "));
            done(e.isEmpty() ? ok(locations.join(u' ')) : fail(e));
        });
    });
}

} // namespace obc::native
