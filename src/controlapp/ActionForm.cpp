#include "ActionForm.h"
#include "help/HelpMenu.h"

#include "TlTemplate.h"

#include "ActionCanvas.h"
#include "ActionCommands.h"
#include "ControlExecutor.h"
#include "ControlLayout.h"
#include "ContainerPick.h"
#include "ScenePathEdit.h"
#include "DragValue.h"
#include "LivePreview.h"
#include "TemplateFieldsForm.h"
#include "Theme.h"
#include "TileFields.h"

#include "gh/GhRecords.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFontDatabase>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QHash>
#include <QJsonArray>
#include <QMenu>
#include <QPointer>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QStackedWidget>
#include <QToolButton>
#include <QVBoxLayout>

namespace obc::control {

namespace {
enum Page { CommandPage, ScenePage, DirectorPage, GroupPage, ContainerPage, CameraPage, TemplatePage, SceneOutPage, CleanupPage, TlInitPage, UnknownPage };

const QString kWholeStage = QStringLiteral("(the whole stage)");
const char *const kAxes[3] = {"position", "rotation", "scaling"};
const char *const kUseKeys[3] = {"usePosition", "useRotation", "useScaling"};

QComboBox *opCombo()
{
    auto *c = new QComboBox;
    for (const QString &op : templateOps())
        c->addItem(op.isEmpty() ? QStringLiteral("(nothing)") : op, op);
    return c;
}

// A director combo box: "(the whole stage)", then the directors of `list` (tooltip: handle,
// stops and tags); `current` selected, or typed when it is not in the list.
void fillDirectorCombo(QComboBox *combo, const DirectorList &list, const QString &current)
{
    combo->clear();
    combo->addItem(kWholeStage, QString());
    for (const DirectorInfo &d : list.directors) {
        combo->addItem(theme::icon(QStringLiteral("stage")), d.name, d.name);
        combo->setItemData(combo->count() - 1,
                           QStringLiteral("%1 (%2)%3").arg(d.name, d.handle,
                                                           d.stops.isEmpty() && d.tags.isEmpty() ? QString()
                                                               : QStringLiteral("\nstops: %1\ntags: %2").arg(d.stops.join(QStringLiteral(", ")), d.tags.join(QStringLiteral(", ")))),
                           Qt::ToolTipRole);
    }
    const int i = current.isEmpty() ? 0 : combo->findData(current);
    if (i >= 0)
        combo->setCurrentIndex(i);
    else
        combo->setEditText(current);
    if (current.isEmpty())
        combo->setEditText(QString()); // the placeholder says "(the whole stage)"
}

// The text of a director combo box as stored: empty for the whole stage.
QString directorText(const QComboBox *combo)
{
    const QString dir = combo->currentText().trimmed();
    return dir == kWholeStage ? QString() : dir;
}

QLabel *statusLabel()
{
    auto *l = new QLabel;
    l->setWordWrap(true);
    l->setStyleSheet(QStringLiteral("color: #9a9ea3;"));
    l->hide();
    return l;
}

// The last director list read per scene / layer, for every form of the session.
QHash<QString, DirectorList> &directorCache()
{
    static QHash<QString, DirectorList> cache;
    return cache;
}

QString childText(const Action &c)
{
    return QStringLiteral("%1  (%2)").arg(c.name, typeTitle(c.kind()));
}

QComboBox *layerCombo()
{
    auto *c = new QComboBox;
    c->addItem(QStringLiteral("Front"), QStringLiteral("FRONT_LAYER"));
    c->addItem(QStringLiteral("Main"), QStringLiteral("MAIN_LAYER"));
    c->addItem(QStringLiteral("Back"), QStringLiteral("BACK_LAYER"));
    return c;
}

void setComboData(QComboBox *c, const QString &value)
{
    const int i = c->findData(value);
    c->setCurrentIndex(i >= 0 ? i : 0);
}

// The tile shows all the type's value fields (on) or none.
void setTileAll(Action &a, bool on)
{
    QStringList ids;
    if (on) {
        if (a.kind() == ActionType::Transformation)
            ids = {QStringLiteral("position"), QStringLiteral("rotation"), QStringLiteral("scaling")};
        else
            for (const TemplateField &f : valueFields(a))
                ids << f.id;
    }
    a.data.insert(QStringLiteral("tileFields"), QJsonArray::fromStringList(ids));
}

QCheckBox *tileCheck()
{
    auto *b = new QCheckBox(QStringLiteral("Show the value on the tile"));
    b->setToolTip(QStringLiteral("The tile shows an editor for the value; it can be changed there, On Air too"));
    return b;
}

QToolButton *toolButton(const QString &icon, const QString &tip)
{
    auto *b = new QToolButton;
    b->setIcon(theme::icon(icon));
    b->setToolTip(tip);
    b->setAutoRaise(true);
    return b;
}
} // namespace

ActionForm::ActionForm(bool nested, QWidget *parent)
    : QWidget(parent)
    , m_nested(nested)
{
    build();
    clear();
    enableDragValues(this); // like the editor's fields: drag to change a number
}

void ActionForm::build()
{
    auto *top = new QVBoxLayout(this);
    top->setContentsMargins(0, 0, 0, 0);
    m_placeholder = new QLabel(QStringLiteral("Select an action to edit it."));
    m_placeholder->setAlignment(Qt::AlignCenter);
    m_placeholder->setStyleSheet(QStringLiteral("color: #9a9ea3; padding: 20px;"));
    top->addWidget(m_placeholder);
    m_body = new QWidget;
    top->addWidget(m_body, 1);
    auto *outer = new QVBoxLayout(m_body);
    outer->setContentsMargins(m_nested ? 0 : 6, 6, m_nested ? 0 : 6, 6);
    m_common = new QFormLayout;
    m_common->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    if (!m_nested) {
        // Notes C3b: a linked copy.
        m_linkRow = new QWidget;
        m_linkRow->setObjectName(QStringLiteral("linkRow"));
        auto *lh = new QHBoxLayout(m_linkRow);
        lh->setContentsMargins(0, 0, 0, 0);
        auto *icon = new QLabel;
        icon->setPixmap(theme::icon(QStringLiteral("chain")).pixmap(16, 16));
        m_linkLabel = new QLabel;
        m_linkLabel->setToolTip(QStringLiteral("Name, type, data, delay, channel, colour and tooltip are shared with the linked "
                                               "copies; layout, shortcut, title size and tile fields are this block's own"));
        m_unlink = new QPushButton(QStringLiteral("Unlink"));
        m_unlink->setObjectName(QStringLiteral("unlinkButton"));
        m_unlink->setToolTip(QStringLiteral("Make this block independent of the other copies"));
        connect(m_unlink, &QPushButton::clicked, this, [this] {
            if (m_has)
                emit unlinkRequested(m_action.id);
        });
        lh->addWidget(icon);
        lh->addWidget(m_linkLabel, 1);
        lh->addWidget(m_unlink);
        outer->addWidget(m_linkRow);
        m_linkRow->hide();
    }
    m_name = new QLineEdit;
    m_common->addRow(QStringLiteral("Name"), m_name);
    m_type = new QComboBox;
    for (ActionType t : actionTypes())
        m_type->addItem(theme::icon(actionIconName(t)), typeTitle(t), typeWord(t));
    m_common->addRow(QStringLiteral("Type"), m_type);
    m_colour = new QPushButton;
    m_colour->setFixedWidth(60);
    m_delay = new QSpinBox;
    m_delay->setRange(0, 3600000);
    m_delay->setSingleStep(100);
    m_delay->setSuffix(QStringLiteral(" ms"));
    m_delay->setToolTip(QStringLiteral("Wait this long before sending Execute (in a group: after the previous child's start)"));
    m_common->addRow(QStringLiteral("Delay"), m_delay);
    m_channel = new QComboBox;
    m_channel->setToolTip(QStringLiteral("The channel the action's commands go to (Preview always goes to the Preview channel)"));
    m_common->addRow(QStringLiteral("Channel"), m_channel);
    if (!m_nested) {
        m_common->addRow(QStringLiteral("Colour"), m_colour);
        m_titleSize = new QComboBox;
        m_titleSize->addItem(QStringLiteral("Normal"), QString());
        m_titleSize->addItem(QStringLiteral("Large"), QStringLiteral("large"));
        m_titleSize->addItem(QStringLiteral("Extra large"), QStringLiteral("xlarge"));
        m_titleSize->setToolTip(QStringLiteral("How big the tile shows the action's name"));
        m_common->addRow(QStringLiteral("Title"), m_titleSize);
        auto *row = new QWidget;
        auto *h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        m_shortcut = new QKeySequenceEdit;
        m_shortcut->setMaximumSequenceLength(1);
        m_shortcut->setClearButtonEnabled(true);
        h->addWidget(m_shortcut);
        m_common->addRow(QStringLiteral("Shortcut"), row);
        m_shortcutRow = row;
        m_tooltip = new QLineEdit;
        m_common->addRow(QStringLiteral("Tooltip"), m_tooltip);
        // CT§6 canvas: the block's size in grid cells (Builder mode).
        auto *sizeRow = new QWidget;
        auto *sh = new QHBoxLayout(sizeRow);
        sh->setContentsMargins(0, 0, 0, 0);
        m_cols = new QSpinBox;
        m_rows = new QSpinBox;
        m_cols->setRange(1, 64);
        m_rows->setRange(1, 64);
        setCountSuffix(m_cols, QStringLiteral(" column"), QStringLiteral(" columns"));
        setCountSuffix(m_rows, QStringLiteral(" row"), QStringLiteral(" rows"));
        m_cols->setToolTip(QStringLiteral("The block's width in grid cells"));
        m_rows->setToolTip(QStringLiteral("The block's height in grid cells (a group holds its actions below its own row)"));
        sh->addWidget(m_cols);
        sh->addWidget(new QLabel(QStringLiteral("×")));
        sh->addWidget(m_rows);
        sh->addStretch();
        m_common->addRow(QStringLiteral("Size"), sizeRow);
    } else {
        m_colour->setParent(this);
        m_colour->hide();
    }
    outer->addLayout(m_common);
    // Live edits (notes C2.1): value types only.
    {
        m_liveRow = new QWidget;
        auto *v = new QVBoxLayout(m_liveRow);
        v->setContentsMargins(0, 4, 0, 4);
        auto *h = new QHBoxLayout;
        m_liveCheck = new QCheckBox(QStringLiteral("Show edits on the renderer"));
        m_liveCheck->setToolTip(QStringLiteral("Changes made here are sent at once to the Preview renderer (Program when there is no "
                                               "Preview channel), so the scene on the layer shows them"));
        m_liveCheck->setChecked(true);
        h->addWidget(m_liveCheck);
        h->addStretch();
        m_resetDefaults = new QPushButton(theme::icon(QStringLiteral("undo")), QStringLiteral("Reset to scene values"));
        m_resetDefaults->setToolTip(QStringLiteral("Set the values back to what the scene had before this action changed it, and show them"));
        h->addWidget(m_resetDefaults);
        v->addLayout(h);
        m_liveStatus = statusLabel();
        v->addWidget(m_liveStatus);
        outer->addWidget(m_liveRow);
        connect(m_liveCheck, &QCheckBox::toggled, this, [this](bool on) {
            if (m_loading)
                return;
            m_liveOn = on;
            emit liveToggled(on);
        });
        connect(m_resetDefaults, &QPushButton::clicked, this, &ActionForm::resetToSceneValues);
    }

    m_pages = new QStackedWidget;
    // Command
    {
        auto *w = new QWidget;
        auto *v = new QVBoxLayout(w);
        v->setContentsMargins(0, 0, 0, 0);
        v->addWidget(new QLabel(QStringLiteral("Commands (one per line; an ERROR reply stops the list)")));
        m_commands = new QPlainTextEdit;
        m_commands->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        m_commands->setPlaceholderText(QStringLiteral("RENDERER*MAIN_LAYER*STAGE*DIRECTOR*Default START"));
        m_commands->setLineWrapMode(QPlainTextEdit::NoWrap);
        v->addWidget(m_commands);
        m_pages->addWidget(w);
    }
    // Scene Loader
    {
        auto *w = new QWidget;
        auto *f = new QFormLayout(w);
        f->setContentsMargins(0, 0, 0, 0);
        m_scene = new ScenePathEdit;
        m_scene->setPlaceholderText(QStringLiteral("folder/scene"));
        m_scene->lineEdit()->setToolTip(QStringLiteral("The scene's path in the asset database (SCENE*folder/name), or its <uuid>; … chooses it from the database"));
        f->addRow(QStringLiteral("Scene"), m_scene);
        m_sceneLayer = layerCombo();
        f->addRow(QStringLiteral("Layer"), m_sceneLayer);
        m_mode = new QComboBox;
        m_mode->addItem(QStringLiteral("Take (load and start)"), QStringLiteral("take"));
        m_mode->addItem(QStringLiteral("Load (show the first frame)"), QStringLiteral("load"));
        f->addRow(QStringLiteral("Mode"), m_mode);
        m_reset = new QCheckBox(QStringLiteral("Reset the stage before starting"));
        f->addRow(QString(), m_reset);
        m_pages->addWidget(w);
    }
    // Director
    {
        auto *w = new QWidget;
        auto *f = new QFormLayout(w);
        f->setContentsMargins(0, 0, 0, 0);
        m_dirLayer = layerCombo();
        f->addRow(QStringLiteral("Layer"), m_dirLayer);
        auto *sceneRow = new QWidget;
        auto *sh = new QHBoxLayout(sceneRow);
        sh->setContentsMargins(0, 0, 0, 0);
        sh->setSpacing(2);
        m_dirScene = new ScenePathEdit;
        m_dirScene->setPlaceholderText(QStringLiteral("(the scene on the layer)"));
        m_dirScene->lineEdit()->setToolTip(QStringLiteral("Where the director names are read from (not sent on Execute): a scene, "
                                                          "loaded into the renderer's memory without putting it on a layer, or, "
                                                          "when empty, the scene on the layer"));
        sh->addWidget(m_dirScene, 1);
        m_refresh = new QPushButton(theme::icon(QStringLiteral("refresh")), QStringLiteral("Refresh"));
        m_refresh->setToolTip(QStringLiteral("Read the directors and their stops from the Preview renderer (else Program)"));
        sh->addWidget(m_refresh);
        f->addRow(QStringLiteral("Scene"), sceneRow);
        m_dirStatus = new QLabel;
        m_dirStatus->setWordWrap(true);
        m_dirStatus->setStyleSheet(QStringLiteral("color: #9a9ea3;"));
        m_dirStatus->hide();
        f->addRow(QString(), m_dirStatus);
        m_director = new QComboBox;
        m_director->setEditable(true);
        m_director->setInsertPolicy(QComboBox::NoInsert);
        m_director->lineEdit()->setPlaceholderText(kWholeStage);
        m_director->setToolTip(QStringLiteral("A director of the scene (Refresh lists them), typed, or the whole stage"));
        f->addRow(QStringLiteral("Director"), m_director);
        m_op = new QComboBox;
        for (const QString &op : directorOps())
            m_op->addItem(op, op);
        f->addRow(QStringLiteral("Operation"), m_op);
        m_gotoRow = new QWidget;
        auto *h = new QHBoxLayout(m_gotoRow);
        h->setContentsMargins(0, 0, 0, 0);
        m_from = new QComboBox;
        m_from->setEditable(true);
        m_from->setInsertPolicy(QComboBox::NoInsert);
        m_from->lineEdit()->setPlaceholderText(QStringLiteral("from stop"));
        m_to = new QComboBox;
        m_to->setEditable(true);
        m_to->setInsertPolicy(QComboBox::NoInsert);
        m_to->lineEdit()->setPlaceholderText(QStringLiteral("to stop"));
        for (QComboBox *c : {m_from, m_to}) {
            c->setToolTip(QStringLiteral("A stop or tag of the director (Refresh lists them), or typed"));
            c->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        }
        h->addWidget(m_from);
        h->addWidget(m_to);
        m_gotoLabel = new QLabel(QStringLiteral("Go to"));
        f->addRow(m_gotoLabel, m_gotoRow);
        m_time = new QDoubleSpinBox;
        m_time->setRange(-100000, 100000);
        m_time->setDecimals(3);
        m_time->setSuffix(QStringLiteral(" s"));
        m_showRow = m_time;
        m_showLabel = new QLabel(QStringLiteral("Time"));
        f->addRow(m_showLabel, m_time);
        m_pages->addWidget(w);
    }
    // Group
    {
        auto *w = new QWidget;
        auto *v = new QVBoxLayout(w);
        v->setContentsMargins(0, 0, 0, 0);
        auto *title = new QLabel(QStringLiteral("Actions of the group (run in order, each delay after the previous start)"));
        title->setWordWrap(true);
        v->addWidget(title);
        auto *bar = new QHBoxLayout;
        m_addChild = new QPushButton(theme::icon(QStringLiteral("plus")), QStringLiteral("Add"));
        m_addChild->setToolTip(QStringLiteral("Add a new action of a type to the group"));
        auto *menu = new QMenu(m_addChild);
        for (ActionType t : actionTypes())
            menu->addAction(theme::icon(actionIconName(t)), typeTitle(t), this, [this, t] { addChild(t); });
        m_addChild->setMenu(menu);
        m_addExisting = new QPushButton(QStringLiteral("Add existing…"));
        m_addExisting->setToolTip(QStringLiteral("Move (or copy) actions of the project into the group"));
        bar->addWidget(m_addChild);
        bar->addWidget(m_addExisting);
        bar->addStretch();
        m_upChild = toolButton(QStringLiteral("arrow-down"), QStringLiteral("Move up"));
        m_upChild->setIcon(QIcon(theme::icon(QStringLiteral("arrow-down")).pixmap(16).transformed(QTransform().rotate(180))));
        m_downChild = toolButton(QStringLiteral("arrow-down"), QStringLiteral("Move down"));
        m_removeChild = toolButton(QStringLiteral("trash"), QStringLiteral("Remove the action from the group (deletes it, after asking; \"Move out of group\" on the canvas keeps it)"));
        for (QToolButton *b : {m_upChild, m_downChild, m_removeChild}) {
            b->setAutoRaise(false);
            bar->addWidget(b);
        }
        v->addLayout(bar);
        m_children = new QListWidget;
        m_children->setMaximumHeight(160);
        m_children->setDragDropMode(QAbstractItemView::InternalMove);
        m_children->setDefaultDropAction(Qt::MoveAction);
        m_children->setToolTip(QStringLiteral("Drag to reorder"));
        v->addWidget(m_children);
        connect(m_addExisting, &QPushButton::clicked, this, &ActionForm::addExisting);
        connect(m_children->model(), &QAbstractItemModel::rowsMoved, this, [this] {
            if (!m_loading)
                QMetaObject::invokeMethod(this, &ActionForm::syncChildOrder, Qt::QueuedConnection);
        });
        auto *box = new QGroupBox(QStringLiteral("Child"));
        auto *bv = new QVBoxLayout(box);
        bv->setContentsMargins(6, 6, 6, 6);
        m_childBox = box;
        v->addWidget(box, 1);
        connect(m_upChild, &QToolButton::clicked, this, [this] { moveChild(-1); });
        connect(m_downChild, &QToolButton::clicked, this, [this] { moveChild(1); });
        connect(m_removeChild, &QToolButton::clicked, this, &ActionForm::removeChild);
        connect(m_children, &QListWidget::currentRowChanged, this, [this](int row) {
            if (row < 0 || row >= m_action.children.size()) {
                m_childBox->setVisible(false);
                return;
            }
            if (!m_childForm) {
                m_childForm = new ActionForm(true, m_childBox);
                m_childBox->layout()->addWidget(m_childForm);
                connect(m_childForm, &ActionForm::liveToggled, this, &ActionForm::liveToggled);
                connect(m_childForm, &ActionForm::edited, this, [this] {
                    const int r = m_children->currentRow();
                    if (r < 0 || r >= m_action.children.size())
                        return;
                    m_action.children[r] = m_childForm->action();
                    if (QListWidgetItem *it = m_children->item(r))
                        it->setText(childText(m_action.children[r]));
                    emit edited();
                });
            }
            m_childForm->setLiveEnabled(m_liveOn);
            m_childForm->setChannels(m_channels);
            m_childForm->setOnAir(m_onAir);
            m_childForm->setContext(m_db, m_pool);
            m_childForm->setProjectScenes(m_projectScenes);
            m_childForm->setPickExisting(m_pickExisting);
            m_childForm->setTopLevelId(m_topLevelId.isEmpty() ? m_action.id : m_topLevelId);
            m_childForm->setAction(m_action.children[row]);
            m_childBox->setVisible(true);
            updateVisibility();
        });
        m_pages->addWidget(w);
    }
    // Container types (CT§4: Visibility, Transformation, Text, Image, Alpha, Omo)
    {
        auto *w = new QWidget;
        auto *f = new QFormLayout(w);
        m_cForm = f;
        f->setContentsMargins(0, 0, 0, 0);
        f->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        m_cLayer = layerCombo();
        f->addRow(QStringLiteral("Layer"), m_cLayer);
        m_cScene = new ScenePathEdit;
        m_cScene->setPlaceholderText(QStringLiteral("(the scene on the layer)"));
        m_cScene->lineEdit()->setToolTip(QStringLiteral("Where Pick… reads the tree from (not sent on Execute): a scene, loaded "
                                                        "into the renderer's memory without putting it on a layer, or, when "
                                                        "empty, the scene on the layer"));
        f->addRow(QStringLiteral("Scene"), m_cScene);
        m_container = new ContainerPathEdit;
        m_container->setPlaceholderText(QStringLiteral("$Group$Title"));
        f->addRow(QStringLiteral("Container"), m_container);
        m_pickStatus = statusLabel();
        f->addRow(QString(), m_pickStatus);
        m_visMode = new QComboBox;
        m_visMode->addItem(QStringLiteral("On"), QStringLiteral("on"));
        m_visMode->addItem(QStringLiteral("Off"), QStringLiteral("off"));
        m_visMode->addItem(QStringLiteral("Toggle"), QStringLiteral("toggle"));
        m_visMode->addItem(QStringLiteral("On / Off (Execute on, Continue off)"), QStringLiteral("dual"));
        f->addRow(QStringLiteral("Mode"), m_visMode);
        const char *const titles[3] = {"Position", "Rotation", "Scaling"};
        for (int i = 0; i < 3; ++i) {
            auto *row = new QWidget;
            auto *h = new QHBoxLayout(row);
            h->setContentsMargins(0, 0, 0, 0);
            m_use[i] = new QCheckBox;
            m_use[i]->setToolTip(QStringLiteral("Send the %1").arg(QString::fromLatin1(titles[i]).toLower()));
            h->addWidget(m_use[i]);
            for (int k = 0; k < 3; ++k) {
                auto *sp = new QDoubleSpinBox;
                sp->setRange(-1e7, 1e7);
                sp->setDecimals(3);
                sp->setPrefix(QString(QChar(u'X' + k)) + QStringLiteral(" "));
                sp->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
                m_vec[i][k] = sp;
                h->addWidget(sp);
            }
            m_vecRow[i] = row;
            f->addRow(QString::fromLatin1(titles[i]), row);
        }
        m_text = new QPlainTextEdit;
        m_text->setTabChangesFocus(true);
        m_text->setFixedHeight(m_text->fontMetrics().lineSpacing() * 4 + 12);
        m_text->setToolTip(QStringLiteral("Sent verbatim; whether the container has a Modern or a Legacy text is asked from the renderer first"));
        f->addRow(QStringLiteral("Text"), m_text);
        m_image = new ScenePathEdit;
        m_image->setAssetType(gh::ObjectType::Image);
        m_image->setPlaceholderText(QStringLiteral("folder/image"));
        m_image->lineEdit()->setToolTip(QStringLiteral("The image's path in the asset database (IMAGE*folder/name), or its <uuid>; … chooses it from the database"));
        f->addRow(QStringLiteral("Image"), m_image);
        m_alpha = new QDoubleSpinBox;
        m_alpha->setRange(0, 100);
        m_alpha->setDecimals(1);
        m_alpha->setToolTip(QStringLiteral("The container's Alpha function value (the container needs one)"));
        f->addRow(QStringLiteral("Alpha"), m_alpha);
        m_omo = new QSpinBox;
        m_omo->setRange(0, 99999);
        m_omo->setToolTip(QStringLiteral("Omo's visible container (0 = the first child)"));
        f->addRow(QStringLiteral("Visible container"), m_omo);
        m_cTile = tileCheck();
        f->addRow(QString(), m_cTile);
        m_pages->addWidget(w);
    }
    // Camera
    {
        auto *w = new QWidget;
        auto *f = new QFormLayout(w);
        f->setContentsMargins(0, 0, 0, 0);
        m_camLayer = layerCombo();
        f->addRow(QStringLiteral("Layer"), m_camLayer);
        m_camera = new QSpinBox;
        m_camera->setRange(1, 16);
        m_camera->setToolTip(QStringLiteral("The camera the scene on the layer shows"));
        f->addRow(QStringLiteral("Camera"), m_camera);
        m_camTile = tileCheck();
        f->addRow(QString(), m_camTile);
        m_pages->addWidget(w);
    }
    // Template (CT§5)
    {
        auto *w = new QWidget;
        auto *v = new QVBoxLayout(w);
        v->setContentsMargins(0, 0, 0, 0);
        auto *f = new QFormLayout;
        f->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        m_tScene = new ScenePathEdit;
        m_tScene->setPlaceholderText(QStringLiteral("folder/template"));
        m_tScene->lineEdit()->setToolTip(QStringLiteral("The template scene (with a ControlObject); … chooses it from the database"));
        f->addRow(QStringLiteral("Scene"), m_tScene);
        m_tLayer = layerCombo();
        f->addRow(QStringLiteral("Layer"), m_tLayer);
        m_coPath = new ContainerPathEdit;
        m_coPath->setPlaceholderText(QStringLiteral("(the first container with a ControlObject)"));
        m_coPath->lineEdit()->setToolTip(QStringLiteral("The container that holds the ControlObject; empty: Read fields finds the first one"));
        f->addRow(QStringLiteral("ControlObject"), m_coPath);
        m_loadScene = new QCheckBox(QStringLiteral("Load the scene on Execute"));
        m_loadScene->setToolTip(QStringLiteral("Execute puts the scene on the layer before filling the fields"));
        f->addRow(QString(), m_loadScene);
        // The same picker as the Director action's: a list read by Refresh, or a typed name.
        auto *dirRow = new QWidget;
        auto *dh = new QHBoxLayout(dirRow);
        dh->setContentsMargins(0, 0, 0, 0);
        dh->setSpacing(2);
        m_tDirector = new QComboBox;
        m_tDirector->setEditable(true);
        m_tDirector->setInsertPolicy(QComboBox::NoInsert);
        m_tDirector->lineEdit()->setPlaceholderText(kWholeStage);
        m_tDirector->setToolTip(QStringLiteral("The director the operations below run on (Refresh lists the template's), typed, "
                                               "or the whole stage"));
        m_tDirector->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        dh->addWidget(m_tDirector, 1);
        m_tRefresh = new QPushButton(theme::icon(QStringLiteral("refresh")), QStringLiteral("Refresh"));
        m_tRefresh->setObjectName(QStringLiteral("templateDirectorsRefresh"));
        m_tRefresh->setToolTip(QStringLiteral("Read the template scene's directors from the Preview renderer (else Program)"));
        dh->addWidget(m_tRefresh);
        f->addRow(QStringLiteral("Director"), dirRow);
        m_execOp = opCombo();
        f->addRow(QStringLiteral("On Execute"), m_execOp);
        m_contOp = opCombo();
        f->addRow(QStringLiteral("On Continue"), m_contOp);
        v->addLayout(f);
        auto *bar = new QHBoxLayout;
        m_readFields = new QPushButton(theme::icon(QStringLiteral("refresh")), QStringLiteral("Read fields"));
        m_readFields->setToolTip(QStringLiteral("Read the template's fields and their values from the Preview renderer (else Program); "
                                                "the scene is loaded into memory only, no layer is touched"));
        bar->addWidget(m_readFields);
        bar->addStretch();
        v->addLayout(bar);
        m_tStatus = statusLabel();
        v->addWidget(m_tStatus);
        // CT§12.1: a Transition Logic template's layer, state, master and problems.
        m_tlInfo = new QLabel;
        m_tlInfo->setObjectName(QStringLiteral("tlInfo"));
        m_tlInfo->setTextFormat(Qt::RichText);
        m_tlInfo->setWordWrap(true);
        m_tlInfo->hide();
        help::setHelpId(m_tlInfo, help::id::ControlTlTemplates);
        v->addWidget(m_tlInfo);
        m_tForm = f;
        auto *box = new QGroupBox(QStringLiteral("Fields"));
        auto *bv = new QVBoxLayout(box);
        bv->setContentsMargins(6, 6, 6, 6);
        m_fields = new TemplateFieldsForm;
        bv->addWidget(m_fields);
        v->addWidget(box);
        v->addStretch();
        m_pages->addWidget(w);
        connect(m_readFields, &QPushButton::clicked, this, &ActionForm::readFields);
        connect(m_fields, &TemplateFieldsForm::valueEdited, this, &ActionForm::onFieldValue);
        connect(m_fields, &TemplateFieldsForm::labelEdited, this, &ActionForm::onFieldLabel);
        connect(m_fields, &TemplateFieldsForm::tileShownChanged, this, [this](const QString &id, bool on) {
            if (m_loading || !m_has || m_action.kind() != ActionType::Template)
                return;
            setShowOnTile(m_action, id, on);
            emit edited();
        });
    }
    // Scene Out (notes C2.1)
    {
        auto *w = new QWidget;
        auto *f = new QFormLayout(w);
        f->setContentsMargins(0, 0, 0, 0);
        m_outLayer = layerCombo();
        f->addRow(QStringLiteral("Layer"), m_outLayer);
        m_allLayers = new QCheckBox(QStringLiteral("All layers (front, main and back)"));
        f->addRow(QString(), m_allLayers);
        auto *info = new QLabel(QStringLiteral("Execute takes the scene off the layer (RENDERER*<layer> SET_OBJECT with the empty object). "
                                               "The scene stays in the renderer's memory."));
        info->setWordWrap(true);
        info->setStyleSheet(QStringLiteral("color: #9a9ea3;"));
        f->addRow(info);
        m_pages->addWidget(w);
        connect(m_outLayer, &QComboBox::currentIndexChanged, this, [this] { commit(); });
        connect(m_allLayers, &QCheckBox::toggled, this, [this] { commit(); });
    }
    // Cleanup Renderer (notes C2.1)
    {
        auto *w = new QWidget;
        auto *v = new QVBoxLayout(w);
        v->setContentsMargins(0, 0, 0, 0);
        auto *warn = new QLabel(QStringLiteral("<b>Warning:</b> Execute empties the front, main and back layers of every renderer of "
                                               "the action's channel at once (no question asked) and removes the unused scenes, "
                                               "geometries, materials, images and fonts from the renderers' memory. Every change OBC "
                                               "Control made to the scenes is gone: the next load reads them unchanged from storage."));
        warn->setWordWrap(true);
        warn->setStyleSheet(QStringLiteral("color: #f0a830;"));
        v->addWidget(warn);
        auto *list = new QLabel(QStringLiteral("Commands sent, in order:\n") + cleanupCommands().join(u'\n'));
        list->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        list->setTextInteractionFlags(Qt::TextSelectableByMouse);
        list->setWordWrap(true);
        v->addWidget(list);
        v->addStretch();
        m_pages->addWidget(w);
    }
    // Initialize Transition Logic (CT§12.2)
    {
        auto *w = new QWidget;
        auto *f = new QFormLayout(w);
        f->setContentsMargins(0, 0, 0, 0);
        f->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        m_tlMaster = new ScenePathEdit;
        m_tlMaster->setObjectName(QStringLiteral("tlMasterEdit"));
        m_tlMaster->setPlaceholderText(QStringLiteral("folder/default"));
        m_tlMaster->lineEdit()->setToolTip(QStringLiteral("The Transition Logic master scene (… chooses it from the database)"));
        f->addRow(QStringLiteral("Master scene"), m_tlMaster);
        auto *info = new QLabel(QStringLiteral("Execute puts the master on the main layer of every renderer of the channel and takes "
                                               "every Transition Logic layer back to its out state O without animation. Templates "
                                               "taken afterwards animate from O."));
        info->setWordWrap(true);
        info->setStyleSheet(QStringLiteral("color: #9a9ea3;"));
        f->addRow(info);
        help::setHelpId(w, help::id::ControlTlTemplates);
        m_pages->addWidget(w);
        connect(m_tlMaster, &ScenePathEdit::edited, this, [this] { commit(); });
    }
    // Unknown
    m_unknown = new QLabel(QStringLiteral("This action type is not supported by this version of OBC Control. It is kept in the project unchanged."));
    m_unknown->setWordWrap(true);
    m_unknown->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    m_pages->addWidget(m_unknown);
    outer->addWidget(m_pages, 1);
    if (!m_nested)
        outer->addStretch(0);

    // Edits → the action.
    const auto changed = [this] { commit(); };
    connect(m_name, &QLineEdit::textEdited, this, changed);
    connect(m_delay, &QSpinBox::valueChanged, this, changed);
    connect(m_channel, &QComboBox::currentIndexChanged, this, changed);
    if (m_shortcut)
        connect(m_shortcut, &QKeySequenceEdit::keySequenceChanged, this, changed);
    if (m_tooltip)
        connect(m_tooltip, &QLineEdit::textEdited, this, changed);
    if (m_cols) {
        connect(m_cols, &QSpinBox::valueChanged, this, changed);
        connect(m_rows, &QSpinBox::valueChanged, this, changed);
    }
    connect(m_colour, &QPushButton::clicked, this, &ActionForm::pickColour);
    connect(m_commands, &QPlainTextEdit::textChanged, this, changed);
    connect(m_scene, &ScenePathEdit::edited, this, changed);
    connect(m_dirScene, &ScenePathEdit::edited, this, [this] {
        commit();
        fillDirectors();
    });
    connect(m_refresh, &QPushButton::clicked, this, &ActionForm::refreshDirectors);
    connect(m_sceneLayer, &QComboBox::currentIndexChanged, this, changed);
    connect(m_mode, &QComboBox::currentIndexChanged, this, changed);
    connect(m_reset, &QCheckBox::toggled, this, changed);
    connect(m_dirLayer, &QComboBox::currentIndexChanged, this, [this] {
        commit();
        fillDirectors();
    });
    connect(m_director, &QComboBox::currentTextChanged, this, [this] {
        if (m_loading)
            return;
        commit();
        fillStops();
    });
    connect(m_op, &QComboBox::currentIndexChanged, this, changed);
    connect(m_from, &QComboBox::currentTextChanged, this, changed);
    connect(m_to, &QComboBox::currentTextChanged, this, changed);
    connect(m_time, &QDoubleSpinBox::valueChanged, this, changed);
    connect(m_cLayer, &QComboBox::currentIndexChanged, this, changed);
    connect(m_cScene, &ScenePathEdit::edited, this, changed);
    connect(m_container, &ContainerPathEdit::edited, this, changed);
    connect(m_container, &ContainerPathEdit::pickRequested, this, &ActionForm::pickContainer);
    connect(m_visMode, &QComboBox::currentIndexChanged, this, changed);
    for (int i = 0; i < 3; ++i) {
        connect(m_use[i], &QCheckBox::toggled, this, changed);
        for (QDoubleSpinBox *sp : m_vec[i])
            connect(sp, &QDoubleSpinBox::valueChanged, this, changed);
    }
    connect(m_text, &QPlainTextEdit::textChanged, this, changed);
    connect(m_image, &ScenePathEdit::edited, this, changed);
    connect(m_alpha, &QDoubleSpinBox::valueChanged, this, changed);
    connect(m_omo, &QSpinBox::valueChanged, this, changed);
    connect(m_camLayer, &QComboBox::currentIndexChanged, this, changed);
    connect(m_camera, &QSpinBox::valueChanged, this, changed);
    connect(m_cTile, &QCheckBox::toggled, this, changed);
    connect(m_camTile, &QCheckBox::toggled, this, changed);
    if (m_titleSize)
        connect(m_titleSize, &QComboBox::currentIndexChanged, this, changed);
    connect(m_tScene, &ScenePathEdit::edited, this, [this] {
        commit();
        fillTemplateDirectors();
    });
    // A chosen scene: its first ControlObject and its fields are read at once (user request
    // 2026-12-25); the ControlObject path is cleared so that Read fields finds the first one.
    connect(m_tScene, &ScenePathEdit::chosen, this, [this] {
        if (m_loading || !m_has || m_onAir || m_action.kind() != ActionType::Template)
            return;
        m_coPath->setNames({});
        m_action.data.insert(QStringLiteral("controlObject"), QJsonArray());
        commit();
        readFields();
    });
    connect(m_tLayer, &QComboBox::currentIndexChanged, this, [this] {
        commit();
        fillTemplateDirectors();
    });
    connect(m_coPath, &ContainerPathEdit::edited, this, changed);
    connect(m_coPath, &ContainerPathEdit::pickRequested, this, &ActionForm::pickContainer);
    connect(m_loadScene, &QCheckBox::toggled, this, changed);
    connect(m_tDirector, &QComboBox::currentTextChanged, this, [this] {
        if (!m_loading)
            commit();
    });
    connect(m_tRefresh, &QPushButton::clicked, this, &ActionForm::refreshTemplateDirectors);
    connect(m_execOp, &QComboBox::currentIndexChanged, this, changed);
    connect(m_contOp, &QComboBox::currentIndexChanged, this, changed);
    connect(m_type, &QComboBox::currentIndexChanged, this, [this] {
        if (m_loading || !m_has)
            return;
        const ActionType t = typeFromWord(m_type->currentData().toString());
        if (t == m_action.kind())
            return;
        Action n = Action::create(t);
        n.id = m_action.id;
        n.name = m_action.name == typeTitle(m_action.kind()) ? typeTitle(t) : m_action.name;
        n.delayMs = m_action.delayMs;
        n.shortcut = m_action.shortcut;
        n.tooltip = m_action.tooltip;
        n.channel = m_action.channel;
        n.extra = m_action.extra;
        // The layer, container and scene carry over between types that have them.
        for (const char *key : {"layer", "container", "scene"}) {
            const QString k = QLatin1String(key);
            const bool wants = n.data.contains(k) || (usesContainer(t) && k == QLatin1String("scene"));
            if (wants && m_action.data.contains(k))
                n.data.insert(k, m_action.data.value(k));
        }
        m_action = n;
        load();
        emit edited();
    });
}

void ActionForm::clear()
{
    m_has = false;
    m_action = Action();
    m_body->hide();
    m_placeholder->setVisible(!m_nested);
}

void ActionForm::setAction(const Action &a)
{
    m_action = a;
    m_has = true;
    m_placeholder->hide();
    m_body->show();
    load();
}

void ActionForm::setChildMode(bool child)
{
    if (m_shortcutRow)
        m_common->setRowVisible(m_shortcutRow, !child);
}

void ActionForm::setPageMode(bool on)
{
    m_pageMode = on;
    for (int r = 0; r < m_common->rowCount(); ++r)
        m_common->setRowVisible(r, !on);
    if (m_linkRow && on)
        m_linkRow->hide();
    if (m_has)
        updateVisibility();
}

void ActionForm::setChannels(const QStringList &names)
{
    m_channels = names;
    if (m_has)
        load();
    if (m_childForm)
        m_childForm->setChannels(names);
}

void ActionForm::setOnAir(bool on)
{
    m_onAir = on;
    if (m_childForm)
        m_childForm->setOnAir(on);
    updateVisibility();
}

void ActionForm::load()
{
    m_loading = true;
    const Action &a = m_action;
    if (m_linkRow) {
        const int others = a.link.isEmpty() || !linkCounter ? 0 : linkCounter(a.id);
        m_linkRow->setVisible(others > 0 && !m_pageMode);
        m_linkLabel->setText(others == 1 ? QStringLiteral("Linked with 1 other") : QStringLiteral("Linked with %1 others").arg(others));
        m_unlink->setEnabled(!m_onAir);
    }
    m_name->setText(a.name);
    const int ti = m_type->findData(a.type);
    if (ti >= 0) {
        m_type->setCurrentIndex(ti);
        // In page mode the Type row is hidden; showing the combo would put it, unlaid out, over the page.
        m_type->setVisible(!m_pageMode);
    }
    m_delay->setValue(a.delayMs);
    m_channel->clear();
    m_channel->addItem(m_nested ? QStringLiteral("(as the group)") : QStringLiteral("(Program)"), QString());
    for (const QString &c : std::as_const(m_channels))
        m_channel->addItem(c, c);
    if (!a.channel.isEmpty() && m_channel->findData(a.channel) < 0)
        m_channel->addItem(a.channel + QStringLiteral(" (missing)"), a.channel);
    setComboData(m_channel, a.channel);
    const QColor c(a.colour);
    m_colour->setStyleSheet(QStringLiteral("QPushButton { background: %1; border: 1px solid #424549; min-height: 16px; }")
                                .arg(c.isValid() ? c.name() : QStringLiteral("#55585c")));
    if (m_shortcut)
        m_shortcut->setKeySequence(QKeySequence::fromString(a.shortcut, QKeySequence::PortableText));
    if (m_tooltip)
        m_tooltip->setText(a.tooltip);
    if (m_titleSize)
        setComboData(m_titleSize, a.titleSize);
    m_liveCheck->setChecked(m_liveOn);
    m_liveStatus->hide();
    if (m_cols) {
        // Any size from 1 × 1, a group too (notes C1.3: children that do not fit are hidden).
        const QSize cells = layout::size(a);
        m_cols->setValue(cells.width());
        m_rows->setValue(cells.height());
    }
    switch (a.kind()) {
    case ActionType::Command:
        m_pages->setCurrentIndex(CommandPage);
        m_commands->setPlainText(a.str("commands"));
        break;
    case ActionType::SceneLoader:
        m_pages->setCurrentIndex(ScenePage);
        m_scene->setText(a.str("scene"));
        setComboData(m_sceneLayer, a.str("layer", QStringLiteral("MAIN_LAYER")));
        setComboData(m_mode, a.str("mode", QStringLiteral("take")));
        m_reset->setChecked(a.flag("resetStage"));
        break;
    case ActionType::Director:
        m_pages->setCurrentIndex(DirectorPage);
        setComboData(m_dirLayer, a.str("layer", QStringLiteral("MAIN_LAYER")));
        m_dirScene->setText(a.str("scene"));
        m_dirScene->setSuggestions(m_projectScenes);
        m_director->setEditText(a.str("director"));
        setComboData(m_op, a.str("op", QStringLiteral("START")));
        m_from->setEditText(a.str("from"));
        m_to->setEditText(a.str("to"));
        fillDirectors();
        m_time->setValue(a.number("time"));
        break;
    case ActionType::Group:
        m_pages->setCurrentIndex(GroupPage);
        loadChildren();
        break;
    case ActionType::Visibility:
    case ActionType::Transformation:
    case ActionType::Text:
    case ActionType::Image:
    case ActionType::Alpha:
    case ActionType::Omo:
        m_pages->setCurrentIndex(ContainerPage);
        setComboData(m_cLayer, a.str("layer", QStringLiteral("MAIN_LAYER")));
        m_cScene->setText(a.str("scene"));
        m_cScene->setSuggestions(m_projectScenes);
        m_container->setNames(containerNames(a));
        m_pickStatus->hide();
        setComboData(m_visMode, a.str("mode", QStringLiteral("on")));
        for (int i = 0; i < 3; ++i) {
            m_use[i]->setChecked(a.flag(kUseKeys[i], i == 0));
            const QJsonArray arr = a.data.value(QLatin1String(kAxes[i])).toArray();
            for (int k = 0; k < 3; ++k)
                m_vec[i][k]->setValue(k < arr.size() ? arr.at(k).toDouble() : (i == 2 ? 1.0 : 0.0));
        }
        m_text->setPlainText(a.str("text"));
        m_image->setText(a.str("image"));
        m_alpha->setValue(a.number("alpha", 100));
        m_omo->setValue(int(a.number("value")));
        m_cTile->setChecked(!a.data.value(QStringLiteral("tileFields")).toArray().isEmpty());
        break;
    case ActionType::Camera:
        m_pages->setCurrentIndex(CameraPage);
        setComboData(m_camLayer, a.str("layer", QStringLiteral("MAIN_LAYER")));
        m_camera->setValue(int(a.number("camera", 1)));
        m_camTile->setChecked(!tileFields(a).isEmpty());
        break;
    case ActionType::SceneOut:
        m_pages->setCurrentIndex(SceneOutPage);
        setComboData(m_outLayer, a.str("layer", QStringLiteral("MAIN_LAYER")));
        m_allLayers->setChecked(a.flag("allLayers"));
        break;
    case ActionType::Cleanup:
        m_pages->setCurrentIndex(CleanupPage);
        break;
    case ActionType::TlInit:
        m_pages->setCurrentIndex(TlInitPage);
        m_tlMaster->setText(a.str("scene"));
        m_tlMaster->setSuggestions(m_projectScenes);
        break;
    case ActionType::Template:
        m_pages->setCurrentIndex(TemplatePage);
        m_tScene->setText(a.str("scene"));
        m_tScene->setSuggestions(m_projectScenes);
        setComboData(m_tLayer, a.str("layer", QStringLiteral("MAIN_LAYER")));
        m_coPath->setNames(containerNames(a, "controlObject"));
        m_loadScene->setChecked(a.flag("loadScene", true));
        fillTemplateDirectors();
        setComboData(m_execOp, a.str("execOp", QStringLiteral("START")));
        setComboData(m_contOp, a.str("contOp", QStringLiteral("CONTINUE")));
        m_tStatus->hide();
        updateTlRows();
        loadTemplateFields();
        break;
    case ActionType::Unknown:
        m_pages->setCurrentIndex(UnknownPage);
        m_unknown->setText(QStringLiteral("The action type \"%1\" is not supported by this version of OBC Control. It is kept in the project unchanged.")
                               .arg(a.type));
        break;
    }
    m_loading = false;
    updateVisibility();
}

void ActionForm::loadChildren()
{
    const int row = m_children->currentRow();
    m_children->blockSignals(true);
    m_children->clear();
    for (const Action &c : std::as_const(m_action.children)) {
        auto *it = new QListWidgetItem(childText(c), m_children);
        it->setData(Qt::UserRole, c.id);
        it->setIcon(theme::icon(actionIconName(c.kind())));
    }
    m_children->blockSignals(false);
    const int r = qMin(row < 0 ? 0 : row, int(m_action.children.size()) - 1);
    m_childBox->setVisible(false);
    if (r >= 0)
        m_children->setCurrentRow(r);
}

void ActionForm::updateVisibility()
{
    const bool unknown = m_action.kind() == ActionType::Unknown;
    m_type->setEnabled(!m_onAir && !unknown);
    if (m_cols) {
        m_cols->setEnabled(!m_onAir);
        m_rows->setEnabled(!m_onAir);
    }
    const bool isGroup = m_action.kind() == ActionType::Group;
    if (isGroup) {
        const int row = m_children->currentRow();
        m_addChild->setEnabled(!m_onAir);
        m_addExisting->setVisible(bool(m_pickExisting));
        m_addExisting->setEnabled(!m_onAir);
        m_children->setDragDropMode(m_onAir ? QAbstractItemView::NoDragDrop : QAbstractItemView::InternalMove);
        m_removeChild->setEnabled(!m_onAir && row >= 0);
        m_upChild->setEnabled(!m_onAir && row > 0);
        m_downChild->setEnabled(!m_onAir && row >= 0 && row + 1 < m_action.children.size());
    }
    const QString op = m_op->currentData().toString();
    const bool director = m_action.kind() == ActionType::Director;
    m_gotoRow->setVisible(director && op == QLatin1String("GOTO"));
    m_gotoLabel->setVisible(director && op == QLatin1String("GOTO"));
    m_showRow->setVisible(director && op == QLatin1String("SHOW"));
    m_showLabel->setVisible(director && op == QLatin1String("SHOW"));
    m_reset->setEnabled(m_mode->currentData().toString() == QLatin1String("take"));
    // The container page shows the rows of its type.
    const ActionType k = m_action.kind();
    m_cForm->setRowVisible(m_visMode, k == ActionType::Visibility);
    for (int i = 0; i < 3; ++i) {
        m_cForm->setRowVisible(m_vecRow[i], k == ActionType::Transformation);
        for (QDoubleSpinBox *sp : m_vec[i])
            sp->setEnabled(m_use[i]->isChecked());
    }
    m_cForm->setRowVisible(m_text, k == ActionType::Text);
    m_cForm->setRowVisible(m_image, k == ActionType::Image);
    m_cForm->setRowVisible(m_alpha, k == ActionType::Alpha);
    m_cForm->setRowVisible(m_omo, k == ActionType::Omo);
    m_container->pickButton()->setEnabled(!m_onAir);
    m_coPath->pickButton()->setEnabled(!m_onAir);
    m_readFields->setEnabled(!m_onAir);
    m_fields->setReadOnly(m_onAir && !m_pageMode);
    const bool valueTile = k == ActionType::Text || k == ActionType::Image || k == ActionType::Alpha || k == ActionType::Omo
        || k == ActionType::Transformation;
    m_cForm->setRowVisible(m_cTile, valueTile);
    m_outLayer->setEnabled(!m_allLayers->isChecked());
    updateLiveRow();
}

void ActionForm::updateLiveRow()
{
    const bool live = m_has && !m_pageMode && isLiveType(m_action.kind()) && !tl::isTlTemplate(m_action);
    m_liveRow->setVisible(live);
    if (!live)
        return;
    const bool tpl = m_action.kind() == ActionType::Template;
    const bool has = hasSceneDefaults(m_action);
    m_resetDefaults->setEnabled(!m_onAir && has);
    m_resetDefaults->setToolTip(has ? QStringLiteral("Set the values back to what the scene had before this action changed it, and show them")
                                    : tpl ? QStringLiteral("Read fields first: it reads the scene's values")
                                          : QStringLiteral("The scene's values are read when the container is chosen or first edited "
                                                           "with \"Show edits on the renderer\" on (the scene must be on the layer)"));
}

void ActionForm::commit()
{
    if (m_loading || !m_has)
        return;
    Action &a = m_action;
    a.name = m_name->text();
    a.delayMs = m_delay->value();
    a.channel = m_channel->currentData().toString();
    if (m_shortcut)
        a.shortcut = m_shortcut->keySequence().toString(QKeySequence::PortableText);
    if (m_tooltip)
        a.tooltip = m_tooltip->text();
    if (m_cols) {
        a.layout.cols = m_cols->value();
        a.layout.rows = m_rows->value();
    }
    if (m_titleSize)
        a.titleSize = m_titleSize->currentData().toString();
    switch (a.kind()) {
    case ActionType::Command:
        a.setStr("commands", m_commands->toPlainText());
        break;
    case ActionType::SceneLoader:
        a.setStr("scene", m_scene->text().trimmed());
        a.setStr("layer", m_sceneLayer->currentData().toString());
        a.setStr("mode", m_mode->currentData().toString());
        a.setFlag("resetStage", m_reset->isChecked());
        break;
    case ActionType::Director:
    {
        a.setStr("layer", m_dirLayer->currentData().toString());
        const QString scene = m_dirScene->text().trimmed();
        if (scene.isEmpty())
            a.data.remove(QStringLiteral("scene"));
        else
            a.setStr("scene", scene);
        const QString dir = m_director->currentText().trimmed();
        a.setStr("director", dir == kWholeStage ? QString() : dir);
        a.setStr("op", m_op->currentData().toString());
        if (m_op->currentData().toString() == QLatin1String("GOTO")) {
            a.setStr("from", m_from->currentText().trimmed());
            a.setStr("to", m_to->currentText().trimmed());
        }
        if (m_op->currentData().toString() == QLatin1String("SHOW"))
            a.setNumber("time", m_time->value());
        break;
    }
    case ActionType::Visibility:
    case ActionType::Transformation:
    case ActionType::Text:
    case ActionType::Image:
    case ActionType::Alpha:
    case ActionType::Omo: {
        a.setStr("layer", m_cLayer->currentData().toString());
        const QString scene = m_cScene->text().trimmed();
        if (scene.isEmpty())
            a.data.remove(QStringLiteral("scene"));
        else
            a.setStr("scene", scene);
        setContainerNames(a, m_container->names());
        switch (a.kind()) {
        case ActionType::Visibility:
            a.setStr("mode", m_visMode->currentData().toString());
            break;
        case ActionType::Transformation:
            for (int i = 0; i < 3; ++i) {
                a.setFlag(kUseKeys[i], m_use[i]->isChecked());
                a.data.insert(QLatin1String(kAxes[i]), QJsonArray{m_vec[i][0]->value(), m_vec[i][1]->value(), m_vec[i][2]->value()});
            }
            break;
        case ActionType::Text:
            a.setStr("text", m_text->toPlainText());
            break;
        case ActionType::Image:
            a.setStr("image", m_image->text().trimmed());
            break;
        case ActionType::Alpha:
            a.setNumber("alpha", m_alpha->value());
            break;
        case ActionType::Omo:
            a.setNumber("value", m_omo->value());
            break;
        default:
            break;
        }
        if (a.kind() != ActionType::Visibility && m_cTile->isChecked() != !a.data.value(QStringLiteral("tileFields")).toArray().isEmpty())
            setTileAll(a, m_cTile->isChecked());
        break;
    }
    case ActionType::Camera:
        a.setStr("layer", m_camLayer->currentData().toString());
        a.setNumber("camera", m_camera->value());
        if (m_camTile->isChecked() != !tileFields(a).isEmpty())
            setTileAll(a, m_camTile->isChecked());
        break;
    case ActionType::SceneOut:
        a.setStr("layer", m_outLayer->currentData().toString());
        a.setFlag("allLayers", m_allLayers->isChecked());
        break;
    case ActionType::Cleanup:
        break;
    case ActionType::TlInit:
        a.setStr("scene", m_tlMaster->text().trimmed());
        break;
    case ActionType::Template:
        a.setStr("scene", m_tScene->text().trimmed());
        a.setStr("layer", m_tLayer->currentData().toString());
        setContainerNames(a, m_coPath->names(), "controlObject");
        a.setFlag("loadScene", m_loadScene->isChecked());
        a.setStr("director", directorText(m_tDirector));
        a.setStr("execOp", m_execOp->currentData().toString());
        a.setStr("contOp", m_contOp->currentData().toString());
        break;
    case ActionType::Group:
    case ActionType::Unknown:
        break;
    }
    updateVisibility();
    emit edited();
}

void ActionForm::pickColour()
{
    if (!m_has)
        return;
    const QColor c = QColorDialog::getColor(QColor(m_action.colour), this, QStringLiteral("Tile colour"));
    if (!c.isValid())
        return;
    m_action.colour = c.name();
    load();
    emit edited();
}

void ActionForm::addChild(ActionType t)
{
    if (m_onAir || m_action.kind() != ActionType::Group)
        return;
    m_action.children.append(Action::create(t));
    loadChildren();
    m_children->setCurrentRow(int(m_action.children.size()) - 1);
    emit edited();
}

void ActionForm::moveChild(int delta)
{
    const int row = m_children->currentRow();
    const int to = row + delta;
    if (m_onAir || row < 0 || to < 0 || to >= m_action.children.size())
        return;
    m_action.children.move(row, to);
    loadChildren();
    m_children->setCurrentRow(to);
    emit edited();
}

void ActionForm::removeChild()
{
    const int row = m_children->currentRow();
    if (m_onAir || row < 0 || row >= m_action.children.size())
        return;
    const QString name = m_action.children[row].name;
    const bool yes = confirmRemove ? confirmRemove(name)
                                   : QMessageBox::question(this, QStringLiteral("Remove from the group"),
                                                           QStringLiteral("Delete \"%1\"? (To keep it, use \"Move out of group\" on its block.)").arg(name))
                                         == QMessageBox::Yes;
    if (!yes)
        return;
    m_action.children.removeAt(row);
    loadChildren();
    emit edited();
}

void ActionForm::setContext(DatabaseSession *db, EnginePool *pool)
{
    m_db = db;
    m_pool = pool;
    m_scene->setDatabase(db);
    m_dirScene->setDatabase(db);
    m_cScene->setDatabase(db);
    m_image->setDatabase(db);
    m_tScene->setDatabase(db);
    m_fields->setDatabase(db);
    if (m_childForm)
        m_childForm->setContext(db, pool);
}

void ActionForm::setProjectScenes(const QList<QPair<QString, QString>> &scenes)
{
    m_projectScenes = scenes;
    m_dirScene->setSuggestions(scenes);
    m_cScene->setSuggestions(scenes);
    m_tScene->setSuggestions(scenes);
    if (m_childForm)
        m_childForm->setProjectScenes(scenes);
}

void ActionForm::setPickExisting(PickExisting fn)
{
    m_pickExisting = std::move(fn);
    if (m_childForm)
        m_childForm->setPickExisting(m_pickExisting);
    updateVisibility();
}

QString ActionForm::directorKey() const
{
    const QString scene = scenePath(m_dirScene->text());
    return scene.isEmpty() ? QStringLiteral("layer:") + m_dirLayer->currentData().toString() : scene;
}

void ActionForm::refreshDirectors()
{
    if (m_action.kind() != ActionType::Director)
        return;
    const int gen = ++m_dirGeneration;
    const QString key = directorKey();
    const QString scene = m_dirScene->text().trimmed();
    const QString layer = m_dirLayer->currentData().toString();
    m_dirStatus->setText(QStringLiteral("Reading the directors…"));
    m_dirStatus->show();
    m_refresh->setEnabled(false);
    QPointer<ActionForm> self(this);
    readDirectors(m_pool, scene, layer, this, [self, gen, key, scene, layer](const DirectorList &list) {
        if (!self || gen != self->m_dirGeneration)
            return;
        self->m_refresh->setEnabled(true);
        if (list.ok)
            directorCache().insert(key, list);
        self->m_dirList = list;
        QString text;
        if (!list.ok) {
            if (scene.isEmpty() && list.error.contains(QLatin1String("at location")))
                text = QStringLiteral("Nothing is on the %1 layer of %2.").arg(layer.section(u'_', 0, 0).toLower(), list.engine);
            else
                text = QStringLiteral("Cannot read the directors%1: %2").arg(list.engine.isEmpty() ? QString() : QStringLiteral(" from ") + list.engine, list.error);
        } else if (list.directors.isEmpty()) {
            text = QStringLiteral("The scene has no directors (%1).").arg(list.engine);
        } else {
            text = QStringLiteral("%1 director%2 read from %3.").arg(list.directors.size()).arg(list.directors.size() == 1 ? "" : "s").arg(list.engine);
        }
        self->m_dirStatus->setText(text);
        self->fillDirectors();
    });
}

void ActionForm::fillDirectors()
{
    const bool wasLoading = m_loading;
    m_loading = true;
    fillDirectorCombo(m_director, directorCache().value(directorKey()), m_has ? m_action.str("director") : QString());
    m_loading = wasLoading;
    fillStops();
}

QString ActionForm::templateDirectorKey() const
{
    const QString scene = scenePath(m_tScene->text());
    return scene.isEmpty() ? QStringLiteral("layer:") + m_tLayer->currentData().toString() : scene;
}

void ActionForm::fillTemplateDirectors()
{
    const bool wasLoading = m_loading;
    m_loading = true;
    fillDirectorCombo(m_tDirector, directorCache().value(templateDirectorKey()), m_has ? m_action.str("director") : QString());
    m_loading = wasLoading;
}

void ActionForm::refreshTemplateDirectors()
{
    if (m_action.kind() != ActionType::Template)
        return;
    const int gen = ++m_tDirGeneration;
    const QString key = templateDirectorKey();
    const QString scene = m_tScene->text().trimmed();
    const QString layer = m_tLayer->currentData().toString();
    m_tStatus->setText(QStringLiteral("Reading the directors…"));
    m_tStatus->show();
    m_tRefresh->setEnabled(false);
    const QString id = m_action.id;
    QPointer<ActionForm> self(this);
    readDirectors(m_pool, scene, layer, this, [self, gen, key, scene, layer, id](const DirectorList &list) {
        if (!self || gen != self->m_tDirGeneration)
            return;
        self->m_tRefresh->setEnabled(true);
        if (list.ok)
            directorCache().insert(key, list);
        if (!self->m_has || self->m_action.id != id)
            return;
        QString text;
        if (!list.ok) {
            if (scene.isEmpty() && list.error.contains(QLatin1String("at location")))
                text = QStringLiteral("Nothing is on the %1 layer of %2.").arg(layer.section(u'_', 0, 0).toLower(), list.engine);
            else
                text = QStringLiteral("Cannot read the directors%1: %2").arg(list.engine.isEmpty() ? QString() : QStringLiteral(" from ") + list.engine, list.error);
        } else if (list.directors.isEmpty()) {
            text = QStringLiteral("The scene has no directors (%1).").arg(list.engine);
        } else {
            text = QStringLiteral("%1 director%2 read from %3.").arg(list.directors.size()).arg(list.directors.size() == 1 ? "" : "s").arg(list.engine);
        }
        self->m_tStatus->setText(text);
        self->fillTemplateDirectors();
    });
}

void ActionForm::fillStops()
{
    const bool wasLoading = m_loading;
    m_loading = true;
    const DirectorList list = directorCache().value(directorKey());
    QString dir = m_director->currentText().trimmed();
    if (dir == kWholeStage)
        dir.clear();
    QStringList names;
    for (const DirectorInfo &d : list.directors)
        if (d.name == dir)
            names = d.stops + d.tags;
    for (QComboBox *c : {m_from, m_to}) {
        const QString text = c == m_from ? m_action.str("from") : m_action.str("to");
        c->clear();
        c->addItems(names);
        c->setEditText(text);
    }
    m_loading = wasLoading;
}

void ActionForm::addExisting()
{
    if (m_onAir || !m_pickExisting || m_action.kind() != ActionType::Group)
        return;
    const QList<Action> got = m_pickExisting(m_topLevelId.isEmpty() ? m_action.id : m_topLevelId);
    if (got.isEmpty())
        return;
    for (Action c : got) {
        c.shortcut.clear(); // a child has no key of its own
        c.placed = false;   // the window gives it a cell in the group
        m_action.children.append(c);
    }
    loadChildren();
    m_children->setCurrentRow(int(m_action.children.size()) - 1);
    emit edited();
}

void ActionForm::syncChildOrder()
{
    QList<Action> sorted;
    for (int i = 0; i < m_children->count(); ++i) {
        const QString id = m_children->item(i)->data(Qt::UserRole).toString();
        for (const Action &c : std::as_const(m_action.children))
            if (c.id == id) {
                sorted << c;
                break;
            }
    }
    if (sorted.size() != m_action.children.size())
        return loadChildren();
    bool same = true;
    for (int i = 0; i < sorted.size(); ++i)
        same &= sorted[i].id == m_action.children[i].id;
    if (same)
        return;
    const QString cur = m_children->currentItem() ? m_children->currentItem()->data(Qt::UserRole).toString() : QString();
    m_action.children = sorted;
    loadChildren();
    for (int i = 0; i < m_children->count(); ++i)
        if (m_children->item(i)->data(Qt::UserRole).toString() == cur)
            m_children->setCurrentRow(i);
    emit edited();
}

// --- C2: container picks and template fields -------------------------------------------------

ContainerPickDialog *ActionForm::pickDialog() const
{
    return qobject_cast<ContainerPickDialog *>(m_pickDialog);
}

void ActionForm::pickContainer()
{
    const bool tpl = m_action.kind() == ActionType::Template;
    if (m_onAir || !m_has || (!tpl && !usesContainer(m_action.kind())))
        return;
    QLabel *status = tpl ? m_tStatus : m_pickStatus;
    const QString scene = tpl ? m_tScene->text().trimmed() : m_cScene->text().trimmed();
    const QString layer = (tpl ? m_tLayer : m_cLayer)->currentData().toString();
    if (tpl && scene.isEmpty()) {
        status->setText(QStringLiteral("Choose the template's scene first."));
        status->show();
        return;
    }
    const int gen = ++m_pickGeneration;
    status->setText(QStringLiteral("Reading the scene's tree…"));
    status->show();
    QPointer<ActionForm> self(this);
    readTree(m_pool, scene, layer, this, [self, gen, tpl, status, scene, layer](const SceneTree &tree) {
        if (!self || gen != self->m_pickGeneration || !self->m_has)
            return;
        if (!tree.ok) {
            if (scene.isEmpty() && tree.error.contains(QLatin1String("at location")))
                status->setText(QStringLiteral("Nothing is on the %1 layer of %2.").arg(layer.section(u'_', 0, 0).toLower(), tree.engine));
            else
                status->setText(QStringLiteral("Cannot read the tree%1: %2").arg(tree.engine.isEmpty() ? QString() : QStringLiteral(" from ") + tree.engine, tree.error));
            return;
        }
        status->hide();
        ContainerPathEdit *edit = tpl ? self->m_coPath : self->m_container;
        auto *d = new ContainerPickDialog(tree, edit->names(), tpl ? QStringLiteral("ControlObject") : QString(), self->window());
        d->setAttribute(Qt::WA_DeleteOnClose);
        d->setWindowModality(Qt::WindowModal);
        self->m_pickDialog = d;
        const QString id = self->m_action.id;
        connect(d, &QDialog::accepted, self, [self, d, edit, id] {
            if (!self || self->m_onAir || !self->m_has || self->m_action.id != id)
                return;
            edit->setNames(d->pickedNames());
            self->commit();
            if (edit == self->m_coPath) // a chosen ControlObject: its fields at once
                self->readFields();
        });
        d->open();
    });
}

void ActionForm::readFields()
{
    if (m_onAir || !m_has || m_action.kind() != ActionType::Template)
        return;
    const QString scene = m_tScene->text().trimmed();
    if (scene.isEmpty()) {
        m_tStatus->setText(QStringLiteral("Choose the template's scene first."));
        m_tStatus->show();
        return;
    }
    const int gen = ++m_readGeneration;
    m_tStatus->setText(QStringLiteral("Reading the fields…"));
    m_tStatus->show();
    m_readFields->setEnabled(false);
    const QString id = m_action.id;
    QPointer<ActionForm> self(this);
    readTemplate(m_pool, scene, m_coPath->names(), this, [self, gen, id](const TemplateRead &r) {
        if (!self || gen != self->m_readGeneration)
            return;
        self->m_readFields->setEnabled(!self->m_onAir);
        if (!self->m_has || self->m_action.id != id || self->m_onAir)
            return;
        if (!r.ok) {
            self->m_tStatus->setText(QStringLiteral("Cannot read the fields%1: %2").arg(r.engine.isEmpty() ? QString() : QStringLiteral(" from ") + r.engine, r.error));
            return;
        }
        Action &a = self->m_action;
        applyTemplateRead(a, r);
        if (!r.description.isEmpty())
            emit self->descriptionRead(r.description);
        self->m_tStatus->setText(templateReadStatus(r));
        self->updateTlRows();
        const bool wasLoading = self->m_loading;
        self->m_loading = true;
        self->m_coPath->setNames(containerNames(a, "controlObject"));
        self->m_loading = wasLoading;
        self->loadTemplateFields();
        emit self->edited();
    });
}

void ActionForm::updateTlRows()
{
    // CT§12: a TL template plays into its master's layer; the renderer layer, the load option and
    // the director operations do not apply.
    const bool tlOn = m_has && tl::isTlTemplate(m_action);
    for (QWidget *w : {static_cast<QWidget *>(m_tLayer), static_cast<QWidget *>(m_loadScene), m_tDirector->parentWidget(),
                       static_cast<QWidget *>(m_execOp), static_cast<QWidget *>(m_contOp)})
        m_tForm->setRowVisible(w, !tlOn);
    const QString html = m_has ? tlStatusHtml(m_action) : QString();
    m_tlInfo->setText(html);
    m_tlInfo->setVisible(!html.isEmpty());
}

void ActionForm::loadTemplateFields()
{
    QHash<QString, QString> labels;
    const QJsonObject l = m_action.data.value(QStringLiteral("labels")).toObject();
    for (auto it = l.begin(); it != l.end(); ++it)
        labels.insert(it.key(), it.value().toString());
    QStringList shown;
    for (const TemplateField &f : tileFields(m_action))
        shown << f.id;
    m_fields->setTileChoice(!m_pageMode, shown);
    m_fields->setFields(templateFields(m_action), templateValues(m_action), labels);
    m_fields->setReadOnly(m_onAir && !m_pageMode);
}

void ActionForm::onFieldValue(const QString &id, const QString &value)
{
    if (m_loading || !m_has || m_action.kind() != ActionType::Template)
        return;
    setTemplateValue(m_action, id, value);
    emit edited();
}

void ActionForm::onFieldLabel(const QString &id, const QString &label)
{
    if (m_loading || !m_has || m_action.kind() != ActionType::Template)
        return;
    QJsonObject l = m_action.data.value(QStringLiteral("labels")).toObject();
    if (label.trimmed().isEmpty())
        l.remove(id);
    else
        l.insert(id, label);
    m_action.data.insert(QStringLiteral("labels"), l);
    emit edited();
}

void ActionForm::setLiveEnabled(bool on)
{
    m_liveOn = on;
    const bool was = m_loading;
    m_loading = true;
    m_liveCheck->setChecked(on);
    m_loading = was;
    if (m_childForm)
        m_childForm->setLiveEnabled(on);
}

namespace {
bool storeDefaults(Action &a, const QString &id, const QJsonObject &d)
{
    if (a.id == id) {
        a.data.insert(QStringLiteral("sceneDefaults"), d);
        return true;
    }
    for (Action &c : a.children)
        if (storeDefaults(c, id, d))
            return true;
    return false;
}
} // namespace

void ActionForm::updateSceneDefaults(const QString &id, const QJsonObject &defaults)
{
    if (!m_has)
        return;
    storeDefaults(m_action, id, defaults);
    if (m_childForm)
        m_childForm->updateSceneDefaults(id, defaults);
    updateLiveRow();
}

void ActionForm::setLiveStatus(const QString &id, const QString &text)
{
    if (m_childForm)
        m_childForm->setLiveStatus(id, text);
    if (!m_has || m_action.id != id)
        return;
    m_liveStatus->setText(text);
    m_liveStatus->setVisible(!text.isEmpty());
}

void ActionForm::resetToSceneValues()
{
    if (m_onAir || !m_has || !applySceneDefaults(m_action))
        return;
    load();
    emit edited();
}

} // namespace obc::control
