// The help viewer shared by the programs of Integra OBC: the generated HTML manual in a
// QTextBrowser, with the contents as a tree, a full-text search over the sections, and
// back / forward. Plain Qt Widgets (no Qt WebEngine, no Qt Help).
#pragma once

#include "help/ManualIndex.h"

#include <QTextBrowser>
#include <QWidget>

class QLineEdit;
class QListWidget;
class QTabWidget;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace obc::help {

// The page view: relative links and images from the manual folder, wide pictures scaled
// down to the view, links to other sites in the system's browser.
class ManualBrowser : public QTextBrowser
{
    Q_OBJECT
public:
    using QTextBrowser::QTextBrowser;
    QVariant loadResource(int type, const QUrl &name) override;
};

class HelpViewer : public QWidget
{
    Q_OBJECT
public:
    explicit HelpViewer(QWidget *parent = nullptr);

    // Reads the manual of `dir`; false when it has no chapters.txt.
    bool load(const QString &dir);
    const manual::ManualIndex &index() const { return m_index; }

    // Shows the page holding anchor `id` scrolled to it; the contents for an unknown id.
    // False when the id is not in the manual.
    bool showAnchor(const QString &id);
    void showContents();
    // Runs the search and shows the Search tab; returns the number of hits.
    int search(const QString &text);

    ManualBrowser *browser() const { return m_browser; }
    QTreeWidget *contentsTree() const { return m_tree; }
    QListWidget *searchResults() const { return m_results; }
    QLineEdit *searchField() const { return m_search; }

private:
    void buildContents();
    void showSection(int section);
    void sourceChanged(const QUrl &url);

    manual::ManualIndex m_index;
    ManualBrowser *m_browser = nullptr;
    QTabWidget *m_tabs = nullptr;
    QTreeWidget *m_tree = nullptr;
    QListWidget *m_results = nullptr;
    QLineEdit *m_search = nullptr;
    QToolButton *m_back = nullptr;
    QToolButton *m_forward = nullptr;
    QString m_lastSearch;
};

} // namespace obc::help
