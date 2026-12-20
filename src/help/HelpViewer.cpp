#include "HelpViewer.h"

#include "help/HelpMenu.h"
#include "help/ManualLocator.h"

#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QScrollBar>
#include <QSplitter>
#include <QStyle>
#include <QTabWidget>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>

namespace obc::help {

namespace {
constexpr int kSectionRole = Qt::UserRole + 1;
} // namespace

QVariant ManualBrowser::loadResource(int type, const QUrl &name)
{
    QVariant v = QTextBrowser::loadResource(type, name);
    if (type != QTextDocument::ImageResource || !v.isValid())
        return v;
    QImage img;
    if (v.canConvert<QImage>())
        img = v.value<QImage>();
    if (img.isNull())
        img = QImage::fromData(v.toByteArray());
    if (img.isNull())
        return v;
    // Screenshots are made larger than most help windows: fit them to the view.
    const int maxWidth = qMax(320, viewport()->width() - 2 * int(document()->documentMargin()) - 8);
    if (img.width() > maxWidth)
        img = img.scaledToWidth(maxWidth, Qt::SmoothTransformation);
    return img;
}

HelpViewer::HelpViewer(QWidget *parent)
    : QWidget(parent, Qt::Window)
{
    setObjectName(QStringLiteral("obcHelpViewer"));
    setHelpId(this, id::Contents);
    setWindowTitle(tr("OBC Manual"));
    resize(1100, 760);

    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(4, 4, 4, 4);
    outer->setSpacing(4);
    auto *bar = new QHBoxLayout;
    auto tool = [this, bar](QStyle::StandardPixmap icon, const QString &text, const QString &tip) {
        auto *b = new QToolButton(this);
        b->setIcon(style()->standardIcon(icon));
        b->setText(text);
        b->setToolTip(tip);
        b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        bar->addWidget(b);
        return b;
    };
    m_back = tool(QStyle::SP_ArrowBack, tr("Back"), tr("Back (Alt+Left)"));
    m_back->setObjectName(QStringLiteral("helpBack"));
    m_back->setShortcut(QKeySequence(QKeySequence::Back));
    m_forward = tool(QStyle::SP_ArrowForward, tr("Forward"), tr("Forward (Alt+Right)"));
    m_forward->setObjectName(QStringLiteral("helpForward"));
    m_forward->setShortcut(QKeySequence(QKeySequence::Forward));
    QToolButton *home = tool(QStyle::SP_FileDialogContentsView, tr("Contents"), tr("The table of contents"));
    home->setObjectName(QStringLiteral("helpContents"));
    if (!manual::pdfPath().isEmpty()) {
        QToolButton *pdf = tool(QStyle::SP_FileIcon, tr("PDF"), tr("Open the manual as a PDF"));
        pdf->setObjectName(QStringLiteral("helpPdf"));
        connect(pdf, &QToolButton::clicked, this, [] { openPdf(); });
    }
    bar->addStretch(1);
    bar->addWidget(new QLabel(tr("Search:"), this));
    m_search = new QLineEdit(this);
    m_search->setObjectName(QStringLiteral("helpSearch"));
    m_search->setPlaceholderText(tr("Words to find"));
    m_search->setClearButtonEnabled(true);
    m_search->setMinimumWidth(220);
    bar->addWidget(m_search);
    outer->addLayout(bar);

    auto *split = new QSplitter(Qt::Horizontal, this);
    m_tabs = new QTabWidget(split);
    m_tree = new QTreeWidget(m_tabs);
    m_tree->setObjectName(QStringLiteral("helpContentsTree"));
    m_tree->setHeaderHidden(true);
    m_tree->setColumnCount(1);
    m_results = new QListWidget(m_tabs);
    m_results->setObjectName(QStringLiteral("helpSearchResults"));
    m_tabs->addTab(m_tree, tr("Contents"));
    m_tabs->addTab(m_results, tr("Search"));
    m_browser = new ManualBrowser(split);
    m_browser->setObjectName(QStringLiteral("helpBrowser"));
    m_browser->setOpenLinks(true);
    m_browser->setOpenExternalLinks(true);
    split->addWidget(m_tabs);
    split->addWidget(m_browser);
    split->setStretchFactor(0, 0);
    split->setStretchFactor(1, 1);
    split->setSizes({300, 800});
    outer->addWidget(split, 1);

    connect(m_back, &QToolButton::clicked, m_browser, &QTextBrowser::backward);
    connect(m_forward, &QToolButton::clicked, m_browser, &QTextBrowser::forward);
    connect(m_browser, &QTextBrowser::backwardAvailable, m_back, &QToolButton::setEnabled);
    connect(m_browser, &QTextBrowser::forwardAvailable, m_forward, &QToolButton::setEnabled);
    m_back->setEnabled(false);
    m_forward->setEnabled(false);
    connect(home, &QToolButton::clicked, this, &HelpViewer::showContents);
    connect(m_browser, &QTextBrowser::sourceChanged, this, &HelpViewer::sourceChanged);
    connect(m_tree, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *it) { showSection(it->data(0, kSectionRole).toInt()); });
    connect(m_tree, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *it) { showSection(it->data(0, kSectionRole).toInt()); });
    connect(m_results, &QListWidget::itemActivated, this, [this](QListWidgetItem *it) { showSection(it->data(kSectionRole).toInt()); });
    connect(m_results, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) { showSection(it->data(kSectionRole).toInt()); });
    connect(m_search, &QLineEdit::returnPressed, this, [this] {
        const QString text = m_search->text().trimmed();
        if (text == m_lastSearch && m_results->count() > 0) {
            // Enter again: the next occurrence on the page.
            if (!m_browser->find(text.section(u' ', 0, 0))) {
                m_browser->moveCursor(QTextCursor::Start);
                m_browser->find(text.section(u' ', 0, 0));
            }
            return;
        }
        search(text);
    });
}

bool HelpViewer::load(const QString &dir)
{
    if (!m_index.load(dir))
        return false;
    m_browser->setSearchPaths({dir});
    buildContents();
    return true;
}

void HelpViewer::buildContents()
{
    m_tree->clear();
    QList<QTreeWidgetItem *> parents; // by level - 1
    const QList<manual::Section> &secs = m_index.sections();
    for (int i = 0; i < secs.size(); ++i) {
        const manual::Section &s = secs[i];
        if (s.level > 3)
            continue;
        auto *it = new QTreeWidgetItem({s.title});
        it->setData(0, kSectionRole, i);
        it->setToolTip(0, s.title);
        while (parents.size() >= s.level)
            parents.removeLast();
        if (parents.isEmpty())
            m_tree->addTopLevelItem(it);
        else
            parents.last()->addChild(it);
        while (parents.size() < s.level - 1)
            parents << parents.value(parents.size() - 1, it); // a skipped level: hang under the nearest
        parents << it;
    }
}

void HelpViewer::showSection(int section)
{
    const QList<manual::Section> &secs = m_index.sections();
    if (section < 0 || section >= secs.size())
        return;
    QUrl url = QUrl::fromLocalFile(m_index.dir() + u'/' + secs[section].file);
    url.setFragment(secs[section].id);
    m_browser->setSource(url);
    if (!m_lastSearch.isEmpty() && m_tabs->currentWidget() == m_results) {
        // Put the cursor on the first word found below the heading.
        m_browser->find(m_lastSearch.section(u' ', 0, 0));
    }
}

bool HelpViewer::showAnchor(const QString &idIn)
{
    QString id = idIn;
    QString file = m_index.fileOf(id);
    if (file.isEmpty()) {
        // A plugin the manual does not describe: the generic section (HelpIds.h).
        id = fallbackId(idIn);
        file = id.isEmpty() ? QString() : m_index.fileOf(id);
    }
    if (file.isEmpty()) {
        showContents();
        return false;
    }
    QUrl url = QUrl::fromLocalFile(m_index.dir() + u'/' + file);
    if (id != QLatin1String(id::Contents))
        url.setFragment(id);
    m_browser->setSource(url);
    return true;
}

void HelpViewer::showContents()
{
    m_browser->setSource(QUrl::fromLocalFile(m_index.dir() + QStringLiteral("/index.html")));
}

int HelpViewer::search(const QString &text)
{
    m_lastSearch = text.trimmed();
    m_results->clear();
    const QList<manual::SearchHit> hits = m_index.search(m_lastSearch);
    const QList<manual::Section> &secs = m_index.sections();
    for (const manual::SearchHit &h : hits) {
        auto *it = new QListWidgetItem(secs[h.section].title, m_results);
        it->setData(kSectionRole, h.section);
    }
    if (hits.isEmpty())
        new QListWidgetItem(tr("Nothing found."), m_results);
    m_tabs->setCurrentWidget(m_results);
    return int(hits.size());
}

void HelpViewer::sourceChanged(const QUrl &url)
{
    // Follow the page in the contents: the section of the anchor, else the chapter.
    const QString file = QFileInfo(url.toLocalFile()).fileName();
    const QString frag = url.fragment();
    const QList<manual::Section> &secs = m_index.sections();
    QTreeWidgetItemIterator it(m_tree);
    QTreeWidgetItem *chapter = nullptr;
    while (*it) {
        const int i = (*it)->data(0, kSectionRole).toInt();
        if (i >= 0 && i < secs.size() && secs[i].file == file) {
            if (!chapter)
                chapter = *it;
            if (!frag.isEmpty() && secs[i].id == frag) {
                chapter = *it;
                break;
            }
        }
        ++it;
    }
    if (chapter) {
        const QSignalBlocker block(m_tree);
        m_tree->setCurrentItem(chapter);
        m_tree->scrollToItem(chapter);
    }
    const QString title = m_browser->documentTitle();
    setWindowTitle(title.isEmpty() ? tr("OBC Manual") : title);
}

} // namespace obc::help
