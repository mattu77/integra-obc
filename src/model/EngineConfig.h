// The engine's configuration as `CONFIGURATION*<KEY>` locations
// (specs/protocol/editor-commands-m6.md §9). Reads are safe; writes are
// permanent (the engine persists them, E§9.3) and only the M6 whitelist may be
// written (CommandBackend refuses the rest). Each write is followed by a GET.
#pragma once

#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <functional>

namespace obc {
class CommandBackend;
}

namespace obc::config {

struct Field {
    QString key;   // "GUI_SHOW_BLUR_FONTS", "IMPORT*1*ALIAS"
    QString label; // "Show \"-Blur-\" fonts"
    bool editable = false; // whitelisted (E§9.3)
};
struct Section {
    QString name;       // as in the original's section list (UI §10)
    // The page depends on the connected renderer (Render Options, Video Input: Clip / Live
    // Input): ConfigDialog shows the section only when that renderer has the page.
    bool backendPage = false;
    QList<Field> fields;
};
// The sections OBC Editor has a page for, in the original's order. The original's other
// sections are left out (OBC: removed, user decision 2026-11-20; editor-m6.md §10).
QList<Section> sections();

QString getCmd(const QString &key); // CONFIGURATION*<key> GET
QString setCmd(const QString &key, const QString &value); // CONFIGURATION*<key> SET <value>
bool isEditable(const QString &key);  // = CommandBackend::isConfigurationWriteAllowed

class EngineConfig : public QObject
{
    Q_OBJECT
public:
    explicit EngineConfig(CommandBackend *link, QObject *parent = nullptr);

    // Reads `keys` (ERROR replies are kept as missing). `done(values)`.
    void read(const QStringList &keys, std::function<void(const QHash<QString, QString> &values)> done);
    // Whitelisted SET + confirming GET. Refuses keys off the whitelist
    // without sending anything. `done(ok, valueNow)`.
    void write(const QString &key, const QString &value, std::function<void(bool ok, const QString &valueNow)> done);
    const QHash<QString, QString> &values() const { return m_values; }

private:
    QPointer<CommandBackend> m_link;
    QHash<QString, QString> m_values;
};

} // namespace obc::config
