// The editor's update check (src/app/UpdateCheck): version comparison and the
// reading of the releases answer. No network.
#include "UpdateCheck.h"

#include <QtTest>

using obc::UpdateCheck;

class TestUpdateCheck : public QObject
{
    Q_OBJECT
private slots:
    void versions()
    {
        QVERIFY(UpdateCheck::isNewer(QStringLiteral("0.1.10"), QStringLiteral("0.1.9")));
        QVERIFY(UpdateCheck::isNewer(QStringLiteral("v0.2"), QStringLiteral("0.1.10")));
        QVERIFY(UpdateCheck::isNewer(QStringLiteral("1.0.0.1"), QStringLiteral("1.0")));
        QVERIFY(!UpdateCheck::isNewer(QStringLiteral("0.1.10"), QStringLiteral("0.1.10")));
        QVERIFY(!UpdateCheck::isNewer(QStringLiteral("0.1"), QStringLiteral("0.1.0")));
        QVERIFY(!UpdateCheck::isNewer(QStringLiteral("0.1.9"), QStringLiteral("0.1.10")));
    }
    void answer()
    {
        const QByteArray json = "{\"tag_name\":\"v0.1.11\",\"html_url\":\"https://github.com/mattu77/integra-obc/releases/tag/v0.1.11\",\"name\":\"x\"}";
        UpdateCheck::Result r = UpdateCheck::parse(json, QStringLiteral("0.1.10"));
        QVERIFY(r.ok && r.newer);
        QCOMPARE(r.release.version, QStringLiteral("0.1.11"));
        QCOMPARE(r.release.page, QStringLiteral("https://github.com/mattu77/integra-obc/releases/tag/v0.1.11"));
        r = UpdateCheck::parse(json, QStringLiteral("0.1.11"));
        QVERIFY(r.ok && !r.newer);
        r = UpdateCheck::parse(json, QStringLiteral("0.2.0"));
        QVERIFY(r.ok && !r.newer);
        // A link that is not one of the project's release pages is not offered.
        r = UpdateCheck::parse("{\"tag_name\":\"v9.0\",\"html_url\":\"https://example.org/x\"}", QStringLiteral("0.1.10"));
        QVERIFY(r.ok && r.newer);
        QCOMPARE(r.release.page, QStringLiteral("https://github.com/mattu77/integra-obc/releases"));
        // Not a release answer (an error object, an empty body).
        QVERIFY(!UpdateCheck::parse("{\"message\":\"Not Found\"}", QStringLiteral("0.1.10")).ok);
        QVERIFY(!UpdateCheck::parse(QByteArray(), QStringLiteral("0.1.10")).ok);
    }
    void startupSwitch()
    {
        QVERIFY(UpdateCheck::startupEnabled()); // on by default
        UpdateCheck::setStartupEnabled(false);
        QVERIFY(!UpdateCheck::startupEnabled());
        UpdateCheck::setStartupEnabled(true);
        QVERIFY(UpdateCheck::startupEnabled());
    }
};

QTEST_MAIN(TestUpdateCheck)
#include "tst_update_check.moc"
