// V4 text, milestone M2 on the renderer's side (specs/render/text-v4.md TV§3.5, §4.4, §11
// items 9–10): the font library commands, the properties of a font face object, the face list
// of a text read from the asset database, and what a text does whose face or font file is not
// there, or whose face lacks a character. Synthetic scenes on a memory store; the only font is
// the free DejaVu Sans, imported by OBC's own font import.
#include "TextV4TestUtil.h"
#include <QRegularExpression>

using namespace obc;
using namespace obc::tv4;

class TstTextV4Faces : public QObject
{
    Q_OBJECT

    QString m_font, m_bold;

    // The Viz Engine font import (AD§5.5): the face uuid of the first face.
    static QString import(Session &s, const QString &file)
    {
        const QString t = s.payload(QStringLiteral("IMPORTER*TASKS NEW \"%1\"").arg(file));
        s.payload(t + QStringLiteral("*DB_LOCATION SET \"/Fonts\""));
        const QString r = s.payload(t + QStringLiteral(" START"));
        return r.endsWith(QLatin1String("\t[NEW_IMPORTED]")) ? r.section(u'\t', 0, 0) : QString();
    }
    static QStringList rowsOf(const QString &payload) { return payload.split(u'\n', Qt::SkipEmptyParts); }

private slots:
    void initTestCase()
    {
        m_font = dejaVuPath();
        if (m_font.isEmpty())
            QSKIP("DejaVu Sans not installed");
        m_bold = QString(m_font).replace(QLatin1String("DejaVuSans.ttf"), QLatin1String("DejaVuSans-Bold.ttf"));
        if (!QFile::exists(m_bold))
            m_bold.clear();
    }

    // TV§3.5: FONT_LIBRARY UPDATE / CLEAR, FONT_LIBRARY*FONT_FACE SEARCH / LIST / LOAD_ALL.
    void fontLibrary()
    {
        Session s;
        const QString search = QStringLiteral("FONT_LIBRARY*FONT_FACE SEARCH \"\" \"\"");
        QCOMPARE(s.payload(search), QString());
        // An import of this renderer is in the library at once.
        const QString book = import(s, m_font);
        QVERIFY(!book.isEmpty());
        QStringList rows = rowsOf(s.payload(search));
        QCOMPARE(int(rows.size()), 1);
        QStringList c = rows[0].split(u'\t');
        QCOMPARE(int(c.size()), 6);
        QCOMPARE(c[0], book);
        QCOMPARE(c[1], QStringLiteral("DejaVu Sans"));
        QCOMPARE(c[2], QStringLiteral("Book"));
        QVERIFY(c[3].startsWith(u'<') && c[3].endsWith(u'>') && c[3] != book);
        QCOMPARE(c[4], QStringLiteral("DejaVuSans[ttf]"));
        QVERIFY(QRegularExpression(QStringLiteral("^[0-9A-F]{32}$")).match(c[5]).hasMatch());
        const QString bookFile = c[3];

        // A face that reaches the database another way is listed after UPDATE, not before.
        const QString other = addFace(*s.store, "Other Family", m_font);
        QVERIFY(!other.isEmpty());
        QCOMPARE(int(rowsOf(s.payload(search)).size()), 1);
        QCOMPARE(s.run(QStringLiteral("FONT_LIBRARY UPDATE")), QString());
        rows = rowsOf(s.payload(search));
        QCOMPARE(int(rows.size()), 2);
        QString otherFile;
        for (const QString &r : std::as_const(rows))
            if (r.section(u'\t', 0, 0) == other) {
                QCOMPARE(r.section(u'\t', 1, 2), QStringLiteral("Other Family\tBook"));
                otherFile = r.section(u'\t', 3, 3);
            }
        QVERIFY(!otherFile.isEmpty());
        // The filters: parts of family and style, without regard to case.
        QCOMPARE(int(rowsOf(s.payload(QStringLiteral("FONT_LIBRARY*FONT_FACE SEARCH \"other\" \"\""))).size()), 1);
        QCOMPARE(int(rowsOf(s.payload(QStringLiteral("FONT_LIBRARY*FONT_FACE SEARCH \"\" \"BOOK\""))).size()), 2);
        QCOMPARE(s.payload(QStringLiteral("FONT_LIBRARY*FONT_FACE SEARCH \"\" \"Bold\"")), QString());

        // LIST: the faces of the given font files.
        const QString list = QStringLiteral("FONT_LIBRARY*FONT_FACE LIST ");
        QCOMPARE(rowsOf(s.payload(list + u'"' + bookFile + u'"')), QStringList{rows.filter(book).value(0)});
        QCOMPARE(rowsOf(s.payload(list + u'"' + otherFile + u'"')), QStringList{rows.filter(other).value(0)});
        QCOMPARE(int(rowsOf(s.payload(list + u'"' + bookFile + u' ' + otherFile + u'"')).size()), 2);
        QCOMPARE(int(rowsOf(s.payload(list + u'"' + bookFile + QStringLiteral("\" 1"))).size()), 1);
        QCOMPARE(s.payload(list + QStringLiteral("\"<00000000-0000-0000-0000000000000001>\"")), QString());
        QVERIFY(s.run(QStringLiteral("FONT_LIBRARY*FONT_FACE LIST")).startsWith(QLatin1String("ERROR")));

        // CLEAR drops the library; the next question reads the database again.
        s.store->remove(idOf(other));
        QCOMPARE(int(rowsOf(s.payload(search)).size()), 2);
        QCOMPARE(s.run(QStringLiteral("FONT_LIBRARY CLEAR")), QString());
        QCOMPARE(int(rowsOf(s.payload(search)).size()), 1);
        QCOMPARE(s.run(QStringLiteral("FONT_LIBRARY*FONT_FACE LOAD_ALL")), QString());
        if (!m_bold.isEmpty()) {
            const QString bold = import(s, m_bold);
            QVERIFY(!bold.isEmpty());
            rows = rowsOf(s.payload(search));
            QCOMPARE(int(rows.size()), 2);
            QCOMPARE(rowsOf(s.payload(QStringLiteral("FONT_LIBRARY*FONT_FACE SEARCH \"dejavu\" \"bold\""))).value(0).section(u'\t', 0, 2),
                     bold + QStringLiteral("\tDejaVu Sans\tBold"));
        }
        // Other verbs and locations.
        QVERIFY(s.run(QStringLiteral("FONT_LIBRARY GET")).contains(QLatin1String("invalid command GET")));
        QVERIFY(s.run(QStringLiteral("FONT_LIBRARY*FONT_FACE GET")).contains(QLatin1String("invalid command GET")));
        QVERIFY(s.run(QStringLiteral("FONT_LIBRARY*NOPE SEARCH \"\" \"\"")).startsWith(QLatin1String("ERROR")));
        // Without a database: nothing to list, no error.
        s.store->setOnline(false);
        QCOMPARE(s.run(QStringLiteral("FONT_LIBRARY UPDATE")), QString());
        QCOMPARE(s.payload(search), QString());
    }

    // TV§3.5: FONT_FAMILY, FONT_STYLE, FONT_NAME of a face — by `FONT_FACE*<uuid>`, by the bare
    // uuid and by the `#f` of a text's face.
    void faceObject()
    {
        Session s;
        const QString face = import(s, m_font);
        QVERIFY(!face.isEmpty());
        for (const QString &object : {QStringLiteral("FONT_FACE*") + face, face}) {
            QCOMPARE(s.payload(object + QStringLiteral("*FONT_FAMILY GET")), QStringLiteral("DejaVu Sans"));
            QCOMPARE(s.payload(object + QStringLiteral("*FONT_STYLE GET")), QStringLiteral("Book"));
            QCOMPARE(s.payload(object + QStringLiteral("*FONT_NAME GET")), QStringLiteral("DejaVu Sans Book"));
            QVERIFY(s.run(object + QStringLiteral("*FONT_FAMILY SET x")).startsWith(QLatin1String("ERROR")));
        }
        QCOMPARE(s.payload(QStringLiteral("FONT_FACE*") + face + QStringLiteral("*UUID GET")), face);
        QCOMPARE(s.payload(QStringLiteral("FONT_FACE*") + face + QStringLiteral("*NAME GET")), QStringLiteral("DejaVu_Sans_Book"));
        QVERIFY(s.run(QStringLiteral("FONT_FACE*") + face + QStringLiteral("*NOPE GET")).startsWith(QLatin1String("ERROR")));
        // Not a face, not in the database.
        const QString file = rowsOf(s.payload(QStringLiteral("FONT_LIBRARY*FONT_FACE SEARCH \"\" \"\""))).value(0).section(u'\t', 3, 3);
        QVERIFY(s.run(QStringLiteral("FONT_FACE*") + file + QStringLiteral("*FONT_FAMILY GET")).startsWith(QLatin1String("ERROR")));
        QVERIFY(s.run(QStringLiteral("FONT_FACE*<00000000-0000-0000-0000000000000001>*FONT_FAMILY GET")).startsWith(QLatin1String("ERROR")));
        // The `#f` of the face a text uses.
        const QString sc = s.newV4Scene();
        const QString c = s.text(sc, QStringLiteral("t"), QStringLiteral("Hello"), face);
        const QString f = s.payload(c + QStringLiteral("*GEOM*EDITOR*FONT_FACE GET"));
        QVERIFY2(f.startsWith(u'#'), qPrintable(f));
        QCOMPARE(s.payload(f + QStringLiteral("*FONT_FAMILY GET")), QStringLiteral("DejaVu Sans"));
        QCOMPARE(s.payload(f + QStringLiteral("*FONT_STYLE GET")), QStringLiteral("Book"));
        QCOMPARE(s.payload(f + QStringLiteral("*FONT_NAME GET")), QStringLiteral("DejaVu Sans Book"));
        QCOMPARE(s.payload(f + QStringLiteral("*UUID GET")), face);
    }

    // TV§4.4: a scene loaded where its face, or the face's font file, is not in the database.
    void missingFace()
    {
        Session s;
        const QString face = import(s, m_font);
        QVERIFY(!face.isEmpty());
        const QString sc = s.newV4Scene();
        const QString c = s.text(sc, QStringLiteral("t"), QStringLiteral("Hello"), face);
        const QString full = s.payload(c + QStringLiteral("*GEOM*FONT_FACE LIST"));
        QCOMPARE(int(full.split(u'\t').size()), 6);
        const auto saved = s.save(sc, QStringLiteral("faces_saved"));
        QVERIFY(saved);
        const native::MemoryAssetStore::File *faceFile = s.store->file(idOf(face));
        QVERIFY(faceFile);
        const codec::AssetItem faceItem = faceFile->item;
        const auto textOfScene = [](Session &r, const QString &l) -> std::shared_ptr<const render::TextGeometry> {
            render::LiveNode *n = r.node(l, QStringLiteral("t"));
            return n ? r.live(l).textGeometry(*n) : nullptr;
        };
        const auto warningsOf = [](Session &r, const QString &l) { return r.live(l).warnings().filter(QRegularExpression(QStringLiteral("font face .*(is not in the asset database|cannot be read)"))); };

        // The whole face: drawn with it, nothing reported.
        {
            Session r(s.store);
            const QString l = r.load(*saved);
            QVERIFY(l.startsWith(u'#'));
            QCOMPARE(r.payload(l + QStringLiteral("*TREE*$t*GEOM*FONT_FACE LIST")), full);
            const auto t = textOfScene(r, l);
            QVERIFY(t);
            QVERIFY(!t->approximate);
            QCOMPARE(t->missingGlyphs, 0);
            QVERIFY(warningsOf(r, l).isEmpty());
        }
        // The face without its font file: family and style are known, so a system font of that
        // name stands in; one warning; LIST answers the face with empty file columns.
        {
            Session r;
            r.store->put(faceItem, kFolder);
            const QString l = r.load(*saved);
            QVERIFY(l.startsWith(u'#'));
            const QString g = l + QStringLiteral("*TREE*$t*GEOM*");
            QCOMPARE(r.payload(g + QStringLiteral("FONT_FACE LIST")), face + QStringLiteral("\tDejaVu Sans\tBook\t\t\t"));
            const auto t = textOfScene(r, l);
            QVERIFY(t);
            QVERIFY(t->approximate);
            QVERIFY(t->font);
            QCOMPARE(t->font->family(), QStringLiteral("DejaVu Sans")); // installed here: the test needs it
            QVERIFY(t->mesh.note.contains(QLatin1String("stand-in font DejaVu Sans")));
            QCOMPARE(int(warningsOf(r, l).size()), 1);
            QVERIFY2(warningsOf(r, l).first().contains(QLatin1String("DejaVu Sans Book")), qPrintable(warningsOf(r, l).first()));
            // The face object still answers; the text keeps its face through a save.
            const QString f = r.payload(g + QStringLiteral("EDITOR*FONT_FACE GET"));
            QCOMPARE(r.payload(f + QStringLiteral("*FONT_FAMILY GET")), QStringLiteral("DejaVu Sans"));
            const auto again = r.save(l, QStringLiteral("faces_again"));
            QVERIFY(again);
            QCOMPARE(facesByText(*again).value(QStringLiteral("t")), idOf(face));
        }
        // No face asset at all: the default sans-serif; one warning; LIST answers the uuid alone.
        {
            Session r;
            const QString l = r.load(*saved);
            QVERIFY(l.startsWith(u'#'));
            const QString g = l + QStringLiteral("*TREE*$t*GEOM*");
            QCOMPARE(r.payload(g + QStringLiteral("FONT_FACE LIST")), face + QStringLiteral("\t\t\t\t\t"));
            const auto t = textOfScene(r, l);
            QVERIFY(t);
            QVERIFY(t->approximate);
            QCOMPARE(t->font.get(), render::Font::system(QString()).get());
            QCOMPARE(int(warningsOf(r, l).size()), 1);
            QVERIFY(warningsOf(r, l).first().contains(face));
            QCOMPARE(r.payload(g + QStringLiteral("UTF8_TEXT GET")), QStringLiteral("Hello"));
            const QString f = r.payload(g + QStringLiteral("EDITOR*FONT_FACE GET"));
            QVERIFY(f.startsWith(u'#'));
            QCOMPARE(r.payload(f + QStringLiteral("*UUID GET")), face);
            QVERIFY(r.run(f + QStringLiteral("*FONT_FAMILY GET")).startsWith(QLatin1String("ERROR")));
            const auto again = r.save(l, QStringLiteral("faces_again"));
            QVERIFY(again);
            QCOMPARE(facesByText(*again).value(QStringLiteral("t")), idOf(face)); // the stored face stays
            // A face of the library replaces it.
            const QString fresh = import(r, m_font);
            QVERIFY(!fresh.isEmpty());
            QCOMPARE(r.run(g + QStringLiteral("FONT_FACE SET ") + fresh), QString());
            QCOMPARE(r.payload(g + QStringLiteral("FONT_FACE LIST")).section(u'\t', 0, 2), fresh + QStringLiteral("\tDejaVu Sans\tBook"));
            const auto t2 = textOfScene(r, l);
            QVERIFY(t2 && !t2->approximate);
        }
    }

    // TV§4.4: a character the face lacks is its `.notdef` glyph — the face's own advance, no
    // glyph of another font — and the text is reported.
    void missingGlyph()
    {
        const auto font = dejaVuFont();
        QVERIFY(font);
        const char32_t lacking = 0x4E2D; // a CJK ideograph: not in DejaVu Sans
        QCOMPARE(font->glyphIndex(lacking), quint32(0));
        const QString text = QStringLiteral("A") + QString::fromUcs4(&lacking, 1) + QStringLiteral("B");
        const auto t = render::buildText(options(font, text));
        QVERIFY(t);
        QCOMPARE(t->missingGlyphs, 1);
        QVERIFY(!t->approximate);     // the face itself draws
        QVERIFY(!t->fallbackFont);    // no other font
        QVERIFY(t->mesh.note.contains(QLatin1String(".notdef")));
        QCOMPARE(int(t->chars.size()), 3);
        const double unit = 60.0 / font->unitsPerEm();
        QVERIFY(near(t->chars[1].advance, font->glyph(0).advance * unit));
        QCOMPARE(t->chars[1].ink.valid, font->glyph(0).hasOutline);
        // The width is the sum of the face's own advances.
        const double sum = (font->glyph(font->glyphIndex(U'A')).advance + font->glyph(0).advance + font->glyph(font->glyphIndex(U'B')).advance) * unit;
        QVERIFY2(near(t->box.max[0] - t->box.min[0], sum, 0.01), qPrintable(QString::number(t->box.max[0] - t->box.min[0]) + u' ' + QString::number(sum)));
        // A text the face covers is not reported.
        const auto plain = render::buildText(options(font, QStringLiteral("AB")));
        QVERIFY(plain);
        QCOMPARE(plain->missingGlyphs, 0);
        // (A build without the shaper reports every V4 text, TV§5.1.)
        QCOMPARE(plain->mesh.note.isEmpty(), render::Font::shaperAvailable());
        // Through a scene: the renderer's report names it.
        Session s;
        const QString face = import(s, m_font);
        const QString sc = s.newV4Scene();
        s.text(sc, QStringLiteral("t"), text, face);
        render::LiveNode *n = s.node(sc, QStringLiteral("t"));
        QVERIFY(n);
        QVERIFY(s.live(sc).textNote(*n).contains(QLatin1String(".notdef")));
        QVERIFY(!s.live(sc).textStandIn(*n));
    }
};

int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    // Private settings, data and cache: nothing of the user's is read or written.
    QTemporaryDir home;
    for (const char *v : {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_CACHE_HOME", "XDG_STATE_HOME"})
        qputenv(v, (home.path() + u'/' + QString::fromLatin1(v)).toLocal8Bit());
    QGuiApplication app(argc, argv);
    TstTextV4Faces t;
    return QTest::qExec(&t, argc, argv);
}

#include "tst_text_v4_faces.moc"
