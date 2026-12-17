// The Classic Text Editor's tabs (the editor side of the classic text effects): the real form
// (EditorForm, buildClassicTextEditor) over the editor's model, against the native interpreter
// in process, with a private in-memory asset store and the free DejaVu Sans imported as
// classic fonts. Every control: the renderer's value shown by the widget, the widget's change
// read back from the renderer, one undo step; the kerning at the text cursor; the shadow font
// slot; the enable rules; save and load. Nothing outside the process is contacted, and the
// settings go to a temporary directory.
//
// OBC_TE_EDITOR_GRABS=<dir>: also writes one picture per tab (offscreen widget grabs).
#include "Theme.h"
#include "model/PropertyEditors.h"
#include "model/PropertyModel.h"
#include "native/AssetStore.h"
#include "native/testing/NativeBackend.h"
#include "props/ClassicTextEditor.h"
#include "props/EditorForm.h"
#include "props/PropWidgets.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QLineEdit>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTextCursor>
#include <QToolButton>
#include <QVBoxLayout>

#include <memory>

using namespace obc;
using namespace obc::props;

namespace {

QString dejaVuPath()
{
    const QByteArray env = qgetenv("OBC_DEJAVU_SANS");
    QStringList candidates;
    if (!env.isEmpty())
        candidates << QString::fromLocal8Bit(env);
    candidates << QStringLiteral("/usr/share/fonts/dejavu-sans-fonts/DejaVuSans.ttf")
               << QStringLiteral("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf") << QStringLiteral("/usr/share/fonts/TTF/DejaVuSans.ttf")
               << QStringLiteral("/usr/share/fonts/dejavu/DejaVuSans.ttf");
    for (const QString &c : candidates)
        if (QFile::exists(c))
            return c;
    return {};
}

enum class Kind { Number, Bool, EnumBool, Combo, Segmented, Color, Line };

struct Editor {
    std::unique_ptr<PropertyModel> model;
    std::unique_ptr<ui::EditorForm> form;
};

QString colorText(const QList<double> &c)
{
    QStringList out;
    for (double v : c)
        out << QString::number(v, 'f', 2);
    return out.join(u' ');
}

QList<double> colorOf(const QString &s)
{
    QList<double> out;
    for (const QString &p : s.split(u' ', Qt::SkipEmptyParts))
        out << p.toDouble();
    return out;
}

} // namespace

class TstClassicTextEditor : public QObject
{
    Q_OBJECT

    std::unique_ptr<native::NativeBackend> m_backend;
    std::shared_ptr<native::MemoryAssetStore> m_store;
    QString m_font, m_blurFont; // the uuids of the imported base variant and its Blur-2
    QString m_scene, m_text;    // of the current test function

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
    // Everything the form sent has been answered, and the model has read again.
    bool settle(Editor &e)
    {
        QElapsedTimer t;
        t.start();
        do {
            QTest::qWait(45); // past the 30 Hz limit of gestures
        } while ((m_backend->pendingCount() > 0 || e.model->isRefreshing() || e.model->gestureActive()) && t.elapsed() < 5000);
        return refresh(*e.model);
    }

    // A V3 scene with one classic text in the imported font.
    void newText(const QString &text = QStringLiteral("Hxg"), bool v3 = true)
    {
        m_scene = sync(QStringLiteral("SCENE NEW \"\" \"\"")).section(u'*', 1);
        sync(m_scene + QStringLiteral("*RENDERENGINE_VERSION SET ") + (v3 ? QStringLiteral("V3") : QStringLiteral("V4")));
        m_text = sync(m_scene + QStringLiteral("*TREE CREATE TOP"));
        sync(m_text + QStringLiteral("*NAME SET te_text"));
        sync(m_text + QStringLiteral("*GEOM SET BUILT_IN*GEOM*CLASSIC_TEXT"));
        geom(QStringLiteral("FONT SET ") + m_font);
        geom(QStringLiteral("TEXT SET ") + text);
    }
    Editor open(const QString &container, const QString &scene, bool effects = true)
    {
        Editor e;
        e.model = std::make_unique<PropertyModel>(m_backend.get());
        e.model->setFields(classicTextFields(effects));
        e.model->setTargets({{scene, container, container + QStringLiteral("*GEOM")}});
        e.form = std::make_unique<ui::EditorForm>(e.model.get(), QStringLiteral("TextClassic"));
        ui::buildClassicTextEditor(e.form.get(), effects);
        e.form->resize(400, 900);
        e.form->show();
        e.form->updateFromModel();
        refresh(*e.model);
        return e;
    }
    Editor open(bool effects = true) { return open(m_text, m_scene, effects); }

    static QWidget *widget(const Editor &e, const QString &key, Kind kind)
    {
        switch (kind) {
        case Kind::Number: return e.form->numberField(key);
        case Kind::Bool:
        case Kind::EnumBool: return e.form->checkBox(key);
        case Kind::Combo: return e.form->combo(key);
        case Kind::Segmented: return e.form->segmented(key);
        case Kind::Color: return e.form->colorWell(key);
        case Kind::Line: return e.form->lineEdit(key);
        }
        return nullptr;
    }
    // What the widget shows, in the notation of the table.
    static QString shown(const Editor &e, const QString &key, Kind kind)
    {
        const FieldDef *def = e.model->field(key);
        switch (kind) {
        case Kind::Number: return QString::number(e.form->numberField(key)->value());
        case Kind::Bool:
        case Kind::EnumBool: return e.form->checkBox(key)->isChecked() ? QStringLiteral("1") : QStringLiteral("0");
        case Kind::Combo: return e.form->combo(key)->currentData().toString();
        case Kind::Segmented: return def->items.value(e.form->segmented(key)->current()).name;
        case Kind::Color: return colorText(e.form->colorWell(key)->color());
        case Kind::Line: return e.form->lineEdit(key)->text();
        }
        return {};
    }
    // The user's change of the widget.
    static void edit(const Editor &e, const QString &key, Kind kind, const QString &value)
    {
        const FieldDef *def = e.model->field(key);
        switch (kind) {
        case Kind::Number:
            e.form->numberField(key)->typeAndCommit(value);
            break;
        case Kind::Bool:
        case Kind::EnumBool:
            if (e.form->checkBox(key)->isChecked() != (value == QLatin1String("1")))
                e.form->checkBox(key)->click();
            break;
        case Kind::Combo: {
            QComboBox *c = e.form->combo(key);
            const int i = c->findData(value);
            c->setCurrentIndex(i);
            emit c->activated(i);
            break;
        }
        case Kind::Segmented:
            for (int i = 0; i < def->items.size(); ++i)
                if (def->items[i].name == value)
                    e.form->segmented(key)->button(i)->click();
            break;
        case Kind::Color:
            emit e.form->colorWell(key)->accepted(colorOf(value)); // the dialog's OK
            break;
        case Kind::Line:
            e.form->lineEdit(key)->setText(value);
            emit e.form->lineEdit(key)->editingFinished();
            break;
        }
    }

    struct Control {
        const char *key;
        Kind kind;
        ui::ClassicTextTab tab;
        const char *before;   // a command on the text first (an enable rule's condition), or ""
        const char *set;      // the renderer is SET to this …
        const char *shows;    // … and the widget shows this
        const char *edit;     // the user changes the widget to this …
        const char *gets;     // … and the renderer's GET answers this
    };
    static QList<Control> controlTable()
    {
        using T = ui::ClassicTextTab;
        return {
            // Basic
            {"USEUNDER_LINE", Kind::Bool, T::Basic, "", "1", "1", "0", "0"},
            {"KERNING", Kind::Number, T::Basic, "", "2.5", "2.5", "4", "4"},
            {"USEFIXED", Kind::Bool, T::Basic, "", "1", "1", "0", "0"},
            {"WORD_SPACING", Kind::Number, T::Basic, "", "3", "3", "-1.5", "-1.5"},
            {"LINE_SPACING", Kind::Number, T::Basic, "", "2", "2", "6", "6"},
            {"UNDERLINE_TYPE", Kind::EnumBool, T::Basic, "", "INCLUDE_SPACE", "1", "0", "EXCLUDE_SPACE"},
            {"UNDERLINE", Kind::Number, T::Basic, "", "5", "5", "-2", "-2"},
            {"UNDERLINE_SIZE", Kind::Number, T::Basic, "", "2", "2", "0.5", "0.5"},
            {"MATERIAL*COLOR_ENABLE", Kind::Bool, T::Basic, "", "1", "1", "0", "0"},
            {"MATERIAL*ENLIGHTED", Kind::Bool, T::Basic, "", "1", "1", "0", "0"},
            {"MATERIAL*COLOR", Kind::Color, T::Basic, "MATERIAL*COLOR_ENABLE SET 1", "1 0 0.5 1", "1.00 0.00 0.50 1.00", "0 1 0 0.5",
             "0.000000 1.000000 0.000000 0.498039"},
            {"TEXT_TYPE", Kind::Segmented, T::Basic, "", "T", "T", "VECTTEX", "VECTTEX"},
            {"DETAIL", Kind::Combo, T::Basic, "", "3", "3", "AUTO", "AUTO"},
            {"SHARPEN", Kind::Number, T::Basic, "TEXT_TYPE SET T", "1.5", "1.5", "2", "2"},
            {"ANISOTROPY", Kind::Combo, T::Basic, "TEXT_TYPE SET T", "8", "8", "0", "0"},
            // Orientation
            {"ORIENTATION", Kind::Combo, T::Orientation, "", "RIGHT", "RIGHT", "CHAR", "CHAR"},
            {"CHAR", Kind::Line, T::Orientation, "ORIENTATION SET CHAR", "x", "x", ",", ","},
            {"VERTICAL_ORIENTATION", Kind::Combo, T::Orientation, "", "TOP", "TOP", "BOTTOM", "BOTTOM"},
            {"TBOX*STATE", Kind::Bool, T::Orientation, "", "1", "1", "0", "0"},
            {"TBOX*ANYCHAR", Kind::Segmented, T::Orientation, "", "1", "1", "0", "0"},
            {"TBOX*SCALING", Kind::Bool, T::Orientation, "", "0", "0", "1", "1"},
            {"TBOX*WIDTH", Kind::Number, T::Orientation, "", "300", "300", "200", "200"},
            {"TBOX*HEIGHT", Kind::Number, T::Orientation, "", "120", "120", "80", "80"},
            // Shadow
            {"DROP_SHADOW", Kind::Bool, T::Shadow, "", "1", "1", "0", "0"},
            {"DROP_SHADOW*DIRECTION", Kind::Number, T::Shadow, "", "45", "45", "90", "90"},
            {"DROP_SHADOW*DISTANCE", Kind::Number, T::Shadow, "", "5", "5", "2", "2"},
            {"DROP_SHADOW*Z_OFFSET", Kind::Number, T::Shadow, "", "-3", "-3", "1", "1"},
            {"DROP_SHADOW*MATERIAL*ALPHA", Kind::Number, T::Shadow, "", "40", "40", "60", "60"},
            {"DROP_SHADOW*MATERIAL*COLOR_ENABLE", Kind::Bool, T::Shadow, "", "1", "1", "0", "0"},
            {"DROP_SHADOW*MATERIAL*COLOR", Kind::Color, T::Shadow, "DROP_SHADOW*MATERIAL*COLOR_ENABLE SET 1", "1 0 0 1", "1.00 0.00 0.00 1.00",
             "0 0 1 1", "0.000000 0.000000 1.000000 1.000000"},
            {"DROP_SHADOW*MATERIAL*ENLIGHTED", Kind::Bool, T::Shadow, "", "1", "1", "0", "0"},
            {"DROP_SHADOW*TEXT_TYPE", Kind::Segmented, T::Shadow, "", "NONE", "NONE", "T", "T"},
            {"DROP_SHADOW*SHARPEN", Kind::Number, T::Shadow, "", "1", "1", "3", "3"},
            {"DROP_SHADOW*ANISOTROPY", Kind::Combo, T::Shadow, "", "2", "2", "16", "16"},
            // Special
            {"TEXT_DIRECTION", Kind::Combo, T::Special, "", "RIGHT_TO_LEFT", "RIGHT_TO_LEFT", "TOP_TO_BOTTOM", "TOP_TO_BOTTOM"},
        };
    }

private slots:
    void initTestCase()
    {
        const QString ttf = dejaVuPath();
        if (ttf.isEmpty())
            QSKIP("DejaVuSans.ttf not found (set OBC_DEJAVU_SANS)");
        m_store = std::make_shared<native::MemoryAssetStore>();
        m_store->addFolder(QStringLiteral("/t"));
        m_backend = std::make_unique<native::NativeBackend>();
        m_backend->setAssetStore(m_store);
        m_backend->start();
        const QString imported = sync(QStringLiteral("FONT IMPORT \"/f\" te_dv \"%1\"").arg(ttf));
        QVERIFY2(!imported.startsWith(QLatin1String("ERROR")), qPrintable(imported));
        const auto a = m_store->idOf(QStringLiteral("/f/te_dv")), b = m_store->idOf(QStringLiteral("/f/te_dv-Blur-2"));
        QVERIFY(a && b);
        m_font = a->toEngineString(true);
        m_blurFont = b->toEngineString(true);
    }

    void cleanupTestCase()
    {
        m_backend.reset();
    }

    // The field table: the labels of the guide's editor, nothing for what the renderer does
    // not do yet, the short table for a V4 scene.
    void fieldTable()
    {
        QHash<QString, QString> labels;
        for (const FieldDef &f : classicTextFields())
            labels.insert(f.key, f.label);
        const std::pair<const char *, const char *> expected[] = {
            {"USEUNDER_LINE", "Underline"},
            {"PROP*KERNING", "Kerning"},
            {"KERNING", "Letter Spacing"},
            {"USEFIXED", "Fixed"},
            {"WORD_SPACING", "Word Spacing"},
            {"LINE_SPACING", "Leading"},
            {"UNDERLINE_TYPE", "Include Space"},
            {"UNDERLINE", "Position"},
            {"UNDERLINE_SIZE", "Width"},
            {"MATERIAL*COLOR_ENABLE", "Colored"},
            {"MATERIAL*ENLIGHTED", "Lighted"},
            {"MATERIAL*COLOR", "Color"},
            {"TEXT_TYPE", "Type"},
            {"DETAIL", "Detail"},
            {"SHARPEN", "Sharpen"},
            {"ANISOTROPY", "Anisotropic"},
            {"CHAR", "Justification Char"},
            {"DROP_SHADOW*FONT", "Font"},
            {"DROP_SHADOW*DIRECTION", "Direction"},
            {"DROP_SHADOW*DISTANCE", "Distance"},
            {"DROP_SHADOW*Z_OFFSET", "Z-Offset"},
            {"DROP_SHADOW*MATERIAL*ALPHA", "Alpha"},
            {"DROP_SHADOW*MATERIAL*COLOR", "Color"},
            {"DROP_SHADOW*MATERIAL*ENLIGHTED", "Lighted"},
            {"DROP_SHADOW*TEXT_TYPE", "Type"},
            {"DROP_SHADOW*SHARPEN", "Sharpen"},
            {"DROP_SHADOW*ANISOTROPY", "Anisotropic"},
            {"TEXT_DIRECTION", "Direction"},
        };
        for (const auto &[key, label] : expected)
            QVERIFY2(labels.value(QLatin1String(key)) == QLatin1String(label), key);
        // No field, hence no control, for what is stored only or not there yet.
        for (const QString &key : labels.keys()) {
            QVERIFY2(!key.contains(QLatin1String("QUALITY")) && !key.contains(QLatin1String("CLOCK")) && !key.contains(QLatin1String("FONT_STYLE"))
                         && !key.contains(QLatin1String("COMPLEX_SCRIPT")) && !key.contains(QLatin1String("SELECTION")),
                     qPrintable(key));
        }
        // Every row of the control table is a field, and every field but the text, the two font
        // slots and the kerning at the cursor (their own tests) is a row of the table.
        QSet<QString> covered{QStringLiteral("TEXT"), QStringLiteral("FONT"), QStringLiteral("DROP_SHADOW*FONT"), QStringLiteral("PROP*KERNING")};
        for (const Control &c : controlTable()) {
            QVERIFY2(labels.contains(QLatin1String(c.key)), c.key);
            covered.insert(QLatin1String(c.key));
        }
        for (const QString &key : labels.keys())
            QVERIFY2(covered.contains(key), qPrintable(key));
        // A classic text in a V4 scene: what it had before the tabs.
        QCOMPARE(classicTextFields(false).size(), 12);
        for (const FieldDef &f : classicTextFields(false))
            QVERIFY2(!f.key.startsWith(QLatin1String("DROP_SHADOW")) && !f.key.startsWith(QLatin1String("MATERIAL")), qPrintable(f.key));
        // Positions (line from 1, column from 0, in characters).
        QCOMPARE(classicTextPosition(QStringLiteral("Hxg"), 0), QStringLiteral("1.0"));
        QCOMPARE(classicTextPosition(QStringLiteral("Hxg"), 2), QStringLiteral("1.2"));
        QCOMPARE(classicTextPosition(QStringLiteral("Hxg\nab"), 4), QStringLiteral("2.0"));
        QCOMPARE(classicTextPosition(QStringLiteral("Hxg\nab"), 6), QStringLiteral("2.2"));
        QCOMPARE(classicTextPosition(QString::fromUtf8("a\xf0\x9d\x84\x9e" "b"), 3), QStringLiteral("1.2")); // one character outside the BMP
        QCOMPARE(classicTextPosition(QStringLiteral("ab"), 9), QStringLiteral("1.2"));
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
        if (*c.before)
            QCOMPARE(geom(QLatin1String(c.before)), QString());
        Editor e = open();
        QWidget *w = widget(e, key, c.kind);
        QVERIFY(w);
        // In its tab, and the other tabs do not hold it.
        QVERIFY(e.form->tabBar());
        QCOMPARE(e.form->tabBar()->count(), 4);
        for (int t = 0; t < 4; ++t)
            QCOMPARE(e.form->tabPage(t)->isAncestorOf(w), t == int(c.tab));
        e.form->setCurrentTab(int(c.tab));
        QVERIFY(w->isVisibleTo(e.form.get()));
        QVERIFY2(w->isEnabled(), c.key);

        // The renderer's value, changed from outside, is shown after a refresh.
        QCOMPARE(geom(key + QStringLiteral(" SET ") + QLatin1String(c.set)), QString());
        const QString before = geom(key + QStringLiteral(" GET"));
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

    // The enable rules of TE§9 and the clamps the renderer answers.
    void enableRules()
    {
        newText();
        Editor e = open();
        const auto enabled = [&](const char *key, Kind kind) { return widget(e, QLatin1String(key), kind)->isEnabled(); };
        // A fresh text: Geometry, shadow Texture, colours off, orientation Left.
        QVERIFY(enabled("DETAIL", Kind::Combo));
        QVERIFY(!enabled("SHARPEN", Kind::Number));
        QVERIFY(!enabled("ANISOTROPY", Kind::Combo));
        QVERIFY(!enabled("MATERIAL*COLOR", Kind::Color));
        QVERIFY(!enabled("DROP_SHADOW*MATERIAL*COLOR", Kind::Color));
        QVERIFY(enabled("DROP_SHADOW*SHARPEN", Kind::Number));
        QVERIFY(enabled("DROP_SHADOW*ANISOTROPY", Kind::Combo));
        QVERIFY(!enabled("CHAR", Kind::Line));
        edit(e, QStringLiteral("TEXT_TYPE"), Kind::Segmented, QStringLiteral("T"));
        edit(e, QStringLiteral("DROP_SHADOW*TEXT_TYPE"), Kind::Segmented, QStringLiteral("NONE"));
        edit(e, QStringLiteral("MATERIAL*COLOR_ENABLE"), Kind::Bool, QStringLiteral("1"));
        edit(e, QStringLiteral("ORIENTATION"), Kind::Combo, QStringLiteral("CHAR"));
        QVERIFY(settle(e));
        QVERIFY(!enabled("DETAIL", Kind::Combo));
        QVERIFY(enabled("SHARPEN", Kind::Number));
        QVERIFY(enabled("ANISOTROPY", Kind::Combo));
        QVERIFY(enabled("MATERIAL*COLOR", Kind::Color));
        QVERIFY(!enabled("DROP_SHADOW*SHARPEN", Kind::Number));
        QVERIFY(!enabled("DROP_SHADOW*ANISOTROPY", Kind::Combo));
        QVERIFY(enabled("CHAR", Kind::Line));
        // The shadow's alpha switches its colour on (TE§2.1): the box and the well follow.
        edit(e, QStringLiteral("DROP_SHADOW*MATERIAL*ALPHA"), Kind::Number, QStringLiteral("50"));
        QVERIFY(settle(e));
        QCOMPARE(geom(QStringLiteral("DROP_SHADOW*MATERIAL*COLOR_ENABLE GET")), QStringLiteral("1"));
        QVERIFY(e.form->checkBox(QStringLiteral("DROP_SHADOW*MATERIAL*COLOR_ENABLE"))->isChecked());
        QVERIFY(enabled("DROP_SHADOW*MATERIAL*COLOR", Kind::Color));
        // The shadow's colour keeps that alpha.
        edit(e, QStringLiteral("DROP_SHADOW*MATERIAL*COLOR"), Kind::Color, colorText(e.form->colorWell(QStringLiteral("DROP_SHADOW*MATERIAL*COLOR"))->color()).replace(QStringLiteral("0.80 0.80 0.80"), QStringLiteral("0 0 0")));
        QVERIFY(settle(e));
        QCOMPARE(geom(QStringLiteral("DROP_SHADOW*MATERIAL*COLOR GET")).section(u' ', 0, 2), QStringLiteral("0.000000 0.000000 0.000000"));
        // (An alpha is a byte: 50 % is stored as 127 / 255, TE§1.2.)
        QVERIFY(qAbs(e.form->numberField(QStringLiteral("DROP_SHADOW*MATERIAL*ALPHA"))->value() - 50.0) < 0.5);
        // Clamps: the field shows what the renderer kept.
        edit(e, QStringLiteral("DROP_SHADOW*DIRECTION"), Kind::Number, QStringLiteral("400"));
        edit(e, QStringLiteral("DROP_SHADOW*DISTANCE"), Kind::Number, QStringLiteral("-10"));
        edit(e, QStringLiteral("UNDERLINE_SIZE"), Kind::Number, QStringLiteral("0"));
        QVERIFY(settle(e));
        QCOMPARE(geom(QStringLiteral("DROP_SHADOW*DIRECTION GET")), QStringLiteral("360"));
        QCOMPARE(geom(QStringLiteral("DROP_SHADOW*DISTANCE GET")), QStringLiteral("0"));
        QCOMPARE(geom(QStringLiteral("UNDERLINE_SIZE GET")), QStringLiteral("0.1"));
        QCOMPARE(e.form->numberField(QStringLiteral("DROP_SHADOW*DIRECTION"))->value(), 360.0);
        QCOMPARE(e.form->numberField(QStringLiteral("UNDERLINE_SIZE"))->value(), 0.1);
        // A blue label is a value away from its default; a click on it goes back.
        ui::FieldLabel *label = nullptr;
        for (ui::FieldLabel *l : e.form->findChildren<ui::FieldLabel *>())
            if (l->fullText() == QLatin1String("Direction") && e.form->tabPage(int(ui::ClassicTextTab::Shadow))->isAncestorOf(l))
                label = l;
        QVERIFY(label && label->isNonDefault());
        emit label->resetRequested();
        QVERIFY(settle(e));
        QCOMPARE(geom(QStringLiteral("DROP_SHADOW*DIRECTION GET")), QStringLiteral("320"));
        QVERIFY(!label->isNonDefault());
    }

    // "Kerning": the kerning at the text box's cursor, `PROP*KERNING … <line>.<column>`.
    void cursorKerning()
    {
        newText(QStringLiteral("Hxg"));
        geom(QStringLiteral("TEXT SET Hxg\nab"));
        Editor e = open();
        const QString key = QStringLiteral("PROP*KERNING");
        auto *text = e.form->findChild<ui::CommitTextEdit *>();
        ui::NumberField *nf = e.form->numberField(key);
        QVERIFY(text && nf);
        QCOMPARE(text->toPlainText(), QStringLiteral("Hxg\nab"));
        const auto cursorTo = [&](int position) {
            QTextCursor c = text->textCursor();
            c.setPosition(position);
            text->setTextCursor(c);
            QElapsedTimer t;
            t.start();
            while ((e.model->isRefreshing() || m_backend->pendingCount() > 0) && t.elapsed() < 5000)
                QTest::qWait(10);
            return refresh(*e.model);
        };
        // At the start of a line there is no gap before the cursor: the field is off (TE§7.1).
        QVERIFY(cursorTo(0));
        QCOMPARE(e.model->field(key)->argument, QStringLiteral("1.0"));
        QVERIFY(!nf->isEnabled());
        // After `H`: the renderer's value is shown …
        geom(QStringLiteral("PROP*KERNING SET 1.1 7"));
        QVERIFY(cursorTo(1));
        QCOMPARE(e.model->field(key)->argument, QStringLiteral("1.1"));
        QVERIFY(nf->isEnabled());
        QCOMPARE(nf->value(), 7.0);
        // … another gap has its own …
        QVERIFY(cursorTo(2));
        QCOMPARE(nf->value(), 0.0);
        // … and typing sets the gap at the cursor, in one undo step.
        nf->typeAndCommit(QStringLiteral("3"));
        QTRY_COMPARE_WITH_TIMEOUT(geom(QStringLiteral("PROP*KERNING GET 1.2")), QStringLiteral("3"), 5000);
        QCOMPARE(geom(QStringLiteral("PROP*KERNING GET 1.1")), QStringLiteral("7"));
        QVERIFY(settle(e));
        QCOMPARE(nf->value(), 3.0);
        sync(QStringLiteral("UNDOREDO UNDO"));
        QCOMPARE(geom(QStringLiteral("PROP*KERNING GET 1.2")), QStringLiteral("0"));
        sync(QStringLiteral("UNDOREDO REDO"));
        QCOMPARE(geom(QStringLiteral("PROP*KERNING GET 1.2")), QStringLiteral("3"));
        // The second line.
        QVERIFY(cursorTo(5)); // after `a`
        QCOMPARE(e.model->field(key)->argument, QStringLiteral("2.1"));
        nf->typeAndCommit(QStringLiteral("-2"));
        QTRY_COMPARE_WITH_TIMEOUT(geom(QStringLiteral("PROP*KERNING GET 2.1")), QStringLiteral("-2"), 5000);
        QVERIFY(settle(e));
        // The label resets the position at the cursor.
        ui::FieldLabel *label = nullptr;
        for (ui::FieldLabel *l : e.form->findChildren<ui::FieldLabel *>())
            if (l->fullText() == QLatin1String("Kerning"))
                label = l;
        QVERIFY(label && label->isNonDefault());
        emit label->resetRequested();
        QTRY_COMPARE_WITH_TIMEOUT(geom(QStringLiteral("PROP*KERNING GET 2.1")), QStringLiteral("0"), 5000);
        QCOMPARE(geom(QStringLiteral("PROP*KERNING GET 1.2")), QStringLiteral("3"));
        QVERIFY(settle(e));
        // The button resets every position of the text, as one step.
        QToolButton *all = nullptr;
        for (QToolButton *b : e.form->findChildren<QToolButton *>())
            if (b->property("role").toString() == QLatin1String("kerningResetAll"))
                all = b;
        QVERIFY(all);
        all->click();
        QTRY_COMPARE_WITH_TIMEOUT(geom(QStringLiteral("PROP*KERNING GET 1.2")), QStringLiteral("0"), 5000);
        QCOMPARE(geom(QStringLiteral("PROP*KERNING GET 1.1")), QStringLiteral("0"));
        QVERIFY(settle(e));
        sync(QStringLiteral("UNDOREDO UNDO"));
        QCOMPARE(geom(QStringLiteral("PROP*KERNING GET 1.1")), QStringLiteral("7"));
        QCOMPARE(geom(QStringLiteral("PROP*KERNING GET 1.2")), QStringLiteral("3"));
        // The letter spacing is another value.
        QCOMPARE(geom(QStringLiteral("KERNING GET")), QStringLiteral("0"));
    }

    // Typing in the text box moves the cursor, which the kerning field follows: it stays one
    // undo step, and the view gets each keystroke.
    void typingIsOneStep()
    {
        newText(QStringLiteral("Hxg"));
        Editor e = open();
        auto *text = e.form->findChild<ui::CommitTextEdit *>();
        QVERIFY(text);
        e.form->activateWindow();
        text->setFocus();
        QTextCursor c = text->textCursor();
        c.movePosition(QTextCursor::End);
        text->setTextCursor(c);
        QVERIFY(settle(e));
        QTest::keyClick(text, Qt::Key_A);
        QTRY_COMPARE_WITH_TIMEOUT(geom(QStringLiteral("TEXT GET")).trimmed(), QStringLiteral("Hxga"), 5000);
        QVERIFY(e.model->gestureActive());
        QTest::qWait(50);
        QTest::keyClick(text, Qt::Key_B);
        QTRY_COMPARE_WITH_TIMEOUT(geom(QStringLiteral("TEXT GET")).trimmed(), QStringLiteral("Hxgab"), 5000);
        QVERIFY(e.model->gestureActive());
        QTest::keyClick(text, Qt::Key_Return, Qt::ControlModifier); // closes the step
        QVERIFY(settle(e));
        QVERIFY(!e.model->gestureActive());
        // The kerning field is at the cursor, after `b`.
        QCOMPARE(e.model->field(QStringLiteral("PROP*KERNING"))->argument, QStringLiteral("1.5"));
        QVERIFY(e.form->numberField(QStringLiteral("PROP*KERNING"))->isEnabled());
        sync(QStringLiteral("UNDOREDO UNDO"));
        QCOMPARE(geom(QStringLiteral("TEXT GET")).trimmed(), QStringLiteral("Hxg"));
    }

    // The shadow's font slot: the widget of the text's font, on DROP_SHADOW*FONT.
    void shadowFont()
    {
        newText();
        Editor e = open();
        const QList<ui::AssetSlot *> fontSlots = e.form->findChildren<ui::AssetSlot *>();
        QCOMPARE(fontSlots.size(), 2);
        ui::AssetSlot *shadow = nullptr, *own = nullptr;
        for (ui::AssetSlot *s : fontSlots)
            (e.form->tabPage(int(ui::ClassicTextTab::Shadow))->isAncestorOf(s) ? shadow : own) = s;
        QVERIFY(shadow && own);
        QVERIFY(ui::AssetSlot::accepts(ui::AssetSlot::Accept::ClassicFont, 51));
        const QString ownHandle = geom(QStringLiteral("FONT GET"));
        QCOMPARE(geom(QStringLiteral("DROP_SHADOW*FONT GET")), ownHandle); // a fresh shadow has the text's font
        QTRY_COMPARE_WITH_TIMEOUT(shadow->assetUuid(), m_font, 5000);
        QCOMPARE(own->assetUuid(), m_font);
        // A font dropped on the slot.
        emit shadow->assetDropped(m_blurFont, QStringLiteral("te_dv-Blur-2"));
        QTRY_VERIFY_WITH_TIMEOUT(geom(QStringLiteral("DROP_SHADOW*FONT GET")) != ownHandle, 5000);
        QCOMPARE(geom(QStringLiteral("FONT GET")), ownHandle);
        QCOMPARE(sync(geom(QStringLiteral("DROP_SHADOW*FONT GET")) + QStringLiteral("*UUID GET")), m_blurFont);
        QVERIFY(settle(e));
        QTRY_COMPARE_WITH_TIMEOUT(shadow->assetUuid(), m_blurFont, 5000);
        QCOMPARE(own->assetUuid(), m_font);
        // Undo: the text's font again.
        sync(QStringLiteral("UNDOREDO UNDO"));
        QCOMPARE(geom(QStringLiteral("DROP_SHADOW*FONT GET")), ownHandle);
        QVERIFY(refresh(*e.model));
        QTRY_COMPARE_WITH_TIMEOUT(shadow->assetUuid(), m_font, 5000);
    }

    // Everything set through the widgets is in the saved scene: a second editor on the loaded
    // scene shows the same.
    void saveAndLoad()
    {
        newText(QStringLiteral("Hxg yz"));
        Editor e = open();
        // The order keeps the enable rules' conditions: the rows are edited whatever their state
        // (the stored value does not depend on it), and the last edit of a key counts.
        QHash<QString, QString> expected;
        const QList<Control> all = controlTable();
        for (const Control &c : all) {
            const QString key = QLatin1String(c.key);
            if (key == QLatin1String("DROP_SHADOW") || key == QLatin1String("MATERIAL*COLOR_ENABLE")
                || key == QLatin1String("DROP_SHADOW*MATERIAL*COLOR_ENABLE"))
                continue; // switched on below
            edit(e, key, c.kind, QLatin1String(c.edit));
            QVERIFY2(settle(e), c.key);
            expected.insert(key, QLatin1String(c.gets));
        }
        for (const char *key : {"DROP_SHADOW", "MATERIAL*COLOR_ENABLE", "DROP_SHADOW*MATERIAL*COLOR_ENABLE", "USEUNDER_LINE"}) {
            edit(e, QLatin1String(key), Kind::Bool, QStringLiteral("1"));
            QVERIFY(settle(e));
            expected.insert(QLatin1String(key), QStringLiteral("1"));
        }
        e.form->findChild<ui::CommitTextEdit *>()->setFocus();
        QTextCursor cur = e.form->findChild<ui::CommitTextEdit *>()->textCursor();
        cur.setPosition(2);
        e.form->findChild<ui::CommitTextEdit *>()->setTextCursor(cur);
        QVERIFY(settle(e));
        e.form->numberField(QStringLiteral("PROP*KERNING"))->typeAndCommit(QStringLiteral("4.5"));
        QVERIFY(settle(e));
        emit e.form->findChildren<ui::AssetSlot *>().last()->assetDropped(m_blurFont, QStringLiteral("te_dv-Blur-2"));
        QVERIFY(settle(e));
        // The colours as the renderer answers them now (the colour edits ran with the colour off).
        for (const char *key : {"MATERIAL*COLOR", "DROP_SHADOW*MATERIAL*COLOR", "DROP_SHADOW*MATERIAL*ALPHA"})
            expected.insert(QLatin1String(key), geom(QLatin1String(key) + QStringLiteral(" GET")));
        for (auto it = expected.constBegin(); it != expected.constEnd(); ++it)
            QVERIFY2(geom(it.key() + QStringLiteral(" GET")) == it.value(), qPrintable(it.key() + u' ' + geom(it.key() + QStringLiteral(" GET"))));

        const QString uuid = sync(QStringLiteral("SCENE SAVE_AS \"%1\" \"/t/te_editor\"").arg(m_scene));
        QVERIFY2(uuid.startsWith(u'<'), qPrintable(uuid));
        const QString first = m_text;
        e = Editor();
        QVERIFY(!sync(QStringLiteral("SCENE CLOSE \"%1\" DEFAULT").arg(m_scene)).startsWith(QLatin1String("ERROR")));
        const QString loaded = sync(QStringLiteral("SCENE LOAD \"%1\" -1").arg(uuid));
        QVERIFY2(loaded.startsWith(u'#'), qPrintable(loaded));
        const QString tree = sync(loaded + QStringLiteral("*TREE GET_EX 1 0 0 1"));
        const QString h = QRegularExpression(QStringLiteral("\\{[\\d/]+ (\\d+) te_text ")).match(tree).captured(1);
        QVERIFY2(!h.isEmpty(), qPrintable(tree));
        m_scene = loaded;
        m_text = u'#' + h;
        for (auto it = expected.constBegin(); it != expected.constEnd(); ++it)
            QVERIFY2(geom(it.key() + QStringLiteral(" GET")) == it.value(), qPrintable(it.key() + u' ' + geom(it.key() + QStringLiteral(" GET"))));
        QCOMPARE(geom(QStringLiteral("PROP*KERNING GET 1.2")), QStringLiteral("4.5"));
        QCOMPARE(sync(geom(QStringLiteral("DROP_SHADOW*FONT GET")) + QStringLiteral("*UUID GET")), m_blurFont);
        // The editor on the loaded text shows them.
        Editor e2 = open();
        for (const Control &c : all) {
            const QString key = QLatin1String(c.key);
            if (c.kind == Kind::Color || !expected.contains(key))
                continue;
            const QString want = expected.value(key);
            QString got = shown(e2, key, c.kind);
            if (c.kind == Kind::EnumBool)
                got = got == QLatin1String("1") ? QStringLiteral("INCLUDE_SPACE") : QStringLiteral("EXCLUDE_SPACE");
            QVERIFY2(got == want, qPrintable(key + u' ' + got + u' ' + want));
        }
        QCOMPARE(colorText(e2.form->colorWell(QStringLiteral("MATERIAL*COLOR"))->color()), QStringLiteral("0.00 1.00 0.00 0.50"));
    }

    // A classic text in a V4 scene, where the effects are not drawn: the short form, no tabs.
    void v4Form()
    {
        newText(QStringLiteral("Hxg"), false);
        Editor e = open(false);
        QVERIFY(!e.form->tabBar());
        QCOMPARE(e.form->findChildren<ui::AssetSlot *>().size(), 1);
        QVERIFY(e.form->numberField(QStringLiteral("KERNING")));
        QVERIFY(!e.form->numberField(QStringLiteral("PROP*KERNING")));
        QVERIFY(!e.form->checkBox(QStringLiteral("DROP_SHADOW")));
        e.form->numberField(QStringLiteral("KERNING"))->typeAndCommit(QStringLiteral("2"));
        QTRY_COMPARE_WITH_TIMEOUT(geom(QStringLiteral("KERNING GET")), QStringLiteral("2"), 5000);
    }

    // The tab shown is kept for the next page of the kind (pages are built at every selection).
    void tabIsRemembered()
    {
        newText();
        {
            Editor e = open();
            e.form->tabBar()->button(int(ui::ClassicTextTab::Shadow))->click();
            QCOMPARE(e.form->currentTab(), int(ui::ClassicTextTab::Shadow));
            QVERIFY(e.form->tabPage(int(ui::ClassicTextTab::Shadow))->isVisibleTo(e.form.get()));
            QVERIFY(!e.form->tabPage(int(ui::ClassicTextTab::Basic))->isVisibleTo(e.form.get()));
        }
        Editor e = open();
        QCOMPARE(e.form->currentTab(), int(ui::ClassicTextTab::Shadow));
        e.form->tabBar()->button(int(ui::ClassicTextTab::Basic))->click();
    }

    // One picture per tab of the editor with a V3 text selected (only when asked for).
    void grabs()
    {
        const QString dir = QString::fromLocal8Bit(qgetenv("OBC_TE_EDITOR_GRABS"));
        if (dir.isEmpty())
            QSKIP("set OBC_TE_EDITOR_GRABS=<dir> to write the pictures");
        QVERIFY(QDir().mkpath(dir));
        newText(QStringLiteral("Hxg yz"));
        geom(QStringLiteral("DROP_SHADOW SET 1"));
        geom(QStringLiteral("DROP_SHADOW*FONT SET ") + m_blurFont);
        geom(QStringLiteral("DROP_SHADOW*MATERIAL*COLOR_ENABLE SET 1"));
        geom(QStringLiteral("DROP_SHADOW*MATERIAL*COLOR SET 0 0 0 1"));
        geom(QStringLiteral("DROP_SHADOW*MATERIAL*ALPHA SET 50"));
        geom(QStringLiteral("DROP_SHADOW*DISTANCE SET 5"));
        geom(QStringLiteral("MATERIAL*COLOR_ENABLE SET 1"));
        geom(QStringLiteral("MATERIAL*COLOR SET 1 0.8 0.2 1"));
        geom(QStringLiteral("USEUNDER_LINE SET 1"));
        geom(QStringLiteral("PROP*KERNING SET 1.2 3"));
        QWidget host;
        host.setObjectName(QStringLiteral("propertiesPanel"));
        auto *lay = new QVBoxLayout(&host);
        lay->setContentsMargins(8, 8, 8, 8);
        Editor e = open();
        lay->addWidget(e.form.get());
        lay->addStretch(1);
        host.show();
        QTextCursor cur = e.form->findChild<ui::CommitTextEdit *>()->textCursor();
        cur.setPosition(2);
        e.form->findChild<ui::CommitTextEdit *>()->setTextCursor(cur);
        QVERIFY(settle(e));
        QTRY_VERIFY_WITH_TIMEOUT(!e.form->findChildren<ui::AssetSlot *>().last()->assetUuid().isEmpty(), 5000);
        const char *names[] = {"basic", "orientation", "shadow", "special"};
        for (int t = 0; t < 4; ++t) {
            e.form->tabBar()->button(t)->click();
            QCoreApplication::processEvents();
            host.resize(420, 100);
            host.resize(420, host.sizeHint().height());
            QCoreApplication::processEvents();
            const QString file = QStringLiteral("%1/classic-text-%2.png").arg(dir, QLatin1String(names[t]));
            QVERIFY2(host.grab().save(file), qPrintable(file));
        }
        e.form->tabBar()->button(0)->click();
        e.form->setParent(nullptr);
    }
};

int main(int argc, char **argv)
{
    // Private settings and data directories: nothing of the user's is read or written.
    QTemporaryDir home;
    for (const char *var : {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_CACHE_HOME", "XDG_STATE_HOME"})
        qputenv(var, QFile::encodeName(home.path() + u'/' + QLatin1String(var)));
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("obc-test"));
    QCoreApplication::setApplicationName(QStringLiteral("tst_classic_text_editor"));
    obc::theme::apply(app);
    TstClassicTextEditor t;
    return QTest::qExec(&t, argc, argv);
}

#include "tst_classic_text_editor.moc"
