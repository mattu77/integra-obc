#include "ClipPlayersPage.h"

#include "engine/CommandBackend.h"
#include "engine/ReplyParser.h"

#include <QCheckBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

namespace obc {

namespace {

constexpr int Channels = 32;

// The original's "Video Input: Clip Input" keys (CL§2.8).
const QStringList &mirrorKeys()
{
    static const QStringList k{QStringLiteral("VIDEOSYSTEM"),     QStringLiteral("PLAYER"),         QStringLiteral("PIPELINESIZE"),
                               QStringLiteral("TEXTUREMANAGERSIZE"), QStringLiteral("VIDEODELAYDVE"), QStringLiteral("VIDEODELAYTEXTURE"),
                               QStringLiteral("VBIENABLE"),       QStringLiteral("VBIDELAYDVE"),    QStringLiteral("VBIDELAYTEXTURE"),
                               QStringLiteral("AUDIOENABLE"),     QStringLiteral("AUDIODELAYDVE"),  QStringLiteral("AUDIODELAYTEXTURE"),
                               QStringLiteral("CONTAINSALPHA"),   QStringLiteral("UPSCALELUMA"),    QStringLiteral("SHAPED"),
                               QStringLiteral("REPEATMODE"),      QStringLiteral("REVERSEFIELDS"),  QStringLiteral("LOOPMODE"),
                               QStringLiteral("PENDINGSUPPORT"),  QStringLiteral("MODEONLOADERROR"), QStringLiteral("PROXYSUPPORT"),
                               QStringLiteral("REACTIVATIONDELAY"), QStringLiteral("DELAYAFTERINPUTGRAPH"), QStringLiteral("WATCHFOLDER")};
    return k;
}

} // namespace

ClipPlayersPage::ClipPlayersPage(CommandBackend *link, QWidget *parent) : QWidget(parent), m_link(link)
{
    m_obc = link && link->capabilities().hasToken(QStringLiteral("clip-channels"));
    if (m_obc)
        buildObc();
    else
        buildMirror();
}

void ClipPlayersPage::buildObc()
{
    auto *lay = new QVBoxLayout(this);
    auto *note = new QLabel(tr("Clip players of this renderer. A scene names a clip per Clip channel (Media Assets → Clip) or in stage "
                               "clip keys; <clip_root> in a name is looked up in the clip root directories below, in order. "
                               "Names from other machines (D:/clips/…) are mapped by the aliases. Changes apply at once and are kept "
                               "in the renderer's configuration file."),
                            this);
    note->setWordWrap(true);
    note->setStyleSheet(QStringLiteral("color: #9a9ea3;"));
    lay->addWidget(note);
    auto *form = new QFormLayout;
    m_root = new QLineEdit(this);
    m_root->setObjectName(QStringLiteral("clipRoot"));
    m_root->setPlaceholderText(tr("directories separated by ;"));
    m_aliases = new QLineEdit(this);
    m_aliases->setObjectName(QStringLiteral("clipAliases"));
    m_aliases->setPlaceholderText(QStringLiteral("D:/clips/=/srv/clips;Z:/=/mnt/z"));
    m_channels = new QSpinBox(this);
    m_channels->setRange(0, Channels);
    m_channels->setObjectName(QStringLiteral("clipChannels"));
    m_buffer = new QSpinBox(this);
    m_buffer->setRange(2, 60);
    m_buffer->setSuffix(tr(" frames"));
    m_loadOnSceneLoad = new QCheckBox(tr("A scene load gives its clips to the players"), this);
    form->addRow(tr("Clip root"), m_root);
    form->addRow(tr("Path aliases"), m_aliases);
    form->addRow(tr("Usable channels"), m_channels);
    form->addRow(tr("Decode ahead"), m_buffer);
    form->addRow(QString(), m_loadOnSceneLoad);
    lay->addLayout(form);
    auto *buttons = new QHBoxLayout;
    m_result = new QLabel(this);
    m_result->setObjectName(QStringLiteral("clipApplyResult"));
    m_result->setWordWrap(true);
    buttons->addWidget(m_result, 1);
    auto *applyButton = new QPushButton(tr("Apply"), this);
    applyButton->setObjectName(QStringLiteral("clipApply"));
    buttons->addWidget(applyButton);
    lay->addLayout(buttons);
    // The answer of the renderer to Apply: what was applied, or why not.
    connect(this, &ClipPlayersPage::applied, this, [this](bool ok, const QString &message) {
        m_result->setText(ok ? message : tr("Not applied: %1").arg(message.trimmed()));
        m_result->setStyleSheet(ok ? QStringLiteral("color: #8cd86c;") : QStringLiteral("color: #ff7a7a;"));
    });
    m_table = new QTableWidget(Channels, 2, this);
    m_table->setHorizontalHeaderLabels({tr("Channel"), tr("Player")});
    m_table->verticalHeader()->setVisible(false);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    for (int n = 1; n <= Channels; ++n) {
        m_table->setItem(n - 1, 0, new QTableWidgetItem(QStringLiteral("Clip%1").arg(n)));
        m_table->setItem(n - 1, 1, new QTableWidgetItem);
    }
    lay->addWidget(m_table, 1);
    m_poll = new QTimer(this);
    m_poll->setInterval(1000);
    connect(m_poll, &QTimer::timeout, this, &ClipPlayersPage::pollStatus);
    connect(applyButton, &QPushButton::clicked, this, &ClipPlayersPage::apply);
    reload();
}

void ClipPlayersPage::buildMirror()
{
    // Another renderer (CL§2.8): its keys, read only.
    auto *lay = new QVBoxLayout(this);
    auto *note = new QLabel(tr("The Renderer's own clip channel settings, read only. Change them in the Renderer's own configuration."), this);
    note->setStyleSheet(QStringLiteral("color: #9a9ea3;"));
    lay->addWidget(note);
    auto *form = new QFormLayout;
    m_channel = new QSpinBox(this);
    m_channel->setRange(1, Channels);
    form->addRow(tr("Clip channel"), m_channel);
    auto *dir = new QLineEdit(this);
    dir->setReadOnly(true);
    m_mirror.insert(QStringLiteral("CLIP_DATA_DIRECTORY"), dir);
    form->addRow(tr("Clip root"), dir);
    for (const QString &k : mirrorKeys()) {
        auto *e = new QLineEdit(this);
        e->setReadOnly(true);
        e->setObjectName(k);
        m_mirror.insert(k, e);
        form->addRow(k.left(1) + k.mid(1).toLower(), e);
    }
    lay->addLayout(form);
    lay->addStretch(1);
    connect(m_channel, &QSpinBox::valueChanged, this, &ClipPlayersPage::readMirror);
    if (m_link)
        m_link->send(QStringLiteral("CONFIGURATION*VIDEO*CLIP_DATA_DIRECTORY GET"), this, [dir](const EngineReply &r) { dir->setText(r.ok() ? r.payload : QString()); });
    readMirror(1);
}

void ClipPlayersPage::readMirror(int channel)
{
    if (!m_link)
        return;
    for (const QString &k : mirrorKeys()) {
        QLineEdit *e = m_mirror.value(k);
        m_link->send(QStringLiteral("CONFIGURATION*CHANNELS*CLIPIN_%1*%2 GET").arg(channel).arg(k), this, [this, e, channel](const EngineReply &r) {
            if (m_channel && m_channel->value() == channel)
                e->setText(r.ok() ? r.payload : r.errorReason);
        });
    }
}

void ClipPlayersPage::reload()
{
    if (!m_link || !m_obc)
        return;
    auto get = [this](const QString &key, std::function<void(const QString &)> done) {
        m_link->send(QStringLiteral("CONFIGURATION*OBC_CLIPIN*%1 GET").arg(key), this, [this, key, done](const EngineReply &r) {
            if (!r.ok())
                return;
            m_applied.insert(key, r.payload);
            done(r.payload);
        });
    };
    get(QStringLiteral("ROOT"), [this](const QString &v) { m_root->setText(v); });
    get(QStringLiteral("ALIASES"), [this](const QString &v) { m_aliases->setText(v); });
    get(QStringLiteral("CHANNELS"), [this](const QString &v) { m_channels->setValue(v.toInt()); });
    get(QStringLiteral("BUFFER"), [this](const QString &v) { m_buffer->setValue(v.toInt()); });
    get(QStringLiteral("LOAD_ON_SCENE_LOAD"), [this](const QString &v) { m_loadOnSceneLoad->setChecked(v == QLatin1String("1")); });
    pollStatus();
}

void ClipPlayersPage::apply()
{
    if (!m_link || !m_obc)
        return;
    const QList<QPair<QString, QString>> values{{QStringLiteral("ROOT"), m_root->text().trimmed()},
                                                {QStringLiteral("ALIASES"), m_aliases->text().trimmed()},
                                                {QStringLiteral("CHANNELS"), QString::number(m_channels->value())},
                                                {QStringLiteral("BUFFER"), QString::number(m_buffer->value())},
                                                {QStringLiteral("LOAD_ON_SCENE_LOAD"), m_loadOnSceneLoad->isChecked() ? QStringLiteral("1") : QStringLiteral("0")}};
    auto remaining = std::make_shared<int>(0);
    auto failed = std::make_shared<QString>();
    for (const auto &[k, v] : values)
        if (m_applied.value(k) != v)
            ++*remaining;
    if (*remaining == 0) {
        emit applied(true, tr("Nothing changed"));
        return;
    }
    for (const auto &[k, v] : values) {
        if (m_applied.value(k) == v)
            continue;
        m_link->send(QStringLiteral("CONFIGURATION*OBC_CLIPIN*%1 SET %2").arg(k, ReplyParser::quote(v)), this, [this, remaining, failed, k](const EngineReply &r) {
            if (!r.ok())
                *failed += k + QStringLiteral(": ") + r.errorReason + u' ';
            if (--*remaining == 0) {
                emit applied(failed->isEmpty(), failed->isEmpty() ? tr("Applied") : *failed);
                reload();
            }
        });
    }
}

void ClipPlayersPage::pollStatus()
{
    if (!m_link || !m_obc || !m_table)
        return;
    for (int n = 1; n <= Channels; ++n)
        m_link->send(QStringLiteral("CONFIGURATION*OBC_CLIPIN*%1*STATUS GET").arg(n), this, [this, n](const EngineReply &r) {
            if (QTableWidgetItem *it = m_table->item(n - 1, 1))
                it->setText(r.ok() ? r.payload : r.errorReason);
        });
}

void ClipPlayersPage::showEvent(QShowEvent *e)
{
    QWidget::showEvent(e);
    if (m_poll)
        m_poll->start();
}

void ClipPlayersPage::hideEvent(QHideEvent *e)
{
    QWidget::hideEvent(e);
    if (m_poll)
        m_poll->stop();
}

} // namespace obc
