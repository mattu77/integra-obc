// V4 text (specs/render/text-v4.md, cited TV§n), milestone M1: the stored table (TV§2.1,
// §2.2), font faces in the link list (TV§2.4), the layout corrections (TV§5.2, §5.4, §2.3,
// §5.9) and the commands of TV§3. Everything is made here (synthetic scenes and assets, the
// free DejaVu Sans); the numbers of the layout cases are the `computed_layout_examples` of
// the specification's vectors, which follow from the rules and that font's metrics.
#include "TextV4TestUtil.h"
#include "render/SharpText.h"

using namespace obc;
using namespace obc::native;
using namespace obc::native::el;
using namespace obc::tv4;

class TstTextV4 : public QObject
{
    Q_OBJECT

private slots:
    // --- TV§2.1, §2.2: the table ---------------------------------------------------------------

    // The fresh table: 50 keys in the engine's order (8 before 4, no key 3), the fresh values;
    // one 13-key record per character + 1.
    void freshTable()
    {
        const Element t = v4text::freshTable(QStringLiteral("Hé"));
        QCOMPARE(keysOf(t), engineOrder());
        QCOMPARE(int(keysOf(t).size()), 50);
        QCOMPARE(tableValue(&t, 0xFFFF)->payload(), hex("01 30 05 00"));
        QCOMPARE(getString(tableValue(&t, 1)), QStringLiteral("Hé"));
        QCOMPARE(v4text::faceCount(&t), 0);
        QCOMPARE(tableValue(&t, 0x1003)->payload(), hex("03"));
        QCOMPARE(tableValue(&t, 0x1301)->payload(), hex("03"));
        QCOMPARE(tableValue(&t, 0x1302)->payload(), hex("00 00 70 43"));
        QCOMPARE(tableValue(&t, 0x1202)->payload(), hex("64 00 00 00"));
        QCOMPARE(tableValue(&t, 0x1203)->payload(), hex("58 02 00 00"));
        QCOMPARE(tableValue(&t, 0x3002)->payload(), hex("00"));
        QCOMPARE(tableValue(&t, 0x3107)->payload(), hex("01"));
        QCOMPARE(tableValue(&t, 0x3201)->payload(), hex("01"));
        QCOMPARE(tableValue(&t, 0x3204)->payload(), hex("00 00 80 40"));
        QCOMPARE(tableValue(&t, 0x5001)->payload(), hex("02"));
        QCOMPARE(tableValue(&t, 0x5002)->payload(), hex("05"));
        QCOMPARE(tableValue(&t, 0x3302)->payload(), hex("00 00 80 3f 00 00 80 3f 00 00 80 3f"));
        const Element *effects = tableValue(&t, 0x5202);
        QVERIFY(effects && effects->path({0x2003, 0x2004}));
        QCOMPARE(effects->path({0x2003, 0x2004})->payload(), QByteArray(8, '\0'));
        const Element *recs = v4text::records(&t);
        QVERIFY(recs);
        QCOMPARE(int(recs->children.size()), 3); // code points + 1
        QCOMPARE(kid(tableValue(&t, 8), 0x2003)->child(0x2004)->payload(), hex("03 00 00 00 00 00 00 00"));
        for (const Element &r : recs->children) {
            QCOMPARE(keysOf(r), styleOrder());
            QCOMPARE(tableValue(&r, 0x044F)->payload(), hex("0a d7 a3 3d"));
            QCOMPARE(tableValue(&r, 0x2001)->payload(), hex("00 00 80 3f"));
        }
        QCOMPARE(serialized(*v4text::editorStyle(&t)), serialized(recs->children.front()));
        // Complete: nothing to add.
        Element copy = t;
        QVERIFY(!v4text::complete(&copy));
        QCOMPARE(serialized(copy), serialized(t));
    }

    // A text made by OBC is saved with every key, in order (in both configurations of the
    // templates).
    void newTextIsWrittenComplete()
    {
        Session s;
        const QString sc = s.newV4Scene();
        const QString c = s.text(sc, QStringLiteral("t"), QStringLiteral("Hello"));
        Q_UNUSED(c);
        const auto saved = s.save(sc, QStringLiteral("new_text"));
        QVERIFY(saved);
        const Element root = dataOf(*saved);
        const Element *t = textOf(root, QStringLiteral("t"));
        QVERIFY(t);
        QCOMPARE(keysOf(*t), engineOrder());
        QCOMPARE(tableValue(t, 0x1301)->payload(), hex("03"));
        QCOMPARE(tableValue(t, 0x3201)->payload(), hex("01"));
        QCOMPARE(int(v4text::records(t)->children.size()), 6);
        for (const Element &r : v4text::records(t)->children)
            QCOMPARE(keysOf(r), styleOrder());
        QCOMPARE(keysOf(*v4text::editorStyle(t)), styleOrder());
    }

    // The 15-key form OBC wrote before: read with the fresh values for what it lacks, written
    // complete and in order at the next save; its own values and a key OBC does not know stay.
    void shortFormIsCompletedAtSave()
    {
        Session s;
        const QString sc = s.newV4Scene();
        s.text(sc, QStringLiteral("t"), QStringLiteral("Hey"));
        auto item = s.save(sc, QStringLiteral("short_src"));
        QVERIFY(item);
        Element root = dataOf(*item);
        Element *t = const_cast<Element *>(textOf(root, QStringLiteral("t")));
        QVERIFY(t);
        auto shortStyle = [] {
            Element st(0x20F5);
            st.appendChild(entry(0xFFFF, u32Bytes(0x00053001))); // the old writer's style schema
            st.appendChild(entry(1, u16Bytes(0)));
            st.appendChild(entry(2, u32Bytes(300)));
            st.appendChild(entry(0x3001, f32Bytes({1, 0, 0, 1})));
            return st;
        };
        Element old(0x20F4);
        old.appendChild(entry(0xFFFF, u32Bytes(0x00053001)));
        old.appendChild(entry(1, stringBytes(QStringLiteral("Hey"))));
        old.appendChild(entry(2, wrapValue(Element::leaf(0x2004, QByteArray(8, '\0')))));
        old.appendChild(entry(4, wrapValue(shortStyle())));
        {
            Element items(0x2005);
            for (int i = 0; i < 4; ++i)
                items.appendChild(shortStyle());
            Element list(0x2003);
            list.appendChild(Element::leaf(0x2004, u32Bytes(4) + u32Bytes(0)));
            list.appendChild(std::move(items));
            old.appendChild(entry(8, wrapValue(std::move(list))));
        }
        old.appendChild(entry(0x1001, f32Bytes({0})));
        old.appendChild(entry(0x1002, f32Bytes({0})));
        old.appendChild(entry(0x1003, QByteArray(1, char(3))));
        old.appendChild(entry(0x1101, QByteArray(1, char(1))));
        old.appendChild(entry(0x2001, QByteArray(1, char(1))));
        old.appendChild(entry(0x2002, QByteArray(1, char(3))));
        old.appendChild(entry(0x2003, QByteArray(1, char(2))));
        old.appendChild(entry(0x2004, QByteArray(1, char(1))));
        old.appendChild(entry(0x3001, QByteArray(1, char(0))));
        old.appendChild(entry(0x4001, f32Bytes({0.5f})));
        old.appendChild(entry(0x7777, hex("de ad")));
        QCOMPARE(int(keysOf(old).size()), 16);
        *t = old;
        item->setUnitStream("Data", codec::ElementStream::serialize(root));
        item->id = codec::AssetId::createRandom();
        item->name = "short_form";

        Session b(s.store);
        const QString l = b.load(*item);
        QVERIFY2(l.startsWith(u'#'), qPrintable(l));
        const QString g = l + QStringLiteral("*TREE*$t*GEOM*");
        // Reader: the stored values, and the fresh ones for the keys it lacks.
        QCOMPARE(b.payload(g + QStringLiteral("LAYOUT*HORIZONTAL*ALIGNMENT*HORIZONTAL GET")), QStringLiteral("CENTER"));
        QCOMPARE(b.payload(g + QStringLiteral("RENDERING*METHOD GET")), QStringLiteral("GEOMETRY"));
        QCOMPARE(b.payload(g + QStringLiteral("LINE_HEIGHT*SCALE GET")), QStringLiteral("0.5"));
        QCOMPARE(b.payload(g + QStringLiteral("LINE_HEIGHT*EXTEND_ABS GET")), QStringLiteral("0"));
        QCOMPARE(b.payload(g + QStringLiteral("EDITOR*FONT_SIZE GET")), QStringLiteral("300"));
        const auto saved = b.save(l, QStringLiteral("short_saved"));
        QVERIFY(saved);
        const Element out = dataOf(*saved);
        const Element *w = textOf(out, QStringLiteral("t"));
        QVERIFY(w);
        QList<quint32> expected = engineOrder();
        expected.append(0x7777);
        QCOMPARE(keysOf(*w), expected);
        QCOMPARE(tableValue(w, 0x7777)->payload(), hex("de ad"));
        QCOMPARE(tableValue(w, 0x2003)->payload(), hex("02"));
        QCOMPARE(tableValue(w, 0x3001)->payload(), hex("00"));
        QCOMPARE(tableValue(w, 0x4001)->payload(), hex("00 00 00 3f"));
        QCOMPARE(tableValue(w, 0x1301)->payload(), hex("03")); // fresh, not the engine's reading of the short form
        QCOMPARE(tableValue(w, 0x3201)->payload(), hex("01"));
        QCOMPARE(int(v4text::records(w)->children.size()), 4);
        for (const Element *st : QList<const Element *>{v4text::editorStyle(w), &v4text::records(w)->children.front(), &v4text::records(w)->children.back()}) {
            QCOMPARE(keysOf(*st), styleOrder());
            QCOMPARE(tableValue(st, 0xFFFF)->payload(), hex("01 01 05 00"));
            QCOMPARE(tableValue(st, 2)->payload(), hex("2c 01 00 00"));
            QCOMPARE(tableValue(st, 0x3001)->payload(), hex("00 00 80 3f 00 00 00 00 00 00 00 00 00 00 80 3f"));
            QCOMPARE(tableValue(st, 0x2001)->payload(), hex("00 00 80 3f"));
        }
    }

    // A text of the older schema (49 keys, no 0x3107) with values of its own and a key OBC does
    // not know in the middle: load → save keeps it byte for byte; a SET changes that key only.
    void olderSchemaRoundTrips()
    {
        Session s;
        const QString sc = s.newV4Scene();
        s.text(sc, QStringLiteral("t"), QStringLiteral("Zażółć"));
        s.text(sc, QStringLiteral("other"), QStringLiteral("x"));
        auto item = s.save(sc, QStringLiteral("older_src"));
        QVERIFY(item);
        Element root = dataOf(*item);
        Element *t = const_cast<Element *>(textOf(root, QStringLiteral("t")));
        QVERIFY(t);
        *t = olderTable(QStringLiteral("Zażółć"));
        QCOMPARE(int(keysOf(*t).size()), 50); // 49 + the unknown one
        const QByteArray before = serialized(*t);
        item->setUnitStream("Data", codec::ElementStream::serialize(root));
        item->id = codec::AssetId::createRandom();
        item->name = "older";

        Session b(s.store);
        const QString l = b.load(*item);
        QVERIFY2(l.startsWith(u'#'), qPrintable(l));
        const QString g = l + QStringLiteral("*TREE*$t*GEOM*");
        QCOMPARE(b.payload(g + QStringLiteral("UTF8_TEXT GET")), QStringLiteral("Zażółć"));
        QCOMPARE(b.payload(g + QStringLiteral("EDITOR*FONT_SIZE GET")), QStringLiteral("90"));
        b.run(l + QStringLiteral("*TREE*$other*GEOM*UTF8_TEXT SET changed")); // the scene is edited elsewhere
        const auto saved = b.save(l, QStringLiteral("older_saved"));
        QVERIFY(saved);
        const Element out = dataOf(*saved);
        QVERIFY(textOf(out, QStringLiteral("t")));
        QCOMPARE(serialized(*textOf(out, QStringLiteral("t"))), before);
        // A SET: the one key, no 0x3107 added, the order kept.
        b.run(g + QStringLiteral("WRAPPING*MODE SET SPACE"));
        const auto saved2 = b.save(l, QStringLiteral("older_saved2"));
        QVERIFY(saved2);
        const Element out2 = dataOf(*saved2);
        const Element *w = textOf(out2, QStringLiteral("t"));
        QVERIFY(w);
        QCOMPARE(keysOf(*w), keysOf(*t));
        QVERIFY(!tableValue(w, 0x3107));
        QCOMPARE(tableValue(w, 0x1101)->payload(), hex("03"));
        Element expected = *t;
        tableValue(&expected, 0x1101)->setPayload(hex("03"));
        QCOMPARE(serialized(*w), serialized(expected));
    }

    // --- TV§2.4: faces in the link list ---------------------------------------------------------

    // The link list of TV§0 defect 1 as the engine wrote it — SCENE, FONT_FACE, MATERIAL_DEFINITION,
    // FONT_FACE, MATERIAL_DEFINITION, FONT_FACE, MATERIAL_DEFINITION, IMAGE × 3 — with texts of
    // the face indices 5, 1 and 3: after load → save (in place, then again after an edit, then
    // with two of the texts in a merged geometry and as a geometry asset) the three faces are
    // in the list as FONT_FACE and every text's index names the face it named.
    void facesStayInTheLinkList()
    {
        LinkListCase c;
        QVERIFY2(c.build(), qPrintable(c.error));
        const codec::AssetItem engine = c.item;
        QCOMPARE(typesOf(engine), (QList<int>{48, 321, c.materialType, 321, c.materialType, 321, c.materialType, 49, 49, 49}));
        const QHash<QString, codec::AssetId> before = facesByText(engine);
        QCOMPARE(int(before.size()), 6);
        QCOMPARE(faceIndexOf(engine, QStringLiteral("a0")), 5);
        QCOMPARE(faceIndexOf(engine, QStringLiteral("b0")), 1);
        QCOMPARE(faceIndexOf(engine, QStringLiteral("c0")), 3);
        const QHash<QString, QList<codec::AssetId>> othersBefore = otherRefsByContainer(engine);

        auto check = [&](const codec::AssetItem &saved, const QStringList &texts) {
            int faces = 0;
            for (const codec::AssetItem::Reference &r : saved.references)
                faces += r.type == 321;
            QCOMPARE(faces, 3);
            const QHash<QString, codec::AssetId> after = facesByText(saved);
            for (const QString &name : texts) {
                QVERIFY2(after.contains(name), qPrintable(name));
                QCOMPARE(after.value(name), before.value(name));
                const int i = faceIndexOf(saved, name);
                QVERIFY(i >= 0 && i < saved.references.size());
                QCOMPARE(int(saved.references[i].type), 321); // never a material definition or an image
            }
            const QHash<QString, QList<codec::AssetId>> others = otherRefsByContainer(saved);
            for (auto it = othersBefore.cbegin(); it != othersBefore.cend(); ++it)
                QCOMPARE(others.value(it.key()), it.value());
        };
        const QStringList all{QStringLiteral("a0"), QStringLiteral("a1"), QStringLiteral("a2"), QStringLiteral("b0"), QStringLiteral("b1"), QStringLiteral("c0")};

        Session s(c.store);
        const QString l = s.load(engine);
        QVERIFY2(l.startsWith(u'#'), qPrintable(l));
        const auto first = s.save(l, QStringLiteral("link_saved"));
        QVERIFY(first);
        check(*first, all);
        if (QTest::currentTestFailed())
            return;
        // Untouched texts are written as they were read.
        {
            const Element in = dataOf(engine), out = dataOf(*first);
            for (const QString &name : all) {
                Element a = *textOf(in, name), b = *textOf(out, name);
                clearFaceIndices(a);
                clearFaceIndices(b);
                QCOMPARE(serialized(b), serialized(a));
            }
        }
        // An edit and a second save of the saved scene, in a fresh session.
        Session s2(c.store);
        const QString l2 = s2.load(*first);
        QVERIFY2(l2.startsWith(u'#'), qPrintable(l2));
        s2.run(l2 + QStringLiteral("*TREE*$a1*GEOM*UTF8_TEXT SET edited"));
        const auto second = s2.save(l2, QStringLiteral("link_saved2"));
        QVERIFY(second);
        check(*second, all);
        if (QTest::currentTestFailed())
            return;
        // Two texts merged into one geometry: the faces stay, in the scene and in a geometry asset.
        const QString group = s2.payload(l2 + QStringLiteral("*TREE CREATE TOP"));
        s2.run(group + QStringLiteral("*NAME SET group"));
        for (const char *name : {"a0", "b0"}) {
            const QString r = s2.run(QStringLiteral("%1*TREE MOVE %2 %3 DOWN").arg(l2, s2.handleOf(l2, QLatin1String(name)), group));
            QVERIFY2(!r.startsWith(QLatin1String("ERROR")), qPrintable(r));
        }
        QCOMPARE(s2.payload(group + QStringLiteral("*GEOM MERGE 1 1")), QString());
        const auto third = s2.save(l2, QStringLiteral("link_saved3"));
        QVERIFY(third);
        check(*third, all);
        if (QTest::currentTestFailed())
            return;
        const QString gid = s2.payload(group + QStringLiteral("*GEOM GET")).mid(5);
        const QString asset = s2.payload(QStringLiteral("GEOM SAVE_AS \"%1\" \"/t/link_geometry\"").arg(gid));
        QVERIFY2(asset.startsWith(u'<'), qPrintable(asset));
        const auto *file = c.store->file(codec::AssetId::parse(asset));
        QVERIFY(file);
        const QHash<QString, codec::AssetId> inAsset = facesByText(file->item);
        QCOMPARE(inAsset.value(QStringLiteral("a0")), before.value(QStringLiteral("a0")));
        QCOMPARE(inAsset.value(QStringLiteral("b0")), before.value(QStringLiteral("b0")));
        for (const char *name : {"a0", "b0"})
            QCOMPARE(int(file->item.references[faceIndexOf(file->item, QLatin1String(name))].type), 321);
    }

    // --- TV§5.2: vertical metrics ---------------------------------------------------------------

    // The one function that chooses the table (PROVISIONAL, TV-Q1). DejaVu Sans has equal
    // `hhea` and win numbers, so variants of it are made in memory (the `OS/2` numbers
    // changed, nothing written): win numbers of their own; the typo numbers with
    // USE_TYPO_METRICS; and the `hhea` reading of the same fonts.
    void verticalMetrics()
    {
        const QByteArray ttf = dejaVu();
        if (ttf.isEmpty())
            QSKIP("DejaVu Sans not installed");
        QCOMPARE(render::kV4MetricsSource, render::V4MetricsSource::Os2);
        const auto plain = render::Font::fromData(ttf);
        QVERIFY(plain && plain->os2().present);
        render::V4VerticalMetrics m = render::v4VerticalMetrics(*plain);
        QCOMPARE(m.ascent, 1901.0);
        QCOMPARE(m.descent, 483.0);
        QCOMPARE(m.lineGap, 0.0);
        QCOMPARE(plain->os2().typoAscender, 1556);
        QCOMPARE(plain->os2().typoDescender, -492);
        QCOMPARE(plain->os2().typoLineGap, 410);
        QVERIFY(!plain->os2().useTypoMetrics);

        const auto win = render::Font::fromData(withOs2(ttf, 2100, 600, false));
        QVERIFY(win);
        m = render::v4VerticalMetrics(*win);
        QCOMPARE(m.ascent, 2100.0);
        QCOMPARE(m.descent, 600.0);
        QCOMPARE(m.lineGap, 0.0);
        m = render::v4VerticalMetrics(*win, render::V4MetricsSource::Hhea);
        QCOMPARE(m.ascent, 1901.0);
        QCOMPARE(m.descent, 483.0);

        const auto typo = render::Font::fromData(withOs2(ttf, 2100, 600, true));
        QVERIFY(typo && typo->os2().useTypoMetrics);
        m = render::v4VerticalMetrics(*typo);
        QCOMPARE(m.ascent, 1556.0);
        QCOMPARE(m.descent, 492.0);
        QCOMPARE(m.lineGap, 410.0); // between lines (TV§14.1 B)

        // The layout takes them: pitch = S · (A + D + G) + L, the top at the first baseline + A,
        // the block n · p − S · G high (no gap after the last line, TV§14.1 B).
        const double u = 60.0 / 2048;
        auto block = [&](const std::shared_ptr<render::Font> &font, double scale) {
            render::TextLayoutOptions o = options(font, QStringLiteral("Hi\nHi"));
            o.v4Adjustment = 3;
            o.lineScale = scale;
            return render::measureText(o);
        };
        render::TextLayoutOptions o1;
        render::BoundingBox b = block(win, 1);
        QVERIFY(near(b.max[1], 2100 * u));
        QVERIFY(near(b.min[1], 2100 * u - 2 * 2700 * u));
        b = block(typo, 0.5);
        QVERIFY(near(b.max[1], 1556 * u));
        QVERIFY(near(b.min[1], 1556 * u - 2 * 0.5 * (1556 + 492 + 410) * u + 0.5 * 410 * u));
        o1 = options(typo, QStringLiteral("Hi"));
        QVERIFY(near(render::measureText(o1).max[1] - render::measureText(o1).min[1], (1556 + 492) * u)); // one line: S · (A + D)
        // Classic text keeps its own rules: the font's line height of `hhea`.
        render::TextLayoutOptions classic;
        classic.font = win;
        classic.emUnits = 60;
        classic.text = QStringLiteral("Hi\nHi");
        classic.vertical = 4; // TOP
        const render::BoundingBox cb = render::measureText(classic);
        render::TextLayoutOptions classicPlain = classic;
        classicPlain.font = plain;
        const render::BoundingBox pb = render::measureText(classicPlain);
        QVERIFY(near(cb.max[1] - cb.min[1], pb.max[1] - pb.min[1]));
    }

    // --- TV§12 item 3: the computed layout examples (DejaVu Sans 2.37, font size 600) -----------

    void layoutExamples()
    {
        const auto font = dejaVuFont();
        if (!font)
            QSKIP("DejaVu Sans not installed");
        auto box = [](const render::BoundingBox &b, double x0, double y0, double x1, double y1) {
            return b.valid && near(b.min[0], x0) && near(b.min[1], y0) && near(b.max[0], x1) && near(b.max[1], y1);
        };
        auto width = [](const render::BoundingBox &b) { return b.max[0] - b.min[0]; };
        // Hello: the width, the block with ALIGNMENT and with FIRST_LINE (LEFT, TOP).
        render::TextLayoutOptions o = options(font, QStringLiteral("Hello"));
        o.v4Adjustment = 2;
        QVERIFY(box(render::measureText(o), 0, -69.8438, 152.0801, 0));
        o.v4Adjustment = 3;
        QVERIFY(box(render::measureText(o), 0, -14.1504, 152.0801, 55.6934));
        // Letter spacing (TV§5.4): the three terms.
        o.advanceScale = 0.95;
        QVERIFY(near(width(render::measureText(o)), 144.4761));
        o.advanceScale = 1;
        o.tracking = 0.1 * 60;
        QVERIFY(near(width(render::measureText(o)), 182.0801));
        o.tracking = 2;
        QVERIFY(near(width(render::measureText(o)), 162.0801));
        // Per character: the scale of the first character only.
        o.tracking = 0;
        o.charAdvanceScale = {2, 1, 1, 1, 1};
        QVERIFY(near(width(render::measureText(o)), 152.0801 + 1540 * 60.0 / 2048));
        // Two lines, line height scale 0.85: the pitch, the baselines, the block.
        o = options(font, QStringLiteral("Hi\nHi"));
        o.v4Adjustment = 3;
        o.lineScale = 0.85;
        QVERIFY(box(render::measureText(o), 0, -63.041, 61.7871, 55.6934));
        {
            const auto t = render::buildText(o);
            QVERIFY(t);
            QList<double> baselines;
            for (const render::TextChar &c : t->chars)
                if (c.code == U'H')
                    baselines << c.y;
            QCOMPARE(int(baselines.size()), 2);
            QVERIFY(near(baselines[0], 0) && near(baselines[1], -59.3672));
        }
        // 0.77 with both extensions: 0.77 · 69.8438 + 0.5 · 60 + 11.
        o.lineScale = 0.77;
        o.lineSpacing = 0.5 * 60 + 11;
        {
            const render::BoundingBox b = render::measureText(o);
            QVERIFY(near(b.max[1] - b.min[1], 2 * 94.7797, 0.002));
        }
        // CENTER / MIDDLE with ALIGNMENT.
        o = options(font, QStringLiteral("0123"));
        o.horizontal = 3;
        o.v4Vertical = 2;
        o.v4Adjustment = 2;
        QVERIFY(box(render::measureText(o), -76.3477, -34.9219, 76.3477, 34.9219));
        // Wrapping SPACE in a box of 70 × 150: max(1, floor(150 / 69.8438)) = 2 lines stay.
        o = options(font, QStringLiteral("Hi\nHi\nHi"));
        o.wrap = 3;
        o.boxWidth = 70;
        o.boxHeight = 150;
        {
            const auto t = render::buildText(o);
            QVERIFY(t);
            int lines = 0;
            for (const render::TextChar &c : t->chars)
                lines = std::max(lines, c.line + 1);
            QCOMPARE(lines, 2);
        }
    }

    // --- TV§5.9: the three bounding boxes ---------------------------------------------------------

    void boundingBoxTypes()
    {
        const auto font = dejaVuFont();
        if (!font)
            QSKIP("DejaVu Sans not installed");
        const double A = 55.6934, D = 14.1504, W = 152.0801;
        auto measure = [&](int type, int h, int v, int adjustment, double bw, double bh) {
            render::TextLayoutOptions o = options(font, QStringLiteral("Hello"));
            o.horizontal = h == 2 ? 3 : h == 3 ? 2 : 1;
            o.v4Vertical = v;
            o.v4Adjustment = adjustment;
            o.boxWidth = bw;
            o.boxHeight = bh;
            o.v4BoxType = type;
            return render::measureTextBox(o);
        };
        auto is = [](const render::BoundingBox &b, double x0, double y0, double x1, double y1) {
            return b.valid && near(b.min[0], x0) && near(b.min[1], y0) && near(b.max[0], x1) && near(b.max[1], y1);
        };
        // TYPOGRAPHIC: the block; the box does not change it.
        QVERIFY(is(measure(0, 1, 1, 3, 0, 0), 0, -D, W, A));
        QVERIFY(is(measure(0, 1, 1, 3, 300, 200), 0, -D, W, A));
        // GEOMETRIC: the ink — inside the block, narrower than the pen width, the height of `H` and `l`.
        const render::BoundingBox ink = measure(1, 1, 1, 3, 0, 0);
        QVERIFY(ink.valid);
        QVERIFY(ink.min[0] > 0 && ink.max[0] < W && ink.min[1] < 0 && ink.min[1] > -D && ink.max[1] < A && ink.max[1] > 40);
        const auto glyph = [&](char32_t c) { return font->glyph(font->glyphIndex(c)); };
        const double u = 60.0 / 2048;
        QVERIFY(near(ink.min[0], glyph(U'H').xMin * u));
        QVERIFY(near(ink.max[1], glyph(U'l').yMax * u));
        QVERIFY(near(ink.max[0], W - (glyph(U'o').advance - glyph(U'o').xMax) * u));
        // TEXT_BOX (TF§1.1): W × H as stored, placed by the adjustment and the alignment.
        QVERIFY(is(measure(2, 1, 1, 1, 300, 200), 0, -200, 300, 0));         // NONE
        QVERIFY(is(measure(2, 3, 2, 1, 300, 200), 0, -200, 300, 0));         // NONE, any alignment
        QVERIFY(is(measure(2, 1, 1, 2, 300, 200), 0, -200, 300, 0));         // ALIGNMENT LEFT / TOP
        QVERIFY(is(measure(2, 2, 2, 2, 300, 200), -150, -100, 150, 100));    // CENTER / MIDDLE
        QVERIFY(is(measure(2, 3, 3, 2, 300, 200), -300, 0, 0, 200));         // RIGHT / BOTTOM
        QVERIFY(is(measure(2, 1, 1, 3, 300, 200), 0, A - 200, 300, A));      // FIRST_LINE TOP
        QVERIFY(is(measure(2, 2, 2, 3, 300, 200), -150, -100, 150, 100));    // FIRST_LINE MIDDLE
        QVERIFY(is(measure(2, 1, 3, 3, 300, 200), 0, -D, 300, 200 - D));     // FIRST_LINE BOTTOM
        // The text itself where TF§1.1 has it: NONE RIGHT / MIDDLE inside the box.
        QVERIFY(is(measure(0, 3, 2, 1, 300, 200), 300 - W, -100 - (A + D) / 2, 300, -100 + (A + D) / 2));
    }

    // --- TV§2.3, §5.4, §5.9 from the stored table to the drawn text -------------------------------

    // A scene as the engine's editor writes it: the size and the letter spacing in the style and
    // in every record. Then the precedence cases, and the bounding box type key.
    void storedValuesReachTheLayout()
    {
        if (dejaVuPath().isEmpty())
            QSKIP("DejaVu Sans not installed");
        Session s;
        const QString face = addFace(*s.store, "DejaVu Sans", dejaVuPath());
        QVERIFY(!face.isEmpty());
        const QString sc = s.newV4Scene();
        s.text(sc, QStringLiteral("t"), QStringLiteral("Hello"), face);
        auto base = s.save(sc, QStringLiteral("stored_src"));
        QVERIFY(base);
        int serial = 0;
        // The typographic box, and the container's box, of the text after `edit` changed its table.
        auto boxes = [&](const std::function<void(Element *)> &edit, render::BoundingBox *container, QStringList *warnings = nullptr) {
            codec::AssetItem item = *base;
            Element root = dataOf(item);
            Element *t = const_cast<Element *>(textOf(root, QStringLiteral("t")));
            if (t && edit)
                edit(t);
            item.setUnitStream("Data", codec::ElementStream::serialize(root));
            item.id = codec::AssetId::createRandom();
            item.name = "stored_" + QByteArray::number(++serial);
            Session b(s.store);
            const QString l = b.load(item);
            render::LiveNode *n = l.startsWith(u'#') ? b.node(l, QStringLiteral("t")) : nullptr;
            if (!n)
                return render::BoundingBox{};
            const auto text = b.live(l).textGeometry(*n);
            if (container)
                *container = b.live(l).geometryBox(*n);
            if (warnings)
                *warnings = b.live(l).warnings();
            if (text && text->approximate)
                return render::BoundingBox{}; // the face was not used
            return text ? text->box : render::BoundingBox{};
        };
        auto setAll = [](Element *t, quint32 key, const QByteArray &bytes, bool style = true, bool records = true) {
            if (style)
                tableValue(v4text::editorStyle(t), key)->setPayload(bytes);
            if (records)
                for (Element &r : v4text::records(t)->children)
                    tableValue(&r, key)->setPayload(bytes);
        };
        auto width = [](const render::BoundingBox &b) { return b.max[0] - b.min[0]; };
        render::BoundingBox container;
        const render::BoundingBox plain = boxes({}, &container);
        QVERIFY(plain.valid);
        QVERIFY(near(width(plain), 152.0801));
        QVERIFY(near(plain.max[1], 55.6934) && near(plain.min[1], -14.1504));
        QVERIFY(near(width(container), 152.0801));
        // Style and every record 0.95 (487 user texts): 0.95 × as wide.
        const render::BoundingBox narrow = boxes([&](Element *t) { setAll(t, 0x2001, f32Bytes({0.95f})); }, &container);
        QVERIFY(near(width(narrow), 144.4761, 0.002));
        QVERIFY(near(width(container), 144.4761, 0.002)); // what Autofollow, Maxsize and Justifier read
        // The records decide (TV§2.3 rule 1): the style alone at 0.5 changes nothing once the records differ from fresh.
        const render::BoundingBox records = boxes([&](Element *t) {
            setAll(t, 0x2001, f32Bytes({0.95f}), false, true);
            setAll(t, 0x2001, f32Bytes({0.5f}), true, false);
        }, nullptr);
        QVERIFY(near(width(records), 144.4761, 0.002));
        // Rule 2: every record fresh, the style not: the style applies (size 300, spacing + 2 units).
        const render::BoundingBox styled = boxes([&](Element *t) {
            setAll(t, 2, u32Bytes(300), true, false);
            setAll(t, 0x2003, f32Bytes({2}), true, false);
        }, nullptr);
        QVERIFY(near(width(styled), 152.0801 / 2 + 5 * 2));
        QVERIFY(near(styled.max[1], 55.6934 / 2));
        // One record differs: per character. The first character twice as wide, and + 0.1 em.
        const render::BoundingBox mixed = boxes([&](Element *t) {
            Element &first = v4text::records(t)->children.front();
            tableValue(&first, 0x2001)->setPayload(f32Bytes({2}));
            tableValue(&first, 0x2002)->setPayload(f32Bytes({0.1f}));
        }, nullptr);
        QVERIFY(near(width(mixed), 152.0801 + 1540 * 60.0 / 2048 + 6));
        // The terminator record never draws: its values change nothing.
        const render::BoundingBox terminator = boxes([&](Element *t) {
            Element &last = v4text::records(t)->children.back();
            tableValue(&last, 0x2001)->setPayload(f32Bytes({3}));
            tableValue(&last, 2)->setPayload(u32Bytes(1200));
        }, nullptr);
        QVERIFY(near(width(terminator), 152.0801));
        QVERIFY(near(terminator.max[1], 55.6934));
        // The bounding box type (0x3002) changes the container's box, not the layout.
        boxes([&](Element *t) {
            tableValue(t, 0x3002)->setPayload(QByteArray(1, char(2)));
            tableValue(t, 0x1001)->setPayload(f32Bytes({300}));
            tableValue(t, 0x1002)->setPayload(f32Bytes({200}));
        }, &container);
        QVERIFY(container.valid && near(container.min[0], 0) && near(container.max[0], 300) && near(container.max[1], 55.6934)
                && near(container.min[1], 55.6934 - 200));
        const render::BoundingBox typographic = boxes([&](Element *t) { tableValue(t, 0x3002)->setPayload(QByteArray(1, char(1))); }, &container);
        QVERIFY(near(width(typographic), 152.0801));
        QVERIFY(container.valid && width(container) < 152.0801 && container.min[0] > 0);
        // TV§2.4 reader: an index that names an asset that is not a FONT_FACE: the stand-in
        // font, one warning, and the stored index stays through a save.
        {
            const QString image = addImage(*s.store, s.in.runtime(), QStringLiteral("not_a_face"), qRgba(1, 2, 3, 255));
            codec::AssetItem item = *base;
            const int at = faceIndexOf(item, QStringLiteral("t"));
            QVERIFY(at >= 0);
            item.references[at].id = idOf(image);
            item.references[at].type = 49;
            item.id = codec::AssetId::createRandom();
            item.name = "stored_damaged";
            Session b(s.store);
            const QString l = b.load(item);
            QVERIFY(l.startsWith(u'#'));
            render::LiveNode *n = b.node(l, QStringLiteral("t"));
            QVERIFY(n);
            QCOMPARE(n->geometry.fontRef, -1);
            QVERIFY(b.live(l).textStandIn(*n));
            QCOMPARE(int(b.live(l).warnings().filter(QStringLiteral("FONT_FACE")).size()), 1);
            const auto saved = b.save(l, QStringLiteral("stored_damaged_saved"));
            QVERIFY(saved);
            const int after = faceIndexOf(*saved, QStringLiteral("t"));
            QVERIFY(after >= 0 && after < saved->references.size());
            QCOMPARE(saved->references[after].id, idOf(image));
        }
    }

    // --- TV§3: commands ---------------------------------------------------------------------------

    // A text without a face: the replies measured earlier (TF§2, RTS§5.2, §5.4) and the new
    // M1 commands.
    void commandsWithoutFace()
    {
        Session s;
        const QString sc = s.newV4Scene();
        const QString c = s.text(sc, QStringLiteral("t"), QStringLiteral("Hello"));
        const auto get = [&](const char *p) { return s.payload(c + QStringLiteral("*GEOM*%1 GET").arg(QLatin1String(p))); };
        const auto set = [&](const char *p, const char *args) { return s.run(c + QStringLiteral("*GEOM*%1 SET %2").arg(QLatin1String(p), QLatin1String(args))); };
        const auto table = [&]() -> const Element * {
            native::Container *k = s.in.runtime().preorder(*s.scene(sc)).value(0);
            return k ? v4text::table(native::model::geometryObject(const_cast<Element *>(&k->get().el))) : nullptr;
        };
        // EDITOR*SELECT (TF§2 [V]): GET `0 0 1` always, SET accepted and ignored, NONE no verb.
        QCOMPARE(get("EDITOR*SELECT"), QStringLiteral("0 0 1"));
        QCOMPARE(set("EDITOR*SELECT", "1 3"), QString());
        QCOMPARE(get("EDITOR*SELECT"), QStringLiteral("0 0 1"));
        QCOMPARE(s.run(c + QStringLiteral("*GEOM*EDITOR*SELECT ALL")), QString());
        QCOMPARE(s.run(c + QStringLiteral("*GEOM*EDITOR*SELECT RESET")), QString());
        QVERIFY(s.run(c + QStringLiteral("*GEOM*EDITOR*SELECT NONE")).contains(QLatin1String("invalid command NONE")));
        // TEXT_BOX*ADJUSTMENT (RTS§5.2 [V]).
        QCOMPARE(get("TEXT_BOX*ADJUSTMENT"), QStringLiteral("FIRST_LINE"));
        QCOMPARE(set("TEXT_BOX*ADJUSTMENT", "NONE"), QString());
        QCOMPARE(get("TEXT_BOX*ADJUSTMENT"), QStringLiteral("NONE"));
        QCOMPARE(tableValue(table(), 0x1003)->payload(), hex("01"));
        QCOMPARE(set("TEXT_BOX*ADJUSTMENT", "ALIGNMENT"), QString());
        QCOMPARE(tableValue(table(), 0x1003)->payload(), hex("02"));
        QCOMPARE(set("TEXT_BOX*ADJUSTMENT", "FIRST_LINE"), QString());
        QCOMPARE(tableValue(table(), 0x1003)->payload(), hex("03"));
        QVERIFY(set("TEXT_BOX*ADJUSTMENT", "BASELINE").contains(QLatin1String("provided arguments invalid")));
        // TEXT_BOX*SIZE (RTS§5.2 [V]): `0 0`; `120 80` also moves WIDTH and HEIGHT.
        QCOMPARE(get("TEXT_BOX*SIZE"), QStringLiteral("0 0"));
        QCOMPARE(set("TEXT_BOX*SIZE", "120 80"), QString());
        QCOMPARE(get("TEXT_BOX*SIZE"), QStringLiteral("120 80"));
        QCOMPARE(get("TEXT_BOX*WIDTH"), QStringLiteral("120"));
        QCOMPARE(get("TEXT_BOX*HEIGHT"), QStringLiteral("80"));
        QCOMPARE(tableValue(table(), 0x1001)->payload(), hex("00 00 f0 42"));
        QCOMPARE(tableValue(table(), 0x1002)->payload(), hex("00 00 a0 42"));
        QCOMPARE(set("TEXT_BOX*WIDTH", "70"), QString());
        QCOMPARE(get("TEXT_BOX*SIZE"), QStringLiteral("70 80"));
        QVERIFY(set("TEXT_BOX*SIZE", "120").startsWith(QLatin1String("ERROR")));
        QCOMPARE(get("TEXT_BOX*SIZE"), QStringLiteral("70 80"));
        // RENDERING*BOUNDING_BOX*TYPE (TF§1.1 [V words], numbers 0 … 2).
        QCOMPARE(get("RENDERING*BOUNDING_BOX*TYPE"), QStringLiteral("TYPOGRAPHIC"));
        QCOMPARE(set("RENDERING*BOUNDING_BOX*TYPE", "GEOMETRIC"), QString());
        QCOMPARE(get("RENDERING*BOUNDING_BOX*TYPE"), QStringLiteral("GEOMETRIC"));
        QCOMPARE(tableValue(table(), 0x3002)->payload(), hex("01"));
        QCOMPARE(set("RENDERING*BOUNDING_BOX*TYPE", "TEXT_BOX"), QString());
        QCOMPARE(tableValue(table(), 0x3002)->payload(), hex("02"));
        QCOMPARE(set("RENDERING*BOUNDING_BOX*TYPE", "TYPOGRAPHIC"), QString());
        QCOMPARE(tableValue(table(), 0x3002)->payload(), hex("00"));
        QVERIFY(set("RENDERING*BOUNDING_BOX*TYPE", "INK").contains(QLatin1String("provided arguments invalid")));
        QCOMPARE(get("RENDERING*METHOD"), QStringLiteral("RAZOR")); // the neighbouring key is untouched
        // FONT_FACE LIST: nothing in use (P§10.1).
        QCOMPARE(s.payload(c + QStringLiteral("*GEOM*FONT_FACE LIST")), QString());
        QVERIFY(s.run(c + QStringLiteral("*GEOM*FONT_FACE SET <00000000-0000-0000-0000000000000001>")).startsWith(QLatin1String("ERROR")));
        // Letter spacing without a face (RTS§5.4 [V]): GET 1 / 0, SET replies empty and stores nothing.
        for (const char *p : {"EDITOR*LETTER_SPACING*SCALE", "EDITOR*LETTER_SPACING*EXTEND_REL", "EDITOR*LETTER_SPACING*EXTEND_ABS", "EDITOR*LETTER_SPACING*EXTEND_EM",
                              "EDITOR*LETTER_SPACING*EXTEND_PX"}) {
            const QString fresh = QLatin1String(p).endsWith(QLatin1String("SCALE")) ? QStringLiteral("1") : QStringLiteral("0");
            QCOMPARE(get(p), fresh);
            QCOMPARE(set(p, "0.5"), QString());
            QCOMPARE(get(p), fresh);
        }
        QVERIFY(v4text::isFreshStyle(v4text::editorStyle(table())));
        QVERIFY(v4text::recordsAreFresh(table()));
        // Size and colour without a face (TF§2 [V]): the editor style only; the records stay fresh.
        QCOMPARE(set("EDITOR*FONT_SIZE", "300"), QString());
        QCOMPARE(set("EDITOR*COLOR", "1 0 0 1"), QString());
        QCOMPARE(get("EDITOR*FONT_SIZE"), QStringLiteral("300"));
        QCOMPARE(tableValue(v4text::editorStyle(table()), 2)->payload(), hex("2c 01 00 00"));
        QVERIFY(v4text::recordsAreFresh(table()));
        render::LiveNode *n = s.node(sc, QStringLiteral("t"));
        QVERIFY(n);
        QCOMPARE(n->geometry.v4FontSize, 300.0); // TV§2.3 rule 2: the style draws
        QCOMPARE(int(n->geometry.v4CharColor.size()), 5); // the text colour, per character (TV§7.3)
        QCOMPARE(n->geometry.v4CharColor[4], (std::array<float, 4>{1, 0, 0, 1}));
        QVERIFY(n->geometry.charFx.isEmpty()); // the effect state of the TFx plugins is not the colour's place
        // The same properties under FUSION_TEXT (the location ControlText registers).
        QCOMPARE(s.payload(c + QStringLiteral("*GEOM*FUSION_TEXT*UTF8_TEXT GET")), QStringLiteral("Hello"));
        QCOMPARE(s.run(c + QStringLiteral("*GEOM*FUSION_TEXT*UTF8_TEXT SET World")), QString());
        QCOMPARE(get("UTF8_TEXT"), QStringLiteral("World"));
        QCOMPARE(s.payload(c + QStringLiteral("*GEOM*FUSION_TEXT*TEXT_BOX*ADJUSTMENT GET")), QStringLiteral("FIRST_LINE"));
        // The selection of a text without a face (TF§2 [V]): `0 0 1` always, the verbs accepted and ignored.
        QCOMPARE(get("EDITOR*SELECT"), QStringLiteral("0 0 1"));
        QCOMPARE(set("EDITOR*SELECT", "1 3"), QString());
        QCOMPARE(s.run(c + QStringLiteral("*GEOM*EDITOR*SELECT ALL")), QString());
        QCOMPARE(get("EDITOR*SELECT"), QStringLiteral("0 0 1"));
        QVERIFY(s.run(c + QStringLiteral("*GEOM*EDITOR*SELECT NONE")).contains(QLatin1String("invalid command NONE")));
        QCOMPARE(tableValue(table(), 5)->payload(), hex("00 00 00 00"));
        // Still no command: what has no measured reply form answers as before. The lists of
        // the variable axes are empty for a text without them (TV§14.1 A [V]).
        QVERIFY(s.run(c + QStringLiteral("*GEOM*DEBUG*DATA GET")).contains(QLatin1String("invalid command GET")));
        QCOMPARE(s.run(c + QStringLiteral("*GEOM*VARIABLE*AXES LIST")), QString());
    }

    // A text with a face: the face list, the face of the whole text, and the style commands,
    // which reach the style and every record, the layout and the container's box.
    void commandsWithFace()
    {
        if (dejaVuPath().isEmpty())
            QSKIP("DejaVu Sans not installed");
        Session s;
        const QString face = addFace(*s.store, "DejaVu Sans", dejaVuPath());
        const QString other = addFace(*s.store, "Other Face");
        QVERIFY(!face.isEmpty() && !other.isEmpty());
        const QString sc = s.newV4Scene();
        const QString c = s.text(sc, QStringLiteral("t"), QStringLiteral("Hello"), face);
        const QString d = s.text(sc, QStringLiteral("u"), QStringLiteral("Hello"));
        const auto get = [&](const char *p) { return s.payload(c + QStringLiteral("*GEOM*%1 GET").arg(QLatin1String(p))); };
        const auto set = [&](const char *p, const char *args) { return s.run(c + QStringLiteral("*GEOM*%1 SET %2").arg(QLatin1String(p), QLatin1String(args))); };
        const auto tableOf = [&](const QString &name) -> const Element * {
            for (native::Container *k : s.in.runtime().preorder(*s.scene(sc)))
                if (getString(kid(&k->get().el, 0x0317)) == name)
                    return v4text::table(native::model::geometryObject(const_cast<Element *>(&k->get().el)));
            return nullptr;
        };
        // FONT_FACE LIST (AD§5.2 [V]): `<face uuid>\t<family>\t<style>\t<file uuid>\t<file name>\t<32-hex hash>`.
        const QString list = s.payload(c + QStringLiteral("*GEOM*FONT_FACE LIST"));
        const QStringList columns = list.split(u'\t');
        QCOMPARE(int(list.split(u'\n').size()), 1);
        QCOMPARE(int(columns.size()), 6);
        QCOMPARE(columns[0], face);
        QCOMPARE(columns[1], QStringLiteral("DejaVu Sans"));
        QCOMPARE(columns[2], QStringLiteral("Book"));
        QVERIFY(columns[3].startsWith(u'<') && columns[3].endsWith(u'>') && columns[3] != face);
        QCOMPARE(columns[4], QStringLiteral("DejaVu Sans[ttf]"));
        QVERIFY(QRegularExpression(QStringLiteral("^[0-9A-Fa-f]{32}$")).match(columns[5]).hasMatch());
        // FONT_FACE SET: the face of the whole text — by `FONT_FACE*<uuid>`, by `<uuid>`, by the `#f` of a face in use.
        QCOMPARE(s.run(d + QStringLiteral("*GEOM*FONT_FACE SET FONT_FACE*") + other), QString());
        QCOMPARE(s.payload(d + QStringLiteral("*GEOM*FONT_FACE LIST")).section(u'\t', 0, 0), other);
        QCOMPARE(v4text::faceCount(tableOf(QStringLiteral("u"))), 1);
        QCOMPARE(s.run(d + QStringLiteral("*GEOM*FONT_FACE SET ") + face), QString());
        QCOMPARE(s.payload(d + QStringLiteral("*GEOM*FONT_FACE LIST")).section(u'\t', 0, 0), face);
        QCOMPARE(s.run(d + QStringLiteral("*GEOM*FONT_FACE SET FONT_FACE*") + other), QString());
        const QString handle = get("EDITOR*FONT_FACE");
        QVERIFY2(handle.startsWith(u'#'), qPrintable(handle));
        QCOMPARE(s.run(d + QStringLiteral("*GEOM*FONT_FACE SET ") + handle), QString());
        QCOMPARE(s.payload(d + QStringLiteral("*GEOM*FONT_FACE LIST")), list);
        QVERIFY(s.run(d + QStringLiteral("*GEOM*FONT_FACE SET")).startsWith(QLatin1String("ERROR")));
        // The uuid is the engine's spelling (TV§14.1): the first three groups byte-reversed
        // against the asset server's id bytes. The other spelling names nothing:
        // `Invalid object location.`; an asset that is no font face: `invalid parameter `.
        {
            const codec::AssetId id = codec::AssetId::parse(face);
            const QByteArray wire = id.wire();
            const QByteArray h = wire.toHex().toUpper();
            QCOMPARE(face.mid(1, 8), QString::fromLatin1(h.mid(6, 2) + h.mid(4, 2) + h.mid(2, 2) + h.mid(0, 2)));
            QCOMPARE(face.mid(10, 4), QString::fromLatin1(h.mid(10, 2) + h.mid(8, 2)));
            QCOMPARE(face.mid(15, 4), QString::fromLatin1(h.mid(14, 2) + h.mid(12, 2)));
            QCOMPARE(face.mid(20, 16), QString::fromLatin1(h.mid(16)));
            const QString hub = QStringLiteral("<%1-%2-%3-%4>").arg(QString::fromLatin1(h.mid(0, 8)), QString::fromLatin1(h.mid(8, 4)), QString::fromLatin1(h.mid(12, 4)),
                                                                  QString::fromLatin1(h.mid(16)));
            QVERIFY(hub != face);
            QVERIFY2(s.run(d + QStringLiteral("*GEOM*EDITOR*FONT_FACE SET ") + hub).contains(QLatin1String("Invalid object location.")),
                     qPrintable(s.run(d + QStringLiteral("*GEOM*EDITOR*FONT_FACE SET ") + hub)));
            QCOMPARE(s.payload(d + QStringLiteral("*GEOM*FONT_FACE LIST")), list);
        }
        QVERIFY(s.run(d + QStringLiteral("*GEOM*FONT_FACE GET")).contains(QLatin1String("invalid command GET")));

        // Letter spacing with a face (TV§5.4, §14.1 C [V]). With an empty selection nothing is
        // stored and GET keeps its value.
        const auto width = [&] {
            render::LiveNode *n = s.node(sc, QStringLiteral("t"));
            const render::BoundingBox b = n ? s.live(sc).geometryBox(*n) : render::BoundingBox{};
            return b.valid ? b.max[0] - b.min[0] : -1.0;
        };
        const auto records = [&](quint32 key) {
            QList<QByteArray> out;
            for (const Element &r : v4text::records(tableOf(QStringLiteral("t")))->children)
                out << tableValue(&r, key)->payload();
            return out;
        };
        const auto styleValue = [&](quint32 key) { return tableValue(v4text::editorStyle(tableOf(QStringLiteral("t"))), key)->payload(); };
        const QByteArray one = f32Bytes({1.0f}), narrow = f32Bytes({0.95f});
        QVERIFY(near(width(), 152.0801));
        QCOMPARE(get("EDITOR*SELECT"), QStringLiteral("0 0 1"));
        QCOMPARE(set("EDITOR*LETTER_SPACING*SCALE", "0.95"), QString());
        QCOMPARE(get("EDITOR*LETTER_SPACING*SCALE"), QStringLiteral("1"));
        QCOMPARE(styleValue(0x2001), one);
        QCOMPARE(records(0x2001), QList<QByteArray>(6, one));
        // With a selection [b, e): the style and the records b … e − 2 — the last selected
        // character is left out — and the terminator a copy of the last character's record.
        QCOMPARE(s.run(c + QStringLiteral("*GEOM*EDITOR*SELECT ALL")), QString());
        QCOMPARE(get("EDITOR*SELECT"), QStringLiteral("0 5 1"));
        QCOMPARE(set("EDITOR*LETTER_SPACING*SCALE", "0.95"), QString());
        QCOMPARE(get("EDITOR*LETTER_SPACING*SCALE"), QStringLiteral("0.95"));
        QCOMPARE(styleValue(0x2001), narrow);
        QCOMPARE(records(0x2001), (QList<QByteArray>{narrow, narrow, narrow, narrow, one, one})); // vectors `after_SELECT_ALL_on_5_chars_SET_0.9`
        // H e l l at 0.95, o at 1 (DejaVu Sans: 1540 + 1260 + 569 + 569 and 1253 of 2048).
        QVERIFY(near(width(), (0.95 * 3938 + 1253) * 60 / 2048, 0.002));
        // `UTF8_TEXT SET` writes every character's record from the style; the terminator stays.
        QCOMPARE(set("UTF8_TEXT", "Hello"), QString());
        QCOMPARE(records(0x2001), (QList<QByteArray>{narrow, narrow, narrow, narrow, narrow, one}));
        QVERIFY(near(width(), 144.4761, 0.002));
        QCOMPARE(get("EDITOR*SELECT"), QStringLiteral("0 5 1")); // not reset by the text
        QCOMPARE(set("EDITOR*LETTER_SPACING*EXTEND_EM", "0.1"), QString()); // the deprecated name of EXTEND_REL
        QCOMPARE(get("EDITOR*LETTER_SPACING*EXTEND_REL"), QStringLiteral("0.1"));
        QCOMPARE(set("EDITOR*LETTER_SPACING*EXTEND_PX", "2"), QString());
        QCOMPARE(get("EDITOR*LETTER_SPACING*EXTEND_ABS"), QStringLiteral("2"));
        QVERIFY(near(width(), 144.4761 + 4 * 8, 0.002)); // four characters spaced, the last selected one not
        QCOMPARE(set("UTF8_TEXT", "Hello"), QString());
        QVERIFY(near(width(), 144.4761 + 5 * 8, 0.002));
        {
            const Element *t = tableOf(QStringLiteral("t"));
            QVERIFY(t);
            QCOMPARE(int(v4text::records(t)->children.size()), 6);
            QList<const Element *> all{v4text::editorStyle(t)};
            for (const Element &r : v4text::records(t)->children)
                all << &r;
            all.removeLast(); // the terminator: as it was
            for (const Element *st : all) {
                QCOMPARE(tableValue(st, 0x2001)->payload(), f32Bytes({0.95f}));
                QCOMPARE(tableValue(st, 0x2002)->payload(), f32Bytes({0.1f}));
                QCOMPARE(tableValue(st, 0x2003)->payload(), f32Bytes({2}));
                QCOMPARE(keysOf(*st), styleOrder());
            }
        }
        // A negative term becomes 0 (TV§14.1 A).
        QCOMPARE(set("EDITOR*LETTER_SPACING*EXTEND_ABS", "-3"), QString());
        QCOMPARE(get("EDITOR*LETTER_SPACING*EXTEND_ABS"), QStringLiteral("0"));
        QVERIFY(set("EDITOR*LETTER_SPACING*SCALE", "wide").startsWith(QLatin1String("ERROR")));
        QVERIFY(s.run(c + QStringLiteral("*GEOM*EDITOR*LETTER_SPACING*KERNING GET")).contains(QLatin1String("invalid command GET")));
        QCOMPARE(set("EDITOR*LETTER_SPACING*SCALE", "1"), QString());
        QCOMPARE(set("EDITOR*LETTER_SPACING*EXTEND_REL", "0"), QString());
        QCOMPARE(set("UTF8_TEXT", "Hello"), QString());
        QVERIFY(near(width(), 152.0801));

        // Size and colour (TV§14.1 C [V]). With an empty selection they change what GET answers
        // and store nothing, not the style either.
        QCOMPARE(s.run(c + QStringLiteral("*GEOM*EDITOR*SELECT RESET")), QString());
        QCOMPARE(get("EDITOR*SELECT"), QStringLiteral("0 0 1"));
        QCOMPARE(set("EDITOR*FONT_SIZE", "300"), QString());
        QCOMPARE(set("EDITOR*COLOR", "0 1 0 0.5"), QString());
        QCOMPARE(get("EDITOR*FONT_SIZE"), QStringLiteral("300"));
        QCOMPARE(get("EDITOR*COLOR"), QStringLiteral("0.000000 1.000000 0.000000 0.500000"));
        QCOMPARE(styleValue(2), hex("58 02 00 00"));
        QCOMPARE(records(2), QList<QByteArray>(6, hex("58 02 00 00")));
        QCOMPARE(records(0x3001), QList<QByteArray>(6, f32Bytes({1, 1, 1, 1})));
        QVERIFY(near(width(), 152.0801));
        // `SELECT SET 1 3`: keys 6 / 5 / 7 = begin / end / cursor; the records 1 and 2 and the style.
        QCOMPARE(set("EDITOR*SELECT", "1 3"), QString());
        QCOMPARE(get("EDITOR*SELECT"), QStringLiteral("1 3 1"));
        QCOMPARE(get("EDITOR*FONT_SIZE"), QStringLiteral("600")); // the selection's value again
        QCOMPARE(tableValue(tableOf(QStringLiteral("t")), 5)->payload(), hex("03 00 00 00"));
        QCOMPARE(tableValue(tableOf(QStringLiteral("t")), 6)->payload(), hex("01 00 00 00"));
        QCOMPARE(tableValue(tableOf(QStringLiteral("t")), 7)->payload(), hex("03 00 00 00"));
        QCOMPARE(set("EDITOR*FONT_SIZE", "300"), QString());
        QCOMPARE(set("EDITOR*COLOR", "0 1 0 0.5"), QString());
        const QByteArray big = hex("58 02 00 00"), small = hex("2c 01 00 00");
        const QByteArray white = f32Bytes({1, 1, 1, 1}), green = f32Bytes({0, 1, 0, 0.5f});
        QCOMPARE(styleValue(2), small);
        QCOMPARE(records(2), (QList<QByteArray>{big, small, small, big, big, big}));
        QCOMPARE(records(0x3001), (QList<QByteArray>{white, green, green, white, white, white}));
        QCOMPARE(get("EDITOR*FONT_SIZE"), QStringLiteral("300"));
        // b > e is swapped, e is cut to the length; a GET over records that differ answers empty.
        QCOMPARE(set("EDITOR*SELECT", "3 1 0"), QString());
        QCOMPARE(get("EDITOR*SELECT"), QStringLiteral("1 3 0"));
        QCOMPARE(set("EDITOR*SELECT", "2 99"), QString());
        QCOMPARE(get("EDITOR*SELECT"), QStringLiteral("2 5 1"));
        QCOMPARE(get("EDITOR*FONT_SIZE"), QString());
        QCOMPARE(get("EDITOR*COLOR"), QString());
        QVERIFY(set("EDITOR*SELECT", "1").startsWith(QLatin1String("ERROR")));
        // Clamps of the size: negative → 0, a fraction is cut.
        QCOMPARE(s.run(c + QStringLiteral("*GEOM*EDITOR*SELECT ALL")), QString());
        QCOMPARE(set("EDITOR*FONT_SIZE", "12.7"), QString());
        QCOMPARE(get("EDITOR*FONT_SIZE"), QStringLiteral("12"));
        QCOMPARE(set("EDITOR*FONT_SIZE", "-4"), QString());
        QCOMPARE(get("EDITOR*FONT_SIZE"), QStringLiteral("0"));
        // With everything selected the terminator follows too (it is a copy of the last character's record).
        QCOMPARE(set("EDITOR*FONT_SIZE", "300"), QString());
        QCOMPARE(set("EDITOR*COLOR", "0 1 0 0.5"), QString());
        QCOMPARE(records(2), QList<QByteArray>(6, small));
        QCOMPARE(records(0x3001), QList<QByteArray>(6, green));
        QVERIFY(near(width(), 152.0801 / 2));
        // `CHAR*…` (TV§14.1 A): the measured forms.
        QCOMPARE(get("CHAR*SIZE"), QStringLiteral("6"));
        QCOMPARE(s.payload(c + QStringLiteral("*GEOM*CHAR*COLOR GET 1")), QStringLiteral("0.000000 1.000000 0.000000 0.500000"));
        QCOMPARE(s.payload(c + QStringLiteral("*GEOM*CHAR*UNDERLINE GET 1")), QStringLiteral("0"));
        QCOMPARE(s.payload(c + QStringLiteral("*GEOM*CHAR*UNDERLINE*THICKNESS_REL GET 5")), QStringLiteral("0.08"));
        QCOMPARE(s.payload(c + QStringLiteral("*GEOM*CHAR*FONT_FACE GET 0")), get("EDITOR*FONT_FACE"));
        for (const char *form : {"CHAR*FONT_SIZE GET 1", "CHAR*MODIFIER GET 1", "CHAR*LETTER_SPACING*SCALE GET 1", "CHAR*COLOR GET", "CHAR*LETTER_SPACING*SCALE GET",
                                 "CHAR*LETTER_SPACING*SCALE SET"})
            QVERIFY2(s.run(c + QStringLiteral("*GEOM*") + QLatin1String(form)).contains(QLatin1String("provided arguments do not match command")), form);
        QCOMPARE(s.run(c + QStringLiteral("*GEOM*CHAR*TERMINATOR_PROPERTY UPDATE")), QString());
        // The text set anew: the records from the style, the terminator kept.
        QCOMPARE(set("UTF8_TEXT", "Hello Hello"), QString());
        QCOMPARE(int(v4text::records(tableOf(QStringLiteral("t")))->children.size()), 12);
        QCOMPARE(records(2), QList<QByteArray>(12, small));
        QCOMPARE(set("UTF8_TEXT", "Hello"), QString());
        QCOMPARE(s.run(c + QStringLiteral("*GEOM*EDITOR*SELECT ALL")), QString());
        QCOMPARE(set("EDITOR*FONT_SIZE", "600"), QString());
        QCOMPARE(set("EDITOR*COLOR", "1 1 1 1"), QString());

        // The bounding box type by command: the container's box follows (TV§5.9).
        const auto box = [&] {
            render::LiveNode *n = s.node(sc, QStringLiteral("t"));
            return n ? s.live(sc).geometryBox(*n) : render::BoundingBox{};
        };
        QCOMPARE(set("TEXT_BOX*SIZE", "300 200"), QString());
        render::BoundingBox b = box();
        QVERIFY(near(b.min[0], 0) && near(b.max[0], 152.0801) && near(b.max[1], 55.6934) && near(b.min[1], -14.1504));
        QCOMPARE(set("RENDERING*BOUNDING_BOX*TYPE", "TEXT_BOX"), QString());
        b = box();
        QVERIFY(near(b.min[0], 0) && near(b.max[0], 300) && near(b.max[1], 55.6934) && near(b.min[1], 55.6934 - 200));
        QCOMPARE(set("TEXT_BOX*ADJUSTMENT", "NONE"), QString());
        b = box();
        QVERIFY(near(b.min[0], 0) && near(b.max[0], 300) && near(b.max[1], 0) && near(b.min[1], -200));
        QCOMPARE(set("RENDERING*BOUNDING_BOX*TYPE", "GEOMETRIC"), QString());
        b = box();
        QVERIFY(b.valid && b.max[0] - b.min[0] < 152.0801 && b.max[1] < 0 && b.min[1] > -70);
        QCOMPARE(set("RENDERING*BOUNDING_BOX*TYPE", "TYPOGRAPHIC"), QString());
        QCOMPARE(set("TEXT_BOX*ADJUSTMENT", "ALIGNMENT"), QString());
        b = box();
        QVERIFY(near(b.max[1], 0) && near(b.min[1], -69.8438)); // the block's top on the origin

        // Everything survives a save and a load.
        QCOMPARE(s.run(c + QStringLiteral("*GEOM*EDITOR*SELECT ALL")), QString());
        QCOMPARE(set("EDITOR*LETTER_SPACING*SCALE", "0.95"), QString());
        QCOMPARE(set("RENDERING*BOUNDING_BOX*TYPE", "TEXT_BOX"), QString());
        const auto saved = s.save(sc, QStringLiteral("commands_saved"));
        QVERIFY(saved);
        Session r(s.store);
        const QString l = r.load(*saved);
        QVERIFY(l.startsWith(u'#'));
        const QString g = l + QStringLiteral("*TREE*$t*GEOM*");
        QCOMPARE(r.payload(g + QStringLiteral("EDITOR*LETTER_SPACING*SCALE GET")), QStringLiteral("0.95"));
        QCOMPARE(r.payload(g + QStringLiteral("RENDERING*BOUNDING_BOX*TYPE GET")), QStringLiteral("TEXT_BOX"));
        QCOMPARE(r.payload(g + QStringLiteral("TEXT_BOX*ADJUSTMENT GET")), QStringLiteral("ALIGNMENT"));
        QCOMPARE(r.payload(g + QStringLiteral("TEXT_BOX*SIZE GET")), QStringLiteral("300 200"));
        QCOMPARE(r.payload(g + QStringLiteral("FONT_FACE LIST")), list);
        const Element root = dataOf(*saved);
        QCOMPARE(keysOf(*textOf(root, QStringLiteral("t"))), engineOrder());
    }

    // M7 (TV§6, §14.1 A, C, G): per-character formatting by command — a selection, then size,
    // colour, modifier, underline and face on it; what is stored, what GET answers for a
    // selection that is not uniform, what the renderer reads, and a save and a load.
    void perCharacterCommands()
    {
        if (dejaVuPath().isEmpty())
            QSKIP("DejaVu Sans not installed");
        Session s;
        const QString face = addFace(*s.store, "DejaVu Sans", dejaVuPath());
        QString boldPath = dejaVuPath();
        boldPath.replace(QLatin1String("DejaVuSans.ttf"), QLatin1String("DejaVuSans-Bold.ttf"));
        const QString other = addFace(*s.store, "DejaVu Sans Bold", QFile::exists(boldPath) ? boldPath : dejaVuPath());
        const QString sc = s.newV4Scene();
        const QString c = s.text(sc, QStringLiteral("t"), QStringLiteral("Hello"), face);
        const auto get = [&](const char *p) { return s.payload(c + QStringLiteral("*GEOM*%1 GET").arg(QLatin1String(p))); };
        const auto set = [&](const char *p, const QString &args) { return s.run(c + QStringLiteral("*GEOM*%1 SET %2").arg(QLatin1String(p), args)); };
        const auto table = [&]() -> const Element * {
            native::Container *k = s.in.runtime().preorder(*s.scene(sc)).value(0);
            return k ? v4text::table(native::model::geometryObject(const_cast<Element *>(&k->get().el))) : nullptr;
        };
        const auto records = [&](quint32 key) {
            QList<QByteArray> out;
            for (const Element &r : v4text::records(table())->children)
                out << tableValue(&r, key)->payload();
            return out;
        };
        const auto geo = [&]() -> const render::LiveGeometry & { return s.node(sc, QStringLiteral("t"))->geometry; };
        const auto layout = [&] { return s.live(sc).textGeometry(*s.node(sc, QStringLiteral("t"))); };
        QVERIFY(s.node(sc, QStringLiteral("t")));

        // Fresh (TV§14.1 A): the modifier NONE, the underline off with a thickness of 0.08.
        QCOMPARE(get("EDITOR*MODIFIER"), QStringLiteral("NONE"));
        QCOMPARE(get("EDITOR*UNDERLINE"), QStringLiteral("0"));
        QCOMPARE(get("EDITOR*UNDERLINE*THICKNESS_REL"), QStringLiteral("0.08"));
        for (const char *p : {"EDITOR*UNDERLINE*THICKNESS_ABS", "EDITOR*UNDERLINE*OFFSET_REL", "EDITOR*UNDERLINE*OFFSET_ABS"})
            QCOMPARE(get(p), QStringLiteral("0"));
        // With an empty selection nothing is stored.
        QCOMPARE(set("EDITOR*MODIFIER", QStringLiteral("SUPERSCRIPT")), QString());
        QCOMPARE(set("EDITOR*UNDERLINE", QStringLiteral("1")), QString());
        QCOMPARE(get("EDITOR*MODIFIER"), QStringLiteral("NONE"));
        QCOMPARE(records(0x1001), QList<QByteArray>(6, hex("01")));
        QCOMPARE(records(0x1101), QList<QByteArray>(6, hex("00")));
        QVERIFY(geo().v4CharSize.isEmpty() && geo().v4CharModifier.isEmpty() && geo().v4CharUnderline.isEmpty() && geo().v4CharFace.isEmpty());

        // The size of the characters 1 and 2.
        QCOMPARE(set("EDITOR*SELECT", QStringLiteral("1 3")), QString());
        QCOMPARE(set("EDITOR*FONT_SIZE", QStringLiteral("1200")), QString());
        QCOMPARE(geo().v4FontSize, 600.0);
        QCOMPARE(geo().v4CharSize, (QList<double>{600, 1200, 1200, 600, 600}));
        {
            const auto t = layout();
            QVERIFY(near(t->glyphs[1].scale, 2 * t->glyphs[0].scale, 1e-9) && near(t->glyphs[3].scale, t->glyphs[0].scale, 1e-9));
            QVERIFY(near(t->chars[2].x - t->chars[1].x, 2 * 1260 * 60.0 / 2048)); // `e` at twice the size
        }
        // The modifier: 1 NONE, 2 SUBSCRIPT, 3 SUPERSCRIPT (key 0x1001).
        QCOMPARE(set("EDITOR*SELECT", QStringLiteral("3 4")), QString());
        QCOMPARE(set("EDITOR*MODIFIER", QStringLiteral("SUPERSCRIPT")), QString());
        QCOMPARE(get("EDITOR*MODIFIER"), QStringLiteral("SUPERSCRIPT"));
        QCOMPARE(records(0x1001), (QList<QByteArray>{hex("01"), hex("01"), hex("01"), hex("03"), hex("01"), hex("01")}));
        QCOMPARE(tableValue(v4text::editorStyle(table()), 0x1001)->payload(), hex("03"));
        QCOMPARE(set("EDITOR*SELECT", QStringLiteral("4 5")), QString());
        QCOMPARE(set("EDITOR*MODIFIER", QStringLiteral("SUBSCRIPT")), QString());
        QCOMPARE(records(0x1001), (QList<QByteArray>{hex("01"), hex("01"), hex("01"), hex("03"), hex("02"), hex("02")})); // the terminator: a copy of the last character
        QCOMPARE(geo().v4CharModifier, (QList<quint8>{1, 1, 1, 3, 2}));
        QVERIFY(set("EDITOR*MODIFIER", QStringLiteral("BOLD")).contains(QLatin1String("provided arguments invalid")));
        {
            const auto t = layout();
            QVERIFY(near(t->glyphs[3].scale, 0.58 * t->glyphs[0].scale, 1e-9));
            QVERIFY(near(t->glyphs[3].y - t->glyphs[0].y, 0.435 * 60) && near(t->glyphs[4].y - t->glyphs[0].y, -0.098 * 60));
        }
        // A selection that is not uniform answers empty.
        QCOMPARE(s.run(c + QStringLiteral("*GEOM*EDITOR*SELECT ALL")), QString());
        QCOMPARE(get("EDITOR*MODIFIER"), QString());
        QCOMPARE(get("EDITOR*FONT_SIZE"), QString());
        QCOMPARE(get("EDITOR*UNDERLINE"), QStringLiteral("0"));
        // The underline of the characters 0 … 2, its numbers, and the text's base position.
        QCOMPARE(set("EDITOR*SELECT", QStringLiteral("0 3")), QString());
        QCOMPARE(set("EDITOR*UNDERLINE", QStringLiteral("1")), QString());
        QCOMPARE(get("EDITOR*UNDERLINE"), QStringLiteral("1"));
        QCOMPARE(records(0x1101), (QList<QByteArray>{hex("01"), hex("01"), hex("01"), hex("00"), hex("00"), hex("00")}));
        QCOMPARE(s.payload(c + QStringLiteral("*GEOM*CHAR*UNDERLINE GET 2")), QStringLiteral("1"));
        QCOMPARE(s.payload(c + QStringLiteral("*GEOM*CHAR*UNDERLINE GET 3")), QStringLiteral("0"));
        {
            // Two bars: the size of the characters 1 and 2 is another, so is their descender and thickness.
            const auto t = layout();
            QCOMPARE(int(t->bars.size()), 2);
            QVERIFY(near(t->bars[0].x1, t->chars[1].x) && near(t->bars[1].x0, t->chars[1].x) && near(t->bars[1].x1, t->chars[3].x));
            QVERIFY(near(t->bars[0].y1 - t->bars[0].y0, 0.08 * 60) && near(t->bars[1].y1 - t->bars[1].y0, 0.08 * 120));
            QVERIFY(s.live(sc).sharpText(*s.node(sc, QStringLiteral("t"))));
            QCOMPARE(s.live(sc).sharpText(*s.node(sc, QStringLiteral("t")))->quadCount(), int(t->glyphs.size()) + 2);
        }
        QCOMPARE(set("EDITOR*UNDERLINE*THICKNESS_REL", QStringLiteral("0.2")), QString());
        QCOMPARE(set("EDITOR*UNDERLINE*THICKNESS_ABS", QStringLiteral("3")), QString());
        QCOMPARE(set("EDITOR*UNDERLINE*OFFSET_REL", QStringLiteral("0.1")), QString());
        QCOMPARE(set("EDITOR*UNDERLINE*OFFSET_ABS", QStringLiteral("-6")), QString());
        QCOMPARE(get("EDITOR*UNDERLINE*THICKNESS_REL"), QStringLiteral("0.2"));
        QCOMPARE(get("EDITOR*UNDERLINE*OFFSET_ABS"), QStringLiteral("-6"));
        QCOMPARE(s.payload(c + QStringLiteral("*GEOM*CHAR*UNDERLINE*THICKNESS_REL GET 0")), QStringLiteral("0.2"));
        QCOMPARE(records(0x044F)[0], f32Bytes({0.2f}));
        QCOMPARE(records(0x044F)[3], f32Bytes({0.08f}));
        QCOMPARE(records(0x0453)[2], f32Bytes({-6.0f}));
        QCOMPARE(set("UNDERLINE*POSITIONING", QStringLiteral("BASELINE")), QString());
        QCOMPARE(geo().v4UnderlinePosition, 4);
        {
            const auto t = layout(); // the first bar: top at the baseline + 0.1 em − 6 = 0, 0.2 em + 3 thick
            QVERIFY(near(t->bars[0].y1, t->chars[0].y) && near(t->bars[0].y0, t->chars[0].y - 15));
        }
        // Another face for the characters 1 and 2: the text lists both, the records name theirs.
        QCOMPARE(set("EDITOR*SELECT", QStringLiteral("1 3")), QString());
        QCOMPARE(set("EDITOR*FONT_FACE", other), QString());
        QCOMPARE(v4text::faceCount(table()), 2);
        QCOMPARE(records(1), (QList<QByteArray>{hex("00 00"), hex("01 00"), hex("01 00"), hex("00 00"), hex("00 00"), hex("00 00")}));
        const QStringList rows = s.payload(c + QStringLiteral("*GEOM*FONT_FACE LIST")).split(u'\n');
        QCOMPARE(int(rows.size()), 2);
        QCOMPARE(rows[0].section(u'\t', 0, 0), face);
        QCOMPARE(rows[1].section(u'\t', 0, 0), other);
        const QString handleOther = get("EDITOR*FONT_FACE");
        QVERIFY(handleOther.startsWith(u'#'));
        QCOMPARE(s.payload(c + QStringLiteral("*GEOM*CHAR*FONT_FACE GET 2")), handleOther);
        QVERIFY(s.payload(c + QStringLiteral("*GEOM*CHAR*FONT_FACE GET 0")) != handleOther);
        QCOMPARE(s.payload(handleOther + QStringLiteral("*UUID GET")), other);
        QCOMPARE(s.run(c + QStringLiteral("*GEOM*EDITOR*SELECT ALL")), QString());
        QCOMPARE(get("EDITOR*FONT_FACE"), QString()); // two faces in the selection
        QCOMPARE(int(geo().v4CharFace.size()), 5);
        QVERIFY(geo().v4CharFace[1] != geo().v4CharFace[0] && geo().v4CharFace[2] == geo().v4CharFace[1] && geo().v4CharFace[3] == geo().v4CharFace[0]);
        {
            const auto t = layout();
            QVERIFY(t->glyphs[1].font != t->glyphs[0].font && t->glyphs[2].font == t->glyphs[1].font && t->glyphs[3].font == t->glyphs[0].font);
        }
        // A colour for one character; the bar of an underlined character has its colour.
        QCOMPARE(set("EDITOR*SELECT", QStringLiteral("0 1")), QString());
        QCOMPARE(set("EDITOR*COLOR", QStringLiteral("1 0 0 1")), QString());
        QCOMPARE(geo().v4CharColor[0], (std::array<float, 4>{1, 0, 0, 1}));
        QCOMPARE(geo().v4CharColor[1], (std::array<float, 4>{1, 1, 1, 1}));
        {
            const auto sharp = s.live(sc).sharpText(*s.node(sc, QStringLiteral("t")));
            const auto t = layout();
            QVERIFY(sharp && sharp->vertexTint);
            const qsizetype firstBar = t->glyphs.size() * 4;
            QCOMPARE(sharp->vertices[firstBar].g, 0.0f); // the bar of character 0: red
            QCOMPARE(sharp->vertices[firstBar].r, 1.0f);
            QCOMPARE(sharp->vertices[firstBar + 4].g, 1.0f);
        }

        // A save and a load keep every record, both faces in the link list, and the picture's inputs.
        const QList<QByteArray> sizes = records(2), faces = records(1), modifiers = records(0x1001), underlines = records(0x1101), colours = records(0x3001);
        const auto saved = s.save(sc, QStringLiteral("per_character"));
        QVERIFY(saved);
        QCOMPARE(int(typesOf(*saved).count(321)), 2);
        Session r(s.store);
        const QString l = r.load(*saved);
        QVERIFY(l.startsWith(u'#'));
        const Element root = dataOf(*saved);
        const Element *st = textOf(root, QStringLiteral("t"));
        QVERIFY(st);
        QCOMPARE(keysOf(*st), engineOrder());
        const auto savedRecords = [&](quint32 key) {
            QList<QByteArray> out;
            for (const Element &rec : v4text::records(st)->children)
                out << tableValue(&rec, key)->payload();
            return out;
        };
        QCOMPARE(savedRecords(2), sizes);
        QCOMPARE(savedRecords(1), faces);
        QCOMPARE(savedRecords(0x1001), modifiers);
        QCOMPARE(savedRecords(0x1101), underlines);
        QCOMPARE(savedRecords(0x3001), colours);
        const render::LiveGeometry &loaded = r.node(l, QStringLiteral("t"))->geometry;
        QCOMPARE(loaded.v4CharSize, geo().v4CharSize);
        QCOMPARE(loaded.v4CharModifier, geo().v4CharModifier);
        QCOMPARE(int(loaded.v4CharFace.size()), 5);
        QVERIFY(loaded.v4CharFace[1] != loaded.v4CharFace[0]);
        const QStringList loadedRows = r.payload(l + QStringLiteral("*TREE*$t*GEOM*FONT_FACE LIST")).split(u'\n');
        QCOMPARE(int(loadedRows.size()), 2);
        QCOMPARE(loadedRows[1].section(u'\t', 0, 0), other);
        {
            const auto a = layout();
            const auto b = r.live(l).textGeometry(*r.node(l, QStringLiteral("t")));
            QCOMPARE(a->glyphs.size(), b->glyphs.size());
            for (qsizetype i = 0; i < a->glyphs.size(); ++i)
                QVERIFY(near(a->glyphs[i].x, b->glyphs[i].x) && near(a->glyphs[i].y, b->glyphs[i].y) && near(a->glyphs[i].scale, b->glyphs[i].scale, 1e-9));
            QCOMPARE(a->bars.size(), b->bars.size());
        }

        // The whole text back to one face: the other one leaves the text's list.
        QCOMPARE(s.run(c + QStringLiteral("*GEOM*EDITOR*SELECT ALL")), QString());
        QCOMPARE(set("EDITOR*FONT_FACE", face), QString());
        QCOMPARE(v4text::faceCount(table()), 1);
        QCOMPARE(records(1), QList<QByteArray>(6, hex("00 00")));
        QVERIFY(geo().v4CharFace.isEmpty());
        // `UTF8_TEXT SET` makes every character the editor style again.
        QCOMPARE(set("UTF8_TEXT", QStringLiteral("Hello")), QString());
        // (the style holds what the last SETs wrote: SUBSCRIPT, underlined)
        QVERIFY(geo().v4CharSize.isEmpty());
        QCOMPARE(geo().v4CharModifier, QList<quint8>(5, 2));
        QCOMPARE(int(geo().v4CharUnderline.size()), 5);
        QCOMPARE(int(layout()->bars.size()), 1);
        QCOMPARE(get("EDITOR*MODIFIER"), QStringLiteral("SUBSCRIPT"));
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
    TstTextV4 t;
    return QTest::qExec(&t, argc, argv);
}

#include "tst_text_v4.moc"
