// obccodec: command-line tool for the asset formats (specs/format/).
//
//   obccodec info    <file>                         summary of a .vdb blob or .via archive
//   obccodec dump    <file> [--item N] [--unit U] [--elements] [--depth N]
//                                                   JSON (container + decoded model), or an element tree
//   obccodec verify  [--jobs N] [--quiet] <file|dir>…  parse + round-trip checks, with a summary
//   obccodec extract <file> <outdir> [--item N]     units, icons and images
//   obccodec pack    <out.via> <source> [edits]     write an archive from a (edited) scene
//
// pack edits: --rename OLD=NEW, --move NAME=x,y,z, --uuid UUID | --new-uuid, --name NAME,
//             --folder /path (default /vizartist-qt-test), --folder-id ID (asset server id of the folder)
#include "codec/AssetData.h"
#include "codec/AssetPackage.h"
#include "codec/Bytes.h"
#include "codec/Describe.h"
#include "codec/ElementStream.h"
#include "codec/ImageConvert.h"
#include "codec/SceneData.h"
#include "codec/VdbFile.h"
#include "codec/Verify.h"
#include "codec/ViaArchive.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMap>
#include <QTextStream>

#include <atomic>
#include <cstdio>
#include <mutex>
#include <optional>
#include <thread>

using namespace obc::codec;

namespace {

QTextStream &out()
{
    static QTextStream s(stdout);
    return s;
}

QTextStream &err()
{
    static QTextStream s(stderr);
    return s;
}

int usage()
{
    err() << "usage: obccodec info|dump|verify|extract|pack … (see the comment at the top of tools/obccodec/main.cpp\n"
             "       or README.md, \"Asset formats\")\n";
    return 2;
}

struct Loaded {
    QByteArray data;
    std::optional<VdbFile> vdb;
    std::optional<ViaArchive> via;
    QList<AssetItem> items;
};

std::optional<Loaded> load(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        err() << path << ": " << f.errorString() << "\n";
        return std::nullopt;
    }
    Loaded l;
    l.data = f.readAll();
    QString e;
    if (VdbFile::looksLikeBlob(l.data)) {
        l.vdb = VdbFile::parse(l.data, &e);
        if (l.vdb) {
            l.items.append(itemFromVdb(*l.vdb));
            return l;
        }
    } else if (ViaArchive::looksLikeArchive(l.data)) {
        l.via = ViaArchive::parse(l.data, &e);
        if (l.via) {
            l.items = itemsFromArchive(*l.via);
            return l;
        }
    } else {
        e = QStringLiteral("neither a .vdb blob nor a VIZ3ARCH archive");
    }
    err() << path << ": " << e << "\n";
    return std::nullopt;
}

QString timeText(qint64 t)
{
    return t ? QDateTime::fromSecsSinceEpoch(t, QTimeZone::UTC).toString(Qt::ISODate) : QStringLiteral("-");
}

QString optionValue(QStringList &args, const QString &name, const QString &def = {})
{
    const qsizetype i = args.indexOf(name);
    if (i < 0 || i + 1 >= args.size())
        return def;
    const QString v = args[i + 1];
    args.remove(i, 2);
    return v;
}

QStringList optionValues(QStringList &args, const QString &name)
{
    QStringList out;
    for (;;) {
        const qsizetype i = args.indexOf(name);
        if (i < 0 || i + 1 >= args.size())
            return out;
        out << args[i + 1];
        args.remove(i, 2);
    }
}

bool optionFlag(QStringList &args, const QString &name)
{
    return args.removeAll(name) > 0;
}

int selectItem(const Loaded &l, const QString &sel)
{
    if (sel.isEmpty())
        return 0;
    bool ok = false;
    const int n = sel.toInt(&ok);
    if (ok)
        return n;
    for (int i = 0; i < l.items.size(); ++i)
        if (QString::fromLatin1(l.items[i].name) == sel || l.items[i].path == sel || l.items[i].id.toEngineString() == sel)
            return i;
    return -1;
}

// --- info -----------------------------------------------------------------------------

int cmdInfo(QStringList args)
{
    if (args.isEmpty())
        return usage();
    const auto l = load(args[0]);
    if (!l)
        return 1;
    if (l->vdb) {
        const VdbFile &v = *l->vdb;
        out() << "blob " << v.id().toEngineString() << "  " << QString::fromLatin1(v.name()) << "  type " << v.type() << " ("
              << typeNameForType(v.type()) << ")\n";
        out() << "  created " << timeText(v.created()) << ", modified " << timeText(v.modified()) << ", owner " << v.owner()
              << ", rights " << hexU32(v.rights(), 4) << ", record format " << spacedHex(v.recordFormat()) << "\n";
        out() << "  file " << l->data.size() << " bytes, logical end " << v.logicalEnd()
              << (v.hasStandardLayout() ? "" : ", non-standard layout") << "\n";
        const CheckValue cv = v.computeChecksum();
        out() << "  checksum stored " << hexU32(v.storedChecksumHi()) << ":" << hexU32(v.storedChecksumLo()) << ", computed "
              << hexU32(cv.hi()) << ":" << hexU32(cv.lo()) << (v.checksumMatches() ? " (match)" : " (differs)") << "\n";
        static const char *lists[4] = {"folders", "referenced by", "references", "list 3"};
        for (int i = 0; i < 4; ++i) {
            QStringList ids;
            for (const AssetId &id : v.links()[size_t(i)])
                ids << id.toEngineString();
            out() << "  " << lists[i] << ": " << (ids.isEmpty() ? QStringLiteral("-") : ids.join(QStringLiteral(", "))) << "\n";
        }
        for (const VdbUnit &u : v.units()) {
            QStringList attrs;
            for (const VdbUnit::Attribute &a : u.attributes)
                attrs << QString::fromLatin1(a.value);
            QString blocks;
            if (u.framed && !u.bytes.isEmpty()) {
                const UnframeResult r = BlockFraming::unframe(u.bytes);
                int z = 0;
                for (const FrameBlock &b : r.blocks)
                    z += b.stored ? 0 : 1;
                blocks = QStringLiteral(", %1 blocks (%2 zlib), %3 decoded").arg(r.blocks.size()).arg(z).arg(r.raw.size());
            }
            out() << "  unit " << u.index << " " << attrs.join(u' ') << ": " << u.bytes.size() << " bytes, " << u.fragments.size()
                  << " fragment(s)" << blocks << "\n";
        }
        return 0;
    }
    const ViaArchive &a = *l->via;
    const ViaHeader &h = a.header;
    const CheckValue hc = ViaArchive::computeHeaderChecksum(l->data);
    out() << "archive " << QString::fromLatin1(h.magic) << " format 0x" << QString::number(h.format, 16) << ", library "
          << h.archiveVersion.toString() << ", server " << h.serverVersion.toString() << ", client " << h.clientVersion.toString()
          << ", application " << QString::fromLatin1(h.application.trimmed()) << " " << h.appVersion.toString() << "\n";
    out() << "  " << h.fileCount << " files, created " << timeText(h.created) << ", modified " << timeText(h.modified)
          << ", user " << QString::fromLatin1(h.userName.trimmed()) << " (" << h.userId << "), server "
          << QString::fromLatin1(h.server.trimmed()) << "\n";
    out() << "  header checksum " << (hc.hiLoBytes() == h.checksum ? "ok" : "DIFFERS") << ", size " << l->data.size()
          << (h.totalFileSize == quint64(l->data.size()) ? " (= header)" : " (header says other)") << "\n";
    for (int i = 0; i < a.files.size(); ++i) {
        const ViaFile &f = a.files[i];
        out() << "  [" << i << "] " << QString::fromLatin1(f.typeName) << " " << a.itemPath(f) << "  " << f.id.toEngineString()
              << "  " << f.units.size() << " units, " << f.references.size() << " refs, entry point "
              << (f.links.isEmpty() ? -1 : f.links.first().entryPoint) << ", modified " << timeText(f.modified) << "\n";
    }
    QStringList folders;
    for (const ViaFolder &f : a.folders)
        if (f.kind)
            folders << a.folderPath(f.id) + QStringLiteral(" (%1)").arg(f.id.toEngineString());
    out() << "  folders: " << folders.join(QStringLiteral(", ")) << "\n";
    QStringList users;
    for (const ViaUser &u : a.users)
        users << QStringLiteral("%1 (%2)").arg(QString::fromLatin1(u.login)).arg(u.id);
    out() << "  users: " << users.join(QStringLiteral(", ")) << (a.comment ? ", has a comment" : "") << "\n";
    return 0;
}

// --- dump -----------------------------------------------------------------------------

QJsonObject modelJson(const AssetItem &it)
{
    QJsonObject o;
    const AssetUnit *data = it.unit("Data");
    if (!data)
        return o;
    const UnframeResult un = data->decoded();
    if (!un.ok)
        return QJsonObject{{QStringLiteral("error"), un.error}};
    if (it.type == 48) {
        QString e;
        auto doc = SceneDocument::decode(un.raw, it.referenceIds(), &e);
        return doc ? doc->toJson() : QJsonObject{{QStringLiteral("error"), e}};
    }
    const ParseResult pr = ElementStream::parse(un.raw);
    if (!pr.ok)
        return QJsonObject{{QStringLiteral("error"), pr.error}};
    if (it.type == 49) {
        auto img = ImageAsset::decode(pr.root);
        if (!img)
            return o;
        o[QStringLiteral("name")] = QString::fromLatin1(img->name);
        o[QStringLiteral("width")] = qint64(img->picture.width);
        o[QStringLiteral("height")] = qint64(img->picture.height);
        o[QStringLiteral("gl_format")] = hexU32(img->picture.glFormat, 4);
        o[QStringLiteral("bytes_per_pixel")] = img->picture.bytesPerPixel();
        o[QStringLiteral("compression")] = QJsonArray{qint64(img->compression[0]), qint64(img->compression[1]), qint64(img->compression[2])};
        QJsonArray levels;
        for (const ImageMipLevel &m : img->levels)
            levels.append(QJsonObject{{QStringLiteral("unit"), QString::fromLatin1(m.unitName)},
                                      {QStringLiteral("width"), qint64(m.width)},
                                      {QStringLiteral("height"), qint64(m.height)}});
        o[QStringLiteral("mip_levels")] = levels;
    } else if (it.type == 47) {
        if (auto m = MaterialAsset::decode(un.raw))
            o = materialToJson(m->material);
    } else if (it.type == 50) {
        if (auto m = MeshData::decode(pr.root)) {
            auto arr = [](const auto &l) {
                QJsonArray a;
                for (auto v : l)
                    a.append(double(v));
                return a;
            };
            o[QStringLiteral("mesh_count")] = m->meshCount;
            o[QStringLiteral("indices")] = arr(m->indices);
            o[QStringLiteral("positions")] = arr(m->positions);
            o[QStringLiteral("normals")] = arr(m->normals);
            o[QStringLiteral("tangents")] = arr(m->tangents);
            o[QStringLiteral("texcoords")] = arr(m->texcoords);
        }
    }
    return o;
}

int cmdDump(QStringList args)
{
    const QString itemSel = optionValue(args, QStringLiteral("--item"));
    const QString unitName = optionValue(args, QStringLiteral("--unit"));
    const int depth = optionValue(args, QStringLiteral("--depth"), QStringLiteral("-1")).toInt();
    const bool elements = optionFlag(args, QStringLiteral("--elements"));
    if (args.isEmpty())
        return usage();
    const auto l = load(args[0]);
    if (!l)
        return 1;
    const int idx = selectItem(*l, itemSel);
    if (idx < 0 || idx >= l->items.size()) {
        err() << "no such item: " << itemSel << "\n";
        return 1;
    }
    const AssetItem &it = l->items[idx];
    if (elements || !unitName.isEmpty()) {
        const AssetUnit *u = it.unit(unitName.isEmpty() ? QByteArray("Data") : unitName.toLatin1());
        if (!u) {
            err() << "no unit " << unitName << "\n";
            return 1;
        }
        const UnframeResult un = u->decoded();
        if (!un.ok) {
            err() << un.error << "\n";
            return 1;
        }
        const ParseResult pr = ElementStream::parse(un.raw);
        if (!pr.ok) {
            err() << pr.error << " at " << pr.errorOffset << "\n";
            return 1;
        }
        out() << ElementStream::treeText(pr.root, depth, 64);
        return 0;
    }
    QJsonObject o;
    if (l->vdb)
        o[QStringLiteral("blob")] = describeVdb(*l->vdb, l->data);
    else if (itemSel.isEmpty())
        o[QStringLiteral("archive")] = describeVia(*l->via, l->data);
    o[QStringLiteral("item")] = QJsonObject{{QStringLiteral("name"), QString::fromLatin1(it.name)},
                                            {QStringLiteral("uuid"), it.id.toEngineString()},
                                            {QStringLiteral("type"), it.type},
                                            {QStringLiteral("path"), it.path}};
    o[QStringLiteral("model")] = modelJson(it);
    out() << QJsonDocument(o).toJson(QJsonDocument::Indented);
    return 0;
}

// --- verify ---------------------------------------------------------------------------

int cmdVerify(QStringList args)
{
    const int jobs = optionValue(args, QStringLiteral("--jobs"), QString::number(std::max(1u, std::thread::hardware_concurrency()))).toInt();
    const bool quiet = optionFlag(args, QStringLiteral("--quiet"));
    VerifyOptions opt;
    opt.sceneModel = !optionFlag(args, QStringLiteral("--no-model"));
    opt.assetModel = opt.sceneModel;
    if (args.isEmpty())
        return usage();
    QStringList files;
    for (const QString &a : args) {
        QFileInfo fi(a);
        if (fi.isDir()) {
            QDirIterator it(a, {QStringLiteral("*.vdb"), QStringLiteral("*.via")}, QDir::Files, QDirIterator::Subdirectories);
            QStringList found;
            while (it.hasNext())
                found << it.next();
            found.sort();
            files << found;
        } else {
            files << a;
        }
    }
    QList<VerifyReport> reports(files.size());
    std::atomic<int> next{0};
    std::vector<std::thread> pool;
    for (int t = 0; t < std::max(1, jobs); ++t)
        pool.emplace_back([&] {
            for (int i = next++; i < files.size(); i = next++)
                reports[i] = verifyFile(files[i], opt);
        });
    for (std::thread &t : pool)
        t.join();

    VerifyReport sum;
    int vdbs = 0, vias = 0, notAsset = 0, failed = 0, vdbRt = 0, vdbLayoutRt = 0, vdbStd = 0, viaRt = 0, viaHdr = 0;
    QStringList vdbNotRt, viaNotRt;
    for (const VerifyReport &r : std::as_const(reports)) {
        switch (r.kind) {
        case VerifyReport::Vdb:
            ++vdbs;
            vdbRt += r.containerRoundTrip;
            vdbLayoutRt += r.layoutRoundTrip;
            vdbStd += r.standardLayout;
            if (!r.containerRoundTrip)
                vdbNotRt << QStringLiteral("%1 (%2, first difference at %3)")
                                .arg(r.path, r.standardLayout ? QStringLiteral("standard layout") : QStringLiteral("non-standard layout"))
                                .arg(r.firstDifference);
            break;
        case VerifyReport::Via:
            ++vias;
            viaRt += r.containerRoundTrip;
            viaHdr += r.headerChecksumOk;
            if (!r.containerRoundTrip)
                viaNotRt << QStringLiteral("%1 (first difference at %2)").arg(r.path).arg(r.firstDifference);
            break;
        case VerifyReport::NotAsset:
            ++notAsset;
            continue;
        case VerifyReport::Failed:
            ++failed;
            out() << "FAILED " << r.path << ": " << r.error << "\n";
            continue;
        }
        sum.items += r.items;
        sum.units += r.units;
        sum.emptyUnits += r.emptyUnits;
        sum.framedUnits += r.framedUnits;
        sum.unframeOk += r.unframeOk;
        sum.tokenizeOk += r.tokenizeOk;
        sum.roundTripOk += r.roundTripOk;
        sum.legacyUnits += r.legacyUnits;
        sum.versionUnits += r.versionUnits;
        sum.versionOk += r.versionOk;
        sum.checksumItems += r.checksumItems;
        sum.checksumMatch += r.checksumMatch;
        sum.checksumMismatchRefs += r.checksumMismatchRefs;
        sum.checksumMismatchNoRefs += r.checksumMismatchNoRefs;
        sum.scenes += r.scenes;
        sum.scenesDecoded += r.scenesDecoded;
        sum.scenesRoundTrip += r.scenesRoundTrip;
        sum.containers += r.containers;
        sum.images += r.images;
        sum.imagesDecoded += r.imagesDecoded;
        sum.otherImageFormats += r.otherImageFormats;
        sum.materials += r.materials;
        sum.materialsDecoded += r.materialsDecoded;
        sum.geometries += r.geometries;
        sum.meshesDecoded += r.meshesDecoded;
        if (!quiet)
            for (const QString &p : r.problems)
                out() << "  " << r.path << ": " << p << "\n";
    }
    out() << "files: " << files.size() << " (" << vdbs << " blobs, " << vias << " archives, " << notAsset << " other, " << failed
          << " failed to parse)\n";
    out() << "items: " << sum.items << "; units: " << sum.units << " (" << sum.emptyUnits << " empty, " << sum.versionUnits
          << " VERSION, " << sum.versionOk << " of them round-trip)\n";
    out() << "framed units: " << sum.framedUnits << ", unframed " << sum.unframeOk << ", tokenized " << sum.tokenizeOk
          << ", element stream round trip " << sum.roundTripOk << ", with legacy endings " << sum.legacyUnits << "\n";
    if (vdbs)
        out() << "blobs: re-assembled byte-identical (V§9) " << vdbRt << " of " << vdbs << " (" << vdbStd
              << " with the standard layout); with their own layout " << vdbLayoutRt << " of " << vdbs << "\n";
    if (vias)
        out() << "archives: header checksum ok " << viaHdr << " of " << vias << "; rebuilt from records byte-identical " << viaRt
              << " of " << vias << "\n";
    out() << "item checksums: " << sum.checksumMatch << " of " << sum.checksumItems << " match (mismatch: "
          << sum.checksumMismatchRefs << " with references, " << sum.checksumMismatchNoRefs << " without)\n";
    if (opt.sceneModel)
        out() << "scenes: " << sum.scenes << ", decoded " << sum.scenesDecoded << " (" << sum.containers
              << " containers), decode->encode identical " << sum.scenesRoundTrip
              << "; images " << sum.imagesDecoded << " of " << sum.images << "; materials " << sum.materialsDecoded << " of "
              << sum.materials << "; geometries " << sum.geometries << " (" << sum.meshesDecoded << " with a mesh)\n";
    if (!sum.otherImageFormats.isEmpty()) {
        QMap<quint32, int> byFormat;
        for (quint32 f : std::as_const(sum.otherImageFormats))
            ++byFormat[f];
        QStringList l;
        for (auto it = byFormat.cbegin(); it != byFormat.cend(); ++it)
            l << QStringLiteral("%1 × %2").arg(hexU32(it.key(), 4)).arg(it.value());
        out() << "images with a pixel format outside AD§2.2 (decoded, pixels not converted): " << l.join(QStringLiteral(", ")) << "\n";
    }
    for (const QString &s : std::as_const(vdbNotRt))
        out() << "  blob not re-assembled: " << s << "\n";
    for (const QString &s : std::as_const(viaNotRt))
        out() << "  archive not rebuilt: " << s << "\n";
    const bool ok = failed == 0 && sum.unframeOk == sum.framedUnits && sum.tokenizeOk == sum.framedUnits
                    && sum.roundTripOk == sum.framedUnits && sum.scenesRoundTrip == sum.scenes;
    return ok ? 0 : 1;
}

// --- extract --------------------------------------------------------------------------

QString safeName(QString s)
{
    for (QChar &c : s)
        if (!c.isLetterOrNumber() && c != u'.' && c != u'_' && c != u'-')
            c = u'_';
    return s;
}

int cmdExtract(QStringList args)
{
    const QString itemSel = optionValue(args, QStringLiteral("--item"));
    if (args.size() < 2)
        return usage();
    const auto l = load(args[0]);
    if (!l)
        return 1;
    QDir dir(args[1]);
    if (!dir.mkpath(QStringLiteral(".")))
        return 1;
    int written = 0;
    auto save = [&](const QString &path, const QByteArray &b) {
        QFile f(path);
        if (f.open(QIODevice::WriteOnly) && f.write(b) == b.size())
            ++written;
        else
            err() << "cannot write " << path << "\n";
    };
    for (int i = 0; i < l->items.size(); ++i) {
        if (!itemSel.isEmpty() && i != selectItem(*l, itemSel))
            continue;
        const AssetItem &it = l->items[i];
        const QString sub = QStringLiteral("%1_%2").arg(i).arg(safeName(QString::fromLatin1(it.name)));
        dir.mkpath(sub);
        const QString base = dir.filePath(sub) + u'/';
        for (const AssetUnit &u : it.units) {
            const QString un = QStringLiteral("%1_%2").arg(u.index, 2, 10, QLatin1Char('0')).arg(safeName(QString::fromLatin1(u.name())));
            save(base + un + QStringLiteral(".unit"), u.bytes);
            const UnframeResult r = u.decoded();
            if (!r.ok || u.bytes.isEmpty())
                continue;
            if (u.framed)
                save(base + un + QStringLiteral(".es"), r.raw);
            const ParseResult pr = u.framed ? ElementStream::parse(r.raw) : ParseResult{};
            if (!pr.ok)
                continue;
            if (u.name().startsWith("Icon") || u.name().startsWith("ArtistPreview"))
                if (auto icon = IconImage::decode(pr.root))
                    save(base + un + QStringLiteral(".jpg"), icon->data);
            if (u.name() == "TransparentIcon")
                if (auto t = TransparentIcon::decode(pr.root); t && t->pixels.size() == qsizetype(t->width) * t->height * 4) {
                    QImage img(reinterpret_cast<const uchar *>(t->pixels.constData()), int(t->width), int(t->height),
                               QImage::Format_RGBA8888);
                    img.copy().save(base + un + QStringLiteral(".png"));
                    ++written;
                }
            if (it.type == 49 && (u.name() == "Data" || u.name() == "Original"))
                if (auto img = ImageAsset::decode(pr.root)) {
                    const QImage q = pictureToImage(img->picture);
                    if (!q.isNull() && q.save(base + un + QStringLiteral(".png")))
                        ++written;
                }
            if (it.type == 49 && u.name() == "Original")
                if (const Element *e = pr.root.path({0x0590, 0x0B5E, 0x0591})) {
                    Element wrap(0);
                    Element img(0x0590);
                    Element holder(0x0592);
                    holder.appendChild(*e);
                    img.appendChild(std::move(holder));
                    wrap.appendChild(std::move(img));
                    if (auto a = ImageAsset::decode(wrap)) {
                        const QImage q = pictureToImage(a->picture);
                        if (!q.isNull() && q.save(base + un + QStringLiteral(".png")))
                            ++written;
                    }
                }
        }
    }
    out() << "wrote " << written << " files to " << dir.absolutePath() << "\n";
    return 0;
}

// --- pack -----------------------------------------------------------------------------

bool parseVec(const QString &s, Vec3 *v)
{
    const QStringList p = s.split(u',');
    if (p.size() != 3)
        return false;
    for (int i = 0; i < 3; ++i) {
        bool ok = false;
        (*v)[size_t(i)] = p[i].toFloat(&ok);
        if (!ok)
            return false;
    }
    return true;
}

int cmdPack(QStringList args)
{
    const QString itemSel = optionValue(args, QStringLiteral("--item"));
    const QStringList renames = optionValues(args, QStringLiteral("--rename"));
    const QStringList moves = optionValues(args, QStringLiteral("--move"));
    QString uuidText = optionValue(args, QStringLiteral("--uuid"));
    const bool newUuid = optionFlag(args, QStringLiteral("--new-uuid"));
    const QString name = optionValue(args, QStringLiteral("--name"));
    const QString folder = optionValue(args, QStringLiteral("--folder"), QStringLiteral("/vizartist-qt-test"));
    QString folderIdText = optionValue(args, QStringLiteral("--folder-id"));
    if (args.size() < 2)
        return usage();
    const QString outPath = args[0];
    auto l = load(args[1]);
    if (!l)
        return 1;
    const int idx = selectItem(*l, itemSel);
    if (idx < 0 || idx >= l->items.size()) {
        err() << "no such item\n";
        return 1;
    }
    AssetItem item = l->items[idx];
    if (item.type != 48) {
        err() << "pack writes scenes only (item type " << item.type << ")\n";
        return 1;
    }
    const QStringList folderParts = folder.split(u'/', Qt::SkipEmptyParts);
    if (folderParts.isEmpty()) {
        err() << "--folder must name a folder\n";
        return 1;
    }
    // Folder ids: from --folder-id (the last folder; single-level paths only),
    // or from the source archive's folder records for the same path.
    ArchiveBuildOptions opt;
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    opt.created = opt.modified = now;
    if (!folderIdText.isEmpty()) {
        bool ok = false;
        const AssetId fid = AssetId::parse(folderIdText, &ok);
        if (!ok || folderParts.size() != 1) {
            err() << "--folder-id needs a valid id and a one-level --folder\n";
            return 1;
        }
        opt.folders.append({fid, folderParts[0].toUtf8(), now, now});
    } else if (l->via) {
        AssetId parent;
        for (const QString &p : folderParts) {
            const ViaFolder *found = nullptr;
            for (const ViaFolder &f : l->via->folders)
                if (f.kind && f.parent == parent && textFromBytes(f.name) == p)
                    found = &f;
            if (!found) {
                err() << "folder " << folder << " is not in the source archive; give --folder-id\n";
                return 1;
            }
            opt.folders.append({found->id, found->name, found->created, found->modified});
            parent = found->id;
        }
    } else {
        err() << "give --folder-id (the asset server's id of " << folder << ")\n";
        return 1;
    }

    // Decode the scene, apply the edits, encode.
    const AssetUnit *data = item.unit("Data");
    const UnframeResult un = data ? data->decoded() : UnframeResult{};
    if (!un.ok) {
        err() << "scene has no readable Data unit\n";
        return 1;
    }
    QString e;
    auto doc = SceneDocument::decode(un.raw, item.referenceIds(), &e);
    if (!doc) {
        err() << "scene does not decode: " << e << "\n";
        return 1;
    }
    for (const QString &r : renames) {
        const QStringList p = r.split(u'=');
        SceneContainer *c = p.size() == 2 ? doc->findContainer(p[0]) : nullptr;
        if (!c) {
            err() << "--rename " << r << ": no such container\n";
            return 1;
        }
        c->setName(p[1]);
        out() << "renamed " << p[0] << " -> " << p[1] << "\n";
    }
    for (const QString &m : moves) {
        const QStringList p = m.split(u'=');
        Vec3 v{};
        SceneContainer *c = p.size() == 2 ? doc->findContainer(p[0]) : nullptr;
        if (!c || !parseVec(p[1], &v)) {
            err() << "--move " << m << ": no such container or bad x,y,z\n";
            return 1;
        }
        c->setPosition(v);
        out() << "moved " << p[0] << " to " << p[1] << (c->transformCopy ? " (07B0 and slot 26)" : " (07B0 only)") << "\n";
    }
    const QByteArray stream = doc->encode();
    if (stream != un.raw)
        item.setUnitStream("Data", stream);
    if (newUuid)
        item.id = AssetId::createRandom();
    else if (!uuidText.isEmpty()) {
        bool ok = false;
        item.id = AssetId::parse(uuidText, &ok);
        if (!ok) {
            err() << "bad --uuid\n";
            return 1;
        }
    }
    if (!name.isEmpty())
        item.name = name.toUtf8();
    item.created = item.modified = now;
    const CheckValue cv = item.computeChecksum();
    item.checksum = cv.loHiBytes();
    if (!item.references.isEmpty())
        out() << "note: the scene references " << item.references.size()
              << " other assets; they are not included (reference entries only)\n";

    const ViaArchive arc = buildArchive({item}, opt);
    QFile f(outPath);
    if (!f.open(QIODevice::WriteOnly) || !arc.write(&f)) {
        err() << "cannot write " << outPath << "\n";
        return 1;
    }
    f.close();
    out() << "wrote " << outPath << ": SCENE " << arc.itemPath(arc.files.first()) << " " << item.id.toEngineString() << "\n";
    return 0;
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QStringList args = app.arguments().mid(1);
    if (args.isEmpty())
        return usage();
    const QString cmd = args.takeFirst();
    if (cmd == QLatin1String("info"))
        return cmdInfo(args);
    if (cmd == QLatin1String("dump"))
        return cmdDump(args);
    if (cmd == QLatin1String("verify"))
        return cmdVerify(args);
    if (cmd == QLatin1String("extract"))
        return cmdExtract(args);
    if (cmd == QLatin1String("pack"))
        return cmdPack(args);
    return usage();
}
