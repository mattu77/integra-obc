#include "FontManagement.h"

#include "engine/CommandBackend.h"
#include "model/FileImport.h"

#include <QFileInfo>
#include <QSettings>

#include <algorithm>

namespace obc::fontmgmt {

QList<LibraryFace> parseLibrary(const QString &payload)
{
    QList<LibraryFace> out;
    for (const QString &line : payload.split(u'\n', Qt::SkipEmptyParts)) {
        const QStringList c = line.split(u'\t');
        if (c.size() < 3)
            continue;
        out.append({c[0].trimmed(), c[1], c[2], c.value(3), c.value(4), c.value(5).trimmed()});
    }
    return out;
}

QList<LibraryFace> parseLibraryRows(const QString &payload)
{
    QList<LibraryFace> out;
    for (const QString &line : payload.split(u'\n', Qt::SkipEmptyParts)) {
        const QStringList c = line.split(u'\t');
        if (c.value(0).trimmed().isEmpty())
            continue;
        out.append({c[0].trimmed(), c.value(1), c.value(2), c.value(3), c.value(4), c.value(5).trimmed()});
    }
    return out;
}

QStringList families(const QList<LibraryFace> &library, const QStringList &favourites)
{
    QStringList all;
    for (const LibraryFace &f : library)
        if (!all.contains(f.family))
            all << f.family;
    std::sort(all.begin(), all.end(), [](const QString &a, const QString &b) {
        const int c = a.compare(b, Qt::CaseInsensitive);
        return c != 0 ? c < 0 : a < b;
    });
    QStringList first, rest;
    for (const QString &f : std::as_const(all))
        (favourites.contains(f) ? first : rest) << f;
    return first + rest;
}

QList<LibraryFace> familyFaces(const QList<LibraryFace> &library, const QString &family)
{
    static const QStringList plain{QStringLiteral("regular"), QStringLiteral("book"), QStringLiteral("roman"), QStringLiteral("normal")};
    QList<LibraryFace> out;
    for (const LibraryFace &f : library)
        if (f.family == family)
            out << f;
    std::stable_sort(out.begin(), out.end(), [](const LibraryFace &a, const LibraryFace &b) {
        const int pa = plain.indexOf(a.style.toLower()), pb = plain.indexOf(b.style.toLower());
        if ((pa >= 0) != (pb >= 0))
            return pa >= 0;
        if (pa != pb)
            return pa < pb;
        const int c = a.style.compare(b.style, Qt::CaseInsensitive);
        return c != 0 ? c < 0 : a.fileName < b.fileName;
    });
    return out;
}

LibraryFace faceForFamily(const QList<LibraryFace> &library, const QString &family, const QString &style)
{
    const QList<LibraryFace> faces = familyFaces(library, family);
    for (const LibraryFace &f : faces)
        if (f.style.compare(style, Qt::CaseInsensitive) == 0)
            return f;
    return faces.value(0);
}

static const QString kFavouritesKey = QStringLiteral("fonts/favouriteFamilies");

QStringList favouriteFamilies()
{
    return QSettings().value(kFavouritesKey).toStringList();
}

void setFavouriteFamily(const QString &family, bool on)
{
    QSettings s;
    QStringList l = s.value(kFavouritesKey).toStringList();
    if (family.isEmpty() || l.contains(family) == on)
        return;
    if (on)
        l << family;
    else
        l.removeAll(family);
    s.setValue(kFavouritesKey, l);
}

QString parseStartStatus(const QString &payload)
{
    const QString first = payload.trimmed().section(u'\n', 0, 0);
    const QString last = first.section(u'\t', -1);
    if (last.size() > 2 && last.startsWith(u'[') && last.endsWith(u']'))
        return last.mid(1, last.size() - 2);
    return {};
}

bool isFontFile(const QString &path)
{
    static const QStringList suffixes{QStringLiteral("ttf"), QStringLiteral("otf"), QStringLiteral("ttc"), QStringLiteral("pfb")};
    return suffixes.contains(QFileInfo(path).suffix().toLower());
}

FontManager::FontManager(CommandBackend *link, QObject *parent)
    : QObject(parent)
    , m_link(link)
{
    if (m_link)
        connect(m_link, &CommandBackend::engineCommand, this, [this](const QString &c) {
            if (c.simplified() == QLatin1String("FONT_MANAGEMENT UPDATE_FONTS"))
                emit fontsUpdated();
        });
}

ImportEntry *FontManager::entry(int serial)
{
    for (ImportEntry &e : m_entries)
        if (e.serial == serial)
            return &e;
    return nullptr;
}

void FontManager::changed(int)
{
    emit entriesChanged();
}

bool FontManager::addFile(const QString &localFile)
{
    const QFileInfo fi(localFile);
    if (!fi.isFile())
        return false;
    const QString path = fi.absoluteFilePath();
    for (const ImportEntry &e : std::as_const(m_entries))
        if (e.file == path)
            return false;
    ImportEntry e;
    e.serial = ++m_serial;
    e.file = path;
    m_entries.append(e);
    emit entriesChanged();
    const int serial = e.serial;
    auto fail = [this, serial](const QString &why) {
        if (ImportEntry *x = entry(serial)) {
            x->state = ImportEntry::State::Failed;
            x->status = why;
            changed(serial);
        }
    };
    if (!m_link) {
        fail(tr("No renderer"));
        return true;
    }
    // AD§5.5: the task reads the file's faces.
    auto ask = [this, serial, fail](const QString &file) {
        if (!m_link)
            return fail(tr("No renderer"));
        m_link->send(QStringLiteral("IMPORTER*TASKS NEW \"%1\"").arg(fileimport::backendPath(file, m_link->paths())), this,
                     [this, serial, fail](const EngineReply &r) {
                         const QString task = r.ok() ? fileimport::parseTask(r.payload) : QString();
                         if (task.isEmpty() || !m_link)
                             return fail(r.ok() ? tr("Not a font file") : r.errorReason);
                         if (ImportEntry *x = entry(serial))
                             x->task = task;
                         m_link->send(task + QStringLiteral("*IMPORT_DATA*FONT_FACES LIST"), this, [this, serial, fail](const EngineReply &l) {
                             if (!l.ok())
                                 return fail(l.errorReason);
                             if (ImportEntry *x = entry(serial)) {
                                 x->faces = l.payload.split(u'\n', Qt::SkipEmptyParts);
                                 x->state = ImportEntry::State::Ready;
                                 changed(serial);
                             }
                         });
                     });
    };
    if (FileTransfer *ft = m_link->fileTransfer()) {
        // S6 (SL§9): a remote renderer reads the uploaded copy.
        ft->upload(path, this, [ask, fail](const QString &remote, const QString &error) {
            if (remote.isEmpty())
                return fail(tr("Upload to the renderer failed: %1").arg(error));
            ask(remote);
        });
        return true;
    }
    ask(path);
    return true;
}

void FontManager::removeAt(int index)
{
    if (index < 0 || index >= m_entries.size() || m_entries[index].state == ImportEntry::State::Importing)
        return;
    m_entries.removeAt(index);
    emit entriesChanged();
}

void FontManager::clear()
{
    if (m_importing)
        return;
    m_entries.clear();
    emit entriesChanged();
}

void FontManager::importAll(std::function<void()> done)
{
    if (m_importing || !m_link) {
        if (done)
            done();
        return;
    }
    m_importing = true;
    // The folder the engine imports fonts into (E§9 DEFAULT_FONT_IMPORT_DB_LOCATION).
    m_link->send(QStringLiteral("CONFIGURATION*DEFAULT_FONT_IMPORT_DB_LOCATION GET"), this, [this, done](const EngineReply &r) {
        QString location = r.ok() ? r.payload.trimmed() : QString();
        if (location.size() >= 2 && location.startsWith(u'"') && location.endsWith(u'"'))
            location = location.mid(1, location.size() - 2);
        if (location.isEmpty())
            location = QStringLiteral("Fonts");
        if (!location.startsWith(u'/'))
            location.prepend(u'/');
        importNext(location, done);
    });
}

void FontManager::importNext(QString location, std::function<void()> done)
{
    ImportEntry *next = nullptr;
    for (ImportEntry &e : m_entries)
        if (e.state == ImportEntry::State::Ready) {
            next = &e;
            break;
        }
    if (!next || !m_link) {
        m_importing = false;
        if (done)
            done();
        return;
    }
    next->state = ImportEntry::State::Importing;
    const int serial = next->serial;
    const QString task = next->task;
    changed(serial);
    auto finish = [this, serial, location, done](bool ok, const QString &status) {
        if (ImportEntry *x = entry(serial)) {
            x->state = ok ? ImportEntry::State::Imported : ImportEntry::State::Failed;
            x->status = status;
            changed(serial);
        }
        importNext(location, done);
    };
    m_link->send(task + QStringLiteral("*DB_LOCATION SET \"%1\"").arg(location), this, [](const EngineReply &) {});
    // Sent after the SET: replies come back in order.
    m_link->send(task + QStringLiteral(" START"), this, [this, task, finish](const EngineReply &r) {
        if (!r.ok() || !m_link)
            return finish(false, r.ok() ? tr("No renderer") : r.errorReason);
        const QString fromStart = parseStartStatus(r.payload);
        m_link->send(task + QStringLiteral("*IMPORT_RESULT*FONT_FILE STATUS"), this, [finish, fromStart](const EngineReply &s) {
            const QString status = s.ok() && !s.payload.trimmed().isEmpty() ? s.payload.trimmed() : fromStart;
            finish(!status.isEmpty(), status.isEmpty() ? tr("Import failed") : status);
        });
    });
}

void FontManager::refreshLibrary(std::function<void()> done)
{
    if (!m_link) {
        if (done)
            done();
        return;
    }
    m_link->send(QStringLiteral("FONT_LIBRARY*FONT_FACE SEARCH \"\" \"\""), this, [this, done](const EngineReply &r) {
        m_library = r.ok() ? parseLibrary(r.payload) : QList<LibraryFace>{};
        emit libraryChanged();
        if (done)
            done();
    });
}

void FontManager::updateLibrary(std::function<void()> done)
{
    if (!m_link) {
        if (done)
            done();
        return;
    }
    m_link->send(QStringLiteral("FONT_LIBRARY UPDATE"), this, [this, done](const EngineReply &) { refreshLibrary(done); });
}

} // namespace obc::fontmgmt
