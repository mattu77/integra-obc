#include "HistoryDock.h"

#include "Theme.h"
#include "model/SceneSession.h"

#include <QApplication>
#include <QClipboard>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QTimer>
#include <QVBoxLayout>

namespace obc {

HistoryDock::HistoryDock(SceneSession *session, QWidget *parent)
    : QWidget(parent)
    , m_session(session)
{
    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(0);
    m_header = new QLabel(tr("History"), this);
    m_header->setContentsMargins(6, 3, 6, 3);
    m_header->setStyleSheet(QStringLiteral("color: #9a9ea3;"));
    l->addWidget(m_header);
    m_list = new QListWidget(this);
    m_list->setObjectName(QStringLiteral("historyList"));
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->setContextMenuPolicy(Qt::CustomContextMenu);
    l->addWidget(m_list, 1);

    connect(session, &SceneSession::undoStateChanged, this, [this](const UndoStackState &s) {
        m_waiting = false;
        rebuild(s);
    });
    // Click (and double-click) = jump (ui §1.2); ignored while a jump is outstanding.
    connect(m_list, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) { jumpTo(m_list->row(it)); });
    connect(m_list, &QListWidget::itemActivated, this, [this](QListWidgetItem *it) { jumpTo(m_list->row(it)); });
    // Up/Down move the highlight and jump, coalesced at 10 Hz.
    m_keyJump = new QTimer(this);
    m_keyJump->setSingleShot(true);
    m_keyJump->setInterval(100);
    connect(m_keyJump, &QTimer::timeout, this, [this] {
        if (m_pendingRow >= 0)
            jumpTo(m_pendingRow);
        m_pendingRow = -1;
    });
    connect(m_list, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row < 0 || row == m_session->undoState().position || !m_list->hasFocus() || QApplication::mouseButtons() != Qt::NoButton)
            return;
        m_pendingRow = row;
        m_keyJump->start();
    });
    connect(m_list, &QListWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        QMenu menu(this);
        QListWidgetItem *it = m_list->itemAt(pos);
        menu.addAction(tr("Copy Label"), this, [it] {
            if (it)
                QGuiApplication::clipboard()->setText(it->text());
        })->setEnabled(it != nullptr);
        menu.addAction(tr("Clear History…"), this, [this] {
            if (QMessageBox::question(this, tr("Clear History"),
                                      tr("Clear the undo history of this scene? The steps cannot be undone afterwards."))
                == QMessageBox::Yes)
                emit clearHistoryRequested();
        })->setEnabled(m_list->count() > 1);
        menu.exec(m_list->viewport()->mapToGlobal(pos));
    });
    // Another client's REMEMBER bracket is invisible: poll while visible and active (E§1.5).
    m_poll = new QTimer(this);
    m_poll->setInterval(1000);
    connect(m_poll, &QTimer::timeout, this, [this] {
        if (QGuiApplication::applicationState() == Qt::ApplicationActive && !m_session->busy() && !m_session->scene().isEmpty())
            m_session->refreshUndoStack();
    });
    rebuild(session->undoState());
}

void HistoryDock::setSharedHistory(bool shared)
{
    m_header->setText(shared ? tr("History — shared undo history (another GUI is connected)") : tr("History"));
}

int HistoryDock::rowCount() const
{
    return m_list->count();
}

int HistoryDock::currentRow() const
{
    return m_session->undoState().position;
}

void HistoryDock::jumpTo(int row)
{
    if (m_waiting || row < 0 || row >= m_list->count() || row == m_session->undoState().position)
        return;
    m_waiting = true;
    m_session->gotoStep(row);
    // The STACK GET after the jump re-enables clicks; a jump that changed
    // nothing still answers, so do not wait forever.
    QTimer::singleShot(3000, this, [this] { m_waiting = false; });
}

void HistoryDock::rebuild(const UndoStackState &s)
{
    const QSignalBlocker block(m_list);
    m_list->clear();
    m_list->setEnabled(!m_session->scene().isEmpty());
    if (m_session->scene().isEmpty())
        return;
    auto *start = new QListWidgetItem(tr("Start"), m_list);
    start->setIcon(theme::icon(QStringLiteral("history")));
    for (int i = 0; i < s.labels.size(); ++i) {
        auto *it = new QListWidgetItem(s.labels[i], m_list);
        if (i + 1 > s.position) {
            // Redo tail: italic and dimmed.
            QFont f = it->font();
            f.setItalic(true);
            it->setFont(f);
            it->setForeground(theme::kTextDim);
        }
    }
    m_list->setCurrentRow(s.position);
    if (QListWidgetItem *cur = m_list->item(s.position))
        m_list->scrollToItem(cur);
}

void HistoryDock::showEvent(QShowEvent *e)
{
    QWidget::showEvent(e);
    m_poll->start();
    if (!m_session->scene().isEmpty())
        m_session->refreshUndoStack();
}

void HistoryDock::hideEvent(QHideEvent *e)
{
    QWidget::hideEvent(e);
    m_poll->stop();
}

} // namespace obc
