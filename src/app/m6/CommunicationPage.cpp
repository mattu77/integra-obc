#include "CommunicationPage.h"

#include "engine/CommandBackend.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QRadioButton>
#include <QRegularExpressionValidator>
#include <QSpinBox>
#include <QTabWidget>
#include <QVBoxLayout>

namespace obc {

namespace {

QString getCmd(const QString &key)
{
    return QStringLiteral("CONFIGURATION*COMMUNICATION*%1 GET").arg(key);
}

QString setCmd(const QString &key, const QString &value)
{
    return QStringLiteral("CONFIGURATION*COMMUNICATION*%1 SET %2").arg(key, value);
}

bool isNone(const QString &v)
{
    const QString t = v.trimmed();
    return t.isEmpty() || t.compare(QLatin1String("NONE"), Qt::CaseInsensitive) == 0;
}

} // namespace

CommunicationPage::CommunicationPage(CommandBackend *link, QWidget *parent) : QWidget(parent), m_link(link)
{
    m_editable = link && link->capabilities().hasToken(QStringLiteral("config=communication"));
    auto *lay = new QVBoxLayout(this);
    auto *note = new QLabel(m_editable ? tr("Changes are saved in the renderer's configuration and apply at once.")
                                       : tr("Read from the renderer (read only)."),
                            this);
    note->setWordWrap(true);
    lay->addWidget(note);
    m_tabs = new QTabWidget(this);
    lay->addWidget(m_tabs, 1);

    auto *global = new QWidget(m_tabs);
    new QFormLayout(global);
    addRow(global, QStringLiteral("SERVICE"), Row::Port, tr("General Communication Port"), tr("The command port of the renderer (6100 by default)."));
    addRow(global, QStringLiteral("ENABLE_UDP_MULTICAST"), Row::Udp, tr("Additional Communication"),
           tr("Also accept commands over UDP, or over UDP and multicast, on the port below."));
    addRow(global, QStringLiteral("UDP_MULTICAST_PORT"), Row::Port, tr("Udp and Multicast Port"), tr("The UDP / multicast command port."));
    addRow(global, QStringLiteral("MULTICAST_IP"), Row::Address, tr("Multicast IP Address"), tr("The multicast group commands arrive on."));
    addRow(global, QStringLiteral("MUX_TCP_ISOLATED_PORT"), Row::NoneablePort, tr("MUX Isolated Port"), tr("Sessions with their own scenes."), 65535, 50007);
    addRow(global, QStringLiteral("MUX_TCP_SHARED_PORT"), Row::NoneablePort, tr("MUX Shared Port"), tr("Sessions sharing scenes."), 65535, 50008);
    addRow(global, QStringLiteral("MUX_TCP_FIXED_PORT"), Row::NoneablePort, tr("MUX Fixed Port"), tr("Shared sessions with fixed names."), 65535, 50009);
    addRow(global, QStringLiteral("PREVIEW_TCP_PORT"), Row::NoneablePort, tr("Still Preview Port"), tr("Still previews of scenes."), 65535, 50010);
    QWidget *gfx = addRow(global, QStringLiteral("GFX_CHANNEL_TCP_PORT"), Row::NoneablePort, tr("GFX Port"),
                          tr("The command port of GFX channel 1; GFX 2 uses this port + 1, GFX 3 + 2 and so on (for example 60000, 60001, "
                             "60002). A control application connected there drives that GFX channel of the main scene."),
                          65504, 60000);
    m_rows[QStringLiteral("GFX_CHANNEL_TCP_PORT")].on->setText(tr("GFX ports"));
    m_gfxHint = new QLabel(global);
    m_gfxHint->setObjectName(QStringLiteral("gfxPortHint"));
    m_gfxHint->setStyleSheet(QStringLiteral("color: #9a9ea3;"));
    if (auto *f = qobject_cast<QFormLayout *>(global->layout())) {
        int row = -1;
        QFormLayout::ItemRole role;
        f->getWidgetPosition(gfx, &row, &role);
        f->insertRow(row + 1, QString(), m_gfxHint);
    }
    m_tabs->addTab(global, tr("Global"));

    auto *shm = new QWidget(m_tabs);
    new QFormLayout(shm);
    addRow(shm, QStringLiteral("SMM_MULTICAST_ADDRESS"), Row::Address, tr("Multicast IP Address"), tr("The shared-memory multicast group."));
    addRow(shm, QStringLiteral("SMM_MULTICAST_SERVICE"), Row::NoneablePort, tr("Multicast Port"), tr("Shared-memory values over multicast."), 65535, 0);
    addRow(shm, QStringLiteral("SMM_UDP_SERVICE"), Row::NoneablePort, tr("UDP Port"), tr("Shared-memory values over UDP."), 65535, 0);
    addRow(shm, QStringLiteral("SMM_TCP_SERVICE"), Row::NoneablePort, tr("TCP Port"), tr("Shared-memory values over TCP."), 65535, 0);
    addRow(shm, QStringLiteral("SMM_LOG_MODE"), Row::Debug, tr("Debug"), tr("Log the shared-memory traffic."));
    m_tabs->addTab(shm, tr("Shared Memory"));
    reload();
}

QWidget *CommunicationPage::addRow(QWidget *page, const QString &key, Row::Kind kind, const QString &label, const QString &tooltip, int max,
                                   int fallback)
{
    Row r;
    r.key = key;
    r.kind = kind;
    r.lastPort = fallback;
    auto *box = new QWidget(page);
    box->setObjectName(QStringLiteral("comm_") + key);
    auto *v = new QVBoxLayout(box);
    v->setContentsMargins(0, 0, 0, 0);
    auto *h = new QHBoxLayout;
    v->addLayout(h);
    auto commitLater = [this, key] {
        if (!m_loading)
            commit(key);
    };
    switch (kind) {
    case Row::Port:
    case Row::NoneablePort:
        if (kind == Row::NoneablePort) {
            r.on = new QCheckBox(tr("On"), box);
            r.on->setToolTip(tooltip);
            h->addWidget(r.on);
            connect(r.on, &QCheckBox::toggled, this, [this, key](bool on) {
                Row &row = m_rows[key];
                row.spin->setEnabled(on && m_editable);
                if (!m_loading)
                    commit(key);
            });
        }
        r.spin = new QSpinBox(box);
        r.spin->setRange(1, max);
        r.spin->setKeyboardTracking(false);
        r.spin->setToolTip(tooltip);
        h->addWidget(r.spin, 1);
        connect(r.spin, &QSpinBox::editingFinished, this, commitLater);
        break;
    case Row::Address: {
        r.edit = new QLineEdit(box);
        r.edit->setToolTip(tooltip);
        static const QRegularExpression ip(QStringLiteral("^(\\d{1,3}\\.){3}\\d{1,3}$"));
        r.edit->setValidator(new QRegularExpressionValidator(ip, r.edit));
        h->addWidget(r.edit, 1);
        connect(r.edit, &QLineEdit::editingFinished, this, commitLater);
        break;
    }
    case Row::Udp: {
        r.group = new QButtonGroup(box);
        const QPair<int, QString> modes[] = {{0, tr("None")}, {1, tr("UDP")}, {3, tr("Udp and Multicast")}};
        for (const auto &[id, text] : modes) {
            auto *b = new QRadioButton(text, box);
            b->setToolTip(tooltip);
            r.group->addButton(b, id);
            h->addWidget(b);
        }
        h->addStretch(1);
        connect(r.group, &QButtonGroup::idClicked, this, commitLater);
        break;
    }
    case Row::Debug:
        r.combo = new QComboBox(box);
        r.combo->addItem(tr("Off"), 0);
        r.combo->addItem(tr("On"), 1);
        r.combo->addItem(tr("Verbose"), 2);
        r.combo->setToolTip(tooltip);
        h->addWidget(r.combo, 1);
        connect(r.combo, &QComboBox::activated, this, commitLater);
        break;
    }
    r.message = new QLabel(box);
    r.message->setStyleSheet(QStringLiteral("color: #e06c6c;"));
    r.message->setWordWrap(true);
    r.message->hide();
    v->addWidget(r.message);
    for (QWidget *w : box->findChildren<QWidget *>())
        if (w != r.message)
            w->setEnabled(m_editable);
    if (auto *f = qobject_cast<QFormLayout *>(page->layout()))
        f->addRow(label, box);
    m_rows.insert(key, r);
    m_order << key;
    return box;
}

QStringList CommunicationPage::keys() const
{
    return m_order;
}

QSpinBox *CommunicationPage::spin(const QString &key) const
{
    return m_rows.value(key).spin;
}

QCheckBox *CommunicationPage::onBox(const QString &key) const
{
    return m_rows.value(key).on;
}

QLineEdit *CommunicationPage::edit(const QString &key) const
{
    return m_rows.value(key).edit;
}

QLabel *CommunicationPage::message(const QString &key) const
{
    return m_rows.value(key).message;
}

void CommunicationPage::show(Row &r, const QString &value)
{
    m_loading = true;
    switch (r.kind) {
    case Row::Port:
        r.spin->setValue(value.trimmed().toInt());
        break;
    case Row::NoneablePort: {
        const bool on = !isNone(value);
        if (on)
            r.lastPort = value.trimmed().toInt();
        r.on->setChecked(on);
        if (r.lastPort > 0)
            r.spin->setValue(r.lastPort);
        r.spin->setEnabled(on && m_editable);
        break;
    }
    case Row::Address:
        r.edit->setText(value.trimmed());
        break;
    case Row::Udp: {
        const int m = value.trimmed().toInt();
        if (QAbstractButton *b = r.group->button(m == 2 ? 3 : m))
            b->setChecked(true);
        break;
    }
    case Row::Debug:
        r.combo->setCurrentIndex(std::clamp(value.trimmed().toInt(), 0, 2));
        break;
    }
    m_loading = false;
    if (r.key == QLatin1String("GFX_CHANNEL_TCP_PORT"))
        updateGfxHint();
}

QString CommunicationPage::valueOf(const Row &r) const
{
    switch (r.kind) {
    case Row::Port: return QString::number(r.spin->value());
    case Row::NoneablePort: return r.on->isChecked() ? QString::number(r.spin->value()) : QStringLiteral("NONE");
    case Row::Address: return r.edit->text().trimmed();
    case Row::Udp: return QString::number(std::max(0, r.group->checkedId()));
    case Row::Debug: return QString::number(r.combo->currentData().toInt());
    }
    return {};
}

void CommunicationPage::updateGfxHint()
{
    const Row &r = m_rows[QStringLiteral("GFX_CHANNEL_TCP_PORT")];
    const int p = r.spin->value();
    m_gfxHint->setText(r.on->isChecked() ? tr("GFX1 … GFX32: %1 … %2").arg(p).arg(p + 31) : tr("off"));
}

void CommunicationPage::reload()
{
    if (!m_link)
        return;
    for (const QString &key : std::as_const(m_order))
        m_link->send(getCmd(key), this, [this, key](const EngineReply &r) {
            Row &row = m_rows[key];
            if (r.ok())
                show(row, r.payload);
        });
}

void CommunicationPage::commit(const QString &key)
{
    if (!m_link || !m_editable || !m_rows.contains(key))
        return;
    Row &row = m_rows[key];
    const QString value = valueOf(row);
    if (key == QLatin1String("GFX_CHANNEL_TCP_PORT"))
        updateGfxHint();
    m_link->send(setCmd(key, value), this, [this, key](const EngineReply &w) {
        Row &r = m_rows[key];
        r.message->setVisible(!w.ok());
        r.message->setText(w.ok() ? QString() : w.errorReason);
        // The GET after the SET shows what the renderer has (E§9.3); a refusal restores it.
        m_link->send(getCmd(key), this, [this, key, ok = w.ok()](const EngineReply &g) {
            if (g.ok())
                show(m_rows[key], g.payload);
            emit committed(key, ok);
        });
    });
}

} // namespace obc
