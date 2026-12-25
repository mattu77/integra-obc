#include "StageDock.h"

#include "EngineController.h"
#include "StageController.h"
#include "Theme.h"
#include "Widgets.h"
#include "model/AnimFields.h"
#include "model/Playback.h"
#include "model/StageFields.h"
#include "model/StageSession.h"
#include "model/TreeCommands.h"
#include "engine/CommandBackend.h"
#include "engine/ReplyParser.h"
#include "m6/ClipControls.h"
#include "props/EditorForm.h"

#include <QApplication>
#include <QComboBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QShortcut>
#include <QSpinBox>
#include <QSplitter>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace obc::stage {

using namespace obc::anim;
using props::FieldDef;

// ---------------------------------------------------------------------------
// StageObjectEditor (ui §7)

StageObjectEditor::StageObjectEditor(StageViewState *state, ui::PanelContext ctx, QWidget *parent)
    : QWidget(parent)
    , m_s(state)
    , m_ctx(ctx)
{
    setObjectName(QStringLiteral("stageObjectEditor"));
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(6, 4, 6, 4);
    lay->setSpacing(4);
    m_title = new QLabel(this);
    m_title->setObjectName(QStringLiteral("pluginTitle"));
    lay->addWidget(m_title);
    m_scroll = new QScrollArea(this);
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    lay->addWidget(m_scroll, 1);
    connect(m_s, &StageViewState::focusChanged, this, &StageObjectEditor::rebuild);
    connect(m_s->session(), &StageSession::refreshed, this, [this] {
        // The subject may be gone (deleted, undone) or moved.
        const StageModel &m = m_s->session()->model();
        const bool gone = (m_s->focus() == StageViewState::Focus::Key && !m.findKey(m_subject, nullptr, nullptr))
                          || (m_s->focus() == StageViewState::Focus::Channel && !m.channel(m_subject))
                          || (m_s->focus() == StageViewState::Focus::Director && !m.director(m_subject));
        if (gone) {
            rebuild();
            return;
        }
        // A key that moved keeps its editor; only the title shows the new time.
        if (m_s->focus() == StageViewState::Focus::Key) {
            QString ch;
            int idx = -1;
            if (m.findKey(m_subject, &ch, &idx))
                if (const Channel *c = m.channel(ch))
                    m_title->setText(tr("Key Frame: %1 (%2)").arg(c->name, QString::number(c->keys[idx].data.time, 'f', 3) + QStringLiteral(" s")));
        }
        if (m_model && m_form && !m_form->isUserEditing() && !m_model->isRefreshing())
            m_model->refresh();
    });
    rebuild();
}

void StageObjectEditor::makeModel(const QList<FieldDef> &fields, const props::Target &target)
{
    m_model = new props::PropertyModel(m_ctx.engine->link(), m_body);
    m_model->setFields(fields);
    m_model->setTargets({target});
    SceneSession *session = m_ctx.engine->session();
    m_model->setUndoStackRefresher([session] { session->refreshUndoStack(); });
    StageSession *ss = m_s->session();
    // A bracket on the object changed the stage: re-read it (A§10.2 item 1).
    connect(m_model, &props::PropertyModel::bracketClosed, ss, [ss] { ss->scheduleRefresh(); });
    m_form = new ui::EditorForm(m_model, QStringLiteral("stage"), m_body);
    static_cast<QVBoxLayout *>(m_body->layout())->addWidget(m_form);
}

void StageObjectEditor::rebuild()
{
    if (m_body)
        m_body->deleteLater();
    m_model = nullptr;
    m_form = nullptr;
    m_body = new QWidget;
    auto *bl = new QVBoxLayout(m_body);
    bl->setContentsMargins(0, 0, 0, 0);
    bl->setSpacing(4);
    m_subject.clear();
    const StageModel &m = m_s->session()->model();
    switch (m_s->focus()) {
    case StageViewState::Focus::Key:
        buildKey(m_s->currentKey());
        break;
    case StageViewState::Focus::Event:
        buildEvent(m_s->currentEvent());
        break;
    case StageViewState::Focus::Channel:
        buildChannel(m_s->currentChannel());
        break;
    case StageViewState::Focus::Director:
    case StageViewState::Focus::Actor: {
        const int r = m_s->currentRow();
        if (r >= 0 && r < m_s->rows().size()) {
            const VisRow v = m_s->rows()[r];
            if (v.kind == RowKind::Director)
                buildDirector(v.handle);
            else
                buildActor(v.actor, v.cls);
        }
        break;
    }
    case StageViewState::Focus::None:
        break;
    }
    if (m_subject.isEmpty()) {
        m_title->setText(tr("Stage"));
        auto *l = new QLabel(tr("Click a director, actor, channel, key or event to edit it."), m_body);
        l->setWordWrap(true);
        l->setObjectName(QStringLiteral("placeholder"));
        bl->addWidget(l);
    }
    bl->addStretch(1);
    m_scroll->setWidget(m_body);
    if (m_form)
        m_form->updateFromModel();
    if (m_model)
        m_model->refresh();
    Q_UNUSED(m);
}

void StageObjectEditor::buildDirector(const QString &d)
{
    const Director *dir = m_s->session()->model().director(d);
    if (!dir)
        return;
    m_subject = d;
    m_title->setText(tr("Director: %1").arg(dir->name));
    makeModel(directorFields(), {m_ctx.engine->sceneHandle(), QString(), d});
    ui::EditorForm *f = m_form;
    // Name: A§3.5 rules, one bracket on #d "Rename Director".
    auto *name = new QLineEdit(dir->name, f);
    f->addWidgetRow(tr("Name"), name);
    StageSession *ss = m_s->session();
    connect(name, &QLineEdit::editingFinished, this, [ss, d, name] {
        const Director *cur = ss->model().director(d);
        if (cur && name->text() != cur->name)
            ss->renameDirector(d, name->text());
    });
    f->addNumber(QStringLiteral("OFFSET"), tr("Offset"), QStringLiteral(" s"));
    f->addReadOnly(QStringLiteral("LENGTH"), tr("Length"));
    // Timeline: the director's time; editing seeks (#d SHOW).
    auto *timeline = new ui::NumberField(f);
    timeline->setRange(0, 1e9);
    timeline->setSuffix(QStringLiteral(" s"));
    timeline->setValue(ss->directorTime(d));
    f->addWidgetRow(tr("Timeline"), timeline);
    PlaybackController *pb = m_s->controller()->playback();
    connect(timeline, &ui::NumberField::committed, this, [pb, d](double v) { pb->seekDirector(d, v); });
    connect(ss, &StageSession::timeChanged, timeline, [timeline, d](const QString &dd, double t) {
        if (dd == d && !timeline->isEditing())
            timeline->setValue(t);
    });
    f->addSegmented(QStringLiteral("DIRECTION"), tr("Direction"));
    f->addBool(QStringLiteral("AUTO_START"));
    f->addBool(QStringLiteral("USE_SYSTEM_TIME"));
    // Go to start / Start / Stop / Continue for this director only.
    auto *buttons = new QWidget(f);
    auto *bh = new QHBoxLayout(buttons);
    bh->setContentsMargins(0, 0, 0, 0);
    struct B {
        const char *icon;
        const char *tip;
    };
    const B bs[] = {{"to-start", "Go to start"}, {"play", "Start"}, {"stop", "Stop"}, {"step-fwd", "Continue"}};
    for (int i = 0; i < 4; ++i) {
        auto *b = ui::toolButton(buttons, QString::fromLatin1(bs[i].icon), tr(bs[i].tip));
        bh->addWidget(b);
        StageController *c = m_s->controller();
        connect(b, &QToolButton::clicked, this, [pb, c, d, i] {
            const QStringList keep = pb->directors();
            pb->setDirectors({d});
            if (i == 0)
                pb->seekDirector(d, 0);
            else if (i == 1 && c->canPlay())
                pb->play(c->reverse());
            else if (i == 2)
                pb->stop();
            else if (i == 3 && c->canPlay())
                pb->continuePlay(c->reverse());
            if (i == 0 || i == 2)
                pb->setDirectors(keep);
        });
    }
    bh->addStretch(1);
    f->addWidgetRow(tr("Playback"), buttons);
    // The original's Master Clip row is left out (OBC: removed, user decision 2026-11-20).
}

void StageObjectEditor::buildActor(const QString &actor, const QString &cls)
{
    m_subject = actor;
    m_title->setText(tr("Actor: %1").arg(cls));
    if (!actor.startsWith(u'#') || cls != QLatin1String("CONTAINER")) {
        auto *l = new QLabel(tr("No editable properties for this actor."), m_body);
        l->setObjectName(QStringLiteral("placeholder"));
        m_body->layout()->addWidget(l);
        return;
    }
    // Actor offset: #c*ANIMATION*OFFSET, bracket #S*STAGE (the Target's container).
    const QString scene = m_ctx.engine->sceneHandle();
    makeModel(actorFields(), {scene, scene + QStringLiteral("*STAGE"), actor});
    m_form->addNumber(QStringLiteral("ANIMATION*OFFSET"), tr("Offset"), QStringLiteral(" s"));
}

void StageObjectEditor::buildChannel(const QString &ch)
{
    const Channel *c = m_s->session()->model().channel(ch);
    if (!c)
        return;
    m_subject = ch;
    m_title->setText(tr("Channel: %1").arg(c->name));
    if (c->isAction()) {
        const QList<FieldDef> fields{FieldDef::engineString(QStringLiteral("NAME"), QStringLiteral("Name")).undoAs(QStringLiteral("Rename Action Channel")),
                                     FieldDef::boolean(QStringLiteral("ALWAYS_EXECUTE_ACTION_AT_0"), QStringLiteral("Always execute at 0"), false)
                                         .undoAs(QStringLiteral("Action Channel"))};
        makeModel(fields, {m_ctx.engine->sceneHandle(), QString(), ch});
        m_form->addLine(QStringLiteral("NAME"));
        m_form->addBool(QStringLiteral("ALWAYS_EXECUTE_ACTION_AT_0"));
        return;
    }
    makeModel(channelFields(c->cls), {m_ctx.engine->sceneHandle(), QString(), ch});
    ui::EditorForm *f = m_form;
    props::PropertyModel *m = m_model;
    f->beginSection(tr("In"));
    f->addBool(QStringLiteral("PRE_SWING"));
    f->addBool(QStringLiteral("PRE_LOOP"));
    QWidget *ci = f->addNumber(QStringLiteral("PRE_LOOP_COUNTER"));
    f->addBool(QStringLiteral("PRE_LOOP_INFINITE"));
    f->enableWhen(ci, [m] { return !m->value(QStringLiteral("PRE_LOOP_INFINITE")).value.toBool(); });
    f->endSection();
    f->beginSection(tr("Out"));
    f->addBool(QStringLiteral("POST_SWING"));
    f->addBool(QStringLiteral("POST_LOOP"));
    QWidget *co = f->addNumber(QStringLiteral("POST_LOOP_COUNTER"));
    f->addBool(QStringLiteral("POST_LOOP_INFINITE"));
    f->enableWhen(co, [m] { return !m->value(QStringLiteral("POST_LOOP_INFINITE")).value.toBool(); });
    f->endSection();
    f->addSegmented(QStringLiteral("LOOP_TYPE"));
    StageSession *ss = m_s->session();
    if (c->cls == QLatin1String("CChannelPos")) {
        f->addBool(QStringLiteral("CLOSE_PATH"));
        f->addBool(QStringLiteral("AUTO_REARRANGE"));
        auto *speed = new QWidget(f);
        auto *sh = new QHBoxLayout(speed);
        sh->setContentsMargins(0, 0, 0, 0);
        for (const auto &[label, cmd] : {std::pair{"Manual", "LOCK_ALL"}, std::pair{"Linear", "UNLOCK_ALL"}}) {
            auto *b = new QPushButton(tr(label), speed);
            const QString c2 = QString::fromLatin1(cmd);
            connect(b, &QPushButton::clicked, this, [ss, ch, c2, label] {
                ss->runBracket({ch}, QStringLiteral("Speed ") + QString::fromLatin1(label), {ch + u' ' + c2});
            });
            sh->addWidget(b);
        }
        f->addWidgetRow(tr("Speed"), speed);
        auto *path = new QWidget(f);
        auto *ph = new QHBoxLayout(path);
        ph->setContentsMargins(0, 0, 0, 0);
        for (const auto &[label, mode] : {std::pair{"Smooth", "SMOOTH"}, std::pair{"Linear", "LINEAR"},
                                          std::pair{"F-L Linear", "F_L_LINEAR"}, std::pair{"F-L Smooth", "F_L_SMOOTH"}}) {
            auto *b = new QPushButton(tr(label), path);
            const QString m2 = QString::fromLatin1(mode);
            connect(b, &QPushButton::clicked, this, [ss, ch, m2] {
                ss->runBracket({ch}, QStringLiteral("Path Handles"), {ch + QStringLiteral("*HANDLES_MODE SET ") + m2});
            });
            ph->addWidget(b);
        }
        f->addWidgetRow(tr("Path"), path);
    }
    if (c->cls == QLatin1String("CChannelInt"))
        f->addBool(QStringLiteral("INTEGER_INTERPOLATION"));
}

void StageObjectEditor::buildKey(const QString &k)
{
    QString chH;
    int idx = -1;
    const StageModel &sm = m_s->session()->model();
    if (!sm.findKey(k, &chH, &idx))
        return;
    const Channel *c = sm.channel(chH);
    const Key &key = c->keys[idx];
    m_subject = k;
    m_title->setText(tr("Key Frame: %1 (%2)").arg(c->name, QString::number(key.data.time, 'f', 3) + QStringLiteral(" s")));
    const int curve = m_s->currentCurve();
    makeModel(keyFields(key.data.cls, curve), {m_ctx.engine->sceneHandle(), QString(), k});
    // The curve is drawn from the handles read: they changed with the bracket.
    connect(m_model, &props::PropertyModel::bracketClosed, m_s->session(),
            [ss = m_s->session(), chH] { ss->loadHandles(chH); });
    // A drag in the spline editor changes the values shown here.
    connect(m_s->session(), &StageSession::handleEdited, m_model, &props::PropertyModel::refresh);
    ui::EditorForm *f = m_form;
    props::PropertyModel *m = m_model;
    f->addLine(QStringLiteral("NAME"));
    // Time with previous / next key buttons; greyed for unlocked position keys (guide).
    {
        auto *row = new QWidget(f);
        auto *h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(3);
        h->addWidget(f->boundNumber(QStringLiteral("TIME"), row), 1);
        auto *tc = new QLabel(formatTimecode(key.data.time, m_s->rate()), row);
        tc->setObjectName(QStringLiteral("axisLabel"));
        h->addWidget(tc);
        StageViewState *s = m_s;
        for (int dir : {-1, 1}) {
            auto *b = ui::toolButton(row, dir < 0 ? QStringLiteral("nav-prev") : QStringLiteral("nav-next"),
                                     dir < 0 ? tr("Previous key") : tr("Next key"));
            h->addWidget(b);
            connect(b, &QToolButton::clicked, this, [s, chH, idx, dir] {
                const Channel *cc = s->session()->model().channel(chH);
                const int j = idx + dir;
                if (cc && j >= 0 && j < cc->keys.size() && !cc->keys[j].handle.isEmpty())
                    s->selectKeys({cc->keys[j].handle});
            });
        }
        QWidget *tr2 = f->addCustomRow(tr("Time"), row, {}, QStringLiteral("TIME"));
        const bool unlockedPos = key.data.cls == QLatin1String("CKeyframePos") && !key.data.locked;
        f->enableWhen(tr2, [unlockedPos] { return !unlockedPos; });
    }
    const QString &cls = key.data.cls;
    auto handles = [f, m](const QString &obj, const QString &title) {
        // Angle and weight mean nothing on a side that is not Smooth.
        const auto smooth = [m](const QString &mode) {
            return [m, mode] {
                const QString v = m->value(mode).value.toString();
                return v != QLatin1String("LINEAR") && v != QLatin1String("JUMP");
            };
        };
        const QString leftMode = obj + QStringLiteral("*LEFT_MODE"), rightMode = obj + QStringLiteral("*RIGHT_MODE");
        f->beginSection(title);
        f->addSegmented(obj + QStringLiteral("*LEFT_MODE"), QObject::tr("Left"));
        f->addSegmented(obj + QStringLiteral("*RIGHT_MODE"), QObject::tr("Right"));
        f->enableWhen(f->addNumber(obj + QStringLiteral("*LEFT_BIAS"), QObject::tr("Angle L")), smooth(leftMode));
        f->enableWhen(f->addNumber(obj + QStringLiteral("*RIGHT_BIAS"), QObject::tr("Angle R")), smooth(rightMode));
        f->enableWhen(f->addNumber(obj + QStringLiteral("*LEFT_WEIGHT"), QObject::tr("Weight L")), smooth(leftMode));
        f->enableWhen(f->addNumber(obj + QStringLiteral("*RIGHT_WEIGHT"), QObject::tr("Weight R")), smooth(rightMode));
        f->addSegmented(obj + QStringLiteral("*LOCK_MODE"), QObject::tr("Lock"));
        f->endSection();
    };
    const QStringList xyz{QStringLiteral("X"), QStringLiteral("Y"), QStringLiteral("Z")};
    if (cls == QLatin1String("CKeyframePos")) {
        f->addFloats(QStringLiteral("XYZ"), xyz, tr("Position"));
        f->addReadOnly(QStringLiteral("DISTANCE"));
        f->addBool(QStringLiteral("LOCKED"));
        handles(QStringLiteral("HANDLE"), tr("Path Handles"));
        handles(QStringLiteral("SPEED_HANDLE"), tr("Speed Handles"));
    } else if (cls == QLatin1String("CKeyframeRot") || cls == QLatin1String("CKeyframeScale")) {
        f->addFloats(QStringLiteral("XYZ"), xyz, cls == QLatin1String("CKeyframeRot") ? tr("Rotation") : tr("Scale"));
        if (cls == QLatin1String("CKeyframeScale"))
            f->addBool(QStringLiteral("LOCK"));
        handles(handleObject(cls, curve), tr("Handles (%1)").arg(QLatin1Char("XYZ"[std::clamp(curve, 0, 2)])));
    } else if (cls == QLatin1String("CKeyframeFloat")) {
        QWidget *r = f->addNumber(QStringLiteral("VALUE"));
        Q_UNUSED(r);
        handles(QStringLiteral("HANDLE"), tr("Handles"));
    } else if (cls == QLatin1String("CKeyframeInt") || cls == QLatin1String("CKeyframeBool")) {
        if (cls == QLatin1String("CKeyframeInt"))
            f->addNumber(QStringLiteral("VALUE"));
        else
            f->addBool(QStringLiteral("VALUE"));
    } else if (cls == QLatin1String("CKeyframeColorRGBA") || cls == QLatin1String("CKeyframeColorRGB")) {
        f->addColor(QStringLiteral("VALUE"));
        handles(handleObject(cls, curve), tr("Handles (%1)").arg(QLatin1Char("RGBA"[std::clamp(curve, 0, 3)])));
    } else if (cls == QLatin1String("CKeyframeAction")) {
        f->addTextEdit(QStringLiteral("VALUE"), tr("Command"));
        f->addSegmented(QStringLiteral("MODE"), tr("Type"));
        f->addSegmented(QStringLiteral("DIRECTION"), tr("Dir"));
    } else if (cls == QLatin1String("CVKeyframePushButton")) {
        // A plugin button's key: the play direction in which it presses the button (TL§1.5).
        f->addSegmented(QStringLiteral("DIRECTION"), tr("Direction"));
        f->addNote(tr("Presses the plugin's \"%1\" button when the director plays over this key in this direction.").arg(c->name));
    } else if (cls == QLatin1String("CKeyframeMaterial")) {
        f->addColor(QStringLiteral("VALUE*COLOR"));
        f->addNumber(QStringLiteral("VALUE*ALPHA"), {}, QStringLiteral("%"));
    } else if (cls == QLatin1String("CVKeyframeTarga3200Clip")) {
        // The Clip Key Frame Editor (clip-channels.md CL§4.2, §7).
        f->addLine(QStringLiteral("CLIPNAME"));
        {
            auto *browse = new QPushButton(tr("Browse…"), f);
            browse->setObjectName(QStringLiteral("clipKeyBrowse"));
            f->addCustomRow(QString(), browse);
            const QString key = k;
            EngineController *engine = m_ctx.engine;
            connect(browse, &QPushButton::clicked, this, [this, engine, key, m] {
                CommandBackend *link = engine ? engine->link() : nullptr;
                if (!link)
                    return;
                QString chosen;
                if (link->capabilities().hasToken(QStringLiteral("clip-channels"))) {
                    ClipBrowserDialog d(link, engine->sceneHandle(), this);
                    if (d.exec() == QDialog::Accepted)
                        chosen = d.chosen();
                } else {
                    chosen = QFileDialog::getOpenFileName(this, tr("Clip"));
                }
                if (chosen.isEmpty())
                    return;
                link->send(cmd::rememberStart({key}, tr("Clip")));
                link->send(key + QStringLiteral("*CLIPNAME SET ") + ReplyParser::quote(chosen));
                link->send(cmd::rememberEnd(), m, [m](const EngineReply &) { m->refresh(); });
            });
        }
        f->addReadOnly(QStringLiteral("TIME_END"));
        f->addReadOnly(QStringLiteral("DURATION"));
        f->addBool(QStringLiteral("LOCK_CLIP_LENGTH"));
        f->addBool(QStringLiteral("BEFORE_START_SHOW_BLACK"));
        f->addBool(QStringLiteral("AFTER_END_SHOW_BLACK"));
        f->addLine(QStringLiteral("START"));
        f->addLine(QStringLiteral("END"));
        f->addNumber(QStringLiteral("LOOPCOUNT"));
        f->addLine(QStringLiteral("LOOPIN"));
        f->addLine(QStringLiteral("LOOPOUT"));
    } else {
        f->addNote(tr("These keys are shown read-only."));
    }
    Q_UNUSED(m);
}

void StageObjectEditor::buildEvent(const QString &ev)
{
    m_subject = ev;
    m_title->setText(tr("Event"));
    makeModel(eventFields(), {m_ctx.engine->sceneHandle(), QString(), ev});
    ui::EditorForm *f = m_form;
    props::PropertyModel *m = m_model;
    f->addLine(QStringLiteral("NAME"));
    f->addNumber(QStringLiteral("TIME"), {}, QStringLiteral(" s"));
    f->addSegmented(QStringLiteral("VALUE"));
    QWidget *len = f->addNumber(QStringLiteral("PAUSE_LENGTH"), {}, QStringLiteral(" s"));
    f->showWhen(len, [m] { return m->value(QStringLiteral("VALUE")).value.toString() == QLatin1String("PAUSE"); });
    f->addSegmented(QStringLiteral("DIRECTION"));
}

// ---------------------------------------------------------------------------
// StageDock

StageDock::StageDock(StageController *controller, ui::PanelContext ctx, QWidget *parent)
    : QWidget(parent)
    , m_controller(controller)
    , m_ctx(ctx)
{
    setObjectName(QStringLiteral("stageDock"));
    m_state = new StageViewState(controller->session(), controller, this);
    auto *outer = new QHBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);
    m_hsplit = new QSplitter(Qt::Horizontal, this);
    outer->addWidget(m_hsplit);

    // 1. Stage tree area with its bar.
    auto *treeHost = new QWidget(m_hsplit);
    auto *tl = new QVBoxLayout(treeHost);
    tl->setContentsMargins(0, 0, 0, 0);
    tl->setSpacing(0);
    tl->addWidget(buildTreeBar());
    auto *treeRow = new QHBoxLayout;
    treeRow->setSpacing(0);
    m_tree = new StageTreePane(m_state, treeHost);
    treeRow->addWidget(m_tree, 1);
    m_vscroll = new QScrollBar(Qt::Vertical, treeHost);
    treeRow->addWidget(m_vscroll);
    tl->addLayout(treeRow, 1);
    // spacer the height of the ruler so rows stay aligned with the dopesheet
    auto *rulerSpacer = new QWidget(treeHost);
    rulerSpacer->setFixedHeight(0);
    tl->addWidget(rulerSpacer);
    m_hsplit->addWidget(treeHost);

    // 2. Stage editor area: top bar, dopesheet, ruler, spline editor, bottom bar.
    auto *editorArea = new QWidget(m_hsplit);
    auto *el = new QVBoxLayout(editorArea);
    el->setContentsMargins(0, 0, 0, 0);
    el->setSpacing(0);
    el->addWidget(buildTopBar());
    m_vsplit = new QSplitter(Qt::Vertical, editorArea);
    auto *dopeHost = new QWidget(m_vsplit);
    auto *dl = new QVBoxLayout(dopeHost);
    dl->setContentsMargins(0, 0, 0, 0);
    dl->setSpacing(0);
    m_dope = new DopesheetPane(m_state, dopeHost);
    dl->addWidget(m_dope, 1);
    m_ruler = new TimeRuler(m_state, dopeHost);
    dl->addWidget(m_ruler);
    m_vsplit->addWidget(dopeHost);
    m_spline = new SplinePane(m_state, m_vsplit);
    m_vsplit->addWidget(m_spline);
    m_vsplit->setStretchFactor(0, 3);
    m_vsplit->setStretchFactor(1, 2);
    el->addWidget(m_vsplit, 1);
    el->addWidget(buildBottomBar());
    m_hsplit->addWidget(editorArea);

    // 3. Stage object editor (the bottom bar's "i").
    m_editorHost = new QWidget(m_hsplit);
    auto *ol = new QVBoxLayout(m_editorHost);
    ol->setContentsMargins(0, 0, 0, 0);
    m_editor = new StageObjectEditor(m_state, ctx, m_editorHost);
    ol->addWidget(m_editor);
    m_editorHost->setMinimumWidth(260);
    m_hsplit->addWidget(m_editorHost);
    m_hsplit->setStretchFactor(0, 0);
    m_hsplit->setStretchFactor(1, 1);
    m_hsplit->setStretchFactor(2, 0);
    m_hsplit->setSizes({220, 800, 320});
    QSettings s;
    const QByteArray hs = s.value(QStringLiteral("stage/hsplit")).toByteArray();
    if (!hs.isEmpty())
        m_hsplit->restoreState(hs);
    const QByteArray vs = s.value(QStringLiteral("stage/vsplit")).toByteArray();
    if (!vs.isEmpty())
        m_vsplit->restoreState(vs);
    connect(m_hsplit, &QSplitter::splitterMoved, this, [this] { QSettings().setValue(QStringLiteral("stage/hsplit"), m_hsplit->saveState()); });
    connect(m_vsplit, &QSplitter::splitterMoved, this, [this] { QSettings().setValue(QStringLiteral("stage/vsplit"), m_vsplit->saveState()); });

    connect(m_state, &StageViewState::rowsChanged, this, [this] {
        updateScrollBar();
        updateEnabled();
    });
    connect(m_state, &StageViewState::viewChanged, this, &StageDock::updateScrollBar);
    connect(m_state, &StageViewState::selectionChanged, this, &StageDock::updateEnabled);
    connect(m_vscroll, &QScrollBar::valueChanged, m_state, &StageViewState::setScrollY);
    connect(m_tree, &StageTreePane::contextMenuRequested, this, &StageDock::treeContextMenu);
    connect(m_dope, &DopesheetPane::rowContextMenu, this, &StageDock::treeContextMenu);
    connect(m_dope, &DopesheetPane::keyContextMenu, this, &StageDock::keyContextMenu);
    connect(m_dope, &DopesheetPane::keyDoubleClicked, this, [this](const QString &k) {
        m_state->setCurrentKey(k);
        m_editorHost->show();
    });
    StageSession *ss = controller->session();
    connect(ss, &StageSession::statusMessage, this, &StageDock::statusMessage);
    connect(ss, &StageSession::errorMessage, this, &StageDock::statusMessage);
    connect(ss, &StageSession::refreshed, this, [this] {
        // First data of a scene: show the whole animation.
        static QString lastScene;
        if (lastScene != m_controller->session()->scene() && m_controller->session()->hasData()) {
            lastScene = m_controller->session()->scene();
            double end = 1;
            for (const QString &d : m_controller->session()->model().topLevelDirectors())
                end = std::max(end, m_controller->session()->model().directorEnd(d));
            m_state->zoomToRange(0, std::min(end, 600.0), std::max(400, m_dope->width()));
        }
    });
    // The spline editor's channel follows the scene selection only via stage clicks.
    connect(m_state, &StageViewState::selectionChanged, this, [this] {
        const Channel *c = m_controller->session()->model().channel(m_state->currentChannel());
        const int curves = c ? (c->splineCount >= 0 ? c->splineCount : defaultSplineCount(c->cls)) : 0;
        for (int i = 0; i < m_curveButtons.size(); ++i) {
            m_curveButtons[i]->setEnabled(i < curves);
            m_curveButtons[i]->setChecked(i == m_state->currentCurve());
        }
    });
    buildShortcuts();
    updateEnabled();
}

QWidget *StageDock::buildTreeBar()
{
    QWidget *b = ui::bar(QStringLiteral("stageTreeBar"), this, 26);
    auto *l = static_cast<QHBoxLayout *>(b->layout());
    auto *expand = ui::toolButton(b, QStringLiteral("plus"), tr("Expand all"));
    connect(expand, &QToolButton::clicked, this, [this] { m_state->setAllExpanded(true); });
    l->addWidget(expand);
    auto *collapse = ui::toolButton(b, QStringLiteral("minus"), tr("Collapse all"));
    connect(collapse, &QToolButton::clicked, this, [this] { m_state->setAllExpanded(false); });
    l->addWidget(collapse);
    auto *add = ui::toolButton(b, QStringLiteral("stage-add-director"),
                               tr("Add Director (at the top level, or under the selected director)"));
    add->setObjectName(QStringLiteral("addDirectorButton"));
    connect(add, &QToolButton::clicked, this, [this] { addDirector(true); });
    l->addWidget(add);
    auto *action = ui::toolButton(b, QStringLiteral("stage-add-action"), tr("Add Action Channel to the active director"));
    action->setObjectName(QStringLiteral("addActionButton"));
    connect(action, &QToolButton::clicked, this, [this] {
        StageSession *ss = m_controller->session();
        ss->addActionChannel(ss->activeDirector());
    });
    l->addWidget(action);
    l->addStretch(1);
    return b;
}

QWidget *StageDock::buildTopBar()
{
    QWidget *b = ui::bar(QStringLiteral("stageTopBar"), this, 26);
    auto *l = static_cast<QHBoxLayout *>(b->layout());
    auto add = [&](const char *icon, const QString &tip, auto fn, bool needsKeys = false) {
        auto *t = ui::toolButton(b, QString::fromLatin1(icon), tip);
        connect(t, &QToolButton::clicked, this, fn);
        l->addWidget(t);
        if (needsKeys)
            m_needsKeys << t;
        return t;
    };
    add("key-add", tr("Add Key Frame at the marker (selected channels)"), [this] { addKeysAtMarker(); });
    add("key-delete", tr("Delete the selected key frames"), [this] { deleteSelection(); }, true);
    add("event-add", tr("Add Stop at the marker (active director)"), [this] { addEventAtMarker(QStringLiteral("STOP")); });
    add("event-delete", tr("Delete the selected stops / tags"), [this] {
        QStringList evs(m_state->selectedEvents().begin(), m_state->selectedEvents().end());
        m_controller->session()->deleteEvents(evs);
    });
    l->addWidget(ui::separator(b));
    struct P {
        const char *icon;
        const char *tip;
        const char *preset;
    };
    const P presets[] = {{"interp-ll", "Linear L+R", "LINEAR_LINEAR"},
                         {"interp-sl", "Smooth L, Linear R", "SMOOTH_LINEAR"},
                         {"interp-ls", "Linear L, Smooth R", "LINEAR_SMOOTH"},
                         {"interp-ss", "Smooth L+R", "SMOOTH_SMOOTH"},
                         {"interp-tan", "Tangential", "TANGENTIAL"}};
    for (const P &p : presets) {
        const QString preset = QString::fromLatin1(p.preset);
        add(p.icon, tr(p.tip), [this, preset] { setInterpolation(preset); }, true);
    }
    l->addStretch(1);
    m_search = new QLineEdit(b);
    m_search->setPlaceholderText(tr("Search keys…"));
    m_search->setFixedWidth(150);
    m_search->setClearButtonEnabled(true);
    connect(m_search, &QLineEdit::returnPressed, this, [this] { search(+1); });
    l->addWidget(m_search);
    auto *gear = ui::toolButton(b, QStringLiteral("gear"), tr("Stage settings"));
    auto *menu = new QMenu(gear);
    QAction *empty = menu->addAction(tr("Show Empty Channels"));
    empty->setCheckable(true);
    connect(empty, &QAction::toggled, m_state, &StageViewState::setShowEmpty);
    QAction *keys = menu->addAction(tr("Show Key Buttons in the Property Editors"));
    keys->setCheckable(true);
    keys->setChecked(ui::KeyButton::visibleByDefault());
    connect(keys, &QAction::toggled, this, [](bool on) {
        ui::KeyButton::setVisibleByDefault(on);
        QSettings().setValue(QStringLiteral("stage/showKeyButtons"), on);
        for (QWidget *w : QApplication::allWidgets())
            if (auto *kb = qobject_cast<ui::KeyButton *>(w))
                kb->setVisible(on);
    });
    gear->setMenu(menu);
    gear->setPopupMode(QToolButton::InstantPopup);
    l->addWidget(gear);
    return b;
}

QWidget *StageDock::buildBottomBar()
{
    QWidget *b = ui::bar(QStringLiteral("stageBottomBar"), this, 26);
    auto *l = static_cast<QHBoxLayout *>(b->layout());
    m_unit = new QComboBox(b);
    m_unit->addItem(tr("Seconds"), int(TimeUnit::Seconds));
    m_unit->addItem(tr("Frames"), int(TimeUnit::Frames));
    m_unit->addItem(tr("Fields"), int(TimeUnit::Fields));
    const int savedUnit = QSettings().value(QStringLiteral("stage/unit"), int(TimeUnit::Fields)).toInt();
    m_unit->setCurrentIndex(std::clamp(savedUnit, 0, 2));
    m_state->setUnit(TimeUnit(m_unit->currentData().toInt()));
    m_controller->setUnit(TimeUnit(m_unit->currentData().toInt()));
    connect(m_unit, &QComboBox::activated, this, [this](int i) {
        const TimeUnit u = TimeUnit(m_unit->itemData(i).toInt());
        m_state->setUnit(u);
        m_controller->setUnit(u);
        QSettings().setValue(QStringLiteral("stage/unit"), int(u));
    });
    l->addWidget(m_unit);
    auto *std1 = ui::toolButton(b, QStringLiteral("zoom-standard"), tr("Zoom to standard (1 s = 200 px)"));
    connect(std1, &QToolButton::clicked, this, [this] {
        m_state->setMapping(m_state->markerTime() - 1.0, 200);
        m_spline->resetValues();
    });
    l->addWidget(std1);
    auto *fit = ui::toolButton(b, QStringLiteral("zoom-fit"), tr("Zoom to whole spline (Shift+Q)"));
    fit->setObjectName(QStringLiteral("zoomFitButton"));
    connect(fit, &QToolButton::clicked, this, [this] {
        const Channel *c = m_controller->session()->model().channel(m_state->currentChannel());
        if (c && !c->keys.isEmpty())
            m_state->zoomToRange(m_state->keyStageTime(*c, c->keys.first()), m_state->keyStageTime(*c, c->keys.last()),
                                 m_dope->width());
        m_spline->fitValues();
    });
    l->addWidget(fit);
    l->addWidget(ui::separator(b));
    for (int i = 0; i < 3; ++i) {
        auto *t = new QToolButton(b);
        t->setText(QString::number(i + 1));
        t->setToolTip(tr("Show spline %1").arg(i + 1));
        t->setCheckable(true);
        t->setAutoRaise(true);
        t->setFixedSize(22, 22);
        connect(t, &QToolButton::clicked, this, [this, i] {
            m_state->setCurrentCurve(i);
            for (int j = 0; j < m_curveButtons.size(); ++j)
                m_curveButtons[j]->setChecked(j == i);
        });
        m_curveButtons << t;
        l->addWidget(t);
    }
    l->addWidget(ui::separator(b));
    m_info = ui::toolButton(b, QStringLiteral("view-info"), tr("Show Info (Ctrl+I)"), true);
    m_info->setChecked(true);
    connect(m_info, &QToolButton::toggled, this, [this](bool on) { m_state->setShowInfo(on); });
    l->addWidget(m_info);
    auto *grid = ui::toolButton(b, QStringLiteral("grid"), tr("Show Grid"), true);
    grid->setChecked(true);
    connect(grid, &QToolButton::toggled, m_state, &StageViewState::setShowGrid);
    l->addWidget(grid);
    auto *snap = ui::toolButton(b, QStringLiteral("snap"), tr("Snap to Grid (Ctrl+G)"), true);
    snap->setObjectName(QStringLiteral("snapButton"));
    snap->setChecked(true);
    connect(snap, &QToolButton::toggled, this, [this](bool on) { m_state->setSnap(on); });
    l->addWidget(snap);
    auto *gw = new QSpinBox(b);
    gw->setRange(1, 1000);
    gw->setValue(10);
    gw->setPrefix(tr("grid "));
    gw->setSuffix(QStringLiteral(" f"));
    gw->setToolTip(tr("Grid width in fields"));
    connect(gw, &QSpinBox::valueChanged, m_state, &StageViewState::setGridFields);
    l->addWidget(gw);
    l->addStretch(1);
    auto *i = new QToolButton(b);
    i->setText(QStringLiteral("i"));
    i->setToolTip(tr("Show / hide the Stage object editor (Ctrl+1)"));
    i->setCheckable(true);
    i->setChecked(true);
    i->setAutoRaise(true);
    i->setFixedSize(22, 22);
    connect(i, &QToolButton::toggled, this, [this](bool on) { m_editorHost->setVisible(on); });
    l->addWidget(i);
    return b;
}

void StageDock::buildShortcuts()
{
    auto sc = [this](const QKeySequence &k, auto fn) {
        auto *s = new QShortcut(k, this);
        s->setContext(Qt::WidgetWithChildrenShortcut);
        connect(s, &QShortcut::activated, this, fn);
    };
    StageController *c = m_controller;
    sc(QKeySequence(Qt::Key_Delete), [this] { deleteSelection(); });
    sc(QKeySequence::Copy, [this] { copyKeys(); });
    sc(QKeySequence::Paste, [this] { pasteKeys(); });
    sc(QKeySequence(Qt::CTRL | Qt::Key_R), [this] { reverseKeys(); });
    sc(QKeySequence(Qt::Key_Return), [c] {
        c->setReverse(false);
        c->play();
    });
    sc(QKeySequence(Qt::SHIFT | Qt::Key_Return), [c] {
        c->setReverse(true);
        c->play();
    });
    sc(QKeySequence(Qt::Key_Space), [c] {
        if (c->playback()->isPlaying())
            c->stop();
        else
            c->continuePlay();
    });
    sc(QKeySequence(Qt::Key_Left), [c] { c->stepFields(-5); });
    sc(QKeySequence(Qt::Key_Right), [c] { c->stepFields(5); });
    sc(QKeySequence(Qt::CTRL | Qt::Key_Left), [c] { c->stepFields(-1); });
    sc(QKeySequence(Qt::CTRL | Qt::Key_Right), [c] { c->stepFields(1); });
    sc(QKeySequence(Qt::ALT | Qt::Key_Left), [c] { c->stepFields(-int(std::lround(c->session()->rate().fieldsPerSecond))); });
    sc(QKeySequence(Qt::ALT | Qt::Key_Right), [c] { c->stepFields(int(std::lround(c->session()->rate().fieldsPerSecond))); });
    sc(QKeySequence(Qt::Key_Home), [this] { m_state->setMapping(0, m_state->pxPerSec()); });
    sc(QKeySequence(Qt::CTRL | Qt::Key_Home), [this, c] {
        m_state->setMapping(0, m_state->pxPerSec());
        c->toStart();
    });
    sc(QKeySequence(Qt::Key_End), [this, c] {
        const double end = c->session()->model().directorEnd(c->session()->activeDirector());
        m_state->setMapping(end - m_dope->width() / m_state->pxPerSec() + 0.25, m_state->pxPerSec());
    });
    sc(QKeySequence(Qt::CTRL | Qt::Key_End), [c] { c->toEnd(); });
    sc(QKeySequence(Qt::Key_M), [this] { m_state->setMapping(m_state->markerTime() - m_dope->width() / m_state->pxPerSec() / 2,
                                                             m_state->pxPerSec()); });
    sc(QKeySequence(Qt::Key_Z), [this] { m_state->zoomAround(m_state->xAt(m_state->markerTime()), 1.25); });
    sc(QKeySequence(Qt::Key_Y), [this] { m_state->zoomAround(m_state->xAt(m_state->markerTime()), 1.25); });
    sc(QKeySequence(Qt::Key_X), [this] { m_state->zoomAround(m_state->xAt(m_state->markerTime()), 0.8); });
    sc(QKeySequence(Qt::Key_F2), [this] { m_tree->startRename(m_state->currentRow()); });
    sc(QKeySequence(Qt::CTRL | Qt::Key_G), [this] {
        if (auto *b = findChild<QToolButton *>(QStringLiteral("snapButton")))
            b->toggle();
    });
    sc(QKeySequence(Qt::CTRL | Qt::Key_I), [this] { m_info->toggle(); });
    sc(QKeySequence(Qt::SHIFT | Qt::Key_Q), [this] {
        if (auto *b = findChild<QToolButton *>(QStringLiteral("zoomFitButton")))
            b->click();
    });
    sc(QKeySequence(Qt::CTRL | Qt::Key_8), [this] { m_unit->setCurrentIndex(0); emit m_unit->activated(0); });
    sc(QKeySequence(Qt::CTRL | Qt::Key_9), [this] { m_unit->setCurrentIndex(1); emit m_unit->activated(1); });
    sc(QKeySequence(Qt::CTRL | Qt::Key_0), [this] { m_unit->setCurrentIndex(2); emit m_unit->activated(2); });
    sc(QKeySequence(Qt::CTRL | Qt::Key_1), [this] { m_editorHost->setVisible(!m_editorHost->isVisible()); });
    sc(QKeySequence(Qt::CTRL | Qt::Key_2), [this] { setViewMode(2); });
    sc(QKeySequence(Qt::CTRL | Qt::Key_3), [this] { setViewMode(3); });
    sc(QKeySequence(Qt::CTRL | Qt::Key_4), [this] { setViewMode(4); });
    sc(QKeySequence(Qt::CTRL | Qt::Key_F), [this] { m_search->setFocus(); });
    sc(QKeySequence(Qt::Key_Tab), [this] {
        // next key in the current channel
        const Channel *ch = m_controller->session()->model().channel(m_state->currentChannel());
        if (!ch || ch->keys.isEmpty())
            return;
        int idx = -1;
        for (int i = 0; i < ch->keys.size(); ++i)
            if (ch->keys[i].handle == m_state->currentKey())
                idx = i;
        const int n = (idx + 1) % int(ch->keys.size());
        if (!ch->keys[n].handle.isEmpty())
            m_state->selectKeys({ch->keys[n].handle});
    });
}

void StageDock::setViewMode(int mode)
{
    const int total = m_vsplit->height();
    if (mode == 2)
        m_vsplit->setSizes({total, 0});
    else if (mode == 3)
        m_vsplit->setSizes({0, total});
    else
        m_vsplit->setSizes({total * 3 / 5, total * 2 / 5});
}

void StageDock::updateScrollBar()
{
    const QSignalBlocker b(m_vscroll);
    m_vscroll->setRange(0, std::max(0, m_state->contentHeight() - m_tree->height()));
    m_vscroll->setPageStep(std::max(1, m_tree->height()));
    m_vscroll->setSingleStep(m_state->rowHeight());
    m_vscroll->setValue(m_state->scrollY());
}

void StageDock::updateEnabled()
{
    const bool keys = !m_state->selectedKeys().isEmpty();
    for (QToolButton *b : std::as_const(m_needsKeys))
        b->setEnabled(keys);
}

void StageDock::showEvent(QShowEvent *e)
{
    QWidget::showEvent(e);
    m_controller->session()->setPolling(true); // A§10.2 item 4
    m_controller->session()->setGestureCheck([this] { return m_state->dragging(); });
}

void StageDock::hideEvent(QHideEvent *e)
{
    QWidget::hideEvent(e);
    m_controller->session()->setPolling(false);
}

// --- actions -------------------------------------------------------------------

void StageDock::addDirector(bool asChild)
{
    StageSession *ss = m_controller->session();
    if (ss->scene().isEmpty())
        return;
    // The first director of an empty stage is "Default" (guide).
    const QString base = ss->model().directorHandles().isEmpty() ? QStringLiteral("Default") : QStringLiteral("Director");
    QString parent;
    const int r = m_state->currentRow();
    if (asChild && r >= 0 && r < m_state->rows().size() && m_state->rows()[r].kind == RowKind::Director
        && m_state->selectedRows().contains(r))
        parent = m_state->rows()[r].handle;
    StageController *c = m_controller;
    ss->addDirector(ss->uniqueDirectorName(base), parent, [c](const QString &h) {
        if (!h.isEmpty())
            c->userPickedDirector(h);
    });
}

void StageDock::addKeysAtMarker()
{
    const QStringList chans = m_state->selectedChannels();
    if (chans.isEmpty()) {
        emit statusMessage(tr("Select channel rows to add keys (or use a property's key button)."));
        return;
    }
    m_controller->session()->addKeysAtMarker(chans);
}

void StageDock::deleteSelection()
{
    StageSession *ss = m_controller->session();
    if (!m_state->selectedKeys().isEmpty()) {
        QStringList keys(m_state->selectedKeys().begin(), m_state->selectedKeys().end());
        keys.sort();
        ss->deleteKeys(keys);
        m_state->clearKeySelection();
        return;
    }
    if (!m_state->selectedEvents().isEmpty()) {
        QStringList evs(m_state->selectedEvents().begin(), m_state->selectedEvents().end());
        ss->deleteEvents(evs);
        m_state->clearKeySelection();
        return;
    }
    // Rows: channels (their keys, A§4.7), actors, directors.
    QStringList chans;
    for (int r : m_state->selectedRows()) {
        const VisRow &v = m_state->rows()[r];
        if (v.kind == RowKind::Channel)
            chans << v.handle;
        else if (v.kind == RowKind::Actor)
            ss->deleteActor(v.director, v.actor);
        else if (v.kind == RowKind::Director) {
            if (!ss->model().channelsOf(v.handle).isEmpty()
                && QMessageBox::question(this, tr("Delete Director"),
                                         tr("Delete \"%1\" and all its channels?").arg(v.name))
                       != QMessageBox::Yes)
                continue;
            ss->deleteDirector(v.handle);
        }
    }
    if (!chans.isEmpty())
        ss->deleteChannels(chans);
}

void StageDock::addEventAtMarker(const QString &type)
{
    StageSession *ss = m_controller->session();
    const QString d = ss->activeDirector();
    if (d.isEmpty()) {
        emit statusMessage(tr("No director to add a %1 to.").arg(type.toLower()));
        return;
    }
    ss->addEvent(d, m_state->markerTime(), type);
}

void StageDock::setInterpolation(const QString &preset)
{
    QStringList keys(m_state->selectedKeys().begin(), m_state->selectedKeys().end());
    keys.sort();
    m_controller->session()->setInterpolation(keys, preset);
}

void StageDock::copyKeys()
{
    QStringList keys(m_state->selectedKeys().begin(), m_state->selectedKeys().end());
    keys.sort();
    m_controller->session()->copyKeys(keys);
}

void StageDock::reverseKeys()
{
    QStringList keys(m_state->selectedKeys().begin(), m_state->selectedKeys().end());
    keys.sort();
    m_controller->session()->reverseKeys(keys);
}

void StageDock::pasteKeys()
{
    m_controller->session()->pasteKeys(m_state->selectedChannels(), m_state->markerTime());
}

void StageDock::search(int dir)
{
    const QString text = m_search->text().trimmed();
    if (text.isEmpty())
        return;
    const StageModel &m = m_controller->session()->model();
    QStringList hits;
    for (const QString &ch : m.channelHandles())
        if (const Channel *c = m.channel(ch))
            for (const Key &k : c->keys)
                if (!k.handle.isEmpty() && k.data.name.contains(text, Qt::CaseInsensitive))
                    hits << k.handle;
    if (hits.isEmpty()) {
        emit statusMessage(tr("No key named like \"%1\"").arg(text));
        return;
    }
    m_searchIndex = (m_searchIndex + dir + int(hits.size())) % int(hits.size());
    const QString k = hits[m_searchIndex];
    m_state->selectKeys({k});
    QString ch;
    m.findKey(k, &ch, nullptr);
    m_state->ensureRowVisible(m_state->rowOfChannel(ch), m_dope->height());
    emit statusMessage(tr("%1 found").arg(hits.size()));
}

void StageDock::showChannel(const QString &channel)
{
    const int r = m_state->rowOfChannel(channel);
    if (r < 0) {
        // Possibly a hidden empty channel or a collapsed branch: expand all.
        m_state->setAllExpanded(true);
    }
    const int r2 = m_state->rowOfChannel(channel);
    if (r2 >= 0) {
        m_state->selectRow(r2, Qt::NoModifier);
        m_state->ensureRowVisible(r2, m_dope->height());
    }
}

void StageDock::showContainer(int handle)
{
    const QString actor = QStringLiteral("#%1").arg(handle);
    const QString active = m_controller->session()->activeDirector();
    int first = -1;
    for (int i = 0; i < m_state->rows().size(); ++i) {
        const VisRow &v = m_state->rows()[i];
        if (v.kind == RowKind::Actor && v.actor == actor) {
            if (first < 0 || v.director == active)
                first = i;
            if (v.director == active)
                break;
        }
    }
    if (first >= 0) {
        m_state->selectRow(first, Qt::NoModifier);
        m_state->ensureRowVisible(first, m_dope->height());
    }
}

// --- context menus (ui §2.5) ------------------------------------------------------

void StageDock::actorMenu(QMenu *menu, const VisRow &v)
{
    StageSession *ss = m_controller->session();
    const QString scene = ss->scene();
    auto addItem = [&](QMenu *sub, const QString &label, const QString &owner, const QString &prop) {
        AnimField f;
        f.scene = scene;
        f.owner = owner;
        f.property = prop;
        f.label = label;
        QAction *a = sub->addAction(label, this, [ss, f, d = v.director] { ss->createChannel(f, d); });
        a->setEnabled(!ss->index()->channelIn(f, v.director).isEmpty() ? false : true); // disabled when it exists (guide)
    };
    if (v.cls == QLatin1String("Rendercamera")) {
        const QString n = v.name.mid(6); // "Camera7" -> 7
        const QString owner = scene + QStringLiteral("*CAMERA") + n;
        QMenu *cam = menu->addMenu(tr("Camera"));
        for (const auto &[label, prop] : {std::pair{"Position", "POSITION"}, std::pair{"Pan", "PAN"}, std::pair{"Tilt", "TILT"},
                                          std::pair{"Twist", "TWIST"}, std::pair{"Zoom", "ZOOM"}})
            addItem(cam, tr(label), owner, QString::fromLatin1(prop));
        return;
    }
    if (v.cls != QLatin1String("CONTAINER"))
        return;
    const QString c = v.actor;
    QMenu *tr1 = menu->addMenu(tr("Transformation"));
    addItem(tr1, tr("Position"), c + QStringLiteral("*TRANSFORMATION"), QStringLiteral("POSITION"));
    addItem(tr1, tr("Rotation"), c + QStringLiteral("*TRANSFORMATION"), QStringLiteral("ROTATION"));
    addItem(tr1, tr("Scaling"), c + QStringLiteral("*TRANSFORMATION"), QStringLiteral("SCALING"));
    QMenu *cont = menu->addMenu(tr("Container"));
    addItem(cont, tr("Active"), c, QStringLiteral("ACTIVE"));
    // Sub-objects present on the container (scene tree items).
    const SceneTreeRow *row = m_ctx.engine->sceneTree()->row(c.mid(1).toInt());
    if (!row)
        return;
    for (const TreeItem &it : row->items) {
        if (it.kind == TreeItem::Kind::Material) {
            addItem(cont, tr("Material"), c, QStringLiteral("MATERIAL"));
        } else if (it.kind == TreeItem::Kind::BuiltIn && it.name == QLatin1String("ALPHA")) {
            addItem(menu->addMenu(tr("Alpha")), tr("Alpha"), c + QStringLiteral("*ALPHA"), QStringLiteral("ALPHA"));
        } else if (it.kind == TreeItem::Kind::BuiltIn && it.name == QLatin1String("EXPERT")) {
            addItem(menu->addMenu(tr("Expert")), tr("Line Width"), c + QStringLiteral("*EXPERT"), QStringLiteral("WIREFRAME_WIDTH"));
        } else if (it.kind == TreeItem::Kind::BuiltIn && it.name == QLatin1String("LIGHT")) {
            QMenu *l = menu->addMenu(tr("Light"));
            for (const auto &[label, prop] : {std::pair{"Color", "COLOR"}, std::pair{"Intensity", "INTENSITY"}, std::pair{"Radius", "RADIUS"},
                                              std::pair{"Inner Cone Angle", "INNER_CONE_ANGLE"},
                                              std::pair{"Outer Cone Angle", "OUTER_CONE_ANGLE"}})
                addItem(l, tr(label), c + QStringLiteral("*LIGHT"), QString::fromLatin1(prop));
        } else if (it.kind == TreeItem::Kind::MaterialDefinition) {
            QMenu *md = menu->addMenu(tr("MaterialDefinition"));
            for (const auto &[label, prop] :
                 {std::pair{"Base Color", "BASE_COLOR"}, std::pair{"Ambient Color", "AMBIENT_COLOR"},
                  std::pair{"Diffuse Color", "DIFFUSE_COLOR"}, std::pair{"Specular Color", "SPECULAR_COLOR"},
                  std::pair{"Emissive Color", "EMISSIVE_COLOR"}, std::pair{"Emissive Intensity", "EMISSIVE_INTENSITY"},
                  std::pair{"Shininess", "SHININESS"}, std::pair{"Reflectivity", "REFLECTIVITY"}, std::pair{"Rotation Angle", "ANGLE_UV"}})
                addItem(md, tr(label), c + QStringLiteral("*MATERIAL_DEFINITION"), QString::fromLatin1(prop));
        }
    }
}

void StageDock::treeContextMenu(int row, const QPoint &global)
{
    StageSession *ss = m_controller->session();
    QMenu menu;
    if (row < 0 || row >= m_state->rows().size()) {
        menu.addAction(tr("Add Director"), this, [this] { addDirector(false); })->setEnabled(!ss->scene().isEmpty());
        menu.exec(global);
        return;
    }
    if (!m_state->selectedRows().contains(row))
        m_state->selectRow(row, Qt::NoModifier);
    const VisRow v = m_state->rows()[row];
    switch (v.kind) {
    case RowKind::Director: {
        menu.addAction(tr("Rename"), this, [this, row] { m_tree->startRename(row); })->setShortcut(QKeySequence(Qt::Key_F2));
        menu.addAction(tr("Delete \"%1\"").arg(v.name), this, [this] { deleteSelection(); })->setShortcut(QKeySequence(Qt::Key_Delete));
        menu.addAction(tr("Copy Director"), this, [ss, h = v.handle] { ss->copyDirector(h); });
        menu.addAction(tr("Add Sub-Director"), this, [this] { addDirector(true); });
        menu.addAction(tr("Add Action Channel"), this, [ss, h = v.handle] { ss->addActionChannel(h); });
        QMenu *move = menu.addMenu(tr("Move"));
        const QStringList top = ss->model().topLevelDirectors();
        for (const QString &d : ss->model().directorHandles()) {
            if (d == v.handle)
                continue;
            const Director *dd = ss->model().director(d);
            if (!dd)
                continue;
            move->addAction(tr("Under %1").arg(dd->namePath), this, [ss, src = v.handle, d] { ss->moveDirector(src, d, QStringLiteral("UNDER")); });
            move->addAction(tr("After %1").arg(dd->namePath), this, [ss, src = v.handle, d] { ss->moveDirector(src, d, QStringLiteral("AFTER")); });
        }
        move->setEnabled(!move->isEmpty());
        Q_UNUSED(top);
        QMenu *scene = menu.addMenu(tr("Scene"));
        AnimField cc;
        cc.scene = ss->scene();
        cc.owner = ss->scene();
        cc.property = QStringLiteral("CURRENT_CAMERA");
        cc.label = QStringLiteral("currentCamera");
        scene->addAction(QStringLiteral("currentCamera"), this, [ss, cc, d = v.handle] { ss->createChannel(cc, d); })
            ->setEnabled(ss->index()->channelIn(cc, v.handle).isEmpty());
        // Live / Clip / GFX channels (clip-channels.md CL§4.1, §7; gfx-channels.md GFX§2.7, §8.6): Clip →
        // Clip<n> → Clip (the clip keys) and the DVE floats; Live → Live<n> and Gfx → GFX <n> → the DVE
        // floats. Filled when opened.
        for (const int kindNo : {0, 1, 2}) {
            const bool clip = kindNo == 1, gfx = kindNo == 2;
            QMenu *kind = menu.addMenu(gfx ? tr("Gfx") : clip ? tr("Clip") : tr("Live"));
            connect(kind, &QMenu::aboutToShow, kind, [this, kind, clip, gfx, ss, d = v.handle] {
                if (!kind->isEmpty())
                    return;
                static const char *const props[][2] = {{"POS_X", "PosX"},         {"POS_Y", "PosY"},         {"SIZE_X", "SizeX"},
                                                       {"SIZE_Y", "SizeY"},       {"CROP_LEFT", "CropLeft"}, {"CROP_RIGHT", "CropRight"},
                                                       {"CROP_TOP", "CropTop"},   {"CROP_BOTTOM", "CropBottom"}, {"CENTER_X", "CenterX"},
                                                       {"CENTER_Y", "CenterY"},   {"ALPHA", "Alpha"},        {"AUDIO_VOLUME", "AudioVolume"},
                                                       {"PRIORITY", "Priority"}};
                for (int n = 1; n <= 32; ++n) {
                    QMenu *ch = kind->addMenu((gfx ? QStringLiteral("GFX %1") : clip ? QStringLiteral("Clip%1") : QStringLiteral("Live%1")).arg(n));
                    auto add = [&](const QString &prop, const QString &label) {
                        AnimField f;
                        f.scene = ss->scene();
                        f.owner = gfx ? QStringLiteral("%1*GFX*%2").arg(ss->scene()).arg(n)
                                      : QStringLiteral("%1*VIDEO*%2*%3").arg(ss->scene(), clip ? QStringLiteral("CLIPIN") : QStringLiteral("VIDEOIN")).arg(n);
                        f.property = prop;
                        f.label = label;
                        ch->addAction(label, this, [ss, f, d] { ss->createChannel(f, d); })->setEnabled(ss->index()->channelIn(f, d).isEmpty());
                    };
                    if (clip) {
                        add(QStringLiteral("ID"), QStringLiteral("Clip"));
                        ch->addSeparator();
                    }
                    for (const auto &p : props)
                        add(QLatin1String(p[0]), QLatin1String(p[1]));
                }
            });
        }
        // The original's Group / Ungroup Directors and Aux, Super Channel, Image Channel and
        // Sequence entries are left out (OBC: removed, user decision 2026-11-20).
        menu.addSeparator();
        menu.addAction(tr("Add Stop at Marker"), this, [ss, this, h = v.handle] { ss->addEvent(h, m_state->markerTime(), QStringLiteral("STOP")); });
        menu.addAction(tr("Add Tag at Marker"), this, [ss, this, h = v.handle] { ss->addEvent(h, m_state->markerTime(), QStringLiteral("TAG")); });
        menu.addAction(tr("Properties"), this, [this] { m_editorHost->show(); });
        break;
    }
    case RowKind::Actor:
    case RowKind::SubObject:
        menu.addAction(tr("Delete Actor"), this, [ss, v] { ss->deleteActor(v.director, v.actor); });
        menu.addSeparator();
        actorMenu(&menu, v);
        break;
    case RowKind::Channel: {
        const Channel *c = ss->model().channel(v.handle);
        QAction *rename = menu.addAction(tr("Rename"), this, [this, row] { m_tree->startRename(row); });
        rename->setEnabled(c && c->isAction());
        rename->setShortcut(QKeySequence(Qt::Key_F2));
        menu.addAction(tr("Delete Channel"), this, [ss, h = v.handle] { ss->deleteChannels({h}); });
        if (c && c->isAction())
            menu.addAction(tr("Add Key at Marker"), this, [ss, h = v.handle] { ss->addKeysAtMarker({h}); });
        menu.addAction(tr("Select All Keys"), this, [this, c] {
            QSet<QString> keys;
            if (c)
                for (const Key &k : c->keys)
                    if (!k.handle.isEmpty())
                        keys.insert(k.handle);
            m_state->selectKeys(keys);
        });
        break;
    }
    }
    menu.exec(global);
}

void StageDock::keyContextMenu(const QString &key, const QPoint &global)
{
    Q_UNUSED(key);
    QMenu menu;
    menu.addAction(tr("Delete Key Frames"), this, [this] { deleteSelection(); })->setShortcut(QKeySequence::Delete);
    menu.addAction(tr("Copy"), this, [this] { copyKeys(); })->setShortcut(QKeySequence::Copy);
    menu.addAction(tr("Paste at Marker"), this, [this] { pasteKeys(); })->setEnabled(m_controller->session()->hasClipboard());
    QAction *rev = menu.addAction(tr("Reverse Order"), this, [this] { reverseKeys(); });
    rev->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_R));
    rev->setEnabled(m_state->selectedKeys().size() >= 2);
    QMenu *interp = menu.addMenu(tr("Interpolation"));
    for (const auto &[label, preset] : {std::pair{"Linear L+R", "LINEAR_LINEAR"}, std::pair{"Smooth L, Linear R", "SMOOTH_LINEAR"},
                                        std::pair{"Linear L, Smooth R", "LINEAR_SMOOTH"}, std::pair{"Smooth L+R", "SMOOTH_SMOOTH"},
                                        std::pair{"Tangential", "TANGENTIAL"}})
        interp->addAction(tr(label), this, [this, p = QString::fromLatin1(preset)] { setInterpolation(p); });
    menu.addAction(tr("Properties"), this, [this] { m_editorHost->show(); });
    menu.exec(global);
}

} // namespace obc::stage
