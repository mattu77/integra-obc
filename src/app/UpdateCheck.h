// Looks up the latest published release of Integra OBC (the public GitHub
// repository) and tells whether it is newer than this build. One HTTPS GET of
// the releases API; nothing about the user or the machine is sent.
#pragma once

#include <QObject>
#include <QString>

class QNetworkAccessManager;
class QWidget;

namespace obc {

class UpdateCheck : public QObject
{
    Q_OBJECT
public:
    struct Release {
        QString version; // "0.1.11" (the tag without its "v")
        QString page;    // the release page
    };
    struct Result {
        bool ok = false;
        bool newer = false; // the release is newer than this build
        Release release;
        QString error;
    };

    explicit UpdateCheck(QObject *parent = nullptr);
    // Asks once; finished() follows (also on failure). A second call while one runs does nothing.
    void start();

    // Whether the start-up check runs (settings "updates/checkOnStartup", on by default).
    static bool startupEnabled();
    static void setStartupEnabled(bool on);
    // The start-up check: silent unless a newer release exists, then a message with
    // "Download", "Dismiss" and "Don't show again" (which turns the start-up check off).
    static void runAtStartup(QWidget *window);

    // a > b for dotted numeric versions ("0.1.10" > "0.1.9"; a leading "v" is ignored).
    static bool isNewer(const QString &a, const QString &b);
    // The answer of the releases API ("…/releases/latest").
    static Result parse(const QByteArray &json, const QString &current);

signals:
    void finished(const obc::UpdateCheck::Result &result);

private:
    QNetworkAccessManager *m_net = nullptr;
    bool m_running = false;
};

} // namespace obc
