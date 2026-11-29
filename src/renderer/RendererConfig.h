// The configuration of obc-renderer (specs/output/outputs.md OO§6.1,
// protocol-6100.md PO§9): an INI file read with QSettings, every key with a
// default, a type and its allowed values, command-line overrides (OO§6.2)
// and --print-config. Unknown keys are warned about; bad values are errors
// (exit code 2) naming the key, the value and what is allowed.
#pragma once

#include <QMap>
#include <QString>
#include <QStringList>

namespace obc::renderer {

class RendererConfig
{
public:
    RendererConfig(); // the defaults

    // `instance` selects obc-renderer-<n>.conf (OO§6.1).
    static QString defaultPath(int instance);

    // Reads an INI file over the current values. False with `error` on a bad value.
    bool loadFile(const QString &path, QString *error);
    // One key (section.key, or output.<id>.<key>); validated.
    bool set(const QString &key, const QString &value, QString *error);
    bool has(const QString &key) const { return m_values.contains(key); }

    QString value(const QString &key) const;
    bool flag(const QString &key) const;
    int number(const QString &key) const;
    double real(const QString &key) const;
    // A Port key that may be off: -1 for "" / "none" (O5§7.1), else the port.
    int portOrNone(const QString &key) const;

    // Output sections (`[output.<id>]`), in file order.
    QStringList outputIds() const;
    QString outputValue(const QString &id, const QString &key) const;
    void removeOutput(const QString &id);
    // The keys set explicitly in an output section (not the defaults).
    QStringList outputKeys(const QString &id) const;
    // The keys of a window output section (OO§3).
    static QStringList windowKeyNames();
    // The keys of an SRT / RTMP output section (OO§5.1), with type and enabled.
    static QStringList streamKeyNames();
    // The keys of a display output (OO§7).
    static QStringList displayKeyNames();
    // SL§7.2: rewrites the [output.*] sections of the file at `path` (other sections kept).
    bool saveOutputs(const QString &path, QString *error = nullptr) const;
    // Rewrites only these keys ("program.format" …) in the file at `path`.
    bool saveKeys(const QString &path, const QStringList &keys, QString *error = nullptr) const;

    // Live channel sources (`[livein.<n>]`, n = 1 … 32; specs/render/live-sources.md LS§2).
    QList<int> liveInChannels() const;               // sections present, ascending
    QString liveInValue(int channel, const QString &key) const; // the key's value or default
    QStringList liveInKeys(int channel) const;       // keys set in the section
    static QStringList liveInKeyNames();
    void clearLiveIn(); // every [livein.<n>] section removed (SIGHUP takes the file's)
    // Rewrites the [livein.<n>] section of `channel` in the file at `path` (other sections kept).
    bool saveLiveIn(const QString &path, int channel, QString *error = nullptr) const;

    QStringList warnings() const { return m_warnings; }
    // The effective configuration as INI (OO§6.1 --print-config); secrets masked.
    QString toIni() const;
    // Every known key with its default and allowed values (--help-config).
    static QString describeKeys();

private:
    bool validate(const QString &key, const QString &value, QString *error) const;
    QMap<QString, QString> m_values;   // effective, "section.key"
    QStringList m_outputOrder;
    QStringList m_warnings;
};

} // namespace obc::renderer
