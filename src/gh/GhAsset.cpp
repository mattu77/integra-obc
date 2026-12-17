#include "GhAsset.h"

#include "codec/VdbFile.h"

#include <QDateTime>
#include <QTimer>

#include <memory>

#include <atomic>

#ifndef OBC_VERSION
#define OBC_VERSION "0"
#endif

namespace obc::gh {

namespace {

// The XML of a VERSION unit written by engine 5.3 (V§5.5); used only when
// the item to store has no VERSION unit of its own.
const QByteArray kDefaultVersionXml =
    "<version><dbi><ver>8.3.3.60002</ver></dbi><app><name>viz</name><ver>5.3.0.60024</ver></app>"
    "<sys><name>Windows 10.0</name><ver>10.0.0.19045</ver></sys></version>";

constexpr quint32 kActionCreated = 0x10000300; // V§5.5
constexpr quint32 kActionSaved = 0x00000200;

const char kVizVersion[] = "5.3.0.60024"; // the engine version OBC's format code was verified against
std::atomic<bool> g_saveAsViz{false};

// The XML with its <app> element naming the writer (V§5.6); XML without one is kept.
QByteArray withWriterApp(QByteArray xml)
{
    const QByteArray app = g_saveAsViz.load() ? QByteArray("<app><name>viz</name><ver>") + kVizVersion + "</ver></app>"
                                              : QByteArrayLiteral("<app><name>obc</name><ver>" OBC_VERSION "</ver></app>");
    const qsizetype a = xml.indexOf("<app>"), b = xml.indexOf("</app>", a);
    if (a >= 0 && b > a)
        xml.replace(a, b + 6 - a, app);
    return xml;
}

QString between(const QByteArray &s, const char *open, const char *close)
{
    const qsizetype a = s.indexOf(open);
    if (a < 0)
        return {};
    const qsizetype from = a + qsizetype(qstrlen(open)), b = s.indexOf(close, from);
    return b < 0 ? QString() : QString::fromUtf8(s.mid(from, b - from)).trimmed();
}

} // namespace

codec::AssetId toAssetId(const GhUuid &id)
{
    return codec::AssetId::fromWire(id.wire());
}

GhUuid toGhUuid(const codec::AssetId &id)
{
    return GhUuid::fromWire(id.wire());
}

codec::AssetItem assetItemFromContent(const GhFileContent &c, const GhObjectInfo *info, quint64 checksum)
{
    codec::AssetItem it;
    it.id = toAssetId(c.id);
    if (info) {
        it.name = hubBytes(info->name);
        it.type = quint16(info->type);
        it.owner = quint16(info->owner);
        it.rights = quint32(info->access);
        it.created = info->created;
        it.modified = info->modified;
        it.path = info->path.mid(1);
    }
    QByteArray cs(8, '\0');
    for (int i = 0; i < 8; ++i)
        cs[i] = char((checksum >> (8 * i)) & 0xff);
    it.checksum = cs;
    for (const GhUuid &r : c.references)
        it.references.append({toAssetId(r), QByteArray(8, '\0'), 0});
    for (const GhUnit &u : c.units) {
        codec::AssetUnit au;
        au.index = quint16(u.index);
        au.attributes = u.attributes;
        au.bytes = u.bytes;
        au.framed = u.framed;
        it.units.append(au);
    }
    return it;
}

GhFileWrite fileWriteFromItem(const codec::AssetItem &item)
{
    GhFileWrite w;
    QList<codec::AssetUnit> units = item.units;
    std::stable_sort(units.begin(), units.end(), [](const auto &a, const auto &b) { return a.index < b.index; });
    for (const codec::AssetUnit &au : units) {
        GhUnit u;
        u.index = au.index;
        u.attributes = au.attributes;
        u.bytes = au.bytes;
        u.framed = au.framed;
        w.units.append(u);
    }
    for (const codec::AssetItem::Reference &r : item.references)
        w.references.append(toGhUuid(r.id));
    return w;
}

QByteArray vdbFromContent(const GhFileContent &c, const GhObjectInfo &info)
{
    using namespace codec;
    VdbFile v;
    v.header() = QByteArray(VdbHeader::Size, '\0');
    v.setId(toAssetId(c.id));
    v.setName(hubBytes(info.name));
    v.setHeaderU32(VdbHeader::Created, info.created);
    v.setHeaderU16(VdbHeader::Rights, quint16(info.access));
    v.setHeaderU16(VdbHeader::Owner, quint16(info.owner));
    v.setHeaderU16(VdbHeader::Type, quint16(info.type));
    v.setHeaderU32(VdbHeader::Modified, info.modified);
    v.setHeaderU16(VdbHeader::One, 1);
    v.setHeaderU32(VdbHeader::Time18C, info.modified);
    for (const GhUnit &u : c.units) {
        VdbUnit vu;
        vu.index = quint16(u.index);
        for (int k = 0; k < u.attributes.size(); ++k)
            vu.attributes.append({quint16(k), u.attributes[k]});
        vu.bytes = u.bytes;
        vu.framed = u.framed;
        vu.inDirectory = true;
        v.units().append(vu);
    }
    for (const GhFolderLink &l : c.links.folders)
        v.links()[VdbFile::FolderLinks].append(toAssetId(l.folder));
    for (const GhUuid &r : c.links.referencedBy)
        v.links()[VdbFile::ReferencedBy].append(toAssetId(r));
    for (const GhUuid &r : c.references)
        v.links()[VdbFile::References].append(toAssetId(r));
    return v.write();
}

QByteArray versionWriterText()
{
    return g_saveAsViz.load() ? QByteArray("app=viz;ver=") + kVizVersion : QByteArrayLiteral("app=obc;ver=" OBC_VERSION);
}

void setSaveAsViz(bool on)
{
    g_saveAsViz.store(on);
}

bool saveAsViz()
{
    return g_saveAsViz.load();
}

QString SavedBy::displayName() const
{
    QString name = app;
    if (isObc())
        name = QStringLiteral("Integra OBC");
    else if (app.startsWith(QLatin1String("viz"), Qt::CaseInsensitive))
        name = app.compare(QLatin1String("viz"), Qt::CaseInsensitive) == 0 ? QStringLiteral("Viz") : QStringLiteral("Viz (%1)").arg(app);
    return version.isEmpty() ? name : name + u' ' + version;
}

SavedBy savedBy(const QByteArray &versionUnit)
{
    SavedBy by;
    const auto parsed = codec::VersionUnit::parse(versionUnit);
    if (!parsed)
        return by;
    // The newest note that is not the record of an archive import: an import
    // ("app=viz_gui_archive …;ver=…;archive=<file>", OBC's "app=obc-db;…;archive=…")
    // stores what another program wrote, it is not the writer of the content.
    const codec::VersionUnit::Note *writer = nullptr;
    for (const codec::VersionUnit::Note &n : parsed->notes) {
        if (!n.text.contains(";archive=")) {
            writer = &n;
            break;
        }
    }
    if (!writer && !parsed->notes.isEmpty())
        writer = &parsed->notes.first();
    if (writer) {
        // "app=viz;ver=5.3.0.60024"
        for (const QByteArray &part : writer->text.split(';')) {
            const QByteArray t = part.trimmed();
            if (t.startsWith("app="))
                by.app = QString::fromUtf8(t.mid(4)).section(u' ', 0, 0).trimmed();
            else if (t.startsWith("ver="))
                by.version = QString::fromUtf8(t.mid(4)).trimmed();
        }
    }
    if (!by.known()) {
        const qsizetype a = parsed->xml.indexOf("<app>"), b = parsed->xml.indexOf("</app>", a);
        if (a >= 0 && b > a) {
            const QByteArray app = parsed->xml.mid(a, b - a);
            by.app = between(app, "<name>", "</name>");
            by.version = between(app, "<ver>", "</ver>");
        }
    }
    return by;
}

int compareVersions(const QString &a, const QString &b)
{
    const QStringList x = a.split(u'.'), y = b.split(u'.');
    for (qsizetype i = 0; i < std::max(x.size(), y.size()); ++i) {
        const qlonglong p = x.value(i).toLongLong(), q = y.value(i).toLongLong();
        if (p != q)
            return p < q ? -1 : 1;
    }
    return 0;
}

QString overwriteWarning(const SavedBy &by, const QString &ownVersion)
{
    if (!by.known())
        return {};
    if (!by.isObc())
        return QStringLiteral("It was last saved by %1. Integra OBC does not keep everything another application stores: "
                              "some data may be lost.").arg(by.displayName());
    if (compareVersions(by.version, ownVersion) > 0)
        return QStringLiteral("It was last saved by %1, which is newer than this version (%2): some data may be lost.")
            .arg(by.displayName(), ownVersion);
    return {};
}

QByteArray createVersionUnit(const QByteArray &templateVersion, quint32 time, int userId, const QByteArray &writer)
{
    const auto parsed = codec::VersionUnit::parse(templateVersion);
    const QByteArray xml = withWriterApp(parsed && !parsed->xml.isEmpty() ? parsed->xml : kDefaultVersionXml);
    codec::VersionUnit v = codec::VersionUnit::fresh(xml, time, quint32(userId), writer);
    v.revisions[0].action = kActionCreated;
    return v.serialize();
}

QByteArray prependSaveRecord(const QByteArray &stored, quint32 time, int userId, const QByteArray &writer)
{
    auto parsed = codec::VersionUnit::parse(stored);
    if (!parsed)
        return createVersionUnit({}, time, userId, writer);
    codec::VersionUnit v = *parsed;
    v.xml = withWriterApp(v.xml);
    codec::VersionUnit::Revision rev;
    rev.time = time;
    rev.userId = quint32(userId);
    rev.action = kActionSaved;
    v.revisions.prepend(rev);
    codec::VersionUnit::Note note;
    note.time = time;
    note.text = writer;
    v.notes.prepend(note);
    return v.serialize();
}

GhVersionUpdate saveVersionUpdate(quint32 time, int userId, const QByteArray &writer)
{
    return [time, userId, writer](const QByteArray &stored) { return prependSaveRecord(stored, time, userId, writer); };
}

// --- GhAssetStore -------------------------------------------------------------------

GhAssetStore::GhAssetStore(AssetServerClient *client, QObject *parent)
    : QObject(parent)
    , m_client(client)
{
}

void GhAssetStore::fetchInfo(GhFileContent content, Callback<Asset> cb)
{
    auto a = std::make_shared<Asset>();
    a->content = std::move(content);
    const GhUuid id = a->content.id;
    m_client->objectInfo(id, nullptr, [this, a, id, cb](const GhError &e, GhObjectInfo info) {
        if (e) {
            cb(e, {});
            return;
        }
        a->info = info;
        m_client->fileChecksum(id, nullptr, [this, a, cb](const GhError &e2, quint64 cs) {
            if (e2) {
                cb(e2, {});
                return;
            }
            a->checksum = cs;
            auto finish = [a, cb, cs] {
                a->item = assetItemFromContent(a->content, &a->info, cs);
                cb({}, *a);
            };
            // A file's path: its first folder link (GetPathName answers for folders).
            if (!a->info.path.isEmpty() || a->content.links.folders.isEmpty()) {
                finish();
                return;
            }
            const GhFolderLink link = a->content.links.folders.first();
            m_client->pathName(link.folder, nullptr, [a, link, finish](const GhError &e3, QString path) {
                if (!e3)
                    a->info.path = (path == QLatin1String("/") ? QString() : path) + u'/' + link.linkName;
                finish();
            });
        });
    });
}

void GhAssetStore::fetch(const GhUuid &id, QObject *ctx, Callback<Asset> cbIn, bool header)
{
    QPointer<QObject> p(ctx);
    const bool hasCtx = ctx != nullptr;
    auto cb = [p, hasCtx, cbIn](const GhError &e, const Asset &a) {
        if (!hasCtx || p)
            cbIn(e, a);
    };
    GhReadOptions opt;
    opt.links = true;
    opt.header = header;
    m_client->readFile(id, this, [this, cb](const GhError &e, GhFileContent c) {
        if (e) {
            cb(e, {});
            return;
        }
        fetchInfo(std::move(c), cb);
    }, opt);
}

void GhAssetStore::fetchClosure(const GhUuid &id, QObject *ctx, Callback<QList<Asset>> cbIn)
{
    QPointer<QObject> p(ctx);
    const bool hasCtx = ctx != nullptr;
    auto cb = [p, hasCtx, cbIn](const GhError &e, const QList<Asset> &a) {
        if (!hasCtx || p)
            cbIn(e, a);
    };
    m_client->readAssetClosure(id, this, [this, cb](const GhError &e, QList<GhFileContent> files) {
        if (e) {
            cb(e, {});
            return;
        }
        auto out = std::make_shared<QList<Asset>>();
        auto list = std::make_shared<QList<GhFileContent>>(std::move(files));
        auto step = std::make_shared<std::function<void(int)>>();
        std::weak_ptr<std::function<void(int)>> weak = step;
        *step = [this, out, list, cb, weak](int i) {
            if (i >= list->size()) {
                cb({}, *out);
                return;
            }
            auto self = weak.lock();
            fetchInfo((*list)[i], [out, cb, self, i](const GhError &e2, const Asset &a) {
                if (e2) {
                    cb(e2, {});
                    return;
                }
                out->append(a);
                (*self)(i + 1);
            });
        };
        (*step)(0);
    });
}

void GhAssetStore::store(const GhUuid &folder, const QString &name, const codec::AssetItem &itemIn, QObject *ctx,
                         Callback<GhUuid> cb, const QList<int> &keywords)
{
    codec::AssetItem item = itemIn;
    const quint32 now = quint32(QDateTime::currentSecsSinceEpoch());
    const codec::AssetUnit *tmpl = item.unit("VERSION");
    const QByteArray version = createVersionUnit(tmpl ? tmpl->bytes : QByteArray(), now, m_client->userId());
    if (codec::AssetUnit *vu = item.unit("VERSION")) {
        vu->bytes = version;
        vu->framed = false;
    }
    GhNewFile f;
    f.folder = folder;
    f.name = name;
    f.type = item.type;
    f.content = fileWriteFromItem(item);
    f.keywords = keywords;
    if (!tmpl) {
        // Every file carries a VERSION unit, last (V§5.2).
        GhUnit vu;
        vu.index = int(f.content.units.size());
        vu.attributes = {QByteArrayLiteral("VERSION")};
        while (vu.attributes.size() < qMax(2, f.content.maxAttributes()))
            vu.attributes.append(QByteArrayLiteral("-1"));
        vu.bytes = version;
        vu.framed = false;
        f.content.units.append(vu);
    }
    m_client->createFile(f, ctx, std::move(cb));
}

void GhAssetStore::overwrite(const GhUuid &file, const codec::AssetItem &item, QObject *ctx, Done cb)
{
    GhFileWrite w = fileWriteFromItem(item);
    bool hasVersion = false;
    for (const GhUnit &u : w.units)
        hasVersion = hasVersion || u.isVersion();
    if (!hasVersion) {
        GhUnit vu;
        vu.index = int(w.units.size());
        vu.attributes = {QByteArrayLiteral("VERSION")};
        while (vu.attributes.size() < qMax(2, w.maxAttributes()))
            vu.attributes.append(QByteArrayLiteral("-1"));
        vu.framed = false;
        w.units.append(vu);
    }
    const quint32 now = quint32(QDateTime::currentSecsSinceEpoch());
    m_client->overwriteFile(file, w, saveVersionUpdate(now, m_client->userId()), ctx, std::move(cb));
}

} // namespace obc::gh
