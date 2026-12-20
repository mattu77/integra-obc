#include "ConsoleWindow.h"
#include "help/HelpMenu.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDir>
#include <QMenu>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QRegularExpression>
#include <QScrollBar>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>

namespace obc::console {

namespace {

constexpr int kPrefixCells = 31; // "[YYYY-MM-DD HH:MM:SS.mmm] [L]: " (25 + 1 + 3 + 2)

// The system monospace font sized for 8 x 16 px cells (SC§1.4 / SC§2.3), or
// console.font ("Family,pointSize"), whose own metrics then give the cell.
QFont pickFont(const QString &spec, int *cellW, int *cellH)
{
    if (!spec.trimmed().isEmpty()) {
        QFont f;
        const QString family = spec.section(u',', 0, 0).trimmed();
        const double pt = spec.section(u',', 1, 1).trimmed().toDouble();
        f.setFamily(family);
        f.setStyleHint(QFont::Monospace);
        f.setPointSizeF(pt > 0 ? pt : 10.0);
        const QFontMetrics m(f);
        *cellW = std::max(4, m.horizontalAdvance(u'M'));
        *cellH = std::max(8, m.lineSpacing());
        return f;
    }
    QFont f = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    f.setStyleHint(QFont::Monospace);
    // The largest pixel size whose advance fits an 8 px cell.
    int best = 10;
    for (int px = 8; px <= 20; ++px) {
        f.setPixelSize(px);
        if (QFontMetrics(f).horizontalAdvance(u'M') <= 8)
            best = px;
        else
            break;
    }
    f.setPixelSize(best);
    *cellW = 8;
    *cellH = 16;
    return f;
}

} // namespace

// --- ConsoleView -----------------------------------------------------------------------------------

ConsoleView::ConsoleView(const Theme &theme, const QFont &font, int cellW, int cellH, QWidget *parent)
    : QWidget(parent), m_theme(theme), m_font(font), m_cellW(cellW), m_cellH(cellH)
{
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setMouseTracking(false);
    m_bar = new QScrollBar(Qt::Vertical, this);
    m_bar->setStyleSheet(QStringLiteral("QScrollBar:vertical { background: %1; width: 12px; margin: 0; }"
                                        "QScrollBar::handle:vertical { background: %2; min-height: 24px; border-radius: 3px; margin: 2px; }"
                                        "QScrollBar::add-line, QScrollBar::sub-line { height: 0; }"
                                        "QScrollBar::add-page, QScrollBar::sub-page { background: none; }")
                             .arg(m_theme.scrollTrack.name(), m_theme.scrollHandle.name()));
    connect(m_bar, &QScrollBar::valueChanged, this, [this](int v) {
        if (m_bar->signalsBlocked())
            return;
        const qint64 total = qint64(m_lines.size());
        const qint64 maxTop = std::max<qint64>(0, total - rows());
        if (v >= m_bar->maximum() || qint64(v) >= maxTop) {
            if (!m_follow) {
                m_follow = true;
                m_newSinceScroll = 0;
            }
        } else {
            m_follow = false;
            m_top = v;
        }
        update();
    });
    m_refreshTimer = new QTimer(this);
    m_refreshTimer->setSingleShot(true);
    m_refreshTimer->setInterval(33); // SC§6 rule 5: at most 30 repaints per second
    connect(m_refreshTimer, &QTimer::timeout, this, [this] { refresh(); });
    connect(&Log::instance(), &Log::linesChanged, this, [this] {
        if (!m_refreshTimer->isActive())
            m_refreshTimer->start();
    });
    refresh();
}

int ConsoleView::columns() const
{
    return std::max(20, (width() - m_bar->sizeHint().width()) / m_cellW);
}

int ConsoleView::rows() const
{
    return std::max(1, height() / m_cellH);
}

bool ConsoleView::passes(const Line &l) const
{
    switch (l.kind) {
    case Kind::Command:
        if (!m_filter.commands)
            return false;
        if (l.continuation && !m_filter.replies)
            return false;
        break;
    case Kind::Internal:
        if (!m_filter.internal)
            return false;
        break;
    case Kind::Broadcast:
        if (!m_filter.broadcasts)
            return false;
        break;
    case Kind::Stats:
        return false; // file only (SC§3)
    default:
        break;
    }
    if (l.level != Level::Command && l.level < m_filter.level && !l.continuation)
        return false;
    if (m_filter.channel >= 0 && int(l.channel) != m_filter.channel)
        return false;
    if (m_filter.client && l.client != m_filter.client)
        return false;
    return true;
}

void ConsoleView::refresh()
{
    Log &log = Log::instance();
    const quint64 rev = log.revision();
    if (rev == m_revision)
        return;
    m_revision = rev;
    const quint64 first = log.firstLineIndex();
    const int count = log.lineCount();
    if (log.clearCount() != m_clears) {
        // `clear`: the store restarted.
        m_clears = log.clearCount();
        m_lines.clear();
        m_seen = first;
        m_selStart = m_selEnd = -1;
        m_top = 0;
        m_newSinceScroll = 0;
        m_follow = true;
    }
    if (m_seen < first)
        m_seen = first;
    const quint64 end = first + quint64(count);
    size_t added = 0;
    while (m_seen < end) {
        const QList<Line> chunk = log.lines(m_seen, 2048);
        if (chunk.isEmpty())
            break;
        for (const Line &l : chunk)
            if (passes(l)) {
                m_lines.push_back(l);
                ++added;
            }
        m_seen += quint64(chunk.size());
    }
    // Keep the filtered copy bounded like the store.
    const size_t cap = size_t(std::max(1000, log.options().scrollbackLines));
    if (m_lines.size() > cap) {
        const size_t drop = m_lines.size() - cap;
        m_lines.erase(m_lines.begin(), m_lines.begin() + qsizetype(drop));
        m_top = std::max<qint64>(0, m_top - qint64(drop));
        if (m_selStart >= 0) {
            m_selStart -= qint64(drop);
            m_selEnd -= qint64(drop);
            if (m_selEnd < 0)
                m_selStart = m_selEnd = -1;
            else
                m_selStart = std::max<qint64>(0, m_selStart);
        }
    }
    if (!m_follow)
        m_newSinceScroll += added;
    updateBar();
    update();
}

void ConsoleView::rebuild()
{
    m_lines.clear();
    m_seen = Log::instance().firstLineIndex();
    m_revision = 0;
    m_selStart = m_selEnd = -1;
    m_follow = true;
    m_newSinceScroll = 0;
    refresh();
}

void ConsoleView::setFilter(const Filter &f)
{
    m_filter = f;
    rebuild();
}

void ConsoleView::updateBar()
{
    const QSignalBlocker block(m_bar);
    const int total = int(std::min<size_t>(m_lines.size(), size_t(INT_MAX)));
    m_bar->setRange(0, std::max(0, total - rows()));
    m_bar->setPageStep(rows());
    m_bar->setValue(m_follow ? m_bar->maximum() : int(m_top));
    m_bar->setGeometry(width() - m_bar->sizeHint().width(), 0, m_bar->sizeHint().width(), height());
}

void ConsoleView::scrollToEnd()
{
    m_follow = true;
    m_newSinceScroll = 0;
    updateBar();
    update();
}

std::vector<ConsoleView::Row> ConsoleView::layout() const
{
    // Rows from the first visible filtered line, wrapping long lines at the
    // column count with a hanging indent of 4 cells; in follow mode the last
    // rows end at the bottom.
    std::vector<Row> out;
    const int cols = columns();
    const int visible = rows();
    auto rowsOf = [&](qint64 idx, std::vector<Row> &dst) {
        const Line &l = m_lines[size_t(idx)];
        // Every line, replies included, carries its own `[time] [L]: ` prefix (SC§1.4, SC§2.2).
        const QString full = formatLine(l);
        qsizetype pos = 0;
        int segment = 0;
        do {
            const int indent = segment == 0 ? 0 : 4;
            const qsizetype take = std::max<qsizetype>(1, cols - indent);
            Row r;
            r.index = quint64(idx);
            r.segment = segment;
            r.text = (segment ? QString(indent, u' ') : QString()) + full.mid(pos, take);
            r.prefixCells = segment == 0 ? kPrefixCells : 0;
            r.line = l;
            dst.push_back(r);
            pos += take;
            ++segment;
        } while (pos < full.size());
        if (l.expanded && !l.detail.isEmpty()) {
            // The full reply under its line, indented (SC§3: "click or Enter on it shows the full reply").
            for (const QString &part : l.detail.split(u'\n')) {
                qsizetype at = 0;
                do {
                    const qsizetype take = std::max<qsizetype>(1, cols - 8);
                    Row r;
                    r.index = quint64(idx);
                    r.segment = segment++;
                    r.text = QString(8, u' ') + part.mid(at, take);
                    r.line = l;
                    r.line.continuation = true;
                    dst.push_back(r);
                    at += take;
                } while (at < part.size());
            }
        }
    };
    if (m_lines.empty())
        return out;
    if (m_follow) {
        std::vector<Row> rev;
        for (qint64 i = qint64(m_lines.size()) - 1; i >= 0 && int(rev.size()) < visible; --i) {
            std::vector<Row> rs;
            rowsOf(i, rs);
            for (auto it = rs.rbegin(); it != rs.rend(); ++it)
                rev.push_back(*it);
        }
        while (int(rev.size()) > visible)
            rev.pop_back();
        out.assign(rev.rbegin(), rev.rend());
        return out;
    }
    for (qint64 i = m_top; i < qint64(m_lines.size()) && int(out.size()) < visible; ++i)
        rowsOf(i, out);
    while (int(out.size()) > visible)
        out.pop_back();
    return out;
}

QColor ConsoleView::textColour(const Line &l) const
{
    if (l.kind == Kind::Script && l.colour > 0 && l.colour < 16)
        return m_theme.palette[l.colour];
    if (l.kind == Kind::Command) {
        if (l.continuation)
            return l.text.contains(QLatin1String("ERROR <")) ? m_theme.replyError : m_theme.reply;
        return m_theme.request;
    }
    if (l.kind == Kind::Internal)
        return l.continuation ? m_theme.reply : m_theme.request;
    if (l.kind == Kind::Broadcast)
        return m_theme.broadcast;
    if (l.kind == Kind::Console && l.level >= Level::Error)
        return m_theme.replyError;
    return m_theme.text;
}

void ConsoleView::drawRow(QPainter &p, const Row &r, int y, bool selected) const
{
    const Line &l = r.line;
    const int baseline = y + (m_cellH + QFontMetrics(m_font).ascent() - QFontMetrics(m_font).descent()) / 2;
    const int x0 = 2;
    // Written cells get the theme's written-cell background (the original's silver).
    const QColor cellBg = selected ? m_theme.selection : (m_theme.writtenCell.isValid() ? m_theme.writtenCell : QColor());
    if (cellBg.isValid())
        p.fillRect(QRect(x0, y, m_cellW * int(r.text.size()), m_cellH), cellBg);
    const QColor text = textColour(l);
    int cell = 0;
    auto drawCells = [&](const QString &s, const QColor &c, const QColor &bg = QColor()) {
        if (s.isEmpty())
            return;
        if (bg.isValid())
            p.fillRect(QRect(x0 + cell * m_cellW, y, m_cellW * int(s.size()), m_cellH), bg);
        p.setPen(c);
        for (QChar ch : s) {
            p.drawText(x0 + cell * m_cellW, baseline, QString(ch));
            ++cell;
        }
    };
    if (r.prefixCells > 0 && r.text.size() >= r.prefixCells) {
        // `[time] [L]` in the level colour, `: ` and the message in the text colour.
        const QColor pc = m_theme.prefix[std::min<size_t>(size_t(displayLevel(l.level)), m_theme.prefix.size() - 1)];
        drawCells(r.text.left(r.prefixCells - 2), pc, l.level == Level::Critical ? m_theme.criticalBackground : QColor());
        drawCells(QStringLiteral(": "), text);
        QString body = r.text.mid(r.prefixCells);
        // Client tags `#n` in their cycle colour, the find match highlighted.
        static const QRegularExpression tag(QStringLiteral("#(\\d+)"));
        qsizetype pos = 0;
        auto it = tag.globalMatch(body);
        while (it.hasNext()) {
            const auto m = it.next();
            if (m.capturedStart() > pos)
                drawCells(body.mid(pos, m.capturedStart() - pos), text);
            const quint32 n = m.captured(1).toUInt();
            drawCells(m.captured(0), l.client && n == l.client ? m_theme.clientTags[n % m_theme.clientTags.size()] : text);
            pos = m.capturedEnd();
        }
        drawCells(body.mid(pos), text);
    } else {
        drawCells(r.text, text);
    }
    if (!m_filter.find.isEmpty()) {
        qsizetype from = 0;
        for (;;) {
            const qsizetype i = r.text.indexOf(m_filter.find, from, Qt::CaseInsensitive);
            if (i < 0)
                break;
            p.fillRect(QRect(x0 + int(i) * m_cellW, y + m_cellH - 2, m_cellW * int(m_filter.find.size()), 2), m_theme.marker);
            from = i + m_filter.find.size();
        }
    }
}

void ConsoleView::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.fillRect(rect(), m_theme.background);
    p.setFont(m_font);
    m_painted = layout();
    int y = 0;
    if (m_follow && int(m_painted.size()) < rows())
        y = 0; // top-aligned until the grid is full (as a terminal)
    for (const Row &r : m_painted) {
        const bool sel = m_selStart >= 0 && qint64(r.index) >= std::min(m_selStart, m_selEnd) && qint64(r.index) <= std::max(m_selStart, m_selEnd);
        drawRow(p, r, y, sel);
        y += m_cellH;
    }
    if (!m_follow && m_newSinceScroll > 0) {
        const QString marker = QStringLiteral("▼ %L1 new lines (End)").arg(m_newSinceScroll);
        const int w = m_cellW * int(marker.size()) + 12;
        const QRect box(width() - m_bar->width() - w - 4, height() - m_cellH - 4, w, m_cellH + 2);
        p.fillRect(box, m_theme.marker);
        p.setPen(m_theme.completionSelectedText);
        p.drawText(box, Qt::AlignCenter, marker);
    }
}

void ConsoleView::resizeEvent(QResizeEvent *)
{
    updateBar();
}

void ConsoleView::wheelEvent(QWheelEvent *e)
{
    const int steps = -e->angleDelta().y() / 40;
    if (steps == 0)
        return;
    if (m_follow)
        m_top = std::max<qint64>(0, qint64(m_lines.size()) - rows());
    m_follow = false;
    m_top = qBound<qint64>(0, m_top + steps, std::max<qint64>(0, qint64(m_lines.size()) - rows()));
    if (m_top >= qint64(m_lines.size()) - rows())
        scrollToEnd();
    else {
        updateBar();
        update();
    }
}

void ConsoleView::mousePressEvent(QMouseEvent *e)
{
    setFocus();
    if (e->button() != Qt::LeftButton)
        return;
    const int row = e->pos().y() / m_cellH;
    if (row < 0 || row >= int(m_painted.size())) {
        m_selStart = m_selEnd = -1;
        update();
        return;
    }
    const Row &r = m_painted[size_t(row)];
    // A click on a client tag `#<n>` sets the client filter (SC§2.2).
    const int col = (e->pos().x() - 2) / m_cellW;
    if (col >= 0 && col < r.text.size()) {
        qsizetype s = col;
        while (s > 0 && r.text[s - 1].isDigit())
            --s;
        if (s > 0 && r.text[s - 1] == u'#' && r.text[col].isDigit()) {
            qsizetype eIdx = col;
            while (eIdx < r.text.size() && r.text[eIdx].isDigit())
                ++eIdx;
            const quint32 n = r.text.mid(s, eIdx - s).toUInt();
            if (n > 0 && r.line.client == n) {
                emit clientTagClicked(n);
                return;
            }
        }
    }
    m_selStart = m_selEnd = qint64(r.index);
    m_selecting = true;
    update();
}

void ConsoleView::mouseMoveEvent(QMouseEvent *e)
{
    if (!m_selecting)
        return;
    const int row = qBound(0, e->pos().y() / m_cellH, int(m_painted.size()) - 1);
    if (row >= 0 && row < int(m_painted.size())) {
        m_selEnd = qint64(m_painted[size_t(row)].index);
        update();
    }
}

void ConsoleView::mouseReleaseEvent(QMouseEvent *)
{
    m_selecting = false;
}

void ConsoleView::mouseDoubleClickEvent(QMouseEvent *e)
{
    const int row = e->pos().y() / m_cellH;
    if (row < 0 || row >= int(m_painted.size()))
        return;
    m_selStart = m_selEnd = qint64(m_painted[size_t(row)].index);
    toggleExpanded();
}

int ConsoleView::toggleExpanded()
{
    if (m_selStart < 0)
        return 0;
    const qint64 a = std::min(m_selStart, m_selEnd), b = std::max(m_selStart, m_selEnd);
    int n = 0;
    for (qint64 i = std::max<qint64>(0, a); i <= b && i < qint64(m_lines.size()); ++i)
        if (!m_lines[size_t(i)].detail.isEmpty()) {
            m_lines[size_t(i)].expanded = !m_lines[size_t(i)].expanded;
            ++n;
        }
    if (n)
        update();
    return n;
}

int ConsoleView::expandLastReply()
{
    for (qint64 i = qint64(m_lines.size()) - 1; i >= 0; --i)
        if (!m_lines[size_t(i)].detail.isEmpty()) {
            m_selStart = m_selEnd = i;
            return toggleExpanded();
        }
    return 0;
}

QString ConsoleView::selectedText() const
{
    if (m_selStart < 0)
        return {};
    QStringList out;
    for (qint64 i = std::min(m_selStart, m_selEnd); i <= std::max(m_selStart, m_selEnd) && i < qint64(m_lines.size()); ++i)
        out << formatLine(m_lines[size_t(i)]);
    return out.join(u'\n');
}

void ConsoleView::copySelection()
{
    const QString t = selectedText();
    if (!t.isEmpty())
        QApplication::clipboard()->setText(t);
}

void ConsoleView::findNext()
{
    if (m_filter.find.isEmpty() || m_lines.empty())
        return;
    const qint64 from = m_follow ? 0 : m_top + 1;
    for (qint64 k = 0; k < qint64(m_lines.size()); ++k) {
        const qint64 i = (from + k) % qint64(m_lines.size());
        if (m_lines[size_t(i)].text.contains(m_filter.find, Qt::CaseInsensitive)) {
            m_follow = false;
            m_top = i;
            m_selStart = m_selEnd = i;
            updateBar();
            update();
            return;
        }
    }
}

QStringList ConsoleView::rowsText() const
{
    QStringList out;
    for (const Row &r : layout())
        out << r.text;
    return out;
}

void ConsoleView::keyPressEvent(QKeyEvent *e)
{
    const qint64 maxTop = std::max<qint64>(0, qint64(m_lines.size()) - rows());
    auto scrollTo = [&](qint64 t) {
        m_top = qBound<qint64>(0, t, maxTop);
        m_follow = m_top >= maxTop;
        if (m_follow)
            m_newSinceScroll = 0;
        updateBar();
        update();
    };
    if (e->matches(QKeySequence::Copy) || (e->key() == Qt::Key_C && e->modifiers() == (Qt::ControlModifier | Qt::ShiftModifier))) {
        copySelection();
    } else if (e->key() == Qt::Key_End) {
        scrollToEnd();
    } else if (e->key() == Qt::Key_Home) {
        scrollTo(0);
    } else if (e->key() == Qt::Key_PageUp) {
        scrollTo((m_follow ? maxTop : m_top) - rows());
    } else if (e->key() == Qt::Key_PageDown) {
        scrollTo((m_follow ? maxTop : m_top) + rows());
    } else if (e->key() == Qt::Key_F3) {
        findNext();
    } else if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && m_selStart >= 0) {
        toggleExpanded();
    } else {
        e->ignore();
        return;
    }
    e->accept();
}

// --- ConsoleInput -----------------------------------------------------------------------------------

ConsoleInput::ConsoleInput(const Theme &theme, const QFont &font, int cellW, int cellH, const QString &historyFile, QWidget *parent)
    : QWidget(parent), m_theme(theme), m_font(font), m_cellW(cellW), m_cellH(cellH), m_historyFile(historyFile)
{
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setAttribute(Qt::WA_InputMethodEnabled);
    loadHistory();
}

ConsoleInput::~ConsoleInput()
{
    saveHistory();
}

int ConsoleInput::completionRows() const
{
    if (m_candidates.isEmpty())
        return 0;
    int helpRows = 0, items = 0;
    for (const auto &c : m_candidates)
        (c.kind == Commands::Candidate::Kind::Help ? helpRows : items) += 1;
    return (items + 3) / 4 + helpRows;
}

QSize ConsoleInput::sizeHint() const
{
    return {m_cellW * 80, m_cellH * (1 + completionRows()) + 4};
}

void ConsoleInput::loadHistory()
{
    QFile f(m_historyFile);
    if (m_historyFile.isEmpty() || !f.open(QIODevice::ReadOnly))
        return;
    for (const QByteArray &l : f.readAll().split('\n'))
        if (!l.trimmed().isEmpty())
            m_history << QString::fromUtf8(l);
    while (m_history.size() > 1000)
        m_history.removeFirst();
}

void ConsoleInput::saveHistory()
{
    if (m_historyFile.isEmpty())
        return;
    QDir().mkpath(QFileInfo(m_historyFile).absolutePath());
    QFile f(m_historyFile);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return;
    for (const QString &h : m_history)
        f.write(h.toUtf8() + '\n');
}

void ConsoleInput::openCompletion()
{
    m_lineBeforeCompletion = m_text;
    m_candidates = Commands::complete(m_text, m_cursor, &m_wordStart, &m_wordEnd);
    m_selected = -1;
    for (int i = 0; i < m_candidates.size(); ++i)
        if (m_candidates[i].kind != Commands::Candidate::Kind::Help) {
            m_selected = i;
            break;
        }
    updateGeometry();
    update();
}

void ConsoleInput::closeCompletion()
{
    m_candidates.clear();
    m_selected = -1;
    updateGeometry();
    update();
}

void ConsoleInput::acceptCompletion()
{
    if (m_selected < 0 || m_selected >= m_candidates.size())
        return;
    const QString word = m_candidates[m_selected].word;
    m_text = m_lineBeforeCompletion.left(m_wordStart) + word + m_lineBeforeCompletion.mid(m_wordEnd);
    m_cursor = m_wordStart + int(word.size());
    if (m_candidates[m_selected].kind == Commands::Candidate::Kind::Sub) {
        // A sub-location: continue with `*` only when it has children; the user types on.
    }
    closeCompletion();
}

void ConsoleInput::moveSelection(int delta)
{
    if (m_candidates.isEmpty())
        return;
    QList<int> items;
    for (int i = 0; i < m_candidates.size(); ++i)
        if (m_candidates[i].kind != Commands::Candidate::Kind::Help)
            items << i;
    if (items.isEmpty())
        return;
    int pos = int(items.indexOf(m_selected));
    if (pos < 0)
        pos = 0;
    if (delta == INT_MIN)
        pos = 0;
    else if (delta == INT_MAX)
        pos = int(items.size()) - 1;
    else
        pos = ((pos + delta) % int(items.size()) + int(items.size())) % int(items.size());
    m_selected = items[pos];
    update();
}

void ConsoleInput::keyPressEvent(QKeyEvent *e)
{
    const bool completing = !m_candidates.isEmpty();
    switch (e->key()) {
    case Qt::Key_Return:
    case Qt::Key_Enter:
        if (completing) {
            acceptCompletion();
            return;
        }
        if (!m_text.trimmed().isEmpty()) {
            const QString line = Commands::caseCorrected(m_text);
            m_history.removeAll(line);
            m_history << line;
            while (m_history.size() > 1000)
                m_history.removeFirst();
            saveHistory();
            emit submitted(line);
        }
        m_text.clear();
        m_cursor = 0;
        m_historyPos = -1;
        update();
        return;
    case Qt::Key_Tab:
    case Qt::Key_Backtab:
        if (completing)
            moveSelection(e->key() == Qt::Key_Tab ? 1 : -1);
        else
            openCompletion();
        if (m_candidates.isEmpty() && !completing)
            return;
        // A single candidate is accepted at once.
        if (!completing && m_candidates.size() == 1 && m_candidates.first().kind != Commands::Candidate::Kind::Help)
            acceptCompletion();
        return;
    case Qt::Key_Escape:
        if (completing) {
            m_text = m_lineBeforeCompletion;
            closeCompletion();
        } else if (e->modifiers() & Qt::ShiftModifier) {
            update(); // Shift+Esc redraws the line
        } else {
            m_text.clear();
            m_cursor = 0;
            update();
        }
        return;
    case Qt::Key_Up:
        if (completing) {
            moveSelection(-4);
            return;
        }
        if (m_history.isEmpty())
            return;
        if (m_historyPos < 0) {
            m_historyDraft = m_text;
            m_historyPos = int(m_history.size());
        }
        if (m_historyPos > 0)
            --m_historyPos;
        m_text = m_history[m_historyPos];
        m_cursor = int(m_text.size());
        update();
        return;
    case Qt::Key_Down:
        if (completing) {
            moveSelection(4);
            return;
        }
        if (m_historyPos < 0)
            return;
        ++m_historyPos;
        if (m_historyPos >= m_history.size()) {
            m_historyPos = -1;
            m_text = m_historyDraft;
        } else {
            m_text = m_history[m_historyPos];
        }
        m_cursor = int(m_text.size());
        update();
        return;
    case Qt::Key_PageUp:
        if (completing)
            moveSelection(INT_MIN);
        return;
    case Qt::Key_PageDown:
        if (completing)
            moveSelection(INT_MAX);
        return;
    case Qt::Key_Left:
        if (completing) {
            moveSelection(-1);
            return;
        }
        m_cursor = std::max(0, m_cursor - 1);
        update();
        return;
    case Qt::Key_Right:
        if (completing) {
            moveSelection(1);
            return;
        }
        m_cursor = std::min(int(m_text.size()), m_cursor + 1);
        update();
        return;
    case Qt::Key_Home:
        m_cursor = 0;
        update();
        return;
    case Qt::Key_End:
        m_cursor = int(m_text.size());
        update();
        return;
    case Qt::Key_Backspace:
        if (completing)
            closeCompletion();
        if (m_cursor > 0) {
            m_text.remove(m_cursor - 1, 1);
            --m_cursor;
        }
        update();
        return;
    case Qt::Key_Delete:
        if (completing)
            closeCompletion();
        if (m_cursor < m_text.size())
            m_text.remove(m_cursor, 1);
        update();
        return;
    default:
        break;
    }
    if (e->matches(QKeySequence::Paste)) {
        const QString t = QApplication::clipboard()->text().section(u'\n', 0, 0);
        m_text.insert(m_cursor, t);
        m_cursor += int(t.size());
        update();
        return;
    }
    const QString t = e->text();
    if (!t.isEmpty() && t[0].isPrint()) {
        if (completing)
            closeCompletion();
        m_text.insert(m_cursor, t);
        m_cursor += int(t.size());
        update();
        return;
    }
    e->ignore();
}

void ConsoleInput::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.fillRect(rect(), m_theme.background);
    p.setFont(m_font);
    const QFontMetrics fm(m_font);
    const int baselineOff = (m_cellH + fm.ascent() - fm.descent()) / 2;
    const int x0 = 2;
    const QString line = QStringLiteral("# ") + m_text;
    if (m_theme.writtenCell.isValid())
        p.fillRect(QRect(x0, 2, m_cellW * int(line.size() + 1), m_cellH), m_theme.writtenCell);
    p.setPen(m_theme.inputText);
    for (int i = 0; i < line.size(); ++i)
        p.drawText(x0 + i * m_cellW, 2 + baselineOff, QString(line[i]));
    if (hasFocus())
        p.fillRect(QRect(x0 + (2 + m_cursor) * m_cellW, 2, m_cellW, m_cellH), QColor(m_theme.inputText.red(), m_theme.inputText.green(), m_theme.inputText.blue(), 160));
    // The completion columns (SC§5.2): four columns, help lines below.
    if (m_candidates.isEmpty())
        return;
    QList<int> items;
    QStringList help;
    for (int i = 0; i < m_candidates.size(); ++i)
        if (m_candidates[i].kind == Commands::Candidate::Kind::Help)
            help << m_candidates[i].word;
        else
            items << i;
    const int cols = std::max(20, (width() - 4) / m_cellW);
    const int colCells = std::max(10, cols / 4);
    int y = 2 + m_cellH;
    for (int k = 0; k < items.size(); ++k) {
        const Commands::Candidate &c = m_candidates[items[k]];
        const int col = k % 4, row = k / 4;
        const int x = x0 + col * colCells * m_cellW;
        const int yy = y + row * m_cellH;
        const QString w = c.word.left(colCells - 1);
        QColor fg = c.kind == Commands::Candidate::Kind::Sub ? m_theme.completionSub
                  : c.kind == Commands::Candidate::Kind::Enum ? m_theme.completionEnum
                                                              : m_theme.completionCommand;
        if (items[k] == m_selected) {
            p.fillRect(QRect(x, yy, m_cellW * int(w.size()), m_cellH), m_theme.completionSelectedBackground);
            fg = m_theme.completionSelectedText;
        }
        p.setPen(fg);
        for (int i = 0; i < w.size(); ++i)
            p.drawText(x + i * m_cellW, yy + baselineOff, QString(w[i]));
    }
    y += ((int(items.size()) + 3) / 4) * m_cellH;
    p.setPen(m_theme.completionHelp);
    for (const QString &h : help) {
        for (int i = 0; i < h.size() && i < cols; ++i)
            p.drawText(x0 + i * m_cellW, y + baselineOff, QString(h[i]));
        y += m_cellH;
    }
}

// --- ConsoleWindow ----------------------------------------------------------------------------------

ConsoleWindow::ConsoleWindow(const WindowSettings &settings, Hooks hooks, QWidget *parent)
    : QWidget(parent, Qt::Window), m_settings(settings)
{
    help::setHelpId(this, help::id::RendererConsole);
    m_theme = withTextBackground(console::theme(settings.theme), settings.textBackground);
    int cellW = 8, cellH = 16;
    m_font = pickFont(settings.font, &cellW, &cellH);
    setObjectName(QStringLiteral("obc-renderer-console"));
    setAttribute(Qt::WA_StyledBackground, true);
    // The window's own colours (the filter bar's controls too: the desktop's palette
    // must not decide them, e.g. white labels of a dark desktop on the silver bar).
    setStyleSheet(QStringLiteral("#obc-renderer-console { background: %1; }"
                                 "#consoleFilterBar { background: %2; }"
                                 "#consoleFilterBar QLabel { color: %3; }"
                                 "#consoleFilterBar QToolButton, #consoleFilterBar QComboBox, #consoleFilterBar QLineEdit {"
                                 " color: %3; background: %4; border: 1px solid %5; border-radius: 3px; padding: 2px 6px; }"
                                 "#consoleFilterBar QToolButton:checked { background: %5; }"
                                 "#consoleFilterBar QComboBox QAbstractItemView { color: %3; background: %4; selection-background-color: %5; }")
                      .arg(m_theme.background.name(), m_theme.filterBar.name(), m_theme.filterText.name(), m_theme.filterBase.name(),
                           m_theme.filterButton.name()));
    if (settings.onTop)
        setWindowFlag(Qt::WindowStaysOnTopHint, true);

    // The hooks of the console commands: the window-side ones are ours.
    Hooks h = std::move(hooks);
    h.showCommands = [this, remote = h.showCommands](bool on) {
        if (remote)
            remote(on); // the renderer's MAIN SHOW_COMMANDS path (it calls showCommands() back)
        else
            showCommands(on);
    };
    h.showInternal = [this](bool on) { setShowInternal(on); };
    h.showBroadcasts = [this](bool on) { setShowBroadcasts(on); };
    h.showReplies = [this](bool on) { setShowReplies(on); };
    h.setLevel = [this](Level l) { setLevelThreshold(l); };
    m_commands = std::make_unique<Commands>(std::move(h));

    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);
    buildFilterBar();
    outer->addWidget(m_filterBar);
    m_view = new ConsoleView(m_theme, m_font, cellW, cellH, this);
    outer->addWidget(m_view, 1);
    m_input = new ConsoleInput(m_theme, m_font, cellW, cellH, settings.historyFile, this);
    outer->addWidget(m_input);
    connect(m_input, &ConsoleInput::submitted, this, [this](const QString &line) { m_commands->execute(line); });
    connect(m_view, &ConsoleView::clientTagClicked, this, [this](quint32 client) {
        const int i = m_client->findData(client);
        if (i < 0) {
            m_client->addItem(QStringLiteral("#%1").arg(client), client);
            m_client->setCurrentIndex(m_client->count() - 1);
        } else {
            m_client->setCurrentIndex(i);
        }
    });
    connect(&Log::instance(), &Log::errorLogged, this, [this] {
        if (m_settings.showOnError && !isVisible())
            show();
    });
    resize(cellW * settings.columns + 20, cellH * (settings.rows + 1) + m_filterBar->sizeHint().height() + 8);
    updateTitle();
    applyFilters();
    m_input->setFocus();
}

ConsoleWindow::~ConsoleWindow() = default;

QWidget *ConsoleWindow::inputLine() const
{
    return m_input;
}

void ConsoleWindow::buildFilterBar()
{
    m_filterBar = new QWidget(this);
    m_filterBar->setObjectName(QStringLiteral("consoleFilterBar"));
    m_filterBar->setAttribute(Qt::WA_StyledBackground, true);
    m_filterBar->setAutoFillBackground(true);
    QPalette pal = m_filterBar->palette();
    pal.setColor(QPalette::Window, m_theme.filterBar);
    for (QPalette::ColorRole r : {QPalette::WindowText, QPalette::ButtonText, QPalette::Text, QPalette::PlaceholderText})
        pal.setColor(r, m_theme.filterText);
    pal.setColor(QPalette::Button, m_theme.filterButton);
    pal.setColor(QPalette::Base, m_theme.filterBase);
    pal.setColor(QPalette::AlternateBase, m_theme.filterBase);
    m_filterBar->setPalette(pal);
    auto *l = new QHBoxLayout(m_filterBar);
    l->setContentsMargins(6, 3, 6, 3);
    l->setSpacing(6);
    auto toggle = [&](const QString &text, bool checked) {
        auto *b = new QToolButton(m_filterBar);
        b->setText(text);
        b->setCheckable(true);
        b->setChecked(checked);
        b->setAutoRaise(true);
        connect(b, &QToolButton::toggled, this, [this] { applyFilters(); });
        l->addWidget(b);
        return b;
    };
    m_toggleCommands = toggle(tr("Commands"), false);
    m_toggleInternal = toggle(tr("Internal"), false);
    m_toggleBroadcasts = toggle(tr("Broadcasts"), false);
    m_toggleReplies = toggle(tr("Replies"), m_settings.showReplies);
    connect(m_toggleCommands, &QToolButton::toggled, this, [this](bool on) {
        if (on != m_commandsOn)
            Log::instance().setShowCommands(on), m_commandsOn = on;
    });
    connect(m_toggleInternal, &QToolButton::toggled, this, [](bool on) { Log::instance().setShowInternal(on); });
    connect(m_toggleBroadcasts, &QToolButton::toggled, this, [](bool on) { Log::instance().setShowBroadcasts(on); });
    l->addSpacing(8);
    l->addWidget(new QLabel(tr("Level:"), m_filterBar));
    m_level = new QComboBox(m_filterBar);
    for (const char *n : {"Trace", "Debug", "Info", "Warning", "Error"})
        m_level->addItem(QLatin1String(n));
    m_level->setCurrentIndex(2);
    l->addWidget(m_level);
    l->addWidget(new QLabel(tr("Channel:"), m_filterBar));
    m_channel = new QComboBox(m_filterBar);
    m_channel->addItem(tr("all"), -1);
    for (int c = 0; c < 7; ++c)
        m_channel->addItem(QLatin1String(channelName(Channel(c))), c);
    l->addWidget(m_channel);
    l->addWidget(new QLabel(tr("Client:"), m_filterBar));
    m_client = new QComboBox(m_filterBar);
    m_client->addItem(tr("all"), 0u);
    l->addWidget(m_client);
    l->addWidget(new QLabel(tr("Find:"), m_filterBar));
    m_find = new QLineEdit(m_filterBar);
    m_find->setClearButtonEnabled(true);
    m_find->setMaximumWidth(220);
    l->addWidget(m_find);
    l->addStretch(1);
    // The user manual (docs/manual): only when it is installed (help::addHelpActions).
    auto *helpMenu = new QMenu(m_filterBar);
    if (help::addHelpActions(helpMenu, help::id::RendererConsole) > 0) {
        auto *helpButton = new QToolButton(m_filterBar);
        helpButton->setObjectName(QStringLiteral("consoleHelpButton"));
        helpButton->setText(tr("Help"));
        helpButton->setAutoRaise(true);
        helpButton->setPopupMode(QToolButton::InstantPopup);
        helpButton->setMenu(helpMenu);
        l->addWidget(helpButton);
    }
    for (QComboBox *c : {m_level, m_channel, m_client})
        connect(c, &QComboBox::currentIndexChanged, this, [this] { applyFilters(); });
    connect(m_find, &QLineEdit::textChanged, this, [this] { applyFilters(); });
    connect(m_find, &QLineEdit::returnPressed, this, [this] { m_view->findNext(); });
}

void ConsoleWindow::applyFilters()
{
    if (!m_view)
        return;
    ConsoleView::Filter f;
    f.commands = m_toggleCommands->isChecked();
    f.internal = m_toggleInternal->isChecked();
    f.broadcasts = m_toggleBroadcasts->isChecked();
    f.replies = m_toggleReplies->isChecked();
    f.level = Level(std::max(0, m_level->currentIndex()));
    f.channel = m_channel->currentData().toInt();
    f.client = m_client->currentData().toUInt();
    f.find = m_find->text();
    m_view->setFilter(f);
}

void ConsoleWindow::updateTitle()
{
    const QString base = m_settings.title.isEmpty() ? QStringLiteral("OBC Renderer [%1]").arg(m_settings.instance) : m_settings.title;
    setWindowTitle(m_mode.isEmpty() ? base : base + QStringLiteral(" — ") + m_mode);
}

void ConsoleWindow::setMode(const QString &mode)
{
    m_mode = mode;
    updateTitle();
}

void ConsoleWindow::showCommands(bool on)
{
    // SC§2.1 / SC§1.4: on → command lines, shown, raised, kept above; off → minimised.
    m_commandsOn = on;
    Log::instance().setShowCommands(on);
    {
        const QSignalBlocker block(m_toggleCommands);
        m_toggleCommands->setChecked(on);
    }
    applyFilters();
    if (on) {
        setWindowFlag(Qt::WindowStaysOnTopHint, true);
        if (isMinimized())
            setWindowState(windowState() & ~Qt::WindowMinimized);
        show();
        raise();
        activateWindow();
    } else {
        setWindowFlag(Qt::WindowStaysOnTopHint, m_settings.onTop);
        if (isVisible()) {
            show();
            showMinimized();
        }
    }
}

void ConsoleWindow::setShowInternal(bool on)
{
    m_toggleInternal->setChecked(on);
}

void ConsoleWindow::setShowBroadcasts(bool on)
{
    m_toggleBroadcasts->setChecked(on);
}

void ConsoleWindow::setShowReplies(bool on)
{
    m_toggleReplies->setChecked(on);
}

void ConsoleWindow::setLevelThreshold(Level level)
{
    m_level->setCurrentIndex(qBound(0, int(level), 4));
}

QStringList ConsoleWindow::visibleRows() const
{
    return m_view->rowsText();
}

void ConsoleWindow::closeEvent(QCloseEvent *e)
{
    // SC§2.1: closing hides; the renderer keeps running.
    hide();
    e->ignore();
}

void ConsoleWindow::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_F2) {
        m_filterBar->setVisible(!m_filterBar->isVisible());
        return;
    }
    if (e->matches(QKeySequence::Find)) {
        m_filterBar->show();
        m_find->setFocus();
        m_find->selectAll();
        return;
    }
    if (e->key() == Qt::Key_F3) {
        m_view->findNext();
        return;
    }
    if (e->key() == Qt::Key_Escape && m_find->hasFocus()) {
        m_input->setFocus();
        return;
    }
    QWidget::keyPressEvent(e);
}

} // namespace obc::console
