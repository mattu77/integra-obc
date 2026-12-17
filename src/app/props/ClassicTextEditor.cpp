#include "ClassicTextEditor.h"

#include "Theme.h"
#include "model/PropertyEditors.h"

#include <QHBoxLayout>
#include <QLineEdit>
#include <QToolButton>

namespace obc::ui {

namespace {

// Names of fonts / font faces dropped in this session, by engine uuid: the
// engine's GET answers only the reference, the slot shows the asset's name.
QHash<QString, QString> &droppedFontNames()
{
    static QHash<QString, QString> names;
    return names;
}

void buildTextBox(EditorForm *f)
{
    f->beginSection(QObject::tr("Text Box"));
    f->addBool(QStringLiteral("TBOX*STATE"));
    f->addSegmented(QStringLiteral("TBOX*ANYCHAR"));
    f->addBool(QStringLiteral("TBOX*SCALING"));
    f->addNumberRow(QObject::tr("Size"), {QStringLiteral("TBOX*WIDTH"), QStringLiteral("TBOX*HEIGHT")}, {QStringLiteral("W"), QStringLiteral("H")});
    f->endSection();
}

// "Kerning" (TE§9): the kerning at the text cursor, `PROP*KERNING SET <line>.<column> v`
// (TE§7.1: the gap before the cursor; none at the start of a line, where the field is off).
// The label resets this position; the button resets every position of the text.
void addCursorKerning(EditorForm *f, CommitTextEdit *text)
{
    const QString key = QStringLiteral("PROP*KERNING");
    props::PropertyModel *m = f->model();
    auto *content = new QWidget(f);
    auto *h = new QHBoxLayout(content);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(3);
    NumberField *nf = f->boundNumber(key, content);
    h->addWidget(nf, 1);
    auto *reset = new QToolButton(content);
    reset->setObjectName(QStringLiteral("miniButton"));
    reset->setProperty("role", QStringLiteral("kerningResetAll"));
    reset->setIcon(theme::icon(QStringLiteral("restore")));
    reset->setIconSize(QSize(12, 12));
    reset->setFixedSize(20, 18);
    reset->setFocusPolicy(Qt::NoFocus);
    reset->setToolTip(QObject::tr("Reset the kerning of the whole text"));
    h->addWidget(reset);
    QObject::connect(reset, &QToolButton::clicked, f, [m] {
        QStringList locs, cmds;
        for (const props::Target &t : m->targets()) {
            locs << t.object;
            cmds << t.object + QStringLiteral("*PROP*KERNING RESET");
        }
        m->runBracket(QStringLiteral("Reset Kerning"), locs, cmds);
    });
    QWidget *row = f->addCustomRow(QObject::tr("Kerning"), content, {key});
    row->setToolTip(QObject::tr("Kerning at the text cursor"));
    if (!text)
        return;
    // The cursor of the text box is the position; the field follows it.
    auto follow = [m, text, key] {
        const QString pos = props::classicTextPosition(text->toPlainText(), text->textCursor().position());
        const props::FieldDef *def = m->field(key);
        if (!def || def->argument == pos)
            return;
        m->setFieldArgument(key, pos);
        m->refresh(); // waits for the end of a running gesture (typing)
    };
    QObject::connect(text, &QPlainTextEdit::cursorPositionChanged, f, follow);
}

void buildBasic(EditorForm *f, CommitTextEdit *text)
{
    const auto type = [f] { return f->model()->value(QStringLiteral("TEXT_TYPE")).value.toString(); };
    f->beginSection(QObject::tr("Effects"));
    f->addBool(QStringLiteral("USEUNDER_LINE"));
    f->endSection();
    f->beginSection(QObject::tr("Spacing"));
    addCursorKerning(f, text);
    f->addNumber(QStringLiteral("KERNING"));
    f->addBool(QStringLiteral("USEFIXED"));
    f->addNumber(QStringLiteral("WORD_SPACING"));
    f->addNumber(QStringLiteral("LINE_SPACING"));
    f->endSection();
    f->beginSection(QObject::tr("Underline Options"));
    f->addEnumBool(QStringLiteral("UNDERLINE_TYPE"), QStringLiteral("INCLUDE_SPACE"), QStringLiteral("EXCLUDE_SPACE"));
    f->addNumber(QStringLiteral("UNDERLINE"));
    f->addNumber(QStringLiteral("UNDERLINE_SIZE"));
    f->endSection();
    f->beginSection(QObject::tr("Coloring Options"));
    f->addBool(QStringLiteral("MATERIAL*COLOR_ENABLE"));
    f->addBool(QStringLiteral("MATERIAL*ENLIGHTED"));
    // With the colour off the renderer answers white (TE§4.1): the well is for the enabled colour.
    QWidget *color = f->addColor(QStringLiteral("MATERIAL*COLOR"));
    f->enableWhen(color, [f] { return f->model()->value(QStringLiteral("MATERIAL*COLOR_ENABLE")).value.toBool(); });
    f->endSection();
    f->beginSection(QObject::tr("Rendering Options"));
    f->addSegmented(QStringLiteral("TEXT_TYPE"));
    // TE§9 enable rules: Detail for Geometry, Sharpen and Anisotropic for Texture.
    f->enableWhen(f->addCombo(QStringLiteral("DETAIL")), [type] { return type() == QLatin1String("NONE"); });
    f->enableWhen(f->addNumber(QStringLiteral("SHARPEN")), [type] { return type() == QLatin1String("T"); });
    f->enableWhen(f->addCombo(QStringLiteral("ANISOTROPY")), [type] { return type() == QLatin1String("T"); });
    f->endSection();
}

void buildOrientation(EditorForm *f)
{
    f->beginSection(QObject::tr("Alignment"));
    f->addCombo(QStringLiteral("ORIENTATION"), QObject::tr("Horizontal"));
    QWidget *ch = f->addLine(QStringLiteral("CHAR"));
    if (auto *le = ch->findChild<QLineEdit *>()) {
        le->setMaxLength(1); // one character (TE§8)
        le->setFixedWidth(40);
        if (auto *h = qobject_cast<QHBoxLayout *>(ch->layout()))
            h->addStretch(1); // the short field stays beside its label
    }
    f->enableWhen(ch, [f] { return f->model()->value(QStringLiteral("ORIENTATION")).value.toString() == QLatin1String("CHAR"); });
    f->addCombo(QStringLiteral("VERTICAL_ORIENTATION"), QObject::tr("Vertical"));
    f->endSection();
    buildTextBox(f);
}

void buildShadow(EditorForm *f)
{
    const QString sh = QStringLiteral("DROP_SHADOW*");
    const auto texture = [f, sh] { return f->model()->value(sh + QStringLiteral("TEXT_TYPE")).value.toString() == QLatin1String("T"); };
    f->addBool(QStringLiteral("DROP_SHADOW"));
    addFontSlot(f, sh + QStringLiteral("FONT"), AssetSlot::Accept::ClassicFont, QObject::tr("Font"));
    f->addNumber(sh + QStringLiteral("DIRECTION"), {}, QStringLiteral("°"));
    f->addNumber(sh + QStringLiteral("DISTANCE"));
    f->addNumber(sh + QStringLiteral("Z_OFFSET"));
    f->addNumber(sh + QStringLiteral("MATERIAL*ALPHA"), {}, QStringLiteral("%"));
    // The colour's alpha is the Alpha row's value (TE§2.1): the dialog keeps it.
    f->addSwitchColor(sh + QStringLiteral("MATERIAL*COLOR_ENABLE"), sh + QStringLiteral("MATERIAL*COLOR"), {}, false);
    f->addBool(sh + QStringLiteral("MATERIAL*ENLIGHTED"));
    f->addSegmented(sh + QStringLiteral("TEXT_TYPE"));
    f->enableWhen(f->addNumber(sh + QStringLiteral("SHARPEN")), texture);
    f->enableWhen(f->addCombo(sh + QStringLiteral("ANISOTROPY")), texture);
}

} // namespace

AssetSlot *addFontSlot(EditorForm *f, const QString &key, AssetSlot::Accept accept, const QString &label)
{
    auto *slot = new AssetSlot(accept, f);
    bindFontSlot(f, slot, key);
    f->addWidgetRow(label, slot);
    return slot;
}

void bindFontSlot(EditorForm *f, AssetSlot *slot, const QString &key)
{
    props::PropertyModel *pm = f->model();
    auto show = [slot](const props::AssetRef &a) {
        QString name = a.name;
        if ((name.isEmpty() || name.startsWith(u'#')) && !a.uuid.isEmpty())
            name = droppedFontNames().value(a.uuid, name);
        if (name.isEmpty())
            name = a.object;
        slot->setContent(name, QString());
        slot->setThumbnailKey(a.uuid);
        slot->setAssetUuid(a.uuid);
    };
    // The field is a FontSlot: commit sends `[#c*GEOM*EDITOR*SELECT ALL]` (the
    // FieldDef pre-command, V4) + `<loc> SET <uuid>` inside a REMEMBER bracket.
    QObject::connect(slot, &AssetSlot::assetDropped, slot, [pm, key, show](const QString &uuid, const QString &name) {
        droppedFontNames().insert(uuid, name);
        props::AssetRef a;
        a.uuid = uuid;
        a.name = name;
        pm->commit(key, QVariant::fromValue(a));
        show(a);
    });
    auto refresh = [pm, key, slot, show] {
        const props::FieldValue v = pm->value(key);
        if (v.mixed)
            slot->setMixed();
        else
            show(v.value.value<props::AssetRef>());
    };
    QObject::connect(pm, &props::PropertyModel::refreshed, slot, refresh);
    refresh();
}

void buildClassicTextEditor(EditorForm *f, bool effects)
{
    f->setLiveTyping(true); // the view follows each keystroke, as the text itself
    QWidget *textRow = f->addTextEdit(QStringLiteral("TEXT"), QObject::tr("Text"), 80);
    if (!effects) {
        f->addCombo(QStringLiteral("ORIENTATION"), QObject::tr("Horizontal"));
        f->addCombo(QStringLiteral("VERTICAL_ORIENTATION"), QObject::tr("Vertical"));
        addFontSlot(f, QStringLiteral("FONT"), AssetSlot::Accept::ClassicFont);
        f->beginSection(QObject::tr("Spacing"));
        f->addNumber(QStringLiteral("KERNING"));
        f->addNumber(QStringLiteral("WORD_SPACING"));
        f->addNumber(QStringLiteral("LINE_SPACING"));
        f->endSection();
        buildTextBox(f);
        return;
    }
    addFontSlot(f, QStringLiteral("FONT"), AssetSlot::Accept::ClassicFont, QObject::tr("Font"));
    // TE§9 lists six tabs. Characters (the font's character table) and Clock are not here:
    // the renderer has no character table commands and no clock yet (TE§10), and a tab
    // without function is not shown.
    f->beginTabs({QObject::tr("Basic"), QObject::tr("Orientation"), QObject::tr("Shadow"), QObject::tr("Special")});
    f->beginTab(int(ClassicTextTab::Basic));
    buildBasic(f, textRow->findChild<CommitTextEdit *>());
    f->endTab();
    f->beginTab(int(ClassicTextTab::Orientation));
    buildOrientation(f);
    f->endTab();
    f->beginTab(int(ClassicTextTab::Shadow));
    buildShadow(f);
    f->endTab();
    f->beginTab(int(ClassicTextTab::Special));
    // Complex Script is stored only (the renderer does not shape by it yet): not shown.
    f->addCombo(QStringLiteral("TEXT_DIRECTION"));
    f->endTab();
}

} // namespace obc::ui
