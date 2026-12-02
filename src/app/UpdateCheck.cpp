#include "UpdateCheck.h"

#include <QDesktopServices>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPushButton>
#include <QSettings>
#include <QUrl>

namespace obc {

namespace {
const char kLatest[] = "https://api.github.com/repos/mattu77/integra-obc/releases/latest";
const char kReleases[] = "https://github.com/mattu77/integra-obc/releases";
const char kStartupKey[] = "updates/checkOnStartup";

QList<int> numbers(QString v)
{
    if (v.startsWith(u'v') || v.startsWith(u'V'))
        v.remove(0, 1);
    QList<int> out;
    for (const QString &part : v.split(u'.')) {
        // "10-rc1" counts as 10.
        int n = 0, i = 0;
        while (i < part.size() && part[i].isDigit())
            n = n * 10 + part[i++].digitValue();
        out << n;
    }
    return out;
}
} // namespace

UpdateCheck::UpdateCheck(QObject *parent) : QObject(parent) {}

bool UpdateCheck::isNewer(const QString &a, const QString &b)
{
    const QList<int> x = numbers(a), y = numbers(b);
    for (int i = 0; i < qMax(x.size(), y.size()); ++i) {
        const int l = x.value(i, 0), r = y.value(i, 0);
        if (l != r)
            return l > r;
    }
    return false;
}

UpdateCheck::Result UpdateCheck::parse(const QByteArray &json, const QString &current)
{
    Result r;
    const QJsonObject o = QJsonDocument::fromJson(json).object();
    QString tag = o.value(QLatin1String("tag_name")).toString();
    if (tag.startsWith(u'v') || tag.startsWith(u'V'))
        tag.remove(0, 1);
    if (tag.isEmpty() || !tag[0].isDigit()) {
        r.error = tr("The answer names no release.");
        return r;
    }
    r.ok = true;
    r.release.version = tag;
    // Only a page of the project's own releases is offered as a link.
    const QString page = o.value(QLatin1String("html_url")).toString();
    r.release.page = page.startsWith(QLatin1String(kReleases)) ? page : QLatin1String(kReleases);
    r.newer = isNewer(tag, current);
    return r;
}

void UpdateCheck::start()
{
    if (m_running)
        return;
    m_running = true;
    if (!m_net)
        m_net = new QNetworkAccessManager(this);
    QNetworkRequest request{QUrl(QLatin1String(kLatest))};
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("integra-obc-editor"));
    request.setRawHeader("Accept", "application/vnd.github+json");
    request.setTransferTimeout(10000);
    QNetworkReply *reply = m_net->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        m_running = false;
        Result r;
        if (reply->error() != QNetworkReply::NoError)
            r.error = reply->errorString();
        else
            r = parse(reply->readAll(), QStringLiteral(OBC_VERSION));
        emit finished(r);
    });
}

bool UpdateCheck::startupEnabled()
{
    return QSettings().value(QLatin1String(kStartupKey), true).toBool();
}

void UpdateCheck::setStartupEnabled(bool on)
{
    QSettings().setValue(QLatin1String(kStartupKey), on);
}

void UpdateCheck::runAtStartup(QWidget *window)
{
    if (!startupEnabled())
        return;
    auto *check = new UpdateCheck(window);
    connect(check, &UpdateCheck::finished, window, [window, check](const Result &r) {
        check->deleteLater();
        if (!r.ok || !r.newer)
            return; // silent: no network, or nothing new
        auto *box = new QMessageBox(window);
        box->setObjectName(QStringLiteral("updateAvailable"));
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->setWindowTitle(tr("Update available"));
        box->setIcon(QMessageBox::Information);
        box->setText(tr("Integra OBC %1 is available.").arg(r.release.version));
        box->setInformativeText(tr("You have version %1.").arg(QStringLiteral(OBC_VERSION)));
        QPushButton *download = box->addButton(tr("Download"), QMessageBox::AcceptRole);
        QPushButton *never = box->addButton(tr("Don't show again"), QMessageBox::DestructiveRole);
        QPushButton *dismiss = box->addButton(tr("Dismiss"), QMessageBox::RejectRole);
        box->setDefaultButton(dismiss);
        box->setEscapeButton(dismiss);
        const QString page = r.release.page;
        connect(box, &QMessageBox::buttonClicked, box, [box, download, never, page](QAbstractButton *b) {
            if (b == download)
                QDesktopServices::openUrl(QUrl(page));
            else if (b == never)
                setStartupEnabled(false);
        });
        box->setModal(false); // the editor stays usable under it
        box->show();
    });
    check->start();
}

} // namespace obc
