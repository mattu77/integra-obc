#include "ScreenSection.h"

#include "EditorForm.h"
#include "PropWidgets.h"

#include "EngineController.h"
#include "Theme.h"
#include "engine/CommandBackend.h"
#include "model/SceneSession.h"
#include "model/TreeCommands.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QVariant>

namespace obc::ui {

namespace st = props::screen;

namespace {

QToolButton *alignButton(QWidget *parent, const QString &icon, const QString &tip)
{
    auto *b = new QToolButton(parent);
    b->setObjectName(QStringLiteral("miniButton"));
    b->setIcon(theme::icon(icon));
    b->setIconSize(QSize(12, 12));
    b->setToolTip(tip);
    b->setFixedSize(16, 16);
    b->setFocusPolicy(Qt::NoFocus);
    return b;
}

QToolButton *textButton(QWidget *parent, const QString &icon, const QString &text, const QString &tip)
{
    auto *b = new QToolButton(parent);
    b->setObjectName(QStringLiteral("screenButton"));
    b->setIcon(theme::icon(icon));
    b->setIconSize(QSize(12, 12));
    b->setText(text);
    b->setToolTip(tip);
    b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    b->setAutoRaise(true);
    b->setFocusPolicy(Qt::NoFocus);
    return b;
}

NumberField *pixelField(QWidget *parent)
{
    auto *f = new NumberField(parent);
    f->setFloat(false);
    return f;
}

} // namespace

ScreenSection::ScreenSection(EditorForm *form, EngineController *engine, const QList<props::Target> &targets,
                             QObject *parent)
    : QObject(parent)
    , m_form(form)
    , m_engine(engine)
    , m_targets(targets)
{
    QWidget *host = form;
    static const char *axes[2] = {"X", "Y"};

    m_note = form->addNote(single() ? tr("Shown when the scene is rendered")
                                    : tr("Screen values are shown for one selected container"));

    // 1. Bounding Box: X Y + Left | Center | Right, Bottom | Center | Top.
    {
        auto *c = new QWidget(host);
        auto *v = new QVBoxLayout(c);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(1);
        auto *fields = new QHBoxLayout;
        fields->setSpacing(3);
        auto *aligns = new QHBoxLayout;
        aligns->setSpacing(3);
        static const char *icons[2][3] = {{"nav-first", "select-all", "nav-last"}, {"to-start", "select-all", "to-end"}};
        static const char *tips[2][3] = {{"Left", "Center", "Right"}, {"Bottom", "Center", "Top"}};
        static const char letters[2][3] = {{'L', 'C', 'R'}, {'B', 'C', 'T'}};
        for (int a = 0; a < 2; ++a) {
            auto *ax = new QLabel(QLatin1String(axes[a]), c);
            ax->setObjectName(QStringLiteral("axisLabel"));
            fields->addWidget(ax);
            m_box[a] = pixelField(c);
            fields->addWidget(m_box[a], 1);
            m_widgets << m_box[a];
            connectField(m_box[a], a, [this](int axis, double val) {
                return st::positionAxisSet(object(), axis, val, st::Ref::BoundingBox);
            }, a == 0 ? tr("Screen Position X") : tr("Screen Position Y"));
            auto *grp = new QHBoxLayout;
            grp->setSpacing(1);
            grp->addStretch(1);
            for (int w = 0; w < 3; ++w) {
                const QString tip = QLatin1String(tips[a][w]);
                auto *b = alignButton(c, QLatin1String(icons[a][w]), tip);
                grp->addWidget(b);
                m_widgets << b;
                const QChar letter = QLatin1Char(letters[a][w]);
                connect(b, &QToolButton::clicked, this, [this, a, letter, tip] {
                    run({st::positionAlign(object(), a, letter)}, tr("Align %1").arg(tip));
                });
            }
            grp->addStretch(1);
            aligns->addLayout(grp, 1);
        }
        v->addLayout(fields);
        v->addLayout(aligns);
        QWidget *row = form->addWidgetRow(tr("Bounding Box"), c);
        m_boxLabel = row->findChild<FieldLabel *>();
        if (m_boxLabel) {
            m_boxLabel->setToolTip(tr("Calculate screen position from bounding box"));
            connect(m_boxLabel, &FieldLabel::resetRequested, this, [this] {
                run({QStringLiteral("%1*SCREEN_POSITION SET 0 0 DONT_USE_AXIS_ORIGIN").arg(object())},
                    tr("Reset Bounding Box"));
            });
        }
    }
    // 2. Center (the pivot's screen position).
    {
        auto *c = new QWidget(host);
        auto *h = new QHBoxLayout(c);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(3);
        for (int a = 0; a < 2; ++a) {
            auto *ax = new QLabel(QLatin1String(axes[a]), c);
            ax->setObjectName(QStringLiteral("axisLabel"));
            h->addWidget(ax);
            m_pivot[a] = pixelField(c);
            h->addWidget(m_pivot[a], 1);
            m_widgets << m_pivot[a];
            connectField(m_pivot[a], a, [this](int axis, double val) {
                return st::positionAxisSet(object(), axis, val, st::Ref::Pivot);
            }, a == 0 ? tr("Center X") : tr("Center Y"));
        }
        QWidget *row = form->addWidgetRow(tr("Center"), c);
        m_pivotLabel = row->findChild<FieldLabel *>();
        if (m_pivotLabel) {
            m_pivotLabel->setToolTip(tr("Calculate screen position from axis center"));
            connect(m_pivotLabel, &FieldLabel::resetRequested, this, [this] {
                run({QStringLiteral("%1*SCREEN_POSITION SET %2 %3 USE_AXIS_ORIGIN")
                         .arg(object())
                         .arg(m_outW / 2)
                         .arg(m_outH / 2)},
                    tr("Reset Center"));
            });
        }
    }
    // 3. Align to Pixel.
    {
        m_alignPixel = textButton(host, QStringLiteral("grid"), tr("Align to Pixel"), tr("Align to Pixel"));
        m_widgets << m_alignPixel;
        connect(m_alignPixel, &QToolButton::clicked, this, [this] {
            // ST§4.9: GET, truncate, SET.
            const QString obj = object();
            QPointer<ScreenSection> self(this);
            m_engine->link()->send(st::positionGet(obj), this, [self, obj](const EngineReply &r) {
                double x = 0, y = 0;
                if (!self || !r.ok() || !st::parsePositionGet(r.payload, &x, &y))
                    return;
                self->run({st::alignToPixel(obj, x, y)}, tr("Align to Pixel"));
            });
        });
        form->addWidgetRow(QString(), m_alignPixel);
    }
    // 4. Screen Size.
    {
        auto *c = new QWidget(host);
        auto *h = new QHBoxLayout(c);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(3);
        for (int a = 0; a < 2; ++a) {
            auto *ax = new QLabel(QLatin1String(axes[a]), c);
            ax->setObjectName(QStringLiteral("axisLabel"));
            h->addWidget(ax);
            m_size[a] = pixelField(c);
            m_size[a]->setRange(0, 1e6);
            h->addWidget(m_size[a], 1);
            m_widgets << m_size[a];
            connectField(m_size[a], a, [this](int axis, double val) { return st::sizeAxisSet(object(), axis, val); },
                         tr("Screen Size"));
        }
        form->addWidgetRow(tr("Screen Size"), c);
    }
    // 5. Scale to Screen | Scale to Image.
    {
        auto *c = new QWidget(host);
        auto *h = new QHBoxLayout(c);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(6);
        auto *toScreen = textButton(c, QStringLiteral("zoom-fit"), tr("Scale to Screen"), tr("Scale object to screen size"));
        m_scaleImage = textButton(c, QStringLiteral("image-plugin"), tr("Scale to Image"), tr("Scale object to image size"));
        h->addWidget(toScreen);
        h->addWidget(m_scaleImage);
        h->addStretch(1);
        m_widgets << toScreen << m_scaleImage;
        connect(toScreen, &QToolButton::clicked, this, [this] {
            // ST§4.10: read the output size, then SET it.
            const QString obj = object();
            QPointer<ScreenSection> self(this);
            m_engine->link()->send(QStringLiteral("MAIN*SYSTEM_GLOBALS*OUTPUT_SIZE GET"), this,
                                   [self, obj](const EngineReply &r) {
                                       int w = 0, h = 0;
                                       if (!self || !r.ok() || !st::parseOutputSize(r.payload, &w, &h))
                                           return;
                                       self->m_outW = w;
                                       self->m_outH = h;
                                       self->run({st::scaleToScreen(obj, w, h)}, tr("Scale to Screen"));
                                   });
        });
        connect(m_scaleImage, &QToolButton::clicked, this,
                [this] { run({st::scaleToImage(object())}, tr("Scale to Image")); });
        form->addWidgetRow(QString(), c);
    }
    update();
}

QString ScreenSection::object() const
{
    return m_targets.value(0).object;
}

bool ScreenSection::viewAvailable() const
{
    return m_engine->worldSpaceValid();
}

bool ScreenSection::faceCameraAvailable() const
{
    return !m_targets.isEmpty() && viewAvailable();
}

void ScreenSection::connectField(NumberField *f, int axis, std::function<QString(int, double)> cmd,
                                 const QString &label)
{
    connect(f, &NumberField::committed, this, [this, axis, cmd, label](double v) {
        if (m_gesture) { // the end of a drag
            m_engine->link()->post(cmd(axis, v));
            end();
            return;
        }
        run({cmd(axis, v)}, label);
    });
    connect(f, &NumberField::dragStarted, this, [this, label] { begin(label); });
    connect(f, &NumberField::dragged, this, [this, axis, cmd](double v) {
        if (m_gesture)
            m_engine->link()->post(cmd(axis, v));
    });
    connect(f, &NumberField::dragFinished, this, [this] {
        if (m_gesture)
            end();
    });
}

void ScreenSection::begin(const QString &label)
{
    if (m_gesture || m_targets.isEmpty())
        return;
    QStringList locs;
    for (const props::Target &t : std::as_const(m_targets))
        locs << t.object;
    m_engine->link()->send(cmd::rememberStart(locs, label));
    m_gesture = true;
}

void ScreenSection::end()
{
    if (!m_gesture)
        return;
    m_gesture = false;
    m_engine->link()->post(cmd::rememberEnd());
    if (SceneSession *s = m_engine->session())
        s->refreshUndoStack();
    if (m_form)
        m_form->model()->refresh();
    readSoon();
}

void ScreenSection::run(const QStringList &commands, const QString &label)
{
    if (commands.isEmpty() || m_targets.isEmpty())
        return;
    begin(label);
    for (const QString &c : commands)
        m_engine->link()->post(c);
    end();
}

void ScreenSection::faceCamera()
{
    QStringList cmds;
    for (const props::Target &t : std::as_const(m_targets))
        cmds << st::faceCamera(t.object);
    run(cmds, tr("Face Camera"));
}

void ScreenSection::centerToCamera()
{
    QStringList cmds;
    for (const props::Target &t : std::as_const(m_targets))
        cmds << st::centerToCamera(t.object);
    run(cmds, tr("Center to Camera"));
}

void ScreenSection::read()
{
    if (!single() || m_reading || m_gesture)
        return;
    CommandBackend *link = m_engine->link();
    if (!link)
        return;
    QPointer<ScreenSection> self(this);
    if (!m_outputRead) {
        m_outputRead = true;
        link->send(QStringLiteral("MAIN*SYSTEM_GLOBALS*OUTPUT_SIZE GET"), this, [self](const EngineReply &r) {
            int w = 0, h = 0;
            if (self && r.ok() && st::parseOutputSize(r.payload, &w, &h)) {
                self->m_outW = w;
                self->m_outH = h;
            }
        });
    }
    m_reading = true;
    const QString obj = object();
    link->send(st::dataGet(obj), this, [self, obj](const EngineReply &r) {
        if (!self)
            return;
        self->m_reading = false;
        self->m_data = r.ok() ? st::parseData(r.payload, self->m_swap) : st::Data{};
        // SCR-1: once per editor, check which pair is the bounding box.
        if (self->m_data.valid && !self->m_pairsChecked) {
            self->m_pairsChecked = true;
            const QString data = r.payload;
            self->m_engine->link()->send(st::positionGet(obj), self, [self, data](const EngineReply &g) {
                double x = 0, y = 0;
                if (!self || !g.ok() || !st::parsePositionGet(g.payload, &x, &y))
                    return;
                if (st::pairsSwapped(data, x, y)) {
                    self->m_swap = true;
                    self->m_data = st::parseData(data, true);
                    self->update();
                }
            });
        }
        self->update();
    });
}

void ScreenSection::readSoon()
{
    QPointer<ScreenSection> self(this);
    for (int ms : {50, 200})
        QTimer::singleShot(ms, this, [self] {
            if (self)
                self->read();
        });
}

void ScreenSection::update()
{
    const bool valid = single() && m_data.valid;
    for (QWidget *w : std::as_const(m_widgets))
        w->setEnabled(valid);
    m_note->setVisible(!single() || (!m_data.valid && !viewAvailable()));
    if (m_scaleImage)
        m_scaleImage->setEnabled(valid && m_data.status == QLatin1String("IMAGE"));
    auto show = [valid](NumberField *f, double v) {
        if (f->isEditing())
            return;
        if (valid)
            f->setValue(st::displayValue(v));
        else
            f->setMixed();
    };
    show(m_box[0], m_data.boxX);
    show(m_box[1], m_data.boxY);
    show(m_pivot[0], m_data.pivotX);
    show(m_pivot[1], m_data.pivotY);
    show(m_size[0], m_data.width);
    show(m_size[1], m_data.height);
    if (m_boxLabel)
        m_boxLabel->setNonDefault(valid && (st::displayValue(m_data.boxX) != 0 || st::displayValue(m_data.boxY) != 0));
    if (m_pivotLabel)
        m_pivotLabel->setNonDefault(valid
                                    && (st::displayValue(m_data.pivotX) != m_outW / 2
                                        || st::displayValue(m_data.pivotY) != m_outH / 2));
    const bool red = valid && st::offPixel(m_data.boxX, m_data.boxY);
    if (m_alignPixel->property("offPixel").toBool() != red) {
        m_alignPixel->setProperty("offPixel", red);
        m_alignPixel->style()->unpolish(m_alignPixel);
        m_alignPixel->style()->polish(m_alignPixel);
    }
}

} // namespace obc::ui
