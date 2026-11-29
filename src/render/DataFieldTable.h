// The DataPool field table (specs/plugins/c4.md PC4C§10, §11; amends PB4I§0 / PDP§1, §5): one table
// for every open scene of an engine. A field exists only while some registration holds it — a
// reader's subscription (DATA.subscribe) or a writer's / structure's registration
// (DATA.register_field, ABI 1.12) — and starts as " " (a structure as an empty one); when the last
// registration goes (reader removed or re-bound, scene closed) the field and its elements are
// removed, and a later assignment to it is dropped. An assignment stores the fields that exist and
// then notifies the readers of every attached plugin host (LiveScene), field by field in the text's
// order.
//
// Ownership and threads: the native runtime owns one table and gives it to the plugin hosts of its
// interpreter mirrors (one per scene, `group` = the scene handle); they all live on the interpreter
// thread, which is the only one that touches the table (no lock). Draw-only hosts (the render
// thread's view mirrors, tests) get a private table of their own. A host that is rebuilt (a
// structure change retires the interpreter mirror) leaves its registrations held under its group
// until the next host of that group has loaded, so a rebuild never drops a field; the held group is
// rebuilt on demand (`setResolver`) when one of its fields is assigned, so its readers still hear it.
// Closing the scene (`closeGroup`) releases what its hosts held.
#pragma once

#include <QHash>
#include <QList>
#include <QSet>
#include <QString>

#include <functional>
#include <optional>
#include <utility>

namespace obc::render {

class LiveScene;

class DataFieldTable
{
public:
    using Pairs = QList<std::pair<QString, QString>>;

    // The base name of a field reference ("A[2]/F" → "A").
    static QString baseOf(const QString &field);

    // Hosts (LiveScene) that hear assignments. `group` 0: none (released at detach).
    void attach(LiveScene *host, quint64 group);
    void detach(LiveScene *host);
    // The host has loaded its plugins: what earlier hosts of its group held is released.
    void settled(LiveScene *host);
    // A scene closed: its held registrations go, later detaches of its hosts release at once.
    void closeGroup(quint64 group);
    // Builds the plugin host of a group whose registrations are only held (the native runtime: the
    // scene's interpreter mirror), so its readers hear an assignment.
    void setResolver(std::function<void(quint64 group)> resolve) { m_resolve = std::move(resolve); }

    // Registrations of `host` (counted per host and name). A name is a base name or, for the members
    // of a structure (PB4K§9: a reader below a DataStructure registers "MS/a"), a path.
    void acquire(LiveScene *host, const QString &base, bool structure = false);
    void release(LiveScene *host, const QString &base);
    bool registered(const QString &base);
    // Whether an assignment of `field` is stored (PB4K§9): a registered path (a structure's member), or
    // an element / path of a registered base name that is not a structure; a structure itself takes no
    // scalar ("MS=flat;" and unregistered members "MS/zz=1;" change nothing [V]).
    bool accepts(const QString &field, const QString &value);

    // Stores the pairs whose base name is registered, then notifies; returns the number stored.
    int store(const Pairs &pairs);
    // A field's value: a scalar, an element ("A[1]": an element that was never assigned below the
    // highest one is "" — element 0 the field's own value), a structure "{\n}".
    std::optional<QString> value(const QString &field);
    // The number of elements of an array field (0: a scalar).
    int elements(const QString &base) const;
    // DataPool Clear / Init: every field back to " " (its elements removed).
    void clear();

    // The shared-memory maps (DATA version 4, ABI 1.15, SKA§27, specs/plugins/b4n.md PB4N§3, §16): key →
    // string; scope 0 = the scene's map (of `host`'s group, a group-less host its own), 1 / 2 = the
    // Global one (Distributed served as Global [I]). A set stores and then notifies the subscribers of
    // every attached host that shares the map (shmDeliver), synchronously; values outlive the hosts.
    void shmSet(const LiveScene *host, uint32_t scope, const QString &key, const QString &value);
    std::optional<QString> shmValue(const LiveScene *host, uint32_t scope, const QString &key) const;

private:
    struct Field {
        int refs = 0;
        bool structure = false;
        quint64 seq = 0; // registration order (a structure prints its newest member first [I])
    };
    // A structure as DataOutput prints it ("{\n\tSS ={\n\t\tb= ;\n\t}\n\ta= ;\n}", PB4K§9 [V]).
    QString structureText(const QString &path, int depth) const;
    void releaseCounts(const QHash<QString, int> &counts);
    // A field whose last registration went is removed lazily, at the next read or assignment: a
    // reader that re-subscribes within one callback (unsubscribe_all, subscribe) keeps it.
    void purge();
    void drop(const QString &base);

    QString shmMap(const LiveScene *host, uint32_t scope) const;
    QHash<QString, QString> m_shm; // "<map>\x1f<key>" → value
    int m_shmDepth = 0;
    QHash<QString, Field> m_fields;   // registered base names
    QHash<QString, QString> m_values; // base names and element / path keys
    QList<std::pair<LiveScene *, quint64>> m_hosts;
    QHash<const LiveScene *, QHash<QString, int>> m_owned;
    QHash<quint64, QHash<QString, int>> m_held;
    QSet<quint64> m_closed;
    QSet<QString> m_dying; // no registration left, not purged yet
    QSet<const LiveScene *> m_superseded; // older hosts of a group whose new host has loaded
    std::function<void(quint64)> m_resolve;
    quint64 m_seq = 0;
    int m_depth = 0; // nested assignments (a reader writing a field from on_data)
};

} // namespace obc::render
