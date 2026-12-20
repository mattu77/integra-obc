// The generated HTML manual read back (Qt Core only): the chapters in order (chapters.txt
// of the manual folder), their sections (the headings with an id), every anchor id of
// every page, and a plain full-text search over the sections.
#pragma once

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

namespace obc::manual {

struct Section {
    QString file;  // e.g. editor-ui.html
    QString id;    // the heading's anchor
    QString title; // plain text, with its number ("4.2 Scene Tree")
    int level = 1; // 1 = chapter
    QString text;  // plain text up to the next heading (for the search)
};

struct SearchHit {
    int section = -1; // index into sections()
    int score = 0;
};

class ManualIndex
{
public:
    // Reads <dir>/chapters.txt and the pages it names. False when there is no such list.
    bool load(const QString &dir);

    QString dir() const { return m_dir; }
    const QStringList &chapters() const { return m_chapters; }
    const QList<Section> &sections() const { return m_sections; }
    // The page holding the anchor `id` (any id="…" of any page), empty when there is none.
    QString fileOf(const QString &id) const { return m_ids.value(id); }
    bool hasAnchor(const QString &id) const { return m_ids.contains(id); }
    // Ids that appear on more than one page (should be none).
    const QStringList &duplicateIds() const { return m_duplicates; }
    QStringList allAnchors() const { return m_ids.keys(); }

    // Sections that contain every word of `query` (case-insensitive), best first.
    QList<SearchHit> search(const QString &query, int max = 200) const;

    // HTML → plain text (tags removed, the common entities decoded, white space simplified).
    static QString plainText(const QString &html);

private:
    QString m_dir;
    QStringList m_chapters;
    QList<Section> m_sections;
    QHash<QString, QString> m_ids;
    QStringList m_duplicates;
};

} // namespace obc::manual
