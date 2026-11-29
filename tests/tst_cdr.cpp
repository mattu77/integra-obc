// CDR reader/writer round trips, id text forms, GIOP framing helpers.
#include "gh/Cdr.h"
#include "gh/GhOperations.h"
#include "gh/Giop.h"

#include <QTest>

using namespace obc::gh;

class TestCdr : public QObject
{
    Q_OBJECT
private slots:
    void alignment();
    void roundTripAllLetters();
    void bigEndianDecode();
    void tolerantPadding();
    void truncation();
    void uuidForms();
    void hubStrings();
    void requestHeader();
    void fragmentFlagFrameSize();
};

void TestCdr::alignment()
{
    CdrWriter w;
    w.writeU8(1);
    w.writeU32(2); // 3 pad bytes
    w.writeU8(3);
    w.writeU16(4); // 1 pad byte
    w.writeU64(5); // pad to 16
    QCOMPARE(w.size(), 24);
    QCOMPARE(w.data().mid(0, 8), QByteArray::fromHex("0100000002000000"));
    const QVector<bool> &pad = w.paddingMask();
    QVERIFY(pad[1] && pad[2] && pad[3] && !pad[4]);
    QVERIFY(pad[9] && !pad[10]);
    QVERIFY(pad[12] && pad[15] && !pad[16]);

    CdrReader r(w.data(), 0, 0, true);
    QCOMPARE(r.readU8(), quint8(1));
    QCOMPARE(r.readU32(), 2u);
    QCOMPARE(r.readU8(), quint8(3));
    QCOMPARE(r.readU16(), quint16(4));
    QCOMPARE(r.readU64(), quint64(5));
    QVERIFY(r.ok());
    QVERIFY(r.atEnd());
}

void TestCdr::roundTripAllLetters()
{
    const GhUuid id = GhUuid::parse(QStringLiteral("<302429AC-F7C9-D145-B1FE3218BECFA514>"));
    QVariantList k = zeroKeywords();
    k[0] = 7;
    k[19] = -3;
    QVariantList name;
    name.append(QVariant(QStringList{QStringLiteral("VizDbServer"), QString()}));
    const Ior ior = Ior::make(QStringLiteral("IDL:Receiver:1.0"), {QStringLiteral("10.0.0.1"), QStringLiteral("192.168.1.2")},
                              4242, QByteArrayLiteral("key"));
    const QVariantList values{-5, -2, true, uuidValue(id), QVariant(qword(0x03010001, 0x01000001)), QVariant(k),
                              QByteArrayLiteral("\x01\x02\x03"), QStringLiteral("zażółć"), QVariant::fromValue(ior),
                              QVariant(name)};
    const char *sig = "lsbUQKOSRN";
    CdrWriter w;
    w.writeU8(0xAA); // misalign on purpose
    QString err;
    QVERIFY2(encodeValues(w, sig, values, &err), qPrintable(err));
    CdrReader r(w.data(), 1, 0, true);
    bool ok = false;
    const QVariantList back = decodeValues(r, sig, &ok);
    QVERIFY(ok);
    QVERIFY(r.atEnd());
    QCOMPARE(back[0].toInt(), -5);
    QCOMPARE(back[1].toInt(), -2);
    QCOMPARE(back[2].toBool(), true);
    QCOMPARE(back[3].value<GhUuid>(), id);
    QCOMPARE(back[4].toList(), qword(0x03010001, 0x01000001));
    QCOMPARE(back[5].toList(), k);
    QCOMPARE(back[6].toByteArray(), QByteArrayLiteral("\x01\x02\x03"));
    // Strings are opaque bytes; OBC sends and reads UTF-8 (gh-corba-write.md §10).
    QCOMPARE(back[7].toString(), QStringLiteral("zażółć"));
    const Ior ior2 = back[8].value<Ior>();
    QCOMPARE(ior2.typeId, ior.typeId);
    QCOMPARE(ior2.iiopProfiles().size(), 2);
    QCOMPARE(ior2.iiopProfiles()[1].host, QStringLiteral("192.168.1.2"));
    QCOMPARE(ior2.iiopProfiles()[1].port, quint16(4242));
    QCOMPARE(ior2.iiopProfiles()[1].objectKey, QByteArrayLiteral("key"));
    QCOMPARE(ior2.iiopProfiles()[1].components.size(), 2);
    QCOMPARE(back[9].toList().value(0).toStringList(), (QStringList{QStringLiteral("VizDbServer"), QString()}));

    // wrong value count
    CdrWriter w2;
    QVERIFY(!encodeValues(w2, "ll", {1}, &err));
}

void TestCdr::bigEndianDecode()
{
    CdrWriter w(false);
    w.writeU16(0x0102);
    w.writeU32(0x03040506);
    w.writeString(QStringLiteral("abc"));
    QCOMPARE(w.data().left(2), QByteArray::fromHex("0102"));
    CdrReader r(w.data(), 0, 0, false);
    QCOMPARE(r.readU16(), quint16(0x0102));
    QCOMPARE(r.readU32(), 0x03040506u);
    QCOMPARE(r.readString(), QStringLiteral("abc"));
    QVERIFY(r.ok());

    // A big-endian reply message parses too.
    CdrWriter m(false);
    m.writeRaw("GIOP");
    m.writeU8(1);
    m.writeU8(2);
    m.writeU8(0);
    m.writeU8(1);
    m.writeU32(16);
    m.writeU32(42);
    m.writeU32(0);
    m.writeU32(0);
    m.writeU32(7);
    m.patchU32(8, quint32(m.size() - 12));
    const GiopMessage g = parseGiop(m.data());
    QVERIFY2(g.valid, qPrintable(g.error));
    QCOMPARE(g.requestId, 42u);
    QCOMPARE(g.body().readI32(), 7);
}

void TestCdr::tolerantPadding()
{
    // Non-zero padding (leftover memory in the original's messages) is skipped.
    const QByteArray b = QByteArray::fromHex("01c8c8c8" "05000000" "61626364" "00" "2f" "0700");
    CdrReader r(b, 0, 0, true);
    QCOMPARE(r.readU8(), quint8(1));
    QCOMPARE(r.readString(), QStringLiteral("abcd"));
    QCOMPARE(r.readU16(), quint16(7));
    QVERIFY(r.ok());
}

void TestCdr::truncation()
{
    const QByteArray b = QByteArray::fromHex("ff000000" "6162");
    CdrReader r(b, 0, 0, true);
    r.readString();
    QVERIFY(!r.ok());
    CdrReader r2(QByteArray::fromHex("0100"), 0, 0, true);
    r2.readU32();
    QVERIFY(!r2.ok());
    BlobReader br(QByteArray::fromHex("05000000616263"));
    br.lstring();
    QVERIFY(!br.ok());
}

void TestCdr::uuidForms()
{
    const QByteArray wire = QByteArray::fromHex("ac292430c9f745d1b1fe3218becfa514");
    const GhUuid u = GhUuid::fromWire(wire);
    QCOMPARE(u.toEngineString(), QStringLiteral("<302429AC-F7C9-D145-B1FE3218BECFA514>"));
    QCOMPARE(u.toEngineString(false), QStringLiteral("302429AC-F7C9-D145-B1FE3218BECFA514"));
    QCOMPARE(u.toCallbackHex(), QStringLiteral("AC292430C9F745D1B1FE3218BECFA514"));
    QCOMPARE(u.toHex(), QStringLiteral("ac292430c9f745d1b1fe3218becfa514"));
    bool ok = false;
    QCOMPARE(GhUuid::parse(QStringLiteral("<302429AC-F7C9-D145-B1FE3218BECFA514>"), &ok), u);
    QVERIFY(ok);
    QCOMPARE(GhUuid::parse(QStringLiteral("{302429ac-f7c9-d145-b1fe3218becfa514}")), u);
    QCOMPARE(GhUuid::parse(QStringLiteral("302429AC-F7C9-D145-B1FE-3218BECFA514")), u);
    QCOMPARE(GhUuid::parse(QStringLiteral("AC292430C9F745D1B1FE3218BECFA514")), u);
    GhUuid::parse(QStringLiteral("nope"), &ok);
    QVERIFY(!ok);
    QVERIFY(GhUuid().isNull());
    QCOMPARE(GhUuid().toEngineString(), QStringLiteral("<00000000-0000-0000-0000000000000000>"));
    // Random ids: version 4 in the engine text form, never null, all different.
    const GhUuid r1 = GhUuid::createRandom();
    const GhUuid r2 = GhUuid::createRandom();
    QVERIFY(!r1.isNull());
    QVERIFY(r1 != r2);
    QCOMPARE(r1.toEngineString(false).at(14), QLatin1Char('4'));
    QCOMPARE(GhUuid::parse(r1.toEngineString()), r1);
}

void TestCdr::hubStrings()
{
    // W§10: UTF-8 both ways, Latin-1 fallback for invalid sequences.
    QCOMPARE(hubBytes(QStringLiteral("łódź")), QByteArray("\xc5\x82\xc3\xb3\x64\xc5\xba"));
    QCOMPARE(hubText(QByteArray("\xc5\x82\xc3\xb3\x64\xc5\xba")), QStringLiteral("łódź"));
    QCOMPARE(hubText(QByteArray("f\xf3o")), QStringLiteral("fóo"));
    // A QByteArray value of letter S is sent unchanged.
    CdrWriter w;
    QVERIFY(encodeValues(w, "S", {QByteArray("a\xf3")}));
    QCOMPARE(w.data(), QByteArray("\x03\0\0\0a\xf3\0", 7));
    CdrReader r(w.data(), 0, 0, true);
    QCOMPARE(decodeValues(r, "S").value(0).toString(), QStringLiteral("aó"));
}

void TestCdr::requestHeader()
{
    const EncodedMessage m = encodeRequest(6, true, QByteArrayLiteral("NameService"), QStringLiteral("_is_a"),
                                           {makeCodeSetsContext()},
                                           [](CdrWriter &w) { w.writeString(QStringLiteral("x")); });
    const GiopMessage g = parseGiop(m.bytes);
    QVERIFY(g.valid);
    QCOMPARE(g.type, GiopMsgType::Request);
    QCOMPARE(g.requestId, 6u);
    QVERIFY(g.responseExpected());
    QCOMPARE(g.objectKey, QByteArrayLiteral("NameService"));
    QCOMPARE(g.operation, QStringLiteral("_is_a"));
    QCOMPARE(g.contexts.size(), 1);
    QCOMPARE(g.bodyOffset % 8, 0);
    QCOMPARE(g.body().readString(), QStringLiteral("x"));

    // Empty body: no trailing padding.
    const EncodedMessage e = encodeRequest(1, false, QByteArrayLiteral("k"), QStringLiteral("Ping"), {}, {});
    const GiopMessage ge = parseGiop(e.bytes);
    QVERIFY(ge.valid);
    QCOMPARE(ge.bodyOffset, int(e.bytes.size()));
    QVERIFY(!ge.responseExpected());
}

void TestCdr::fragmentFlagFrameSize()
{
    QByteArray b = encodeReply(2, 0, {}, [](CdrWriter &w) { w.writeU32(1); }).bytes;
    QCOMPARE(giopFrameSize(b.left(5)), qint64(0));
    QCOMPARE(giopFrameSize(b), qint64(b.size()));
    QCOMPARE(giopFrameSize(QByteArray("HTTP/1.1 200 OK\r\n")), qint64(-1));
}

QTEST_MAIN(TestCdr)
#include "tst_cdr.moc"
