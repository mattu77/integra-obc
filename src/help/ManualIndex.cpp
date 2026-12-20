#include "ManualIndex.h"

#include <QFile>
#include <QRegularExpression>

#include <algorithm>

namespace obc::manual {

namespace {

QString readText(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(f.readAll());
}

} // namespace

QString ManualIndex::plainText(const QString &html)
{
    static const QRegularExpression tags(QStringLiteral("<[^>]*>"));
    static const QRegularExpression numeric(QStringLiteral("&#(x?)([0-9a-fA-F]+);"));
    QString s = html;
    s.replace(tags, QStringLiteral(" "));
    // Numeric references first, then the named ones (&amp; last).
    QString out;
    out.reserve(s.size());
    qsizetype last = 0;
    auto it = numeric.globalMatch(s);
    while (it.hasNext()) {
        const auto m = it.next();
        out += QStringView(s).mid(last, m.capturedStart() - last);
        bool ok = false;
        const uint code = m.captured(2).toUInt(&ok, m.captured(1).isEmpty() ? 10 : 16);
        if (ok && code > 0 && code < 0x110000) {
            const char32_t c = char32_t(code);
            out += QString::fromUcs4(&c, 1);
        }
        last = m.capturedEnd();
    }
    out += QStringView(s).mid(last);
    out.replace(QLatin1String("&nbsp;"), QLatin1String(" "));
    out.replace(QLatin1String("&lt;"), QLatin1String("<"));
    out.replace(QLatin1String("&gt;"), QLatin1String(">"));
    out.replace(QLatin1String("&quot;"), QLatin1String("\""));
    out.replace(QLatin1String("&amp;"), QLatin1String("&"));
    return out.simplified();
}

bool ManualIndex::load(const QString &dir)
{
    m_dir = dir;
    m_chapters.clear();
    m_sections.clear();
    m_ids.clear();
    m_duplicates.clear();
    const QString list = readText(dir + QStringLiteral("/chapters.txt"));
    if (list.isEmpty())
        return false;
    for (const QString &line : list.split(u'\n')) {
        const QString name = line.trimmed();
        if (!name.isEmpty() && !name.startsWith(u'#'))
            m_chapters << name;
    }
    static const QRegularExpression idAttr(QStringLiteral("\\sid=\"([^\"]+)\""));
    static const QRegularExpression heading(QStringLiteral("<h([1-6])(\\s[^>]*)?>(.*?)</h\\1>"),
                                            QRegularExpression::DotMatchesEverythingOption);
    // index.html holds the contents (its own anchors count too: "contents").
    QStringList pages = m_chapters;
    pages.prepend(QStringLiteral("index.html"));
    for (const QString &file : std::as_const(pages)) {
        const QString html = readText(dir + u'/' + file);
        auto ids = idAttr.globalMatch(html);
        while (ids.hasNext()) {
            const QString id = ids.next().captured(1);
            const auto have = m_ids.constFind(id);
            if (have == m_ids.constEnd())
                m_ids.insert(id, file);
            else if (*have != file && !m_duplicates.contains(id))
                m_duplicates << id;
        }
        if (file == QLatin1String("index.html"))
            continue;
        // Sections: from one heading with an id to the next heading.
        auto hs = heading.globalMatch(html);
        int previous = -1;
        qsizetype bodyStart = 0;
        while (hs.hasNext()) {
            const auto m = hs.next();
            if (previous >= 0)
                m_sections[previous].text = plainText(html.mid(bodyStart, m.capturedStart() - bodyStart));
            const auto idm = idAttr.match(m.captured(2));
            if (!idm.hasMatch()) {
                previous = -1;
                continue;
            }
            Section s;
            s.file = file;
            s.id = idm.captured(1);
            s.level = m.captured(1).toInt();
            s.title = plainText(m.captured(3));
            m_sections << s;
            previous = int(m_sections.size()) - 1;
            bodyStart = m.capturedEnd();
        }
        if (previous >= 0) {
            static const QRegularExpression navTail(QStringLiteral("<nav class=\"manual-nav"));
            qsizetype end = html.lastIndexOf(navTail);
            if (end < bodyStart)
                end = html.size();
            m_sections[previous].text = plainText(html.mid(bodyStart, end - bodyStart));
        }
    }
    return !m_chapters.isEmpty();
}

QList<SearchHit> ManualIndex::search(const QString &query, int max) const
{
    QList<SearchHit> hits;
    const QStringList words = query.toLower().split(u' ', Qt::SkipEmptyParts);
    if (words.isEmpty())
        return hits;
    for (int i = 0; i < m_sections.size(); ++i) {
        const QString title = m_sections[i].title.toLower();
        const QString text = m_sections[i].text.toLower();
        int score = 0;
        bool all = true;
        for (const QString &w : words) {
            const int inTitle = int(title.count(w));
            const int inText = int(text.count(w));
            if (inTitle + inText == 0) {
                all = false;
                break;
            }
            score += inTitle * 10 + inText;
        }
        if (all)
            hits.append({i, score});
    }
    std::stable_sort(hits.begin(), hits.end(), [](const SearchHit &a, const SearchHit &b) { return a.score > b.score; });
    if (hits.size() > max)
        hits.resize(max);
    return hits;
}

} // namespace obc::manual
