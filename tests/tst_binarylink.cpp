#include "engine/BinaryLink.h"

#include <QBuffer>
#include <QHostAddress>
#include <QImage>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>
#include <QtEndian>

using obc::BinaryLink;

namespace {

QByteArray makePng(int w, int h)
{
    QImage img(w, h, QImage::Format_ARGB32);
    img.fill(Qt::red);
    QByteArray png;
    QBuffer buf(&png);
    buf.open(QIODevice::WriteOnly);
    img.save(&buf, "PNG");
    return png;
}

QByteArray frame(quint32 id, const QByteArray &payload)
{
    QByteArray out(8, '\0');
    qToLittleEndian<quint32>(id, out.data());
    qToLittleEndian<quint32>(quint32(payload.size()), out.data() + 4);
    return out + payload;
}

QByteArray iconPayload(const QByteArray &png)
{
    QByteArray p = BinaryLink::iconPrefix();
    QByteArray n(2, '\0');
    qToBigEndian<quint16>(quint16(png.size()), n.data());
    return p + n + png;
}

// Minimal fake of the binary port: answers GET_ICON_PNG with a generated PNG.
class FakeBinaryEngine : public QObject
{
public:
    bool split = false;
    QStringList received;

    FakeBinaryEngine()
    {
        server.listen(QHostAddress::LocalHost);
        connect(&server, &QTcpServer::newConnection, this, [this] {
            QTcpSocket *s = server.nextPendingConnection();
            connect(s, &QTcpSocket::readyRead, this, [this, s] { onRead(s); });
        });
    }
    quint16 port() const { return server.serverPort(); }

private:
    void onRead(QTcpSocket *s)
    {
        buffer.append(s->readAll());
        QByteArray out;
        qsizetype nul;
        while ((nul = buffer.indexOf('\0')) >= 0) {
            const QString line = QString::fromLatin1(buffer.left(nul));
            buffer.remove(0, nul + 1);
            received << line;
            const QStringList w = line.split(u' ');
            const quint32 id = w.value(0).toUInt();
            const int size = w.value(3).toInt();
            out += frame(id, iconPayload(makePng(size, size)));
        }
        if (!split) {
            s->write(out);
            return;
        }
        // Write in small pieces to exercise reassembly.
        for (qsizetype i = 0; i < out.size(); i += 5) {
            s->write(out.mid(i, 5));
            s->flush();
            s->waitForBytesWritten(100);
        }
    }

    QTcpServer server;
    QByteArray buffer;
};

} // namespace

class TestBinaryLink : public QObject
{
    Q_OBJECT
private slots:
    void extractObservedLayout()
    {
        // Observed: id 1, length 3073 = 7 prefix + 2 + 3064 PNG bytes.
        QByteArray png(3064, 'x');
        png.replace(0, 8, QByteArray::fromHex("89504e470d0a1a0a"));
        const QByteArray payload = iconPayload(png);
        QCOMPARE(payload.size(), 3073);
        QString err;
        QCOMPARE(BinaryLink::extractIconPng(payload, &err), png);
        QVERIFY(err.isEmpty());
    }

    void extractRejectsBadHeader()
    {
        QString err;
        QVERIFY(BinaryLink::extractIconPng(QByteArray("garbage!!!"), &err).isEmpty());
        QVERIFY(!err.isEmpty());

        // Truncated PNG length.
        QByteArray p = BinaryLink::iconPrefix() + QByteArray::fromHex("0100") + QByteArray(10, 'a');
        QVERIFY(BinaryLink::extractIconPng(p, &err).isEmpty());
        QCOMPARE(err, QStringLiteral("truncated icon payload"));
    }

    void requestIcons_data()
    {
        QTest::addColumn<bool>("split");
        QTest::newRow("whole") << false;
        QTest::newRow("split") << true;
    }

    void requestIcons()
    {
        QFETCH(bool, split);
        FakeBinaryEngine fake;
        fake.split = split;
        BinaryLink link;
        QSignalSpy spy(&link, &BinaryLink::connected);
        link.connectToEngine(QStringLiteral("127.0.0.1"), fake.port());
        QVERIFY(spy.wait(3000));

        QList<QSize> sizes;
        int done = 0;
        for (int s : {16, 32, 64}) {
            link.requestIconPng(QStringLiteral("BUILT_IN*GEOM*QUAD"), s, s, this,
                                [&](const QByteArray &png, const QString &error) {
                                    QVERIFY2(error.isEmpty(), qPrintable(error));
                                    QImage img;
                                    QVERIFY(img.loadFromData(png, "PNG"));
                                    sizes << img.size();
                                    ++done;
                                });
        }
        QTRY_COMPARE_WITH_TIMEOUT(done, 3, 5000);
        QCOMPARE(sizes, (QList<QSize>{QSize(16, 16), QSize(32, 32), QSize(64, 64)}));
        QCOMPARE(fake.received.first(), QStringLiteral("1 GET_ICON_PNG BUILT_IN*GEOM*QUAD 16 16"));
    }

    void notConnectedFails()
    {
        BinaryLink link;
        bool called = false;
        link.requestIconPng(QStringLiteral("ALPHA"), 64, 64, this, [&](const QByteArray &png, const QString &error) {
            QVERIFY(png.isEmpty());
            QVERIFY(!error.isEmpty());
            called = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(called, 1000);
    }
};

QTEST_GUILESS_MAIN(TestBinaryLink)
#include "tst_binarylink.moc"
