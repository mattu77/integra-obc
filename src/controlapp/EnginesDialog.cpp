#include "EnginesDialog.h"
#include "help/HelpMenu.h"

#include "Theme.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>

namespace obc::control {

namespace {
enum EngineCol { ColName, ColHost, ColPort, ColEnabled };

QToolButton *tool(const QString &icon, const QString &tip)
{
    auto *b = new QToolButton;
    b->setIcon(theme::icon(icon));
    b->setToolTip(tip);
    b->setAutoRaise(true);
    return b;
}
} // namespace

EnginesDialog::EnginesDialog(const EngineSetup &setup, QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(QStringLiteral("Renderers & Channels"));
    help::setHelpId(this, help::id::ControlRenderers);
    resize(720, 520);
    auto *v = new QVBoxLayout(this);

    // Engines.
    auto *eb = new QGroupBox(QStringLiteral("Renderers (command port, 6100 by default)"));
    auto *ev = new QVBoxLayout(eb);
    m_engines = new QTableWidget(0, 4);
    m_engines->setHorizontalHeaderLabels({QStringLiteral("Name"), QStringLiteral("Host"), QStringLiteral("Port"), QStringLiteral("Enabled")});
    m_engines->horizontalHeader()->setSectionResizeMode(ColName, QHeaderView::Stretch);
    m_engines->horizontalHeader()->setSectionResizeMode(ColHost, QHeaderView::Stretch);
    m_engines->verticalHeader()->hide();
    m_engines->setSelectionBehavior(QAbstractItemView::SelectRows);
    ev->addWidget(m_engines);
    auto *ebar = new QHBoxLayout;
    auto *addE = tool(QStringLiteral("plus"), QStringLiteral("Add a renderer"));
    auto *delE = tool(QStringLiteral("trash"), QStringLiteral("Remove the renderer"));
    ebar->addWidget(addE);
    ebar->addWidget(delE);
    ebar->addStretch();
    ev->addLayout(ebar);
    v->addWidget(eb, 1);

    // Channels.
    auto *cb = new QGroupBox(QStringLiteral("Channels (every renderer of a channel receives its commands)"));
    auto *ch = new QHBoxLayout(cb);
    auto *left = new QVBoxLayout;
    m_channels = new QTableWidget(0, 2);
    m_channels->setHorizontalHeaderLabels({QStringLiteral("Name"), QStringLiteral("Role")});
    m_channels->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_channels->verticalHeader()->hide();
    m_channels->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_channels->setSelectionMode(QAbstractItemView::SingleSelection);
    left->addWidget(m_channels);
    auto *cbar = new QHBoxLayout;
    auto *addC = tool(QStringLiteral("plus"), QStringLiteral("Add a channel"));
    auto *delC = tool(QStringLiteral("trash"), QStringLiteral("Remove the channel"));
    cbar->addWidget(addC);
    cbar->addWidget(delC);
    cbar->addStretch();
    left->addLayout(cbar);
    ch->addLayout(left, 2);
    auto *right = new QVBoxLayout;
    right->addWidget(new QLabel(QStringLiteral("Renderers of the channel")));
    m_members = new QListWidget;
    right->addWidget(m_members);
    ch->addLayout(right, 1);
    v->addWidget(cb, 1);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    v->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] {
        const EngineSetup s = this->setup();
        int programs = 0;
        for (const ChannelDef &c : s.channels)
            programs += c.role == ChannelRole::Program;
        if (programs == 0 && !s.channels.isEmpty()) {
            QMessageBox::warning(this, windowTitle(), QStringLiteral("One channel needs the Program role."));
            return;
        }
        accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    for (const EngineDef &e : setup.engines)
        addEngineRow(e);
    for (const ChannelDef &c : setup.channels)
        addChannelRow(c);

    connect(addE, &QToolButton::clicked, this, [this] {
        EngineDef e;
        e.id = EngineSetup::newEngineId();
        e.name = QStringLiteral("Renderer %1").arg(m_engines->rowCount() + 1);
        addEngineRow(e);
        refreshEngineChoices();
    });
    connect(delE, &QToolButton::clicked, this, [this] {
        const int r = m_engines->currentRow();
        if (r < 0)
            return;
        const QString id = m_engines->item(r, ColName)->data(Qt::UserRole).toString();
        m_engines->removeRow(r);
        for (QStringList &ids : m_channelEngines)
            ids.removeAll(id);
        refreshEngineChoices();
    });
    connect(m_engines, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *it) {
        if (it->column() == ColName)
            refreshEngineChoices();
    });
    connect(addC, &QToolButton::clicked, this, [this] {
        addChannelRow(ChannelDef{QStringLiteral("Channel %1").arg(m_channels->rowCount() + 1), ChannelRole::None, {}});
        m_channels->selectRow(m_channels->rowCount() - 1);
    });
    connect(delC, &QToolButton::clicked, this, [this] {
        const int r = m_channels->currentRow();
        if (r < 0)
            return;
        m_shownChannel = -1;
        m_channels->removeRow(r);
        m_channelEngines.removeAt(r);
        showChannelEngines();
    });
    connect(m_channels, &QTableWidget::currentCellChanged, this, [this] { showChannelEngines(); });
    connect(m_members, &QListWidget::itemChanged, this, [this] { storeChannelEngines(); });
    if (m_channels->rowCount() > 0)
        m_channels->selectRow(0);
    showChannelEngines();
}

void EnginesDialog::addEngineRow(const EngineDef &e)
{
    const int r = m_engines->rowCount();
    m_engines->blockSignals(true);
    m_engines->insertRow(r);
    auto *name = new QTableWidgetItem(e.name);
    name->setData(Qt::UserRole, e.id);
    m_engines->setItem(r, ColName, name);
    m_engines->setItem(r, ColHost, new QTableWidgetItem(e.host));
    auto *port = new QSpinBox;
    port->setRange(1, 65535);
    port->setValue(e.port);
    m_engines->setCellWidget(r, ColPort, port);
    auto *enabled = new QTableWidgetItem;
    enabled->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable | Qt::ItemIsSelectable);
    enabled->setCheckState(e.enabled ? Qt::Checked : Qt::Unchecked);
    m_engines->setItem(r, ColEnabled, enabled);
    m_engines->blockSignals(false);
}

void EnginesDialog::addChannelRow(const ChannelDef &c)
{
    const int r = m_channels->rowCount();
    m_channels->insertRow(r);
    m_channels->setItem(r, 0, new QTableWidgetItem(c.name));
    auto *role = new QComboBox;
    role->addItem(QStringLiteral("—"), roleWord(ChannelRole::None));
    role->addItem(QStringLiteral("Program"), roleWord(ChannelRole::Program));
    role->addItem(QStringLiteral("Preview"), roleWord(ChannelRole::Preview));
    role->setCurrentIndex(role->findData(roleWord(c.role)));
    // One Program and one Preview: choosing a role takes it from the other channel.
    connect(role, &QComboBox::activated, this, [this, role] {
        const QString word = role->currentData().toString();
        if (word.isEmpty())
            return;
        for (int i = 0; i < m_channels->rowCount(); ++i) {
            auto *other = qobject_cast<QComboBox *>(m_channels->cellWidget(i, 1));
            if (other && other != role && other->currentData().toString() == word)
                other->setCurrentIndex(0);
        }
    });
    m_channels->setCellWidget(r, 1, role);
    m_channelEngines.append(c.engines);
}

void EnginesDialog::refreshEngineChoices()
{
    showChannelEngines();
}

void EnginesDialog::showChannelEngines()
{
    m_shownChannel = m_channels->currentRow();
    m_members->blockSignals(true);
    m_members->clear();
    if (m_shownChannel >= 0 && m_shownChannel < m_channelEngines.size()) {
        const QStringList &ids = m_channelEngines.at(m_shownChannel);
        for (int r = 0; r < m_engines->rowCount(); ++r) {
            const QTableWidgetItem *name = m_engines->item(r, ColName);
            auto *it = new QListWidgetItem(name->text(), m_members);
            it->setData(Qt::UserRole, name->data(Qt::UserRole));
            it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
            it->setCheckState(ids.contains(name->data(Qt::UserRole).toString()) ? Qt::Checked : Qt::Unchecked);
        }
    }
    m_members->setEnabled(m_shownChannel >= 0);
    m_members->blockSignals(false);
}

void EnginesDialog::storeChannelEngines()
{
    if (m_shownChannel < 0 || m_shownChannel >= m_channelEngines.size())
        return;
    QStringList ids;
    for (int i = 0; i < m_members->count(); ++i)
        if (m_members->item(i)->checkState() == Qt::Checked)
            ids << m_members->item(i)->data(Qt::UserRole).toString();
    m_channelEngines[m_shownChannel] = ids;
}

EngineSetup EnginesDialog::setup() const
{
    EngineSetup s;
    for (int r = 0; r < m_engines->rowCount(); ++r) {
        EngineDef e;
        e.id = m_engines->item(r, ColName)->data(Qt::UserRole).toString();
        e.name = m_engines->item(r, ColName)->text().trimmed();
        e.host = m_engines->item(r, ColHost)->text().trimmed();
        e.port = quint16(qobject_cast<QSpinBox *>(m_engines->cellWidget(r, ColPort))->value());
        e.enabled = m_engines->item(r, ColEnabled)->checkState() == Qt::Checked;
        s.engines << e;
    }
    for (int r = 0; r < m_channels->rowCount(); ++r) {
        ChannelDef c;
        c.name = m_channels->item(r, 0)->text().trimmed();
        c.role = roleFromWord(qobject_cast<QComboBox *>(m_channels->cellWidget(r, 1))->currentData().toString());
        c.engines = m_channelEngines.value(r);
        s.channels << c;
    }
    s.normalise();
    return s;
}

} // namespace obc::control
