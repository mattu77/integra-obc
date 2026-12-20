#include "LiveInputsPage.h"

#include "engine/CommandBackend.h"
#include "engine/ReplyParser.h"
#include "help/HelpIds.h"
#include "help/HelpMenu.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QRegularExpression>
#include <QSpinBox>
#include <QTableWidget>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <iterator>

namespace obc {

namespace {

constexpr int Channels = 32;
enum Column { ColChannel, ColSource, ColPick, ColOptions, ColStatus };

QString key(int n, const char *k)
{
    return QStringLiteral("CONFIGURATION*OBC_LIVEIN*%1*%2").arg(n).arg(QLatin1String(k));
}

} // namespace

QList<QPair<QString, QString>> parseLiveDevices(const QString &payload)
{
    QList<QPair<QString, QString>> out;
    static const QRegularExpression re(QStringLiteral("\\{\\s*\"((?:[^\"\\\\]|\\\\.)*)\"\\s+\"((?:[^\"\\\\]|\\\\.)*)\"\\s*\\}"));
    for (auto it = re.globalMatch(payload); it.hasNext();) {
        const auto m = it.next();
        QString a = m.captured(1), b = m.captured(2);
        a.replace(QLatin1String("\\\""), QLatin1String("\""));
        b.replace(QLatin1String("\\\""), QLatin1String("\""));
        out.append({a, b});
    }
    return out;
}

LiveInputsPage::LiveInputsPage(CommandBackend *link, QWidget *parent) : QWidget(parent), m_link(link)
{
    m_obc = link && link->capabilities().hasToken(QStringLiteral("live-inputs"));
    if (m_obc)
        buildObc();
    else
        buildMirror();
}

void LiveInputsPage::buildObc()
{
    auto *lay = new QVBoxLayout(this);
    auto *note = new QLabel(tr("Each Live channel can take a picture from a local capture device (a webcam) or a live stream "
                               "(SRT, RTMP, RTSP, HLS, UDP). The renderer opens it at once and keeps it in its configuration "
                               "file; scenes only say which channel they use."),
                            this);
    note->setWordWrap(true);
    note->setStyleSheet(QStringLiteral("color: #9a9ea3;"));
    lay->addWidget(note);
    auto *top = new QHBoxLayout;
    top->addWidget(new QLabel(tr("A Live, Clip or GFX channel without a picture shows"), this));
    m_inactive = new QComboBox(this);
    m_inactive->setObjectName(QStringLiteral("inactiveMode"));
    m_inactive->addItem(tr("Test card"), QStringLiteral("TESTCARD"));
    m_inactive->addItem(tr("Black"), QStringLiteral("BLACK"));
    m_inactive->addItem(tr("Transparent"), QStringLiteral("TRANSPARENT"));
    top->addWidget(m_inactive);
    top->addStretch(1);
    lay->addLayout(top);
    m_table = new QTableWidget(Channels, 5, this);
    m_table->setHorizontalHeaderLabels({tr("Channel"), tr("Source"), QString(), QString(), tr("Status")});
    m_table->verticalHeader()->hide();
    m_table->horizontalHeader()->setSectionResizeMode(ColSource, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(ColStatus, QHeaderView::ResizeToContents);
    for (int r = 0; r < Channels; ++r) {
        const int n = r + 1;
        auto *ch = new QTableWidgetItem(QStringLiteral("Live%1").arg(n));
        ch->setFlags(Qt::ItemIsEnabled);
        m_table->setItem(r, ColChannel, ch);
        auto *edit = new QLineEdit(m_table);
        edit->setObjectName(QStringLiteral("source%1").arg(n));
        edit->setPlaceholderText(tr("none"));
        edit->setFrame(false);
        m_table->setCellWidget(r, ColSource, edit);
        auto *pick = new QToolButton(m_table);
        pick->setText(tr("Choose…"));
        pick->setToolTip(tr("A local device or a stream URL"));
        connect(pick, &QToolButton::clicked, this, [this, n, pick] { chooseSource(n, pick); });
        m_table->setCellWidget(r, ColPick, pick);
        auto *opts = new QToolButton(m_table);
        opts->setText(tr("Options…"));
        connect(opts, &QToolButton::clicked, this, [this, n] { editOptions(n); });
        m_table->setCellWidget(r, ColOptions, opts);
        auto *st = new QTableWidgetItem;
        st->setFlags(Qt::ItemIsEnabled);
        m_table->setItem(r, ColStatus, st);
    }
    lay->addWidget(m_table, 1);
    auto *buttons = new QHBoxLayout;
    m_result = new QLabel(this);
    m_result->setObjectName(QStringLiteral("liveApplyResult"));
    m_result->setWordWrap(true);
    buttons->addWidget(m_result, 1);
    auto *applyBtn = new QPushButton(tr("Apply"), this);
    applyBtn->setObjectName(QStringLiteral("apply"));
    buttons->addWidget(applyBtn);
    lay->addLayout(buttons);
    connect(applyBtn, &QPushButton::clicked, this, &LiveInputsPage::apply);
    // The renderer's answer to Apply and to the options: what was applied, or why not.
    connect(this, &LiveInputsPage::applied, this, [this](int channel, bool ok, const QString &message) {
        if (channel <= 0)
            m_result->setText(message);
        else
            m_result->setText(ok ? tr("Live%1: applied").arg(channel) : tr("Live%1: not applied: %2").arg(channel).arg(message.trimmed()));
        m_result->setStyleSheet(ok ? QStringLiteral("color: #8cd86c;") : QStringLiteral("color: #ff7a7a;"));
    });
    connect(m_inactive, &QComboBox::activated, this, [this] {
        if (m_link)
            m_link->send(QStringLiteral("CONFIGURATION*OBC_LIVEIN*INACTIVE_MODE SET ") + m_inactive->currentData().toString());
    });
    m_poll = new QTimer(this);
    m_poll->setInterval(1000);
    connect(m_poll, &QTimer::timeout, this, &LiveInputsPage::pollStatus);
    reload();
}

QLineEdit *LiveInputsPage::sourceEdit(int channel) const
{
    return m_table ? qobject_cast<QLineEdit *>(m_table->cellWidget(channel - 1, ColSource)) : nullptr;
}

void LiveInputsPage::reload()
{
    if (!m_link || !m_obc)
        return;
    m_link->send(QStringLiteral("CONFIGURATION*OBC_LIVEIN*INACTIVE_MODE GET"), this, [this](const EngineReply &r) {
        m_inactive->setCurrentIndex(std::max(0, m_inactive->findData(r.payload.trimmed())));
    });
    m_link->send(QStringLiteral("CONFIGURATION*OBC_LIVEIN_DEVICES GET"), this, [this](const EngineReply &r) {
        m_devices = r.ok() ? parseLiveDevices(r.payload) : QList<QPair<QString, QString>>{};
    });
    for (int n = 1; n <= Channels; ++n)
        m_link->send(key(n, "SOURCE") + QStringLiteral(" GET"), this, [this, n](const EngineReply &r) {
            const QString v = r.ok() ? r.payload : QString();
            QLineEdit *e = sourceEdit(n);
            // A row the user is editing keeps the text typed.
            if (e && e->text().trimmed() == m_applied.value(n))
                e->setText(v);
            m_applied.insert(n, v);
        });
    pollStatus();
}

void LiveInputsPage::apply()
{
    if (!m_link || !m_obc)
        return;
    bool any = false;
    for (int n = 1; n <= Channels; ++n) {
        QLineEdit *e = sourceEdit(n);
        if (!e || e->text().trimmed() == m_applied.value(n))
            continue;
        any = true;
        const QString v = e->text().trimmed();
        // Quoted: device names and URLs may hold spaces.
        m_link->send(key(n, "SOURCE") + QStringLiteral(" SET ") + ReplyParser::quote(v), this, [this, n, v](const EngineReply &r) {
            if (r.ok())
                m_applied.insert(n, v);
            emit applied(n, r.ok(), r.ok() ? QString() : r.errorReason);
            if (!r.ok())
                if (QTableWidgetItem *st = m_table->item(n - 1, ColStatus))
                    st->setText(r.errorReason);
            pollStatus();
        });
    }
    if (!any)
        emit applied(0, true, tr("Nothing changed"));
}

void LiveInputsPage::pollStatus()
{
    if (!m_link || !m_table)
        return;
    for (int n = 1; n <= Channels; ++n) {
        if (m_applied.value(n).isEmpty()) {
            if (QTableWidgetItem *st = m_table->item(n - 1, ColStatus))
                st->setText(QString());
            continue;
        }
        m_link->send(key(n, "STATUS") + QStringLiteral(" GET"), this, [this, n](const EngineReply &r) {
            if (QTableWidgetItem *st = m_table->item(n - 1, ColStatus)) {
                const QString s = r.payload.trimmed();
                st->setText(s);
                st->setForeground(s.startsWith(QLatin1String("OK")) ? QColor(0x7c, 0xc4, 0x7c) : s.startsWith(QLatin1String("ERROR")) ? QColor(0xe0, 0x80, 0x70) : QColor(0x9a, 0x9e, 0xa3));
            }
        });
    }
}

void LiveInputsPage::showEvent(QShowEvent *e)
{
    QWidget::showEvent(e);
    if (m_poll)
        m_poll->start();
}

void LiveInputsPage::hideEvent(QHideEvent *e)
{
    QWidget::hideEvent(e);
    if (m_poll)
        m_poll->stop();
}

void LiveInputsPage::chooseSource(int n, QWidget *anchor)
{
    QLineEdit *edit = sourceEdit(n);
    if (!edit)
        return;
    QMenu menu(this);
    QMenu *dev = menu.addMenu(tr("Local device"));
    if (m_devices.isEmpty())
        dev->addAction(tr("(none found)"))->setEnabled(false);
    for (const auto &[path, name] : std::as_const(m_devices))
        dev->addAction(QStringLiteral("%1 — %2").arg(name, path), this, [edit, p = path] { edit->setText(p); });
    menu.addAction(tr("Stream URL…"), this, [this, edit] {
        bool ok = false;
        const QString url = QInputDialog::getText(this, tr("Stream URL"),
                                                  tr("srt://host:port?mode=caller · rtmp(s)://host/app/key · rtsp://host/path · "
                                                     "https://host/live.m3u8 · udp://group:port"),
                                                  QLineEdit::Normal, edit->text(), &ok);
        if (ok)
            edit->setText(url.trimmed());
    });
    menu.addAction(tr("None"), this, [edit] { edit->clear(); });
    menu.exec(anchor->mapToGlobal(QPoint(0, anchor->height())));
}

void LiveInputsPage::editOptions(int n)
{
    if (!m_link)
        return;
    // The other keys of the channel (LS§2), read now, each changed one SET.
    static const char *const keys[] = {"WIDTH", "HEIGHT", "FPS", "PIXELFORMAT", "INPUTFORMAT", "LATENCY", "LOOP", "DEINTERLACE", "RECONNECT"};
    static const char *const labels[] = {"Capture width (0: default)", "Capture height", "Capture rate (0: default)", "Device pixel format",
                                         "Demuxer (empty: detect)", "Stream buffering ms (-1: default)",
                                         "Loop a file source (true/false)", "Deinterlace (auto/on/off)", "Seconds between reconnects"};
    auto *dlg = new QDialog(this);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    dlg->setWindowTitle(tr("Live%1 options").arg(n));
    help::setHelpId(dlg, help::id::EditorConfigLiveInput);
    auto *form = new QFormLayout(dlg);
    auto edits = std::make_shared<QHash<QString, QLineEdit *>>();
    auto values = std::make_shared<QHash<QString, QString>>();
    static_assert(std::size(keys) == std::size(labels));
    for (size_t i = 0; i < std::size(keys); ++i) {
        auto *e = new QLineEdit(dlg);
        form->addRow(tr(labels[i]), e);
        edits->insert(QLatin1String(keys[i]), e);
        const QString k = QLatin1String(keys[i]);
        m_link->send(key(n, keys[i]) + QStringLiteral(" GET"), dlg, [e, k, values](const EngineReply &r) {
            e->setText(r.payload.trimmed());
            values->insert(k, r.payload.trimmed());
        });
    }
    auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dlg);
    form->addRow(bb);
    connect(bb, &QDialogButtonBox::rejected, dlg, &QDialog::reject);
    connect(bb, &QDialogButtonBox::accepted, dlg, [this, dlg, n, edits, values] {
        for (auto it = edits->cbegin(); it != edits->cend(); ++it) {
            const QString v = (*it)->text().trimmed();
            if (v == values->value(it.key()))
                continue;
            m_link->send(QStringLiteral("CONFIGURATION*OBC_LIVEIN*%1*%2 SET %3").arg(n).arg(it.key(), ReplyParser::quote(v)), this,
                         [this, n](const EngineReply &r) { emit applied(n, r.ok(), r.errorReason); });
        }
        dlg->accept();
    });
    dlg->show();
}

void LiveInputsPage::buildMirror()
{
    // The original Viz Engine's keys (LI§2.8), read only: OBC does not change its configuration.
    auto *lay = new QVBoxLayout(this);
    auto *note = new QLabel(tr("The Renderer's live input configuration, read only. Change it in the Renderer's own configuration."), this);
    note->setWordWrap(true);
    note->setStyleSheet(QStringLiteral("color: #9a9ea3;"));
    lay->addWidget(note);
    auto *form = new QFormLayout;
    m_channel = new QSpinBox(this);
    m_channel->setRange(1, Channels);
    m_channel->setPrefix(tr("Live"));
    form->addRow(tr("Channel"), m_channel);
    // Never the RTP passphrase (LI§2.8).
    static const char *const keys[] = {"TYPE", "VIDEOSYSTEM", "COLORIMETRY", "BPC", "CONTAINSALPHA", "CONNECTOR", "VIDEODELAYDVE", "VIDEODELAYTEXTURE",
                                       "DELAYAFTERINPUTGRAPH", "AUDIOENABLE", "AUDIOCHANNELS", "AUDIODELAYDVE", "AUDIODELAYTEXTURE", "VBIENABLE",
                                       "VBIDELAYDVE", "VBIDELAYTEXTURE", "NDICHANNEL", "SHMKEY", "RTP*URL", "RTP*CONNECTIONMODE"};
    for (const char *k : keys) {
        auto *e = new QLineEdit(this);
        e->setReadOnly(true);
        m_mirror.insert(QLatin1String(k), e);
        form->addRow(QString::fromLatin1(k).toLower().replace(u'*', u' '), e);
    }
    lay->addLayout(form);
    lay->addStretch(1);
    connect(m_channel, &QSpinBox::valueChanged, this, &LiveInputsPage::readMirror);
    readMirror(1);
}

void LiveInputsPage::readMirror(int n)
{
    if (!m_link)
        return;
    for (auto it = m_mirror.cbegin(); it != m_mirror.cend(); ++it) {
        QLineEdit *e = it.value();
        e->clear();
        m_link->send(QStringLiteral("CONFIGURATION*CHANNELS*LIVEIN_%1*%2 GET").arg(n).arg(it.key()), this, [this, e, n](const EngineReply &r) {
            if (m_channel->value() == n)
                e->setText(r.ok() ? r.payload.trimmed() : QString());
        });
    }
}

} // namespace obc
