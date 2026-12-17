// The Font Management dock's model (Viz Engine fonts, specs/format/asset-data.md
// AD§5.5, AD§5.2): the "Import Fonts" list — one import task per font file
// (`IMPORTER*TASKS NEW "<file>"`, its faces from `#t*IMPORT_DATA*FONT_FACES LIST`),
// imported into `CONFIGURATION*DEFAULT_FONT_IMPORT_DB_LOCATION` with `#t START` —
// and the "Browse Fonts" list (`FONT_LIBRARY*FONT_FACE SEARCH "" ""`), which also fills the
// Font Family / Font Style lists of the V4 text editor (render/text-v4.md TV§10). Commands
// with the engine's syntax only, so both backends answer them. The engine's
// `FONT_MANAGEMENT UPDATE_FONTS` broadcast is passed on as fontsUpdated().
// No widgets.
#pragma once

#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <functional>

namespace obc {

class CommandBackend;

namespace fontmgmt {

struct ImportEntry {
    enum class State { Reading, Ready, Importing, Imported, Failed };
    int serial = 0;
    QString file;       // local path
    QString task;       // "#1045" once the engine made the task
    QStringList faces;  // "<family>\t<style>" per face
    State state = State::Reading;
    QString status;     // the import's FONT_FILE status, or the error
};

// One row of the font library (AD§5.2).
struct LibraryFace {
    QString faceId, family, style, fileId, fileName, hash;
};
QList<LibraryFace> parseLibrary(const QString &payload);
// The rows of a text's `#c*GEOM*FONT_FACE LIST` (TV§3.2): the same columns; a face that is not
// in the database has only its uuid.
QList<LibraryFace> parseLibraryRows(const QString &payload);
// The Font Family and Font Style lists of the V4 text editor (render/text-v4.md TV§10).
// The families of the library, each once, sorted without regard to case; the families of
// `favourites` first, in the same order.
QStringList families(const QList<LibraryFace> &library, const QStringList &favourites = {});
// The faces of one family: the plain style (Regular, Book, Roman, Normal) first, the others
// by style name.
QList<LibraryFace> familyFaces(const QList<LibraryFace> &library, const QString &family);
// The face a change of the family selects: the family's face of `style` if it has one, else
// its first (familyFaces). An empty faceId: the family has no face.
LibraryFace faceForFamily(const QList<LibraryFace> &library, const QString &family, const QString &style);
// The user's favourite families (the star of the Font Family list): kept in the user's
// settings, not in the scene.
QStringList favouriteFamilies();
void setFavouriteFamily(const QString &family, bool on);
// `#t START` → "<face uuid>\t<family>\t<style>\t[STATUS]" per face: the status word.
QString parseStartStatus(const QString &payload);
// Font files by their extension (.ttf .otf .ttc .pfb).
bool isFontFile(const QString &path);

class FontManager : public QObject
{
    Q_OBJECT
public:
    explicit FontManager(CommandBackend *link, QObject *parent = nullptr);

    // Adds a file to the import list and asks the engine for its faces; false when
    // it is listed already or is no file.
    bool addFile(const QString &localFile);
    void removeAt(int index);
    void clear();
    const QList<ImportEntry> &entries() const { return m_entries; }
    // Imports every entry that is ready, one after the other, into the configured folder.
    void importAll(std::function<void()> done = {});
    bool busy() const { return m_importing; }

    void refreshLibrary(std::function<void()> done = {});
    // "Update Font Library" (TV§10): `FONT_LIBRARY UPDATE`, then the list again.
    void updateLibrary(std::function<void()> done = {});
    const QList<LibraryFace> &library() const { return m_library; }

signals:
    void entriesChanged();
    void libraryChanged();
    void fontsUpdated(); // the engine's FONT_MANAGEMENT UPDATE_FONTS

private:
    ImportEntry *entry(int serial);
    void changed(int serial);
    void importNext(QString location, std::function<void()> done);

    QPointer<CommandBackend> m_link;
    QList<ImportEntry> m_entries;
    QList<LibraryFace> m_library;
    int m_serial = 0;
    bool m_importing = false;
};

} // namespace fontmgmt
} // namespace obc
