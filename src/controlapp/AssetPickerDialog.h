// The asset picker of OBC Control (specs/control/README.md CT§6 "Scenes / images"):
// the OBC Database folder tree (the editor's ServerTreeModel) and the assets of the
// selected folder (the editor's AssetItemsModel / AssetFilterProxy / tile delegate
// in list mode), filtered to one type. Typing in the filter narrows the folder;
// Enter searches the whole database. Double-click or OK picks; the result is the
// asset's path `/folder/…/name` (a search hit whose path cannot be read: `<uuid>`).
// Used for every scene field (Scene Loader, the Director's scene, templates) and image field.
#pragma once

#include "gh/AssetServerClient.h"

#include <QDialog>

#include <functional>

class QLabel;
class QLineEdit;
class QListView;
class QPushButton;
class QTreeView;
class QModelIndex;

namespace obc {
class AssetFilterProxy;
class AssetItemsModel;
class AssetTileDelegate;
class ServerTreeModel;
}

namespace obc::control {

class DatabaseSession;

class AssetPickerDialog : public QDialog
{
    Q_OBJECT
public:
    // `type`: gh::ObjectType (Scene, Image …). `current`: the field's text; its
    // folder is opened and the asset selected when it is a path.
    AssetPickerDialog(gh::AssetServerClient *client, int type, const QString &current, QWidget *parent = nullptr);

    // The picked path (after accept()).
    QString path() const { return m_path; }

    // The folder shown ("/a/b"), for tests.
    QString folderPath() const { return m_folderPath; }
    // Shows a folder ("/a/b"): `done(true)` once its assets are listed.
    void openFolder(const QString &path, std::function<void(bool)> done = {});
    // Selects the listed asset with this name; false when it is not listed (filtered out).
    bool selectAsset(const QString &name);
    // The names of the listed (filtered) assets, in order.
    QStringList listedNames() const;
    QLineEdit *filterEdit() const { return m_filter; }
    void search(const QString &text, std::function<void(bool)> done = {});

    void accept() override;

    // Save mode (notes C3c, Save to Database…): a name field under the list; OK takes the
    // shown folder + that name (a listed file's name is taken over when it is clicked).
    void setSaveMode(const QString &name);
    QLineEdit *nameEdit() const { return m_name; }
    // Extra text for the selected asset (Open from Database…: who saved it and when),
    // asked for each selection; `show` may be called later (once).
    using DetailFn = std::function<void(const QString &path, std::function<void(const QString &)> show)>;
    void setDetail(DetailFn fn) { m_detailFn = std::move(fn); }
    QLabel *statusLabel() const { return m_status; }

    // Logs in when needed (DatabaseSession::ensureLoggedIn), shows the picker and calls
    // `picked` with the path when the user chose one.
    static void pick(DatabaseSession *db, QWidget *parent, int type, const QString &current, std::function<void(const QString &)> picked);

private:
    void showFolder(const QModelIndex &treeIndex, std::function<void(bool)> done = {});
    void updateState();

    gh::AssetServerClient *m_client;
    int m_type;
    ServerTreeModel *m_tree = nullptr;
    AssetItemsModel *m_items = nullptr;
    AssetFilterProxy *m_proxy = nullptr;
    AssetTileDelegate *m_delegate = nullptr;
    QTreeView *m_treeView = nullptr;
    QListView *m_list = nullptr;
    QLineEdit *m_filter = nullptr;
    QLabel *m_status = nullptr;
    QPushButton *m_ok = nullptr;
    QString m_folderPath;
    QString m_path;
    QString m_selectName; // the current field's asset, selected once its folder is listed
    QLineEdit *m_name = nullptr; // save mode
    DetailFn m_detailFn;
    int m_detailGeneration = 0;
    int m_generation = 0;
};

} // namespace obc::control
