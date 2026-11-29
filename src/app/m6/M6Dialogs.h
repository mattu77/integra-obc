// M6 dialogs (ui/editor-m6.md): the "Unsaved Scene" prompt (§2.3), Open Scene
// and Create New Scene (§2.1, §2.4), the Import window (§7), the Archive
// window (§8), the Configuration dialog (§10) and the Post / On Air
// information pages (§11).
#pragma once

#include "gh/AssetServerClient.h"
#include "model/ArchiveSession.h"
#include "model/AssetExport.h"
#include "model/EngineConfig.h"
#include "model/FileImport.h"

#include <QDialog>
#include <QPointer>

class QCheckBox;
class QComboBox;
class QFileSystemModel;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QStackedWidget;
class QTreeView;
class QTreeWidget;

namespace obc {

class CommandBackend;
class ServerTreeModel;

enum class SaveAnswer { Save, Ignore, Discard, Cancel, SaveAll, DiscardAll };
// "Scene <name> has changed and is not saved." Save is the default, Esc = Cancel.
SaveAnswer askSaveChanges(QWidget *parent, const QString &name, bool offerIgnore, bool offerAll = false);

// Browses the server tree and lists the scenes of the selected folder.
class OpenSceneDialog : public QDialog
{
    Q_OBJECT
public:
    OpenSceneDialog(gh::AssetServerClient *client, const QString &folderPath, QWidget *parent = nullptr);
    QString uuid() const { return m_uuid; }
    QString path() const { return m_path; }

private:
    void showFolder(const gh::GhUuid &folder, const QString &path);
    gh::AssetServerClient *m_client;
    ServerTreeModel *m_model = nullptr;
    QTreeView *m_tree = nullptr;
    QListWidget *m_files = nullptr;
    QString m_folderPath;
    QString m_uuid;
    QString m_path;
};

// Conflict dialog of the file import (ui §7.3).
fileimport::Resolution askImportConflict(QWidget *parent, const fileimport::Job &job, bool several = true);

// Options of an FBX scene import (FX§1.4): render engine, textures, vertex skinning.
// Fills `job`; false = cancelled. The choices are remembered.
// `extensions`: the renderer has OBC's additions (capability `fbx-import-extensions`).
bool askFbxOptions(QWidget *parent, const QString &fileName, fileimport::Job *job, bool extensions);
// The capability checks of the two import extensions.
bool hasFbxExtensions(const CommandBackend *link);
bool hasObjTextures(const CommandBackend *link);

// Options of an FBX scene export (specs/protocol/obc-export.md). Fills `options`;
// false = cancelled. The choices are remembered.
bool askFbxExportOptions(QWidget *parent, int scenes, assetexport::Options *options);

// Import window (ui §7.1), as a dialog.
class ImportDialog : public QDialog
{
    Q_OBJECT
public:
    ImportDialog(CommandBackend *link, const QString &destFolder, QWidget *parent = nullptr);
    void setDirectory(const QString &linuxDir);
    void setType(const QString &panelType);
    QString destination() const;
    fileimport::Importer *importer() const { return m_importer; }

signals:
    void openArchiveRequested(const QString &file);
    void imported(const QList<obc::fileimport::Result> &results);

private:
    void listFiles();
    void startImport();

    CommandBackend *m_link;
    fileimport::Importer *m_importer;
    config::EngineConfig *m_cfg;
    QComboBox *m_type = nullptr;
    QLineEdit *m_path = nullptr;
    QFileSystemModel *m_fs = nullptr;
    QTreeView *m_dirs = nullptr;
    QListWidget *m_aliases = nullptr;
    QTreeWidget *m_files = nullptr;
    QLineEdit *m_dest = nullptr;
    QComboBox *m_compression = nullptr;
    QCheckBox *m_objTextures = nullptr; // only with the capability obj-mtl-textures
    QPushButton *m_import = nullptr;
    QPushButton *m_cancel = nullptr;
    QLabel *m_progress = nullptr;
    QList<fileimport::ImportableFile> m_listing;
    int m_gen = 0;
};

// Archive window (ui §8): build + save an archive, or view + import one.
class ArchiveDialog : public QDialog
{
    Q_OBJECT
public:
    enum class Mode { Export, Import };
    ArchiveDialog(CommandBackend *link, gh::AssetServerClient *client, Mode mode, QWidget *parent = nullptr);
    archive::ArchiveSession *session() const { return m_archive; }
    void setMode(Mode m);
    void openArchive(const QString &file);
    // Adds asset-server items (scenes, images, geometry, fonts, materials) to the archive being built.
    void addAssets(const QList<QPair<int, QString>> &typeAndUuid);

protected:
    void dragEnterEvent(QDragEnterEvent *e) override;
    void dropEvent(QDropEvent *e) override;

private:
    void refreshListing();
    void showListing(const archive::ArchiveSession::Listing &l);
    void save();
    void importItems(bool selectedOnly);

    CommandBackend *m_link;
    gh::AssetServerClient *m_client;
    archive::ArchiveSession *m_archive;
    Mode m_mode = Mode::Export;
    QComboBox *m_modeBox = nullptr;
    QComboBox *m_view = nullptr;
    QComboBox *m_filter = nullptr;
    QTreeWidget *m_items = nullptr;
    QLineEdit *m_file = nullptr;
    QPushButton *m_save = nullptr;
    QPushButton *m_open = nullptr;
    QPushButton *m_importAll = nullptr;
    QPushButton *m_importSel = nullptr;
    QLabel *m_note = nullptr;
    archive::ArchiveSession::Listing m_listing;
    QString m_openFile;
    bool m_hasContent = false;
};

class ConfigDialog : public QDialog
{
    Q_OBJECT
public:
    // `assetServer`: the editor's asset server address in use (the Database page).
    ConfigDialog(CommandBackend *link, const gh::GhServerConfig &assetServer, QWidget *parent = nullptr);
    // Opens on this section ("Output Formats").
    void showSection(const QString &name);

signals:
    void outputFormatChanged();
    // The Database page saved new connection settings (sent when the dialog closes).
    void databaseChanged();

private:
    QWidget *buildPage(const config::Section &s);
    QWidget *buildReflectionsPage(); // Render Options: OBC's reflection engine choice
    config::EngineConfig *m_cfg;
    CommandBackend *m_link;
    QListWidget *m_sections = nullptr;
    QStackedWidget *m_pages = nullptr;
};

} // namespace obc
