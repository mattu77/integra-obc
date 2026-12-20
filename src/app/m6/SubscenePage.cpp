#include "SubscenePage.h"

#include "Theme.h"
#include "help/HelpIds.h"
#include "help/HelpMenu.h"
#include "assets/ServerTreeModel.h"
#include "engine/CommandBackend.h"
#include "model/SceneSession.h"

#include <QCheckBox>
#include <QDragEnterEvent>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QVBoxLayout>

namespace obc {

SubscenePage::SubscenePage(CommandBackend *link, SceneSession *session, QWidget *parent)
    : QWidget(parent)
    , m_link(link)
    , m_sub(new SubsceneSession(link, session, this))
{
    help::setHelpId(this, help::id::EditorPropsSubscene);
    setAcceptDrops(true);
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(8, 8, 8, 8);
    m_title = new QLabel(tr("Subscene"), this);
    m_title->setObjectName(QStringLiteral("pluginTitle"));
    lay->addWidget(m_title);
    m_drop = new QLabel(this);
    m_drop->setFixedSize(160, 90);
    m_drop->setAlignment(Qt::AlignCenter);
    m_drop->setWordWrap(true);
    m_drop->setContextMenuPolicy(Qt::CustomContextMenu);
    lay->addWidget(m_drop, 0, Qt::AlignHCenter);
    auto *gl = new QHBoxLayout;
    m_group = new QPushButton(tr("Group"), this);
    m_ungroup = new QPushButton(tr("Ungroup"), this);
    gl->addWidget(m_group);
    gl->addWidget(m_ungroup);
    lay->addLayout(gl);
    m_save = new QPushButton(tr("Save to Database"), this);
    lay->addWidget(m_save);
    m_unlock = new QCheckBox(tr("Unlock containers before saving"), this);
    m_unlock->setChecked(true);
    m_unlock->setToolTip(tr("An ungroup locks every subscene container; the saved scene would keep the locks."));
    lay->addWidget(m_unlock);
    m_reestablish = new QPushButton(tr("Re-establish"), this);
    lay->addWidget(m_reestablish);
    auto *form = new QFormLayout;
    m_requested = new QLineEdit(this);
    m_requested->setToolTip(tr("Set it before assigning a scene."));
    m_active = new QLabel(this);
    form->addRow(tr("Requested Format"), m_requested);
    form->addRow(tr("Active Format"), m_active);
    lay->addLayout(form);
    lay->addWidget(new QLabel(tr("Subscene containers (read-only; ungroup to edit):"), this));
    m_rows = new QListWidget(this);
    lay->addWidget(m_rows, 1);

    connect(m_sub, &SubsceneSession::changed, this, &SubscenePage::update);
    connect(m_group, &QPushButton::clicked, this, [this] { m_sub->group(); });
    connect(m_ungroup, &QPushButton::clicked, this, [this] { m_sub->ungroup(); });
    connect(m_requested, &QLineEdit::editingFinished, this, [this] {
        if (m_requested->text() != m_sub->state().requestedFormat)
            m_sub->setRequestedFormat(m_requested->text());
    });
    connect(m_save, &QPushButton::clicked, this, [this] {
        const auto &st = m_sub->state();
        if (QMessageBox::question(this, tr("Save to Database"),
                                  tr("Overwrite scene %1 in the asset server with the edited subscene?").arg(st.name))
            != QMessageBox::Yes)
            return;
        saveToDatabase(m_unlock->isChecked());
    });
    connect(m_reestablish, &QPushButton::clicked, this, [this] {
        if (QMessageBox::question(this, tr("Re-establish"),
                                  tr("Discard the changes to this subscene and reload it from the asset server?"))
            != QMessageBox::Yes)
            return;
        m_sub->reEstablish([this](bool ok, const QString &t) { emit statusMessage(ok ? t : tr("Re-establish failed: %1").arg(t)); });
    });
    connect(m_drop, &QLabel::customContextMenuRequested, this, [this](const QPoint &pos) {
        const auto &st = m_sub->state();
        QMenu menu(this);
        menu.addAction(tr("Clear"), this, [this] { m_sub->remove(); })->setEnabled(st.valid);
        menu.addAction(tr("Show in Asset View"), this, [this, st] { emit showInAssetViewRequested(st.uuid); })
            ->setEnabled(!st.uuid.isEmpty());
        menu.addAction(tr("Open Scene"), this, [this, st] {
            QMessageBox::information(this, tr("Open Scene"),
                                     tr("The scene opens for editing as a normal scene. The subscene will need Re-establish afterwards."));
            emit openSceneRequested(st.uuid);
        })->setEnabled(!st.uuid.isEmpty());
        menu.exec(m_drop->mapToGlobal(pos));
    });
    update();
}

void SubscenePage::setHost(int host, const QString &hostName)
{
    m_hostName = hostName;
    m_sub->setHost(host);
}

void SubscenePage::saveToDatabase(bool unlockFirst, std::function<void(bool, const QString &)> done)
{
    const QString uuid = m_sub->state().uuid;
    m_sub->saveToDatabase(unlockFirst && m_sub->state().valid, [this, uuid, done](bool ok, const QString &t) {
        emit statusMessage(ok ? t : tr("Save to Database failed: %1").arg(t));
        if (ok)
            emit savedToDatabase(uuid);
        if (done)
            done(ok, t);
    });
}

void SubscenePage::update()
{
    const auto &st = m_sub->state();
    m_title->setText(m_hostName.isEmpty() ? tr("Subscene") : tr("Subscene of %1").arg(m_hostName));
    m_drop->setText(st.assigned ? st.name : tr("Drop a scene here"));
    m_drop->setToolTip(st.assigned ? QStringLiteral("%1 %2").arg(st.name, st.uuid) : QString());
    m_drop->setStyleSheet(st.assigned ? QStringLiteral("border: 1px solid #4a7fd0; background: #24282d;")
                                      : QStringLiteral("border: 1px dashed #6a6e73; color: #9a9ea3;"));
    m_group->setEnabled(st.assigned && !st.grouped);
    m_ungroup->setEnabled(st.assigned && st.grouped);
    m_save->setEnabled(st.assigned);
    m_unlock->setEnabled(st.assigned);
    m_reestablish->setEnabled(st.assigned);
    m_requested->setText(st.requestedFormat);
    m_active->setText(st.activeFormat.isEmpty() ? tr("—") : st.activeFormat);
    m_rows->clear();
    for (const SceneTreeRow &r : st.rows) {
        auto *it = new QListWidgetItem(QStringLiteral("%1%2%3").arg(QString(2 * (r.depth() - 1), u' '), r.name,
                                                                    r.locked ? tr("  (locked)") : QString()),
                                       m_rows);
        QFont f = it->font();
        f.setItalic(true);
        it->setFont(f);
        it->setForeground(theme::kTextDim);
        it->setFlags(Qt::ItemIsEnabled); // never editable / selectable for editing
        it->setToolTip(tr("Part of subscene %1. Ungroup to edit.").arg(st.name));
    }
}

void SubscenePage::dragEnterEvent(QDragEnterEvent *e)
{
    if (e->mimeData()->hasFormat(QString::fromLatin1(kAssetMimeType)) && m_sub->host()) {
        for (const DraggedAsset &d : decodeDraggedAssets(e->mimeData()->data(QString::fromLatin1(kAssetMimeType))))
            if (d.type == gh::ObjectType::Scene) {
                e->acceptProposedAction();
                return;
            }
    }
    e->ignore();
}

void SubscenePage::dropEvent(QDropEvent *e)
{
    for (const DraggedAsset &d : decodeDraggedAssets(e->mimeData()->data(QString::fromLatin1(kAssetMimeType))))
        if (d.type == gh::ObjectType::Scene) {
            m_sub->assign(d.id.toEngineString());
            e->acceptProposedAction();
            return;
        }
}

} // namespace obc
