// Font Management dock (Viz Engine fonts, specs/format/asset-data.md AD§5.5,
// AD§5.2): "Import Fonts" — font files dropped from the file system (or added
// with Add…), each with its faces and a status, imported to the asset server
// with Import — and "Browse Fonts", every font face on the server. The model
// is fontmgmt::FontManager; Viz's "Convert Fonts" tab is left out (classic to
// Viz Engine font conversion is not implemented).
#pragma once

#include <QWidget>

class QLabel;
class QPushButton;
class QTabWidget;
class QTreeWidget;

namespace obc {

class CommandBackend;

namespace fontmgmt {
class FontManager;
}

class FontManagementDock : public QWidget
{
    Q_OBJECT
public:
    explicit FontManagementDock(CommandBackend *link, QWidget *parent = nullptr);
    fontmgmt::FontManager *manager() const { return m_manager; }
    // Font files of the list (drops, Add…); others are ignored. Returns how many were added.
    int addFiles(const QStringList &localFiles);

signals:
    // The asset server's fonts changed (an import, or the engine's UPDATE_FONTS).
    void fontsChanged();

protected:
    void dragEnterEvent(QDragEnterEvent *e) override;
    void dropEvent(QDropEvent *e) override;
    void showEvent(QShowEvent *e) override;

private:
    void rebuildImports();
    void rebuildLibrary();
    void updateButtons();

    fontmgmt::FontManager *m_manager = nullptr;
    QTabWidget *m_tabs = nullptr;
    QTreeWidget *m_imports = nullptr;
    QTreeWidget *m_library = nullptr;
    QPushButton *m_add = nullptr;
    QPushButton *m_remove = nullptr;
    QPushButton *m_import = nullptr;
    QLabel *m_status = nullptr;
    bool m_libraryStale = true;
};

} // namespace obc
