#include "engine/ReplyParser.h"

#include <QTest>

using obc::EngineError;
using obc::ReplyParser;
using obc::ReplyValue;

class TestReplyParser : public QObject
{
    Q_OBJECT
private slots:
    void bareWords()
    {
        const auto v = ReplyParser::parse(u"1920 1080");
        QCOMPARE(v.size(), 2);
        QCOMPARE(v[0].kind, ReplyValue::Kind::Word);
        QCOMPARE(v[0].toInt(), 1920);
        QCOMPARE(v[1].toString(), QStringLiteral("1080"));
    }

    void emptyAndWhitespace()
    {
        QVERIFY(ReplyParser::parse(u"").isEmpty());
        QVERIFY(ReplyParser::parse(u"  \n\t ").isEmpty());
    }

    void quotedStrings()
    {
        const auto v = ReplyParser::parse(u"CONNECTED \"Admin\" VizDbServer 127.0.0.1 19396 15");
        QCOMPARE(v.size(), 6);
        QCOMPARE(v[1].kind, ReplyValue::Kind::Quoted);
        QCOMPARE(v[1].toString(), QStringLiteral("Admin"));
        QCOMPARE(v[4].toInt(), 19396);

        const auto e = ReplyParser::parse(u"\"a \\\"b\\\" c\\\\d\" \"\"");
        QCOMPARE(e.size(), 2);
        QCOMPARE(e[0].toString(), QStringLiteral("a \"b\" c\\d"));
        QCOMPARE(e[1].kind, ReplyValue::Kind::Quoted);
        QVERIFY(e[1].toString().isEmpty());
    }

    void nestedBraces()
    {
        const QString s = QStringLiteral("{{1} {{{CTRL} {Q}} {{} {0x1B}}} {Go Off Air or Return to Workspace Panel}} "
                                         "{{2} {{{CTRL} {F}}} {Toggle Full-Screen VGA Preview}}");
        const auto v = ReplyParser::parse(s);
        QCOMPARE(v.size(), 2);
        const ReplyValue &first = v[0];
        QVERIFY(first.isList());
        QCOMPARE(first.size(), 3);
        QCOMPARE(first[0].toString(), QStringLiteral("1"));
        QCOMPARE(first[2].toString(), QStringLiteral("Go Off Air or Return to Workspace Panel"));
        const ReplyValue &keys = first[1];
        QCOMPARE(keys.size(), 2);
        QCOMPARE(keys[0][0].toString(), QStringLiteral("CTRL"));
        QCOMPARE(keys[0][1].toString(), QStringLiteral("Q"));
        QCOMPARE(keys[1][0].toString(), QString()); // {} modifier
        QVERIFY(keys[1][0].isList());
        QCOMPARE(keys[1][1].toString(), QStringLiteral("0x1B"));
    }

    void emptyGroupsAndAdjacency()
    {
        // IMAGE GET_BUILT_IN_GROUPS: groups without whitespace in between.
        const auto v = ReplyParser::parse(u"{BUILT_IN*IMAGE*LIVE1 {Live Channels} {}}{BUILT_IN*IMAGE*LIVE2 {Live Channels} {}}");
        QCOMPARE(v.size(), 2);
        QCOMPARE(v[1][0].toString(), QStringLiteral("BUILT_IN*IMAGE*LIVE2"));
        QCOMPARE(v[1][1].toString(), QStringLiteral("Live Channels"));
        QVERIFY(v[1][2].isList());
        QCOMPARE(v[1][2].size(), 0);

        const auto o = ReplyParser::parse(u"{ 1 SCENE #3161 #3161 { } { } #3161 }\n");
        QCOMPARE(o.size(), 1);
        QCOMPARE(o[0].size(), 7);
        QCOMPARE(o[0][4].size(), 0);
        QCOMPARE(o[0][6].toString(), QStringLiteral("#3161"));
    }

    void quotesInsideBraces()
    {
        const auto v = ReplyParser::parse(u"{ALPHA \"Alpha\" \"\" { V3 V4} 1} {BUILT_IN*GEOM*QUAD \"Quad\" \"GEOM\" { V4} 1}");
        QCOMPARE(v.size(), 2);
        QCOMPARE(v[0][1].toString(), QStringLiteral("Alpha"));
        QCOMPARE(v[0][2].kind, ReplyValue::Kind::Quoted);
        QCOMPARE(v[0][3].toStringList(), (QStringList{QStringLiteral("V3"), QStringLiteral("V4")}));
        QCOMPARE(v[1][2].toString(), QStringLiteral("GEOM"));
        QCOMPARE(v[1][4].toInt(), 1);
    }

    void listRawText()
    {
        const auto v = ReplyParser::parse(u"{ a {b c} }");
        QCOMPARE(v[0].text, QStringLiteral(" a {b c} "));
        QCOMPARE(v[0].toString(), QStringLiteral("a {b c}"));
    }

    void sceneTreeRow()
    {
        const auto v = ReplyParser::parse(
            u" {1 4114 Rectangle -1 0 {1 0 #4114*TRANSFORMATION GEOM*#4127 IMAGE*#4144 #4114*FUNCTION*SoftClip}}");
        QCOMPARE(v.size(), 1);
        const ReplyValue &row = v[0];
        QCOMPARE(row.size(), 6);
        QCOMPARE(row[1].toInt(), 4114);
        QCOMPARE(row[2].toString(), QStringLiteral("Rectangle"));
        QCOMPARE(row[3].toInt(), -1);
        QCOMPARE(row[5].size(), 6);
        QCOMPARE(row[5][5].toString(), QStringLiteral("#4114*FUNCTION*SoftClip"));
    }

    void truncatedInput()
    {
        bool complete = true;
        const auto v = ReplyParser::parse(u"{a b} {c {d", &complete);
        QVERIFY(!complete);
        QCOMPARE(v.size(), 2);
        QVERIFY(v[0].complete);
        QVERIFY(!v[1].complete);
        QCOMPARE(v[1][0].toString(), QStringLiteral("c"));
        QCOMPARE(v[1][1][0].toString(), QStringLiteral("d"));

        complete = true;
        const auto q = ReplyParser::parse(u"\"open", &complete);
        QVERIFY(!complete);
        QCOMPARE(q[0].toString(), QStringLiteral("open"));
    }

    void outOfRangeIsEmpty()
    {
        const auto v = ReplyParser::parse(u"{a}");
        QVERIFY(v[0][5].isEmpty());
        QVERIFY(v[0][5][2].isEmpty());
    }

    void strayClosingBrace()
    {
        const auto v = ReplyParser::parse(u"a } b");
        QCOMPARE(v.size(), 3);
        QCOMPARE(v[1].toString(), QStringLiteral("}"));
    }

    void words()
    {
        QCOMPARE(ReplyParser::words(u"{v2 Free Viz Artist} 3117493"),
                 (QStringList{QStringLiteral("v2 Free Viz Artist"), QStringLiteral("3117493")}));
    }

    void quoteArgument()
    {
        QCOMPARE(ReplyParser::quote(QStringLiteral("#3161")), QStringLiteral("#3161"));
        QCOMPARE(ReplyParser::quote(QString()), QStringLiteral("\"\""));
        QCOMPARE(ReplyParser::quote(QStringLiteral("a b")), QStringLiteral("\"a b\""));
        QCOMPARE(ReplyParser::quote(QStringLiteral("say \"hi\"")), QStringLiteral("\"say \\\"hi\\\"\""));
        // round trip
        const QString orig = QStringLiteral("x \"y\" \\z");
        QCOMPARE(ReplyParser::parse(ReplyParser::quote(orig))[0].toString(), orig);
    }

    void errorReplies()
    {
        auto e = EngineError::parse(u"ERROR <FOOBAR GET > : invalid command FOOBAR");
        QVERIFY(e.has_value());
        QCOMPARE(e->command, QStringLiteral("FOOBAR GET"));
        QCOMPARE(e->reason, QStringLiteral("invalid command FOOBAR"));

        e = EngineError::parse(u"ERROR <#999999*UUID GET > : Property #%1 has not been intialized, or it is invalid location");
        QVERIFY(e.has_value());
        QCOMPARE(e->command, QStringLiteral("#999999*UUID GET"));
        QVERIFY(e->reason.startsWith(QLatin1String("Property")));

        e = EngineError::parse(u"ERROR <SCENE*X SET 1> : the command is not allowed in this mode");
        QVERIFY(e.has_value());
        QCOMPARE(e->reason, QStringLiteral("the command is not allowed in this mode"));

        QVERIFY(!EngineError::parse(u"Version: 5.3.0.60024").has_value());
        QVERIFY(!EngineError::parse(u"ERRORS 0").has_value());
        QVERIFY(!EngineError::parse(u"").has_value());
    }
};

QTEST_GUILESS_MAIN(TestReplyParser)
#include "tst_replyparser.moc"
