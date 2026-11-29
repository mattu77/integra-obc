#include "DataFieldTable.h"

#include "LiveScene.h"

#include <QRegularExpression>

#include <algorithm>
#include <utility>

namespace obc::render {

namespace {

const QString kStructure = QStringLiteral("{\n}"); // an empty structure as DataOutput prints it (PC4C§3 [V])

bool isElementOrPath(const QString &key, const QString &base)
{
    return key.size() > base.size() && key.startsWith(base) && (key[base.size()] == u'[' || key[base.size()] == u'/');
}

} // namespace

QString DataFieldTable::baseOf(const QString &field)
{
    qsizetype i = 0;
    while (i < field.size() && field[i] != u'[' && field[i] != u'/')
        ++i;
    return field.left(i).trimmed();
}

void DataFieldTable::attach(LiveScene *host, quint64 group)
{
    m_hosts.append({host, group});
}

void DataFieldTable::detach(LiveScene *host)
{
    quint64 group = 0;
    for (qsizetype i = 0; i < m_hosts.size(); ++i)
        if (m_hosts[i].first == host) {
            group = m_hosts[i].second;
            m_hosts.removeAt(i);
            break;
        }
    m_superseded.remove(host);
    const QHash<QString, int> counts = m_owned.take(host);
    const bool other = std::any_of(m_hosts.cbegin(), m_hosts.cend(), [&](const auto &h) { return h.second == group; });
    if (group && !other && !m_closed.contains(group)) {
        // Held until the next host of the group has loaded (a rebuild never drops a field).
        QHash<QString, int> &held = m_held[group];
        for (auto it = counts.cbegin(); it != counts.cend(); ++it)
            held[it.key()] += it.value();
        return;
    }
    releaseCounts(counts);
    purge();
}

void DataFieldTable::settled(LiveScene *host)
{
    for (const auto &h : std::as_const(m_hosts))
        if (h.first == host && h.second) {
            // Older hosts of the group (a retired mirror still on the stack) no longer hear.
            for (const auto &o : std::as_const(m_hosts))
                if (o.second == h.second && o.first != host)
                    m_superseded.insert(o.first);
            releaseCounts(m_held.take(h.second));
            return;
        }
}

void DataFieldTable::closeGroup(quint64 group)
{
    if (!group)
        return;
    m_closed.insert(group);
    releaseCounts(m_held.take(group));
    purge(); // a scene's fields go with it: a later registration starts them anew (PC4C§10 [V])
}

void DataFieldTable::acquire(LiveScene *host, const QString &base, bool structure)
{
    if (base.isEmpty())
        return;
    ++m_owned[host][base];
    Field &f = m_fields[base];
    if (m_dying.remove(base)) { // re-registered before it went (a reader re-subscribing): kept as it is
        f.refs = 1;
        return;
    }
    if (f.refs++ == 0) {
        f.structure = structure;
        f.seq = ++m_seq;
        m_values.insert(base, structure ? kStructure : QStringLiteral(" ")); // a new field starts as " " (PB4I§0)
    } // a name a reader registered first stays a scalar (PC4C p4: C44_SRC=sv; read back [V])
}

void DataFieldTable::release(LiveScene *host, const QString &base)
{
    auto o = m_owned.find(host);
    if (o == m_owned.end())
        return;
    auto c = o->find(base);
    if (c == o->end())
        return;
    if (--*c <= 0)
        o->erase(c);
    releaseCounts({{base, 1}});
}

void DataFieldTable::releaseCounts(const QHash<QString, int> &counts)
{
    for (auto it = counts.cbegin(); it != counts.cend(); ++it) {
        auto f = m_fields.find(it.key());
        if (f == m_fields.end())
            continue;
        f->refs -= it.value();
        if (f->refs <= 0)
            m_dying.insert(it.key()); // removed at the next assignment or read (purge)
    }
}

void DataFieldTable::purge()
{
    for (const QString &base : std::exchange(m_dying, {}))
        drop(base);
}

void DataFieldTable::drop(const QString &base)
{
    m_fields.remove(base);
    m_values.remove(base);
    for (auto it = m_values.begin(); it != m_values.end();)
        it = isElementOrPath(it.key(), base) ? m_values.erase(it) : std::next(it);
}

bool DataFieldTable::registered(const QString &base)
{
    purge();
    return m_fields.contains(base);
}

bool DataFieldTable::accepts(const QString &field, const QString &value)
{
    const qsizetype bracket = field.indexOf(u'[');
    const QString path = (bracket < 0 ? field : field.left(bracket)).trimmed();
    const auto own = m_fields.constFind(path);
    if (own != m_fields.cend())
        return !own->structure || value.startsWith(u'{'); // a scalar to a structure changes nothing
    const auto base = m_fields.constFind(baseOf(field));
    return base != m_fields.cend() && !base->structure;
}

QString DataFieldTable::structureText(const QString &path, int depth) const
{
    QList<std::pair<quint64, QString>> members;
    const QString prefix = path + u'/';
    for (auto it = m_fields.cbegin(); it != m_fields.cend(); ++it)
        if (it.key().startsWith(prefix) && !it.key().mid(prefix.size()).contains(u'/') && !m_dying.contains(it.key()))
            members.append({it->seq, it.key()});
    std::sort(members.begin(), members.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
    const QString tabs(depth + 1, u'\t');
    QString out = QStringLiteral("{");
    for (const auto &[seq, key] : std::as_const(members)) {
        const QString name = key.mid(prefix.size());
        if (m_fields.value(key).structure)
            out += u'\n' + tabs + name + QStringLiteral(" =") + structureText(key, depth + 1);
        else
            out += u'\n' + tabs + name + u'=' + m_values.value(key) + u';';
    }
    return out + u'\n' + QString(depth, u'\t') + u'}';
}

int DataFieldTable::store(const Pairs &pairs)
{
    purge();
    // A group whose host was retired hears its fields through a rebuilt one.
    if (m_resolve && !m_held.isEmpty()) {
        QList<quint64> wake;
        for (auto it = m_held.cbegin(); it != m_held.cend(); ++it)
            for (const auto &[f, v] : pairs)
                if (it->contains(baseOf(f)) && !wake.contains(it.key()))
                    wake << it.key();
        for (quint64 g : std::as_const(wake))
            if (m_held.contains(g))
                m_resolve(g);
    }
    Pairs kept;
    QList<bool> changed;
    for (const auto &[f, v] : pairs) {
        if (!accepts(f, v))
            continue; // nobody registered it: not stored (PB4I§0, PC4C§10, PB4K§9)
        const auto it = m_values.constFind(f);
        changed << (it == m_values.cend() || *it != v);
        m_values.insert(f, v);
        kept.append({f, v});
    }
    if (kept.isEmpty() || m_depth > 16) // a loop of results: stored, not notified again
        return int(kept.size());
    ++m_depth;
    const QList<std::pair<LiveScene *, quint64>> hosts = m_hosts;
    for (const auto &h : hosts)
        if (!m_superseded.contains(h.first) && std::any_of(m_hosts.cbegin(), m_hosts.cend(), [&](const auto &x) { return x.first == h.first; }))
            h.first->dataDeliver(kept, changed);
    --m_depth;
    return int(kept.size());
}

QString DataFieldTable::shmMap(const LiveScene *host, uint32_t scope) const
{
    if (scope != 0)
        return QStringLiteral("G"); // Global; Distributed is served as Global [I]
    for (const auto &h : m_hosts)
        if (h.first == host && h.second)
            return QStringLiteral("S%1").arg(h.second);
    return QStringLiteral("H%1").arg(quintptr(host));
}

void DataFieldTable::shmSet(const LiveScene *host, uint32_t scope, const QString &key, const QString &value)
{
    const QString map = shmMap(host, scope);
    const QString k = map + QChar(0x1f) + key;
    const auto it = m_shm.constFind(k);
    const bool changed = it == m_shm.cend() || *it != value;
    m_shm.insert(k, value);
    if (m_shmDepth > 16) // a loop of writers: stored, not notified again
        return;
    ++m_shmDepth;
    const QList<std::pair<LiveScene *, quint64>> hosts = m_hosts;
    for (const auto &h : hosts)
        if (!m_superseded.contains(h.first) && std::any_of(m_hosts.cbegin(), m_hosts.cend(), [&](const auto &x) { return x.first == h.first; })
            && shmMap(h.first, scope) == map)
            h.first->shmDeliver(map, key, value, changed);
    --m_shmDepth;
}

std::optional<QString> DataFieldTable::shmValue(const LiveScene *host, uint32_t scope, const QString &key) const
{
    const auto it = m_shm.constFind(shmMap(host, scope) + QChar(0x1f) + key);
    if (it == m_shm.cend())
        return std::nullopt;
    return *it;
}

std::optional<QString> DataFieldTable::value(const QString &field)
{
    purge();
    if (const auto s = m_fields.constFind(field); s != m_fields.cend() && s->structure)
        return structureText(field, 0);
    const auto it = m_values.constFind(field);
    if (it != m_values.cend())
        return *it;
    static const QRegularExpression element(QStringLiteral("^(.*)\\[(\\d+)\\]$"));
    const QRegularExpressionMatch m = element.match(field);
    if (!m.hasMatch() || !m_fields.contains(m.captured(1).trimmed()))
        return std::nullopt;
    const QString base = m.captured(1).trimmed();
    const int i = m.captured(2).toInt();
    if (i >= elements(base))
        return std::nullopt;
    return i == 0 ? m_values.value(base) : QString(); // never assigned below the highest element
}

int DataFieldTable::elements(const QString &base) const
{
    int n = 0;
    for (auto it = m_values.cbegin(); it != m_values.cend(); ++it) {
        const QString &k = it.key();
        if (!isElementOrPath(k, base) || k[base.size()] != u'[')
            continue;
        const qsizetype close = k.indexOf(u']', base.size());
        if (close < 0 || close != k.size() - 1)
            continue;
        bool ok = false;
        const int i = k.mid(base.size() + 1, close - base.size() - 1).toInt(&ok);
        if (ok)
            n = std::max(n, i + 1);
    }
    return n;
}

void DataFieldTable::clear()
{
    purge();
    for (auto it = m_fields.cbegin(); it != m_fields.cend(); ++it) {
        const QString base = it.key();
        for (auto v = m_values.begin(); v != m_values.end();)
            v = isElementOrPath(v.key(), base) ? m_values.erase(v) : std::next(v);
        m_values.insert(base, it->structure ? kStructure : QStringLiteral(" "));
    }
}

} // namespace obc::render
