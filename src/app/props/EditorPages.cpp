#include "EditorPages.h"
#include "ClassicTextEditor.h"
#include "TextV4Editor.h"
#include "CurveEditors.h"
#include "ScreenSection.h"

#include "docks/TreeIcons.h"

#include "EngineController.h"
#include "Theme.h"
#include "model/AnimFields.h"
#include "model/SceneSession.h"
#include "model/StageSession.h"
#include "model/TreeCommands.h"
#include "engine/CommandBackend.h"
#include "gh/GhUuid.h"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QFrame>
#include <QHeaderView>
#include <QInputDialog>
#include <QSet>
#include <QTabWidget>
#include <QSlider>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <cmath>

namespace obc::ui {

using namespace obc::props;

namespace {

// Image names of the plugin pages' IMAGE slots by value (uuid): dropped from the Asset View or answered by
// the asset server (PropertyModel::assetNameResolver); lookups under way.
QHash<QString, QString> &pluginImageNames()
{
    static QHash<QString, QString> names;
    return names;
}
QSet<QString> &pluginImageLookups()
{
    static QSet<QString> pending;
    return pending;
}

constexpr int kBigPage = 60; // GETs per refresh above which polls are thinned out

QToolButton *miniButton(QWidget *parent, const QString &text, const QString &tip)
{
    auto *b = new QToolButton(parent);
    b->setObjectName(QStringLiteral("miniButton"));
    b->setText(text);
    b->setToolTip(tip);
    b->setFixedSize(14, 18);
    b->setFocusPolicy(Qt::NoFocus);
    return b;
}

QToolButton *iconMini(QWidget *parent, const QString &icon, const QString &tip, int w = 18)
{
    auto *b = new QToolButton(parent);
    b->setObjectName(QStringLiteral("miniButton"));
    b->setIcon(theme::icon(icon));
    b->setIconSize(QSize(12, 12));
    b->setToolTip(tip);
    b->setFixedSize(w, 16);
    b->setFocusPolicy(Qt::NoFocus);
    return b;
}

QLabel *subHeading(const QString &text, QWidget *parent)
{
    auto *l = new QLabel(text, parent);
    l->setObjectName(QStringLiteral("subHeading"));
    return l;
}

QList<FieldDef> withContainerFields(QList<FieldDef> f)
{
    for (FieldDef c : containerFields()) {
        c.base = Base::Container;
        c.undo = UndoScope::Container;
        f << c;
    }
    return f;
}

} // namespace

// ---------------------------------------------------------------------------
// FormPage

FormPage::FormPage(PanelContext ctx, EditorKind kind, const QList<FieldDef> &fields, const QList<Target> &targets,
                   QWidget *parent)
    : EditorPage(parent)
    , m_ctx(ctx)
    , m_kind(kind)
    , m_targets(targets)
{
    m_model = new PropertyModel(ctx.engine->link(), this);
    m_model->setFields(fields);
    m_model->setTargets(targets);
    SceneSession *session = ctx.engine->session();
    m_model->setUndoStackRefresher([session] { session->refreshUndoStack(); });
    connect(m_model, &PropertyModel::message, this, &EditorPage::statusMessage);
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    m_form = new EditorForm(m_model, editorKindName(kind), this);
    lay->addWidget(m_form);
    lay->addStretch(1);
}

void FormPage::refresh(bool poll)
{
    if (poll) {
        if (isBusy())
            return;
        // Big editors (PBR: ~140 GETs) poll every 4th time (2 s).
        const qsizetype gets = m_model->fields().size() * std::max<qsizetype>(1, m_targets.size());
        if (gets > kBigPage && (m_pollCount++ % 4) != 0)
            return;
    }
    m_model->refresh();
}

bool FormPage::isBusy() const
{
    return m_model->isRefreshing() || m_form->isUserEditing();
}

QStringList FormPage::watchedObjects() const
{
    QStringList o;
    for (const Target &t : m_targets)
        o << t.object;
    return o;
}

QString FormPage::enumValue(const QString &key) const
{
    return m_model->value(key).value.toString();
}

bool FormPage::boolValue(const QString &key) const
{
    return m_model->value(key).value.toBool();
}

// ---------------------------------------------------------------------------
// Builders

namespace {

void buildTransformation(FormPage *page)
{
    EditorForm *form = page->form();
    PropertyModel *m = page->model();
    EngineController *engine = page->context().engine;
    const bool multi = page->targets().size() > 1;
    QWidget *host = form;

    // Coordinate space and value mode (ui §3).
    auto *space = new Segmented({multi ? QObject::tr("Group") : QObject::tr("Parent"), QObject::tr("Local"),
                                 QObject::tr("World")},
                                host);
    space->setCurrent(0);
    // G12: world values need a rendered scene, unless the backend always has them (NB§1.3).
    const bool rendered = engine->worldSpaceValid();
    space->setItemEnabled(1, rendered);
    space->setItemEnabled(2, rendered);
    if (!rendered) {
        space->setItemToolTip(1, QObject::tr("Needs the scene shown in the Scene Editor"));
        space->setItemToolTip(2, QObject::tr("Needs the scene shown in the Scene Editor"));
    }
    form->currentLayout()->addWidget(space);
    QObject::connect(space, &Segmented::activated, page, [m](int i) {
        const CoordSpace s = i == 1 ? CoordSpace::Local : i == 2 ? CoordSpace::World : CoordSpace::Parent;
        m->setPathRewrite([s](const QString &p) { return spacePath(s, p); });
        m->refresh();
    });
    auto *mode = new Segmented({QObject::tr("Absolute"), QObject::tr("Relative")}, host);
    mode->setCurrent(0);
    form->currentLayout()->addWidget(mode);
    QObject::connect(mode, &Segmented::activated, page, [form](int i) { form->setRelative(i == 1); });

    const QStringList axes{QStringLiteral("X"), QStringLiteral("Y"), QStringLiteral("Z")};
    auto keysOf = [&axes](const QString &p) {
        QStringList k;
        for (const QString &a : axes)
            k << p + u'*' + a;
        return k;
    };

    QToolButton *centerButton = nullptr;
    QToolButton *faceButton = nullptr;
    // Position: X Y Z + "Center to camera" (ui §3.2.1).
    {
        auto *c = new QWidget(host);
        auto *h = new QHBoxLayout(c);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(3);
        for (int i = 0; i < 3; ++i) {
            const QString key = keysOf(QStringLiteral("POSITION"))[i];
            h->addWidget(form->axisLabel(axes[i], key, c, QStringLiteral("Reset Position ") + axes[i]));
            h->addWidget(form->boundNumber(key, c), 1);
        }
        centerButton = iconMini(c, QStringLiteral("locate"), QObject::tr("Position object at the camera center"));
        h->addWidget(centerButton);
        form->addCustomRow(QObject::tr("Position"), c, keysOf(QStringLiteral("POSITION")), QStringLiteral("POSITION*X"));
    }
    // Rotation: X Y Z, each with − / + 45° (one undo step per click).
    {
        auto *c = new QWidget(host);
        auto *h = new QHBoxLayout(c);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(2);
        for (int i = 0; i < 3; ++i) {
            const QString key = keysOf(QStringLiteral("ROTATION"))[i];
            h->addWidget(form->axisLabel(axes[i], key, c, QStringLiteral("Reset Rotation ") + axes[i]));
            h->addWidget(form->boundNumber(key, c), 1);
            for (int dir : {-1, 1}) {
                auto *b = miniButton(c, dir < 0 ? QStringLiteral("-") : QStringLiteral("+"),
                                     dir < 0 ? QObject::tr("Subtract 45°") : QObject::tr("Add 45°"));
                h->addWidget(b);
                QObject::connect(b, &QToolButton::clicked, page, [form, m, key, dir] {
                    if (form->relative())
                        form->commitValue(key, dir * 45.0);
                    else
                        form->commitValue(key, m->value(key).value.toDouble() + dir * 45.0);
                });
            }
        }
        faceButton = iconMini(c, QStringLiteral("camera"), QObject::tr("Rotate object to face the camera"));
        h->addWidget(faceButton);
        form->addCustomRow(QObject::tr("Rotation"), c, keysOf(QStringLiteral("ROTATION")), QStringLiteral("ROTATION*X"));
    }
    // Scale: X Y Z + S | L | P (SCALING*LOCK, GUI-side behaviour P§3.4).
    {
        auto *c = new QWidget(host);
        auto *h = new QHBoxLayout(c);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(3);
        for (int i = 0; i < 3; ++i) {
            const QString key = keysOf(QStringLiteral("SCALING"))[i];
            h->addWidget(form->axisLabel(axes[i], key, c, QStringLiteral("Reset Scale ") + axes[i]));
            h->addWidget(form->boundNumber(key, c), 1);
        }
        auto *lock = new Segmented({QStringLiteral("S"), QStringLiteral("L"), QStringLiteral("P")}, c, true);
        lock->setItemToolTip(0, QObject::tr("Single: only the edited axis"));
        lock->setItemToolTip(1, QObject::tr("Locked: all axes take the value"));
        lock->setItemToolTip(2, QObject::tr("Proportional: the other axes keep their ratio"));
        h->addWidget(lock);
        QObject::connect(lock, &Segmented::activated, page, [form](int i) {
            const ScaleLock mode = i == 0 ? ScaleLock::Single : i == 1 ? ScaleLock::Locked : ScaleLock::Proportional;
            form->commitValue(QStringLiteral("SCALING*LOCK"), double(scaleLockToEngine(mode)));
        });
        form->onUpdate([m, lock] {
            const FieldValue v = m->value(QStringLiteral("SCALING*LOCK"));
            if (!v.available || v.mixed) {
                lock->setCurrent(-1);
                return;
            }
            const ScaleLock mode = scaleLockFromEngine(int(v.value.toDouble()));
            lock->setCurrent(mode == ScaleLock::Single ? 0 : mode == ScaleLock::Locked ? 1 : 2);
        });
        form->addCustomRow(QObject::tr("Scale"), c, keysOf(QStringLiteral("SCALING")), QStringLiteral("SCALING*X"));
    }
    // The lock is applied by the editor: one gesture writes all affected axes.
    form->setWriteMapper([m](const QString &key, const QVariant &v) {
        QList<EditorForm::Write> out;
        if (!key.startsWith(QLatin1String("SCALING*")) || key == QLatin1String("SCALING*LOCK")) {
            out.append({key, v});
            return out;
        }
        const int axis = key.endsWith(u'X') ? 0 : key.endsWith(u'Y') ? 1 : 2;
        const FieldValue lv = m->value(QStringLiteral("SCALING*LOCK"));
        const ScaleLock mode = scaleLockFromEngine(lv.available ? int(lv.value.toDouble()) : 0);
        double cur[3];
        for (int a = 0; a < 3; ++a)
            cur[a] = m->value(QStringLiteral("SCALING*") + QLatin1Char("XYZ"[a])).value.toDouble();
        for (const auto &w : scalingWrites(mode, axis, v.toDouble(), cur))
            out.append({QStringLiteral("SCALING*") + QLatin1Char("XYZ"[w.first]), w.second});
        return out;
    });
    // Pivot: X Y Z (per-axis CENTER only, P§3.3) + snap buttons under each.
    {
        auto *c = new QWidget(host);
        auto *v = new QVBoxLayout(c);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(1);
        auto *fields = new QHBoxLayout;
        fields->setSpacing(3);
        auto *snaps = new QHBoxLayout;
        snaps->setSpacing(3);
        static const char *snapIcons[3][3] = {{"nav-first", "select-all", "nav-last"},
                                              {"to-start", "select-all", "to-end"},
                                              {"step-back", "select-all", "step-fwd"}};
        static const char *snapTips[3][3] = {{"Left", "Center", "Right"},
                                             {"Bottom", "Center", "Top"},
                                             {"Back", "Center", "Front"}};
        QList<QToolButton *> snapButtons;
        for (int i = 0; i < 3; ++i) {
            const QString centerKey = keysOf(QStringLiteral("CENTER"))[i];
            fields->addWidget(form->axisLabel(axes[i], centerKey, c, QStringLiteral("Reset Pivot ") + axes[i]));
            fields->addWidget(form->boundNumber(centerKey, c), 1);
            auto *grp = new QHBoxLayout;
            grp->setSpacing(1);
            grp->addStretch(1);
            for (int w = 0; w < 3; ++w) {
                auto *b = iconMini(c, QString::fromLatin1(snapIcons[i][w]),
                                   QObject::tr("Pivot %1: %2").arg(axes[i], QString::fromLatin1(snapTips[i][w])), 16);
                grp->addWidget(b);
                snapButtons << b;
                QObject::connect(b, &QToolButton::clicked, page, [form, m, i, w] {
                    // From the container's bounding box (P§3.3: OBC computes the pivot).
                    const QList<double> box = m->value(QStringLiteral("BOUNDING_BOX")).value.value<QList<double>>();
                    if (box.size() < 6)
                        return;
                    const double lo = box[i], hi = box[3 + i];
                    const double target = w == 0 ? lo : w == 1 ? (lo + hi) / 2 : hi;
                    form->commitValue(QStringLiteral("CENTER*") + QLatin1Char("XYZ"[i]), target);
                });
            }
            grp->addStretch(1);
            snaps->addLayout(grp, 1);
        }
        v->addLayout(fields);
        v->addLayout(snaps);
        form->onUpdate([m, snapButtons] {
            const QList<double> box = m->value(QStringLiteral("BOUNDING_BOX")).value.value<QList<double>>();
            bool nonZero = false;
            for (double d : box)
                nonZero = nonZero || std::abs(d) > 1e-9;
            for (QToolButton *b : snapButtons)
                b->setEnabled(nonZero);
        });
        form->addCustomRow(QObject::tr("Pivot"), c, keysOf(QStringLiteral("CENTER")), QStringLiteral("CENTER*X"));
    }
    QWidget *modeRow = form->addCombo(QStringLiteral("ROTATION_ORDER"), QObject::tr("Mode"));
    form->enableWhen(modeRow, [multi] { return !multi; });

    // Screen Transformations (ui §3.2) and the camera buttons (§3.2.1).
    form->beginSection(QObject::tr("Screen Transformations"), true);
    auto *screen = new ScreenSection(form, engine, page->targets(), page);
    form->endSection();
    QObject::connect(faceButton, &QToolButton::clicked, screen, &ScreenSection::faceCamera);
    QObject::connect(centerButton, &QToolButton::clicked, screen, &ScreenSection::centerToCamera);
    faceButton->setEnabled(screen->faceCameraAvailable());
    form->onUpdate([screen, faceButton] {
        faceButton->setEnabled(screen->faceCameraAvailable());
        screen->read();
    });

    // Container (general): name and colour label of the primary container.
    if (!multi) {
        form->beginSection(QObject::tr("Container"));
        auto *name = new QLineEdit(host);
        form->addWidgetRow(QObject::tr("Name"), name);
        SceneSession *session = engine->session();
        const QString c = page->targets().value(0).container;
        QObject::connect(name, &QLineEdit::editingFinished, page, [session, name, c, m] {
            if (name->text().isEmpty() || name->text() == m->value(QStringLiteral("NAME")).value.toString())
                return;
            // Through the session: label "Rename Container", tree row refresh (scene-tree §4.2).
            session->rename({c.mid(1).toInt()}, name->text());
            QTimer::singleShot(300, m, [m] { m->refresh(); });
        });
        form->onUpdate([m, name] {
            if (!name->hasFocus())
                name->setText(m->value(QStringLiteral("NAME")).value.toString());
        });
        auto *label = new QComboBox(host);
        const QList<QColor> &colors = engine->treeColors();
        for (int i = 0; i < 16; ++i) {
            QPixmap pm(12, 12);
            pm.fill(i == 0 ? Qt::transparent : colors.value(i, QColor(Qt::gray)));
            label->addItem(QIcon(pm), i == 0 ? QObject::tr("None") : QObject::tr("Label %1").arg(i), i);
        }
        form->addWidgetRow(QObject::tr("Color Label"), label);
        QObject::connect(label, &QComboBox::activated, page, [form, session](int i) {
            form->commitValue(QStringLiteral("GUI_COLOR_INDEX"), double(i));
            QTimer::singleShot(200, session, [session] { session->refresh(); });
        });
        form->onUpdate([m, label] {
            const FieldValue v = m->value(QStringLiteral("GUI_COLOR_INDEX"));
            if (!label->view()->isVisible())
                label->setCurrentIndex(v.available ? int(v.value.toDouble()) : -1);
        });
        form->endSection();
    }

    form->beginSection(QObject::tr("Container Info"));
    auto *info = new QLabel(host);
    info->setObjectName(QStringLiteral("infoText"));
    info->setTextInteractionFlags(Qt::TextSelectableByMouse);
    form->currentLayout()->addWidget(subHeading(QObject::tr("Current Container"), host));
    form->currentLayout()->addWidget(info);
    form->onUpdate([m, info] {
        // Needs a rendered scene; reads 0 otherwise (P§3.1).
        info->setText(m->value(QStringLiteral("INFO_STATE")).value.toString().trimmed());
    });
    form->endSection();
}

void buildBox(FormPage *page)
{
    EditorForm *f = page->form();
    f->beginSection(QObject::tr("Box Transformation"));
    QWidget *spec = f->addBool(QStringLiteral("VIEWPORT*INHERIT"));
    Q_UNUSED(spec);
    for (const char *k : {"VIEWPORT*WIDTH", "VIEWPORT*HEIGHT", "VIEWPORT*DEPTH"}) {
        QWidget *r = f->addNumber(QString::fromLatin1(k));
        f->enableWhen(r, [page] { return page->boolValue(QStringLiteral("VIEWPORT*INHERIT")); });
    }
    f->addBool(QStringLiteral("SOURCE_BOX*AUTO"));
    for (const char *k : {"SOURCE_BOX*MIN_X", "SOURCE_BOX*MAX_X", "SOURCE_BOX*MIN_Y", "SOURCE_BOX*MAX_Y",
                          "SOURCE_BOX*MIN_Z", "SOURCE_BOX*MAX_Z"}) {
        QWidget *r = f->addNumber(QString::fromLatin1(k));
        f->enableWhen(r, [page] { return page->boolValue(QStringLiteral("SOURCE_BOX*AUTO")); });
    }
    f->addNumber(QStringLiteral("Z_INDEX"));
    f->endSection();
    f->beginSection(QObject::tr("Box Info"));
    for (const char *k : {"X", "Y", "Z", "WIDTH", "HEIGHT", "DEPTH"})
        f->addNumber(QString::fromLatin1(k));
    f->endSection();
    f->beginSection(QObject::tr("Geometry"));
    f->addBool(QStringLiteral("GEOMETRY_AWARE_SCALING"));
    f->endSection();
}

void buildAlpha(FormPage *page)
{
    page->form()->addNumber(QStringLiteral("ALPHA"), {}, QStringLiteral("%"));
}

void buildKey(FormPage *page)
{
    EditorForm *f = page->form();
    PropertyModel *m = page->model();
    f->addBool(QStringLiteral("DRAW_RGB"));
    f->addBool(QStringLiteral("DRAW_KEY"));
    f->currentLayout()->addWidget(subHeading(QObject::tr("Automatic Alpha"), f));
    // Alpha field, Automatic Alpha check at the far right; Alpha is disabled
    // while Automatic Alpha is on (ui §4.2).
    auto *c = new QWidget(f);
    auto *h = new QHBoxLayout(c);
    h->setContentsMargins(0, 0, 0, 0);
    NumberField *alpha = f->boundNumber(QStringLiteral("ALPHA"), c);
    alpha->setSuffix(QStringLiteral("%"));
    h->addWidget(alpha, 1);
    auto *autoBox = new QCheckBox(c);
    autoBox->setToolTip(QObject::tr("Automatic Alpha"));
    h->addWidget(autoBox);
    QObject::connect(autoBox, &QCheckBox::clicked, page, [f](bool on) { f->commitValue(QStringLiteral("AUTOMATIC_ALPHA"), on); });
    f->onUpdate([m, autoBox, alpha] {
        const FieldValue v = m->value(QStringLiteral("AUTOMATIC_ALPHA"));
        autoBox->setChecked(v.value.toBool());
        alpha->setEnabled(!v.value.toBool());
    });
    f->addCustomRow(QObject::tr("Alpha"), c, {QStringLiteral("ALPHA")});
    f->addBool(QStringLiteral("AAKO"));
    f->addCombo(QStringLiteral("RENDER_MODE"));
    for (const char *k : {"COMBINE_WITH_BG_KEY", "DRAW_DEPTH_ONLY", "SEPARATE_DEPTH_PASS"}) {
        QWidget *r = f->addBool(QString::fromLatin1(k));
        if (auto *l = r->findChild<FieldLabel *>())
            l->setIndent(12);
    }
}

// Mask Source / Mask Target (render/masks.md RK§5): the layer toggles, and
// for the source Inherited and Force Visible.
void buildMaskSource(FormPage *page)
{
    EditorForm *f = page->form();
    f->addLayerSet(QStringLiteral("LAYER"));
    f->addBool(QStringLiteral("INHERITED"));
    f->addBool(QStringLiteral("FORCE_VISIBLE"));
}

void buildMaskTarget(FormPage *page)
{
    page->form()->addLayerSet(QStringLiteral("LAYER"));
}

// R2h built-ins (render/v4/r2h.md R4H§4.2, §8–10).
void buildShadowCaster(FormPage *page)
{
    EditorForm *f = page->form();
    f->addColor(QStringLiteral("COLOR"));
    f->addNumber(QStringLiteral("ALPHA"), {}, QStringLiteral("%"));
    f->addBool(QStringLiteral("AUTO_FADING"));
    f->addLayerSet(QStringLiteral("LAYER"));
    f->addLayerSet(QStringLiteral("LIGHTS"));
    f->addNote(QObject::tr("In Modern scenes the shadow maps use only Lights."));
}

void buildShadowReceiver(FormPage *page)
{
    EditorForm *f = page->form();
    f->addNumber(QStringLiteral("ALPHA"), {}, QStringLiteral("%"));
    f->addNumber(QStringLiteral("KEY_VALUE"), {}, QStringLiteral("%"));
    f->addBool(QStringLiteral("CLIPPING"));
    f->addBool(QStringLiteral("CULLING"));
    f->addBool(QStringLiteral("SHOW"));
    f->addBool(QStringLiteral("DRAW_KEY"));
    f->addLayerSet(QStringLiteral("LAYER"));
}

void buildLightLayer(FormPage *page)
{
    EditorForm *f = page->form();
    f->addNumber(QStringLiteral("MASK"));
    f->addNote(QObject::tr("Bit n lights the container with the lights of LAYER n (counted from 0)."));
}

void buildMasking(FormPage *page)
{
    EditorForm *f = page->form();
    f->addNumber(QStringLiteral("TONEMAP"));
    f->addNumber(QStringLiteral("GAMMA"));
}

// B4f global built-ins (specs/plugins/b4f.md PB4F§1–§10).
void buildGlow(FormPage *page)
{
    EditorForm *f = page->form();
    f->addNumber(QStringLiteral("BLUR_WIDTH"));
    f->addNumber(QStringLiteral("STRENGTH"));
    f->addNumber(QStringLiteral("OBJECT_STRENGTH"));
    f->addBool(QStringLiteral("USE_COLOR"));
    f->addColor(QStringLiteral("COLOR*DIFFUSE"));
    f->addBool(QStringLiteral("DRAW_TEXTURE"));
    f->addNumber(QStringLiteral("TEXTURE_UNIT"));
    f->addBool(QStringLiteral("TEXTURED"));
    f->addNote(QObject::tr("Drawn in Legacy scenes only."));
}

void buildClipperTarget(FormPage *page)
{
    EditorForm *f = page->form();
    f->addLayerSet(QStringLiteral("PLANES"), {}, 6);
    f->addNote(QObject::tr("The planes are set up in Scene Settings → Clipper."));
}

void buildLookAt(FormPage *page)
{
    EditorForm *f = page->form();
    f->addCombo(QStringLiteral("AUTO_ROTATION"));
    f->addCombo(QStringLiteral("BILLBOARD_AXIS"));
    f->addBool(QStringLiteral("BILLBOARD_KEEP_SIZE"));
}

void buildZSort(FormPage *page)
{
    page->form()->addNote(QObject::tr("The sub-containers are drawn in tree order."));
}

void buildWindowMask(FormPage *page)
{
    EditorForm *f = page->form();
    f->addFloats(QStringLiteral("POSITION"), {QStringLiteral("X"), QStringLiteral("Y")});
    f->addFloats(QStringLiteral("SIZE"), {QStringLiteral("W"), QStringLiteral("H")});
    f->addBool(QStringLiteral("TRACK*ACTIVE"));
    f->addSlot(QStringLiteral("TRACK*OBJECT"), AssetSlot::Accept::Container);
    f->addCombo(QStringLiteral("TRACK*OBJECT_ORIGIN"));
    f->addNote(QObject::tr("Position and size in % of the output, (0, 0) top-left."));
}

void buildInstancing(FormPage *page)
{
    EditorForm *f = page->form();
    f->addSlot(QStringLiteral("PRODUCER*TRACK*OBJECT"), AssetSlot::Accept::Container);
    f->addBool(QStringLiteral("PRODUCER*TRACK*OBJECT*ACTIVE"));
    f->addNote(QObject::tr("Stored only: OBC draws no instances yet."));
}

void buildInstancingProducer(FormPage *page)
{
    page->form()->addNote(QObject::tr("Stored only: OBC draws no instances yet."));
}

void buildProjector(FormPage *page)
{
    EditorForm *f = page->form();
    f->addNumber(QStringLiteral("FOVY"), {}, QStringLiteral("°"));
    f->addLayerSet(QStringLiteral("LAYER"));
    f->addBool(QStringLiteral("SHOW"));
    f->addFloats(QStringLiteral("TEX_BIAS"), {QStringLiteral("S"), QStringLiteral("T"), QStringLiteral("R"), QStringLiteral("Q")});
    f->addFloats(QStringLiteral("TEX_SCALE"), {QStringLiteral("S"), QStringLiteral("T"), QStringLiteral("R"), QStringLiteral("Q")});
    f->addNote(QObject::tr("Projects the container's texture onto Projector Targets (Legacy scenes)."));
}

void buildProjectionTarget(FormPage *page)
{
    EditorForm *f = page->form();
    f->addBool(QStringLiteral("APPLY_MATERIAL"));
    f->addLayerSet(QStringLiteral("LAYER"));
}

void buildVirtualWindow(FormPage *page)
{
    EditorForm *f = page->form();
    f->addCombo(QStringLiteral("PROJECTION_SOURCE"));
    f->addNumber(QStringLiteral("CAMERA"));
    f->addNumber(QStringLiteral("SOFT_BORDER"), {}, QStringLiteral("%"));
    f->addFloats(QStringLiteral("SCREEN*POSITION"), {QStringLiteral("X"), QStringLiteral("Y")});
    f->addFloats(QStringLiteral("SCREEN*DIMENSION"), {QStringLiteral("W"), QStringLiteral("H")});
    for (const char *k : {"FALLBACK_TEXTURE*FILTER_MIN", "FALLBACK_TEXTURE*FILTER_MAG", "FALLBACK_TEXTURE*FILTER_MIP",
                          "FALLBACK_TEXTURE*WRAP_U", "FALLBACK_TEXTURE*WRAP_V"})
        f->addCombo(QString::fromLatin1(k));
    f->addNumber(QStringLiteral("FALLBACK_TEXTURE*ANISOTROPIC"));
    f->addNote(QObject::tr("Kept with the scene: OBC does not render GFX channels, so the window shows nothing yet."));
}

// Texture Slot (specs/plugins/ts.md PTS§8.4): a name field with "+", then the
// slots in reverse stored order (the last created on top, PTS§2) with up /
// down / trash (the OBC extensions SLOTS*<name> MOVE, SLOTS DELETE, PTS§8.2)
// and per slot its fields. No rename (the guide). The slot list is read with
// SLOTS GET; when it changes, the per-slot fields and forms are rebuilt.
class TextureSlotList : public QWidget
{
public:
    TextureSlotList(FormPage *page, QWidget *parent) : QWidget(parent), m_page(page)
    {
        m_layout = new QVBoxLayout(this);
        m_layout->setContentsMargins(0, 0, 0, 0);
        m_layout->setSpacing(6);
        connect(page->model(), &PropertyModel::refreshed, this, [this] { sync(); });
    }
    const QStringList &names() const { return m_names; }

    // Commands for every target, one undo step.
    void run(const QString &label, const std::function<QString(const QString &container)> &command)
    {
        QStringList locs, cmds;
        for (const Target &t : m_page->targets()) {
            locs << t.container;
            cmds << command(t.container);
        }
        m_page->model()->runBracket(label, locs, cmds);
    }

private:
    void sync()
    {
        const FieldValue v = m_page->model()->value(QStringLiteral("SLOTS"));
        const QStringList names = v.mixed ? QStringList() : props::parseSlotNames(v.value.toString());
        if (names == m_names && m_built)
            return;
        m_names = names;
        m_built = true;
        rebuild(v.mixed);
    }
    void rebuild(bool mixed)
    {
        PropertyModel *m = m_page->model();
        if (m_body) {
            m_body->hide();
            m_body->deleteLater();
        }
        m_body = new QWidget(this);
        m_layout->addWidget(m_body);
        auto *lay = new QVBoxLayout(m_body);
        lay->setContentsMargins(0, 0, 0, 0);
        lay->setSpacing(6);
        QList<FieldDef> fields = props::textureSlotFields();
        for (const QString &n : std::as_const(m_names))
            fields << props::textureSlotFields(n);
        m->setFields(fields);
        if (mixed)
            lay->addWidget(new QLabel(QObject::tr("The selected containers have different slots."), m_body));
        const bool single = m_page->targets().size() == 1;
        for (qsizetype i = m_names.size() - 1; i >= 0; --i) {
            const QString name = m_names[i];
            auto *head = new QWidget(m_body);
            auto *h = new QHBoxLayout(head);
            h->setContentsMargins(0, 0, 0, 0);
            h->addWidget(subHeading(name, head), 1);
            auto button = [&](const QString &text, const QString &tip, bool enabled) {
                auto *b = new QToolButton(head);
                b->setText(text);
                b->setToolTip(tip);
                b->setEnabled(enabled);
                h->addWidget(b);
                return b;
            };
            // Up in the list = later in the stored order (applied after, PTS§5).
            QToolButton *up = button(QStringLiteral("\u25B2"), QObject::tr("Move up"), i + 1 < m_names.size());
            QToolButton *down = button(QStringLiteral("\u25BC"), QObject::tr("Move down"), i > 0);
            QToolButton *trash = button(QStringLiteral("\u2715"), QObject::tr("Delete slot"), true);
            const QString slot = QStringLiteral("*TEXTURE_SLOT_PLUGIN*SLOTS*") + name;
            connect(up, &QToolButton::clicked, this, [this, slot] {
                run(QObject::tr("Move Texture Slot"), [slot](const QString &c) { return c + slot + QStringLiteral(" MOVE UP"); });
            });
            connect(down, &QToolButton::clicked, this, [this, slot] {
                run(QObject::tr("Move Texture Slot"), [slot](const QString &c) { return c + slot + QStringLiteral(" MOVE DOWN"); });
            });
            connect(trash, &QToolButton::clicked, this, [this, name] {
                run(QObject::tr("Delete Texture Slot"),
                    [name](const QString &c) { return c + QStringLiteral("*TEXTURE_SLOT_PLUGIN*SLOTS DELETE ") + name; });
            });
            lay->addWidget(head);
            auto *f = new EditorForm(m, editorKindName(EditorKind::TextureSlot) + u'/' + name, m_body);
            buildSlot(f, QStringLiteral("SLOTS*$") + name + u'*', single);
            lay->addWidget(f);
        }
        QMetaObject::invokeMethod(m, &PropertyModel::refresh, Qt::QueuedConnection);
    }
    void buildSlot(EditorForm *f, const QString &p, bool single)
    {
        f->addBool(p + QStringLiteral("SRGB"));
        f->beginSection(QObject::tr("Blend Settings"));
        f->addCombo(p + QStringLiteral("TARGET"));
        f->addCombo(p + QStringLiteral("BLEND_MODE_COLOR"));
        if (QComboBox *cb = f->combo(p + QStringLiteral("BLEND_MODE_COLOR"))) {
            // The guide's groups (Basic, Lightening, Darkening, Contrast, Inversion, Decal).
            const QList<int> groups = props::textureSlotColorGroups();
            for (qsizetype g = groups.size() - 1; g >= 0; --g)
                cb->insertSeparator(groups[g]);
        }
        f->addCombo(p + QStringLiteral("BLEND_MODE_ALPHA"));
        f->addNumber(p + QStringLiteral("BLEND_FACTOR"));
        f->addBool(p + QStringLiteral("PREMULTIPLY_ALPHA"));
        f->endSection();
        f->beginSection(QObject::tr("Swizzle"), true);
        f->addBool(p + QStringLiteral("AUTO_SWIZZLE"));
        for (const char *c : {"R", "G", "B", "A"}) {
            QWidget *row = f->addCombo(p + QStringLiteral("SWIZZLE_") + QLatin1String(c));
            f->enableWhen(row, [this, p] { return !m_page->boolValue(p + QStringLiteral("AUTO_SWIZZLE")); });
        }
        f->endSection();
        f->beginSection(QObject::tr("Texture Coordinates"), true);
        f->addCombo(p + QStringLiteral("TEXTURE_GEN"));
        const QStringList uv{QStringLiteral("U"), QStringLiteral("V")};
        f->addFloats(p + QStringLiteral("OFFSET_UV"), uv);
        f->addFloats(p + QStringLiteral("POSITION_UV"), uv);
        f->addFloats(p + QStringLiteral("SCALE_UV"), uv);
        f->addNumber(p + QStringLiteral("ANGLE_UV"), {}, QStringLiteral("°"));
        f->addFloats(p + QStringLiteral("POST_ROTATION_SCALE_UV"), uv);
        f->addBool(p + QStringLiteral("UV_PRESERVE_TEXTURE_ASPECT"));
        f->endSection();
        QWidget *image = f->addSlot(p + QStringLiteral("TEXTURE"), AssetSlot::Accept::Image, QObject::tr("Image"));
        if (auto *slot = image->findChild<AssetSlot *>())
            slot->setAcceptMediaChannels(false); // the plugin's slots take hub images only (not measured with channels)
        if (!single)
            image->setEnabled(false); // no image slots with several containers (ui §1.3)
        // The sampler behind the "gear" (collapsed), as the material slots (ui §6.2).
        f->beginSection(QObject::tr("Sampler"), true);
        f->addCombo(p + QStringLiteral("TEXTURE*WRAP_U"));
        f->addCombo(p + QStringLiteral("TEXTURE*WRAP_V"));
        f->addCombo(p + QStringLiteral("TEXTURE*FILTER_MIN"));
        f->addCombo(p + QStringLiteral("TEXTURE*FILTER_MAG"));
        f->addCombo(p + QStringLiteral("TEXTURE*FILTER_MIP"));
        f->addNumber(p + QStringLiteral("TEXTURE*ANISOTROPIC"));
        f->endSection();
        f->updateFromModel();
    }

    FormPage *m_page;
    QVBoxLayout *m_layout = nullptr;
    QWidget *m_body = nullptr;
    QStringList m_names;
    bool m_built = false;
};

void buildTextureSlot(FormPage *page)
{
    EditorForm *f = page->form();
    auto *row = new QWidget(f);
    auto *h = new QHBoxLayout(row);
    h->setContentsMargins(0, 0, 0, 0);
    auto *name = new QLineEdit(row);
    name->setObjectName(QStringLiteral("textureSlotName"));
    name->setPlaceholderText(QObject::tr("Slot name"));
    auto *add = new QToolButton(row);
    add->setObjectName(QStringLiteral("textureSlotAdd"));
    add->setText(QStringLiteral("+"));
    add->setToolTip(QObject::tr("Add a slot (on top)"));
    h->addWidget(name, 1);
    h->addWidget(add);
    f->addWidgetRow(QObject::tr("Name"), row);
    auto *list = new TextureSlotList(page, f);
    list->setObjectName(QStringLiteral("textureSlotList"));
    f->currentLayout()->addWidget(list);
    auto create = [page, list, name] {
        const QString n = name->text().trimmed();
        if (n.isEmpty())
            return;
        if (list->names().contains(n)) {
            emit page->statusMessage(QObject::tr("%1 already exist!").arg(n)); // the engine's refusal (PTS§2)
            return;
        }
        list->run(QObject::tr("Add Texture Slot"),
                  [n](const QString &c) { return c + QStringLiteral("*TEXTURE_SLOT_PLUGIN*SLOTS CREATE ") + n; });
        name->clear();
    };
    QObject::connect(add, &QToolButton::clicked, list, create);
    QObject::connect(name, &QLineEdit::returnPressed, list, create);
}

// Extrude (specs/plugins/b4a.md PB4A§1.2): the EXTRUSION built-in.
void buildExtrusion(FormPage *page, bool classic)
{
    EditorForm *f = page->form();
    if (!classic)
        f->addNote(QObject::tr("OBC extension: Extrusion also works in Modern scenes."));
    f->beginSection(QObject::tr("Extrusion"));
    f->addNumber(QStringLiteral("PATH*DEPTH"));
    f->addBool(QStringLiteral("BACKFACE"));
    f->addNumber(QStringLiteral("SHADING_ANGLE"), {}, QStringLiteral("°"));
    f->addBool(QStringLiteral("MODE"));
    f->endSection();
    f->beginSection(QObject::tr("Bevel"));
    f->addNumber(QStringLiteral("BSIZE"));
    f->addCombo(QStringLiteral("BTYPE"));
    f->addNumber(QStringLiteral("BCLOSENESS"));
    f->addBool(QStringLiteral("BBACK"));
    f->endSection();
    f->beginSection(QObject::tr("Colors"));
    f->addBool(QStringLiteral("USE_COLOR_PER_VERTEX"));
    f->addColor(QStringLiteral("FRONT*COLOR"));
    f->addColor(QStringLiteral("SIDE*COLOR"));
    f->addColor(QStringLiteral("BACK*COLOR"));
    f->endSection();
}

void buildExpert(FormPage *page, bool classic)
{
    EditorForm *f = page->form();
    f->beginSection(QObject::tr("Draw Options"));
    f->addCombo(QStringLiteral("DRAW_MODE"));
    f->addNumber(QStringLiteral("WIREFRAME_WIDTH"));
    f->addBool(QStringLiteral("BACKSIDE"));
    f->addBool(QStringLiteral("TWOSIDED_LIGHTING"));
    f->addBool(QStringLiteral("TRANSPARENT_MULTISAMPLE_MASK"));
    if (classic) {
        f->addBool(QStringLiteral("LINE_ANTIA"));
        f->addBool(QStringLiteral("EXACT_PICKING"));
        f->addBool(QStringLiteral("SEPARATE_SPECULAR"));
        f->addSegmented(QStringLiteral("SHADE_MODEL"));
        f->addCombo(QStringLiteral("TRANSPARENCY_MODE"));
    }
    f->endSection();
    f->beginSection(QObject::tr("Depth Options"));
    f->addBool(QStringLiteral("ZBUFFER_DRAW"));
    f->addBool(QStringLiteral("ZBUFFER_READ"));
    f->endSection();
    if (!classic) {
        f->beginSection(QObject::tr("GBuffer Options"));
        f->addBool(QStringLiteral("GBUFFER_WRITE_ENABLED"));
        f->endSection();
    }
    f->beginSection(QObject::tr("Blending Options"));
    f->addBool(QStringLiteral("BLENDING_ENABLED"));
    QWidget *rm = f->addCombo(QStringLiteral("RENDER_MODE"));
    f->enableWhen(rm, [page] { return page->boolValue(QStringLiteral("BLENDING_ENABLED")); });
    f->endSection();
    f->addSegmented(QStringLiteral("MIRROR"));
    // Only "Any" (-1) is mapped; Main / Back / Front numbering is unknown (M4-G9).
    f->addCombo(QStringLiteral("DRAW_LAYER"));
}

void buildClassicMaterial(FormPage *page)
{
    EditorForm *f = page->form();
    PropertyModel *m = page->model();
    // A flat preview swatch (diffuse + ambient) at the top right.
    auto *swatch = new QLabel(f);
    swatch->setFixedSize(48, 48);
    auto *top = new QHBoxLayout;
    top->addStretch(1);
    top->addWidget(swatch);
    f->currentLayout()->addLayout(top);
    f->onUpdate([m, swatch] {
        const QList<double> d = m->value(QStringLiteral("DIFFUSE")).value.value<QList<double>>();
        const QList<double> a = m->value(QStringLiteral("AMBIENT")).value.value<QList<double>>();
        QPixmap pm(48, 48);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        QRadialGradient g(QPointF(18, 16), 30);
        auto col = [](const QList<double> &c, double k) {
            return QColor::fromRgbF(float(std::clamp(c.value(0) * k, 0.0, 1.0)),
                                    float(std::clamp(c.value(1) * k, 0.0, 1.0)),
                                    float(std::clamp(c.value(2) * k, 0.0, 1.0)));
        };
        g.setColorAt(0, col(d, 1.2));
        g.setColorAt(1, col(a, 1.0));
        p.setBrush(g);
        p.setPen(Qt::NoPen);
        p.drawEllipse(QRectF(3, 3, 42, 42));
        swatch->setPixmap(pm);
    });
    for (const char *k : {"AMBIENT", "DIFFUSE", "SPECULAR", "EMISSION"})
        f->addColor(QString::fromLatin1(k));
    f->addNumber(QStringLiteral("SHININESS"));
    f->addNumber(QStringLiteral("ALPHA"), {}, QStringLiteral("%"));
    f->addBool(QStringLiteral("ENLIGHTED"));
}

void buildV4Material(FormPage *page, bool pbr)
{
    EditorForm *f = page->form();
    PropertyModel *m = page->model();
    const bool single = page->targets().size() == 1;

    // The engine's preview of the definition (render/mt.md PMT§5.6): 128 × 128
    // over the binary port, fetched again when ICON_CHANGED names it.
    if (EngineIconCache *icons = EngineIconCache::shared(); icons && single) {
        auto *preview = new QLabel(f);
        preview->setFixedSize(128, 128);
        preview->setToolTip(QObject::tr("Material preview"));
        auto *top = new QHBoxLayout;
        top->addStretch(1);
        top->addWidget(preview);
        f->currentLayout()->addLayout(top);
        const QString key = page->targets().first().container + QStringLiteral("*MATERIAL_DEFINITION");
        auto show = [icons, preview, key] {
            const QPixmap pm = icons->get(key, 128);
            if (!pm.isNull())
                preview->setPixmap(pm);
        };
        QObject::connect(icons, &EngineIconCache::updated, preview, show);
        show();
    }

    Section *ref = f->beginSection(QObject::tr("Reference"));
    QCheckBox *refSwitch = ref->addSwitch();
    refSwitch->setEnabled(false); // read-only in M4
    refSwitch->setToolTip(QObject::tr("Linked to an asset-server material (read-only)"));
    f->onUpdate([m, refSwitch] {
        const QString p = m->value(QStringLiteral("POOL_LOCATION")).value.toString().trimmed();
        refSwitch->setChecked(!p.isEmpty() && p != QLatin1String("0"));
    });
    f->addReadOnly(QStringLiteral("OBJECT_TYPE"), QObject::tr("Type"));
    // The original's Save Changes button is left out (OBC: removed, user decision 2026-11-20).
    f->endSection();

    f->beginSection(QObject::tr("Texture Settings"));
    const QStringList maps = pbr ? pbrMaps() : phongMaps();
    for (const QString &map : maps) {
        f->currentLayout()->addWidget(subHeading(mapLabel(map), f));
        QWidget *slotRow = f->addSlot(map, AssetSlot::Accept::Image, QObject::tr("Image"));
        if (!single)
            slotRow->setEnabled(false); // no image slots with several containers (ui §1.3)
        // Map value widgets (ui §6.2 table).
        if (map == QLatin1String("COLOR")) {
            f->addColor(QStringLiteral("BASE_COLOR"), QObject::tr("Color"));
            f->addBool(QStringLiteral("BASE_COLOR_SRGB"));
        } else if (!pbr && (map == QLatin1String("AMBIENT") || map == QLatin1String("DIFFUSE")
                            || map == QLatin1String("SPECULAR") || map == QLatin1String("EMISSIVE"))) {
            f->addColor(map + QStringLiteral("_COLOR"), QObject::tr("Color"));
            f->addNumber(map + QStringLiteral("_INTENSITY"), QObject::tr("Intensity"));
        } else if (pbr && map == QLatin1String("EMISSIVE")) {
            f->addColor(QStringLiteral("EMISSIVE_COLOR"), QObject::tr("Color"));
            f->addNumber(QStringLiteral("EMISSIVE_INTENSITY"), QObject::tr("Intensity"));
        } else if (map == QLatin1String("NORMAL")) {
            f->addNumber(QStringLiteral("NORMAL_MAP_INTENSITY"), QObject::tr("Intensity"));
        } else if (map == QLatin1String("ROUGHNESS")) {
            f->addNumber(QStringLiteral("ROUGHNESS_FACTOR"));
        } else if (map == QLatin1String("METALLIC")) {
            f->addNumber(QStringLiteral("METALLIC_FACTOR"));
        } else if (map == QLatin1String("HEIGHT")) {
            f->addNumber(QStringLiteral("DEPTH"));
        } else if (map == QLatin1String("ENVIRONMENT")) {
            f->addNumber(QStringLiteral("ENVIRONMENT_ROTATION"), QObject::tr("Rotation"));
            f->addNumber(QStringLiteral("ENVIRONMENT_INTENSITY"), QObject::tr("Intensity"));
        }
        // The sampler fields behind the "gear" (collapsed).
        f->beginSection(mapLabel(map) + QObject::tr(" Sampler"), true);
        const QString p = map + u'*';
        f->addCombo(p + QStringLiteral("WRAP_U"), QObject::tr("Wrap U"));
        f->addCombo(p + QStringLiteral("WRAP_V"), QObject::tr("Wrap V"));
        f->addCombo(p + QStringLiteral("ANISOTROPIC"), QObject::tr("Anisotropic"));
        f->addCombo(p + QStringLiteral("FILTER_MIN"), QObject::tr("Filter Min"));
        f->addCombo(p + QStringLiteral("FILTER_MAG"), QObject::tr("Filter Mag"));
        f->addCombo(p + QStringLiteral("FILTER_MIP"), QObject::tr("Filter Mip"));
        QWidget *border = f->addColor(p + QStringLiteral("BORDER_COLOR"), QObject::tr("Border Color"));
        f->showWhen(border, [page, p] {
            return page->enumValue(p + QStringLiteral("WRAP_U")) == QLatin1String("CLAMP_TO_BORDER")
                   || page->enumValue(p + QStringLiteral("WRAP_V")) == QLatin1String("CLAMP_TO_BORDER");
        });
        f->endSection();
    }
    f->endSection();

    f->beginSection(QObject::tr("Texture Coordinates"), true);
    f->addCombo(QStringLiteral("TEX_GEN_MODE"));
    f->addNumber(QStringLiteral("ANGLE_UV"));
    for (const char *k : {"AXIS_ROTATION_UV*U", "AXIS_ROTATION_UV*V"}) {
        QWidget *r = f->addNumber(QString::fromLatin1(k));
        f->showWhen(r, [page] { return page->enumValue(QStringLiteral("TEX_GEN_MODE")) == QLatin1String("LINEAR"); });
    }
    const QStringList uv{QStringLiteral("U"), QStringLiteral("V")};
    for (const char *k : {"POSITION_UV", "OFFSET_UV", "UV_ROTATION_PIVOT", "POST_ROTATION_SCALE_UV",
                          "UV_POST_ROTATION_SCALING_PIVOT", "SCALE_UV", "UV_SCALING_PIVOT"})
        f->addFloats(QString::fromLatin1(k), uv);
    QWidget *aspect = f->addBool(QStringLiteral("UV_PRESERVE_TEXTURE_ASPECT"));
    f->showWhen(aspect, [page] {
        const QString g = page->enumValue(QStringLiteral("TEX_GEN_MODE"));
        return g == QLatin1String("LINEAR") || g == QLatin1String("REFLECTION");
    });
    if (pbr)
        f->addFloats(QStringLiteral("TILING"), uv);
    f->endSection();

    f->beginSection(QObject::tr("Material Settings"));
    f->currentLayout()->addWidget(subHeading(QObject::tr("General"), f));
    f->addCombo(QStringLiteral("RENDERING_METHOD"));
    f->addBool(QStringLiteral("PREMULTIPLY_ALPHA"));
    f->addBool(QStringLiteral("ALPHA_MASK*ENABLED"));
    f->addNumber(QStringLiteral("ALPHA_MASK*THRESHOLD"));
    if (!pbr) {
        f->addBool(QStringLiteral("LIT"));
        QWidget *shadows = f->addBool(QStringLiteral("UNLIT_SHADOWS"));
        f->enableWhen(shadows, [page] { return !page->boolValue(QStringLiteral("LIT")); });
        f->addNumber(QStringLiteral("SHININESS"));
        f->addBool(QStringLiteral("REFLECTIVE"));
        f->addNumber(QStringLiteral("REFLECTIVITY"));
    } else {
        f->addBool(QStringLiteral("REFLECTIVE"));
        f->addNumber(QStringLiteral("REFRACTIVE_INDEX"));
        f->addNumber(QStringLiteral("ALPHA_FRESNEL_POWER"));
        f->addFloats(QStringLiteral("ALPHA_FRESNEL_RANGE"), {QObject::tr("Min"), QObject::tr("Max")});
        f->addNumber(QStringLiteral("SAA_SCALE"));
        f->addNumber(QStringLiteral("SAA_EXPONENT"));
        f->addNumber(QStringLiteral("SAA_BIAS"));
        f->addNumber(QStringLiteral("SHADING_RATE"));
    }
    f->endSection();
}

// The Invisible material page (specs/plugins/im.md PIM§7.5): Reflective,
// Roughness, Shadow Color; each edit one SET (one undo step).
void buildInvisibleMaterial(FormPage *page)
{
    EditorForm *f = page->form();
    f->beginSection(QObject::tr("Reference"));
    f->addReadOnly(QStringLiteral("OBJECT_TYPE"), QObject::tr("Type"));
    f->endSection();
    f->beginSection(QObject::tr("Material Settings"));
    f->addBool(QStringLiteral("REFLECTIVE"));
    f->addNumber(QStringLiteral("ROUGHNESS"));
    f->addColor(QStringLiteral("SHADOW_COLOR"));
    f->endSection();
}

void buildTexture(FormPage *page)
{
    EditorForm *f = page->form();
    const bool single = page->targets().size() == 1;
    f->beginSection(QObject::tr("Image"));
    QWidget *img = f->addSlot(QStringLiteral("IMAGE"), AssetSlot::Accept::Image, QObject::tr("Default Image"));
    QWidget *img2 = f->addSlot(QStringLiteral("IMAGE2"), AssetSlot::Accept::Image, QObject::tr("Alpha Image"));
    img->setEnabled(single);
    img2->setEnabled(single);
    f->addReadOnly(QStringLiteral("INFO"), QObject::tr("Size"));
    f->addSegmented(QStringLiteral("COMBINE"));
    QWidget *blend = f->addNumber(QStringLiteral("BLEND_VALUE"), {}, QStringLiteral("%"));
    f->enableWhen(blend, [page] { return page->enumValue(QStringLiteral("COMBINE")) == QLatin1String("BLEND"); });
    f->addCombo(QStringLiteral("WRAP"));
    f->addCombo(QStringLiteral("DISPLAY_COMPONENT"));
    f->addColor(QStringLiteral("CONSTANT_COLOR"));
    // The original's Combine and Save button is left out (OBC: removed, user decision 2026-11-20).
    f->endSection();

    f->beginSection(QObject::tr("Transformation"));
    f->addNumberRow(QObject::tr("Position"), {QStringLiteral("POSITION*X"), QStringLiteral("POSITION*Y")},
                    {QStringLiteral("X"), QStringLiteral("Y")});
    {
        // Center X with [L C R], Y with [B C T]: -0.5 / 0 / 0.5 ([I] ui §6.3).
        auto *c = new QWidget(f);
        auto *h = new QHBoxLayout(c);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(2);
        const char *axisKeys[2] = {"CENTER*X", "CENTER*Y"};
        const char *letters[2][3] = {{"L", "C", "R"}, {"B", "C", "T"}};
        for (int a = 0; a < 2; ++a) {
            const QString key = QString::fromLatin1(axisKeys[a]);
            const QString axis = a == 0 ? QStringLiteral("X") : QStringLiteral("Y");
            h->addWidget(f->axisLabel(axis, key, c, QStringLiteral("Reset Center ") + axis));
            h->addWidget(f->boundNumber(key, c), 1);
            for (int w = 0; w < 3; ++w) {
                auto *b = miniButton(c, QString::fromLatin1(letters[a][w]), QString());
                h->addWidget(b);
                QObject::connect(b, &QToolButton::clicked, page, [f, key, w] { f->commitValue(key, (w - 1) * 0.5); });
            }
        }
        f->addCustomRow(QObject::tr("Center"), c, {QStringLiteral("CENTER*X"), QStringLiteral("CENTER*Y")},
                        QStringLiteral("CENTER*X"));
    }
    f->addNumberRow(QObject::tr("Rotation"),
                    {QStringLiteral("ROTATION*X"), QStringLiteral("ROTATION*Y"), QStringLiteral("ROTATION*Z")},
                    {QStringLiteral("X"), QStringLiteral("Y"), QStringLiteral("Z")});
    f->addNumberRow(QObject::tr("Scaling"), {QStringLiteral("SCALING*X"), QStringLiteral("SCALING*Y")},
                    {QStringLiteral("X"), QStringLiteral("Y")});
    f->endSection();

    f->beginSection(QObject::tr("Mapping"));
    f->addCombo(QStringLiteral("MAPPING"), QObject::tr("Mode"));
    const QStringList xyz{QStringLiteral("X"), QStringLiteral("Y"), QStringLiteral("Z")};
    for (const char *k : {"GENMAP_POSITION", "GENMAP_ROTATION"}) {
        QWidget *r = f->addFloats(QString::fromLatin1(k), xyz);
        f->enableWhen(r, [page] {
            const QString mm = page->enumValue(QStringLiteral("MAPPING"));
            return mm == QLatin1String("SPHERIC") || mm == QLatin1String("CYLINDRIC");
        });
    }
    f->endSection();

    f->beginSection(QObject::tr("Multitexturing"));
    f->addNumber(QStringLiteral("TEXTURE_UNIT"));
    f->addBool(QStringLiteral("INHERITABLE"));
    f->endSection();

    f->beginSection(QObject::tr("Quality"));
    f->addCombo(QStringLiteral("QUALITY"), QObject::tr("Mode"));
    auto mip = [page] { return page->enumValue(QStringLiteral("QUALITY")) == QLatin1String("MIPMAP"); };
    f->enableWhen(f->addNumber(QStringLiteral("EFFECT_VALUE")), mip);
    f->enableWhen(f->addNumber(QStringLiteral("SHARPEN_VALUE")), mip);
    f->enableWhen(f->addSegmented(QStringLiteral("EFFECT_TYPE")), mip);
    f->addCombo(QStringLiteral("ANISOTROPY"));
    f->addCombo(QStringLiteral("COMPRESSION"));
    f->endSection();

    f->beginSection(QObject::tr("Environment"));
    f->addCombo(QStringLiteral("ENVIRONMENT"), QObject::tr("Mode"));
    auto interp = [page] { return page->enumValue(QStringLiteral("ENVIRONMENT")) == QLatin1String("INTERPOLATE"); };
    f->enableWhen(f->addNumber(QStringLiteral("BLEND_FACTOR")), interp);
    f->enableWhen(f->addCombo(QStringLiteral("SOURCE_UNIT")), interp);
    f->endSection();

    f->beginSection(QObject::tr("Stereo"), true);
    f->addCombo(QStringLiteral("STEREO_MODE"), QObject::tr("Mode"));
    f->endSection();
}

void buildLightV4(FormPage *page)
{
    EditorForm *f = page->form();
    PropertyModel *m = page->model();
    const pv::EnumItems classes = enums::v4LightClass();
    QStringList labels;
    for (const pv::EnumItem &it : classes)
        labels << it.label;
    auto *type = new Segmented(labels, f);
    for (int i = 0; i < type->count(); ++i)
        type->setItemToolTip(i, QObject::tr("Changing the type resets the light's settings"));
    f->addWidgetRow(QObject::tr("Light Type"), type);
    QObject::connect(type, &Segmented::activated, page, [page, m, classes](int i) {
        const QString cls = classes.value(i).name;
        if (cls.isEmpty() || page->enumValue(QStringLiteral("OBJECT_TYPE")).trimmed() == cls)
            return;
        // LIGHT CREATE replaces the light; every field returns to its default (P§8.2).
        QStringList locs, cmds;
        for (const Target &t : page->targets()) {
            locs << t.container;
            cmds << t.container + QStringLiteral("*LIGHT CREATE ") + cls;
        }
        m->runBracket(QStringLiteral("Change Light Type"), locs, cmds);
    });
    f->onUpdate([m, type, classes] {
        const FieldValue v = m->value(QStringLiteral("OBJECT_TYPE"));
        type->setCurrent(v.mixed ? -1 : pv::enumIndex(classes, v.value.toString().trimmed()));
    });
    auto cls = [page] { return page->enumValue(QStringLiteral("OBJECT_TYPE")).trimmed(); };
    f->addColor(QStringLiteral("COLOR"));
    f->addNumber(QStringLiteral("INTENSITY"));
    f->addNumber(QStringLiteral("DIFFUSE_INTENSITY"));
    QWidget *spec = f->addNumber(QStringLiteral("SPECULAR_INTENSITY"));
    f->showWhen(spec, [cls] { return cls() != QLatin1String("AreaLight"); });
    f->addNumber(QStringLiteral("RADIUS"));
    f->addNumber(QStringLiteral("OUTER_CONE_ANGLE"));
    f->addNumber(QStringLiteral("INNER_CONE_ANGLE"));
    // inner <= outer, both 0..180 (the engine does not enforce it, P§8.2).
    f->setWriteMapper([m](const QString &key, const QVariant &v) {
        QList<EditorForm::Write> out;
        if (key != QLatin1String("INNER_CONE_ANGLE") && key != QLatin1String("OUTER_CONE_ANGLE")) {
            out.append({key, v});
            return out;
        }
        for (const auto &w : coneWrites(key, v.toDouble(), m->value(QStringLiteral("INNER_CONE_ANGLE")).value.toDouble(),
                                        m->value(QStringLiteral("OUTER_CONE_ANGLE")).value.toDouble()))
            out.append({w.first, w.second});
        return out;
    });
    f->addNumber(QStringLiteral("LAYER"));
    f->addReadOnly(QStringLiteral("IES_TEXTURE"));
    Section *shadow = f->beginSection(QObject::tr("Shadow Settings"));
    f->addBool(QStringLiteral("SHADOW_ENABLED"));
    f->addNumber(QStringLiteral("SHADOW_POLYGON_OFFSET_FACTOR"));
    f->addNumber(QStringLiteral("SHADOW_POLYGON_OFFSET_UNITS"));
    f->addNumber(QStringLiteral("SHADOW_CASCADES"));
    f->addNumber(QStringLiteral("SHADOW_CASCADES_LAMBDA"));
    f->addBool(QStringLiteral("PURE_SHADOW_LIGHT"));
    f->addNumber(QStringLiteral("SHADOW_LIGHT_MASK"));
    f->endSection();
    f->onUpdate([shadow, cls] { shadow->setVisible(cls() != QLatin1String("AreaLight")); });
    // The original's Global Illumination section is left out: OBC has no GI (user decision
    // 2026-11-20); the GI* values stay stored with the light plugin.
    f->addBool(QStringLiteral("LTC_ENABLED"));
}

void buildTextV4(FormPage *page)
{
    buildTextV4Editor(page->form()); // TextV4Editor.cpp
}

} // namespace

// ---------------------------------------------------------------------------
// No-editor page

namespace {
class NonePage : public EditorPage
{
public:
    NonePage(const QString &typeId, QWidget *parent) : EditorPage(parent)
    {
        auto *l = new QVBoxLayout(this);
        auto *t = new QLabel(QObject::tr("No editor for %1 yet.").arg(typeId), this);
        t->setObjectName(QStringLiteral("placeholder"));
        t->setWordWrap(true);
        l->addWidget(t);
        l->addWidget(new QLabel(QObject::tr("Use the dot in the icon column to switch it on or off."), this));
        l->addStretch(1);
    }
    void refresh(bool) override {}
    bool isBusy() const override { return false; }
    QStringList watchedObjects() const override { return {}; }
    EditorKind kind() const override { return EditorKind::None; }
};
} // namespace

// ---------------------------------------------------------------------------
// Plugin page

PluginPage::PluginPage(PanelContext ctx, EditorKind kind, const QString &container, const QString &instance,
                       const QString &pluginId, QWidget *parent)
    : EditorPage(parent)
    , m_ctx(ctx)
    , m_kind(kind)
{
    init(container, instance, pluginId, false);
}

PluginPage::PluginPage(PanelContext ctx, ScriptParameters sp, const QString &owner, QWidget *parent)
    : EditorPage(parent)
    , m_ctx(ctx)
    , m_kind(EditorKind::Script)
    , m_owner(owner)
{
    // E§8.6: same grammar as plugin parameters, base #o*SCRIPT*INSTANCE.
    init(owner, owner + QStringLiteral("*SCRIPT*INSTANCE"), owner + QStringLiteral("*SCRIPT*PLUGIN"), true);
    if (sp.nameField) {
        // "Script Plugin Name:" spanning the page (VSG§3.7 [G]); it names
        // the stage actor and is saved.
        auto *row = new QWidget(this);
        auto *h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(4);
        h->addWidget(new QLabel(tr("Script Plugin Name:"), row));
        m_scriptName = new QLineEdit(row);
        m_scriptName->setObjectName(QStringLiteral("scriptPluginName"));
        h->addWidget(m_scriptName, 1);
        static_cast<QVBoxLayout *>(layout())->insertWidget(1, row);
        m_title->hide();
        CommandBackend *link = ctx.engine->link();
        connect(m_scriptName, &QLineEdit::editingFinished, this, [this, link] {
            const QString n = cmd::sanitizeName(m_scriptName->text());
            if (!link || n.isEmpty())
                return readScriptName();
            link->post(m_owner + QStringLiteral("*SCRIPT*PLUGIN*NAME SET ") + n);
            readScriptName();
        });
        readScriptName();
    }
}

void PluginPage::readScriptName()
{
    CommandBackend *link = m_ctx.engine->link();
    if (!m_scriptName || !link)
        return;
    QPointer<QLineEdit> le = m_scriptName;
    link->send(m_owner + QStringLiteral("*SCRIPT*PLUGIN*NAME GET"), this, [le](const EngineReply &r) {
        if (le && r.ok() && !le->hasFocus())
            le->setText(r.trimmed());
    });
}

void PluginPage::reloadDescriptors()
{
    m_pm->reloadClass();
}

void PluginPage::init(const QString &container, const QString &instance, const QString &pluginId, bool scriptMode)
{
    PanelContext ctx = m_ctx;
    const EditorKind kind = scriptMode ? EditorKind::GeometryPlugin : m_kind; // no Active box for scripts
    m_pm = new PluginEditorModel(ctx.engine->link(), this);
    m_pm->setScriptMode(scriptMode);
    m_pm->setInstance(container, instance, pluginId);
    SceneSession *session = ctx.engine->session();
    m_pm->setUndoStackRefresher([session] { session->refreshUndoStack(); });
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(4);
    m_header = new QWidget(this);
    auto *hl = new QHBoxLayout(m_header);
    hl->setContentsMargins(0, 0, 0, 0);
    m_title = new QLabel(m_pm->displayName(), m_header);
    m_title->setObjectName(QStringLiteral("pluginTitle"));
    m_title->setAlignment(Qt::AlignCenter);
    hl->addWidget(m_title, 1);
    if (kind == EditorKind::FunctionPlugin || kind == EditorKind::ShaderPlugin) { // FUNCTION*<N>*ACTIVE, SHADER*ACTIVE (0336)
        m_activeBox = new QCheckBox(tr("Active"), m_header);
        hl->addWidget(m_activeBox);
        connect(m_activeBox, &QCheckBox::clicked, this, [this](bool on) { m_pm->setActive(on); });
    }
    lay->addWidget(m_header);
    m_note = new QLabel(tr("Simplified editor: this plugin's own page is not available, its parameters are listed instead."), this);
    m_note->setObjectName(QStringLiteral("editorNote"));
    m_note->setWordWrap(true);
    m_note->hide();
    lay->addWidget(m_note);
    m_rowsHost = new QWidget(this);
    auto *rl = new QVBoxLayout(m_rowsHost);
    rl->setContentsMargins(0, 0, 0, 0);
    rl->setSpacing(3);
    lay->addWidget(m_rowsHost);
    lay->addStretch(1);
    connect(m_pm, &PluginEditorModel::refreshed, this, [this](bool structure) {
        m_title->setText(m_pm->displayName());
        // A custom page OBC lays out (tabs, curves, ramps) is not "simplified".
        m_note->setVisible(m_pm->isJavaScriptGui() && !props::pageLayout(m_pm->pluginId()));
        if (m_activeBox) {
            m_activeBox->setVisible(m_pm->hasActive());
            m_activeBox->setChecked(m_pm->active());
        }
        if (structure || m_rows.isEmpty())
            rebuild();
        else
            updateRows();
    });
    connect(m_pm, &PluginEditorModel::invoked, this, [this](const QString &name) {
        emit statusMessage(tr("%1: \"%2\" pressed").arg(m_pm->displayName(), name));
        // A function's button may rebuild its subtree or the stage (Toggle: switch, object
        // loading, default keys, delete_*; TL§6.3): both are read again (scene-tree T§5.1).
        if (m_ctx.engine && m_pm->instance().contains(QLatin1String("*FUNCTION*"))) {
            m_ctx.engine->session()->refresh();
            m_ctx.engine->stage()->scheduleRefresh();
        }
    });
    // Toggle's `object` loads a scene or geometry into the layer (TL§1.6): the same re-read.
    connect(m_pm, &PluginEditorModel::bracketClosed, this, [this] {
        if (m_ctx.engine && m_pm->pluginId().endsWith(QLatin1String("*FUNCTION*Toggle"))) {
            m_ctx.engine->session()->refresh();
            m_ctx.engine->stage()->scheduleRefresh();
        }
    });
    m_pm->open();
}

void PluginPage::refresh(bool poll)
{
    if (poll && isBusy())
        return;
    // The descriptor list can change at runtime: re-read it every 4th poll.
    const bool full = !poll || (m_pollCount++ % 4) == 0;
    m_pm->refresh(full);
    if (full)
        readScriptName();
}

bool PluginPage::isBusy() const
{
    if (m_pm->isRefreshing() || m_pm->gestureActive() || (m_scriptName && m_scriptName->hasFocus()))
        return true;
    for (const Row &r : m_rows)
        if (r.editing && r.editing())
            return true;
    return false;
}

NumberField *PluginPage::numberField(const QString &name) const
{
    return m_numbers.value(name);
}

void PluginPage::rebuild()
{
    for (Row &r : m_rows)
        if (r.row)
            r.row->deleteLater();
    m_rows.clear();
    m_numbers.clear();
    m_keyButtons.clear();
    auto *lay = static_cast<QVBoxLayout *>(m_rowsHost->layout());
    const auto &params = m_pm->params();
    if (!m_pm->classInfo().hasDescriptor && params.isEmpty()) {
        auto *l = new QLabel(tr("This plugin has no generated editor."), m_rowsHost);
        l->setObjectName(QStringLiteral("placeholder"));
        lay->addWidget(l);
        m_rows.append({QString(), l, nullptr, {}, {}});
        return;
    }
    // INFO entries go into a collapsed "Info" section at the end (ui §5).
    QList<int> infos;
    m_layout = m_kind == EditorKind::Script ? nullptr : props::pageLayout(m_pm->pluginId());
    QSet<QString> placed;
    if (m_layout && !m_layout->tabs.isEmpty()) {
        // The original's custom page (particles.md §6.2): the top block, then the tabs.
        auto add = [&](QVBoxLayout *into, const props::Item &item) {
            const int i = m_pm->indexOf(item.param);
            placed.insert(item.param);
            if (i < 0 || params[i].type == plugin::ParamType::Info || params[i].type == plugin::ParamType::Unsupported)
                return;
            if (QWidget *w = makeParamRow(i))
                into->addWidget(w);
        };
        for (const props::Item &item : m_layout->top)
            add(lay, item);
        auto *tabs = new QTabWidget(m_rowsHost);
        tabs->setObjectName(QStringLiteral("pluginTabs"));
        tabs->setDocumentMode(true);
        tabs->setUsesScrollButtons(true);
        for (const props::Tab &t : m_layout->tabs) {
            auto *page = new QWidget(tabs);
            auto *pl = new QVBoxLayout(page);
            pl->setContentsMargins(0, 6, 0, 0);
            pl->setSpacing(3);
            for (const props::Item &item : t.items)
                add(pl, item);
            pl->addStretch(1);
            tabs->addTab(page, t.title);
        }
        // The tab stays chosen across pages of the same class (as a collapsed section does).
        static QHash<QString, int> lastTab;
        const QString id = m_pm->pluginId();
        tabs->setCurrentIndex(std::clamp(lastTab.value(id, 0), 0, tabs->count() - 1));
        connect(tabs, &QTabWidget::currentChanged, tabs, [id](int i) { lastTab.insert(id, i); });
        lay->addWidget(tabs);
        m_rows.append({QString(), tabs, nullptr, {}, {}});
    }
    for (int i = 0; i < params.size(); ++i) {
        if (params[i].type == plugin::ParamType::Info) {
            infos << i;
            continue;
        }
        // Parameter kinds OBC has no editor for (LABEL, DATA, SUBSTANCE, IMAGE_EX, unknown) get no
        // row (OBC: removed, user decision 2026-11-20); their values stay with the plugin.
        if (params[i].type == plugin::ParamType::Unsupported)
            continue;
        // A tabbed page lists the parameters its layout does not place after the tabs (none today).
        if (placed.contains(params[i].name))
            continue;
        if (QWidget *w = makeParamRow(i))
            lay->addWidget(w);
    }
    if (!infos.isEmpty()) {
        auto *sec = new Section(tr("Info"), QStringLiteral("plugin/info"), true, m_rowsHost);
        for (int i : infos) {
            auto *t = new QLabel(params[i].defText.trimmed(), sec);
            t->setObjectName(QStringLiteral("infoText"));
            t->setWordWrap(true);
            t->setTextInteractionFlags(Qt::TextSelectableByMouse);
            sec->body()->addWidget(t);
        }
        lay->addWidget(sec);
        m_rows.append({QString(), sec, nullptr, {}, {}});
    }
    updateRows();
}

QWidget *PluginPage::makeParamRow(int index)
{
    plugin::ParamDescriptor d = m_pm->params().at(index);
    const QString name = d.name;
    if (const props::Item *item = m_layout ? m_layout->item(name) : nullptr) {
        switch (item->widget) {
        case props::Widget::Hidden:
            return nullptr; // the custom page's plumbing: stored and sent as is
        case props::Widget::Curve:
            if (d.type == plugin::ParamType::String)
                return makeCurveRow(index, *item);
            break;
        case props::Widget::Gradient:
            if (d.type == plugin::ParamType::String)
                return makeGradientRow(index, *item);
            break;
        case props::Widget::Envelope:
            if (d.type == plugin::ParamType::String)
                return makeEnvelopeRow(index, *item);
            break;
        case props::Widget::Row:
            break;
        }
        if (!item->label.isEmpty())
            d.rawLabel = item->label; // the original page's name for it
    }
    auto *row = new QWidget(m_rowsHost);
    auto *h = new QHBoxLayout(row);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(4);
    Row r;
    r.name = name;
    r.row = row;
    PluginEditorModel *pm = m_pm;

    if (d.type == plugin::ParamType::PushButton) {
        auto *b = new QPushButton(d.label(), row);
        h->addSpacing(d.indentSpaces() * 4);
        h->addWidget(b, 1);
        connect(b, &QPushButton::clicked, this, [pm, name] { pm->invoke(name); });
        r.update = [] {};
        m_rows.append(r);
        return row;
    }
    // The layout kinds of scripts (VSG§5): no field label, no value.
    if (d.type == plugin::ParamType::Separator) {
        // The label followed by a thin horizontal rule ([G]).
        auto *l = new QLabel(d.label(), row);
        l->setObjectName(QStringLiteral("subHeading"));
        h->addWidget(l);
        auto *rule = new QFrame(row);
        rule->setFrameShape(QFrame::HLine);
        rule->setFrameShadow(QFrame::Sunken);
        h->addWidget(rule, 1);
        r.update = [] {};
        m_rows.append(r);
        return row;
    }
    if (d.type == plugin::ParamType::Spacer) {
        row->setFixedHeight(std::clamp(d.height, 0, 400)); // N px of empty space
        r.update = [] {};
        m_rows.append(r);
        return row;
    }
    if (d.type == plugin::ParamType::Label) {
        // INFO_MESSAGE: static text (the value: the label or a SET text) in a
        // width x height box; used as a group heading.
        auto *l = new QLabel(row);
        l->setObjectName(QStringLiteral("scriptLabel"));
        l->setWordWrap(true);
        l->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        l->setTextInteractionFlags(Qt::TextSelectableByMouse);
        if (d.width > 0)
            l->setMaximumWidth(std::max(d.width, 40));
        if (d.height > 0)
            l->setMinimumHeight(std::clamp(d.height, 12, 300));
        h->addSpacing(d.indentSpaces() * 4);
        h->addWidget(l, 1);
        r.update = [pm, name, l] { l->setText(pm->value(name).toString()); };
        m_rows.append(r);
        return row;
    }
    if (d.type == plugin::ParamType::Text && d.label().isEmpty()) {
        // TEXT: a width x height multi-line box without a label (VSG§5).
        auto *te = new CommitTextEdit(row);
        te->setFixedHeight(std::clamp(d.height > 0 ? d.height : 70, 40, 400));
        if (d.width > 0)
            te->setMaximumWidth(std::max(d.width, 60));
        h->addWidget(te, 1);
        connect(te, &CommitTextEdit::commitRequested, this, [pm, name](const QString &t) { pm->commit(name, t); });
        r.update = [pm, name, te] { te->setTextIfIdle(pm->value(name).toString()); };
        r.editing = [te] { return te->hasFocus(); };
        m_rows.append(r);
        return row;
    }

    auto *label = new FieldLabel(d.label(), row);
    label->setFixedWidth(112);
    label->setIndent(d.indentSpaces() * 4); // ~8 px per 2 spaces (P§11.3)
    h->addWidget(label);
    r.label = label;
    connect(label, &FieldLabel::resetRequested, this, [pm, name] { pm->resetToDefault(name); });

    switch (d.type) {
    case plugin::ParamType::Float:
    case plugin::ParamType::Int:
    case plugin::ParamType::SliderFloat:
    case plugin::ParamType::SliderInt: {
        const bool isFloat = d.type == plugin::ParamType::Float || d.type == plugin::ParamType::SliderFloat;
        QSlider *slider = nullptr;
        if (d.type == plugin::ParamType::SliderFloat || d.type == plugin::ParamType::SliderInt) {
            slider = new QSlider(Qt::Horizontal, row);
            slider->setRange(0, 1000);
            if (d.width > 0)
                slider->setMaximumWidth(std::max(d.width, 40)); // `width` px (VSG§5)
            h->addWidget(slider, 2);
        }
        auto *nf = new NumberField(row);
        nf->setFloat(isFloat);
        nf->setRange(d.min, d.max);
        h->addWidget(nf, slider ? 1 : 3);
        m_numbers.insert(name, nf);
        connect(nf, &NumberField::committed, this, [pm, name](double v) { pm->commit(name, v); });
        connect(nf, &NumberField::dragStarted, this, [pm, name] { pm->beginGesture(name); });
        connect(nf, &NumberField::dragged, this, [pm, name](double v) { pm->gestureValue(name, v); });
        connect(nf, &NumberField::dragFinished, this, [pm] { pm->endGesture(); });
        if (slider) {
            const double lo = d.min, hi = d.max;
            connect(slider, &QSlider::sliderPressed, this, [pm, name] { pm->beginGesture(name); });
            const bool snap = !isFloat;
            connect(slider, &QSlider::sliderMoved, this, [pm, name, lo, hi, nf, snap](int p) {
                double v = lo + (hi - lo) * p / 1000.0;
                if (snap)
                    v = std::round(v);
                nf->setValue(v);
                pm->gestureValue(name, v);
            });
            connect(slider, &QSlider::sliderReleased, this, [pm] { pm->endGesture(); });
        }
        r.update = [pm, name, nf, slider, lo = d.min, hi = d.max] {
            const QVariant v = pm->value(name);
            if (v.isValid())
                nf->setValue(v.toDouble());
            if (slider && !slider->isSliderDown() && hi > lo)
                slider->setValue(int(std::lround((v.toDouble() - lo) / (hi - lo) * 1000.0)));
        };
        r.editing = [nf, slider] { return nf->isEditing() || (slider && slider->isSliderDown()); };
        break;
    }
    case plugin::ParamType::Bool: {
        auto *cb = new QCheckBox(row);
        h->addWidget(cb, 1);
        connect(cb, &QCheckBox::clicked, this, [pm, name](bool on) { pm->commit(name, on); });
        r.update = [pm, name, cb] { cb->setChecked(pm->value(name).toBool()); };
        break;
    }
    case plugin::ParamType::Color: {
        auto *well = new ColorWell(row);
        h->addWidget(well, 1);
        connect(well, &ColorWell::previewed, this, [pm, name](const QList<double> &c) {
            pm->gestureValue(name, QVariant::fromValue(c));
        });
        connect(well, &ColorWell::accepted, this, [pm, name](const QList<double> &c) {
            if (pm->gestureActive()) {
                pm->gestureValue(name, QVariant::fromValue(c));
                pm->endGesture();
            } else {
                pm->commit(name, QVariant::fromValue(c));
            }
        });
        connect(well, &ColorWell::cancelled, this, [pm, name](const QList<double> &orig) {
            if (pm->gestureActive()) {
                pm->gestureValue(name, QVariant::fromValue(orig));
                pm->endGesture();
            }
        });
        r.update = [pm, name, well] { well->setColor(pm->value(name).value<QList<double>>()); };
        r.editing = [well] { return well->dialogOpen(); };
        break;
    }
    case plugin::ParamType::Radio: {
        // Segmented for up to 4 short labels, else a dropdown (ui §5).
        int chars = 0;
        for (const QString &s : d.items)
            chars += int(s.trimmed().size());
        if (d.items.size() <= 4 && chars <= 28) {
            QStringList labels;
            for (const QString &s : d.items)
                labels << s.trimmed();
            auto *seg = new Segmented(labels, row);
            h->addWidget(seg, 1);
            connect(seg, &Segmented::activated, this, [pm, name](int i) { pm->commit(name, i); });
            r.update = [pm, name, seg] { seg->setCurrent(pm->value(name).toInt()); };
        } else {
            auto *combo = new QComboBox(row);
            for (const QString &s : d.items)
                combo->addItem(s.trimmed());
            h->addWidget(combo, 1);
            connect(combo, &QComboBox::activated, this, [pm, name](int i) { pm->commit(name, i); });
            r.update = [pm, name, combo] {
                if (!combo->view()->isVisible())
                    combo->setCurrentIndex(pm->value(name).toInt());
            };
        }
        break;
    }
    case plugin::ParamType::Dropdown: {
        auto *combo = new QComboBox(row);
        for (const QString &s : d.items)
            combo->addItem(s);
        // DROPDOWN width = characters, height = popup lines (VSG§5 [I]).
        if (d.width > 0)
            combo->setMinimumContentsLength(std::min(d.width, 60));
        if (d.height > 0)
            combo->setMaxVisibleItems(std::clamp(d.height, 1, 30));
        h->addWidget(combo, 1);
        connect(combo, &QComboBox::activated, this, [pm, name](int i) { pm->commit(name, i); });
        r.update = [pm, name, combo] {
            if (!combo->view()->isVisible())
                combo->setCurrentIndex(pm->value(name).toInt());
        };
        break;
    }
    case plugin::ParamType::List: {
        auto *list = new QListWidget(row);
        list->addItems(d.items);
        list->setFixedHeight(std::clamp(d.height > 0 ? d.height : 80, 40, 300));
        if (d.width > 0 && m_kind == EditorKind::Script)
            list->setMaximumWidth(std::max(d.width, 60)); // `width` x `height` px (VSG§5)
        h->addWidget(list, 1);
        connect(list, &QListWidget::currentRowChanged, this, [pm, name](int i) {
            if (i >= 0 && pm->value(name).toInt() != i)
                pm->commit(name, i);
        });
        r.update = [pm, name, list] {
            const QSignalBlocker b(list);
            list->setCurrentRow(pm->value(name).toInt());
        };
        break;
    }
    case plugin::ParamType::HList: {
        // HLIST: a list whose entries are split into columns at the separator
        // character (VSG§5 [D], appearance VSG-Q7), single selection.
        auto *tree = new QTreeWidget(row);
        tree->setRootIsDecorated(false);
        tree->setUniformRowHeights(true);
        tree->setSelectionMode(QAbstractItemView::SingleSelection);
        int columns = 1;
        QList<QStringList> cells;
        for (const QString &e : d.items) {
            const QStringList c = d.separator.isEmpty() ? QStringList{e} : e.split(d.separator);
            columns = std::max(columns, int(c.size()));
            cells << c;
        }
        tree->setColumnCount(columns);
        tree->header()->setVisible(columns > 1);
        for (const QStringList &c : std::as_const(cells))
            tree->addTopLevelItem(new QTreeWidgetItem(c));
        tree->setFixedHeight(std::clamp(d.height > 0 ? d.height : 80, 40, 300));
        if (d.width > 0)
            tree->setMaximumWidth(std::max(d.width, 60));
        h->addWidget(tree, 1);
        connect(tree, &QTreeWidget::currentItemChanged, this, [pm, name, tree](QTreeWidgetItem *it) {
            const int i = it ? tree->indexOfTopLevelItem(it) : -1;
            if (i >= 0 && pm->value(name).toInt() != i)
                pm->commit(name, i);
        });
        r.update = [pm, name, tree] {
            const QSignalBlocker b(tree);
            tree->setCurrentItem(tree->topLevelItem(pm->value(name).toInt()));
        };
        break;
    }
    case plugin::ParamType::String:
    case plugin::ParamType::File:
    case plugin::ParamType::Dir: {
        // FILE / DIR: a line edit (the browse dialog would be the engine
        // host's file system, VSG§5); STRING: widgetSize characters wide,
        // maxLength, the charSet filtered client-side.
        auto *le = new QLineEdit(row);
        if (d.maxLength > 0)
            le->setMaxLength(d.maxLength);
        const bool narrow = d.type == plugin::ParamType::String && d.width > 0;
        if (narrow)
            le->setMaximumWidth(std::max(le->fontMetrics().horizontalAdvance(QString(std::min(d.width, 120), u'x')) + 12, 40));
        if (d.type != plugin::ParamType::String && !d.fileFilter.isEmpty())
            le->setToolTip(tr("Filter: %1").arg(d.fileFilter));
        h->addWidget(le, narrow ? 4 : 1);
        if (narrow)
            h->addStretch(1); // the field (up to its width) stays beside its label; the rest of the row is after it
        connect(le, &QLineEdit::editingFinished, this, [pm, name, le, d] {
            const QString t = plugin::filterString(d, le->text());
            if (t != pm->value(name).toString())
                pm->commit(name, t);
        });
        r.update = [pm, name, le] {
            if (!le->hasFocus())
                le->setText(pm->value(name).toString());
        };
        r.editing = [le] { return le->hasFocus(); };
        break;
    }
    case plugin::ParamType::Text: {
        auto *te = new CommitTextEdit(row);
        te->setFixedHeight(std::clamp(d.height > 0 ? d.height / 2 : 70, 50, 160));
        h->addWidget(te, 1);
        connect(te, &CommitTextEdit::commitRequested, this, [pm, name](const QString &t) { pm->commit(name, t); });
        r.update = [pm, name, te] { te->setTextIfIdle(pm->value(name).toString()); };
        r.editing = [te] { return te->hasFocus(); };
        break;
    }
    case plugin::ParamType::Container:
    case plugin::ParamType::Image:
    case plugin::ParamType::Font: {
        const auto accept = d.type == plugin::ParamType::Container ? AssetSlot::Accept::Container
                            : d.type == plugin::ParamType::Image   ? AssetSlot::Accept::Image
                                                                   : AssetSlot::Accept::Font;
        auto *slot = new AssetSlot(accept, row);
        h->addWidget(slot, 1);
        const bool image = d.type == plugin::ParamType::Image;
        connect(slot, &AssetSlot::assetDropped, this, [pm, name, image](const QString &uuid, const QString &assetName) {
            if (image && !assetName.isEmpty())
                pluginImageNames().insert(uuid.trimmed(), assetName);
            pm->commit(name, uuid);
        });
        connect(slot, &AssetSlot::containerDropped, this, [pm, name](int handle) {
            pm->commit(name, QStringLiteral("#%1").arg(handle));
        });
        connect(slot, &AssetSlot::clearRequested, this, [pm, name] { pm->commit(name, QString()); });
        const bool container = d.type == plugin::ParamType::Container;
        r.update = [pm, name, slot, image, container] {
            const QString v = pm->value(name).toString();
            if (container) {
                slot->setContainer(v);
                return;
            }
            if (!image) {
                slot->setContent(v, QString());
                return;
            }
            // An image: its thumbnail (the renderer's icon of the uuid or IMAGE*<path>, L§ "Thumbnails"),
            // its name from the asset server, a double-click shows it in the Asset View (as the property slots).
            const QString key = v.trimmed();
            const bool uuid = key.startsWith(u'<');
            slot->setContent(pluginImageNames().value(key, key), QString());
            slot->setThumbnailKey(key);
            slot->setAssetRef(key);
            slot->setProperty("obcImageKey", key);
            const props::PropertyModel::AssetNameResolver &resolve = props::PropertyModel::assetNameResolver();
            if (uuid && resolve && !pluginImageNames().contains(key) && !pluginImageLookups().contains(key)) {
                pluginImageLookups().insert(key);
                QPointer<AssetSlot> guard(slot);
                resolve(key, slot, [guard, key](const QString &n) {
                    pluginImageLookups().remove(key);
                    if (n.isEmpty())
                        return;
                    pluginImageNames().insert(key, n);
                    if (guard && guard->property("obcImageKey").toString() == key) {
                        guard->setContent(n, QString());
                        guard->setThumbnailKey(key);
                        guard->setAssetRef(key);
                    }
                });
            }
        };
        break;
    }
    default: {
        auto *l = new QLabel(tr("Unsupported parameter (%1)").arg(d.typeName), row);
        l->setObjectName(QStringLiteral("placeholder"));
        h->addWidget(l, 1);
        r.update = [] {};
        break;
    }
    }
    // Key button for FLOAT, SLIDER_FLOAT, INT, RADIO, BOOL and COLOR (A§4.2 B, ui §8.1).
    if (KeyButton::stage()) {
        // Scripts: the animatable kinds of VSG§1.4 (SLIDER_INT too); the
        // engine refuses a parameter registered with SetAnimateParameter(false)
        // ("no channel named"), which the stage reports (VSG-Q2).
        const bool animatable = anim::pluginParamAnimatable(d.type) || (m_kind == EditorKind::Script && d.type == plugin::ParamType::SliderInt);
        if (animatable) {
            const QString scene = m_ctx.engine->sceneHandle();
            const QString instance = pm->instance();
            const QString label = d.label();
            auto *b = new KeyButton([scene, instance, name, label] { return QList<anim::AnimField>{anim::pluginField(scene, instance, name, label)}; },
                                    row);
            b->setLabel(label.isEmpty() ? nullptr : r.label);
            h->addWidget(b, 0, Qt::AlignVCenter);
            m_keyButtons.insert(name, b);
            connect(pm, &PluginEditorModel::refreshed, b, &KeyButton::refresh);
        } else {
            h->addSpacing(14 + h->spacing());
        }
    }
    m_rows.append(r);
    return row;
}

QWidget *PluginPage::makeCurveRow(int index, const props::Item &item)
{
    const plugin::ParamDescriptor d = m_pm->params().at(index);
    const QString name = d.name;
    auto *row = new QWidget(m_rowsHost);
    row->setObjectName(QStringLiteral("curveRow"));
    auto *v = new QVBoxLayout(row);
    v->setContentsMargins(0, 2, 0, 2);
    auto *g = new CurveGraph(row);
    g->setObjectName(QStringLiteral("curve_") + name);
    g->setTitle(item.title.isEmpty() ? d.label() : item.title);
    g->setAxes(item.axes);
    v->addWidget(g);
    PluginEditorModel *pm = m_pm;
    const int maxLength = d.maxLength;
    auto fits = [this, maxLength](const QString &text) {
        if (maxLength <= 0 || text.size() <= maxLength)
            return true;
        emit statusMessage(tr("The curve is too long (%1 characters, at most %2).").arg(text.size()).arg(maxLength));
        return false;
    };
    connect(g, &CurveGraph::editing, this, [pm, name, fits](int, const QList<props::CurveKey> &keys) {
        const QString text = props::formatCurve(keys);
        if (fits(text))
            pm->gestureValue(name, text);
    });
    // The curve's Build button (alpha_curve → build_alpha, size_curve_x → build_size_x): pushed after
    // each committed edit, as the original page does (particles.md §6.2); OBC's plugins read the
    // curve on every change, a Viz renderer may draw from what Build makes.
    QString build = name;
    build.replace(QStringLiteral("_curve"), QString());
    build.prepend(QStringLiteral("build_"));
    const int bi = m_pm->indexOf(build);
    if (bi < 0 || m_pm->params().at(bi).type != plugin::ParamType::PushButton)
        build.clear();
    connect(g, &CurveGraph::edited, this, [pm, name, fits, build](int, const QList<props::CurveKey> &keys) {
        const QString text = props::formatCurve(keys);
        if (!fits(text)) {
            if (pm->gestureActive())
                pm->endGesture();
            pm->refresh();
            return;
        }
        if (pm->gestureActive()) {
            pm->gestureValue(name, text);
            pm->endGesture();
        } else {
            pm->commit(name, text);
        }
        if (!build.isEmpty())
            pm->invoke(build);
    });
    connect(g, &CurveGraph::textEditRequested, this, [this, name] { editAsText(name); });
    connect(g, &CurveGraph::resetRequested, this, [pm, name] { pm->resetToDefault(name); });
    const QString span = item.axes.xSpanParam;
    Row r;
    r.name = name;
    r.row = row;
    r.update = [pm, name, g, span] {
        g->setKeys(0, props::parseCurve(pm->value(name).toString()));
        if (!span.isEmpty())
            g->setXSpan(pm->value(span).toDouble());
    };
    r.editing = [g] { return g->isEditing(); };
    m_rows.append(r);
    return row;
}

QWidget *PluginPage::makeGradientRow(int index, const props::Item &item)
{
    const plugin::ParamDescriptor d = m_pm->params().at(index);
    const QString name = d.name;
    auto *row = new QWidget(m_rowsHost);
    row->setObjectName(QStringLiteral("gradientRow"));
    auto *v = new QVBoxLayout(row);
    v->setContentsMargins(0, 2, 0, 2);
    v->setSpacing(0);
    auto *ge = new GradientEditor(row);
    ge->setObjectName(QStringLiteral("gradient_") + name);
    ge->setToolTip(item.title.isEmpty() ? d.label() : item.title);
    v->addWidget(ge);
    PluginEditorModel *pm = m_pm;
    connect(ge, &GradientEditor::editing, this, [pm, name](const QList<props::ColorKey> &keys) {
        pm->gestureValue(name, props::formatGradient(keys));
    });
    connect(ge, &GradientEditor::edited, this, [pm, name](const QList<props::ColorKey> &keys) {
        const QString text = props::formatGradient(keys);
        if (pm->gestureActive()) {
            pm->gestureValue(name, text);
            pm->endGesture();
        } else {
            pm->commit(name, text);
        }
    });
    connect(ge, &GradientEditor::textEditRequested, this, [this, name] { editAsText(name); });
    connect(ge, &GradientEditor::resetRequested, this, [pm, name] { pm->resetToDefault(name); });
    Row r;
    r.name = name;
    r.row = row;
    r.update = [pm, name, ge] { ge->setKeys(props::parseGradient(pm->value(name).toString())); };
    r.editing = [ge] { return ge->isEditing(); };
    m_rows.append(r);
    return row;
}

QWidget *PluginPage::makeEnvelopeRow(int index, const props::Item &item)
{
    const plugin::ParamDescriptor d = m_pm->params().at(index);
    const QString name = d.name, lower = item.lower, timeParam = item.timeParam;
    auto *row = new QWidget(m_rowsHost);
    row->setObjectName(QStringLiteral("envelopeRow"));
    auto *v = new QVBoxLayout(row);
    v->setContentsMargins(0, 2, 0, 2);
    auto *env = new EnvelopeEditor(row);
    env->setObjectName(QStringLiteral("envelope_") + name);
    CurveGraph *g = env->graph();
    g->setTitle(item.title);
    g->setAxes(item.axes);
    v->addWidget(env);
    PluginEditorModel *pm = m_pm;
    const QString label = item.title;
    // The two strings in one undo step when they move together (Mirror), else the one edited.
    connect(g, &CurveGraph::edited, this, [pm, name, lower, g, env, label](int series, const QList<props::CurveKey> &keys) {
        if (env->mirrorBox()->isChecked())
            pm->commitMany({{name, props::formatCurve(g->keys(0))}, {lower, props::formatCurve(g->keys(1))}}, label);
        else
            pm->commit(series == 0 ? name : lower, props::formatCurve(keys));
    });
    connect(g, &CurveGraph::textEditRequested, this, [this, name, lower](int series) { editAsText(series == 0 ? name : lower); });
    connect(g, &CurveGraph::resetRequested, this, [pm, name, lower](int series) { pm->resetToDefault(series == 0 ? name : lower); });
    if (!timeParam.isEmpty()) {
        connect(g, &CurveGraph::timeEditing, this, [pm, timeParam](double x) { pm->gestureValue(timeParam, x); });
        connect(g, &CurveGraph::timeEdited, this, [pm, timeParam](double x) {
            if (pm->gestureActive()) {
                pm->gestureValue(timeParam, x);
                pm->endGesture();
            } else {
                pm->commit(timeParam, x);
            }
        });
    }
    // Mirror starts on when the lower envelope is the upper one mirrored (the defaults are).
    auto mirrorSet = std::make_shared<bool>(false);
    Row r;
    r.name = name;
    r.row = row;
    r.update = [pm, name, lower, timeParam, g, env, mirrorSet] {
        const QList<props::CurveKey> up = props::parseCurve(pm->value(name).toString());
        const QList<props::CurveKey> down = props::parseCurve(pm->value(lower).toString());
        if (!*mirrorSet && pm->value(name).isValid()) {
            bool mirrored = up.size() == down.size();
            for (qsizetype i = 0; mirrored && i < up.size(); ++i)
                mirrored = up[i].t == down[i].t && up[i].v == -down[i].v;
            env->mirrorBox()->setChecked(mirrored);
            *mirrorSet = true;
        }
        g->setKeys(0, up);
        g->setKeys(1, down);
        if (!timeParam.isEmpty())
            g->setTimeLine(pm->value(timeParam).toDouble());
        g->setWaveLength(pm->value(QStringLiteral("len")).toDouble());
        env->syncFields();
    };
    r.editing = [g] { return g->isEditing(); };
    m_rows.append(r);
    return row;
}

void PluginPage::editAsText(const QString &name)
{
    const int i = m_pm->indexOf(name);
    if (i < 0)
        return;
    const plugin::ParamDescriptor &d = m_pm->params().at(i);
    bool ok = false;
    const QString text = QInputDialog::getText(this, d.label().isEmpty() ? d.name : d.label(), tr("Values:"), QLineEdit::Normal,
                                               m_pm->value(name).toString(), &ok);
    if (ok)
        m_pm->commit(name, plugin::filterString(d, text.trimmed()));
}

void PluginPage::updateRows()
{
    const auto &params = m_pm->params();
    const auto &states = m_pm->states();
    for (Row &r : m_rows) {
        if (!r.row || r.name.isEmpty())
            continue;
        const int i = m_pm->indexOf(r.name);
        if (i < 0 || i >= states.size())
            continue;
        const plugin::ParamState &s = states[i];
        // SHOW 0: not laid out; ENABLED 0: greyed, never SET or INVOKEd (P§11.4, VSG§5).
        r.row->setVisible(s.show);
        // The custom page greys the parameters of the modes not chosen (PluginPageLayout rules).
        const bool byLayout = !m_layout || m_layout->enabled(r.name, [this](const QString &p) { return m_pm->value(p); });
        r.row->setEnabled(s.enabled && byLayout);
        // UPDATE 0: the plugin asks the GUI not to refresh this field.
        const bool editing = r.editing && r.editing();
        if (s.update && !editing && r.update)
            r.update();
        if (r.label)
            r.label->setNonDefault(m_pm->isNonDefault(r.name));
        Q_UNUSED(params);
    }
}

// ---------------------------------------------------------------------------
// Factory

EditorPage *createEditorPage(PanelContext ctx, EditorKind kind, const QList<Target> &targets, const QString &typeId,
                             QWidget *parent)
{
    const bool classic = ctx.engine->renderEngine() == QLatin1String("V3");
    auto form = [&](const QList<FieldDef> &fields, auto build) -> EditorPage * {
        auto *p = new FormPage(ctx, kind, fields, targets, parent);
        build(p);
        p->form()->updateFromModel();
        p->model()->refresh();
        return p;
    };
    switch (kind) {
    case EditorKind::Transformation: {
        QList<FieldDef> f = withContainerFields(transformationFields());
        f << FieldDef::floats(QStringLiteral("BOUNDING_BOX"), QStringLiteral("Bounding Box"), 9)
                 .on(Base::Container)
                 .readonly();
        return form(f, buildTransformation);
    }
    case EditorKind::BoxTransformation:
        return form(boxTransformationFields(), buildBox);
    case EditorKind::Alpha:
        return form(alphaFields(), buildAlpha);
    case EditorKind::Key:
        return form(keyFields(), buildKey);
    case EditorKind::Expert:
        return form(expertFields(classic), [classic](FormPage *p) { buildExpert(p, classic); });
    case EditorKind::MaskSource:
        return form(maskSourceFields(), buildMaskSource);
    case EditorKind::MaskTarget:
        return form(maskTargetFields(), buildMaskTarget);
    case EditorKind::ShadowCaster:
        return form(shadowCasterFields(), buildShadowCaster);
    case EditorKind::ShadowReceiver:
        return form(shadowReceiverFields(), buildShadowReceiver);
    case EditorKind::LightLayer:
        return form(lightLayerFields(), buildLightLayer);
    case EditorKind::Masking:
        return form(maskingFields(), buildMasking);
    case EditorKind::Extrusion:
        return form(extrusionFields(), [classic](FormPage *p) { buildExtrusion(p, classic); });
    case EditorKind::TextureSlot:
        return form(textureSlotFields(), buildTextureSlot);
    case EditorKind::Glow:
        return form(glowFields(), buildGlow);
    case EditorKind::ClipperTarget:
        return form(clipperTargetFields(), buildClipperTarget);
    case EditorKind::LookAt:
        return form(lookAtFields(), buildLookAt);
    case EditorKind::ZSortPriority:
        return form({}, buildZSort);
    case EditorKind::WindowMask:
        return form(windowMaskFields(), buildWindowMask);
    case EditorKind::Instancing:
        return form(instancingFields(), buildInstancing);
    case EditorKind::InstancingProducer:
        return form({}, buildInstancingProducer);
    case EditorKind::Projector:
        return form(projectorFields(), buildProjector);
    case EditorKind::ProjectionTarget:
        return form(projectionTargetFields(), buildProjectionTarget);
    case EditorKind::VirtualWindow:
        return form(virtualWindowFields(), buildVirtualWindow);
    case EditorKind::MaterialClassic:
        return form(classicMaterialFields(), buildClassicMaterial);
    case EditorKind::MaterialPhong:
    case EditorKind::MaterialPbr: {
        const bool pbr = kind == EditorKind::MaterialPbr;
        QList<FieldDef> f = pbr ? pbrFields() : phongFields();
        for (const QString &m : pbr ? pbrMaps() : phongMaps())
            f << samplerFields(m, pbr);
        return form(f, [pbr](FormPage *p) { buildV4Material(p, pbr); });
    }
    case EditorKind::MaterialInvisible:
        return form(invisibleFields(), buildInvisibleMaterial);
    case EditorKind::Texture:
        return form(classicTextureFields(), buildTexture);
    case EditorKind::LightV4:
        return form(v4LightFields(), buildLightV4);
    case EditorKind::TextV4:
        return form(textV4Fields(), buildTextV4);
    case EditorKind::TextClassic:
        // The tabs' effects are drawn in V3 scenes only (TE§14, M3): a classic text in a V4
        // scene keeps the short form.
        return form(classicTextFields(classic), [classic](FormPage *p) { buildClassicTextEditor(p->form(), classic); });
    case EditorKind::GeometryPlugin:
    case EditorKind::FunctionPlugin:
    case EditorKind::ShaderPlugin:
        if (!targets.isEmpty())
            return new PluginPage(ctx, kind, targets.first().container, targets.first().object, typeId, parent);
        break;
    case EditorKind::Script:
        // The Container editor's script tab: name + parameters (VSG§3.7, §5).
        if (!targets.isEmpty())
            return new PluginPage(ctx, PluginPage::ScriptParameters{true}, targets.first().container, parent);
        break;
    case EditorKind::None:
        break;
    }
    return new NonePage(typeId, parent);
}

} // namespace obc::ui
