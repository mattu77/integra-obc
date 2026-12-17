#include "TextV4Editor.h"

#include "ClassicTextEditor.h"

#include "Theme.h"
#include "engine/CommandBackend.h"
#include "model/FontManagement.h"
#include "model/PropertyEditors.h"
#include "model/PropertyModel.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QCompleter>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QTextCursor>
#include <QTimer>
#include <QToolButton>

#include <memory>

namespace obc::ui {

namespace {

const QString kFaceKey = QStringLiteral("EDITOR*FONT_FACE");
const QString kLayoutKey = QStringLiteral("LAYOUT");
const QString kSelectKey = QStringLiteral("EDITOR*SELECT");

// The properties of the characters: their SET acts on the renderer's selection (TV§3.1).
QStringList styleKeys()
{
    return {QStringLiteral("EDITOR*FONT_SIZE"),
            QStringLiteral("EDITOR*COLOR"),
            QStringLiteral("EDITOR*MODIFIER"),
            QStringLiteral("EDITOR*UNDERLINE"),
            QStringLiteral("EDITOR*UNDERLINE*THICKNESS_REL"),
            QStringLiteral("EDITOR*UNDERLINE*THICKNESS_ABS"),
            QStringLiteral("EDITOR*UNDERLINE*OFFSET_REL"),
            QStringLiteral("EDITOR*UNDERLINE*OFFSET_ABS"),
            QStringLiteral("EDITOR*LETTER_SPACING*SCALE"),
            QStringLiteral("EDITOR*LETTER_SPACING*EXTEND_REL"),
            QStringLiteral("EDITOR*LETTER_SPACING*EXTEND_ABS"),
            kFaceKey};
}

// TV§10 (M7): the selection of the text box is the renderer's selection. The characters
// selected in the box are sent as `EDITOR*SELECT SET <begin> <end>` (code points) and every
// style row then sends the same command before its SET; the rows are read again and show
// the selection's values (a GET over characters that differ answers nothing: mixed).
// Without a selection in the box the rows act on the whole text (`EDITOR*SELECT ALL`): with
// a bare cursor the renderer would store nothing (TV§14.1 C), and every row would be dead.
// Opening the form sends nothing. A selection the renderer already holds (a loaded scene's,
// another client's) is shown in the box when it is part of the text.
void bindSelection(EditorForm *f, CommitTextEdit *box)
{
    props::PropertyModel *pm = f->model();
    struct State {
        int begin = 0, end = 0; // what the style rows act on; begin = end: the whole text
        bool applying = false;  // the box is being given the renderer's selection
    };
    auto st = std::make_shared<State>();
    const auto command = [](int b, int e) { return b < e ? QStringLiteral("*EDITOR*SELECT SET %1 %2").arg(b).arg(e) : QStringLiteral("*EDITOR*SELECT ALL"); };
    const auto actOn = [=](int b, int e) {
        st->begin = b;
        st->end = e;
        for (const QString &key : styleKeys())
            pm->setFieldPre(key, command(b, e));
    };
    // The box's selection in code points; the whole text and none are both "everything".
    const auto boxSelection = [box]() -> std::pair<int, int> {
        const QTextCursor c = box->textCursor();
        if (!c.hasSelection())
            return {0, 0};
        const QString text = box->toPlainText();
        const int b = int(text.left(c.selectionStart()).toUcs4().size()), e = int(text.left(c.selectionEnd()).toUcs4().size());
        return b == 0 && e == int(text.toUcs4().size()) ? std::pair{0, 0} : std::pair{b, e};
    };
    auto *later = new QTimer(box);
    later->setSingleShot(true);
    later->setInterval(60); // a selection dragged with the mouse is sent when it rests
    QObject::connect(later, &QTimer::timeout, box, [=] {
        if (st->applying || pm->targets().size() != 1 || !pm->link())
            return;
        const auto [b, e] = boxSelection();
        if (b == st->begin && e == st->end)
            return;
        actOn(b, e);
        pm->link()->send(pm->targets().constFirst().object + command(b, e), f, [pm](const EngineReply &) { pm->refresh(); });
    });
    QObject::connect(box, &QPlainTextEdit::selectionChanged, later, [=] {
        if (!st->applying)
            later->start();
    });
    // After every read: the renderer's selection. A part of the text → the box shows it.
    f->onUpdate([=, guard = QPointer<CommitTextEdit>(box)] {
        if (!guard || later->isActive())
            return;
        const props::FieldValue v = pm->value(kSelectKey);
        if (pm->targets().size() != 1 || !v.available || v.mixed) {
            actOn(0, 0);
            return;
        }
        const QStringList parts = v.value.toString().split(u' ', Qt::SkipEmptyParts);
        const QString text = box->toPlainText();
        const QList<uint> points = text.toUcs4();
        int b = parts.value(0).toInt(), e = parts.value(1).toInt();
        if (b >= e || e > points.size() || (b == 0 && e == points.size()) || box->isDirty())
            b = e = 0;
        if (b == st->begin && e == st->end)
            return;
        actOn(b, e);
        if (boxSelection() == std::pair{b, e})
            return;
        // Code points → positions of the box.
        const auto position = [&](int n) { return int(QString::fromUcs4(reinterpret_cast<const char32_t *>(points.constData()), n).size()); };
        st->applying = true;
        QTextCursor c = box->textCursor();
        if (b < e) {
            c.setPosition(position(b));
            c.setPosition(position(e), QTextCursor::KeepAnchor);
        } else {
            c.clearSelection();
        }
        box->setTextCursor(c);
        st->applying = false;
    });
}

// Font Family and Font Style (TV§10): two lists filled from the renderer's font library
// (`FONT_LIBRARY*FONT_FACE SEARCH "" ""`). The family list is searched by typing; a star marks
// the user's favourite families, which come first. A choice sets the face of the whole text
// like a dropped asset does (`EDITOR*SELECT ALL`, `EDITOR*FONT_FACE SET <uuid>`, one undo
// step). What the text uses comes from `#c*GEOM*FONT_FACE LIST`; a face that cannot be loaded
// (TV§4.4) keeps its stored family and style in the Font row, with a warning mark.
void addFontFacePicker(EditorForm *f, AssetSlot *slot, QLabel *warning)
{
    props::PropertyModel *pm = f->model();
    auto *manager = new fontmgmt::FontManager(pm->link(), f);

    auto *familyRow = new QWidget(f);
    auto *fl = new QHBoxLayout(familyRow);
    fl->setContentsMargins(0, 0, 0, 0);
    fl->setSpacing(4);
    auto *family = new QComboBox(familyRow);
    family->setObjectName(QStringLiteral("fontFamilyCombo"));
    family->setFocusPolicy(Qt::StrongFocus);
    family->setEditable(true);
    family->setInsertPolicy(QComboBox::NoInsert);
    family->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    family->setMinimumContentsLength(8);
    family->completer()->setCompletionMode(QCompleter::PopupCompletion);
    family->completer()->setFilterMode(Qt::MatchContains);
    family->completer()->setCaseSensitivity(Qt::CaseInsensitive);
    family->lineEdit()->setPlaceholderText(QObject::tr("Search font family"));
    auto *star = new QToolButton(familyRow);
    star->setObjectName(QStringLiteral("fontFavouriteButton"));
    star->setIcon(theme::icon(QStringLiteral("star")));
    star->setCheckable(true);
    star->setAutoRaise(true);
    star->setToolTip(QObject::tr("Favourite: listed first"));
    auto *update = new QToolButton(familyRow);
    update->setObjectName(QStringLiteral("fontLibraryUpdateButton"));
    update->setIcon(theme::icon(QStringLiteral("database")));
    update->setAutoRaise(true);
    update->setToolTip(QObject::tr("Update Font Library"));
    fl->addWidget(family, 1);
    fl->addWidget(star);
    fl->addWidget(update);
    f->addWidgetRow(QObject::tr("Family"), familyRow);

    auto *style = new QComboBox(f);
    style->setObjectName(QStringLiteral("fontStyleCombo"));
    style->setFocusPolicy(Qt::StrongFocus);
    style->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    style->setMinimumContentsLength(8);
    f->addWidgetRow(QObject::tr("Style"), style);

    struct State {
        fontmgmt::LibraryFace current; // the text's face as `FONT_FACE LIST` answers it
        bool listed = false;           // the text's face list has a row
        int rows = 0;                  // the faces the text uses (several: per-character faces, TV§6)
        bool answered = false;         // a `FONT_FACE LIST` reply is in
        QString listedFor;             // the uuid `current` was read for
        int serial = 0;
    };
    auto st = std::make_shared<State>();
    const QIcon warn = theme::icon(QStringLiteral("warning"));

    const auto show = [=] {
        if ((family->view() && family->view()->isVisible()) || (style->view() && style->view()->isVisible()))
            return; // a popup is open
        const props::FieldValue v = pm->value(kFaceKey);
        const props::AssetRef ref = v.value.value<props::AssetRef>();
        const QList<fontmgmt::LibraryFace> &library = manager->library();
        // The selected characters have several faces: `EDITOR*FONT_FACE GET` answers nothing
        // while the text lists more than one (TV§3.1).
        const bool severalFaces = !v.mixed && ref.isEmpty() && st->answered && st->rows > 1;
        const bool hasFace = !v.mixed && !ref.isEmpty();
        // The face in use: the text's own row, else the library's row of that uuid.
        fontmgmt::LibraryFace cur;
        bool known = false;
        if (hasFace && st->answered && st->listed) {
            cur = st->current;
            known = true;
        }
        if (hasFace && !known)
            for (const fontmgmt::LibraryFace &l : library)
                if (l.faceId == ref.uuid) {
                    cur = l;
                    known = true;
                }
        bool inLibrary = false;
        for (const fontmgmt::LibraryFace &l : library)
            inLibrary = inLibrary || (known && l.faceId == cur.faceId);
        // TV§4.4: no asset (no row columns), no font file (no file columns), or an entry that
        // names no font face (no row at all).
        const bool missing = hasFace && st->answered && (!st->listed || cur.fileId.isEmpty());

        const QStringList favourites = fontmgmt::favouriteFamilies();
        const QStringList names = fontmgmt::families(library, favourites);
        const QSignalBlocker b1(family), b2(style);
        family->clear();
        if (known && !cur.family.isEmpty() && !names.contains(cur.family))
            family->addItem(warn, cur.family, cur.family); // not in the library: kept, marked
        int stars = 0;
        for (const QString &n : names) {
            const bool fav = favourites.contains(n);
            if (!fav && stars > 0) {
                family->insertSeparator(family->count());
                stars = 0;
            }
            fav ? family->addItem(theme::icon(QStringLiteral("star")), n, n) : family->addItem(n, n);
            stars += fav;
        }
        const int fi = known ? family->findData(cur.family) : -1;
        family->setCurrentIndex(fi);
        if (fi < 0)
            family->setEditText(QString());
        family->lineEdit()->setPlaceholderText(v.mixed || severalFaces ? QStringLiteral("-") : QObject::tr("Search font family"));
        star->setEnabled(fi >= 0 && names.contains(cur.family));
        star->setChecked(fi >= 0 && favourites.contains(cur.family));

        style->clear();
        const QList<fontmgmt::LibraryFace> faces = known ? fontmgmt::familyFaces(library, cur.family) : QList<fontmgmt::LibraryFace>{};
        if (known && !inLibrary)
            style->addItem(warn, cur.style, cur.faceId);
        for (const fontmgmt::LibraryFace &l : faces) {
            int same = 0;
            for (const fontmgmt::LibraryFace &o : faces)
                same += o.style == l.style;
            // Two files with a face of the same name: told apart by the file.
            style->addItem(same > 1 ? QStringLiteral("%1 (%2)").arg(l.style, l.fileName) : l.style, l.faceId);
        }
        style->setCurrentIndex(known ? style->findData(cur.faceId) : -1);
        style->setEnabled(style->count() > 0);

        warning->setVisible(missing);
        if (!missing) {
            warning->setToolTip(QString());
            return;
        }
        // The Font row keeps the stored family and style; the tooltip names the stand-in.
        const QString name = (cur.family + u' ' + cur.style).trimmed();
        QString tip;
        if (!st->listed)
            tip = QObject::tr("The text's font face entry names an asset that is not a font face. The Renderer draws the text with its default sans-serif font.");
        else if (name.isEmpty())
            tip = QObject::tr("The font face %1 is not in the database. The Renderer draws the text with its default sans-serif font.").arg(cur.faceId);
        else
            tip = QObject::tr("The font file of \"%1\" is not in the database. The Renderer draws the text with the system font \"%1\" if it has one, "
                              "otherwise with its default sans-serif font.")
                      .arg(name);
        warning->setToolTip(tip);
        slot->setContent(name.isEmpty() ? QObject::tr("Missing font face") : name, QString());
        slot->setToolTip(tip);
    };

    // The text's faces, asked after every read of the fields.
    const auto ask = [=] {
        slot->setToolTip(QString());
        const props::FieldValue v = pm->value(kFaceKey);
        const props::AssetRef ref = v.value.value<props::AssetRef>();
        if (v.mixed || pm->targets().size() != 1 || !pm->link()) {
            ++st->serial;
            st->answered = false;
            show();
            return;
        }
        const int serial = ++st->serial;
        if (st->listedFor != ref.uuid)
            st->answered = false; // another face: nothing is known until the reply
        show();
        pm->link()->send(pm->targets().constFirst().object + QStringLiteral("*FONT_FACE LIST"), f, [=](const EngineReply &r) {
            if (serial != st->serial)
                return;
            const QList<fontmgmt::LibraryFace> rows = r.ok() ? fontmgmt::parseLibraryRows(r.payload) : QList<fontmgmt::LibraryFace>{};
            st->answered = r.ok();
            st->rows = int(rows.size());
            // The row of the face in use (the selection's, where the characters have several).
            st->current = rows.value(0);
            st->listed = !rows.isEmpty() && !ref.isEmpty();
            bool own = false;
            for (const fontmgmt::LibraryFace &row : rows)
                if (!own && row.faceId == ref.uuid) {
                    st->current = row;
                    own = true;
                }
            if (rows.size() > 1 && !own)
                st->listed = false;
            st->listedFor = ref.uuid;
            show();
        });
    };
    QObject::connect(pm, &props::PropertyModel::refreshed, family, ask);
    QObject::connect(manager, &fontmgmt::FontManager::libraryChanged, family, show);
    QObject::connect(manager, &fontmgmt::FontManager::fontsUpdated, family, [manager] { manager->refreshLibrary(); });
    QObject::connect(update, &QToolButton::clicked, family, [manager] { manager->updateLibrary(); });

    const auto setFace = [=](const fontmgmt::LibraryFace &face) {
        if (face.faceId.isEmpty())
            return;
        props::AssetRef a;
        a.uuid = face.faceId;
        pm->commit(kFaceKey, QVariant::fromValue(a));
    };
    QObject::connect(family, &QComboBox::activated, family, [=](int i) {
        const QString name = family->itemData(i).toString();
        const fontmgmt::LibraryFace face = fontmgmt::faceForFamily(manager->library(), name, st->listed ? st->current.style : QString());
        if (face.faceId.isEmpty() || (st->listed && face.faceId == st->current.faceId))
            return show();
        setFace(face);
    });
    // Typed text that names no family: back to the family in use.
    QObject::connect(family->lineEdit(), &QLineEdit::editingFinished, family, [=] {
        if (family->findText(family->currentText(), Qt::MatchFixedString) < 0)
            show();
    });
    QObject::connect(style, &QComboBox::activated, style, [=](int i) {
        const QString id = style->itemData(i).toString();
        for (const fontmgmt::LibraryFace &l : manager->library())
            if (l.faceId == id)
                return setFace(l);
    });
    QObject::connect(star, &QToolButton::clicked, star, [=](bool on) {
        fontmgmt::setFavouriteFamily(family->currentData().toString(), on);
        show();
    });
    manager->refreshLibrary();
    ask();
}

// TV§10 "Effects": Subscript, Superscript and Underline as toggle buttons. Subscript and
// Superscript are the two values of `EDITOR*MODIFIER` (both off: NONE), Underline is
// `EDITOR*UNDERLINE`. A selection whose characters differ shows no button on.
void addEffectsRow(EditorForm *f)
{
    props::PropertyModel *pm = f->model();
    const QString modifierKey = QStringLiteral("EDITOR*MODIFIER"), underlineKey = QStringLiteral("EDITOR*UNDERLINE");
    auto *content = new QWidget(f);
    auto *lay = new QHBoxLayout(content);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(2);
    const auto button = [&](const QString &text, const char *name) {
        auto *b = new QToolButton(content);
        b->setObjectName(QStringLiteral("segment")); // the look of the segmented rows
        b->setProperty("effect", QLatin1String(name));
        b->setText(text);
        b->setCheckable(true);
        b->setFocusPolicy(Qt::TabFocus);
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        b->setFixedHeight(22);
        lay->addWidget(b, 1);
        return b;
    };
    QToolButton *sub = button(QObject::tr("Subscript"), "SUBSCRIPT");
    QToolButton *super = button(QObject::tr("Superscript"), "SUPERSCRIPT");
    QToolButton *underline = button(QObject::tr("Underline"), "UNDERLINE");
    f->addCustomRow(QObject::tr("Effects"), content, {modifierKey, underlineKey});
    QObject::connect(sub, &QToolButton::clicked, sub, [=](bool on) { pm->commit(modifierKey, on ? QStringLiteral("SUBSCRIPT") : QStringLiteral("NONE")); });
    QObject::connect(super, &QToolButton::clicked, super, [=](bool on) { pm->commit(modifierKey, on ? QStringLiteral("SUPERSCRIPT") : QStringLiteral("NONE")); });
    QObject::connect(underline, &QToolButton::clicked, underline, [=](bool on) { pm->commit(underlineKey, on); });
    f->onUpdate([=, guard = QPointer<QWidget>(content)] {
        if (!guard)
            return;
        const props::FieldValue m = pm->value(modifierKey), u = pm->value(underlineKey);
        const QString modifier = m.mixed ? QString() : m.value.toString();
        sub->setChecked(modifier == QLatin1String("SUBSCRIPT"));
        super->setChecked(modifier == QLatin1String("SUPERSCRIPT"));
        underline->setChecked(!u.mixed && u.value.toBool());
        const QString differ = QObject::tr("The selected characters differ");
        sub->setToolTip(m.mixed ? differ : QString());
        super->setToolTip(m.mixed ? differ : QString());
        underline->setToolTip(u.mixed ? differ : QString());
    });
}

} // namespace

void buildTextV4Editor(EditorForm *f)
{
    props::PropertyModel *pm = f->model();
    f->setLiveTyping(true); // the view follows each keystroke, as the text itself
    f->beginSection(QObject::tr("Font"));
    // The asset slot (a FONT_FACE dropped from the asset browser) with the warning mark of a
    // face that cannot be loaded, then the Family and Style lists.
    auto *slot = new AssetSlot(AssetSlot::Accept::FontFace, f);
    auto *fontRow = new QWidget(f);
    auto *rl = new QHBoxLayout(fontRow);
    rl->setContentsMargins(0, 0, 0, 0);
    rl->setSpacing(4);
    auto *warning = new QLabel(fontRow);
    warning->setObjectName(QStringLiteral("fontFaceWarning"));
    warning->setPixmap(theme::icon(QStringLiteral("warning")).pixmap(16, 16));
    warning->setVisible(false);
    rl->addWidget(slot);
    rl->addWidget(warning);
    rl->addStretch(1);
    bindFontSlot(f, slot, kFaceKey);
    f->addWidgetRow(QString(), fontRow);
    addFontFacePicker(f, slot, warning);
    f->endSection();
    QWidget *textRow = f->addTextEdit(QStringLiteral("UTF8_TEXT"), QObject::tr("Text"), 80);
    // The characters selected in the box are what the style rows act on (TV§10, M7).
    if (auto *box = textRow->findChild<CommitTextEdit *>()) {
        box->setToolTip(QObject::tr("Select characters to give them their own font, size, color, modifier, underline or letter spacing. "
                                    "Without a selection the rows act on the whole text. Editing the text gives every character the text's style again."));
        bindSelection(f, box);
    }
    f->beginSection(QObject::tr("Basic Styling"));
    f->addNumber(QStringLiteral("EDITOR*FONT_SIZE"));
    addEffectsRow(f);
    f->addColor(QStringLiteral("EDITOR*COLOR"), QObject::tr("Color"));
    f->endSection();
    f->beginSection(QObject::tr("Layout"));
    // TV§14.1 A: each orientation keeps its own alignment pair; the rows of the text's
    // orientation are shown (several texts of both orientations: both pairs).
    const auto orientationIs = [pm](const char *name) {
        const props::FieldValue v = pm->value(kLayoutKey);
        return v.mixed || v.value.toString() == QLatin1String(name);
    };
    for (const char *orientation : {"HORIZONTAL", "VERTICAL"}) {
        const QString base = QStringLiteral("LAYOUT*%1*ALIGNMENT*").arg(QLatin1String(orientation));
        f->showWhen(f->addSegmented(base + QStringLiteral("HORIZONTAL"), QObject::tr("Horizontal")), [orientationIs, orientation] { return orientationIs(orientation); });
        f->showWhen(f->addSegmented(base + QStringLiteral("VERTICAL"), QObject::tr("Vertical")), [orientationIs, orientation] { return orientationIs(orientation); });
    }
    f->addSegmented(QStringLiteral("WRAPPING*MODE"));
    f->addNumberRow(QObject::tr("Text Box"), {QStringLiteral("TEXT_BOX*WIDTH"), QStringLiteral("TEXT_BOX*HEIGHT")},
                    {QStringLiteral("W"), QStringLiteral("H")});
    // How the box and the text are placed about the origin (TV§5.3): inside the box, by the
    // alignment, or with the first / last baseline on the origin.
    f->addSegmented(QStringLiteral("TEXT_BOX*ADJUSTMENT"), QObject::tr("Adjustment"));
    // TV§5.8: horizontal lines or vertical columns; the paragraph direction of horizontal
    // text and the order of the columns of vertical text, each shown with its orientation
    // (several texts of both orientations: both).
    f->addSegmented(kLayoutKey, QObject::tr("Orientation"));
    f->showWhen(f->addSegmented(QStringLiteral("LAYOUT*HORIZONTAL*SCRIPT_DIRECTION"), QObject::tr("Script Direction")),
                [orientationIs] { return orientationIs("HORIZONTAL"); });
    f->showWhen(f->addSegmented(QStringLiteral("LAYOUT*VERTICAL*COLUMN_PROGRESSION"), QObject::tr("Column Order")),
                [orientationIs] { return orientationIs("VERTICAL"); });
    // The three terms of the line pitch (TV§5.3): a percentage of the font's, a part in
    // units of the font size, an absolute part. In a vertical text they are the column width.
    QWidget *lineHeight = f->addNumberRow(QObject::tr("Line Height"),
                                          {QStringLiteral("LINE_HEIGHT*SCALE"), QStringLiteral("LINE_HEIGHT*EXTEND_REL"), QStringLiteral("LINE_HEIGHT*EXTEND_ABS")},
                                          {QStringLiteral("%"), QObject::tr("Rel"), QObject::tr("Abs")});
    for (FieldLabel *l : lineHeight->findChildren<FieldLabel *>())
        if (l->fullText() == QObject::tr("Line Height")) {
            l->setObjectName(QStringLiteral("lineHeightLabel"));
            f->onUpdate([pm, l = QPointer<FieldLabel>(l)] {
                const props::FieldValue v = pm->value(kLayoutKey);
                if (l)
                    l->setFullText(!v.mixed && v.value.toString() == QLatin1String("VERTICAL") ? QObject::tr("Column Width") : QObject::tr("Line Height"));
            });
        }
    f->endSection();
    // Letter spacing is a property of characters that have a face (TV§3.1: without one the
    // renderer stores nothing), so the row is there once the text has a face.
    f->beginSection(QObject::tr("Advanced Styling"));
    QWidget *letterSpacing = f->addNumberRow(QObject::tr("Letter Spacing"),
                                             {QStringLiteral("EDITOR*LETTER_SPACING*SCALE"), QStringLiteral("EDITOR*LETTER_SPACING*EXTEND_REL"),
                                              QStringLiteral("EDITOR*LETTER_SPACING*EXTEND_ABS")},
                                             {QStringLiteral("%"), QObject::tr("Rel"), QObject::tr("Abs")});
    f->showWhen(letterSpacing, [pm] {
        const props::FieldValue v = pm->value(kFaceKey);
        const props::AssetRef a = v.value.value<props::AssetRef>();
        return v.mixed || !a.isEmpty();
    });
    // The underline (TV§6): where the bar's top edge is for the whole text, and the selected
    // characters' thickness and offset, each relative (× font size) + absolute. Skip mode and
    // continuation are stored by the renderer but not drawn by it: no rows for them.
    f->addSegmented(QStringLiteral("UNDERLINE*POSITIONING"), QObject::tr("Underline Position"));
    f->addNumberRow(QObject::tr("Thickness"), {QStringLiteral("EDITOR*UNDERLINE*THICKNESS_REL"), QStringLiteral("EDITOR*UNDERLINE*THICKNESS_ABS")},
                    {QObject::tr("Rel"), QObject::tr("Abs")});
    f->addNumberRow(QObject::tr("Offset"), {QStringLiteral("EDITOR*UNDERLINE*OFFSET_REL"), QStringLiteral("EDITOR*UNDERLINE*OFFSET_ABS")},
                    {QObject::tr("Rel"), QObject::tr("Abs")});
    // TV§5.6: the largest font size between the two that fits the text box.
    f->addBool(QStringLiteral("AUTO_FONT_SIZE*ACTIVE"), QObject::tr("Automatic Font Size"));
    f->addNumber(QStringLiteral("AUTO_FONT_SIZE*MIN_SIZE"), QObject::tr("Minimum"));
    f->addNumber(QStringLiteral("AUTO_FONT_SIZE*MAX_SIZE"), QObject::tr("Maximum"));
    // TV§5.7: what a tab character is — a jump to the next tab stop, a space, or the font's glyph.
    f->addSegmented(QStringLiteral("WHITESPACE*TAB_MODE"), QObject::tr("Tab Mode"));
    f->addNumber(QStringLiteral("WHITESPACE*TAB_STOP_WIDTH"), QObject::tr("Tab Stop Width"));
    f->endSection();
    // TV§8, §10 "Font Effects": per face of the text Bold, Shear, Offset and Scale, each an x
    // and a y in em. The rows of a face the text does not have are not there (its GET answers
    // an error); a text of several faces names them by their place in `FONT_FACE LIST`.
    Section *effects = f->beginSection(QObject::tr("Font Effects"));
    effects->setObjectName(QStringLiteral("fontEffectsSection"));
    const auto available = [pm](const QString &key) { return !pm->hasData() || pm->value(key).available; };
    for (int face = 0; face < props::kTextV4EffectFaces; ++face) {
        const QString base = QStringLiteral("FONT_EFFECT*/%1*").arg(face);
        QLabel *heading = f->addNote(QObject::tr("Face %1").arg(face + 1));
        heading->setObjectName(QStringLiteral("fontEffectFace%1").arg(face));
        // The heading is for telling faces apart: shown from the second face on.
        f->showWhen(heading, [pm, available, base] { return pm->hasData() && available(base + QStringLiteral("BOLD")) && available(QStringLiteral("FONT_EFFECT*/1*BOLD")); });
        const QStringList xy{QStringLiteral("X"), QStringLiteral("Y")};
        f->addFloats(base + QStringLiteral("BOLD"), xy, QObject::tr("Bold"));
        f->addFloats(base + QStringLiteral("SHEAR"), xy, QObject::tr("Shear"));
        f->addFloats(base + QStringLiteral("OFFSET"), xy, QObject::tr("Offset"));
        f->addFloats(base + QStringLiteral("SCALE"), xy, QObject::tr("Scale"));
    }
    f->endSection();
    f->showWhen(effects, [pm, available] { return pm->hasData() && available(QStringLiteral("FONT_EFFECT*/0*BOLD")); });
    f->beginSection(QObject::tr("Rendering"));
    f->addSegmented(QStringLiteral("RENDERING*METHOD"), QObject::tr("Method"));
    f->addSegmented(QStringLiteral("RENDERING*BOUNDING_BOX*TYPE"), QObject::tr("Bounding Box"));
    f->endSection();
    const auto methodIs = [pm](const char *name) {
        const props::FieldValue v = pm->value(QStringLiteral("RENDERING*METHOD"));
        return v.mixed || v.value.toString() == QLatin1String(name);
    };
    // TV§7.1, §10 "Sharp" (the method value RAZOR): the text drawn into a texture first, with
    // the texture's level of detail and a blur. Font colours and their blending belong to
    // colour fonts, which the Renderer does not draw: no rows for them.
    Section *sharp = f->beginSection(QObject::tr("Sharp"));
    sharp->setObjectName(QStringLiteral("sharpSection"));
    const QString offscreen = QStringLiteral("RENDERING*RAZOR*OFFSCREEN*");
    f->addBool(offscreen + QStringLiteral("ENABLE"), QObject::tr("Draw as Texture"));
    const auto asTexture = [pm, offscreen] {
        const props::FieldValue v = pm->value(offscreen + QStringLiteral("ENABLE"));
        return v.mixed || v.value.toBool();
    };
    f->showWhen(f->addNumber(offscreen + QStringLiteral("LOD"), QObject::tr("Level of Details")), asTexture);
    f->showWhen(f->addNumber(offscreen + QStringLiteral("BLUR"), QObject::tr("Blur")), asTexture);
    f->endSection();
    f->showWhen(sharp, [methodIs] { return methodIs("RAZOR"); });
    // TV§7.2, §10 "Geometry": the text's own extrusion — its other properties exist only while
    // it is on — and the texture coordinates: planar over the text, or Cubic with a scaling,
    // a translation and a UV rotation per axis.
    Section *geometry = f->beginSection(QObject::tr("Geometry"));
    geometry->setObjectName(QStringLiteral("geometrySection"));
    const QString ex = QStringLiteral("RENDERING*GEOMETRY*EXTRUSION*");
    f->addBool(ex + QStringLiteral("ACTIVE"), QObject::tr("Extrusion"));
    f->addCombo(ex + QStringLiteral("BTYPE"), QObject::tr("Type"));
    f->addNumber(ex + QStringLiteral("DEPTH"), QObject::tr("Depth"));
    f->addNumber(ex + QStringLiteral("BSIZE"), QObject::tr("Size"));
    f->addNumber(ex + QStringLiteral("SHADING_ANGLE"), QObject::tr("Shading Angle"));
    f->addBool(ex + QStringLiteral("BACKFACE"), QObject::tr("Visualise Backface"));
    f->addEnumBool(QStringLiteral("TEXGEN*MODE"), QStringLiteral("CUBIC"), QStringLiteral("OFF"), QObject::tr("Cubic Mode"));
    const auto cubic = [pm] {
        const props::FieldValue v = pm->value(QStringLiteral("TEXGEN*MODE"));
        return v.mixed || v.value.toString() == QLatin1String("CUBIC");
    };
    const QStringList xyz{QStringLiteral("X"), QStringLiteral("Y"), QStringLiteral("Z")};
    f->showWhen(f->addFloats(QStringLiteral("TEXGEN*CUBIC*SCALING"), xyz, QObject::tr("Scaling")), cubic);
    f->showWhen(f->addFloats(QStringLiteral("TEXGEN*CUBIC*TRANSLATION"), xyz, QObject::tr("Translation")), cubic);
    f->showWhen(f->addFloats(QStringLiteral("TEXGEN*CUBIC*ROTATION"), xyz, QObject::tr("UV Rotation")), cubic);
    f->endSection();
    f->showWhen(geometry, [methodIs] { return methodIs("GEOMETRY"); });
}

} // namespace obc::ui
