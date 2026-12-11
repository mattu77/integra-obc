// obcgh: command-line client for the asset server (manual and scripted tests).
//
//   OBC_GH_PASSWORD=… obcgh [options] <command> [args]
//
// Write commands refuse to touch anything outside --write-root: the files
// they write, lock, link or delete, the folders involved, and the files a
// stored asset references (the hub rewrites the referenced-by list of those).
#include "gh/AssetServerClient.h"
#include "gh/GhAsset.h"
#include "gh/GhRecords.h"

#include "codec/AssetData.h"
#include "codec/SceneData.h"
#include "codec/VdbFile.h"
#include "codec/ViaArchive.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QTextStream>
#include <QTimer>

#include <cstdio>

using namespace obc::gh;
namespace codec = obc::codec;

namespace {

QTextStream &out()
{
    static QTextStream s(stdout);
    return s;
}

QString fmtTime(quint32 t)
{
    return t ? QDateTime::fromSecsSinceEpoch(t).toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")) : QStringLiteral("-");
}

QString parentPath(const QString &p)
{
    const qsizetype i = p.lastIndexOf(u'/');
    return i <= 0 ? QStringLiteral("/") : p.left(i);
}

QString baseName(const QString &p)
{
    return p.mid(p.lastIndexOf(u'/') + 1);
}

// Edits applied to a codec item before put / overwrite.
struct ItemEdits {
    QString item;              // --item: index, name or uuid inside an archive
    QStringList renames;       // container OLD=NEW (scenes)
    QStringList moves;         // container NAME=x,y,z (scenes)
    QString picture;           // WxH:RRGGBBAA, a new uncompressed picture (images)
    QString materialColor;     // r,g,b[,a] in 0…1 (materials)
};

// Loads a .vdb blob or one item of a VIZ3ARCH archive and applies the edits
// with obccodec. The item keeps its references (list 2 order).
std::optional<codec::AssetItem> buildItem(const QString &path, const QString &name, const ItemEdits &ed, QString *error)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        *error = f.errorString();
        return std::nullopt;
    }
    const QByteArray data = f.readAll();
    QList<codec::AssetItem> items;
    QString e;
    if (codec::VdbFile::looksLikeBlob(data)) {
        if (auto v = codec::VdbFile::parse(data, &e))
            items.append(codec::itemFromVdb(*v));
    } else if (codec::ViaArchive::looksLikeArchive(data)) {
        if (auto a = codec::ViaArchive::parse(data, &e))
            items = codec::itemsFromArchive(*a);
    } else {
        e = QStringLiteral("neither a .vdb blob nor a VIZ3ARCH archive");
    }
    if (items.isEmpty()) {
        *error = e.isEmpty() ? QStringLiteral("no items") : e;
        return std::nullopt;
    }
    int idx = 0;
    if (!ed.item.isEmpty()) {
        bool num = false;
        idx = ed.item.toInt(&num);
        if (!num) {
            idx = -1;
            for (int i = 0; i < items.size(); ++i)
                if (QString::fromUtf8(items[i].name) == ed.item || items[i].id.toEngineString() == ed.item)
                    idx = i;
        }
        if (idx < 0 || idx >= items.size()) {
            *error = QStringLiteral("no item %1").arg(ed.item);
            return std::nullopt;
        }
    }
    codec::AssetItem item = items[idx];
    item.name = name.toUtf8();

    if (!ed.renames.isEmpty() || !ed.moves.isEmpty()) {
        const codec::AssetUnit *dataUnit = item.unit("Data");
        const codec::UnframeResult un = dataUnit ? dataUnit->decoded() : codec::UnframeResult{};
        auto doc = un.ok ? codec::SceneDocument::decode(un.raw, item.referenceIds(), &e) : std::nullopt;
        if (item.type != 48 || !doc) {
            *error = QStringLiteral("--rename / --move need a scene that decodes (%1)").arg(e);
            return std::nullopt;
        }
        for (const QString &r : ed.renames) {
            const QStringList p = r.split(u'=');
            codec::SceneContainer *c = p.size() == 2 ? doc->findContainer(p[0]) : nullptr;
            if (!c) {
                *error = QStringLiteral("--rename %1: no such container").arg(r);
                return std::nullopt;
            }
            c->setName(p[1]);
        }
        for (const QString &m : ed.moves) {
            const QStringList p = m.split(u'=');
            const QStringList xyz = p.value(1).split(u',');
            codec::SceneContainer *c = p.size() == 2 ? doc->findContainer(p[0]) : nullptr;
            if (!c || xyz.size() != 3) {
                *error = QStringLiteral("--move %1: no such container or bad x,y,z").arg(m);
                return std::nullopt;
            }
            c->setPosition({xyz[0].toFloat(), xyz[1].toFloat(), xyz[2].toFloat()});
        }
        const QByteArray stream = doc->encode();
        if (stream != un.raw)
            item.setUnitStream("Data", stream);
    }

    if (!ed.picture.isEmpty()) {
        static const QRegularExpression re(QStringLiteral("^(\\d+)x(\\d+):([0-9a-fA-F]{8})$"));
        const auto m = re.match(ed.picture);
        const int w = m.captured(1).toInt(), h = m.captured(2).toInt();
        if (item.type != 49 || !m.hasMatch() || w < 1 || h < 1 || w > 256 || h > 256) {
            *error = QStringLiteral("--picture needs an image and WxH:RRGGBBAA, at most 256×256");
            return std::nullopt;
        }
        const QByteArray rgba = QByteArray::fromHex(m.captured(3).toLatin1());
        codec::ImagePicture pic;
        pic.width = quint32(w);
        pic.height = quint32(h);
        pic.glFormat = codec::ImagePicture::GlRgba;
        // The colour, fading to black from left to right (rows bottom-up, AD§2.2).
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                for (int k = 0; k < 4; ++k)
                    pic.pixels.append(char(k == 3 ? quint8(rgba[3]) : quint8(quint8(rgba[k]) * (w - x) / w)));
        item.setUnitStream("Data", codec::ImageAsset::encodeData(item.name, pic));
        const QByteArray size = QStringLiteral("s=%1*%2").arg(w).arg(h).toLatin1();
        for (const char *unit : {"Data", "Original"})
            if (codec::AssetUnit *u = item.unit(unit); u && u->attributes.size() > 1)
                u->attributes[1] = size;
    }

    if (!ed.materialColor.isEmpty()) {
        const QStringList c = ed.materialColor.split(u',');
        const codec::AssetUnit *dataUnit = item.unit("Data");
        const codec::UnframeResult un = dataUnit ? dataUnit->decoded() : codec::UnframeResult{};
        auto mat = un.ok ? codec::MaterialAsset::decode(un.raw, &e) : std::nullopt;
        if (item.type != 47 || !mat || c.size() < 3) {
            *error = QStringLiteral("--material-color needs a material that decodes and r,g,b (%1)").arg(e);
            return std::nullopt;
        }
        const codec::Vec4 v{c[0].toFloat(), c[1].toFloat(), c[2].toFloat(), c.value(3, QStringLiteral("1")).toFloat()};
        mat->material.diffuse.value = v;
        mat->material.color.value = v;
        item.setUnitStream("Data", mat->encode());
    }
    return item;
}

QString unitFileName(const GhUnit &u)
{
    QString n = QString::fromLatin1(u.name());
    n.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9_.-]")), QStringLiteral("_"));
    return QStringLiteral("%1-%2.unit").arg(u.index, 2, 10, QLatin1Char('0')).arg(n);
}

bool writeFile(const QString &path, const QByteArray &bytes)
{
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
}

class Runner : public QObject
{
public:
    Runner(AssetServerClient *c, QStringList args, QString writeRoot)
        : m_c(c), m_store(c), m_args(std::move(args)), m_writeRoot(std::move(writeRoot))
    {
    }

    ItemEdits edits;
    QStringList refMaps;   // --ref OLD=NEW
    QStringList keywords;  // --keyword
    bool allLinks = false, references = false, dryRun = false, closure = false, units = false;
    int holdSeconds = 0;

    void run()
    {
        const QString cmd = m_args.value(0);
        const QStringList a = m_args.mid(1);
        if (cmd == QLatin1String("info"))
            return info();
        if (cmd == QLatin1String("ls"))
            return ls(a.value(0, QStringLiteral("/")));
        if (cmd == QLatin1String("tree"))
            return tree(a.value(0, QStringLiteral("/")), a.value(1, QStringLiteral("1")).toInt());
        if (cmd == QLatin1String("stat"))
            return withFile(a.value(0), [this](GhUuid, GhUuid file) { stat(file); });
        if (cmd == QLatin1String("thumb"))
            return withFile(a.value(0), [this, a](GhUuid, GhUuid file) { thumb(file, a.value(1), a.value(2, QStringLiteral("Icon"))); });
        if (cmd == QLatin1String("search"))
            return search(a.join(u' '));
        if (cmd == QLatin1String("hql"))
            return hql(a.join(u' '));
        if (cmd == QLatin1String("watch"))
            return watch(a.value(0, QStringLiteral("10")).toInt());
        if (cmd == QLatin1String("get"))
            return withFile(a.value(0), [this, a](GhUuid, GhUuid file) { get(file, a.value(1)); });
        if (cmd == QLatin1String("refs"))
            return withFile(a.value(0), [this](GhUuid, GhUuid file) { refs(file); });
        if (cmd == QLatin1String("types"))
            return types();
        if (cmd == QLatin1String("keywords"))
            return a.isEmpty() ? allKeywords() : withFile(a.value(0), [this](GhUuid, GhUuid file) { fileKeywords(file); });
        if (cmd == QLatin1String("locks"))
            return m_c->listOwnLocks(this, [this](const GhError &e, QList<GhUuid> l) {
                for (const GhUuid &id : l)
                    out() << "lock " << id.toEngineString() << Qt::endl;
                report(e, QStringLiteral("%1 own lock(s)").arg(l.size()));
            });
        // writes
        if (cmd == QLatin1String("mkdir") && allowed(a.value(0)))
            return mkdir(a.value(0));
        if (cmd == QLatin1String("rmdir") && allowed(a.value(0)))
            return rmdir(a.value(0));
        if (cmd == QLatin1String("rename-folder") && allowed(a.value(0)))
            return renameFolder(a.value(0), a.value(1));
        if (cmd == QLatin1String("dup") && allowed(a.value(0)))
            return withFile(a.value(0), [this, a](GhUuid folder, GhUuid file) {
                m_c->duplicateFile(folder, file, a.value(1), this, [this](const GhError &e, GhUuid id) {
                    report(e, QStringLiteral("duplicated as %1").arg(id.toEngineString()));
                });
            });
        if (cmd == QLatin1String("rename") && allowed(a.value(0)))
            return withFile(a.value(0), [this, a](GhUuid folder, GhUuid file) {
                m_c->renameFile(folder, file, a.value(1), this, [this](const GhError &e) { report(e, QStringLiteral("renamed")); });
            });
        if (cmd == QLatin1String("mv") && allowed(a.value(0)) && allowed(a.value(1), true))
            return withFile(a.value(0), [this, a](GhUuid folder, GhUuid file) {
                m_c->resolveFolderPath(a.value(1), this, [this, folder, file](const GhError &e, GhUuid dst) {
                    if (e)
                        return report(e, {});
                    m_c->moveFile(folder, file, dst, this, [this](const GhError &e2) { report(e2, QStringLiteral("moved")); });
                });
            });
        if (cmd == QLatin1String("rm") && allowed(a.value(0)))
            return withFile(a.value(0), [this](GhUuid folder, GhUuid file) { rm(folder, file); });
        if (cmd == QLatin1String("put") && allowed(a.value(0)))
            return put(a.value(0), a.value(1));
        if (cmd == QLatin1String("overwrite") && allowed(a.value(0))) {
            // The file of the source's type (a scene and a geometry may share a name).
            QString why;
            const auto src = buildItem(a.value(1), baseName(a.value(0)), edits, &why);
            if (!src) {
                out() << "error: " << a.value(1) << ": " << why << Qt::endl;
                return finish(1);
            }
            return withFile(a.value(0), [this, a](GhUuid, GhUuid file) { overwrite(file, a.value(1)); }, src->type);
        }
        if (cmd == QLatin1String("lock") && allowed(a.value(0)))
            return withFile(a.value(0), [this](GhUuid, GhUuid file) { lock(file); });
        if (cmd == QLatin1String("unlock") && allowed(a.value(0)))
            return withFile(a.value(0), [this](GhUuid, GhUuid file) {
                m_c->unlockFile(file, this, [this](const GhError &e) { report(e, QStringLiteral("unlocked")); });
            });
        if (cmd == QLatin1String("link") && allowed(a.value(0)) && allowed(a.value(1), true))
            return withFile(a.value(0), [this, a](GhUuid folder, GhUuid file) {
                const QString name = a.value(2, baseName(a.value(0)));
                m_c->resolveFolderPath(a.value(1), this, [this, file, folder, name](const GhError &e, GhUuid dst) {
                    if (e)
                        return report(e, {});
                    Q_UNUSED(folder);
                    m_c->linkFile(file, dst, name, this, [this](const GhError &e2) { report(e2, QStringLiteral("linked")); });
                });
            });
        if (cmd == QLatin1String("keyword-add") && allowed(a.value(0)))
            return withFile(a.value(0), [this, a](GhUuid, GhUuid file) {
                m_c->addFileKeyword(file, a.value(1), this, [this](const GhError &e, QPair<int, bool> k) {
                    report(e, QStringLiteral("keyword %1%2").arg(k.first).arg(k.second ? " (new)" : ""));
                });
            });
        if (cmd == QLatin1String("keyword-rm") && allowed(a.value(0)))
            return withFile(a.value(0), [this, a](GhUuid, GhUuid file) {
                m_c->keywordId(a.value(1), this, [this, file](const GhError &e, int id) {
                    if (e || id == 0)
                        return report(e ? e : GhError::refused(QStringLiteral("no such keyword")), {});
                    m_c->removeFileKeyword(file, id, this, [this](const GhError &e2) { report(e2, QStringLiteral("removed")); });
                });
            });
        if (cmd == QLatin1String("keyword-delete")) {
            // Hub-wide data: only test keywords (prefix "obc_"), and only with --write-root set.
            if (m_writeRoot.isEmpty() || !a.value(0).startsWith(QLatin1String("obc_"))) {
                out() << "refused: keyword-delete needs --write-root and a keyword starting with obc_" << Qt::endl;
                return finish(2);
            }
            return m_c->keywordId(a.value(0), this, [this](const GhError &e, int id) {
                if (e || id == 0)
                    return report(e ? e : GhError::refused(QStringLiteral("no such keyword")), {});
                m_c->deleteKeyword(id, this, [this, id](const GhError &e2) { report(e2, QStringLiteral("deleted keyword %1").arg(id)); });
            });
        }
        if ((cmd == QLatin1String("checkout") || cmd == QLatin1String("checkin")) && allowed(a.value(0)))
            return withFile(a.value(0), [this, cmd](GhUuid, GhUuid file) {
                auto done = [this, cmd](const GhError &e) { report(e, cmd + QStringLiteral(" done")); };
                if (cmd == QLatin1String("checkout"))
                    m_c->checkOut(file, this, done);
                else
                    m_c->checkIn(file, this, done);
            });
        if (!m_refused)
            out() << "unknown command: " << cmd << Qt::endl;
        finish(2);
    }

private:
    bool allowed(const QString &path, bool allowRoot = false)
    {
        // "--write-root /": the whole database (e.g. a scene referencing files everywhere).
        if (m_writeRoot == QLatin1String("/") && path.startsWith(u'/') && (allowRoot || path.size() > 1))
            return true;
        if (!m_writeRoot.isEmpty() && ((allowRoot && path == m_writeRoot) || path.startsWith(m_writeRoot + u'/')))
            return true;
        out() << "refused: write outside --write-root (" << (m_writeRoot.isEmpty() ? QStringLiteral("unset") : m_writeRoot)
              << "): " << path << Qt::endl;
        m_refused = true;
        return false;
    }

    void finish(int code)
    {
        out().flush();
        QTimer::singleShot(0, qApp, [code] { QCoreApplication::exit(code); });
    }

    void report(const GhError &e, const QString &okText)
    {
        if (e) {
            out() << "error: " << e.message() << Qt::endl;
            return finish(1);
        }
        out() << okText << Qt::endl;
        finish(0);
    }

    void info()
    {
        out() << "server version " << m_c->serverVersion() << ", session 0x" << QString::number(quint32(m_c->sessionId()), 16)
              << ", user " << m_c->userName() << " (" << m_c->userFullName() << ", group " << m_c->groupName() << ")"
              << ", root " << m_c->rootId().toEngineString() << ", receiver port " << m_c->receiverPort() << Qt::endl;
        for (const GhUser &u : m_c->users())
            out() << "  user " << u.id << ' ' << u.nickName << " (" << u.fullName << ")" << Qt::endl;
        static const int types[] = {47, 48, 49, 50, 51, 148, 319, 321};
        auto left = std::make_shared<int>(int(std::size(types)));
        for (int t : types)
            m_c->typeExists(t, this, [this, t, left](const GhError &, bool ex) {
                out() << "  type " << t << ' ' << objectTypeName(t) << (ex ? " exists" : " -") << Qt::endl;
                if (--*left == 0)
                    finish(0);
            });
    }

    void ls(const QString &path)
    {
        m_c->resolveFolderPath(path, this, [this, path](const GhError &e, GhUuid folder) {
            if (e)
                return report(e, {});
            m_c->listChildren(folder, this, [this, folder](const GhError &e2, QList<FolderRecord> kids) {
                if (e2)
                    return report(e2, {});
                for (const FolderRecord &k : kids)
                    out() << (k.kind == 2 ? "P " : "D ") << k.name << "  " << k.id.toEngineString()
                          << "  children=" << k.childCount << Qt::endl;
                m_c->listFiles(folder, this, [this](const GhError &e3, QList<FileRecord> files) {
                    if (e3)
                        return report(e3, {});
                    for (const FileRecord &f : files)
                        out() << "F " << f.name << "  type=" << f.type << " (" << objectTypeName(f.type) << ")  "
                              << f.id.toEngineString() << "  size=" << f.size << "  mod=" << fmtTime(f.modified)
                              << "  locked=" << f.locked << " links=" << f.links << " owner=" << f.owner << Qt::endl;
                    finish(0);
                });
            });
        });
    }

    void tree(const QString &path, int depth)
    {
        m_c->resolveFolderPath(path, this, [this, depth](const GhError &e, GhUuid folder) {
            if (e)
                return report(e, {});
            auto pending = std::make_shared<int>(0);
            walk(folder, 0, depth, pending);
        });
    }

    void walk(GhUuid id, int level, int depth, std::shared_ptr<int> pending)
    {
        ++*pending;
        m_c->listChildren(id, this, [this, level, depth, pending](const GhError &e, QList<FolderRecord> kids) {
            if (!e) {
                for (const FolderRecord &k : kids) {
                    out() << QString(level * 2, u' ') << (k.kind == 2 ? "[P] " : "[D] ") << k.name << Qt::endl;
                    if (level + 1 < depth && k.childCount > 0)
                        walk(k.id, level + 1, depth, pending);
                }
            }
            if (--*pending == 0)
                finish(0);
        });
    }

    // wantType != 0: of several files with the same link name (a scene and its
    // geometry, say), the one of that object type.
    void withFile(const QString &path, std::function<void(GhUuid folder, GhUuid file)> fn, int wantType = 0)
    {
        bool isId = false;
        const GhUuid id = GhUuid::parse(path, &isId);
        if (isId)
            return fn({}, id);
        const QString folderPath = parentPath(path);
        const QString name = baseName(path);
        m_c->resolveFolderPath(folderPath, this, [this, name, fn, wantType](const GhError &e, GhUuid folder) {
            if (e)
                return report(e, {});
            m_c->listFiles(folder, this, [this, folder, name, fn, wantType](const GhError &e2, QList<FileRecord> files) {
                if (e2)
                    return report(e2, {});
                for (const FileRecord &f : files)
                    if (f.name == name && (wantType == 0 || f.type == wantType))
                        return fn(folder, f.id);
                out() << "no such file: " << name << Qt::endl;
                finish(1);
            });
        });
    }

    void stat(GhUuid file)
    {
        m_c->objectInfo(file, this, [this](const GhError &e, GhObjectInfo i) {
            if (e)
                return report(e, {});
            out() << "name " << i.name << "\ntype " << i.type << " (" << objectTypeName(i.type) << ")\npath " << i.path
                  << "\nid " << i.id.toEngineString() << "\nowner " << m_c->userNick(i.owner) << "\nlocked by "
                  << m_c->userNick(i.lockedBy) << "\nchecked out by " << m_c->userNick(i.checkedOutBy) << "\naccess 0x"
                  << QString::number(i.access, 16) << "\ncreated " << fmtTime(i.created) << "\nmodified "
                  << fmtTime(i.modified) << Qt::endl;
            finish(0);
        });
    }

    void thumb(GhUuid file, const QString &outPath, const QString &unit)
    {
        m_c->setDiskCacheEnabled(false);
        m_c->thumbnail(file, 0, this, [this, outPath](const GhError &e, QByteArray img) {
            if (e)
                return report(e, {});
            if (img.isEmpty()) {
                out() << "no icon" << Qt::endl;
                return finish(1);
            }
            QFile f(outPath);
            if (!f.open(QIODevice::WriteOnly))
                return finish(1);
            f.write(img);
            out() << "wrote " << img.size() << " bytes to " << outPath << Qt::endl;
            finish(0);
        }, unit);
    }

    void search(const QString &text)
    {
        m_c->search(text, this, [this](const GhError &e, QList<SearchHit> hits) {
            if (e)
                return report(e, {});
            for (const SearchHit &h : hits)
                out() << h.name << "  type=" << h.type << "  " << h.id.toEngineString() << "  size=" << h.size
                      << "  units=" << h.units.size() << Qt::endl;
            out() << hits.size() << " hits" << Qt::endl;
            finish(0);
        });
    }

    void hql(const QString &stmt)
    {
        m_c->hql(stmt, this, [this](const GhError &e, HqlResult r) {
            if (e)
                return report(e, {});
            QStringList cols;
            for (const HqlColumn &c : r.header.columns)
                cols << c.name;
            out() << r.header.tableName << ": " << cols.join(QStringLiteral(" | ")) << Qt::endl;
            for (const auto &row : r.rows) {
                QStringList cells;
                for (int i = 0; i < row.size(); ++i)
                    cells << hqlCellValue(row[i], r.header.columns.value(i).type).toString();
                out() << cells.join(QStringLiteral(" | ")) << Qt::endl;
            }
            out() << r.rows.size() << " rows" << (r.empty ? " (empty)" : "") << Qt::endl;
            finish(0);
        });
    }

    void watch(int seconds)
    {
        connect(m_c, &AssetServerClient::folderChanged, this, [](const GhUuid &f, int w) {
            out() << "UpdateInFolder " << f.toEngineString() << ' ' << w << Qt::endl;
        });
        connect(m_c, &AssetServerClient::fileChanged, this, [](const GhUuid &f, int w) {
            out() << "UpdateInFile " << f.toEngineString() << ' ' << w << Qt::endl;
        });
        connect(m_c, &AssetServerClient::dbEvent, this, [](const GhUuid &a, const GhUuid &b, const GhUuid &c, int ev) {
            out() << "UpdateInDBEngine " << ev << ' ' << a.toEngineString() << ' ' << b.toEngineString() << ' '
                  << c.toEngineString() << Qt::endl;
        });
        connect(m_c, &AssetServerClient::userCollectionChanged, this,
                [](int u, int w) { out() << "UpdateInUserCollection " << u << ' ' << w << Qt::endl; });
        connect(m_c, &AssetServerClient::keywordCollectionChanged, this,
                [](int k, int w) { out() << "UpdateInKeywordCollection " << k << ' ' << w << Qt::endl; });
        connect(m_c, &AssetServerClient::pinged, this, [] { out() << "Ping" << Qt::endl; });
        QTimer::singleShot(seconds * 1000, this, [this] { finish(0); });
    }

    // --- whole files -------------------------------------------------------------------

    void get(GhUuid file, const QString &outPath)
    {
        if (outPath.isEmpty()) {
            out() << "get needs an output path" << Qt::endl;
            return finish(2);
        }
        if (closure) {
            m_store.fetchClosure(file, this, [this, outPath](const GhError &e, QList<GhAssetStore::Asset> list) {
                if (e)
                    return report(e, {});
                QDir().mkpath(outPath);
                bool ok = true;
                for (const GhAssetStore::Asset &a : list)
                    ok = saveAsset(a, outPath + u'/' + a.content.id.toHex().toUpper() + QStringLiteral(".vdb")) && ok;
                out() << list.size() << " file(s) written to " << outPath << Qt::endl;
                finish(ok ? 0 : 1);
            });
            return;
        }
        m_store.fetch(file, this, [this, outPath](const GhError &e, GhAssetStore::Asset a) {
            if (e)
                return report(e, {});
            if (units) {
                QDir().mkpath(outPath);
                for (const GhUnit &u : a.content.units)
                    writeFile(outPath + u'/' + unitFileName(u), u.bytes);
                writeFile(outPath + QStringLiteral("/header.bin"), a.content.header); // G§7.4
                out() << a.content.units.size() << " unit(s) and the " << a.content.header.size()
                      << "-byte file header written to " << outPath << Qt::endl;
                return finish(0);
            }
            finish(saveAsset(a, outPath) ? 0 : 1);
        }, units);
    }

    // Writes the blob and checks it with obccodec: it parses, the units are
    // the ones read, the scene / image / material model decodes.
    bool saveAsset(const GhAssetStore::Asset &a, const QString &path)
    {
        const QByteArray blob = vdbFromContent(a.content, a.info);
        if (!writeFile(path, blob)) {
            out() << "cannot write " << path << Qt::endl;
            return false;
        }
        QString e;
        const auto v = codec::VdbFile::parse(blob, &e);
        bool same = v && v->units().size() == a.content.units.size();
        for (int i = 0; same && i < a.content.units.size(); ++i)
            same = v->units()[i].bytes == a.content.units[i].bytes && v->units()[i].framed == a.content.units[i].framed;
        const codec::CheckValue cv = a.item.computeChecksum();
        const quint64 computed = quint64(cv.lo()) | quint64(cv.hi()) << 32;
        QString model;
        const codec::AssetUnit *data = a.item.unit("Data");
        const codec::UnframeResult un = data ? data->decoded() : codec::UnframeResult{};
        if (a.info.type == 48 && un.ok) {
            auto doc = codec::SceneDocument::decode(un.raw, a.item.referenceIds(), &e);
            model = !doc ? QStringLiteral("scene does not decode: %1").arg(e)
                         : doc->encode() == un.raw ? QStringLiteral("scene decode/encode identical")
                                                   : QStringLiteral("scene re-encodes differently");
        } else if (a.info.type == 49) {
            auto img = codec::ImageAsset::decodeUnits([&a](const QByteArray &n) {
                const codec::AssetUnit *u = a.item.unit(n);
                return u ? u->decoded().raw : QByteArray();
            }, &e);
            model = img ? QStringLiteral("image %1x%2").arg(img->picture.width).arg(img->picture.height)
                        : QStringLiteral("image does not decode: %1").arg(e);
        } else if (a.info.type == 47 && un.ok) {
            auto mat = codec::MaterialAsset::decode(un.raw, &e);
            model = !mat ? QStringLiteral("material does not decode: %1").arg(e)
                         : mat->encode() == un.raw ? QStringLiteral("material decode/encode identical")
                                                   : QStringLiteral("material re-encodes differently");
        }
        out() << a.info.path << "  " << objectTypeName(a.info.type) << "  " << a.content.units.size() << " units, "
              << a.content.byteCount() << " bytes, " << a.content.references.size() << " reference(s) -> " << path
              << (v ? "" : "  PARSE FAILED: ") << (v ? QString() : e) << (same ? "  units identical" : "  UNITS DIFFER")
              << "  checksum hub 0x" << QString::number(a.checksum, 16) << " computed 0x" << QString::number(computed, 16)
              << (model.isEmpty() ? QString() : QStringLiteral("  ") + model) << Qt::endl;
        return v && same;
    }

    void refs(GhUuid file)
    {
        m_c->fileLinks(file, this, [this, file](const GhError &e, GhFileLinks l) {
            if (e)
                return report(e, {});
            auto lines = std::make_shared<QStringList>();
            auto left = std::make_shared<int>(int(l.folders.size() + l.references.size() + l.referencedBy.size()) + 1);
            auto done = [this, lines, left] {
                if (--*left > 0)
                    return;
                for (const QString &t : *lines)
                    out() << t << Qt::endl;
                finish(0);
            };
            auto add = [this, lines, done](const QString &what, GhUuid id, const QString &) {
                filePaths(id, [lines, done, what, id](const GhError &e2, QStringList paths) {
                    lines->append(QStringLiteral("%1 %2 %3").arg(what, id.toEngineString(),
                                                                 e2 ? e2.message() : paths.join(QStringLiteral(" "))));
                    done();
                });
            };
            for (const GhFolderLink &f : l.folders) {
                m_c->pathName(f.folder, this, [lines, done, f](const GhError &, QString path) {
                    lines->append(QStringLiteral("folder %1 %2  link \"%3\"").arg(f.folder.toEngineString(), path, f.linkName));
                    done();
                });
            }
            for (int i = 0; i < l.references.size(); ++i)
                add(QStringLiteral("uses[%1]").arg(i), l.references[i], {});
            for (const GhUuid &r : l.referencedBy)
                add(QStringLiteral("used-by"), r, {});
            m_c->fileChecksum(file, this, [lines, done](const GhError &e2, quint64 cs) {
                lines->prepend(e2 ? QStringLiteral("checksum: %1").arg(e2.message())
                                  : QStringLiteral("checksum 0x%1").arg(cs, 16, 16, QLatin1Char('0')));
                done();
            });
        });
    }

    // Every path of a file: folder path + link name per folder link.
    void filePaths(GhUuid file, std::function<void(const GhError &, QStringList)> cb)
    {
        m_c->fileLinks(file, this, [this, cb](const GhError &e, GhFileLinks l) {
            if (e || l.folders.isEmpty())
                return cb(e ? e : GhError::refused(QStringLiteral("no folder links")), {});
            auto paths = std::make_shared<QStringList>();
            auto left = std::make_shared<int>(int(l.folders.size()));
            for (const GhFolderLink &f : l.folders)
                m_c->pathName(f.folder, this, [paths, left, cb, f](const GhError &e2, QString path) {
                    paths->append(e2 ? QStringLiteral("?/") + f.linkName : path + u'/' + f.linkName);
                    if (--*left == 0)
                        cb({}, *paths);
                });
        });
    }

    void types()
    {
        m_c->objectTypes(this, [this](const GhError &e, QList<GhObjectType> t) {
            for (const GhObjectType &x : t)
                out() << "type " << x.id << ' ' << x.name << Qt::endl;
            report(e, QStringLiteral("%1 type(s)").arg(t.size()));
        });
    }

    void allKeywords()
    {
        m_c->listKeywords(this, [this](const GhError &e, QList<GhKeyword> k) {
            for (const GhKeyword &x : k)
                out() << "keyword " << x.id << ' ' << x.text << Qt::endl;
            report(e, QStringLiteral("%1 keyword(s)").arg(k.size()));
        });
    }

    void fileKeywords(GhUuid file)
    {
        m_c->fileKeywords(file, this, [this](const GhError &e, QList<int> ids) {
            if (e)
                return report(e, {});
            m_c->listKeywords(this, [this, ids](const GhError &e2, QList<GhKeyword> all) {
                for (int id : ids) {
                    QString text;
                    for (const GhKeyword &k : all)
                        if (k.id == id)
                            text = k.text;
                    out() << "keyword " << id << ' ' << text << Qt::endl;
                }
                report(e2, QStringLiteral("%1 keyword(s)").arg(ids.size()));
            });
        });
    }

    // References of the item: --ref OLD=NEW maps an id of the source file to
    // a hub file (path or uuid). Every final reference must exist and lie
    // inside --write-root.
    void resolveRefs(codec::AssetItem item, std::function<void(codec::AssetItem)> next)
    {
        auto it = std::make_shared<codec::AssetItem>(std::move(item));
        auto i = std::make_shared<int>(0);
        auto step = std::make_shared<std::function<void()>>();
        std::weak_ptr<std::function<void()>> weak = step;
        *step = [this, it, i, weak, next] {
            auto self = weak.lock();
            if (*i >= it->references.size())
                return next(*it);
            const QString old = it->references[*i].id.toEngineString();
            QString target = old;
            for (const QString &m : std::as_const(refMaps)) {
                const QStringList p = m.split(u'=');
                bool ok = false;
                if (p.size() == 2 && codec::AssetId::parse(p[0], &ok).toEngineString() == old && ok)
                    target = p[1];
            }
            auto check = [this, it, i, self](GhUuid id) {
                // Referencing a file makes the hub rewrite its referenced-by
                // list: every link of it must be inside --write-root.
                filePaths(id, [this, it, i, self, id](const GhError &e, QStringList paths) {
                    if (e)
                        return report(e, {});
                    for (const QString &path : paths)
                        if (!allowed(path))
                            return finish(2);
                    it->references[*i].id = toAssetId(id);
                    out() << "reference " << *i << " -> " << paths.join(QStringLiteral(" ")) << Qt::endl;
                    ++*i;
                    (*self)();
                });
            };
            bool isId = false;
            const GhUuid id = GhUuid::parse(target, &isId);
            if (isId)
                return check(id);
            withFile(target, [check](GhUuid, GhUuid f) { check(f); });
        };
        (*step)();
    }

    void put(const QString &dst, const QString &source)
    {
        QString e;
        auto item = buildItem(source, baseName(dst), edits, &e);
        if (!item) {
            out() << "error: " << source << ": " << e << Qt::endl;
            return finish(1);
        }
        resolveRefs(*item, [this, dst](codec::AssetItem it) {
            m_c->resolveFolderPath(parentPath(dst), this, [this, dst, it](const GhError &e2, GhUuid folder) {
                if (e2)
                    return report(e2, {});
                m_store.store(folder, baseName(dst), it, this, [this](const GhError &e3, GhUuid id) {
                    if (e3)
                        return report(e3, {});
                    out() << "created " << id.toEngineString() << Qt::endl;
                    addKeywords(id, keywords);
                });
            });
        });
    }

    void addKeywords(GhUuid id, QStringList left)
    {
        if (left.isEmpty())
            return finish(0);
        const QString k = left.takeFirst();
        m_c->addFileKeyword(id, k, this, [this, id, left, k](const GhError &e, QPair<int, bool> r) {
            if (e)
                return report(e, {});
            out() << "keyword " << k << " = " << r.first << (r.second ? " (new)" : "") << Qt::endl;
            addKeywords(id, left);
        });
    }

    void overwrite(GhUuid file, const QString &source)
    {
        m_c->objectInfo(file, this, [this, file, source](const GhError &e, GhObjectInfo info) {
            if (e)
                return report(e, {});
            QString why;
            auto item = buildItem(source, info.name, edits, &why);
            if (!item) {
                out() << "error: " << source << ": " << why << Qt::endl;
                return finish(1);
            }
            if (item->type != info.type) {
                out() << "error: the source is a " << objectTypeName(item->type) << ", the file a " << objectTypeName(info.type)
                      << Qt::endl;
                return finish(1);
            }
            resolveRefs(*item, [this, file](codec::AssetItem it) {
                m_store.overwrite(file, it, this, [this](const GhError &e2) { report(e2, QStringLiteral("overwritten")); });
            });
        });
    }

    void lock(GhUuid file)
    {
        m_c->lockFile(file, this, [this, file](const GhError &e) {
            if (e)
                return report(e, {});
            out() << "locked " << file.toEngineString() << Qt::endl;
            QTimer::singleShot(holdSeconds * 1000, this, [this, file] {
                m_c->listOwnLocks(this, [this, file](const GhError &, QList<GhUuid> l) {
                    out() << "own locks on the hub: " << l.size() << (l.contains(file) ? " (includes it)" : "") << Qt::endl;
                    m_c->unlockFile(file, this, [this](const GhError &e2) { report(e2, QStringLiteral("unlocked")); });
                });
            });
        });
    }

    // All folders below --write-root (for "delete references", W§7.2).
    void writeRootFolders(std::function<void(QSet<GhUuid>)> next)
    {
        m_c->resolveFolderPath(m_writeRoot, this, [this, next](const GhError &e, GhUuid root) {
            if (e)
                return report(e, {});
            auto set = std::make_shared<QSet<GhUuid>>(QSet<GhUuid>{root});
            auto pending = std::make_shared<int>(0);
            auto walk = std::make_shared<std::function<void(GhUuid)>>();
            std::weak_ptr<std::function<void(GhUuid)>> weak = walk;
            *walk = [this, set, pending, weak, next, walk](GhUuid id) {
                ++*pending;
                m_c->listChildren(id, this, [set, pending, weak, next, walk](const GhError &, QList<FolderRecord> kids) {
                    for (const FolderRecord &k : kids)
                        if (!set->contains(k.id)) {
                            set->insert(k.id);
                            (*walk)(k.id);
                        }
                    if (--*pending == 0)
                        next(*set);
                });
            };
            (*walk)(root);
        });
    }

    void rm(GhUuid folder, GhUuid file)
    {
        writeRootFolders([this, folder, file](QSet<GhUuid> allowedFolders) {
            GhDeleteOptions opt;
            opt.allLinks = allLinks;
            opt.references = references;
            opt.folderAllowed = [allowedFolders](const GhUuid &f) { return allowedFolders.contains(f); };
            m_c->planDelete(folder, file, opt, this, [this, allowedFolders](const GhError &e, GhDeletePlan plan) {
                if (e)
                    return report(e, {});
                for (const GhDeletePlan::Step &s : plan.steps) {
                    out() << "plan: unlink " << s.name << ' ' << s.file.toEngineString() << " from " << s.folder.toEngineString()
                          << (s.lastLink ? "  (last link: file deleted)" : "") << Qt::endl;
                    if (!allowedFolders.contains(s.folder))
                        plan.refusals << QStringLiteral("a link of %1 is outside --write-root").arg(s.name);
                }
                for (const QString &k : plan.kept)
                    out() << "kept " << k << Qt::endl;
                for (const QString &r : plan.refusals)
                    out() << "refused: " << r << Qt::endl;
                if (!plan.ok())
                    return finish(1);
                if (dryRun)
                    return finish(0);
                m_c->executeDelete(plan, this, [this](const GhError &e2, GhDeleteResult r) {
                    report(e2, QStringLiteral("deleted: %1 link(s) removed, %2 file(s) gone").arg(r.linksRemoved).arg(r.deleted.size()));
                });
            });
        });
    }

    void mkdir(const QString &path)
    {
        m_c->resolveFolderPath(parentPath(path), this, [this, path](const GhError &e, GhUuid parent) {
            if (e)
                return report(e, {});
            m_c->createFolder(parent, baseName(path), this, [this](const GhError &e2, GhUuid id) {
                report(e2, QStringLiteral("created %1").arg(id.toEngineString()));
            });
        });
    }

    void rmdir(const QString &path)
    {
        m_c->resolveFolderPath(parentPath(path), this, [this, path](const GhError &e, GhUuid parent) {
            if (e)
                return report(e, {});
            m_c->subFolderId(parent, baseName(path), this, [this, parent](const GhError &e2, GhUuid folder) {
                if (e2)
                    return report(e2, {});
                m_c->deleteFolder(parent, folder, this, [this](const GhError &e3) { report(e3, QStringLiteral("deleted")); });
            });
        });
    }

    void renameFolder(const QString &path, const QString &name)
    {
        m_c->resolveFolderPath(path, this, [this, name](const GhError &e, GhUuid folder) {
            if (e)
                return report(e, {});
            m_c->renameFolder(folder, name, this, [this](const GhError &e2) { report(e2, QStringLiteral("renamed")); });
        });
    }

    AssetServerClient *m_c;
    GhAssetStore m_store;
    QStringList m_args;
    QString m_writeRoot;
    bool m_refused = false;
};

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("Integra"));
    QCoreApplication::setApplicationName(QStringLiteral("obcgh"));
    QCommandLineParser p;
    p.setApplicationDescription(QStringLiteral(
        "Asset server command-line client.\n\nCommands: info | ls <path> | tree <path> [depth] | stat <path|uuid> | "
        "thumb <path|uuid> <out> [unit] | search <text> | hql <statement> | watch [seconds] | mkdir <path> | rmdir <path> | "
        "rename-folder <path> <name> | dup <path> <name> | rename <path> <name> | mv <path> <folder> | "
        "rm <path> [--all-links] [--references] [--dry-run] | checkout <path> | checkin <path> | "
        "get <path|uuid> <out.vdb> | get --closure <path|uuid> <dir> | get --units <path|uuid> <dir> | refs <path|uuid> | "
        "types | keywords [<path>] | locks | put <path> <file.vdb|.via> [edits] | overwrite <path> <file.vdb|.via> [edits] | "
        "lock <path> [--hold s] | unlock <path> | link <path> <folder> [name] | keyword-add <path> <text> | "
        "keyword-rm <path> <text> | keyword-delete <obc_text>\n\n"
        "Edits for put/overwrite: --item, --rename OLD=NEW, --move NAME=x,y,z, --picture WxH:RRGGBBAA, "
        "--material-color r,g,b[,a], --ref OLD=NEW (path or uuid), --keyword TEXT.\n\n"
        "The password is read from OBC_GH_PASSWORD."));
    p.addHelpOption();
    QCommandLineOption host(QStringLiteral("host"), QStringLiteral("naming service host"), QStringLiteral("host"),
                            QStringLiteral("127.0.0.1"));
    QCommandLineOption port(QStringLiteral("port"), QStringLiteral("naming service port"), QStringLiteral("port"),
                            QStringLiteral("19396"));
    QCommandLineOption server(QStringLiteral("server"), QStringLiteral("server name"), QStringLiteral("name"),
                              QStringLiteral("VizDbServer"));
    QCommandLineOption user(QStringLiteral("user"), QStringLiteral("user name"), QStringLiteral("user"),
                            QStringLiteral("Admin"));
    QCommandLineOption writeRoot(QStringLiteral("write-root"),
                                 QStringLiteral("only allow write commands below this folder path"), QStringLiteral("path"));
    auto opt = [](const char *name, const char *help, const char *value = nullptr) {
        return value ? QCommandLineOption(QString::fromLatin1(name), QString::fromLatin1(help), QString::fromLatin1(value))
                     : QCommandLineOption(QString::fromLatin1(name), QString::fromLatin1(help));
    };
    const QCommandLineOption item = opt("item", "archive item (index, name or uuid)", "item");
    const QCommandLineOption rename = opt("rename", "rename a scene container OLD=NEW", "OLD=NEW");
    const QCommandLineOption move = opt("move", "move a scene container NAME=x,y,z", "NAME=x,y,z");
    const QCommandLineOption picture = opt("picture", "new image picture WxH:RRGGBBAA (≤ 256×256)", "spec");
    const QCommandLineOption matColor = opt("material-color", "material colour r,g,b[,a]", "rgba");
    const QCommandLineOption ref = opt("ref", "map a reference of the source OLD=NEW (path or uuid)", "OLD=NEW");
    const QCommandLineOption keyword = opt("keyword", "add a keyword to the stored file", "text");
    const QCommandLineOption allLinks = opt("all-links", "rm: remove every folder link of the file");
    const QCommandLineOption refsOpt = opt("references", "rm: also delete the files it uses that nothing else uses");
    const QCommandLineOption dryRun = opt("dry-run", "rm: only print the plan");
    const QCommandLineOption closureOpt = opt("closure", "get: the file and everything it references");
    const QCommandLineOption unitsOpt = opt("units", "get: one file per unit");
    const QCommandLineOption hold = opt("hold", "lock: seconds to hold the lock", "seconds");
    p.addOptions({host, port, server, user, writeRoot, item, rename, move, picture, matColor, ref, keyword, allLinks, refsOpt,
                  dryRun, closureOpt, unitsOpt, hold});
    p.addPositionalArgument(QStringLiteral("command"), QStringLiteral("command and arguments"));
    p.process(app);
    if (p.positionalArguments().isEmpty())
        p.showHelp(2);

    AssetServerClient client;
    GhServerConfig cfg;
    cfg.namingHost = p.value(host);
    cfg.namingPort = quint16(p.value(port).toUInt());
    cfg.serverName = p.value(server);
    Runner runner(&client, p.positionalArguments(), p.value(writeRoot));
    runner.edits.item = p.value(item);
    runner.edits.renames = p.values(rename);
    runner.edits.moves = p.values(move);
    runner.edits.picture = p.value(picture);
    runner.edits.materialColor = p.value(matColor);
    runner.refMaps = p.values(ref);
    runner.keywords = p.values(keyword);
    runner.allLinks = p.isSet(allLinks);
    runner.references = p.isSet(refsOpt);
    runner.dryRun = p.isSet(dryRun);
    runner.closure = p.isSet(closureOpt);
    runner.units = p.isSet(unitsOpt);
    runner.holdSeconds = p.value(hold).toInt();
    QObject::connect(&client, &AssetServerClient::loggedIn, &runner, [&runner] { runner.run(); });
    QObject::connect(&client, &AssetServerClient::loginFailed, &app, [](const QString &e) {
        fprintf(stderr, "login failed: %s\n", qPrintable(e));
        QCoreApplication::exit(3);
    });
    QObject::connect(&client, &AssetServerClient::connectionFailed, &app, [](const QString &e) {
        fprintf(stderr, "connection failed: %s\n", qPrintable(e));
        QCoreApplication::exit(3);
    });
    client.connectToServer(cfg);
    client.login(p.value(user), qEnvironmentVariable("OBC_GH_PASSWORD"));
    const int rc = app.exec();
    client.logoffAndWait(1500);
    return rc;
}
