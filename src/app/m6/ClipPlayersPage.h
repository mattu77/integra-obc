// Configuration → "Video Input: Clip Input" (specs/render/clip-channels.md CL§2.8, §7;
// clip-players.md CP§4). An OBC renderer with the `clip-channels` capability: its
// "Clip players" page — the clip root(s), the path aliases of clip names from other
// machines, the usable channels, the decode-ahead, clips loaded with a scene, and the
// state of each player (CONFIGURATION*OBC_CLIPIN*…, applied at once and kept in the
// renderer's configuration file). The original Viz Engine: its keys
// CONFIGURATION*CHANNELS*CLIPIN_<n>*… mirrored read only (no OBC key is sent to it).
#pragma once

#include <QHash>
#include <QPointer>
#include <QWidget>

class QCheckBox;
class QLabel;
class QLineEdit;
class QSpinBox;
class QTableWidget;
class QTimer;

namespace obc {

class CommandBackend;

class ClipPlayersPage : public QWidget
{
    Q_OBJECT
public:
    explicit ClipPlayersPage(CommandBackend *link, QWidget *parent = nullptr);
    bool obcPlayers() const { return m_obc; }
    QLineEdit *rootEdit() const { return m_root; }
    QLineEdit *aliasesEdit() const { return m_aliases; }
    // The line beside Apply: the renderer's answer to the last Apply.
    QLabel *resultLabel() const { return m_result; }
    QSpinBox *channelsSpin() const { return m_channels; }
    QTableWidget *table() const { return m_table; }
    // Sends the edited settings (SET, then the values read back).
    void apply();
    void reload();
    void pollStatus();
    QHash<QString, QLineEdit *> mirrorFields() const { return m_mirror; }

signals:
    void applied(bool ok, const QString &message);

protected:
    void showEvent(QShowEvent *e) override;
    void hideEvent(QHideEvent *e) override;

private:
    void buildObc();
    void buildMirror();
    void readMirror(int channel);

    QPointer<CommandBackend> m_link;
    bool m_obc = false;
    QLineEdit *m_root = nullptr;
    QLineEdit *m_aliases = nullptr;
    QSpinBox *m_channels = nullptr;
    QSpinBox *m_buffer = nullptr;
    QCheckBox *m_loadOnSceneLoad = nullptr;
    QTableWidget *m_table = nullptr;
    QLabel *m_result = nullptr;
    QTimer *m_poll = nullptr;
    QHash<QString, QString> m_applied;
    QSpinBox *m_channel = nullptr; // mirror
    QHash<QString, QLineEdit *> m_mirror;
};

} // namespace obc
