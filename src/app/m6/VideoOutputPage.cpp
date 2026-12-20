#include "VideoOutputPage.h"

#include "engine/CommandBackend.h"
#include "engine/ReplyParser.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSpinBox>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

namespace obc {

namespace {

struct Row {
    QString id, type, state, target;
    bool enabled = false;
};

// `{<id> <type> <enabled> <state> "<target>"} …` of MAIN*OBC_OUTPUTS LIST (SL§7.2).
QList<Row> parseList(const QString &payload)
{
    QList<Row> rows;
    static const QRegularExpression re(QStringLiteral("\\{(\\S+) (\\S+) ([01]) (\\S+) \"((?:[^\"\\\\]|\\\\.)*)\"\\}"));
    for (auto it = re.globalMatch(payload); it.hasNext();) {
        const auto m = it.next();
        rows.append({m.captured(1), m.captured(2), m.captured(4), m.captured(5), m.captured(3) == QLatin1String("1")});
    }
    return rows;
}

bool isStream(const QString &type)
{
    return type == QLatin1String("srt") || type == QLatin1String("rtmp");
}

bool isListed(const QString &type)
{
    return isStream(type) || type == QLatin1String("display");
}

void choose(QComboBox *c, const QString &value)
{
    const int i = c->findData(value);
    c->setCurrentIndex(i >= 0 ? i : 0);
}

// "12M", "6000k", "12000000" → Mbit/s (0: not set).
double megabits(const QString &text)
{
    static const QRegularExpression re(QStringLiteral("^\\s*([0-9.]+)\\s*([kKmM]?)"));
    const auto m = re.match(text);
    if (!m.hasMatch())
        return 0;
    const double n = m.captured(1).toDouble();
    const QString unit = m.captured(2).toLower();
    return unit == QLatin1String("m") ? n : unit == QLatin1String("k") ? n / 1000 : n / 1e6;
}

// "2", "2s" → seconds; "120f" (frames) → 0 (kept as it is).
double gopSeconds(const QString &text)
{
    const QString t = text.trimmed();
    if (t.endsWith(u'f'))
        return 0;
    QString n = t;
    n.remove(u's');
    return n.trimmed().toDouble();
}

} // namespace

QHash<QString, QString> parseOutputValues(const QString &payload)
{
    QHash<QString, QString> v;
    for (const QString &line : payload.split(u'\n', Qt::SkipEmptyParts)) {
        const qsizetype eq = line.indexOf(u'=');
        // The first of two lines with one name counts (the configured `bitrate`; the measured
        // one follows `state`).
        if (eq > 0 && !v.contains(line.left(eq)))
            v.insert(line.left(eq), line.mid(eq + 1).trimmed());
    }
    return v;
}

VideoOutputPage::VideoOutputPage(CommandBackend *link, QWidget *parent) : QWidget(parent), m_link(link)
{
    auto *lay = new QVBoxLayout(this);
    auto *note = new QLabel(tr("Video outputs of this renderer's program: streams over the network, and display connectors "
                               "(DisplayPort, HDMI, DVI) that belong to the renderer, not to the desktop. The fill is the picture; "
                               "the key is its transparency as a black-and-white picture, for a mixer's keyer. The picture size and "
                               "frame rate are those of Output Formats. Outputs run while the renderer is On Air. Changes apply at "
                               "once and are kept in the renderer's configuration file."),
                            this);
    note->setWordWrap(true);
    note->setStyleSheet(QStringLiteral("color: #9a9ea3;"));
    lay->addWidget(note);

    m_table = new QTableWidget(0, 5, this);
    m_table->setObjectName(QStringLiteral("videoOutputs"));
    m_table->setHorizontalHeaderLabels({tr("Output"), tr("Kind"), tr("On"), tr("State"), tr("Address / connector")});
    m_table->verticalHeader()->setVisible(false);
    m_table->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setMaximumHeight(150);
    lay->addWidget(m_table);

    auto *buttons = new QHBoxLayout;
    auto *addPair = new QPushButton(tr("Add fill + key"), this);
    addPair->setObjectName(QStringLiteral("addFillKey"));
    auto *addOne = new QPushButton(tr("Add stream…"), this);
    auto *addDisplayButton = new QPushButton(tr("Add display…"), this);
    addDisplayButton->setObjectName(QStringLiteral("addDisplay"));
    auto *remove = new QPushButton(tr("Remove"), this);
    buttons->addWidget(addPair);
    buttons->addWidget(addOne);
    buttons->addWidget(addDisplayButton);
    buttons->addWidget(remove);
    buttons->addStretch(1);
    lay->addLayout(buttons);

    m_form = new QWidget(this);
    auto *form = new QFormLayout(m_form);
    m_formLayout = form;
    form->setContentsMargins(0, 0, 0, 0);
    m_enabled = new QCheckBox(tr("Output is switched on"), m_form);
    m_connectorRow = new QWidget(m_form);
    auto *connectorLay = new QHBoxLayout(m_connectorRow);
    connectorLay->setContentsMargins(0, 0, 0, 0);
    m_connector = new QComboBox(m_connectorRow);
    m_connector->setObjectName(QStringLiteral("displayConnector"));
    m_connectorState = new QLabel(m_connectorRow);
    m_take = new QPushButton(tr("Take from desktop"), m_connectorRow);
    m_take->setObjectName(QStringLiteral("takeDisplay"));
    m_give = new QPushButton(tr("Return to desktop"), m_connectorRow);
    connectorLay->addWidget(m_connector);
    connectorLay->addWidget(m_connectorState, 1);
    connectorLay->addWidget(m_take);
    connectorLay->addWidget(m_give);
    m_signal = new QComboBox(m_form);
    m_signal->addItem(tr("Fill"), QStringLiteral("fill"));
    m_signal->addItem(tr("Key"), QStringLiteral("key"));
    m_fill = new QComboBox(m_form);
    m_fill->addItem(tr("Shaped (premultiplied, over black)"), QStringLiteral("shaped"));
    m_fill->addItem(tr("Unshaped (straight colour)"), QStringLiteral("unshaped"));
    m_protocol = new QLabel(m_form);
    m_url = new QLineEdit(m_form);
    m_url->setObjectName(QStringLiteral("streamUrl"));
    m_codec = new QComboBox(m_form);
    m_codec->addItem(QStringLiteral("H.264"), QStringLiteral("h264"));
    m_codec->addItem(QStringLiteral("HEVC (H.265)"), QStringLiteral("hevc"));
    m_codec->addItem(QStringLiteral("AV1"), QStringLiteral("av1"));
    m_encoder = new QComboBox(m_form);
    m_encoder->addItem(tr("Automatic (hardware first)"), QStringLiteral("auto"));
    m_encoder->addItem(tr("NVIDIA NVENC (hardware)"), QStringLiteral("nvenc"));
    m_encoder->addItem(tr("VAAPI: Intel, AMD (hardware)"), QStringLiteral("vaapi"));
    m_encoder->addItem(tr("Software"), QStringLiteral("software"));
    m_bitrate = new QDoubleSpinBox(m_form);
    m_bitrate->setRange(0, 1000);
    m_bitrate->setDecimals(1);
    m_bitrate->setSuffix(tr(" Mbit/s"));
    m_bitrate->setSpecialValueText(tr("Default (12 Mbit/s SRT, 6 Mbit/s RTMP)"));
    m_gop = new QDoubleSpinBox(m_form);
    m_gop->setRange(0.1, 30);
    m_gop->setDecimals(1);
    m_gop->setSuffix(tr(" s"));
    m_bframes = new QSpinBox(m_form);
    m_bframes->setRange(0, 2);
    m_preset = new QLineEdit(m_form);
    m_preset->setPlaceholderText(tr("default: p4 (NVENC), veryfast (software)"));
    m_audio = new QComboBox(m_form);
    m_audio->addItem(tr("Default (silent track for RTMP, none for SRT)"), QString());
    m_audio->addItem(tr("Silent track"), QStringLiteral("silent"));
    m_audio->addItem(tr("No audio"), QStringLiteral("none"));
    m_status = new QLabel(m_form);
    m_status->setWordWrap(true);
    m_status->setTextInteractionFlags(Qt::TextSelectableByMouse);
    form->addRow(QString(), m_enabled);
    form->addRow(tr("Signal"), m_signal);
    form->addRow(tr("Fill mode"), m_fill);
    form->addRow(tr("Protocol"), m_protocol);
    form->addRow(tr("Connector"), m_connectorRow);
    form->addRow(tr("Address"), m_url);
    form->addRow(tr("Codec"), m_codec);
    form->addRow(tr("Encoder"), m_encoder);
    form->addRow(tr("Bit rate"), m_bitrate);
    form->addRow(tr("Keyframe every"), m_gop);
    form->addRow(tr("B-frames"), m_bframes);
    form->addRow(tr("Encoder preset"), m_preset);
    form->addRow(tr("Audio"), m_audio);
    form->addRow(tr("Status"), m_status);
    lay->addWidget(m_form);
    m_form->setEnabled(false);

    auto *bottom = new QHBoxLayout;
    auto *detect = new QPushButton(tr("Detect encoders"), this);
    detect->setObjectName(QStringLiteral("detectEncoders"));
    auto *applyButton = new QPushButton(tr("Apply"), this);
    applyButton->setObjectName(QStringLiteral("videoOutputApply"));
    bottom->addWidget(detect);
    bottom->addStretch(1);
    bottom->addWidget(applyButton);
    lay->addLayout(bottom);
    m_encoders = new QPlainTextEdit(this);
    m_encoders->setReadOnly(true);
    m_encoders->setPlaceholderText(tr("Detect encoders lists the hardware and software encoders this renderer can use."));
    m_encoders->setMaximumHeight(130);
    lay->addWidget(m_encoders);
    lay->addStretch(1);

    m_poll = new QTimer(this);
    m_poll->setInterval(1000);
    connect(m_poll, &QTimer::timeout, this, &VideoOutputPage::pollStatus);
    connect(m_signal, &QComboBox::currentIndexChanged, this, [this] { m_fill->setEnabled(m_signal->currentData().toString() == QLatin1String("fill")); });
    connect(m_table, &QTableWidget::itemSelectionChanged, this, [this] {
        const int row = m_table->currentRow();
        const QString id = row >= 0 && m_table->item(row, 0) ? m_table->item(row, 0)->text() : QString();
        if (id != m_selected)
            load(id);
    });
    connect(addPair, &QPushButton::clicked, this, &VideoOutputPage::addFillAndKey);
    connect(addOne, &QPushButton::clicked, this, [this] {
        bool ok = false;
        const QString id = QInputDialog::getText(this, tr("Add stream"), tr("Name (letters, digits, - and _):"), QLineEdit::Normal, QStringLiteral("stream1"), &ok).trimmed();
        if (!ok || id.isEmpty())
            return;
        const QStringList kinds{tr("SRT"), tr("RTMP")};
        const QString kind = QInputDialog::getItem(this, tr("Add stream"), tr("Protocol:"), kinds, 0, false, &ok);
        if (!ok)
            return;
        const QStringList signalNames{tr("Fill"), tr("Key")};
        const QString sig = QInputDialog::getItem(this, tr("Add stream"), tr("Signal:"), signalNames, 0, false, &ok);
        if (!ok)
            return;
        addStream(id, kind == kinds[0] ? QStringLiteral("srt") : QStringLiteral("rtmp"), sig == signalNames[0] ? QStringLiteral("fill") : QStringLiteral("key"), QString());
    });
    connect(addDisplayButton, &QPushButton::clicked, this, [this] {
        // The connectors as the renderer's machine has them now.
        send(QStringLiteral("MAIN*OBC_OUTPUTS DISPLAYS"), [this](bool ok, const QString &payload) {
            if (!ok) {
                QMessageBox::warning(this, tr("Video Output"), payload);
                return;
            }
            QStringList labels, names;
            static const QRegularExpression re(QStringLiteral("\\{(\\S+) (\\S+) \"((?:[^\"\\\\]|\\\\.)*)\"\\}"));
            for (auto it = re.globalMatch(payload); it.hasNext();) {
                const auto m = it.next();
                if (m.captured(2) == QLatin1String("disconnected"))
                    continue;
                names << m.captured(1);
                labels << QStringLiteral("%1 — %2").arg(m.captured(1), m.captured(2) == QLatin1String("leasable") ? tr("free for the renderer") : tr("a monitor of the desktop"));
            }
            if (names.isEmpty()) {
                QMessageBox::information(this, tr("Video Output"), tr("No monitor or converter is connected to a free connector of the renderer's machine."));
                return;
            }
            bool chosen = false;
            const QString label = QInputDialog::getItem(this, tr("Add display"), tr("Connector:"), labels, 0, false, &chosen);
            if (!chosen)
                return;
            const QString connector = names.value(labels.indexOf(label));
            const QStringList signalNames{tr("Fill"), tr("Key")};
            const QString sig = QInputDialog::getItem(this, tr("Add display"), tr("Signal:"), signalNames, 0, false, &chosen);
            if (!chosen)
                return;
            // Named after the signal, like the streams: fill, key (fill2, key2 … when taken).
            const QString signal = sig == signalNames[0] ? QStringLiteral("fill") : QStringLiteral("key");
            QString id = signal;
            for (int n = 2; m_ids.contains(id); ++n)
                id = QStringLiteral("%1%2").arg(signal).arg(n);
            addDisplay(id, connector, signal);
        });
    });
    connect(m_take, &QPushButton::clicked, this, [this] {
        if (QMessageBox::question(this, tr("Video Output"),
                                  tr("Take %1 from the desktop of the renderer's machine? The monitor goes dark until the renderer is On Air; "
                                     "its windows move to the other screens. That machine asks for the administrator's password. "
                                     "It lasts until the machine restarts or the display is returned.")
                                      .arg(m_connector->currentData().toString()))
            == QMessageBox::Yes)
            acquireDisplay(true);
    });
    connect(m_give, &QPushButton::clicked, this, [this] { acquireDisplay(false); });
    connect(m_connector, &QComboBox::currentIndexChanged, this, &VideoOutputPage::showConnectorState);
    connect(remove, &QPushButton::clicked, this, [this] {
        if (m_selected.isEmpty())
            return;
        // A display output is removed at once; a stream is removed after asking.
        const QString question = removeQuestion();
        if (question.isEmpty() || QMessageBox::question(this, tr("Video Output"), question) == QMessageBox::Yes)
            removeSelected();
    });
    connect(applyButton, &QPushButton::clicked, this, &VideoOutputPage::apply);
    connect(detect, &QPushButton::clicked, this, &VideoOutputPage::detectEncoders);
    for (QWidget *w : std::initializer_list<QWidget *>{m_connectorRow})
        m_formLayout->setRowVisible(w, false);
    refreshConnectors();
    connect(this, &VideoOutputPage::applied, this, [this](bool ok, const QString &message) {
        if (!ok)
            m_status->setText(tr("Not applied: %1").arg(message));
    });
    reload();
}

void VideoOutputPage::send(const QString &cmd, std::function<void(bool, const QString &)> done)
{
    if (!m_link) {
        if (done)
            done(false, tr("no renderer"));
        return;
    }
    m_link->send(cmd, this, [done = std::move(done)](const EngineReply &r) {
        if (done)
            done(r.ok(), r.ok() ? r.payload : r.errorReason);
    });
}

void VideoOutputPage::reload()
{
    send(QStringLiteral("MAIN*OBC_OUTPUTS LIST"), [this](bool ok, const QString &payload) {
        if (!ok)
            return;
        QList<Row> rows;
        for (const Row &r : parseList(payload))
            if (isListed(r.type))
                rows << r;
        m_ids.clear();
        m_table->blockSignals(true);
        m_table->setRowCount(int(rows.size()));
        int selectedRow = -1;
        for (int i = 0; i < rows.size(); ++i) {
            const Row &r = rows[i];
            m_ids << r.id;
            const QStringList cells{r.id, r.type == QLatin1String("display") ? tr("Display") : r.type.toUpper(), r.enabled ? tr("yes") : tr("no"), r.state, r.target};
            for (int c = 0; c < cells.size(); ++c)
                m_table->setItem(i, c, new QTableWidgetItem(cells[c]));
            if (r.id == m_selected)
                selectedRow = i;
        }
        if (selectedRow >= 0)
            m_table->selectRow(selectedRow);
        m_table->blockSignals(false);
        if (selectedRow < 0) {
            m_selected.clear();
            if (!rows.isEmpty())
                m_table->selectRow(0);
            else
                load(QString());
        }
        emit listed();
    });
}

QString VideoOutputPage::removeQuestion() const
{
    // A display output is not a stream: the Kind column of its row (or its values) says which.
    // A display is removed without a question (empty text).
    const int row = int(m_ids.indexOf(m_selected));
    const QTableWidgetItem *kind = row >= 0 ? m_table->item(row, 1) : nullptr;
    if ((kind && kind->text() == tr("Display")) || (!kind && m_type == QLatin1String("display")))
        return QString();
    return tr("Remove the stream %1?").arg(m_selected);
}

void VideoOutputPage::select(const QString &id)
{
    const int row = int(m_ids.indexOf(id));
    if (row >= 0)
        m_table->selectRow(row);
}

void VideoOutputPage::load(const QString &id)
{
    m_selected = id;
    m_have.clear();
    m_form->setEnabled(false);
    if (id.isEmpty()) {
        m_status->clear();
        return;
    }
    send(QStringLiteral("MAIN*OBC_OUTPUTS*%1 GET").arg(id), [this, id](bool ok, const QString &payload) {
        if (!ok || id != m_selected)
            return;
        const QHash<QString, QString> v = parseOutputValues(payload);
        m_have = v;
        showValues(v);
        showStatus(payload);
        m_form->setEnabled(true);
        m_fill->setEnabled(m_signal->currentData().toString() == QLatin1String("fill"));
    });
}

void VideoOutputPage::showValues(const QHash<QString, QString> &v)
{
    m_type = v.value(QStringLiteral("type"));
    const bool srt = m_type == QLatin1String("srt");
    const bool display = m_type == QLatin1String("display");
    for (QWidget *w : std::initializer_list<QWidget *>{m_protocol, m_url, m_codec, m_encoder, m_bitrate, m_gop, m_bframes, m_preset, m_audio})
        m_formLayout->setRowVisible(w, !display);
    m_formLayout->setRowVisible(m_connectorRow, display);
    if (display) {
        m_connector->blockSignals(true);
        m_connector->clear();
        const QString have = v.value(QStringLiteral("connector"));
        QStringList names = m_connectorStates.keys();
        if (!have.isEmpty() && !names.contains(have))
            names << have;
        names.sort();
        for (const QString &n : std::as_const(names))
            if (n == have || m_connectorStates.value(n) != QLatin1String("disconnected"))
                m_connector->addItem(n, n);
        choose(m_connector, have);
        m_connector->blockSignals(false);
        showConnectorState();
    }
    m_protocol->setText(srt ? tr("SRT (MPEG-TS)") : tr("RTMP (FLV)"));
    m_url->setPlaceholderText(srt ? QStringLiteral("srt://0.0.0.0:9710?mode=listener   |   srt://receiver:9710") : QStringLiteral("rtmp://server/app/key"));
    m_enabled->setChecked(v.value(QStringLiteral("enabled")) == QLatin1String("true"));
    choose(m_signal, v.value(QStringLiteral("signal"), QStringLiteral("fill")));
    choose(m_fill, v.value(QStringLiteral("fill"), QStringLiteral("shaped")));
    m_url->setText(v.value(QStringLiteral("url")));
    choose(m_codec, v.value(QStringLiteral("codec"), QStringLiteral("h264")));
    choose(m_encoder, v.value(QStringLiteral("encoder"), QStringLiteral("auto")));
    m_bitrate->setValue(megabits(v.value(QStringLiteral("bitrate"))));
    const double gop = gopSeconds(v.value(QStringLiteral("gop"), QStringLiteral("2s")));
    m_gop->setEnabled(gop > 0); // a keyframe interval in frames stays as it is
    m_gop->setValue(gop > 0 ? gop : 2);
    m_bframes->setValue(v.value(QStringLiteral("bframes")).toInt());
    m_preset->setText(v.value(QStringLiteral("preset")));
    choose(m_audio, v.value(QStringLiteral("audio")));
}

void VideoOutputPage::showStatus(const QString &payload)
{
    // After `state=` come the running values (the encoder in use, the measured bit rate); the
    // lines before it are the settings (two share a name: encoder, bitrate).
    const qsizetype at = payload.indexOf(QLatin1String("state="));
    const QHash<QString, QString> v = parseOutputValues(at >= 0 ? payload.mid(at) : QString());
    const QString state = v.value(QStringLiteral("state"));
    QStringList parts{state};
    if (!v.value(QStringLiteral("encoder")).isEmpty())
        parts << tr("encoder %1").arg(v.value(QStringLiteral("encoder")));
    if (!v.value(QStringLiteral("mode")).isEmpty())
        parts << v.value(QStringLiteral("mode"));
    if (v.value(QStringLiteral("repeated")).toLongLong() > 0)
        parts << tr("%1 frames repeated").arg(v.value(QStringLiteral("repeated")));
    if (v.value(QStringLiteral("bitrate")).toDouble() > 0)
        parts << tr("%1 Mbit/s").arg(v.value(QStringLiteral("bitrate")).toDouble() / 1e6, 0, 'f', 1);
    if (v.value(QStringLiteral("delivered")).toLongLong() > 0)
        parts << tr("%1 frames sent, %2 dropped").arg(v.value(QStringLiteral("delivered"))).arg(v.value(QStringLiteral("dropped")).toLongLong() + v.value(QStringLiteral("droppedInternal")).toLongLong());
    if (!v.value(QStringLiteral("reason")).isEmpty())
        parts << v.value(QStringLiteral("reason"));
    if (state == QLatin1String("closed"))
        parts << tr("the renderer is not On Air");
    parts.removeAll(QString());
    m_status->setText(parts.join(QStringLiteral(" · ")));
    const int row = int(m_ids.indexOf(m_selected));
    if (row >= 0 && m_table->item(row, 3))
        m_table->item(row, 3)->setText(state);
}

void VideoOutputPage::pollStatus()
{
    if (m_selected.isEmpty())
        return;
    const QString id = m_selected;
    send(QStringLiteral("MAIN*OBC_OUTPUTS*%1 GET").arg(id), [this, id](bool ok, const QString &payload) {
        if (ok && id == m_selected)
            showStatus(payload);
    });
}

QHash<QString, QString> VideoOutputPage::edited() const
{
    QHash<QString, QString> v;
    v.insert(QStringLiteral("enabled"), m_enabled->isChecked() ? QStringLiteral("true") : QStringLiteral("false"));
    v.insert(QStringLiteral("signal"), m_signal->currentData().toString());
    v.insert(QStringLiteral("fill"), m_fill->currentData().toString());
    if (m_type == QLatin1String("display")) {
        v.insert(QStringLiteral("connector"), m_connector->currentData().toString());
        return v;
    }
    v.insert(QStringLiteral("url"), m_url->text().trimmed());
    v.insert(QStringLiteral("codec"), m_codec->currentData().toString());
    v.insert(QStringLiteral("encoder"), m_encoder->currentData().toString());
    v.insert(QStringLiteral("bitrate"), m_bitrate->value() > 0 ? QStringLiteral("%1k").arg(qRound(m_bitrate->value() * 1000)) : QString());
    if (m_gop->isEnabled())
        v.insert(QStringLiteral("gop"), QStringLiteral("%1s").arg(m_gop->value(), 0, 'f', 1));
    v.insert(QStringLiteral("bframes"), QString::number(m_bframes->value()));
    v.insert(QStringLiteral("preset"), m_preset->text().trimmed());
    v.insert(QStringLiteral("audio"), m_audio->currentData().toString());
    return v;
}

void VideoOutputPage::apply()
{
    if (m_selected.isEmpty())
        return;
    // Only what differs from the renderer's values; an RTMP address is shown masked
    // (rtmp://host/app/****) and is sent only when it was typed again.
    const QHash<QString, QString> now = edited();
    QStringList pairs;
    for (auto it = now.cbegin(); it != now.cend(); ++it) {
        QString have = m_have.value(it.key());
        if (it.key() == QLatin1String("bitrate"))
            have = megabits(have) > 0 ? QStringLiteral("%1k").arg(qRound(megabits(have) * 1000)) : QString();
        if (it.key() == QLatin1String("gop"))
            have = QStringLiteral("%1s").arg(gopSeconds(have.isEmpty() ? QStringLiteral("2s") : have), 0, 'f', 1);
        if (it.value() == have)
            continue;
        if (it.value().contains(QRegularExpression(QStringLiteral("\\s")))) {
            emit applied(false, tr("%1 must not contain spaces").arg(it.key()));
            return;
        }
        pairs << it.key() + u'=' + it.value();
    }
    if (pairs.isEmpty()) {
        emit applied(true, QString());
        return;
    }
    pairs.sort();
    const QString id = m_selected;
    send(QStringLiteral("MAIN*OBC_OUTPUTS*%1 SET %2").arg(id, pairs.join(u' ')), [this, id](bool ok, const QString &message) {
        emit applied(ok, ok ? QString() : message);
        if (ok) {
            m_selected.clear(); // read the values back
            m_selected = id;
            reload();
            load(id);
        }
    });
}

void VideoOutputPage::addStream(const QString &id, const QString &protocol, const QString &signal, const QString &url)
{
    send(QStringLiteral("MAIN*OBC_OUTPUTS ADD %1 %2").arg(id, protocol), [this, id, signal, url](bool ok, const QString &message) {
        if (!ok) {
            emit applied(false, message);
            return;
        }
        QStringList pairs{QStringLiteral("signal=") + signal};
        if (!url.isEmpty())
            pairs << QStringLiteral("url=") + url;
        send(QStringLiteral("MAIN*OBC_OUTPUTS*%1 SET %2").arg(id, pairs.join(u' ')), [this, id](bool ok2, const QString &message2) {
            emit applied(ok2, ok2 ? QString() : message2);
            m_selected = id;
            reload();
            load(id);
        });
    });
}

void VideoOutputPage::addDisplay(const QString &id, const QString &connector, const QString &signal)
{
    send(QStringLiteral("MAIN*OBC_OUTPUTS ADD %1 display").arg(id), [this, id, connector, signal](bool ok, const QString &message) {
        if (!ok) {
            emit applied(false, message);
            return;
        }
        send(QStringLiteral("MAIN*OBC_OUTPUTS*%1 SET connector=%2 signal=%3").arg(id, connector, signal), [this, id](bool ok2, const QString &message2) {
            emit applied(ok2, ok2 ? QString() : message2);
            m_selected = id;
            refreshConnectors();
            reload();
            load(id);
        });
    });
}

void VideoOutputPage::acquireDisplay(bool acquire)
{
    const QString connector = m_connector->currentData().toString();
    if (connector.isEmpty())
        return;
    send(QStringLiteral("MAIN*OBC_OUTPUTS %1 %2").arg(acquire ? QStringLiteral("ACQUIRE") : QStringLiteral("RELEASE"), connector), [this](bool ok, const QString &message) {
        emit applied(ok, ok ? QString() : message);
        // The desktop needs some seconds to let the display go (or take it back).
        for (int ms : {2000, 6000, 12000})
            QTimer::singleShot(ms, this, &VideoOutputPage::refreshConnectors);
    });
}

void VideoOutputPage::refreshConnectors()
{
    send(QStringLiteral("MAIN*OBC_OUTPUTS DISPLAYS"), [this](bool ok, const QString &payload) {
        if (!ok)
            return;
        m_connectorStates.clear();
        m_connectorNames.clear();
        static const QRegularExpression re(QStringLiteral("\\{(\\S+) (\\S+) \"((?:[^\"\\\\]|\\\\.)*)\"\\}"));
        for (auto it = re.globalMatch(payload); it.hasNext();) {
            const auto m = it.next();
            m_connectorStates.insert(m.captured(1), m.captured(2));
            m_connectorNames.insert(m.captured(1), m.captured(3));
        }
        showConnectorState();
        emit connectorsListed();
    });
}

void VideoOutputPage::showConnectorState()
{
    const QString connector = m_connector->currentData().toString();
    const QString state = m_connectorStates.value(connector);
    const QString monitor = m_connectorNames.value(connector);
    m_connectorState->setText(state == QLatin1String("leasable")       ? tr("free for the renderer%1").arg(monitor.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(monitor))
                              : state == QLatin1String("desktop")      ? tr("a monitor of the desktop")
                              : state == QLatin1String("disconnected") ? tr("nothing connected")
                                                                       : QString());
    m_take->setVisible(state == QLatin1String("desktop"));
    m_give->setVisible(state == QLatin1String("leasable"));
}

void VideoOutputPage::addFillAndKey()
{
    // Free names fill, key (fill2, key2 …) and a pair of listener ports: a receiver (a mixer,
    // a player) connects to srt://<this machine>:<port>.
    int n = 1;
    auto name = [&n](const char *base) { return n == 1 ? QString::fromLatin1(base) : QStringLiteral("%1%2").arg(QLatin1String(base)).arg(n); };
    while (m_ids.contains(name("fill")) || m_ids.contains(name("key")))
        ++n;
    const int port = 9710 + 2 * (n - 1);
    const QString fill = name("fill"), key = name("key");
    addStream(fill, QStringLiteral("srt"), QStringLiteral("fill"), QStringLiteral("srt://0.0.0.0:%1?mode=listener").arg(port));
    addStream(key, QStringLiteral("srt"), QStringLiteral("key"), QStringLiteral("srt://0.0.0.0:%1?mode=listener").arg(port + 1));
}

void VideoOutputPage::removeSelected()
{
    if (m_selected.isEmpty())
        return;
    send(QStringLiteral("MAIN*OBC_OUTPUTS REMOVE %1").arg(m_selected), [this](bool ok, const QString &message) {
        emit applied(ok, ok ? QString() : message);
        m_selected.clear();
        reload();
    });
}

void VideoOutputPage::detectEncoders()
{
    // The renderer opens every encoder on a thread of its own (seconds): "detecting" until done.
    if (m_encoders->toPlainText().isEmpty() || !m_encoders->toPlainText().startsWith(tr("Detecting")))
        m_encoders->setPlainText(tr("Detecting…"));
    send(QStringLiteral("MAIN*OBC_OUTPUTS ENCODERS"), [this](bool, const QString &text) {
        if (text.trimmed() == QLatin1String("detecting"))
            QTimer::singleShot(500, this, &VideoOutputPage::detectEncoders);
        else
            m_encoders->setPlainText(text.trimmed());
    });
}

void VideoOutputPage::showEvent(QShowEvent *e)
{
    QWidget::showEvent(e);
    refreshConnectors();
    reload();
    m_poll->start();
}

void VideoOutputPage::hideEvent(QHideEvent *e)
{
    m_poll->stop();
    QWidget::hideEvent(e);
}

} // namespace obc
