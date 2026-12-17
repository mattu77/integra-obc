// NC§21 archives and NC§22 file import (persistence.md NP§5, NP§6): our own
// `.via` reader/writer over the AssetStore, with the import safety rules of
// NP§5.3, and image imports from local files.
#include "AssetStore.h"
#include "Commands.h"
#include "Templates.h"
#include "Thumbnails.h"

#include "codec/AssetData.h"
#include "codec/ImageConvert.h"
#include "codec/ViaArchive.h"
#include "codec/ViaImport.h"
#include "render/ImageExport.h"

#include <QBuffer>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QRegularExpression>
#include <QSaveFile>
#include <QtEndian>

namespace obc::native {

struct Interpreter::ArchiveState {
    // Export: the entry points added since the last CLEAR / STORE.
    struct Entry {
        codec::AssetId id;
        QString word; // "SCENE*vizartist-qt-test/name"
    };
    QList<Entry> entries;
    // Import / listing: the archive opened last.
    std::optional<codec::ViaArchive> opened;
    QByteArray openedData;
    QString openedPath;
};

Interpreter::ArchiveState &Interpreter::archive()
{
    if (!m_archive)
        m_archive = std::make_shared<ArchiveState>();
    return *m_archive;
}

namespace {

const QStringList &poolTypes()
{
    static const QStringList t{QStringLiteral("SCENE"), QStringLiteral("IMAGE"), QStringLiteral("GEOM"), QStringLiteral("FONT"),
                               QStringLiteral("MATERIAL")};
    return t;
}

int typeOfPool(const QString &pool)
{
    // G§7.2 type ids.
    if (pool == QLatin1String("SCENE"))
        return 48;
    if (pool == QLatin1String("IMAGE"))
        return 49;
    if (pool == QLatin1String("GEOM"))
        return 50;
    if (pool == QLatin1String("FONT"))
        return 51;
    if (pool == QLatin1String("MATERIAL"))
        return 47;
    return 0;
}

QString unquote(QString s)
{
    if (s.size() >= 2 && s.startsWith(u'"') && s.endsWith(u'"'))
        s = s.mid(1, s.size() - 2);
    return s;
}

// A path as the editor sends it: local paths with the native PathService, or
// the engine's Wine form ("Z:\home\…") from older callers.
QString localPath(QString p)
{
    p = unquote(p);
    if (p.size() >= 2 && (p.startsWith(QLatin1String("Z:")) || p.startsWith(QLatin1String("z:")))) {
        p = p.mid(2);
        p.replace(u'\\', u'/');
    }
    return p;
}

// NP§5.3 rule 7: names in an archive must be plain names.
bool plainName(const QByteArray &name)
{
    if (name.isEmpty() || name == "." || name == "..")
        return false;
    for (char c : name)
        if (c == '/' || c == '\\' || quint8(c) < 0x20 || c == 0x7F)
            return false;
    return true;
}

// The archived path of a folder ("vizartist-qt-test/sub") through its parent
// chain, checking every folder name; empty with `error` set when unsafe. With
// `chain` also the folder records on the way, root downwards (what a missing
// folder is created with).
QString archivedFolderPath(const codec::ViaArchive &a, const codec::AssetId &folderId, int type, QString *error,
                           QList<ArchivedFolder> *chain = nullptr)
{
    QStringList parts;
    codec::AssetId cur = folderId;
    QSet<codec::AssetId> seen;
    while (!cur.isNull()) {
        if (seen.contains(cur)) {
            *error = QStringLiteral("folder cycle");
            return {};
        }
        seen.insert(cur);
        const codec::ViaFolder *folder = nullptr; // the root record too (ViaArchive::folder() leaves it out)
        for (const codec::ViaFolder &x : a.folders)
            if (x.id == cur)
                folder = &x;
        if (!folder) {
            *error = QStringLiteral("unknown folder");
            return {};
        }
        if (folder->kind == 0 && folder->name.isEmpty())
            break; // the root record
        if (!plainName(folder->name)) {
            *error = QStringLiteral("unsafe folder name");
            return {};
        }
        parts.prepend(QString::fromUtf8(folder->name));
        if (chain) {
            const codec::ViaImportFolder pf = codec::viaImportFolder(*folder);
            chain->prepend({QString::fromUtf8(pf.name), pf.project, pf.created});
        }
        cur = folder->parent;
    }
    // Base fonts lie in the root project (a hub's Fonts folder holds the fonts themselves).
    if (parts.isEmpty() && (type & 0x7FFF) != 148) {
        *error = QStringLiteral("item outside any folder");
        return {};
    }
    return parts.join(u'/');
}

// The archived folder path of a file: that of its first folder link.
QString archivedFolder(const codec::ViaArchive &a, const codec::ViaFile &f, QString *error)
{
    if (f.links.isEmpty()) {
        *error = QStringLiteral("no folder link");
        return {};
    }
    return archivedFolderPath(a, f.links.first().folderId, f.type, error);
}

QString fileWord(const codec::ViaArchive &a, const codec::ViaFile &f)
{
    QString err;
    const QString folder = archivedFolder(a, f, &err);
    const QByteArray name = f.links.isEmpty() ? f.name : f.links.first().name;
    QString type = QString::fromLatin1(f.typeName);
    if (type.isEmpty())
        type = QString::fromLatin1(codec::typeNameForType(f.type & 0x7FFF));
    return type + u'*' + (folder.isEmpty() ? QString() : folder + u'/') + QString::fromUtf8(name);
}

bool isEntryPoint(const codec::ViaFile &f)
{
    for (const codec::ViaLinkName &l : f.links)
        if (l.entryPoint)
            return true;
    return false;
}

// Sequential asynchronous steps.
struct Steps : std::enable_shared_from_this<Steps> {
    int count = 0, next = 0;
    std::function<void(int, std::function<void()>)> step;
    std::function<void()> done;
    void run()
    {
        if (next >= count)
            return done();
        const int k = next++;
        auto self = shared_from_this();
        step(k, [self] { self->run(); });
    }
};

// --- image import (NP§6) ------------------------------------------------------------

// Replaces a JPEG icon (0003) of a unit stream with the image at the icon's size.
QByteArray withIcon(const QByteArray &stream, const QImage &image)
{
    codec::ParseResult pr = codec::ElementStream::parse(stream);
    if (!pr.ok)
        return stream;
    for (codec::Element &top : pr.root.children) {
        codec::Element *h = top.child(0x0003);
        codec::Element *blob = h ? h->child(codec::Element::BlobId) : nullptr;
        if (!h || !blob)
            continue;
        const QByteArray p = h->payload();
        if (p.size() < 2)
            continue;
        const int fmtLen = qFromLittleEndian<quint16>(p.constData());
        if (p.size() < 2 + fmtLen + 8)
            continue;
        const int w = qFromLittleEndian<quint16>(p.constData() + 2 + fmtLen + 4);
        const int hh = qFromLittleEndian<quint16>(p.constData() + 2 + fmtLen + 6);
        QImage icon = image.convertToFormat(QImage::Format_RGB888).scaled(w, hh, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        QByteArray jpeg;
        QBuffer buf(&jpeg);
        buf.open(QIODevice::WriteOnly);
        icon.save(&buf, "JPEG", 90);
        QByteArray np = p.left(2 + fmtLen);
        np += QByteArray(4, '\0');
        qToLittleEndian<quint32>(quint32(jpeg.size()), np.data() + 2 + fmtLen);
        np += p.mid(2 + fmtLen + 4);
        h->setPayload(np);
        blob->blob = jpeg;
    }
    return codec::ElementStream::serialize(pr.root);
}

QByteArray withTransparentIcon(const QByteArray &stream, const QImage &image, bool ownSize = false)
{
    codec::ParseResult pr = codec::ElementStream::parse(stream);
    if (!pr.ok)
        return stream;
    // V§5.4: the size 20D2 and the pixels 20D1 are children of the stream's root.
    for (codec::Element *top : {&pr.root}) {
        codec::Element *dims = top->child(0x20D2);
        codec::Element *holder = top->child(0x20D1);
        codec::Element *blob = holder ? holder->child(codec::Element::BlobId) : nullptr;
        if (!dims || !blob || dims->payloadSize() != 8)
            continue;
        QByteArray d = dims->payload();
        if (ownSize) { // the picture's own size (a camera aspect, RQ§3)
            qToLittleEndian<quint32>(quint32(image.width()), d.data());
            qToLittleEndian<quint32>(quint32(image.height()), d.data() + 4);
            dims->setPayload(d);
        }
        const int w = int(qFromLittleEndian<quint32>(d.constData())), h = int(qFromLittleEndian<quint32>(d.constData() + 4));
        const QImage t = image.convertToFormat(QImage::Format_RGBA8888).scaled(w, h, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        QByteArray px;
        for (int y = 0; y < t.height(); ++y)
            px.append(reinterpret_cast<const char *>(t.constScanLine(y)), t.width() * 4);
        blob->blob = px; // RGBA, rows top-down (as the engine's saves decode)
    }
    return codec::ElementStream::serialize(pr.root);
}

std::optional<codec::AssetItem> imageItem(const codec::AssetItem &tpl, const QImage &image, const QString &name)
{
    if (tpl.units.isEmpty() || image.isNull())
        return std::nullopt;
    codec::AssetItem item = tpl;
    item.id = codec::AssetId();
    item.name = name.toUtf8();
    item.type = 49;
    item.references.clear();
    const codec::ImagePicture pic = codec::imageToPicture(image);
    const QByteArray data = codec::ImageAsset::encodeData(item.name, pic);
    item.setUnitStream("Data", data);
    // Original: <0590 <0B5E <0591 picture>>> (AD§2.3), the picture as imported.
    if (codec::AssetUnit *o = item.unit("Original")) {
        codec::ParseResult po = codec::ElementStream::parse(o->decoded().raw);
        codec::ParseResult pd = codec::ElementStream::parse(data);
        const codec::Element *picture = pd.ok ? pd.root.path({0x0590, 0x0592, 0x0591}) : nullptr;
        if (codec::Element *dst = po.ok ? po.root.path({0x0590, 0x0B5E, 0x0591}) : nullptr; dst && picture) {
            *dst = *picture;
            item.setUnitStream("Original", codec::ElementStream::serialize(po.root));
        }
    }
    const QByteArray size = QStringLiteral("s=%1*%2").arg(image.width()).arg(image.height()).toLatin1();
    for (const char *unit : {"Data", "Original"})
        if (codec::AssetUnit *u = item.unit(unit); u && u->attributes.size() > 1)
            u->attributes[1] = size;
    // L§ "Thumbnails": colour above its alpha as grey, fitted and centred on grey 209;
    // IconSmall and Icon 64×64, IconLarge 640×360.
    const QImage small = thumbs::imageIconPanel(image, 64, 64), large = thumbs::imageIconPanel(image, 640, 360);
    for (const char *unit : {"IconSmall", "Icon", "IconLarge"})
        if (codec::AssetUnit *u = item.unit(unit))
            item.setUnitStream(unit, withIcon(u->decoded().raw, qstrcmp(unit, "IconLarge") == 0 ? large : small));
    if (codec::AssetUnit *u = item.unit("TransparentIcon"))
        item.setUnitStream("TransparentIcon", withTransparentIcon(u->decoded().raw, image));
    return item;
}

} // namespace

QByteArray iconStreamWith(const QByteArray &stream, const QImage &image)
{
    return withIcon(stream, image);
}

QByteArray transparentIconStreamWith(const QByteArray &stream, const QImage &image, bool ownSize)
{
    return withTransparentIcon(stream, image, ownSize);
}

// --- NC§21 ---------------------------------------------------------------------------

Reply Commands::archiveGroup(ParsedCommand &c, Interpreter::Outcome *)
{
    Interpreter::ArchiveState &st = m_in.archive();
    const QString &v = c.verb;
    const QStringList steps = c.steps.mid(1);
    AssetStore *store = m_in.assetStore();
    if (steps.isEmpty()) {
        if (v == QLatin1String("CLEAR")) {
            st = Interpreter::ArchiveState{};
            return ok();
        }
        if (v == QLatin1String("OPEN")) {
            // AR-02: read with ViaArchive.
            const QString path = localPath(c.args.value(0));
            QFile f(path);
            QString err;
            if (!f.open(QIODevice::ReadOnly))
                return fail(QStringLiteral("archive-error: Cannot open archive %1. error: %2 (2)").arg(unquote(c.args.value(0)), f.errorString()));
            QByteArray data = f.readAll();
            auto a = codec::ViaArchive::parse(data, &err);
            if (!a)
                return fail(QStringLiteral("archive-error: Cannot open archive %1. error: %2 (2)").arg(unquote(c.args.value(0)), err));
            st.opened = std::move(a);
            st.openedData = std::move(data);
            st.openedPath = path;
            return ok();
        }
        if (v == QLatin1String("STORE"))
            return archiveStore(c);
        if (v == QLatin1String("IMPORT"))
            return archiveImport(c);
        if (v.startsWith(QLatin1String("IMPORT_")))
            return fail(why::notAvailable()); // AR-08 D
        return fail(why::invalidCommand(v.isEmpty() ? QStringLiteral("ARCHIVE") : v));
    }
    const QString prop = steps.join(u'*');
    if (v == QLatin1String("GET")) {
        // AR-03: the opened archive's words, or the pending export list.
        QStringList words;
        const bool entry = prop == QLatin1String("ENTRYPOINTS"), all = prop == QLatin1String("CONTENT");
        if (!entry && !all && !poolTypes().contains(prop))
            return fail(why::invalidCommand(v));
        if (st.opened) {
            for (const codec::ViaFile &f : st.opened->files) {
                const QString w = fileWord(*st.opened, f);
                if (entry && !isEntryPoint(f))
                    continue;
                if (!entry && !all && !w.startsWith(prop + u'*'))
                    continue;
                words << w;
            }
        } else {
            for (const auto &e : std::as_const(st.entries))
                if (entry || all || e.word.startsWith(prop + u'*'))
                    words << e.word;
        }
        return ok(words.join(u' '));
    }
    if (v == QLatin1String("ADD")) {
        // AR-04: an entry point by uuid or pool location.
        if (!poolTypes().contains(prop) || c.args.isEmpty())
            return fail(why::arguments());
        if (!store || !store->isOnline())
            return fail(QStringLiteral("not logged in to the asset server"));
        const QString arg = unquote(c.args.value(0));
        const QString pool = prop;
        Interpreter::ArchiveState *state = &st;
        if (arg.startsWith(u'<')) {
            bool okId = false;
            const codec::AssetId id = codec::AssetId::parse(arg, &okId);
            if (!okId)
                return fail(why::invalidParameter());
            return later([store, id, pool, state](std::function<void(Reply)> done) {
                store->info(id, [id, pool, state, done](std::optional<AssetInfo> i) {
                    if (!i)
                        return done(fail(QStringLiteral("could not find object")));
                    QString p = i->path();
                    if (p.startsWith(u'/'))
                        p.remove(0, 1);
                    state->entries.append({id, pool + u'*' + p});
                    done(ok());
                });
            });
        }
        QString path = arg.section(u'*', 1);
        if (path.isEmpty())
            path = arg;
        if (path.startsWith(u'/'))
            path.remove(0, 1);
        return later([store, path, pool, state](std::function<void(Reply)> done) {
            store->findFile(u'/' + path, typeOfPool(pool), [path, pool, state, done](std::optional<codec::AssetId> id) {
                if (!id)
                    return done(fail(QStringLiteral("could not find object")));
                state->entries.append({*id, pool + u'*' + path});
                done(ok());
            });
        });
    }
    if (v == QLatin1String("REMOVE") || v == QLatin1String("REMOVE_ALL"))
        return fail(why::notAvailable()); // AR-05 D
    return fail(why::invalidCommand(v));
}

Reply Commands::archiveStore(ParsedCommand &c)
{
    // AR-06, NP§5.1.
    Interpreter::ArchiveState &st = m_in.archive();
    if (st.entries.isEmpty())
        return fail(QStringLiteral("the current archive has no content. It can not be saved"));
    AssetStore *store = m_in.assetStore();
    if (!store || !store->isOnline())
        return fail(QStringLiteral("not logged in to the asset server"));
    const QString path = localPath(c.args.value(0));
    if (path.isEmpty())
        return fail(why::arguments());
    const QList<Interpreter::ArchiveState::Entry> entries = st.entries;
    Interpreter::ArchiveState *state = &st;
    return later([store, path, entries, state](std::function<void(Reply)> done) {
        struct Work {
            QList<codec::AssetItem> items;
            QSet<codec::AssetId> seen;
            QString error;
            QStringList folders; // every folder path on the item paths, parents first
            QHash<QString, codec::AssetId> folderIds;
        };
        auto w = std::make_shared<Work>();
        auto fetch = std::make_shared<Steps>();
        fetch->count = int(entries.size());
        fetch->step = [store, entries, w](int i, std::function<void()> next) {
            store->fetchClosure(entries[i].id, [w, next](QList<codec::AssetItem> items, QString err) {
                if (!err.isEmpty() && w->error.isEmpty())
                    w->error = err;
                for (const codec::AssetItem &it : items)
                    if (!w->seen.contains(it.id)) {
                        w->seen.insert(it.id);
                        w->items.append(it);
                    }
                next();
            });
        };
        fetch->done = [store, path, entries, state, done, w] {
            if (!w->error.isEmpty() || w->items.isEmpty())
                return done(fail(w->error.isEmpty() ? QStringLiteral("could not read the archive content") : w->error));
            for (const codec::AssetItem &it : std::as_const(w->items)) {
                const QStringList parts = it.path.split(u'/', Qt::SkipEmptyParts);
                QString p;
                for (qsizetype i = 0; i + 1 < parts.size(); ++i) {
                    p += u'/' + parts[i];
                    if (!w->folders.contains(p))
                        w->folders.append(p);
                }
            }
            auto ids = std::make_shared<Steps>();
            ids->count = int(w->folders.size());
            ids->step = [store, w](int i, std::function<void()> next) {
                store->folderId(w->folders[i], [w, i, next](std::optional<codec::AssetId> id) {
                    w->folderIds.insert(w->folders[i], id.value_or(codec::AssetId::createRandom()));
                    next();
                });
            };
            ids->done = [store, path, entries, state, done, w] {
                codec::ArchiveBuildOptions o;
                o.created = o.modified = QDateTime::currentSecsSinceEpoch();
                o.userName = store->userName().toUtf8();
                o.userId = quint16(qMax(1, store->userId()));
                o.application = "obc";
                o.appVersion = QStringLiteral(OBC_VERSION ".0");
                for (const auto &e : entries)
                    o.entryPoints.append(e.id);
                codec::ViaArchive a = codec::buildArchive(w->items, o);
                // Folder records for every folder on the item paths (root first),
                // each file linked into its own folder (NP§5.1).
                const codec::AssetId rootId = a.folders.isEmpty() ? codec::AssetId() : a.folders.first().id;
                for (const QString &f : std::as_const(w->folders)) {
                    codec::ViaFolder rec;
                    rec.id = w->folderIds.value(f);
                    const QString parent = f.section(u'/', 0, -2);
                    rec.parent = parent.isEmpty() ? rootId : w->folderIds.value(parent);
                    rec.name = f.section(u'/', -1).toUtf8();
                    rec.owner = o.userId;
                    rec.kind = 1;
                    rec.created = rec.modified = o.created;
                    a.folders.append(rec);
                }
                for (int i = 0; i < a.files.size() && i < w->items.size(); ++i) {
                    const QString folder = u'/' + w->items[i].path.section(u'/', 0, -2);
                    for (codec::ViaLinkName &l : a.files[i].links) {
                        l.folderId = w->folderIds.value(folder);
                        l.folderId2 = l.folderId;
                    }
                }
                QSaveFile out(path);
                const QByteArray bytes = a.serialize();
                if (!out.open(QIODevice::WriteOnly) || out.write(bytes) != bytes.size() || !out.commit())
                    return done(fail(QStringLiteral("archive-error: Cannot write archive %1. error: %2").arg(path, out.errorString())));
                state->entries.clear(); // STORE clears the archive (E§5.4)
                done(ok());
            };
            ids->run();
        };
        fetch->run();
    });
}

Reply Commands::archiveImport(ParsedCommand &c)
{
    // AR-07 with the NP§5.3 safety rules.
    Interpreter::ArchiveState &st = m_in.archive();
    AssetStore *store = m_in.assetStore();
    if (!store || !store->isOnline())
        return fail(QStringLiteral("not logged in to the asset server"));
    const QString path = localPath(c.args.value(0));
    if (!st.opened || st.openedPath != path) {
        // The engine accepts an import without an OPEN (E§5.5).
        ParsedCommand open = ParsedCommand::parse(QStringLiteral("ARCHIVE OPEN \"%1\"").arg(path));
        const Reply r = archiveGroup(open, nullptr);
        if (r.error)
            return r;
    }
    const codec::ViaArchive &a = *st.opened;
    // The items to import: those listed, or all; a listed item must exist.
    const QStringList listed = c.args.mid(1);
    QList<int> chosen;
    QStringList words;
    for (const codec::ViaFile &f : a.files)
        words << fileWord(a, f);
    for (const QString &w : listed) {
        const QString item = unquote(w);
        if (!words.contains(item))
            return fail(QStringLiteral("%1 not found in archive!").arg(item));
    }
    for (int i = 0; i < a.files.size(); ++i)
        if (listed.isEmpty() || listed.contains(words[i]) || listed.contains(u'"' + words[i] + u'"'))
            chosen << i;
    chosen = codec::viaImportOrder(a, chosen); // what a file references is stored first
    Interpreter *in = &m_in;
    // What an import stores of a file is the same for this import and for
    // `obc-db import-via` (codec/ViaImport.h, ST§8.2). NP§5.3 rule 4: the record
    // of this import on top of every VERSION.
    codec::ViaImportRecord record;
    record.application = "obc_editor";
    record.version = OBC_VERSION;
    record.archivePath = path.toUtf8();
    record.user = quint32(store->userId());
    record.time = quint32(QDateTime::currentSecsSinceEpoch());
    return later([store, in, a, chosen, words, record](std::function<void(Reply)> done) {
        auto failures = std::make_shared<QStringList>();
        auto loop = std::make_shared<Steps>();
        loop->count = int(chosen.size());
        loop->step = [store, in, a, chosen, words, record, failures](int k, std::function<void()> next) {
            const int i = chosen[k];
            const codec::ViaFile &f = a.files[i];
            emit in->broadcast(QStringLiteral("MESSAGE Importing %1/%2 %3").arg(k + 1).arg(chosen.size()).arg(words[i]));
            emit in->broadcast(QStringLiteral("MESSAGE_END "));
            auto failed = [failures, next, w = words[i]](const QString &why) {
                failures->append(w + QStringLiteral(" (") + why + u')');
                next();
            };
            const codec::ViaImportFile pf = codec::viaImportFile(f, record);
            if (pf.links.isEmpty())
                return failed(QStringLiteral("no folder link"));
            // Rule 7: plain names, folders inside the archived structure — for
            // every folder the archive links the file into (AR§5.3).
            struct Dest {
                QString folderPath; // "/a/b", "/" for the root project (base fonts)
                QList<ArchivedFolder> chain;
                QString name;
            };
            auto dests = std::make_shared<QList<Dest>>();
            for (const codec::ViaImportLink &l : pf.links) {
                QString err;
                Dest d;
                d.folderPath = u'/' + archivedFolderPath(a, l.folder, pf.type, &err, &d.chain);
                if (!err.isEmpty())
                    return failed(err);
                if (!plainName(l.name))
                    return failed(QStringLiteral("unsafe name"));
                d.name = QString::fromUtf8(l.name);
                dests->append(d);
            }
            codec::AssetItem item = pf.toItem();
            item.owner = quint16(codec::viaImportOwner(
                a, pf.owner, store->userId(), [store](const QByteArray &nick) { return store->userIdOf(QString::fromUtf8(nick)); },
                [store](int id) { return store->hasUser(id); }));
            const QString folderPath = dests->first().folderPath;
            // The further folder links, one after the other; `from` 0 also makes
            // sure of the first folder (a replaced file may lie elsewhere). A link
            // that cannot be made is reported, the file stays imported.
            auto linkAll = [store, dests, failures, next, w = words[i]](const codec::AssetItem &item, int from) {
                auto links = std::make_shared<Steps>();
                links->count = int(dests->size()) - from;
                links->step = [store, dests, failures, w, item, from](int n, std::function<void()> nextLink) {
                    const Dest d = dests->at(from + n);
                    auto refused = [failures, w, d, nextLink](const QString &why) {
                        failures->append(w + QStringLiteral(" (link into ") + d.folderPath + QStringLiteral(": ") + why + u')');
                        nextLink();
                    };
                    store->ensureArchivedFolders(d.chain, [store, item, d, refused, nextLink](const QString &e) {
                        if (!e.isEmpty())
                            return refused(e);
                        // The first link's name may have been changed (a base font's name clash).
                        store->linkInto(item.id, item.type, d.folderPath, d.name, [refused, nextLink](const QString &e2) {
                            if (!e2.isEmpty())
                                return refused(e2);
                            nextLink();
                        });
                    });
                };
                links->done = next;
                links->run();
            };
            // Rule 3: missing folders from the folder records; rule 2: writable.
            store->ensureArchivedFolders(dests->first().chain, [store, item, folderPath, failed, next, linkAll](const QString &e) {
                if (!e.isEmpty())
                    return failed(e);
                store->isWritable(folderPath, [store, item, folderPath, failed, next, linkAll](bool writable) {
                    if (!writable)
                        return failed(QStringLiteral("folder not writable"));
                    // Rule 1: re-check the destination right before writing.
                    const QString filePath = (folderPath == QLatin1String("/") ? QString() : folderPath) + u'/' + QString::fromUtf8(item.name);
                    store->findFile(filePath, item.type,
                                    [store, item, folderPath, failed, next, linkAll](std::optional<codec::AssetId> byPath) mutable {
                        const bool baseFont = (item.type & 0x7FFF) == 148;
                        if (byPath && *byPath != item.id) {
                            // Fonts use a base font by id and a hub may hold several of one
                            // name (ST§8.2): another id is another base font, stored beside it.
                            if (!baseFont)
                                return failed(QStringLiteral("another file of that name exists"));
                            item.name = codec::baseFontClashName(item.name, item.id);
                        }
                        store->info(item.id, [store, item, folderPath, failed, next, linkAll, baseFont](std::optional<AssetInfo> existing) {
                            if (!existing) {
                                store->restore(folderPath, item, false, [item, failed, linkAll](const QString &e2) {
                                    if (!e2.isEmpty())
                                        return failed(e2);
                                    linkAll(item, 1);
                                });
                                return;
                            }
                            // The same base font is stored already: left as it is, as Viz
                            // Artist's import leaves a file that exists under the same id
                            // (ST§8.2). The dialog cannot ask about it: it knows names, and a
                            // base font's name does not tell which one it is.
                            if (baseFont)
                                return next();
                            store->lockingUser(item.id, [store, item, folderPath, failed, linkAll](int user, const QString &) {
                                if (user && user != store->userId())
                                    return failed(QStringLiteral("locked by another session"));
                                const bool ownLock = user != 0;
                                store->lock(item.id, [store, item, folderPath, failed, linkAll, ownLock](const QString &e3) {
                                    if (!e3.isEmpty())
                                        return failed(e3);
                                    store->restore(folderPath, item, true, [store, item, failed, linkAll, ownLock](const QString &e4) {
                                        auto finish = [e4, item, failed, linkAll] {
                                            if (!e4.isEmpty())
                                                return failed(e4);
                                            linkAll(item, 0);
                                        };
                                        if (ownLock)
                                            return finish();
                                        store->unlock(item.id, [finish](const QString &) { finish(); });
                                    });
                                });
                            });
                        });
                    });
                });
            });
        };
        loop->done = [failures, done] {
            if (failures->isEmpty())
                return done(ok());
            done(fail(QStringLiteral("%1 item(s) failed: %2").arg(failures->size()).arg(failures->join(QStringLiteral(", ")))));
        };
        loop->run();
    });
}

std::optional<codec::AssetItem> importImageItem(Runtime &rt, const QImage &image, const QString &name)
{
    return imageItem(rt.templates().image(), image, name);
}

// --- NC§22 ---------------------------------------------------------------------------

bool isFontFile(const QString &file)
{
    // TrueType / OpenType (also collections) and Type 1 binaries; FreeType reads them at import.
    static const QStringList suffixes{QStringLiteral("ttf"), QStringLiteral("otf"), QStringLiteral("ttc"), QStringLiteral("pfb")};
    return suffixes.contains(QFileInfo(file).suffix().toLower());
}

Reply Commands::importGroup(ParsedCommand &c, Interpreter::Outcome *)
{
    const QString root = c.steps.value(0);
    const QString &v = c.verb;
    AssetStore *store = m_in.assetStore();
    auto suggested = [](const QString &file) { return QFileInfo(file).completeBaseName(); };
    auto imageReadable = [](const QString &file) { return !QImageReader::imageFormat(file).isEmpty(); };

    if (v == QLatin1String("GET_IMPORTABLE_FILES")) {
        // FI-01: one group per importable file of the directory (not recursive).
        const QString dir = localPath(c.args.value(0));
        const QString type = c.args.value(1, QStringLiteral("ALL"));
        QStringList groups;
        const QFileInfoList files = QDir(dir).entryInfoList(QDir::Files, QDir::Name);
        for (const QFileInfo &fi : files) {
            QString kind;
            if (fi.suffix().compare(QLatin1String("via"), Qt::CaseInsensitive) == 0)
                kind = QStringLiteral("ARCHIVE");
            else if (fi.suffix().compare(QLatin1String("obj"), Qt::CaseInsensitive) == 0)
                kind = QStringLiteral("GEOM"); // the OBJ importer (R2i)
            else if (fi.suffix().compare(QLatin1String("fbx"), Qt::CaseInsensitive) == 0)
                kind = QStringLiteral("SCENE"); // FX§1.1: by the extension, the file is not opened
            else if (isFontFile(fi.fileName()))
                kind = QStringLiteral("FONT"); // FONT IMPORT (AD§5.3): by the extension
            else if (imageReadable(fi.absoluteFilePath()))
                kind = QStringLiteral("IMAGE");
            if (kind.isEmpty() || (type != QLatin1String("ALL") && type != kind))
                continue;
            groups << QStringLiteral("{%1 \"%2\" \"%3\" %4}").arg(kind, fi.completeBaseName(), fi.fileName())
                          .arg(fi.lastModified().toSecsSinceEpoch());
        }
        return ok(groups.join(u' '));
    }
    if (v == QLatin1String("IS_IMPORTABLE")) {
        // FI-05.
        const QString file = localPath(c.args.value(0));
        if ((root == QLatin1String("MAIN") || root == QLatin1String("SCENE")) && QFileInfo(file).suffix().compare(QLatin1String("fbx"), Qt::CaseInsensitive) == 0) {
            // FX§1.1: for a scene file the full path as sent, without the extension.
            const QString sent = unquote(c.args.value(0));
            return ok(QStringLiteral("SCENE \"%1\"").arg(sent.left(sent.lastIndexOf(u'.'))));
        }
        if ((root == QLatin1String("MAIN") || root == QLatin1String("IMAGE")) && imageReadable(file))
            return ok(QStringLiteral("IMAGE \"%1\"").arg(suggested(file)));
        if ((root == QLatin1String("MAIN") || root == QLatin1String("GEOM")) && QFileInfo(file).suffix().compare(QLatin1String("obj"), Qt::CaseInsensitive) == 0)
            return ok(QStringLiteral("GEOM \"%1\"").arg(suggested(file)));
        if ((root == QLatin1String("MAIN") || root == QLatin1String("FONT")) && isFontFile(file))
            return ok(QStringLiteral("FONT \"%1\"").arg(suggested(file)));
        return ok();
    }
    if (v == QLatin1String("IMPORT_GET_NAME"))
        return ok(suggested(localPath(c.args.value(0))));
    if (v == QLatin1String("CANCEL_IMPORT") && root == QLatin1String("SCENE"))
        return ok(); // FX§1.2: no import runs while a command is read
    if (v == QLatin1String("FILE_EXISTS"))
        return ok(QFileInfo::exists(localPath(c.args.value(0))) ? QStringLiteral("1") : QStringLiteral("0"));
    if (v == QLatin1String("EXIST") || v == QLatin1String("FOLDER_EXIST")) {
        // FI-02: from the hub.
        if (!store || !store->isOnline())
            return ok(QStringLiteral("0"));
        QString p = unquote(c.args.value(0));
        if (v == QLatin1String("EXIST")) {
            const QString pool = p.section(u'*', 0, 0);
            p = p.section(u'*', 1);
            if (!p.startsWith(u'/'))
                p.prepend(u'/');
            return later([store, p, pool](std::function<void(Reply)> done) {
                // BASE_FONT, FONT_FACE, FONT_FILE, MATERIAL_DEFINITION: the store knows the id.
                store->typeIdOf(pool, [store, p, done](int type) {
                    store->findFile(p, type, [done](std::optional<codec::AssetId> id) { done(ok(id ? QStringLiteral("1") : QStringLiteral("0"))); });
                });
            });
        }
        if (!p.startsWith(u'/'))
            p.prepend(u'/');
        return later([store, p](std::function<void(Reply)> done) {
            store->folderExists(p, [done](bool e) { done(ok(e ? QStringLiteral("1") : QStringLiteral("0"))); });
        });
    }
    if (v == QLatin1String("EXPORT") && root == QLatin1String("IMAGE"))
        return imageExport(c); // IX§2: IMAGE EXPORT …, IMAGE*<path> EXPORT …
    if (v == QLatin1String("OBC_IMPORT") && root == QLatin1String("GEOM")) {
        // OBC extension (fbx-import.md "OBC extensions"): GEOM OBC_IMPORT "<dest>" <name> "<file>" [TEXTURES <0|1>].
        // Without TEXTURES 1 it is GEOM IMPORT.
        bool textures = false;
        for (qsizetype i = 3; i + 1 < c.args.size(); i += 2) {
            if (c.args[i].compare(QLatin1String("TEXTURES"), Qt::CaseInsensitive) != 0)
                return fail(why::arguments());
            textures = c.args[i + 1] == QLatin1String("1") || c.args[i + 1].compare(QLatin1String("ON"), Qt::CaseInsensitive) == 0;
        }
        if (c.args.size() > 3 && (c.args.size() - 3) % 2 != 0)
            return fail(why::arguments());
        return geometryImport(c, localPath(c.args.value(2)), textures);
    }
    if (v == QLatin1String("IMPORT")) {
        if (root == QLatin1String("GEOM"))
            return geometryImport(c, localPath(c.args.value(2))); // R2i (AD§3.3)
        if (root == QLatin1String("SCENE")) {
            // FX§1.3: SCENE IMPORT "<folder>" <name> "<file>" = a task import with the default options.
            if (c.args.size() < 3)
                return fail(why::arguments());
            FbxImportTask t;
            t.file = localPath(c.args.value(2));
            t.wireFile = unquote(c.args.value(2));
            t.location = unquote(c.args.value(0));
            t.name = unquote(c.args.value(1));
            if (QFileInfo(t.file).suffix().compare(QLatin1String("fbx"), Qt::CaseInsensitive) != 0) {
                broadcast(QStringLiteral("MESSAGE Loading: ") + t.wireFile);
                return ok();
            }
            return fbxImport(t, t.wireFile, true);
        }
        if (root == QLatin1String("FONT"))
            return fontImport(c); // FI-04: classic font (AD§5.3, §5.4)
        if (root != QLatin1String("IMAGE"))
            return fail(QStringLiteral("import of %1 is not available in OBC native backend").arg(root)); // FI-04 D
        // FI-03: IMAGE IMPORT "/<dest>" <name> "<file>" <compression>.
        if (c.args.size() < 3)
            return fail(why::arguments());
        if (!store || !store->isOnline())
            return fail(QStringLiteral("not logged in to the asset server"));
        QString dest = unquote(c.args.value(0));
        if (!dest.startsWith(u'/'))
            dest.prepend(u'/');
        while (dest.size() > 1 && dest.endsWith(u'/'))
            dest.chop(1);
        const QString name = unquote(c.args.value(1));
        const QString file = localPath(c.args.value(2));
        const QString compression = c.args.value(3, QStringLiteral("NONE"));
        if (!plainName(name.toUtf8()) || name.contains(u' '))
            return fail(why::invalidParameter());
        QImageReader reader(file);
        reader.setAutoTransform(true);
        const QImage image = reader.read();
        if (image.isNull())
            return fail(QStringLiteral("could not read image %1: %2").arg(file, reader.errorString()));
        auto item = imageItem(m_rt.templates().image(), image, name);
        if (!item)
            return fail(why::internal());
        if (compression != QLatin1String("NONE")) {
            // DXT words store the picture uncompressed (FI-03) and say so.
            broadcast(QStringLiteral("MESSAGE Stored uncompressed: %1 compression is not available in OBC").arg(compression));
            broadcast(QStringLiteral("MESSAGE_END "));
        }
        const QString reply = QStringLiteral("IMAGE*") + (dest.mid(1).isEmpty() ? QString() : dest.mid(1) + u'/') + name;
        const codec::AssetItem it = *item;
        return later([store, dest, name, it, reply](std::function<void(Reply)> done) {
            store->findFile(dest + u'/' + name, 49, [store, dest, name, it, reply, done](std::optional<codec::AssetId> existing) {
                if (existing) {
                    // The editor's dialog asked before (E§6.4): replace the content.
                    store->overwrite(*existing, it, [reply, done](const QString &e) { done(e.isEmpty() ? ok(reply) : fail(e)); });
                    return;
                }
                store->create(dest, name, it, {}, [reply, done](codec::AssetId, QString e) { done(e.isEmpty() ? ok(reply) : fail(e)); });
            });
        });
    }
    return fail(why::invalidCommand(v));
}

// --- image export (specs/protocol/image-export.md, cited IX§n) -------------------------

namespace {

struct ExportToken {
    QString value;
    bool quoted = false;
};

// fmt::arguments, keeping whether a token was quoted (IX§2.3: the file name must be).
QList<ExportToken> exportTokens(const QString &args)
{
    QList<ExportToken> out;
    qsizetype i = 0;
    const qsizetype n = args.size();
    while (i < n) {
        while (i < n && args[i].isSpace())
            ++i;
        if (i >= n)
            break;
        if (args[i] == u'"') {
            QString v;
            ++i;
            while (i < n && args[i] != u'"') {
                if (args[i] == u'\\' && i + 1 < n && args[i + 1] == u'"') {
                    v += u'"';
                    i += 2;
                    continue;
                }
                v += args[i++];
            }
            ++i; // closing quote
            out.append({v, true});
        } else {
            const qsizetype s = i;
            while (i < n && !args[i].isSpace())
                ++i;
            out.append({args.mid(s, i - s), false});
        }
    }
    return out;
}

// The stored picture of an image item (`Data`, AD§2.1: uncompressed also for DXT imports).
std::optional<codec::ImagePicture> storedPicture(const codec::AssetItem &item)
{
    const auto a = codec::ImageAsset::decodeUnits([&item](const QByteArray &name) -> QByteArray {
        const codec::AssetUnit *u = item.unit(name);
        return u ? u->decoded().raw : QByteArray();
    });
    if (!a || !a->picture.isValid())
        return std::nullopt;
    return a->picture;
}

// IX§2.4, §2.5: encode, then write `<filename>.<format>`; every failure is the
// same reply, quoting the file name as sent, and leaves no partial file.
Reply writeExport(const codec::ImagePicture &picture, const QString &filename, const QString &format, bool extraTokens)
{
    namespace ix = render::imgexport;
    const Reply cannot = fail(QStringLiteral("export failed: cannot write file ") + filename);
    const auto encoder = ix::formatOf(format);
    if (extraTokens || !encoder)
        return cannot;
    // A file name, not a directory: an empty last component is refused (IX§2.3).
    if (filename.isEmpty() || filename.endsWith(u'/') || filename.endsWith(u'\\'))
        return cannot;
    const auto bytes = ix::encode(ix::fromPicture(picture), *encoder);
    if (!bytes)
        return cannot;
    const QString path = localPath(ix::fileName(filename, format));
    if (QFileInfo(path).isDir())
        return cannot;
    // An existing file is replaced without asking; directories are not created.
    QSaveFile file(path);
    file.setDirectWriteFallback(true);
    if (!file.open(QIODevice::WriteOnly))
        return cannot;
    if (file.write(*bytes) != bytes->size()) {
        file.cancelWriting();
        return cannot;
    }
    if (!file.commit())
        return cannot;
    return ok();
}

} // namespace

Reply Commands::imageExport(ParsedCommand &c)
{
    // Pool form `IMAGE EXPORT <location> "<filename>" <format>`; object form
    // `IMAGE*<path> EXPORT "<filename>" <format>` (IX§2.1). `filename` is an
    // ArgList: everything up to the last token, which is the format (IX§2.3).
    const bool object = c.steps.size() > 1;
    const QList<ExportToken> t = exportTokens(c.raw);
    const int first = object ? 0 : 1;
    if (t.size() < first + 2 || !t[first].quoted)
        return fail(why::arguments());
    const QString filename = t[first].value;
    const QString format = t.last().value;
    const bool extraTokens = t.size() > first + 2;

    // IX§2.2: pool path, "/folder/name", bare path, <uuid>, IMAGE*<uuid>.
    const QString sent = object ? c.location : t[0].value;
    QString where = object ? c.steps.mid(1).join(u'*') : sent;
    if (!object && where.startsWith(QLatin1String("IMAGE*")))
        where = where.mid(6);
    const Reply missing = fail(QStringLiteral("Image <%1> does not exist in Imagepool").arg(sent));
    std::optional<codec::AssetId> direct;
    if (where.startsWith(u'<')) {
        bool okId = false;
        const codec::AssetId id = codec::AssetId::parse(where, &okId);
        if (!okId || id.isNull())
            return missing;
        direct = id;
    } else if (where.isEmpty()) {
        return missing;
    } else if (!where.startsWith(u'/')) {
        where.prepend(u'/');
    }

    Interpreter *in = &m_in;
    ClientContext *client = &m_client;
    AssetStore *store = m_in.assetStore();
    return later([=](std::function<void(Reply)> done) {
        auto withId = [=](std::optional<codec::AssetId> id) {
            if (!id)
                return done(missing);
            auto exportNow = [=](const codec::ImagePicture &picture) { done(writeExport(picture, filename, format, extraTokens)); };
            if (const std::optional<codec::AssetItem> item = in->runtime().assets.value(*id).item) {
                // Already in the image pool: no `Loading` line.
                const auto picture = storedPicture(*item);
                if (!picture)
                    return done(missing);
                return exportNow(*picture);
            }
            if (!store)
                return done(missing);
            store->fetchClosure(*id, [=](QList<codec::AssetItem> items, QString) {
                // Not an image (a scene, a folder's id, nothing): not in the image pool.
                const codec::AssetItem *root = nullptr;
                for (const codec::AssetItem &it : items)
                    if (it.id == *id)
                        root = &it;
                const auto picture = root ? storedPicture(*root) : std::nullopt;
                if (!picture)
                    return done(missing);
                // Loaded on demand; it stays in the pool (IX§2.2).
                for (const codec::AssetItem &it : items)
                    cacheItem(in->runtime(), it);
                Commands(*in, *client).loadingInformation(*id, "IMAGE");
                exportNow(*picture);
            });
        };
        if (direct)
            return withId(direct);
        if (!store)
            return done(missing);
        store->findFile(where, 49, withId);
    });
}

} // namespace obc::native
