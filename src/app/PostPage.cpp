#include "PostPage.h"
#include "help/HelpMenu.h"

#include "EngineBackend.h"
#include "engine/BinaryLink.h"

#include <QInputDialog>
#include <QMenu>
#include <QPainter>
#include <QShortcut>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <climits>
#include <cmath>

namespace obc {

namespace {

const QString kR2D = QStringLiteral("RENDER_TO_DISK");

QString quoted(const QString &s)
{
    return u'"' + s + u'"';
}

// "1080I_5000_SMPTE274" → 50 (the program clock: fields or frames per second);
// "FULLSCREEN 59.940000" → 59.94.
double clockOf(const QString &format)
{
    static const QRegularExpression named(QStringLiteral(R"(_(\d{4,5})(_|$))"));
    if (const auto m = named.match(format); m.hasMatch())
        return m.captured(1).toDouble() / 100.0;
    static const QRegularExpression number(QStringLiteral(R"((\d+(\.\d+)?)\s*$)"));
    if (const auto m = number.match(format); m.hasMatch() && m.captured(1).toDouble() > 1)
        return m.captured(1).toDouble();
    return 50;
}

QString rateText(double r)
{
    return std::abs(r - std::round(r)) < 0.005 ? QString::number(int(std::round(r))) : QString::number(r, 'f', 2);
}

} // namespace

// PR§6: the latest post frame over a checkerboard (premultiplied RGBA), letterboxed.
class PostPreview : public QWidget
{
public:
    explicit PostPreview(QWidget *parent) : QWidget(parent)
    {
        setMinimumSize(160, 90);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }
    void setFrame(const QImage &img, qint64 frame)
    {
        m_image = img;
        m_frame = frame;
        update();
    }
    void clear()
    {
        m_image = QImage();
        m_frame = -1;
        update();
    }
    QSize wanted() const { return size() * devicePixelRatioF(); }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.fillRect(rect(), QColor(0x1e, 0x22, 0x26));
        if (m_image.isNull()) {
            p.setPen(QColor(0x80, 0x86, 0x8c));
            p.drawText(rect(), Qt::AlignCenter, tr("Preview"));
            return;
        }
        QSizeF s = QSizeF(m_image.size()) / m_image.devicePixelRatioF();
        s.scale(QSizeF(size()), Qt::KeepAspectRatio);
        const QRectF r(QPointF((width() - s.width()) / 2, (height() - s.height()) / 2), s);
        // Checkerboard where the frame is transparent.
        p.save();
        p.setClipRect(r);
        const int c = 8;
        for (int y = int(r.top()); y < r.bottom(); y += c)
            for (int x = int(r.left()); x < r.right(); x += c)
                p.fillRect(x, y, c, c, ((x / c + y / c) & 1) ? QColor(0x55, 0x55, 0x55) : QColor(0x77, 0x77, 0x77));
        p.restore();
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.drawImage(r, m_image);
        p.setPen(Qt::white);
        p.drawText(r.adjusted(6, 4, -6, -4), Qt::AlignLeft | Qt::AlignTop, tr("Frame %1").arg(m_frame));
    }

private:
    QImage m_image;
    qint64 m_frame = -1;
};

PostPage::PostPage(EngineBackend *engine, QWidget *parent) : QWidget(parent), m_engine(engine)
{
    help::setHelpId(this, help::id::EditorPost);
    setFocusPolicy(Qt::StrongFocus);
    auto *outer = new QVBoxLayout(this);
    m_banner = new QLabel(this);
    m_banner->setWordWrap(true);
    m_banner->setStyleSheet(QStringLiteral("background: #3a3320; padding: 6px;"));
    m_banner->hide();
    outer->addWidget(m_banner);

    auto *columns = new QHBoxLayout;
    outer->addLayout(columns, 1);

    // Templates (PR§3.4 / §6): kept by the renderer; double-click loads, F2 renames, Del deletes.
    auto *templates = new QGroupBox(tr("Templates"), this);
    auto *tl = new QVBoxLayout(templates);
    m_templates = new QListWidget(templates);
    m_templates->setContextMenuPolicy(Qt::CustomContextMenu);
    m_templates->setToolTip(tr("Double-click to load; right-click to rename or delete"));
    tl->addWidget(m_templates, 1);
    auto *tb = new QHBoxLayout;
    m_save = new QPushButton(tr("Save"), templates);
    m_save->setToolTip(tr("Store the settings in the loaded template"));
    m_saveAs = new QPushButton(tr("Save As…"), templates);
    tb->addWidget(m_save);
    tb->addWidget(m_saveAs);
    tl->addLayout(tb);
    templates->setMaximumWidth(220);
    columns->addWidget(templates);
    m_form << m_templates << m_save << m_saveAs;

    // Clip plugin.
    auto *clip = new QGroupBox(tr("Clip Plugin"), this);
    m_clipBox = clip;
    auto *form = new QFormLayout(clip);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    auto row = [&](const QString &label, QWidget *w, QList<QWidget *> *group = nullptr) {
        auto *l = new QLabel(label, clip);
        form->addRow(l, w);
        if (group)
            *group << l << w;
        m_form << w;
    };
    m_plugin = new QComboBox(clip);
    m_plugin->addItem(tr("FFmpeg Clip"), QStringLiteral("FFMPEG"));
    m_plugin->addItem(tr("PNG Sequence"), QStringLiteral("PNG"));
    m_plugin->addItem(tr("JPG Sequence"), QStringLiteral("JPG"));
    m_plugin->addItem(tr("TGA Sequence"), QStringLiteral("TGA"));
    row(tr("Plugin"), m_plugin);
    m_container = new QComboBox(clip);
    row(tr("Container"), m_container, &m_ffmpegRows);
    m_codec = new QComboBox(clip);
    row(tr("Codec"), m_codec, &m_ffmpegRows);
    m_encoder = new QComboBox(clip);
    row(tr("Encoder"), m_encoder, &m_ffmpegRows);
    m_quality = new QSpinBox(clip);
    m_quality->setRange(1, 100);
    row(tr("Quality"), m_quality, &m_qualityRows);
    m_bitrate = new QDoubleSpinBox(clip);
    m_bitrate->setRange(0, 2000);
    m_bitrate->setDecimals(1);
    m_bitrate->setSuffix(tr(" Mbit/s"));
    m_bitrate->setSpecialValueText(tr("Quality based"));
    row(tr("Bitrate"), m_bitrate, &m_ffmpegRows);
    m_frameFormat = new QComboBox(clip);
    m_frameFormat->addItem(tr("Full Frame"), QStringLiteral("FRAMES_FULLRATE"));
    m_frameFormat->addItem(tr("Interlaced Top"), QStringLiteral("INTERLACED_TOP"));
    m_frameFormat->addItem(tr("Interlaced Bottom"), QStringLiteral("INTERLACED_BOTTOM"));
    row(tr("Format"), m_frameFormat);
    m_rate = new QLabel(clip);
    form->addRow(tr("Frame rate"), m_rate);
    m_pixel = new QComboBox(clip);
    m_pixel->addItem(QStringLiteral("RGB"), QStringLiteral("RGB"));
    m_pixel->addItem(QStringLiteral("RGBA"), QStringLiteral("RGBA"));
    row(tr("Pixel Format"), m_pixel);
    m_alpha = new QComboBox(clip);
    m_alpha->addItem(tr("Unshaped (straight)"), QStringLiteral("STRAIGHT"));
    m_alpha->addItem(tr("Shaped (premultiplied)"), QStringLiteral("PREMULTIPLIED"));
    row(tr("Fill"), m_alpha, &m_alphaRows);
    auto *res = new QWidget(clip);
    auto *rl = new QHBoxLayout(res);
    rl->setContentsMargins(0, 0, 0, 0);
    m_width = new QSpinBox(res);
    m_height = new QSpinBox(res);
    for (QSpinBox *b : {m_width, m_height}) {
        b->setRange(16, 8192);
        b->setKeyboardTracking(false);
    }
    rl->addWidget(m_width);
    rl->addWidget(new QLabel(QStringLiteral("×"), res));
    rl->addWidget(m_height);
    rl->addStretch(1);
    row(tr("Resolution"), res);
    auto *dir = new QWidget(clip);
    auto *dl = new QHBoxLayout(dir);
    dl->setContentsMargins(0, 0, 0, 0);
    m_dir = new QLineEdit(dir);
    auto *browse = new QToolButton(dir);
    browse->setText(QStringLiteral("…"));
    browse->setToolTip(tr("Choose the output directory"));
    dl->addWidget(m_dir, 1);
    dl->addWidget(browse);
    row(tr("Output Directory"), dir);
    m_name = new QLineEdit(clip);
    row(tr("File Name"), m_name);
    columns->addWidget(clip, 2);

    // Scene setup and recording.
    auto *setup = new QGroupBox(tr("Post Rendering"), this);
    auto *sl = new QFormLayout(setup);
    m_start = new QSpinBox(setup);
    m_end = new QSpinBox(setup);
    for (QSpinBox *b : {m_start, m_end}) {
        b->setRange(0, 9'999'999);
        b->setKeyboardTracking(false);
    }
    sl->addRow(tr("Start frame"), m_start);
    sl->addRow(tr("End frame"), m_end);
    m_form << m_start << m_end;
    m_duration = new QLabel(setup);
    sl->addRow(tr("Duration"), m_duration);
    auto *buttons = new QHBoxLayout;
    m_record = new QPushButton(tr("Record"), setup);
    m_stop = new QPushButton(tr("Stop"), setup);
    m_stop->setEnabled(false);
    buttons->addWidget(m_record);
    buttons->addWidget(m_stop);
    buttons->addStretch(1);
    sl->addRow(buttons);
    m_progress = new QProgressBar(setup);
    m_progress->setRange(0, 1);
    m_progress->setValue(0);
    sl->addRow(m_progress);
    m_frameLabel = new QLabel(setup);
    sl->addRow(m_frameLabel);
    m_statusLabel = new QLabel(setup);
    m_statusLabel->setWordWrap(true);
    m_statusLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    sl->addRow(m_statusLabel);
    auto *back = new QPushButton(tr("Back to the workspace"), setup);
    sl->addRow(back);
    m_preview = new PostPreview(setup);
    sl->addRow(m_preview);
    columns->addWidget(setup, 2);

    m_poll = new QTimer(this);
    m_poll->setInterval(250);
    connect(m_poll, &QTimer::timeout, this, &PostPage::pollStatus);
    connect(m_poll, &QTimer::timeout, this, &PostPage::pollPreview);
    connect(m_templates, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *it) {
        send(kR2D + QStringLiteral("*TEMPLATE LOAD ") + quoted(it->text()), [this](const EngineReply &r) {
            if (!r.ok())
                showError(r.errorReason);
            refresh();
        });
    });
    connect(m_templates, &QListWidget::customContextMenuRequested, this, &PostPage::templateMenu);
    connect(m_save, &QPushButton::clicked, this, [this] { saveTemplate(m_loadedTemplate); });
    connect(m_saveAs, &QPushButton::clicked, this, [this] {
        bool ok = false;
        const QString name = QInputDialog::getText(this, tr("Save Template"), tr("Template name:"), QLineEdit::Normal, m_loadedTemplate, &ok).trimmed();
        if (ok && !name.isEmpty())
            saveTemplate(name);
    });
    auto *f2 = new QShortcut(QKeySequence(Qt::Key_F2), m_templates, nullptr, nullptr, Qt::WidgetShortcut);
    connect(f2, &QShortcut::activated, this, [this] {
        if (QListWidgetItem *it = m_templates->currentItem())
            renameTemplate(it->text());
    });
    auto *del = new QShortcut(QKeySequence(Qt::Key_Delete), m_templates, nullptr, nullptr, Qt::WidgetShortcut);
    connect(del, &QShortcut::activated, this, [this] {
        if (QListWidgetItem *it = m_templates->currentItem())
            send(kR2D + QStringLiteral("*TEMPLATE DELETE ") + quoted(it->text()), [this](const EngineReply &) { refreshTemplates(); });
    });

    // --- every control sends at once (PR§6) ---
    connect(back, &QPushButton::clicked, this, &PostPage::leaveRequested);
    connect(m_plugin, &QComboBox::activated, this, [this] {
        set(kR2D + QStringLiteral("*PLUGIN"), m_plugin->currentData().toString(), true);
    });
    connect(m_container, &QComboBox::activated, this, [this] {
        set(kR2D + QStringLiteral("*PLUGIN_INSTANCE*CONTAINER"), m_container->currentData().toString(), true);
    });
    connect(m_codec, &QComboBox::activated, this, [this] {
        set(kR2D + QStringLiteral("*PLUGIN_INSTANCE*CODEC"), m_codec->currentData().toString(), true);
    });
    connect(m_encoder, &QComboBox::activated, this, [this] {
        set(kR2D + QStringLiteral("*PLUGIN_INSTANCE*ENCODER"), m_encoder->currentData().toString());
    });
    connect(m_quality, &QSpinBox::editingFinished, this, [this] {
        set(kR2D + QStringLiteral("*PLUGIN_INSTANCE*QUALITY"), QString::number(m_quality->value()));
    });
    connect(m_bitrate, &QDoubleSpinBox::editingFinished, this, [this] {
        set(kR2D + QStringLiteral("*PLUGIN_INSTANCE*BITRATE"), QString::number(m_bitrate->value()));
    });
    connect(m_frameFormat, &QComboBox::activated, this, [this] {
        set(kR2D + QStringLiteral("*FRAME_FORMAT"), m_frameFormat->currentData().toString());
        updateRate();
    });
    connect(m_pixel, &QComboBox::activated, this, [this] {
        set(kR2D + QStringLiteral("*PIXEL_FORMAT"), m_pixel->currentData().toString(), true);
    });
    connect(m_alpha, &QComboBox::activated, this, [this] {
        set(kR2D + QStringLiteral("*PLUGIN_INSTANCE*ALPHA"), m_alpha->currentData().toString());
    });
    auto resolution = [this] {
        send(kR2D + QStringLiteral("*RESOLUTION SET %1 %2").arg(m_width->value()).arg(m_height->value()), [this](const EngineReply &r) {
            if (!r.ok())
                showError(r.errorReason);
            refresh();
        });
    };
    connect(m_width, &QSpinBox::valueChanged, this, resolution);
    connect(m_height, &QSpinBox::valueChanged, this, resolution);
    connect(m_dir, &QLineEdit::editingFinished, this, &PostPage::sendClipName);
    connect(m_name, &QLineEdit::editingFinished, this, &PostPage::sendClipName);
    connect(browse, &QToolButton::clicked, this, [this] {
        const QString d = QFileDialog::getExistingDirectory(this, tr("Output Directory"), m_dir->text().contains(u'<') ? QString() : m_dir->text());
        if (!d.isEmpty()) {
            m_dir->setText(d);
            sendClipName();
        }
    });
    connect(m_start, &QSpinBox::valueChanged, this, [this](int v) {
        if (v > m_end->value()) {
            const QSignalBlocker b(m_end);
            m_end->setValue(v);
            set(kR2D + QStringLiteral("*END"), QString::number(v));
        }
        set(kR2D + QStringLiteral("*START"), QString::number(v));
        updateDuration();
    });
    connect(m_end, &QSpinBox::valueChanged, this, [this](int v) {
        if (v < m_start->value()) {
            const QSignalBlocker b(m_start);
            m_start->setValue(v);
            set(kR2D + QStringLiteral("*START"), QString::number(v));
        }
        set(kR2D + QStringLiteral("*END"), QString::number(v));
        updateDuration();
    });
    connect(m_record, &QPushButton::clicked, this, [this] {
        m_banner->hide();
        // Overwrite is the editor's own choice: it asks first when the file exists.
        send(kR2D + QStringLiteral(" RECORD NO_OVERWRITE"), [this](const EngineReply &r) {
            if (r.ok()) {
                setRecording(true);
                return;
            }
            if (r.errorReason.contains(QLatin1String("file exists"))) {
                send(kR2D + QStringLiteral("*CLIP_NAME EXPAND"), [this](const EngineReply &e) {
                    const QString path = e.ok() ? e.trimmed() : QString();
                    QMessageBox *box = new QMessageBox(QMessageBox::Question, tr("Post"),
                                                       tr("%1 already exists. Overwrite it?").arg(path), QMessageBox::Yes | QMessageBox::No, this);
                    box->setAttribute(Qt::WA_DeleteOnClose);
                    connect(box, &QMessageBox::finished, this, [this](int b) {
                        if (b != QMessageBox::Yes)
                            return;
                        send(kR2D + QStringLiteral(" RECORD OVERWRITE"), [this](const EngineReply &r2) {
                            if (r2.ok())
                                setRecording(true);
                            else
                                showError(r2.errorReason);
                        });
                    });
                    box->open();
                });
                return;
            }
            showError(r.errorReason);
        });
    });
    connect(m_stop, &QPushButton::clicked, this, [this] { send(kR2D + QStringLiteral(" STOP")); });
}

PostPage::~PostPage() = default;

void PostPage::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Escape && !m_recording) {
        emit leaveRequested();
        return;
    }
    QWidget::keyPressEvent(e);
}

void PostPage::send(const QString &command, std::function<void(const EngineReply &)> then)
{
    m_engine->send(command, this, [then](const EngineReply &r) {
        if (then)
            then(r);
    });
}

void PostPage::set(const QString &location, const QString &value, bool refreshAfter)
{
    send(location + QStringLiteral(" SET ") + value, [this, refreshAfter](const EngineReply &r) {
        if (!r.ok()) {
            showError(r.errorReason);
            refresh(); // show what the renderer kept
            return;
        }
        if (refreshAfter)
            refresh();
    });
}

void PostPage::showError(const QString &text)
{
    m_banner->setText(text);
    m_banner->setVisible(!text.isEmpty());
}

void PostPage::activate()
{
    if (m_active)
        return;
    m_active = true;
    m_banner->hide();
    send(QStringLiteral("RENDERER*POST_MODE SET 1"), [this](const EngineReply &r) {
        if (!r.ok()) {
            showError(tr("Post mode is not available: %1").arg(r.errorReason));
            for (QWidget *w : std::as_const(m_form))
                w->setEnabled(false);
            m_record->setEnabled(false);
            return;
        }
        for (QWidget *w : std::as_const(m_form))
            w->setEnabled(true);
        m_record->setEnabled(true);
        updateVisibility();
        refresh();
        pollStatus();
    });
    send(QStringLiteral("CONFIGURATION*VIDEO*OUTPUT GET"), [this](const EngineReply &r) {
        if (r.ok())
            m_clock = clockOf(r.trimmed());
        updateRate();
        updateDuration();
    });
    m_poll->start();
    setFocus();
}

void PostPage::deactivate()
{
    if (!m_active)
        return;
    m_active = false;
    m_poll->stop();
    send(QStringLiteral("RENDERER*POST_MODE SET 0"));
    setRecording(false);
}

void PostPage::refresh()
{
    refreshTemplates();
    send(kR2D + QStringLiteral("*PLUGIN GET"), [this](const EngineReply &r) {
        if (!r.ok())
            return;
        const QSignalBlocker b(m_plugin);
        m_plugin->setCurrentIndex(std::max(0, m_plugin->findData(r.trimmed())));
        updateVisibility();
        refreshPlugin();
    });
    send(kR2D + QStringLiteral("*FRAME_FORMAT GET"), [this](const EngineReply &r) {
        const QSignalBlocker b(m_frameFormat);
        m_frameFormat->setCurrentIndex(std::max(0, m_frameFormat->findData(r.trimmed())));
        updateRate();
    });
    send(kR2D + QStringLiteral("*RESOLUTION GET"), [this](const EngineReply &r) {
        const QStringList p = r.trimmed().split(u' ', Qt::SkipEmptyParts);
        if (p.size() < 2)
            return;
        const QSignalBlocker b1(m_width), b2(m_height);
        m_width->setValue(p[0].toInt());
        m_height->setValue(p[1].toInt());
    });
    send(kR2D + QStringLiteral("*CLIP_NAME GET"), [this](const EngineReply &r) {
        const QString path = r.trimmed();
        const qsizetype slash = path.lastIndexOf(u'/');
        if (!m_dir->hasFocus())
            m_dir->setText(slash >= 0 ? path.left(slash) : QString());
        if (!m_name->hasFocus())
            m_name->setText(slash >= 0 ? path.mid(slash + 1) : path);
        send(kR2D + QStringLiteral("*CLIP_NAME EXPAND"), [this](const EngineReply &e) {
            const QString tip = e.ok() ? tr("Expands to %1").arg(e.trimmed()) : QString();
            m_dir->setToolTip(tip);
            m_name->setToolTip(tip);
        });
    });
    send(kR2D + QStringLiteral("*START GET"), [this](const EngineReply &r) {
        const QSignalBlocker b(m_start);
        m_start->setValue(r.trimmed().toInt());
        updateDuration();
    });
    send(kR2D + QStringLiteral("*END GET"), [this](const EngineReply &r) {
        const QSignalBlocker b(m_end);
        m_end->setValue(r.trimmed().toInt());
        updateDuration();
    });
}

void PostPage::refreshPlugin()
{
    const QString plugin = m_plugin->currentData().toString();
    if (plugin == QLatin1String("FFMPEG")) {
        send(kR2D + QStringLiteral("*PLUGIN_INSTANCE*CONTAINERS GET"), [this](const EngineReply &r) {
            const QSignalBlocker b(m_container);
            m_container->clear();
            for (const QString &line : r.payload.split(u'\n', Qt::SkipEmptyParts)) {
                const QStringList f = line.split(u'|');
                m_container->addItem(f.value(1).contains(u'.') ? f.value(1) : QStringLiteral("%1 (.%2)").arg(f.value(1), f.value(2)), f.value(0));
            }
            send(kR2D + QStringLiteral("*PLUGIN_INSTANCE*CONTAINER GET"), [this](const EngineReply &c) {
                const QSignalBlocker b2(m_container);
                m_container->setCurrentIndex(std::max(0, m_container->findData(c.trimmed())));
                refreshCodecs();
            });
        });
        send(kR2D + QStringLiteral("*PLUGIN_INSTANCE*BITRATE GET"), [this](const EngineReply &r) {
            const QSignalBlocker b(m_bitrate);
            m_bitrate->setValue(r.trimmed().toDouble());
        });
    } else {
        refreshPixelCaps();
    }
    if (plugin == QLatin1String("FFMPEG") || plugin == QLatin1String("JPG"))
        send(kR2D + QStringLiteral("*PLUGIN_INSTANCE*QUALITY GET"), [this](const EngineReply &r) {
            const QSignalBlocker b(m_quality);
            m_quality->setValue(r.trimmed().toInt());
        });
    if (plugin != QLatin1String("JPG"))
        send(kR2D + QStringLiteral("*PLUGIN_INSTANCE*ALPHA GET"), [this](const EngineReply &r) {
            const QSignalBlocker b(m_alpha);
            m_alpha->setCurrentIndex(std::max(0, m_alpha->findData(r.trimmed())));
        });
}

void PostPage::refreshCodecs()
{
    send(kR2D + QStringLiteral("*PLUGIN_INSTANCE*CODECS GET"), [this](const EngineReply &r) {
        const QSignalBlocker b(m_codec);
        m_codec->clear();
        for (const QString &line : r.payload.split(u'\n', Qt::SkipEmptyParts)) {
            const QStringList f = line.split(u'|');
            m_codec->addItem(f.value(2) == QLatin1String("1") ? tr("%1 — alpha").arg(f.value(1)) : f.value(1), f.value(0));
        }
        if (m_codec->count() == 0)
            showError(tr("No video encoder is available for this container (FFmpeg missing or without encoders)."));
        send(kR2D + QStringLiteral("*PLUGIN_INSTANCE*CODEC GET"), [this](const EngineReply &c) {
            const QSignalBlocker b2(m_codec);
            m_codec->setCurrentIndex(std::max(0, m_codec->findData(c.trimmed())));
            refreshEncoders();
            refreshPixelCaps();
        });
    });
}

void PostPage::refreshEncoders()
{
    send(kR2D + QStringLiteral("*PLUGIN_INSTANCE*ENCODERS GET"), [this](const EngineReply &r) {
        const QSignalBlocker b(m_encoder);
        m_encoder->clear();
        for (const QString &line : r.payload.split(u'\n', Qt::SkipEmptyParts)) {
            const QStringList f = line.split(u'|');
            m_encoder->addItem(f.value(2).isEmpty() ? f.value(0) : f.value(2), f.value(0));
            m_encoder->setItemData(m_encoder->count() - 1, f.value(0), Qt::ToolTipRole);
        }
        send(kR2D + QStringLiteral("*PLUGIN_INSTANCE*ENCODER GET"), [this](const EngineReply &c) {
            const QSignalBlocker b2(m_encoder);
            m_encoder->setCurrentIndex(std::max(0, m_encoder->findData(c.trimmed())));
        });
    });
}

void PostPage::refreshPixelCaps()
{
    send(kR2D + QStringLiteral("*PIXEL_FORMAT GET_CAPS"), [this](const EngineReply &caps) {
        const bool rgba = caps.trimmed().split(u' ').contains(QStringLiteral("RGBA"));
        send(kR2D + QStringLiteral("*PIXEL_FORMAT GET"), [this, rgba](const EngineReply &r) {
            const QSignalBlocker b(m_pixel);
            m_pixel->setCurrentIndex(std::max(0, m_pixel->findData(r.trimmed())));
            m_pixel->setItemData(1, rgba ? QVariant() : QVariant(0), Qt::UserRole - 1); // disable RGBA when not possible
            m_pixel->setToolTip(rgba ? QString() : tr("This codec / format cannot store alpha"));
            updateVisibility();
        });
    });
}

void PostPage::updateVisibility()
{
    const QString plugin = m_plugin->currentData().toString();
    const bool ff = plugin == QLatin1String("FFMPEG");
    for (QWidget *w : std::as_const(m_ffmpegRows))
        w->setVisible(ff);
    for (QWidget *w : std::as_const(m_qualityRows))
        w->setVisible(ff || plugin == QLatin1String("JPG"));
    const bool alpha = m_pixel->currentData().toString() == QLatin1String("RGBA");
    for (QWidget *w : std::as_const(m_alphaRows))
        w->setVisible(plugin != QLatin1String("JPG"));
    m_alpha->setEnabled(alpha && !m_recording);
}

void PostPage::updateRate()
{
    const bool interlaced = m_frameFormat->currentData().toString() != QLatin1String("FRAMES_FULLRATE");
    m_rate->setText(interlaced ? tr("%1 fps, interlaced").arg(rateText(m_clock / 2)) : tr("%1 fps").arg(rateText(m_clock)));
    updateDuration();
}

void PostPage::updateDuration()
{
    const int frames = m_end->value() - m_start->value() + 1;
    const bool interlaced = m_frameFormat->currentData().toString() != QLatin1String("FRAMES_FULLRATE");
    const double fps = interlaced ? m_clock / 2 : m_clock;
    m_duration->setText(tr("%1 frames (%2 s)").arg(frames).arg(fps > 0 ? frames / fps : 0, 0, 'f', 2));
}

void PostPage::sendClipName()
{
    QString dir = m_dir->text().trimmed();
    QString name = m_name->text().trimmed();
    if (name.isEmpty())
        name = QStringLiteral("<base_scene_name>");
    const QString path = dir.isEmpty() ? name : (dir.endsWith(u'/') ? dir + name : dir + u'/' + name);
    set(kR2D + QStringLiteral("*CLIP_NAME"), quoted(path), true);
}

void PostPage::setRecording(bool on)
{
    const bool changed = m_recording != on;
    m_recording = on;
    if (changed && m_active)
        refresh(); // what is recorded (another client may have changed the settings)
    for (QWidget *w : std::as_const(m_form))
        w->setEnabled(!on);
    m_record->setEnabled(!on && m_active);
    m_stop->setEnabled(on);
    updateVisibility();
}

QString PostPage::statusText() const
{
    return m_status;
}

void PostPage::pollStatus()
{
    send(kR2D + QStringLiteral(" GET_STATUS"), [this](const EngineReply &r) {
        if (!r.ok())
            return;
        m_status = r.trimmed();
        const QString main = m_status.section(QStringLiteral(" | "), 0, 0);
        const QString warning = m_status.section(QStringLiteral(" | "), 1);
        const QStringList f = main.split(u' ');
        const QString state = f.value(0);
        if (state == QLatin1String("RECORDING")) {
            if (!m_recording)
                setRecording(true);
            const qint64 frame = f.value(1).toLongLong(), start = f.value(2).toLongLong(), end = f.value(3).toLongLong();
            const double fps = f.value(4).toDouble();
            const qint64 total = end - start + 1, done = frame - start + 1;
            m_progress->setRange(0, int(std::min<qint64>(total, INT_MAX)));
            m_progress->setValue(int(std::max<qint64>(0, done)));
            const double eta = fps > 0 ? (total - done) / fps : 0;
            m_frameLabel->setText(tr("Frame %1 of %2 — %3 fps — %4 s left").arg(done).arg(total).arg(fps, 0, 'f', 1).arg(eta, 0, 'f', 0));
            m_statusLabel->setText(tr("Recording %1").arg(main.section(u' ', 5)) + (warning.isEmpty() ? QString() : QStringLiteral("\n") + warning));
        } else {
            if (m_recording)
                setRecording(false);
            if (state == QLatin1String("DONE")) {
                m_progress->setValue(m_progress->maximum());
                m_frameLabel->setText(tr("%1 frames in %2 s").arg(f.value(1), f.value(2)));
                m_statusLabel->setText(tr("Done: %1").arg(main.section(u' ', 3)));
            } else if (state == QLatin1String("STOPPED")) {
                m_frameLabel->setText(tr("Stopped after %1 frames").arg(f.value(1)));
                m_statusLabel->setText(main.section(u' ', 2));
            } else if (state == QLatin1String("ERROR")) {
                m_frameLabel->clear();
                m_statusLabel->setText(tr("Error: %1").arg(main.section(u' ', 1)));
            } else {
                m_frameLabel->clear();
                m_statusLabel->clear();
            }
            if (!warning.isEmpty())
                m_statusLabel->setText(m_statusLabel->text() + QStringLiteral("\n") + warning);
        }
    });
}

void PostPage::refreshTemplates()
{
    send(kR2D + QStringLiteral("*TEMPLATE GET"), [this](const EngineReply &cur) {
        m_loadedTemplate = cur.ok() ? cur.trimmed() : QString();
        m_clipBox->setTitle(m_loadedTemplate.isEmpty() ? tr("Clip Plugin") : tr("Clip Plugin — %1").arg(m_loadedTemplate));
        m_save->setEnabled(!m_loadedTemplate.isEmpty() && !m_recording);
        send(kR2D + QStringLiteral("*TEMPLATE*LIST GET"), [this](const EngineReply &r) {
            const QString selected = m_templates->currentItem() ? m_templates->currentItem()->text() : m_loadedTemplate;
            m_templates->clear();
            if (!r.ok())
                return;
            for (const QString &n : r.payload.split(u'\n', Qt::SkipEmptyParts)) {
                auto *it = new QListWidgetItem(n, m_templates);
                if (n == m_loadedTemplate) {
                    QFont f = it->font();
                    f.setBold(true);
                    it->setFont(f);
                }
                if (n == selected)
                    m_templates->setCurrentItem(it);
            }
        });
    });
}

void PostPage::saveTemplate(const QString &name)
{
    if (name.isEmpty())
        return;
    send(kR2D + QStringLiteral("*TEMPLATE SAVE ") + quoted(name), [this](const EngineReply &r) {
        if (!r.ok())
            showError(r.errorReason);
        refreshTemplates();
    });
}

void PostPage::renameTemplate(const QString &name)
{
    bool ok = false;
    const QString to = QInputDialog::getText(this, tr("Rename Template"), tr("New name:"), QLineEdit::Normal, name, &ok).trimmed();
    if (!ok || to.isEmpty() || to == name)
        return;
    send(kR2D + QStringLiteral("*TEMPLATE RENAME ") + quoted(name) + u' ' + quoted(to), [this](const EngineReply &r) {
        if (!r.ok())
            showError(r.errorReason);
        refreshTemplates();
    });
}

void PostPage::templateMenu(const QPoint &pos)
{
    QListWidgetItem *it = m_templates->itemAt(pos);
    if (!it || m_recording)
        return;
    const QString name = it->text();
    QMenu menu(this);
    menu.addAction(tr("Load"), this, [this, it] { emit m_templates->itemDoubleClicked(it); });
    menu.addAction(tr("Rename\tF2"), this, [this, name] { renameTemplate(name); });
    menu.addAction(tr("Delete %1").arg(name), this, [this, name] {
        send(kR2D + QStringLiteral("*TEMPLATE DELETE ") + quoted(name), [this](const EngineReply &r) {
            if (!r.ok())
                showError(r.errorReason);
            refreshTemplates();
        });
    });
    menu.exec(m_templates->viewport()->mapToGlobal(pos));
}

void PostPage::pollPreview()
{
    BinaryLink *bin = m_engine->binary();
    if (!m_active || m_previewPending || !bin || !bin->isConnected())
        return;
    const QSize want = m_preview->wanted();
    m_previewPending = true;
    bin->send(QStringLiteral("OBC_POST_PREVIEW %1 %2 %3").arg(want.width()).arg(want.height()).arg(m_previewFrame), this,
              [this](const BinaryReply &r) {
                  m_previewPending = false;
                  if (r.error)
                      return;
                  // PR§4.4: "<frame>[ png | jpg <fill bytes>]\n<data>" inside the 6998 icon framing.
                  QString err;
                  const QByteArray payload = BinaryLink::extractIconPng(r.payload, &err);
                  const qsizetype nl = payload.indexOf('\n');
                  if (nl < 0)
                      return;
                  const QList<QByteArray> head = payload.left(nl).split(' ');
                  const qint64 frame = head.value(0).toLongLong();
                  if (frame < 0) {
                      if (m_previewFrame != frame)
                          m_preview->clear();
                      m_previewFrame = frame;
                      return;
                  }
                  const QByteArray data = payload.mid(nl + 1);
                  QImage img;
                  if (head.value(1) == "png") {
                      img.loadFromData(data, "PNG");
                      img = img.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
                  } else if (head.value(1) == "jpg") {
                      const qsizetype n = head.value(2).toLongLong();
                      const QImage fill = QImage::fromData(data.left(n), "JPG").convertToFormat(QImage::Format_RGB888);
                      const QImage alpha = QImage::fromData(data.mid(n), "JPG").convertToFormat(QImage::Format_Grayscale8);
                      if (!fill.isNull() && fill.size() == alpha.size()) {
                          img = QImage(fill.size(), QImage::Format_RGBA8888_Premultiplied);
                          for (int y = 0; y < img.height(); ++y) {
                              const uchar *f = fill.constScanLine(y), *a = alpha.constScanLine(y);
                              uchar *o = img.scanLine(y);
                              for (int x = 0; x < img.width(); ++x) {
                                  const uchar av = a[x];
                                  o[4 * x + 0] = std::min(f[3 * x + 0], av);
                                  o[4 * x + 1] = std::min(f[3 * x + 1], av);
                                  o[4 * x + 2] = std::min(f[3 * x + 2], av);
                                  o[4 * x + 3] = av;
                              }
                          }
                      }
                  }
                  if (!img.isNull()) {
                      m_previewFrame = frame;
                      m_preview->setFrame(img, frame);
                  }
              });
}

} // namespace obc
