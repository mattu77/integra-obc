#include "ClipControls.h"

#include "Theme.h"

#include "engine/CommandBackend.h"
#include "engine/ReplyParser.h"
#include "model/MediaAssets.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <cmath>

namespace obc {

ClipStatus parseClipStatus(const QString &payload)
{
    ClipStatus s;
    for (const QString &line : payload.split(u'\n')) {
        const QString key = line.section(u' ', 0, 0), value = line.section(u' ', 1);
        if (key == QLatin1String("duration"))
            s.duration = value.toLongLong();
        else if (key == QLatin1String("current_position"))
            s.position = value.toLongLong();
        else if (key == QLatin1String("play_mode"))
            s.playMode = value;
        else if (key == QLatin1String("file_name"))
            s.fileName = value;
        else if (key == QLatin1String("frame_rate"))
            s.frameRate = value.toDouble();
        else if (key == QLatin1String("markin"))
            s.markIn = value.toLongLong();
        else if (key == QLatin1String("markout"))
            s.markOut = value.toLongLong();
        else if (key == QLatin1String("output_frame_rate"))
            s.outputFrameRate = value.toDouble();
        else if (key == QLatin1String("error"))
            s.error = value;
        else
            continue;
        s.valid = true;
    }
    return s;
}

QString clipTimecode(double seconds, double fps)
{
    const int rate = std::max(1, int(std::lround(fps > 0 ? fps : 25)));
    const qint64 frames = qint64(std::llround(std::max(0.0, seconds) * (fps > 0 ? fps : 25)));
    const qint64 secs = frames / rate;
    return QStringLiteral("%1:%2:%3:%4")
        .arg(secs / 3600, 2, 10, QLatin1Char('0'))
        .arg((secs / 60) % 60, 2, 10, QLatin1Char('0'))
        .arg(secs % 60, 2, 10, QLatin1Char('0'))
        .arg(frames % rate, 2, 10, QLatin1Char('0'));
}

// --- the browser of the renderer's clip root ---------------------------------------------------

ClipBrowserDialog::ClipBrowserDialog(CommandBackend *link, const QString &scene, QWidget *parent) : QDialog(parent), m_link(link), m_scene(scene)
{
    setWindowTitle(tr("Clip"));
    resize(520, 420);
    auto *lay = new QVBoxLayout(this);
    auto *head = new QHBoxLayout;
    auto *up = new QToolButton(this);
    up->setIcon(theme::icon(QStringLiteral("nav-prev")));
    up->setToolTip(tr("Up"));
    head->addWidget(up);
    m_path = new QLabel(this);
    head->addWidget(m_path, 1);
    lay->addLayout(head);
    m_list = new QListWidget(this);
    lay->addWidget(m_list, 1);
    m_info = new QLabel(this);
    m_info->setStyleSheet(QStringLiteral("color: #9a9ea3;"));
    m_info->setWordWrap(true);
    lay->addWidget(m_info);
    auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    lay->addWidget(bb);
    connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto accept = [this] {
        QListWidgetItem *it = m_list->currentItem();
        if (!it || it->data(Qt::UserRole + 1).toBool())
            return;
        m_chosen = QStringLiteral("<clip_root>") + (m_dir.isEmpty() ? QString() : m_dir + u'/') + it->text();
        QDialog::accept();
    };
    connect(bb, &QDialogButtonBox::accepted, this, accept);
    connect(up, &QToolButton::clicked, this, [this] { open(m_dir.contains(u'/') ? m_dir.section(u'/', 0, -2) : QString()); });
    connect(m_list, &QListWidget::itemDoubleClicked, this, [this, accept](QListWidgetItem *it) {
        if (it->data(Qt::UserRole + 1).toBool())
            open((m_dir.isEmpty() ? QString() : m_dir + u'/') + it->text());
        else
            accept();
    });
    connect(m_list, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *it) {
        if (it && !it->data(Qt::UserRole + 1).toBool())
            showInfo((m_dir.isEmpty() ? QString() : m_dir + u'/') + it->text());
        else
            m_info->clear();
    });
    open(QString());
}

void ClipBrowserDialog::open(const QString &subdir)
{
    m_dir = subdir;
    m_path->setText(QStringLiteral("<clip_root>") + subdir);
    m_list->clear();
    if (!m_link)
        return;
    // CP§4.3: the renderer lists its own directory (also on another machine).
    m_link->send(QStringLiteral("CONFIGURATION*OBC_CLIPIN*LIST GET %1").arg(ReplyParser::quote(subdir)), this, [this, subdir](const EngineReply &r) {
        if (subdir != m_dir)
            return;
        if (!r.ok()) {
            m_info->setText(r.errorReason);
            return;
        }
        for (const QString &line : r.payload.split(u'\n', Qt::SkipEmptyParts)) {
            const bool dir = line.startsWith(QLatin1String("D "));
            const QString name = dir ? line.mid(2) : line.mid(2).section(u' ', 0, -2);
            auto *it = new QListWidgetItem(theme::icon(dir ? QStringLiteral("folder") : QStringLiteral("clip-input")), name, m_list);
            it->setData(Qt::UserRole + 1, dir);
        }
    });
}

void ClipBrowserDialog::showInfo(const QString &file)
{
    if (!m_link)
        return;
    // CL§2.6: frame_count width height frame_rate scan_mode color_space bpc.
    m_link->send(QStringLiteral("%1*VIDEO*CLIPIN*INFO GET %2").arg(m_scene, ReplyParser::quote(QStringLiteral("<clip_root>") + file)), this,
                 [this](const EngineReply &r) {
                     QHash<QString, QString> v;
                     for (const QString &l : r.payload.split(u'\n'))
                         v.insert(l.section(u' ', 0, 0), l.section(u' ', 1));
                     if (!r.ok() || v.value(QStringLiteral("frame_count")).isEmpty()) {
                         m_info->setText(tr("Not a clip the renderer can open"));
                         return;
                     }
                     const QStringList rate = v.value(QStringLiteral("frame_rate")).split(u'/');
                     const double fps = rate.value(0).toDouble() / std::max(1.0, rate.value(1, QStringLiteral("1")).toDouble());
                     m_info->setText(tr("%1 × %2, %3 frames/s, %4 frames (%5), %6, %7 bit")
                                         .arg(v.value(QStringLiteral("width")), v.value(QStringLiteral("height")))
                                         .arg(fps, 0, 'g', 6)
                                         .arg(v.value(QStringLiteral("frame_count")))
                                         .arg(clipTimecode(v.value(QStringLiteral("frame_count")).toDouble() / std::max(1.0, fps), fps))
                                         .arg(v.value(QStringLiteral("scan_mode")), v.value(QStringLiteral("bpc"))));
                 });
}

// --- the Clip section ----------------------------------------------------------------------------

ClipControls::ClipControls(CommandBackend *link, MediaAssetSession *media, QWidget *parent) : QWidget(parent), m_link(link), m_media(media)
{
    auto *form = new QFormLayout(this);
    auto *clipRow = new QHBoxLayout;
    m_name = new QLineEdit(this);
    m_name->setObjectName(QStringLiteral("clipName"));
    m_name->setPlaceholderText(tr("<clip_root>folder/clip.mov"));
    clipRow->addWidget(m_name, 1);
    auto *browse = new QPushButton(tr("Browse…"), this);
    browse->setObjectName(QStringLiteral("clipBrowse"));
    clipRow->addWidget(browse);
    form->addRow(tr("Clip"), clipRow);
    auto *inOut = new QHBoxLayout;
    m_in = new QLineEdit(this);
    m_out = new QLineEdit(this);
    m_in->setObjectName(QStringLiteral("clipIn"));
    m_out->setObjectName(QStringLiteral("clipOut"));
    for (QLineEdit *e : {m_in, m_out})
        e->setPlaceholderText(QStringLiteral("00:00:00:00"));
    inOut->addWidget(m_in);
    inOut->addWidget(m_out);
    form->addRow(tr("In / Out"), inOut);

    // Transport (CL§2.2): to start, step back, play, pause, stop, step forward.
    auto *transport = new QHBoxLayout;
    struct Button {
        const char *icon, *tip, *verb;
    };
    const Button buttons[] = {{"nav-first", "To start", "START"}, {"nav-prev", "Step back", "DEC_FRAME"}, {"play", "Play", "PLAY"},
                              {"pause", "Pause", "PAUSE"},        {"stop", "Stop", "STOP"},          {"nav-next", "Step forward", "INC_FRAME"}};
    for (const Button &b : buttons) {
        auto *t = new QToolButton(this);
        t->setIcon(theme::icon(QLatin1String(b.icon)));
        t->setToolTip(tr(b.tip));
        t->setObjectName(QStringLiteral("clip") + QLatin1String(b.verb));
        transport->addWidget(t);
        const QString verb = QLatin1String(b.verb);
        connect(t, &QToolButton::clicked, this, [this, verb] {
            if (verb == QLatin1String("START"))
                seekTo(int(m_status.markIn));
            else
                control(verb);
        });
    }
    transport->addStretch(1);
    form->addRow(tr("Control"), transport);
    auto *seekRow = new QHBoxLayout;
    m_seek = new QSlider(Qt::Horizontal, this);
    m_seek->setObjectName(QStringLiteral("clipSeek"));
    m_seek->setRange(0, 0);
    seekRow->addWidget(m_seek, 1);
    m_position = new QLabel(QStringLiteral("—"), this);
    m_position->setObjectName(QStringLiteral("clipPosition"));
    m_position->setMinimumWidth(170);
    seekRow->addWidget(m_position);
    form->addRow(QString(), seekRow);

    m_autorun = new QCheckBox(tr("Play when loaded"), this);
    m_loopMode = new QCheckBox(tr("Loop between in and out"), this);
    m_upscale = new QCheckBox(tr("Expand the key 16–235 to 0–255"), this);
    m_repeat = new QComboBox(this);
    m_repeat->addItem(tr("None (black)"), QStringLiteral("NONE"));
    m_repeat->addItem(tr("Field"), QStringLiteral("FIELD"));
    m_repeat->addItem(tr("Frame (hold)"), QStringLiteral("FRAME"));
    m_speed = new QDoubleSpinBox(this);
    m_speed->setRange(-16, 16);
    m_speed->setDecimals(3);
    m_speed->setSingleStep(0.25);
    m_speed->setKeyboardTracking(false);
    m_autorun->setObjectName(QStringLiteral("clipAutorun"));
    m_loopMode->setObjectName(QStringLiteral("clipLoopMode"));
    m_upscale->setObjectName(QStringLiteral("clipUpscale"));
    m_repeat->setObjectName(QStringLiteral("clipRepeat"));
    m_speed->setObjectName(QStringLiteral("clipSpeed"));
    form->addRow(tr("Autorun"), m_autorun);
    form->addRow(tr("Loop Mode"), m_loopMode);
    form->addRow(tr("Upscale Luma"), m_upscale);
    form->addRow(tr("Repeat Mode"), m_repeat);
    form->addRow(tr("Speed"), m_speed);
    auto *loop = new QHBoxLayout;
    m_loopIn = new QLineEdit(this);
    m_loopOut = new QLineEdit(this);
    m_loopCount = new QSpinBox(this);
    m_loopCount->setRange(-1, 100000);
    m_loopCount->setSpecialValueText(tr("∞"));
    m_loopCount->setMinimum(-1);
    m_loopIn->setObjectName(QStringLiteral("clipLoopIn"));
    m_loopOut->setObjectName(QStringLiteral("clipLoopOut"));
    m_loopCount->setObjectName(QStringLiteral("clipLoopCount"));
    for (QLineEdit *e : {m_loopIn, m_loopOut})
        e->setPlaceholderText(QStringLiteral("00:00:00:00"));
    loop->addWidget(m_loopIn);
    loop->addWidget(m_loopOut);
    loop->addWidget(m_loopCount);
    form->addRow(tr("Loop in / out / count"), loop);

    m_poll = new QTimer(this);
    m_poll->setInterval(400); // a modest rate (CL§7: the panel polls STATUS)
    connect(m_poll, &QTimer::timeout, this, &ClipControls::poll);
    connect(browse, &QPushButton::clicked, this, &ClipControls::browse);
    connect(m_name, &QLineEdit::editingFinished, this, [this] {
        if (!m_loading && m_name->isModified())
            loadClip(m_name->text().trimmed());
        m_name->setModified(false);
    });
    auto inOutEdited = [this] {
        if (m_loading || !m_clip || m_in->text().isEmpty() || m_out->text().isEmpty())
            return;
        setStored(QStringLiteral("INOUT"), m_in->text().trimmed() + u' ' + m_out->text().trimmed(), tr("Clip In / Out"));
    };
    connect(m_in, &QLineEdit::editingFinished, this, inOutEdited);
    connect(m_out, &QLineEdit::editingFinished, this, inOutEdited);
    connect(m_autorun, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_loading)
            setStored(QStringLiteral("AUTORUN"), on ? QStringLiteral("1") : QStringLiteral("0"), tr("Autorun"));
    });
    connect(m_loopMode, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_loading)
            setStored(QStringLiteral("LOOP_MODE"), on ? QStringLiteral("1") : QStringLiteral("0"), tr("Loop Mode"));
    });
    connect(m_upscale, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_loading)
            setStored(QStringLiteral("UPSCALE_LUMA"), on ? QStringLiteral("1") : QStringLiteral("0"), tr("Upscale Luma"));
    });
    connect(m_repeat, &QComboBox::activated, this, [this] {
        if (!m_loading)
            setStored(QStringLiteral("REPEAT_MODE"), m_repeat->currentData().toString(), tr("Repeat Mode"));
    });
    connect(m_speed, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        if (!m_loading)
            setStored(QStringLiteral("SPEED"), QString::number(v), tr("Speed"));
    });
    // The 4-point loop: the count first ("needs to be set before Loop In/Out", CL§2.3).
    auto loopEdited = [this] {
        if (m_loading || !m_clip)
            return;
        setStored(QStringLiteral("ANIMATION*LOOPCOUNT"), QString::number(m_loopCount->value()), tr("Loop Count"));
        if (!m_loopIn->text().isEmpty())
            setStored(QStringLiteral("ANIMATION*LOOPIN"), m_loopIn->text().trimmed(), tr("Loop In"));
        if (!m_loopOut->text().isEmpty())
            setStored(QStringLiteral("ANIMATION*LOOPOUT"), m_loopOut->text().trimmed(), tr("Loop Out"));
    };
    connect(m_loopIn, &QLineEdit::editingFinished, this, loopEdited);
    connect(m_loopOut, &QLineEdit::editingFinished, this, loopEdited);
    connect(m_loopCount, &QSpinBox::valueChanged, this, loopEdited);
    connect(m_seek, &QSlider::sliderPressed, this, [this] { m_seeking = true; });
    connect(m_seek, &QSlider::sliderReleased, this, [this] {
        m_seeking = false;
        seekTo(m_seek->value());
    });
    connect(m_seek, &QSlider::sliderMoved, this, [this](int f) {
        m_position->setText(tr("%1 / %2").arg(f).arg(m_status.duration));
    });
    setEnabled(false);
}

QString ClipControls::location() const
{
    return media::channelLocation(m_scene, media::ClipPictureBase + m_clip);
}

void ClipControls::setChannel(const QString &scene, int clip)
{
    m_scene = scene;
    m_clip = clip;
    m_status = {};
    setEnabled(clip > 0 && !scene.isEmpty());
    reload();
}

void ClipControls::setStored(const QString &property, const QString &value, const QString &label)
{
    if (!m_clip || !m_media)
        return;
    m_media->setProperty(media::ClipPictureBase + m_clip, property, value, label);
}

void ClipControls::control(const QString &verb)
{
    if (!m_link || !m_clip)
        return;
    m_link->send(location() + QStringLiteral("*CONTROL ") + verb, this, [this](const EngineReply &r) {
        if (!r.ok())
            emit statusMessage(r.errorReason);
        poll();
    });
}

void ClipControls::loadClip(const QString &name)
{
    if (!m_clip || !m_media)
        return;
    m_name->setText(name);
    setStored(QStringLiteral("NAME"), ReplyParser::quote(name), tr("Clip"));
    QTimer::singleShot(200, this, &ClipControls::reload);
}

void ClipControls::seekTo(int frame)
{
    if (!m_link || !m_clip)
        return;
    // CUE SET takes a timecode at the output frame rate (CL§2.3); the position is in clip frames.
    const double fps = m_status.frameRate > 0 ? m_status.frameRate : 25;
    const double out = m_status.outputFrameRate > 0 ? m_status.outputFrameRate : 25;
    m_link->send(location() + QStringLiteral("*CUE SET ") + clipTimecode(frame / fps + 0.25 / out, out), this, [this](const EngineReply &) { poll(); });
}

void ClipControls::browse()
{
    if (!m_link)
        return;
    if (!m_link->capabilities().hasToken(QStringLiteral("clip-channels"))) {
        // The original engine: its own file system (a local dialog; the path as typed for it).
        const QString f = QFileDialog::getOpenFileName(this, tr("Clip"), QString(), tr("Clips (*.mov *.mp4 *.mxf *.avi *.mkv *.png *.jpg *.tga);;All files (*)"));
        if (!f.isEmpty())
            loadClip(f);
        return;
    }
    ClipBrowserDialog d(m_link, m_scene, this);
    if (d.exec() == QDialog::Accepted && !d.chosen().isEmpty())
        loadClip(d.chosen());
}

void ClipControls::reload()
{
    if (!m_link || !m_clip)
        return;
    const int clip = m_clip;
    auto get = [this, clip](const QString &prop, std::function<void(const QString &)> done) {
        m_link->send(location() + u'*' + prop + QStringLiteral(" GET"), this, [this, clip, done](const EngineReply &r) {
            if (clip != m_clip)
                return;
            m_loading = true;
            done(r.ok() ? r.payload.trimmed() : QString());
            m_loading = false;
        });
    };
    // The clip name: the DATA layout's field 23 (as given, CL§2.4), the player's NAME otherwise.
    get(QStringLiteral("DATA"), [this](const QString &v) {
        const qsizetype a = v.indexOf(QLatin1String("RGBA"));
        const qsizetype open = a >= 0 ? v.indexOf(u'{', a) : -1, close = open >= 0 ? v.indexOf(u'}', open) : -1;
        if (open >= 0 && close > open && !m_name->hasFocus())
            m_name->setText(v.mid(open + 1, close - open - 1));
    });
    get(QStringLiteral("AUTORUN"), [this](const QString &v) { m_autorun->setChecked(v == QLatin1String("1")); });
    get(QStringLiteral("LOOP_MODE"), [this](const QString &v) { m_loopMode->setChecked(v == QLatin1String("1")); });
    get(QStringLiteral("UPSCALE_LUMA"), [this](const QString &v) { m_upscale->setChecked(v == QLatin1String("1")); });
    get(QStringLiteral("REPEAT_MODE"), [this](const QString &v) { m_repeat->setCurrentIndex(std::max(0, m_repeat->findData(v))); });
    get(QStringLiteral("SPEED"), [this](const QString &v) { m_speed->setValue(v.toDouble() == 0 ? 1.0 : v.toDouble()); });
    get(QStringLiteral("INOUT"), [this](const QString &v) {
        m_in->setText(v.section(u' ', 0, 0));
        m_out->setText(v.section(u' ', 1, 1));
    });
    get(QStringLiteral("ANIMATION*LOOPIN"), [this](const QString &v) { m_loopIn->setText(v); });
    get(QStringLiteral("ANIMATION*LOOPOUT"), [this](const QString &v) { m_loopOut->setText(v); });
    get(QStringLiteral("ANIMATION*LOOPCOUNT"), [this](const QString &v) { m_loopCount->setValue(v.toInt()); });
    poll();
}

void ClipControls::poll()
{
    if (!m_link || !m_clip)
        return;
    const int clip = m_clip;
    m_link->send(location() + QStringLiteral("*STATUS GET"), this, [this, clip](const EngineReply &r) {
        if (clip != m_clip)
            return;
        m_status = parseClipStatus(r.ok() ? r.payload : QString());
        if (!m_status.valid) {
            m_position->setText(tr("no player"));
            m_seek->setRange(0, 0);
            return;
        }
        if (!m_seeking) {
            const QSignalBlocker b(m_seek);
            m_seek->setRange(int(m_status.markIn), int(std::max(m_status.markIn, m_status.markOut - 1)));
            m_seek->setValue(int(m_status.position));
        }
        const double fps = m_status.frameRate > 0 ? m_status.frameRate : 25;
        QString text = tr("%1 / %2 (%3)").arg(clipTimecode(m_status.position / fps, fps), clipTimecode(m_status.duration / fps, fps), m_status.playMode);
        if (!m_status.error.isEmpty())
            text = m_status.error;
        m_position->setText(text);
    });
}

void ClipControls::showEvent(QShowEvent *e)
{
    QWidget::showEvent(e);
    m_poll->start();
}

void ClipControls::hideEvent(QHideEvent *e)
{
    QWidget::hideEvent(e);
    m_poll->stop();
}

} // namespace obc
