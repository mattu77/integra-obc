// obcscript lexer (specs/script/language.md VL§1–§2, gate A17): token kinds,
// exact positions (errors are reported after the offending token, VL§11.2),
// two-word keywords, numbers, strings, comments and the lexical errors.
#include "script/Lexer.h"

#include <QTest>

using namespace obc::vs;

namespace {

QList<Token> lex(const QByteArray &src, QByteArray *error = nullptr, Pos *errorPos = nullptr)
{
    QList<Token> out;
    Lexer l(src);
    try {
        for (;;) {
            Token t = l.next();
            out << t;
            if (t.kind == Tok::Eof)
                break;
        }
    } catch (const CompileError &e) {
        if (error)
            *error = e.message;
        if (errorPos)
            *errorPos = e.pos;
    }
    return out;
}

QList<Tok> kinds(const QList<Token> &t)
{
    QList<Tok> k;
    for (const Token &x : t)
        k << x.kind;
    return k;
}

} // namespace

class TestScriptLexer : public QObject
{
    Q_OBJECT
private slots:
    void positions()
    {
        // Columns are 1-based, a tab is one column; `end` is just after the token.
        const QList<Token> t = lex("dim x\n\tx = 12");
        QCOMPARE(kinds(t), (QList<Tok>{Tok::Dim, Tok::Ident, Tok::Newline, Tok::Ident, Tok::Eq, Tok::Int, Tok::Eof}));
        QCOMPARE(t[1].start.col, 5);
        QCOMPARE(t[1].end.col, 6);
        QCOMPARE(t[3].start.line, 2);
        QCOMPARE(t[3].start.col, 2);
        QCOMPARE(t[5].ival, 12);
        QCOMPARE(t[5].end.col, 8);
    }

    void twoWordKeywords()
    {
        QCOMPARE(kinds(lex("End Sub\nend   function\nEXIT for\nselect case\ncase else\nfor each\nend if")),
                 (QList<Tok>{Tok::EndSub, Tok::Newline, Tok::EndFunction, Tok::Newline, Tok::ExitFor, Tok::Newline, Tok::SelectCase,
                             Tok::Newline, Tok::CaseElse, Tok::Newline, Tok::ForEach, Tok::Newline, Tok::EndIf2, Tok::Eof}));
        // `End` before something else stays one word.
        QCOMPARE(kinds(lex("end x")), (QList<Tok>{Tok::End, Tok::Ident, Tok::Eof}));
        // Case-insensitive keywords keep their spelling.
        const QList<Token> t = lex("DIM");
        QCOMPARE(t[0].kind, Tok::Dim);
        QCOMPARE(t[0].text, QByteArray("DIM"));
    }

    void numbers()
    {
        const QList<Token> t = lex("1 2.5 .5 1e3 2E-2 99999999999");
        QCOMPARE(kinds(t), (QList<Tok>{Tok::Int, Tok::Double, Tok::Double, Tok::Double, Tok::Double, Tok::Int, Tok::Eof}));
        QCOMPARE(t[1].dval, 2.5);
        QCOMPARE(t[2].dval, 0.5);
        QCOMPARE(t[3].dval, 1000.0);
        QCOMPARE(t[4].dval, 0.02);
        QCOMPARE(t[5].ival, 2147483647); // VL§2.2: saturates
        // "1." is an Int and a dot (member access on a literal is a parse error later).
        QCOMPARE(kinds(lex("1.")), (QList<Tok>{Tok::Int, Tok::Dot, Tok::Eof}));
    }

    void strings()
    {
        const QList<Token> t = lex("\"a\\\"b\" \"\"");
        QCOMPARE(t[0].kind, Tok::String);
        QCOMPARE(t[0].text, QByteArray("a\"b"));
        QCOMPARE(t[1].text, QByteArray());
        QCOMPARE(t[0].end.col, 7);
    }

    void comments()
    {
        QCOMPARE(kinds(lex("x ' comment\ny Rem more\nz")),
                 (QList<Tok>{Tok::Ident, Tok::Newline, Tok::Ident, Tok::Newline, Tok::Ident, Tok::Eof}));
    }

    void operators()
    {
        QCOMPARE(kinds(lex("+= -= *= /= &= <<= >>= <> <= >= == << >> & ^ \\")),
                 (QList<Tok>{Tok::PlusEq, Tok::MinusEq, Tok::StarEq, Tok::SlashEq, Tok::AmpEq, Tok::ShlEq, Tok::ShrEq, Tok::Ne, Tok::Le, Tok::Ge,
                             Tok::EqEq, Tok::Shl, Tok::Shr, Tok::Amp, Tok::Caret, Tok::Backslash, Tok::Eof}));
        // A character that starts no token.
        const QList<Token> t = lex("a : b");
        QCOMPARE(t[1].kind, Tok::Unknown);
        QCOMPARE(t[1].text, QByteArray(":"));
    }

    void errors_data()
    {
        QTest::addColumn<QByteArray>("src");
        QTest::addColumn<QByteArray>("message");
        QTest::addColumn<int>("line");
        QTest::addColumn<int>("col");
        QTest::newRow("unterminated") << QByteArray("x = \"abc") << QByteArray("Unterminated string literal.") << 1 << 9;
        QTest::newRow("number") << QByteArray("x = 12ab") << QByteArray("Invalid number format.") << 1 << 7;
        QTest::newRow("hex") << QByteArray("x = &H10") << QByteArray("invalid operator") << 1 << 6;
    }

    void errors()
    {
        QFETCH(QByteArray, src);
        QFETCH(QByteArray, message);
        QFETCH(int, line);
        QFETCH(int, col);
        QByteArray e;
        Pos p;
        lex(src, &e, &p);
        QCOMPARE(e, message);
        QCOMPARE(p.line, line);
        QCOMPARE(p.col, col);
    }
};

QTEST_GUILESS_MAIN(TestScriptLexer)
#include "tst_script_lexer.moc"
