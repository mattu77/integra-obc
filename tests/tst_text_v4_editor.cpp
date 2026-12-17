// The V4 text editor's rows of milestones M1, M2, M4, M5, M6, M7 and M8 (specs/render/text-v4.md TV§10): the real form
// (EditorForm, buildTextV4Editor) over the editor's model, against the native interpreter in
// process, with a private in-memory asset store and a font face of the free DejaVu Sans.
// Every new control: the renderer's value shown by the widget, the widget's change read back
// from the renderer, one undo step; percent fields; the letter spacing row and the face; no
// row for what is not drawn yet. M2: the Font Family and Font Style lists filled from the font
// library, search by typing, favourites, Update Font Library, the asset slot, and the mark of
// a face that cannot be loaded. Nothing outside the process is contacted, and the settings go
// to a temporary directory. `OBC_TV_GRAB_DIR=<dir>` saves pictures of the form there.
#include "TextV4TestUtil.h"

#include "Theme.h"
#include "model/PropertyEditors.h"
#include "model/PropertyModel.h"
#include "native/testing/NativeBackend.h"
#include "props/EditorForm.h"
#include "props/PropWidgets.h"
#include "props/TextV4Editor.h"

#include <QAbstractButton>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCompleter>
#include <QLineEdit>
#include <QSettings>
#include <QElapsedTimer>
#include <QLabel>
#include <QSignalSpy>
#include <QToolButton>

#include <memory>

using namespace obc;
using namespace obc::props;

namespace {

enum class Kind { Number, Segmented };

struct Editor {
    std::unique_ptr<PropertyModel> model;
    std::unique_ptr<ui::EditorForm> form;
};

struct Control {
    const char *key;
    Kind kind;
    const char *set;   // the renderer is SET to this …
    const char *shows; // … and the widget shows this
    const char *edit;  // the user changes the widget to this …
    const char *gets;  // … and the renderer's GET answers this
};

// The rows TV§10 gives to M1, and the percent field that was there before.
QList<Control> controlTable()
{
    return {
        {"TEXT_BOX*ADJUSTMENT", Kind::Segmented, "NONE", "NONE", "ALIGNMENT", "ALIGNMENT"},
        {"RENDERING*BOUNDING_BOX*TYPE", Kind::Segmented, "GEOMETRIC", "GEOMETRIC", "TEXT_BOX", "TEXT_BOX"},
        {"LINE_HEIGHT*SCALE", Kind::Number, "0.85", "85", "77", "0.77"},
        {"LINE_HEIGHT*EXTEND_REL", Kind::Number, "0.5", "0.5", "0.25", "0.25"},
        {"EDITOR*LETTER_SPACING*SCALE", Kind::Number, "0.95", "95", "90", "0.9"},
        {"EDITOR*LETTER_SPACING*EXTEND_REL", Kind::Number, "0.5", "0.5", "0.25", "0.25"},
        {"EDITOR*LETTER_SPACING*EXTEND_ABS", Kind::Number, "2", "2", "3", "3"},
        // M5: tabs and the sizes of the automatic font size (shown as value / 10).
        {"WHITESPACE*TAB_MODE", Kind::Segmented, "SPACE", "SPACE", "GLYPH", "GLYPH"},
        {"WHITESPACE*TAB_STOP_WIDTH", Kind::Number, "99", "99", "120", "120"},
        {"AUTO_FONT_SIZE*MIN_SIZE", Kind::Number, "200", "20", "25", "250"},
        {"AUTO_FONT_SIZE*MAX_SIZE", Kind::Number, "400", "40", "45.5", "455"},
        // M7: the styles of the characters and the underline of the text.
        {"UNDERLINE*POSITIONING", Kind::Segmented, "BASELINE", "BASELINE", "DESCENDER", "DESCENDER"},
        {"EDITOR*UNDERLINE*THICKNESS_REL", Kind::Number, "0.2", "0.2", "0.1", "0.1"},
        {"EDITOR*UNDERLINE*OFFSET_ABS", Kind::Number, "2", "2", "-3", "-3"},
        // M6: orientation and script direction.
        {"LAYOUT*HORIZONTAL*SCRIPT_DIRECTION", Kind::Segmented, "RIGHT_TO_LEFT", "RIGHT_TO_LEFT", "LEFT_TO_RIGHT", "LEFT_TO_RIGHT"},
        {"LAYOUT", Kind::Segmented, "VERTICAL", "VERTICAL", "HORIZONTAL", "HORIZONTAL"},
    };
}

} // namespace

class TstTextV4Editor : public QObject
{
    Q_OBJECT

    std::unique_ptr<native::NativeBackend> m_backend;
    std::shared_ptr<native::MemoryAssetStore> m_store;
    QString m_face;
    QString m_other, m_bold, m_ghost; // another family; DejaVu Sans Bold (when installed); a face without a font file
    QString m_scene, m_text;

    static QComboBox *combo(const Editor &e, const char *name) { return e.form->findChild<QComboBox *>(QLatin1String(name)); }
    static QToolButton *button(const Editor &e, const char *name) { return e.form->findChild<QToolButton *>(QLatin1String(name)); }
    static QLabel *warning(const Editor &e) { return e.form->findChild<QLabel *>(QStringLiteral("fontFaceWarning")); }
    static QStringList slotTexts(const Editor &e)
    {
        QStringList out;
        if (const ui::AssetSlot *slot = e.form->findChild<ui::AssetSlot *>())
            for (const QLabel *l : slot->findChildren<QLabel *>())
                if (!l->text().isEmpty())
                    out << l->text();
        return out;
    }
    static QStringList itemsOf(const QComboBox *c)
    {
        QStringList out;
        for (int i = 0; i < c->count(); ++i)
            out << (c->itemData(i, Qt::AccessibleDescriptionRole).toString() == QLatin1String("separator") ? QStringLiteral("-") : c->itemText(i));
        return out;
    }
    static void choose(QComboBox *c, const QString &text)
    {
        const int i = c->findText(text);
        QVERIFY2(i >= 0, qPrintable(text));
        c->setCurrentIndex(i);
        emit c->activated(i);
    }
    // The face the renderer names for the text: "<uuid>\t<family>\t<style>".
    QString faceOfText() { return geom(QStringLiteral("FONT_FACE LIST")).section(u'\t', 0, 2); }
    static void grab(const Editor &e, const char *name)
    {
        const QString dir = qEnvironmentVariable("OBC_TV_GRAB_DIR");
        if (dir.isEmpty())
            return;
        QCoreApplication::processEvents();
        QVERIFY(e.form->grab().save(dir + u'/' + QLatin1String(name) + QStringLiteral(".png")));
    }

    QString sync(const QString &command)
    {
        auto f = m_backend->request(command);
        QElapsedTimer t;
        t.start();
        while (!f.isFinished() && t.elapsed() < 20000)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        if (!f.isFinished())
            return QStringLiteral("ERROR timeout");
        const EngineReply r = f.result();
        return r.error ? QStringLiteral("ERROR ") + r.errorReason : r.payload;
    }
    QString geom(const QString &rest) { return sync(m_text + QStringLiteral("*GEOM*") + rest); }

    static bool refresh(PropertyModel &m)
    {
        QSignalSpy spy(&m, &PropertyModel::refreshed);
        m.refresh();
        return spy.wait(5000);
    }
    bool settle(Editor &e)
    {
        QElapsedTimer t;
        t.start();
        do {
            QTest::qWait(45); // past the 30 Hz limit of gestures
        } while ((m_backend->pendingCount() > 0 || e.model->isRefreshing() || e.model->gestureActive()) && t.elapsed() < 5000);
        return refresh(*e.model);
    }

    // A V4 scene with one text, with the DejaVu face or without a face.
    void newText(bool face = true)
    {
        m_scene = sync(QStringLiteral("SCENE NEW \"\" \"\"")).section(u'*', 1);
        sync(m_scene + QStringLiteral("*RENDERENGINE_VERSION SET V4"));
        m_text = sync(m_scene + QStringLiteral("*TREE CREATE TOP"));
        sync(m_text + QStringLiteral("*NAME SET tv_text"));
        sync(m_text + QStringLiteral("*GEOM SET BUILT_IN*GEOM*TEXT"));
        if (face)
            QCOMPARE(geom(QStringLiteral("FONT_FACE SET ") + m_face), QString());
        geom(QStringLiteral("UTF8_TEXT SET Hello"));
    }
    Editor open()
    {
        Editor e;
        e.model = std::make_unique<PropertyModel>(m_backend.get());
        e.model->setFields(textV4Fields());
        e.model->setTargets({{m_scene, m_text, m_text + QStringLiteral("*GEOM")}});
        e.form = std::make_unique<ui::EditorForm>(e.model.get(), QStringLiteral("TextV4"));
        ui::buildTextV4Editor(e.form.get());
        e.form->resize(420, 900);
        e.form->updateFromModel();
        refresh(*e.model);
        return e;
    }
    static QWidget *widget(const Editor &e, const QString &key, Kind kind)
    {
        return kind == Kind::Number ? static_cast<QWidget *>(e.form->numberField(key)) : static_cast<QWidget *>(e.form->segmented(key));
    }
    static QString shown(const Editor &e, const QString &key, Kind kind)
    {
        if (kind == Kind::Number)
            return QString::number(e.form->numberField(key)->value());
        return e.model->field(key)->items.value(e.form->segmented(key)->current()).name;
    }
    static void edit(const Editor &e, const QString &key, Kind kind, const QString &value)
    {
        if (kind == Kind::Number) {
            e.form->numberField(key)->typeAndCommit(value);
            return;
        }
        const FieldDef *def = e.model->field(key);
        for (int i = 0; i < def->items.size(); ++i)
            if (def->items[i].name == value)
                e.form->segmented(key)->button(i)->click();
    }

private slots:
    void initTestCase()
    {
        if (tv4::dejaVuPath().isEmpty())
            QSKIP("DejaVu Sans not installed");
        m_store = std::make_shared<native::MemoryAssetStore>();
        m_store->addFolder(tv4::kFolder);
        m_backend = std::make_unique<native::NativeBackend>();
        m_backend->setAssetStore(m_store);
        m_backend->start();
        m_face = tv4::addFace(*m_store, "DejaVu Sans", tv4::dejaVuPath());
        QVERIFY(!m_face.isEmpty());
        // More of the library (all with the free DejaVu Sans): another family, a face without
        // its font file, and a second style of DejaVu Sans imported by OBC's font import.
        m_other = tv4::addFace(*m_store, "Aaa Test", tv4::dejaVuPath());
        m_ghost = tv4::addFace(*m_store, "Ghost Family");
        QVERIFY(!m_other.isEmpty() && !m_ghost.isEmpty());
        const QString bold = tv4::dejaVuPath().replace(QLatin1String("DejaVuSans.ttf"), QLatin1String("DejaVuSans-Bold.ttf"));
        if (QFile::exists(bold)) {
            const QString task = sync(QStringLiteral("IMPORTER*TASKS NEW \"%1\"").arg(bold));
            sync(task + QStringLiteral("*DB_LOCATION SET \"/Fonts\""));
            const QString r = sync(task + QStringLiteral(" START"));
            QVERIFY2(r.endsWith(QLatin1String("[NEW_IMPORTED]")), qPrintable(r));
            m_bold = r.section(u'\t', 0, 0);
        }
    }

    void cleanupTestCase() { m_backend.reset(); }

    // The field table and the form: the labels of TV§10, Sharp for RAZOR, and nothing for the
    // milestones that are not implemented.
    void rows()
    {
        const QList<FieldDef> fields = textV4Fields();
        const auto field = [&](const char *key) -> const FieldDef * {
            for (const FieldDef &f : fields)
                if (f.key == QLatin1String(key))
                    return &f;
            return nullptr;
        };
        const auto words = [&](const char *key) {
            QStringList names, labels;
            for (const auto &item : field(key)->items) {
                names << item.name;
                labels << item.label;
            }
            return names.join(u' ') + QStringLiteral(" | ") + labels.join(u'/');
        };
        QVERIFY(field("TEXT_BOX*ADJUSTMENT") && field("RENDERING*BOUNDING_BOX*TYPE") && field("LINE_HEIGHT*EXTEND_REL"));
        QCOMPARE(words("TEXT_BOX*ADJUSTMENT"), QStringLiteral("NONE ALIGNMENT FIRST_LINE | None/Alignment/First Line"));
        QCOMPARE(words("RENDERING*BOUNDING_BOX*TYPE"), QStringLiteral("TYPOGRAPHIC GEOMETRIC TEXT_BOX | Typographic/Geometric/Text Box"));
        QCOMPARE(words("RENDERING*METHOD"), QStringLiteral("GEOMETRY RAZOR | Geometry/Sharp"));
        // Style SETs act on the selection: select all first (TV§10).
        // A GET over selected characters that differ answers nothing: shown as mixed (M7).
        for (const char *key : {"EDITOR*LETTER_SPACING*SCALE", "EDITOR*LETTER_SPACING*EXTEND_REL", "EDITOR*LETTER_SPACING*EXTEND_ABS", "EDITOR*FONT_SIZE", "EDITOR*COLOR",
                                "EDITOR*MODIFIER", "EDITOR*UNDERLINE", "EDITOR*UNDERLINE*THICKNESS_REL", "EDITOR*UNDERLINE*THICKNESS_ABS",
                                "EDITOR*UNDERLINE*OFFSET_REL", "EDITOR*UNDERLINE*OFFSET_ABS"}) {
            QVERIFY2(field(key), key);
            QCOMPARE(field(key)->pre, QStringLiteral("*EDITOR*SELECT ALL"));
            QVERIFY2(field(key)->emptyIsMixed, key);
        }
        QCOMPARE(field("EDITOR*FONT_FACE")->pre, QStringLiteral("*EDITOR*SELECT ALL"));
        QCOMPARE(words("EDITOR*MODIFIER"), QStringLiteral("NONE SUBSCRIPT SUPERSCRIPT | None/Subscript/Superscript"));
        QCOMPARE(words("UNDERLINE*POSITIONING"), QStringLiteral("BASELINE HALF_DESCENDER DESCENDER | Baseline/Half Descender/Descender"));
        QVERIFY(field("UNDERLINE*POSITIONING")->pre.isEmpty()); // the text's, not the selection's
        QCOMPARE(field("EDITOR*LETTER_SPACING*SCALE")->scale, 100.0);
        QCOMPARE(field("LINE_HEIGHT*SCALE")->scale, 100.0);
        // No field, so no row, for what later milestones bring.
        for (const FieldDef &f : fields)
            for (const char *later : {"SKIP_MODE", "SPLIT", "VARIABLE", "RAZOR*FONT_COLOR", "COLOR_BLENDING", "BCLOSENESS", "DEBUG", "CHAR*"})
                QVERIFY2(!f.key.contains(QLatin1String(later)), qPrintable(f.key));
        // M5 and M6 (TV§10): the words of the commands and the labels of the guide.
        QCOMPARE(words("LAYOUT"), QStringLiteral("HORIZONTAL VERTICAL | Horizontal/Vertical"));
        QCOMPARE(words("LAYOUT*HORIZONTAL*SCRIPT_DIRECTION"), QStringLiteral("LEFT_TO_RIGHT RIGHT_TO_LEFT | Left to right/Right to left"));
        QCOMPARE(words("LAYOUT*VERTICAL*COLUMN_PROGRESSION"), QStringLiteral("LEFT_TO_RIGHT RIGHT_TO_LEFT | Left to right/Right to left"));
        QCOMPARE(words("WHITESPACE*TAB_MODE"), QStringLiteral("TAB_STOP SPACE GLYPH | Tab Stop/Space/Glyph"));
        QVERIFY(field("AUTO_FONT_SIZE*ACTIVE") && field("WHITESPACE*TAB_STOP_WIDTH"));
        QCOMPARE(field("AUTO_FONT_SIZE*MIN_SIZE")->scale, 0.1);
        QCOMPARE(field("AUTO_FONT_SIZE*MAX_SIZE")->scale, 0.1);

        newText();
        Editor e = open();
        e.form->show();
        QVERIFY(QTest::qWaitForWindowExposed(e.form.get()));
        QStringList sections, texts;
        for (const ui::Section *s : e.form->findChildren<ui::Section *>())
            sections << s->title();
        QCOMPARE(sections, (QStringList{QStringLiteral("Font"), QStringLiteral("Basic Styling"), QStringLiteral("Layout"), QStringLiteral("Advanced Styling"),
                                         QStringLiteral("Font Effects"), QStringLiteral("Rendering"), QStringLiteral("Sharp"), QStringLiteral("Geometry")}));
        for (const QLabel *l : e.form->findChildren<QLabel *>())
            texts << l->text();
        for (const QAbstractButton *b : e.form->findChildren<QAbstractButton *>())
            texts << b->text();
        for (const char *label : {"Adjustment", "Line Height", "Letter Spacing", "Bounding Box", "Method", "Text Box", "Orientation", "Script Direction", "Column Order",
                                  "Automatic Font Size", "Minimum", "Maximum", "Tab Mode", "Tab Stop Width", "Effects", "Underline", "Underline Position", "Thickness",
                                  "Offset", "Bold", "Shear", "Scale", "Draw as Texture", "Level of Details", "Blur", "Extrusion", "Type", "Depth", "Size",
                                  "Shading Angle", "Visualise Backface", "Cubic Mode", "Scaling", "Translation", "UV Rotation"})
            QVERIFY2(texts.contains(QLatin1String(label)), label);
        for (const char *word : {"Sharp", "Typographic", "Geometric", "First Line", "Alignment", "Horizontal", "Vertical", "Left to right", "Right to left", "Tab Stop",
                                 "Space", "Glyph", "Subscript", "Superscript", "Baseline", "Half Descender", "Descender"})
            QVERIFY2(texts.contains(QLatin1String(word)), word);
        for (const QString &t : std::as_const(texts)) {
            QVERIFY2(!t.contains(QLatin1String("Razor"), Qt::CaseInsensitive), qPrintable(t));
            QVERIFY2(!t.contains(QLatin1String("Engine")), qPrintable(t));
        }
        // Every row of the form is usable: nothing disabled.
        for (const Control &c : controlTable()) {
            QWidget *w = widget(e, QLatin1String(c.key), c.kind);
            QVERIFY2(w, c.key);
            QVERIFY2(w->isVisibleTo(e.form.get()) && w->isEnabled(), c.key);
        }
    }

    void controls_data()
    {
        QTest::addColumn<int>("index");
        const QList<Control> all = controlTable();
        for (int i = 0; i < all.size(); ++i)
            QTest::newRow(all[i].key) << i;
    }

    // One control: GET → widget, widget → SET, one undo step.
    void controls()
    {
        QFETCH(int, index);
        const Control c = controlTable().at(index);
        const QString key = QLatin1String(c.key);
        newText();
        Editor e = open();
        e.form->show();
        QWidget *w = widget(e, key, c.kind);
        QVERIFY(w);
        QVERIFY(w->isVisibleTo(e.form.get()));
        QVERIFY2(w->isEnabled(), c.key);

        // The renderer's value, changed from outside, is shown after a refresh. A style of the
        // characters is set on a selection (TV§14.1 C): the whole text.
        if (key.startsWith(QLatin1String("EDITOR*")))
            QCOMPARE(geom(QStringLiteral("EDITOR*SELECT ALL")), QString());
        QCOMPARE(geom(key + QStringLiteral(" SET ") + QLatin1String(c.set)), QString());
        const QString before = geom(key + QStringLiteral(" GET"));
        QCOMPARE(before, QLatin1String(c.set));
        QVERIFY(refresh(*e.model));
        QCOMPARE(shown(e, key, c.kind), QLatin1String(c.shows));

        // The user's change reaches the renderer.
        edit(e, key, c.kind, QLatin1String(c.edit));
        QTRY_COMPARE_WITH_TIMEOUT(geom(key + QStringLiteral(" GET")), QLatin1String(c.gets), 5000);
        QVERIFY(settle(e));
        QVERIFY(!e.model->gestureActive());

        // One undo step takes exactly it back, and the widget follows.
        QVERIFY(!sync(QStringLiteral("UNDOREDO UNDO")).startsWith(QLatin1String("ERROR")));
        QCOMPARE(geom(key + QStringLiteral(" GET")), before);
        QVERIFY(refresh(*e.model));
        QCOMPARE(shown(e, key, c.kind), QLatin1String(c.shows));
        QVERIFY(!sync(QStringLiteral("UNDOREDO REDO")).startsWith(QLatin1String("ERROR")));
        QCOMPARE(geom(key + QStringLiteral(" GET")), QLatin1String(c.gets));
    }

    // TV§10, M7: the selection of the text box is the renderer's selection (`EDITOR*SELECT SET
    // <b> <e>`; without one, `EDITOR*SELECT ALL`), the style rows act on it and show its
    // values — nothing chosen where the selected characters differ —, and every change is one
    // undo step.
    void selectionAndStyle()
    {
        newText();
        Editor e = open();
        e.form->show();
        QVERIFY(QTest::qWaitForWindowExposed(e.form.get()));
        auto *box = e.form->findChild<ui::CommitTextEdit *>();
        QVERIFY(box);
        QCOMPARE(box->toPlainText(), QStringLiteral("Hello"));
        const auto select = [&](int b, int end) {
            QTextCursor c = box->textCursor();
            c.setPosition(b);
            c.setPosition(end, QTextCursor::KeepAnchor);
            box->setTextCursor(c);
        };
        const auto record = [&](int i, const QString &property) { return geom(QStringLiteral("CHAR*%1 GET %2").arg(property).arg(i)); };
        ui::NumberField *size = e.form->numberField(QStringLiteral("EDITOR*FONT_SIZE"));
        // The Effects row: three toggle buttons.
        const auto effect = [&](const char *name) -> QToolButton * {
            for (QToolButton *b : e.form->findChildren<QToolButton *>())
                if (b->property("effect").toString() == QLatin1String(name))
                    return b;
            return nullptr;
        };
        QToolButton *sub = effect("SUBSCRIPT"), *super = effect("SUPERSCRIPT"), *underline = effect("UNDERLINE");
        QVERIFY(size && sub && super && underline);
        for (QWidget *w : {static_cast<QWidget *>(size), static_cast<QWidget *>(sub), static_cast<QWidget *>(super), static_cast<QWidget *>(underline)})
            QVERIFY(w->isVisibleTo(e.form.get()) && w->isEnabled());
        QVERIFY(!sub->isChecked() && !super->isChecked() && !underline->isChecked());
        // Opening the form sends no selection: the scene is as it was.
        QCOMPARE(geom(QStringLiteral("EDITOR*SELECT GET")), QStringLiteral("0 0 1"));

        // The characters 1 and 2 selected in the box.
        select(1, 3);
        QTRY_COMPARE_WITH_TIMEOUT(geom(QStringLiteral("EDITOR*SELECT GET")), QStringLiteral("1 3 1"), 5000);
        QVERIFY(settle(e));
        QCOMPARE(size->value(), 60.0);
        // Font Size acts on them: one undo step.
        size->typeAndCommit(QStringLiteral("120"));
        QTRY_COMPARE_WITH_TIMEOUT(geom(QStringLiteral("EDITOR*FONT_SIZE GET")), QStringLiteral("1200"), 5000);
        QVERIFY(settle(e));
        QCOMPARE(size->value(), 120.0);
        QCOMPARE(geom(QStringLiteral("EDITOR*SELECT GET")), QStringLiteral("1 3 1"));
        const auto sizesOf = [&] {
            QStringList out;
            for (int i = 0; i < 5; ++i) {
                sync(m_text + QStringLiteral("*GEOM*EDITOR*SELECT SET %1 %2").arg(i).arg(i + 1));
                out << geom(QStringLiteral("EDITOR*FONT_SIZE GET"));
            }
            sync(m_text + QStringLiteral("*GEOM*EDITOR*SELECT SET 1 3"));
            return out.join(u' ');
        };
        QCOMPARE(sizesOf(), QStringLiteral("600 1200 1200 600 600"));
        // The modifier and the underline of the selection.
        sub->click();
        QTRY_COMPARE_WITH_TIMEOUT(geom(QStringLiteral("EDITOR*MODIFIER GET")), QStringLiteral("SUBSCRIPT"), 5000);
        QVERIFY(settle(e));
        QVERIFY(sub->isChecked() && !super->isChecked());
        super->click(); // the other value of the modifier
        QTRY_COMPARE_WITH_TIMEOUT(geom(QStringLiteral("EDITOR*MODIFIER GET")), QStringLiteral("SUPERSCRIPT"), 5000);
        QVERIFY(settle(e));
        QVERIFY(!sub->isChecked() && super->isChecked());
        super->click(); // off again: NONE
        QTRY_COMPARE_WITH_TIMEOUT(geom(QStringLiteral("EDITOR*MODIFIER GET")), QStringLiteral("NONE"), 5000);
        QVERIFY(settle(e));
        super->click();
        QTRY_COMPARE_WITH_TIMEOUT(geom(QStringLiteral("EDITOR*MODIFIER GET")), QStringLiteral("SUPERSCRIPT"), 5000);
        QVERIFY(settle(e));
        underline->click();
        QTRY_COMPARE_WITH_TIMEOUT(geom(QStringLiteral("EDITOR*UNDERLINE GET")), QStringLiteral("1"), 5000);
        QVERIFY(settle(e));
        QCOMPARE(record(1, QStringLiteral("UNDERLINE")), QStringLiteral("1"));
        QCOMPARE(record(3, QStringLiteral("UNDERLINE")), QStringLiteral("0"));
        QVERIFY(super->isChecked() && !sub->isChecked() && underline->isChecked());
        // The colour of the selection, through the model as the colour well does.
        QVERIFY(e.model->commit(QStringLiteral("EDITOR*COLOR"), QVariant::fromValue(QList<double>{1, 0, 0, 1})));
        QTRY_COMPARE_WITH_TIMEOUT(record(2, QStringLiteral("COLOR")), QStringLiteral("1.000000 0.000000 0.000000 1.000000"), 5000);
        QCOMPARE(record(0, QStringLiteral("COLOR")), QStringLiteral("1.000000 1.000000 1.000000 1.000000"));
        QVERIFY(settle(e));
        grab(e, "text_v4_selection");

        // Another selection shows its own values.
        select(3, 5);
        QTRY_COMPARE_WITH_TIMEOUT(geom(QStringLiteral("EDITOR*SELECT GET")), QStringLiteral("3 5 1"), 5000);
        QVERIFY(settle(e));
        QCOMPARE(size->value(), 60.0);
        QVERIFY(!super->isChecked() && !sub->isChecked() && !underline->isChecked());
        // A selection across characters that differ: nothing is shown as the value.
        select(0, 3);
        QTRY_COMPARE_WITH_TIMEOUT(geom(QStringLiteral("EDITOR*SELECT GET")), QStringLiteral("0 3 1"), 5000);
        QVERIFY(settle(e));
        QVERIFY(e.model->value(QStringLiteral("EDITOR*FONT_SIZE")).mixed);
        QVERIFY(e.model->value(QStringLiteral("EDITOR*MODIFIER")).mixed);
        QVERIFY(e.model->value(QStringLiteral("EDITOR*COLOR")).mixed);
        QVERIFY(e.model->value(QStringLiteral("EDITOR*UNDERLINE")).mixed);
        QVERIFY(!super->isChecked() && !sub->isChecked() && !underline->isChecked());
        QVERIFY(!super->toolTip().isEmpty() && !underline->toolTip().isEmpty());
        grab(e, "text_v4_selection_mixed");
        // Without a selection in the box the rows act on the whole text.
        select(2, 2);
        QTRY_COMPARE_WITH_TIMEOUT(geom(QStringLiteral("EDITOR*SELECT GET")), QStringLiteral("0 5 1"), 5000);
        QVERIFY(settle(e));
        QVERIFY(e.model->value(QStringLiteral("EDITOR*FONT_SIZE")).mixed);
        size->typeAndCommit(QStringLiteral("30"));
        QTRY_COMPARE_WITH_TIMEOUT(geom(QStringLiteral("EDITOR*FONT_SIZE GET")), QStringLiteral("300"), 5000);
        QVERIFY(settle(e));
        QCOMPARE(sizesOf(), QStringLiteral("300 300 300 300 300"));
        sync(m_text + QStringLiteral("*GEOM*EDITOR*SELECT ALL"));
        // One undo step takes exactly that change back.
        QVERIFY(!sync(QStringLiteral("UNDOREDO UNDO")).startsWith(QLatin1String("ERROR")));
        QCOMPARE(sizesOf(), QStringLiteral("600 1200 1200 600 600"));
        QVERIFY(!sync(QStringLiteral("UNDOREDO UNDO")).startsWith(QLatin1String("ERROR"))); // the colour
        QCOMPARE(record(2, QStringLiteral("COLOR")), QStringLiteral("1.000000 1.000000 1.000000 1.000000"));
        QVERIFY(!sync(QStringLiteral("UNDOREDO UNDO")).startsWith(QLatin1String("ERROR"))); // the underline
        QCOMPARE(record(1, QStringLiteral("UNDERLINE")), QStringLiteral("0"));

        // A selection the renderer holds (another editor's, a loaded scene's) is shown in the box.
        sync(m_text + QStringLiteral("*GEOM*EDITOR*SELECT SET 2 4"));
        e.form->setFocus();
        QVERIFY(settle(e));
        QTRY_VERIFY_WITH_TIMEOUT(box->textCursor().hasSelection(), 5000);
        QCOMPARE(box->textCursor().selectionStart(), 2);
        QCOMPARE(box->textCursor().selectionEnd(), 4);

        // The underline rows of Advanced Styling: the position is the text's, the numbers the selection's.
        ui::Segmented *position = e.form->segmented(QStringLiteral("UNDERLINE*POSITIONING"));
        ui::NumberField *thickness = e.form->numberField(QStringLiteral("EDITOR*UNDERLINE*THICKNESS_REL"));
        ui::NumberField *offset = e.form->numberField(QStringLiteral("EDITOR*UNDERLINE*OFFSET_ABS"));
        QVERIFY(position && thickness && offset);
        QCOMPARE(thickness->value(), 0.08);
        thickness->typeAndCommit(QStringLiteral("0.2"));
        QTRY_COMPARE_WITH_TIMEOUT(geom(QStringLiteral("EDITOR*UNDERLINE*THICKNESS_REL GET")), QStringLiteral("0.2"), 5000);
        QVERIFY(settle(e));
        QCOMPARE(record(2, QStringLiteral("UNDERLINE*THICKNESS_REL")), QStringLiteral("0.2"));
        QCOMPARE(record(0, QStringLiteral("UNDERLINE*THICKNESS_REL")), QStringLiteral("0.08"));
        offset->typeAndCommit(QStringLiteral("-3"));
        QTRY_COMPARE_WITH_TIMEOUT(geom(QStringLiteral("EDITOR*UNDERLINE*OFFSET_ABS GET")), QStringLiteral("-3"), 5000);
        QVERIFY(settle(e));
        position->button(0)->click(); // Baseline
        QTRY_COMPARE_WITH_TIMEOUT(geom(QStringLiteral("UNDERLINE*POSITIONING GET")), QStringLiteral("BASELINE"), 5000);
        QVERIFY(settle(e));
        // No rows for what is stored only (skip mode, split) or not implemented (font effects).
        QVERIFY(!e.form->segmented(QStringLiteral("UNDERLINE*SKIP_MODE")) && !e.form->segmented(QStringLiteral("UNDERLINE*SPLIT")));

        // A face for a selection: the Style list sets it on the selected characters only, and
        // shows the selection's face.
        if (!m_bold.isEmpty()) {
            select(0, 2);
            QTRY_COMPARE_WITH_TIMEOUT(geom(QStringLiteral("EDITOR*SELECT GET")), QStringLiteral("0 2 1"), 5000);
            QVERIFY(settle(e));
            QComboBox *style = combo(e, "fontStyleCombo");
            QVERIFY(style);
            QTRY_VERIFY_WITH_TIMEOUT(style->findText(QStringLiteral("Bold")) >= 0, 5000);
            choose(style, QStringLiteral("Bold"));
            QTRY_COMPARE_WITH_TIMEOUT(int(geom(QStringLiteral("FONT_FACE LIST")).split(u'\n').size()), 2, 5000);
            QVERIFY(settle(e));
            QCOMPARE(record(0, QStringLiteral("FONT_FACE")), record(1, QStringLiteral("FONT_FACE")));
            QVERIFY(record(0, QStringLiteral("FONT_FACE")) != record(2, QStringLiteral("FONT_FACE")));
            QTRY_COMPARE_WITH_TIMEOUT(style->currentText(), QStringLiteral("Bold"), 5000);
            select(2, 5);
            QTRY_COMPARE_WITH_TIMEOUT(geom(QStringLiteral("EDITOR*SELECT GET")), QStringLiteral("2 5 1"), 5000);
            QVERIFY(settle(e));
            QTRY_COMPARE_WITH_TIMEOUT(style->currentText(), QStringLiteral("Book"), 5000);
            // Both faces in the selection: no style is the selection's.
            select(0, 5);
            QTRY_COMPARE_WITH_TIMEOUT(geom(QStringLiteral("EDITOR*SELECT GET")), QStringLiteral("0 5 1"), 5000);
            QVERIFY(settle(e));
            QTRY_COMPARE_WITH_TIMEOUT(style->currentIndex(), -1, 5000);
            grab(e, "text_v4_selection_faces");
        }
    }

    // TV§10, M5 and M6: Orientation with the row that belongs to each orientation (Script
    // Direction or Column Order), the Line Height row named Column Width in a vertical text,
    // and Automatic Font Size with its sizes. One undo step takes an orientation change back
    // with everything the renderer changed with it.
    void orientationAndAutomaticSize()
    {
        newText();
        Editor e = open();
        e.form->show();
        QVERIFY(QTest::qWaitForWindowExposed(e.form.get()));
        ui::Segmented *orientation = e.form->segmented(QStringLiteral("LAYOUT"));
        ui::Segmented *script = e.form->segmented(QStringLiteral("LAYOUT*HORIZONTAL*SCRIPT_DIRECTION"));
        ui::Segmented *columns = e.form->segmented(QStringLiteral("LAYOUT*VERTICAL*COLUMN_PROGRESSION"));
        auto *lineHeight = e.form->findChild<ui::FieldLabel *>(QStringLiteral("lineHeightLabel"));
        QVERIFY(orientation && script && columns && lineHeight);
        // A horizontal text: Script Direction, no Column Order.
        QVERIFY(orientation->isVisibleTo(e.form.get()));
        QVERIFY(script->isVisibleTo(e.form.get()));
        QVERIFY(!columns->isVisibleTo(e.form.get()));
        QCOMPARE(lineHeight->fullText(), QStringLiteral("Line Height"));
        QCOMPARE(shown(e, QStringLiteral("LAYOUT"), Kind::Segmented), QStringLiteral("HORIZONTAL"));
        grab(e, "text_v4_rows_horizontal");
        // Vertical: the vertical text's own alignment pair (RIGHT / TOP fresh) and the columns
        // right to left; the form shows the rows of that orientation.
        QCOMPARE(geom(QStringLiteral("LAYOUT*HORIZONTAL*ALIGNMENT*HORIZONTAL GET")), QStringLiteral("LEFT"));
        edit(e, QStringLiteral("LAYOUT"), Kind::Segmented, QStringLiteral("VERTICAL"));
        QTRY_COMPARE_WITH_TIMEOUT(geom(QStringLiteral("LAYOUT GET")), QStringLiteral("VERTICAL"), 5000);
        QVERIFY(settle(e));
        QTRY_VERIFY_WITH_TIMEOUT(columns->isVisibleTo(e.form.get()), 5000);
        QVERIFY(!script->isVisibleTo(e.form.get()));
        QCOMPARE(lineHeight->fullText(), QStringLiteral("Column Width"));
        QCOMPARE(shown(e, QStringLiteral("LAYOUT*VERTICAL*COLUMN_PROGRESSION"), Kind::Segmented), QStringLiteral("RIGHT_TO_LEFT"));
        QCOMPARE(shown(e, QStringLiteral("LAYOUT*VERTICAL*ALIGNMENT*HORIZONTAL"), Kind::Segmented), QStringLiteral("RIGHT"));
        QVERIFY(e.form->segmented(QStringLiteral("LAYOUT*VERTICAL*ALIGNMENT*HORIZONTAL"))->isVisibleTo(e.form.get()));
        QVERIFY(!e.form->segmented(QStringLiteral("LAYOUT*HORIZONTAL*ALIGNMENT*HORIZONTAL"))->isVisibleTo(e.form.get()));
        // The horizontal pair is remembered and comes back with the orientation.
        QCOMPARE(geom(QStringLiteral("LAYOUT*HORIZONTAL*ALIGNMENT*HORIZONTAL GET")), QStringLiteral("LEFT"));
        edit(e, QStringLiteral("LAYOUT*VERTICAL*COLUMN_PROGRESSION"), Kind::Segmented, QStringLiteral("LEFT_TO_RIGHT"));
        QTRY_COMPARE_WITH_TIMEOUT(geom(QStringLiteral("LAYOUT*VERTICAL*COLUMN_PROGRESSION GET")), QStringLiteral("LEFT_TO_RIGHT"), 5000);
        QVERIFY(settle(e));
        grab(e, "text_v4_rows_vertical");
        // Undo twice: the column order, then the orientation with the alignment it changed.
        QVERIFY(!sync(QStringLiteral("UNDOREDO UNDO")).startsWith(QLatin1String("ERROR")));
        QCOMPARE(geom(QStringLiteral("LAYOUT*VERTICAL*COLUMN_PROGRESSION GET")), QStringLiteral("RIGHT_TO_LEFT"));
        QVERIFY(!sync(QStringLiteral("UNDOREDO UNDO")).startsWith(QLatin1String("ERROR")));
        QCOMPARE(geom(QStringLiteral("LAYOUT GET")), QStringLiteral("HORIZONTAL"));
        QCOMPARE(geom(QStringLiteral("LAYOUT*HORIZONTAL*ALIGNMENT*HORIZONTAL GET")), QStringLiteral("LEFT"));
        QVERIFY(refresh(*e.model));
        QTRY_VERIFY_WITH_TIMEOUT(script->isVisibleTo(e.form.get()), 5000);
        QVERIFY(!columns->isVisibleTo(e.form.get()));
        QCOMPARE(lineHeight->fullText(), QStringLiteral("Line Height"));

        // Automatic Font Size: the box and the sizes as value / 10.
        QCheckBox *active = e.form->checkBox(QStringLiteral("AUTO_FONT_SIZE*ACTIVE"));
        QVERIFY(active && active->isVisibleTo(e.form.get()) && active->isEnabled());
        QVERIFY(!active->isChecked());
        QCOMPARE(e.form->numberField(QStringLiteral("AUTO_FONT_SIZE*MIN_SIZE"))->value(), 10.0);
        QCOMPARE(e.form->numberField(QStringLiteral("AUTO_FONT_SIZE*MAX_SIZE"))->value(), 60.0);
        active->click();
        QTRY_COMPARE_WITH_TIMEOUT(geom(QStringLiteral("AUTO_FONT_SIZE*ACTIVE GET")), QStringLiteral("1"), 5000);
        QVERIFY(settle(e));
        QVERIFY(active->isChecked());
        QVERIFY(!sync(QStringLiteral("UNDOREDO UNDO")).startsWith(QLatin1String("ERROR")));
        QCOMPARE(geom(QStringLiteral("AUTO_FONT_SIZE*ACTIVE GET")), QStringLiteral("0"));
        QVERIFY(refresh(*e.model));
        QVERIFY(!active->isChecked());
        // The rows are there without a face too (only Letter Spacing waits for one).
        newText(false);
        Editor bare = open();
        bare.form->show();
        QVERIFY(QTest::qWaitForWindowExposed(bare.form.get()));
        QVERIFY(bare.form->checkBox(QStringLiteral("AUTO_FONT_SIZE*ACTIVE"))->isVisibleTo(bare.form.get()));
        QVERIFY(bare.form->segmented(QStringLiteral("WHITESPACE*TAB_MODE"))->isVisibleTo(bare.form.get()));
        QVERIFY(!bare.form->numberField(QStringLiteral("EDITOR*LETTER_SPACING*SCALE"))->isVisibleTo(bare.form.get()));
    }

    // TV§10, M8 and M4: the Font Effects of the text's faces; the Sharp section (Draw as
    // Texture) with the method Sharp and the Geometry section (extrusion, texture coordinates)
    // with the method Geometry; each value from the renderer to its widget and back, with undo.
    void effectsSharpAndGeometry()
    {
        // The words of the commands.
        const QList<FieldDef> fields = textV4Fields();
        const auto field = [&](const QString &key) -> const FieldDef * {
            for (const FieldDef &f : fields)
                if (f.key == key)
                    return &f;
            return nullptr;
        };
        for (int face = 0; face < kTextV4EffectFaces; ++face)
            for (const char *effect : {"BOLD", "SHEAR", "OFFSET", "SCALE"}) {
                const FieldDef *f = field(QStringLiteral("FONT_EFFECT*/%1*%2").arg(face).arg(QLatin1String(effect)));
                QVERIFY(f);
                QCOMPARE(f->components, 2);
                QCOMPARE(f->argument, QString::number(face)); // GET <face>, SET <x> <y> <face>
                QVERIFY(f->argumentLast);
            }
        newText();
        Editor e = open();
        e.form->show();
        QVERIFY(QTest::qWaitForWindowExposed(e.form.get()));
        const auto section = [&](const char *name) { return e.form->findChild<ui::Section *>(QLatin1String(name)); };
        const auto number = [&](const QString &name) { return e.form->findChild<ui::NumberField *>(name); };
        ui::Section *effects = section("fontEffectsSection"), *sharp = section("sharpSection"), *geometry = section("geometrySection");
        QVERIFY(effects && sharp && geometry);
        // A fresh text (method Sharp, one face): Font Effects of face 1 only, Sharp, no Geometry.
        QTRY_VERIFY_WITH_TIMEOUT(effects->isVisibleTo(e.form.get()), 5000);
        QVERIFY(sharp->isVisibleTo(e.form.get()));
        QVERIFY(!geometry->isVisibleTo(e.form.get()));
        ui::NumberField *boldX = number(QStringLiteral("FONT_EFFECT*/0*BOLD[0]")), *boldY = number(QStringLiteral("FONT_EFFECT*/0*BOLD[1]"));
        ui::NumberField *scaleX = number(QStringLiteral("FONT_EFFECT*/0*SCALE[0]")), *other = number(QStringLiteral("FONT_EFFECT*/1*BOLD[0]"));
        QVERIFY(boldX && boldY && scaleX && other);
        QVERIFY(boldX->isVisibleTo(e.form.get()) && boldX->isEnabled() && scaleX->isVisibleTo(e.form.get()));
        QVERIFY(!other->isVisibleTo(e.form.get())); // the text has no second face
        QVERIFY(!e.form->findChild<QLabel *>(QStringLiteral("fontEffectFace0"))->isVisibleTo(e.form.get()));
        QCOMPARE(boldX->value(), 0.0);
        QCOMPARE(scaleX->value(), 1.0);
        // Renderer → widget.
        QCOMPARE(geom(QStringLiteral("FONT_EFFECT*/0*BOLD SET 0.1 0.05 0")), QString());
        QVERIFY(refresh(*e.model));
        QCOMPARE(boldX->value(), 0.1);
        QCOMPARE(boldY->value(), 0.05);
        // Widget → renderer: one component, the other kept; one undo step.
        boldX->typeAndCommit(QStringLiteral("0.2"));
        QTRY_COMPARE_WITH_TIMEOUT(geom(QStringLiteral("FONT_EFFECT*/0*BOLD GET 0")), QStringLiteral("0.2 0.05"), 5000);
        QVERIFY(settle(e));
        number(QStringLiteral("FONT_EFFECT*/0*SHEAR[0]"))->typeAndCommit(QStringLiteral("0.3"));
        QTRY_COMPARE_WITH_TIMEOUT(geom(QStringLiteral("FONT_EFFECT*/0*SHEAR GET 0")), QStringLiteral("0.3 0"), 5000);
        QVERIFY(settle(e));
        QVERIFY(!sync(QStringLiteral("UNDOREDO UNDO")).startsWith(QLatin1String("ERROR")));
        QCOMPARE(geom(QStringLiteral("FONT_EFFECT*/0*SHEAR GET 0")), QStringLiteral("0 0"));
        QCOMPARE(geom(QStringLiteral("FONT_EFFECT*/0*BOLD GET 0")), QStringLiteral("0.2 0.05"));
        QVERIFY(!sync(QStringLiteral("UNDOREDO UNDO")).startsWith(QLatin1String("ERROR")));
        QCOMPARE(geom(QStringLiteral("FONT_EFFECT*/0*BOLD GET 0")), QStringLiteral("0.1 0.05"));
        QVERIFY(!sync(QStringLiteral("UNDOREDO REDO")).startsWith(QLatin1String("ERROR")));
        QVERIFY(refresh(*e.model));
        QCOMPARE(boldX->value(), 0.2);

        // Sharp: Draw as Texture; its two numbers come with the switch.
        const QString off = QStringLiteral("RENDERING*RAZOR*OFFSCREEN*");
        QCheckBox *asTexture = e.form->checkBox(off + QStringLiteral("ENABLE"));
        ui::NumberField *lod = e.form->numberField(off + QStringLiteral("LOD")), *blur = e.form->numberField(off + QStringLiteral("BLUR"));
        QVERIFY(asTexture && lod && blur);
        QVERIFY(asTexture->isVisibleTo(e.form.get()) && !asTexture->isChecked());
        QVERIFY(!lod->isVisibleTo(e.form.get()) && !blur->isVisibleTo(e.form.get()));
        asTexture->click();
        QTRY_COMPARE_WITH_TIMEOUT(geom(off + QStringLiteral("ENABLE GET")), QStringLiteral("1"), 5000);
        QVERIFY(settle(e));
        QTRY_VERIFY_WITH_TIMEOUT(lod->isVisibleTo(e.form.get()) && blur->isVisibleTo(e.form.get()), 5000);
        QCOMPARE(lod->value(), 4.0);
        lod->typeAndCommit(QStringLiteral("2"));
        QTRY_COMPARE_WITH_TIMEOUT(geom(off + QStringLiteral("LOD GET")), QStringLiteral("2"), 5000);
        QVERIFY(settle(e));
        blur->typeAndCommit(QStringLiteral("1.5"));
        QTRY_COMPARE_WITH_TIMEOUT(geom(off + QStringLiteral("BLUR GET")), QStringLiteral("1.5"), 5000);
        QVERIFY(settle(e));
        QVERIFY(!sync(QStringLiteral("UNDOREDO UNDO")).startsWith(QLatin1String("ERROR")));
        QCOMPARE(geom(off + QStringLiteral("BLUR GET")), QStringLiteral("0"));
        QVERIFY(refresh(*e.model));
        grab(e, "text_v4_rows_sharp");

        // Geometry: the section follows the method.
        edit(e, QStringLiteral("RENDERING*METHOD"), Kind::Segmented, QStringLiteral("GEOMETRY"));
        QTRY_COMPARE_WITH_TIMEOUT(geom(QStringLiteral("RENDERING*METHOD GET")), QStringLiteral("GEOMETRY"), 5000);
        QVERIFY(settle(e));
        QTRY_VERIFY_WITH_TIMEOUT(geometry->isVisibleTo(e.form.get()), 5000);
        QVERIFY(!sharp->isVisibleTo(e.form.get()));
        const QString ex = QStringLiteral("RENDERING*GEOMETRY*EXTRUSION*");
        QCheckBox *extrusion = e.form->checkBox(ex + QStringLiteral("ACTIVE"));
        ui::NumberField *depth = e.form->numberField(ex + QStringLiteral("DEPTH"));
        QComboBox *type = e.form->combo(ex + QStringLiteral("BTYPE"));
        QCheckBox *backface = e.form->checkBox(ex + QStringLiteral("BACKFACE"));
        QVERIFY(extrusion && depth && type && backface);
        QVERIFY(extrusion->isVisibleTo(e.form.get()) && !extrusion->isChecked());
        // The other properties exist only while the extrusion is on (TV§14.1 A): no rows before.
        QVERIFY(!depth->isVisibleTo(e.form.get()) && !type->isVisibleTo(e.form.get()) && !backface->isVisibleTo(e.form.get()));
        extrusion->click();
        QTRY_COMPARE_WITH_TIMEOUT(geom(ex + QStringLiteral("ACTIVE GET")), QStringLiteral("1"), 5000);
        QVERIFY(settle(e));
        QTRY_VERIFY_WITH_TIMEOUT(depth->isVisibleTo(e.form.get()) && type->isVisibleTo(e.form.get()) && backface->isVisibleTo(e.form.get()), 5000);
        QCOMPARE(depth->value(), 10.0);
        QCOMPARE(e.form->numberField(ex + QStringLiteral("SHADING_ANGLE"))->value(), 30.0);
        QVERIFY(backface->isChecked());
        depth->typeAndCommit(QStringLiteral("25"));
        QTRY_COMPARE_WITH_TIMEOUT(geom(ex + QStringLiteral("DEPTH GET")), QStringLiteral("25"), 5000);
        QVERIFY(settle(e));
        e.form->numberField(ex + QStringLiteral("BSIZE"))->typeAndCommit(QStringLiteral("1.5"));
        QTRY_COMPARE_WITH_TIMEOUT(geom(ex + QStringLiteral("BSIZE GET")), QStringLiteral("1.5"), 5000);
        QVERIFY(settle(e));
        choose(type, QStringLiteral("Type 3"));
        QTRY_COMPARE_WITH_TIMEOUT(geom(ex + QStringLiteral("BTYPE GET")), QStringLiteral("TYPE3"), 5000);
        QVERIFY(settle(e));
        backface->click();
        QTRY_COMPARE_WITH_TIMEOUT(geom(ex + QStringLiteral("BACKFACE GET")), QStringLiteral("0"), 5000);
        QVERIFY(settle(e));
        QVERIFY(!sync(QStringLiteral("UNDOREDO UNDO")).startsWith(QLatin1String("ERROR")));
        QCOMPARE(geom(ex + QStringLiteral("BACKFACE GET")), QStringLiteral("1"));
        // Texture coordinates: the box is TEXGEN*MODE CUBIC / OFF; the three rows come with it.
        QCheckBox *cubic = e.form->checkBox(QStringLiteral("TEXGEN*MODE"));
        ui::NumberField *scalingX = number(QStringLiteral("TEXGEN*CUBIC*SCALING[0]")), *rotationZ = number(QStringLiteral("TEXGEN*CUBIC*ROTATION[2]"));
        QVERIFY(cubic && scalingX && rotationZ);
        QVERIFY(refresh(*e.model));
        QVERIFY(cubic->isVisibleTo(e.form.get()) && !cubic->isChecked());
        QVERIFY(!scalingX->isVisibleTo(e.form.get()));
        cubic->click();
        QTRY_COMPARE_WITH_TIMEOUT(geom(QStringLiteral("TEXGEN*MODE GET")), QStringLiteral("CUBIC"), 5000);
        QVERIFY(settle(e));
        QTRY_VERIFY_WITH_TIMEOUT(scalingX->isVisibleTo(e.form.get()) && rotationZ->isVisibleTo(e.form.get()), 5000);
        QCOMPARE(scalingX->value(), 1.0);
        scalingX->typeAndCommit(QStringLiteral("2"));
        QTRY_COMPARE_WITH_TIMEOUT(geom(QStringLiteral("TEXGEN*CUBIC*SCALING GET")), QStringLiteral("2 1 1"), 5000);
        QVERIFY(settle(e));
        rotationZ->typeAndCommit(QStringLiteral("90"));
        QTRY_COMPARE_WITH_TIMEOUT(geom(QStringLiteral("TEXGEN*CUBIC*ROTATION GET")), QStringLiteral("0 0 90"), 5000);
        QVERIFY(settle(e));
        grab(e, "text_v4_rows_geometry");
        // Nothing of the form names the original's words.
        for (const QLabel *l : e.form->findChildren<QLabel *>()) {
            QVERIFY2(!l->text().contains(QLatin1String("Razor"), Qt::CaseInsensitive), qPrintable(l->text()));
            QVERIFY2(!l->text().contains(QLatin1String("Engine")), qPrintable(l->text()));
        }

        // A second face: its rows and the headings that tell the faces apart.
        if (!m_bold.isEmpty()) {
            QCOMPARE(geom(QStringLiteral("EDITOR*SELECT SET 1 3")), QString());
            QCOMPARE(geom(QStringLiteral("EDITOR*FONT_FACE SET ") + m_bold), QString());
            QVERIFY(refresh(*e.model));
            QTRY_VERIFY_WITH_TIMEOUT(other->isVisibleTo(e.form.get()), 5000);
            QVERIFY(e.form->findChild<QLabel *>(QStringLiteral("fontEffectFace0"))->isVisibleTo(e.form.get()));
            QVERIFY(e.form->findChild<QLabel *>(QStringLiteral("fontEffectFace1"))->isVisibleTo(e.form.get()));
            QVERIFY(!e.form->findChild<QLabel *>(QStringLiteral("fontEffectFace2"))->isVisibleTo(e.form.get()));
            other->typeAndCommit(QStringLiteral("0.07"));
            QTRY_COMPARE_WITH_TIMEOUT(geom(QStringLiteral("FONT_EFFECT*/1*BOLD GET 1")), QStringLiteral("0.07 0"), 5000);
            QCOMPARE(geom(QStringLiteral("FONT_EFFECT*/0*BOLD GET 0")), QStringLiteral("0.2 0.05"));
            QVERIFY(settle(e));
            grab(e, "text_v4_rows_two_faces");
        }
        // A text without a face has no face to give an effect: no section.
        newText(false);
        Editor bare = open();
        bare.form->show();
        QVERIFY(QTest::qWaitForWindowExposed(bare.form.get()));
        QVERIFY(refresh(*bare.model));
        QVERIFY(!bare.form->findChild<ui::Section *>(QStringLiteral("fontEffectsSection"))->isVisibleTo(bare.form.get()));
        QVERIFY(bare.form->findChild<ui::Section *>(QStringLiteral("sharpSection"))->isVisibleTo(bare.form.get()));
    }

    // Letter spacing belongs to characters with a face: without one the renderer stores
    // nothing, and the form has no row that would do nothing. It comes with the face.
    void letterSpacingComesWithTheFace()
    {
        newText(false);
        Editor e = open();
        e.form->show();
        QVERIFY(QTest::qWaitForWindowExposed(e.form.get()));
        ui::NumberField *scale = e.form->numberField(QStringLiteral("EDITOR*LETTER_SPACING*SCALE"));
        QVERIFY(scale);
        QVERIFY(!scale->isVisibleTo(e.form.get()));
        QVERIFY(e.form->segmented(QStringLiteral("TEXT_BOX*ADJUSTMENT"))->isVisibleTo(e.form.get()));
        QCOMPARE(geom(QStringLiteral("FONT_FACE SET ") + m_face), QString());
        QVERIFY(refresh(*e.model));
        QTRY_VERIFY_WITH_TIMEOUT(scale->isVisibleTo(e.form.get()), 5000);
        scale->typeAndCommit(QStringLiteral("95"));
        QTRY_COMPARE_WITH_TIMEOUT(geom(QStringLiteral("EDITOR*LETTER_SPACING*SCALE GET")), QStringLiteral("0.95"), 5000);
    }

    // TV§10 (M2): Font Family and Font Style from the font library; a choice sets the face
    // through the commands, in one undo step.
    // The Text box sits right under the Font section: its row is as high as the box, whatever
    // the height of the form (it took every spare pixel, the box centred in an empty area).
    void compactTextRow()
    {
        newText();
        Editor e = open();
        e.form->show();
        QVERIFY(QTest::qWaitForWindowExposed(e.form.get()));
        QComboBox *style = combo(e, "fontStyleCombo");
        QWidget *box = e.form->findChild<QWidget *>(QStringLiteral("commitText"));
        QVERIFY(style && box && box->parentWidget());
        for (const int height : {900, e.form->sizeHint().height(), 1400}) {
            e.form->resize(420, height);
            QCoreApplication::processEvents();
            QCOMPARE(box->height(), 80);
            QCOMPARE(box->parentWidget()->height(), 80);
            const int gap = box->mapTo(e.form.get(), QPoint(0, 0)).y() - style->mapTo(e.form.get(), QPoint(0, style->height())).y();
            if (height == e.form->sizeHint().height())
                QVERIFY2(gap >= 0 && gap <= 12, qPrintable(QString::number(gap)));
        }
        e.form->resize(420, e.form->sizeHint().height());
        grab(e, "text_v4_compact");
    }

    void familyAndStyleLists()
    {
        newText();
        Editor e = open();
        e.form->show();
        QVERIFY(QTest::qWaitForWindowExposed(e.form.get()));
        QComboBox *family = combo(e, "fontFamilyCombo"), *style = combo(e, "fontStyleCombo");
        QVERIFY(family && style && warning(e));
        QTRY_COMPARE_WITH_TIMEOUT(family->currentText(), QStringLiteral("DejaVu Sans"), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(style->currentText(), QStringLiteral("Book"), 5000);
        QVERIFY(family->isVisibleTo(e.form.get()) && family->isEnabled() && style->isVisibleTo(e.form.get()) && style->isEnabled());
        QVERIFY(!warning(e)->isVisibleTo(e.form.get()));
        // The families of the library, each once, sorted; the styles of the family in use.
        QCOMPARE(itemsOf(family), (QStringList{QStringLiteral("Aaa Test"), QStringLiteral("DejaVu Sans"), QStringLiteral("Ghost Family")}));
        QCOMPARE(itemsOf(style), m_bold.isEmpty() ? QStringList{QStringLiteral("Book")} : (QStringList{QStringLiteral("Book"), QStringLiteral("Bold")}));
        for (const QLabel *l : e.form->findChildren<QLabel *>())
            QVERIFY2(!l->text().contains(QLatin1String("Engine")), qPrintable(l->text()));
        QVERIFY(e.form->findChild<ui::AssetSlot *>()); // the drop target stays
        grab(e, "text_v4_face_selected");

        // Another family: its face of the same style.
        const QString before = faceOfText();
        QCOMPARE(before, m_face + QStringLiteral("\tDejaVu Sans\tBook"));
        choose(family, QStringLiteral("Aaa Test"));
        QTRY_COMPARE_WITH_TIMEOUT(faceOfText(), m_other + QStringLiteral("\tAaa Test\tBook"), 5000);
        QVERIFY(settle(e));
        QTRY_COMPARE_WITH_TIMEOUT(family->currentText(), QStringLiteral("Aaa Test"), 5000);
        QCOMPARE(itemsOf(style), QStringList{QStringLiteral("Book")});
        // One undo step, and the lists follow.
        QVERIFY(!sync(QStringLiteral("UNDOREDO UNDO")).startsWith(QLatin1String("ERROR")));
        QCOMPARE(faceOfText(), before);
        QVERIFY(refresh(*e.model));
        QTRY_COMPARE_WITH_TIMEOUT(family->currentText(), QStringLiteral("DejaVu Sans"), 5000);
        QVERIFY(!sync(QStringLiteral("UNDOREDO REDO")).startsWith(QLatin1String("ERROR")));
        QCOMPARE(faceOfText().section(u'\t', 0, 0), m_other);
        QVERIFY(!sync(QStringLiteral("UNDOREDO UNDO")).startsWith(QLatin1String("ERROR")));
        QVERIFY(refresh(*e.model));
        QTRY_COMPARE_WITH_TIMEOUT(family->currentText(), QStringLiteral("DejaVu Sans"), 5000);

        // Another style of the family.
        if (!m_bold.isEmpty()) {
            QTRY_COMPARE_WITH_TIMEOUT(style->count(), 2, 5000);
            choose(style, QStringLiteral("Bold"));
            QTRY_COMPARE_WITH_TIMEOUT(faceOfText(), m_bold + QStringLiteral("\tDejaVu Sans\tBold"), 5000);
            QVERIFY(settle(e));
            QTRY_COMPARE_WITH_TIMEOUT(style->currentText(), QStringLiteral("Bold"), 5000);
            QCOMPARE(family->currentText(), QStringLiteral("DejaVu Sans"));
            // A family without that style: its first face.
            choose(family, QStringLiteral("Aaa Test"));
            QTRY_COMPARE_WITH_TIMEOUT(faceOfText(), m_other + QStringLiteral("\tAaa Test\tBook"), 5000);
            QVERIFY(settle(e));
        }

        // Search by typing: the list narrows to the families that contain the text; a typed
        // family is taken with Return, and text that names none changes nothing.
        QCompleter *completer = family->completer();
        QVERIFY(completer);
        QCOMPARE(completer->filterMode(), Qt::MatchContains);
        QCOMPARE(completer->caseSensitivity(), Qt::CaseInsensitive);
        completer->setCompletionPrefix(QStringLiteral("sans"));
        QCOMPARE(completer->completionCount(), 1);
        QCOMPARE(completer->currentCompletion(), QStringLiteral("DejaVu Sans"));
        completer->setCompletionPrefix(QStringLiteral("a"));
        QCOMPARE(completer->completionCount(), 3);
        family->setFocus();
        family->lineEdit()->setText(QStringLiteral("DejaVu Sans"));
        QTest::keyClick(family->lineEdit(), Qt::Key_Return);
        QTRY_COMPARE_WITH_TIMEOUT(faceOfText().section(u'\t', 1, 1), QStringLiteral("DejaVu Sans"), 5000);
        QVERIFY(settle(e));
        const QString kept = faceOfText();
        family->setFocus();
        family->lineEdit()->setText(QStringLiteral("No Such Family"));
        QTest::keyClick(family->lineEdit(), Qt::Key_Return);
        QVERIFY(settle(e));
        QCOMPARE(faceOfText(), kept);
        QTRY_COMPARE_WITH_TIMEOUT(family->currentText(), QStringLiteral("DejaVu Sans"), 5000);

        // The asset slot: a font face dropped from the asset browser.
        ui::AssetSlot *slot = e.form->findChild<ui::AssetSlot *>();
        emit slot->assetDropped(m_other, QStringLiteral("Aaa_Test_Book"));
        QTRY_COMPARE_WITH_TIMEOUT(faceOfText().section(u'\t', 0, 0), m_other, 5000);
        QVERIFY(settle(e));
        QTRY_COMPARE_WITH_TIMEOUT(family->currentText(), QStringLiteral("Aaa Test"), 5000);
        QCOMPARE(style->currentText(), QStringLiteral("Book"));
    }

    // TV§10: a star marks favourite families, listed first; kept in the user's settings.
    void favourites()
    {
        QSettings().remove(QStringLiteral("fonts/favouriteFamilies"));
        newText();
        {
            Editor e = open();
            e.form->show();
            QVERIFY(QTest::qWaitForWindowExposed(e.form.get()));
            QComboBox *family = combo(e, "fontFamilyCombo");
            QToolButton *star = button(e, "fontFavouriteButton");
            QVERIFY(family && star);
            QTRY_COMPARE_WITH_TIMEOUT(family->currentText(), QStringLiteral("DejaVu Sans"), 5000);
            QVERIFY(star->isEnabled() && star->isCheckable() && !star->isChecked());
            star->click();
            QCOMPARE(QSettings().value(QStringLiteral("fonts/favouriteFamilies")).toStringList(), QStringList{QStringLiteral("DejaVu Sans")});
            QCOMPARE(itemsOf(family),
                     (QStringList{QStringLiteral("DejaVu Sans"), QStringLiteral("-"), QStringLiteral("Aaa Test"), QStringLiteral("Ghost Family")}));
            QVERIFY(!family->itemIcon(0).isNull());
            QVERIFY(family->itemIcon(2).isNull());
            QCOMPARE(family->currentText(), QStringLiteral("DejaVu Sans"));
            QVERIFY(star->isChecked());
            // Nothing of it reaches the scene.
            QCOMPARE(faceOfText().section(u'\t', 0, 0), m_face);
            grab(e, "text_v4_face_favourite");
        }
        {
            // Another editor (another selection, another session of the program): still first.
            Editor e = open();
            e.form->show();
            QComboBox *family = combo(e, "fontFamilyCombo");
            QToolButton *star = button(e, "fontFavouriteButton");
            QTRY_COMPARE_WITH_TIMEOUT(family->currentText(), QStringLiteral("DejaVu Sans"), 5000);
            QCOMPARE(itemsOf(family).value(0), QStringLiteral("DejaVu Sans"));
            QVERIFY(star->isChecked());
            star->click();
            QVERIFY(!star->isChecked());
            QCOMPARE(QSettings().value(QStringLiteral("fonts/favouriteFamilies")).toStringList(), QStringList());
            QCOMPARE(itemsOf(family), (QStringList{QStringLiteral("Aaa Test"), QStringLiteral("DejaVu Sans"), QStringLiteral("Ghost Family")}));
        }
    }

    // TV§10: the database button, "Update Font Library" — `FONT_LIBRARY UPDATE`, then the list.
    void updateFontLibrary()
    {
        newText();
        Editor e = open();
        e.form->show();
        QVERIFY(QTest::qWaitForWindowExposed(e.form.get()));
        QComboBox *family = combo(e, "fontFamilyCombo");
        QToolButton *update = button(e, "fontLibraryUpdateButton");
        QVERIFY(family && update);
        QCOMPARE(update->toolTip(), QStringLiteral("Update Font Library"));
        QTRY_COMPARE_WITH_TIMEOUT(family->currentText(), QStringLiteral("DejaVu Sans"), 5000);
        // A face that reaches the database from elsewhere is not in the renderer's library …
        const QString late = tv4::addFace(*m_store, "Zzz Late", tv4::dejaVuPath());
        QVERIFY(!late.isEmpty());
        QVERIFY(refresh(*e.model));
        QVERIFY(family->findText(QStringLiteral("Zzz Late")) < 0);
        // … until the library is updated.
        update->click();
        QTRY_VERIFY_WITH_TIMEOUT(family->findText(QStringLiteral("Zzz Late")) >= 0, 5000);
        QCOMPARE(family->currentText(), QStringLiteral("DejaVu Sans"));
        choose(family, QStringLiteral("Zzz Late"));
        QTRY_COMPARE_WITH_TIMEOUT(faceOfText(), late + QStringLiteral("\tZzz Late\tBook"), 5000);
        QVERIFY(settle(e));
        m_store->remove(tv4::idOf(late));
        sync(QStringLiteral("FONT_LIBRARY UPDATE"));
    }

    // TV§10, §4.4: a face that cannot be loaded keeps its stored family and style in the Font
    // row, with a warning mark whose tooltip names what the renderer draws with.
    void missingFaceIsMarked()
    {
        // The face is in the database, its font file is not.
        newText(false);
        QCOMPARE(geom(QStringLiteral("FONT_FACE SET ") + m_ghost), QString());
        {
            Editor e = open();
            e.form->show();
            QVERIFY(QTest::qWaitForWindowExposed(e.form.get()));
            QLabel *mark = warning(e);
            QVERIFY(mark);
            QTRY_VERIFY_WITH_TIMEOUT(mark->isVisibleTo(e.form.get()), 5000);
            QVERIFY(!mark->pixmap().isNull());
            QVERIFY2(mark->toolTip().contains(QLatin1String("\"Ghost Family Book\"")) && mark->toolTip().contains(QLatin1String("sans-serif"))
                         && mark->toolTip().contains(QLatin1String("Renderer")) && !mark->toolTip().contains(QLatin1String("Engine")),
                     qPrintable(mark->toolTip()));
            QVERIFY2(slotTexts(e).contains(QStringLiteral("Ghost Family Book")), qPrintable(slotTexts(e).join(u'|')));
            QCOMPARE(combo(e, "fontFamilyCombo")->currentText(), QStringLiteral("Ghost Family"));
            QCOMPARE(combo(e, "fontStyleCombo")->currentText(), QStringLiteral("Book"));
            grab(e, "text_v4_face_missing_file");
            // A face of the library takes the mark away.
            choose(combo(e, "fontFamilyCombo"), QStringLiteral("DejaVu Sans"));
            QTRY_COMPARE_WITH_TIMEOUT(faceOfText().section(u'\t', 0, 0), m_face, 5000);
            QVERIFY(settle(e));
            QTRY_VERIFY_WITH_TIMEOUT(!mark->isVisibleTo(e.form.get()), 5000);
            QVERIFY(mark->toolTip().isEmpty());
            QVERIFY2(!slotTexts(e).contains(QStringLiteral("Ghost Family Book")), qPrintable(slotTexts(e).join(u'|')));
        }

        // The face is not in the database at all: a scene saved with it, loaded by a renderer
        // whose database lacks it.
        newText();
        sync(QStringLiteral("SCENE SAVE_AS \"%1\" \"%2/tv_missing\"").arg(m_scene, tv4::kFolder));
        const auto id = m_store->idOf(tv4::kFolder + QStringLiteral("/tv_missing"));
        QVERIFY(id && m_store->file(*id));
        const codec::AssetItem saved = m_store->file(*id)->item;
        auto store = std::make_shared<native::MemoryAssetStore>();
        store->addFolder(tv4::kFolder);
        store->put(saved, tv4::kFolder);
        tv4::addFace(*store, "DejaVu Sans", tv4::dejaVuPath()); // another asset of the same name
        std::unique_ptr<native::NativeBackend> own = std::move(m_backend);
        const std::shared_ptr<native::MemoryAssetStore> ownStore = m_store;
        m_backend = std::make_unique<native::NativeBackend>();
        m_backend->setAssetStore(store);
        m_backend->start();
        m_store = store;
        const QString loaded = sync(QStringLiteral("SCENE LOAD \"%1\" -1").arg(saved.id.toEngineString(true)));
        m_scene = loaded.contains(u'*') ? loaded.section(u'*', 1) : loaded;
        m_text = m_scene + QStringLiteral("*TREE*$tv_text");
        QCOMPARE(geom(QStringLiteral("UTF8_TEXT GET")), QStringLiteral("Hello"));
        QCOMPARE(geom(QStringLiteral("FONT_FACE LIST")), m_face + QStringLiteral("\t\t\t\t\t"));
        {
            Editor e = open();
            e.form->show();
            QVERIFY(QTest::qWaitForWindowExposed(e.form.get()));
            QLabel *mark = warning(e);
            QTRY_VERIFY_WITH_TIMEOUT(mark->isVisibleTo(e.form.get()), 5000);
            QVERIFY2(mark->toolTip().contains(m_face) && mark->toolTip().contains(QLatin1String("not in the database"))
                         && mark->toolTip().contains(QLatin1String("default sans-serif")),
                     qPrintable(mark->toolTip()));
            QVERIFY2(slotTexts(e).contains(QStringLiteral("Missing font face")), qPrintable(slotTexts(e).join(u'|')));
            QComboBox *family = combo(e, "fontFamilyCombo"), *style = combo(e, "fontStyleCombo");
            QCOMPARE(family->currentIndex(), -1);
            QCOMPARE(family->currentText(), QString());
            QCOMPARE(style->count(), 1); // the unknown face, marked
            QVERIFY(!style->itemIcon(0).isNull());
            QCOMPARE(itemsOf(family), QStringList{QStringLiteral("DejaVu Sans")});
            grab(e, "text_v4_face_missing");
            // The lists still offer the library: a choice gives the text a face that loads.
            choose(family, QStringLiteral("DejaVu Sans"));
            QTRY_COMPARE_WITH_TIMEOUT(faceOfText().section(u'\t', 1, 2), QStringLiteral("DejaVu Sans\tBook"), 5000);
            QVERIFY(faceOfText().section(u'\t', 0, 0) != m_face);
            QVERIFY(settle(e));
            QTRY_VERIFY_WITH_TIMEOUT(!mark->isVisibleTo(e.form.get()), 5000);
            QTRY_COMPARE_WITH_TIMEOUT(family->currentText(), QStringLiteral("DejaVu Sans"), 5000);
        }
        m_backend = std::move(own);
        m_store = ownStore;
    }
};

int main(int argc, char **argv)
{
    QTemporaryDir home;
    for (const char *var : {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_CACHE_HOME", "XDG_STATE_HOME"})
        qputenv(var, QFile::encodeName(home.path() + u'/' + QLatin1String(var)));
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("obc-test"));
    QCoreApplication::setApplicationName(QStringLiteral("tst_text_v4_editor"));
    obc::theme::apply(app);
    TstTextV4Editor t;
    return QTest::qExec(&t, argc, argv);
}

#include "tst_text_v4_editor.moc"
