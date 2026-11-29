// Configuration → "Database": the editor's asset server connection, the original's
// Global Properties connection fields (Host Name, Hub, Port Number, User, Password,
// Auto Log On; specs/ui/editor-m6.md §10). Kept in the editor's own settings
// (AssetServerSettings); a change reconnects the editor when the dialog closes, and
// renderers the editor starts afterwards get the new login.
#pragma once

#include "gh/AssetServerClient.h"

#include <QWidget>

class QCheckBox;
class QLineEdit;
class QSpinBox;

namespace obc {

class CommandBackend;

class DatabasePage : public QWidget
{
    Q_OBJECT
public:
    // `current`: the address in use, shown while the settings name none.
    // `link`: a renderer with the `save-as-viz` capability gets the "Save as Viz" row
    // (CONFIGURATION*OBC_SAVE_AS_VIZ, vdb-container.md V§5.6), kept in the renderer's file.
    explicit DatabasePage(const gh::GhServerConfig &current, CommandBackend *link = nullptr, QWidget *parent = nullptr);
    bool changed() const { return m_changed; }

private:
    void save();

    QLineEdit *m_host = nullptr;
    QLineEdit *m_hub = nullptr;
    QSpinBox *m_port = nullptr;
    QLineEdit *m_user = nullptr;
    QLineEdit *m_password = nullptr;
    QCheckBox *m_autoLogOn = nullptr;
    QCheckBox *m_saveAsViz = nullptr;
    bool m_changed = false;
    bool m_loading = true;
};

} // namespace obc
