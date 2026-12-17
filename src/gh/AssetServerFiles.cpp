// AssetServerClient, part 2: whole files, writes, locks, links, deletes,
// keywords, object types and the session lifetime of
// specs/protocol/gh-corba-write.md (cited W§n).
#include "AssetServerClient.h"

#include "GhAsync.h"
#include "GhOperations.h"
#include "GiopConnection.h"

#include <QDateTime>
#include <QTimer>

#include <algorithm>

namespace obc::gh {

using namespace async;

namespace {

constexpr int kNoFragment = -3;      // ReadFileData: no such fragment (end of unit, W§3.1)
constexpr int kMaxUnits = 4096;
constexpr int kMaxAttributes = 16;
constexpr int kMaxListEntries = 100000;
constexpr int kRelockRounds = 8;     // × 30 s: longer than the 160–180 s of a dead session (W§9)
const int kReconnectDelays[] = {1, 3, 10, 30};
constexpr int kMaxReconnectAttempts = 20;

// Non-zero status returned by an operation that should return 0.
GhError status(const char *op, const QVariantList &v)
{
    const int r = v.value(0).toInt();
    if (r == 0)
        return {};
    return GhError::protocol(QStringLiteral("%1 returned %2").arg(QLatin1String(op)).arg(r));
}

QString idText(const GhUuid &id)
{
    return id.toEngineString();
}

// Checks a unit set before anything is sent (W§5.1, §5.2).
GhError validateContent(const GhFileWrite &c)
{
    if (c.units.isEmpty())
        return GhError::refused(QStringLiteral("no units"));
    if (c.units.size() > kMaxUnits)
        return GhError::refused(QStringLiteral("too many units"));
    for (int i = 0; i < c.units.size(); ++i) {
        const GhUnit &u = c.units[i];
        if (u.index != i)
            return GhError::refused(QStringLiteral("unit %1 has index %2 (units must be numbered 0, 1, …)").arg(i).arg(u.index));
        if (u.attributes.isEmpty() || u.attributes.size() > 3 || u.attributes.value(0).isEmpty())
            return GhError::refused(QStringLiteral("unit %1 needs 1–3 attributes, the first one its name").arg(i));
        if (u.isVersion() == u.framed)
            return GhError::refused(QStringLiteral("unit %1 (%2): only VERSION is unframed (V§4.2)")
                                        .arg(i)
                                        .arg(QString::fromLatin1(u.name())));
    }
    QSet<GhUuid> seen;
    for (const GhUuid &r : c.references) {
        if (r.isNull())
            return GhError::refused(QStringLiteral("null reference"));
        // A duplicate raises "ReferenceID already exist" in the middle of the
        // write (W§4.3); refuse it before anything is sent.
        if (seen.contains(r))
            return GhError::refused(QStringLiteral("reference %1 listed twice").arg(idText(r)));
        seen.insert(r);
    }
    return {};
}

} // namespace

// --- one file sequence at a time ---------------------------------------------------

void AssetServerClient::enqueueFileJob(std::function<void(std::function<void()>)> job)
{
    m_fileJobs.push_back(std::move(job));
    runNextFileJob();
}

void AssetServerClient::runNextFileJob()
{
    if (m_fileJobBusy || m_fileJobs.empty())
        return;
    m_fileJobBusy = true;
    auto job = std::move(m_fileJobs.front());
    m_fileJobs.pop_front();
    const int gen = m_fileJobGeneration;
    QPointer<AssetServerClient> self(this);
    job([self, gen] {
        // A disconnect in between started a new generation; its jobs run on their own.
        if (!self || gen != self->m_fileJobGeneration)
            return;
        self->m_fileJobBusy = false;
        QTimer::singleShot(0, self, &AssetServerClient::runNextFileJob);
    });
}

// --- reading (W§3, §4.1) ---------------------------------------------------------------

void AssetServerClient::readFile(const GhUuid &file, QObject *ctx, Callback<GhFileContent> cbIn, const GhReadOptions &options)
{
    auto cb = guard<const GhError &, GhFileContent>(ctx, std::move(cbIn));
    enqueueFileJob([this, file, options, cb](std::function<void()> finished) {
        doReadFile(file, options, [cb, finished](const GhError &e, GhFileContent c) {
            finished();
            cb(e, std::move(c));
        });
    });
}

void AssetServerClient::versionUnit(const GhUuid &file, QObject *ctx, Callback<QByteArray> cbIn)
{
    auto cb = guard<const GhError &, QByteArray>(ctx, std::move(cbIn));
    enqueueFileJob([this, file, cb](std::function<void()> finished) {
        readVersionUnit(file, [cb, finished](const GhError &e, QByteArray bytes) {
            finished();
            cb(e, std::move(bytes));
        });
    });
}

void AssetServerClient::doReadFile(const GhUuid &file, const GhReadOptions &options, Callback<GhFileContent> cb)
{
    const qint32 s = m_session;
    const QVariant u = uuidValue(file);
    auto out = std::make_shared<GhFileContent>();
    out->id = file;
    invoke(QStringLiteral("OpenFileRead"), {s, u}, nullptr, [=, this](const GhError &e, const QVariantList &v) {
        if (!e && v.value(0).toInt() != 0) {
            cb(status("OpenFileRead", v), {});
            return;
        }
        if (e) {
            cb(e, {});
            return;
        }
        // From here on every path closes the file (W§15.3).
        Next close = [this, s, u, out, cb](const GhError &err) {
            invoke(QStringLiteral("CloseFile"), {s, u}, nullptr, [out, cb, err](const GhError &ce, const QVariantList &) {
                if (err)
                    cb(err, {});
                else if (ce)
                    cb(ce, {});
                else
                    cb({}, *out);
            });
        };
        auto unitCount = std::make_shared<int>(0);
        QList<std::function<void(Next)>> list;
        if (options.header) {
            list.append([this, s, u, out](Next next) {
                invoke(QStringLiteral("ReadFileData"), {s, u, -1, -2, QByteArray()}, nullptr,
                       [out, next](const GhError &e2, const QVariantList &h) {
                           if (!e2)
                               out->header = h.value(4).toByteArray();
                           next(e2 ? e2 : status("ReadFileData", h));
                       });
            });
        }
        list.append([this, s, u, unitCount](Next next) {
            invoke(QStringLiteral("GetFileUnitCount"), {s, u}, nullptr, [unitCount, next](const GhError &e2, const QVariantList &n) {
                *unitCount = n.value(0).toInt();
                if (!e2 && (*unitCount < 0 || *unitCount > kMaxUnits))
                    next(GhError::protocol(QStringLiteral("unit count %1").arg(*unitCount)));
                else
                    next(e2);
            });
        });
        list.append([this, s, u, out, unitCount](Next next) {
            sequence(*unitCount, [this, s, u, out](int i, Next nextUnit) {
                out->units.append(GhUnit{});
                out->units.last().index = i;
                invoke(QStringLiteral("GetAttributeCount"), {s, u, i}, nullptr, [=, this](const GhError &e2, const QVariantList &a) {
                    const int count = a.value(0).toInt();
                    if (e2 || count < 0 || count > kMaxAttributes) {
                        nextUnit(e2 ? e2 : GhError::protocol(QStringLiteral("unit %1: %2 attributes").arg(i).arg(count)));
                        return;
                    }
                    sequence(count,
                             [this, s, u, out, i](int k, Next nextAttr) {
                                 // the attribute's bytes as stored (opaque, W§10)
                                 invokeRaw(QStringLiteral("GetAttribute"), {s, u, i, k}, nullptr,
                                        [out, i, nextAttr](const GhError &e3, const QVariantList &t) {
                                            if (!e3)
                                                out->units[i].attributes.append(t.value(0).toByteArray());
                                            nextAttr(e3);
                                        });
                             },
                             [this, s, u, out, i, nextUnit](const GhError &e3) {
                                 if (e3) {
                                     nextUnit(e3);
                                     return;
                                 }
                                 // Fragments 0, 1, … until -3 (W§3.1); one call per fragment.
                                 GhUnit &unit = out->units[i];
                                 unit.framed = !unit.isVersion(); // for empty units
                                 repeat(
                                     [this, s, u, out, i](int frag, More more) {
                                         invoke(QStringLiteral("ReadFileData"), {s, u, i, frag, QByteArray()}, nullptr,
                                                [out, i, frag, more](const GhError &e4, const QVariantList &d) {
                                                    if (e4) {
                                                        more(e4, false);
                                                        return;
                                                    }
                                                    const int ret = d.value(0).toInt();
                                                    if (ret == kNoFragment) {
                                                        more({}, false);
                                                        return;
                                                    }
                                                    if (ret != 0) {
                                                        more(status("ReadFileData", d), false);
                                                        return;
                                                    }
                                                    const QByteArray data = d.value(4).toByteArray();
                                                    if (data.size() != d.value(2).toInt() || data.size() > kFragmentSize) {
                                                        more(GhError::protocol(QStringLiteral("unit %1 fragment %2: %3 bytes, size %4")
                                                                                   .arg(i)
                                                                                   .arg(frag)
                                                                                   .arg(data.size())
                                                                                   .arg(d.value(2).toInt())),
                                                             false);
                                                        return;
                                                    }
                                                    GhUnit &un = out->units[i];
                                                    if (frag == 0)
                                                        un.framed = d.value(3).toBool();
                                                    un.bytes += data;
                                                    more({}, true);
                                                });
                                     },
                                     nextUnit);
                             });
                });
            }, next);
        });
        list.append([this, s, u, out](Next next) {
            repeat(
                [this, s, u, out](int index, More more) {
                    invoke(QStringLiteral("ReadNextReferenceID"), {s, u, index, 0, 0}, nullptr,
                           [out, more](const GhError &e2, const QVariantList &r) {
                               // state -1 = end; the id is then the file itself (W§4.1)
                               if (e2 || r.value(2).toInt() == -1) {
                                   more(e2, false);
                                   return;
                               }
                               out->references.append(r.value(0).value<GhUuid>());
                               more({}, true);
                           });
                },
                next, kMaxListEntries);
        });
        if (options.links) {
            list.append([this, file, out](Next next) {
                readLinks(file, true, true, false, [out, next](const GhError &e2, GhFileLinks l) {
                    l.references = out->references;
                    out->links = l;
                    next(e2);
                });
            });
        }
        if (options.verifyCounts) {
            list.append([this, s, u, out](Next next) {
                invoke(QStringLiteral("GetTotalByteCount"), {s, u}, nullptr, [out, next](const GhError &e2, const QVariantList &n) {
                    if (e2) {
                        // A cross-check only; the units are complete without it.
                        qCInfo(lcGh) << "GetTotalByteCount:" << e2.message();
                        next({});
                        return;
                    }
                    const qint64 total = quint32(n.value(0).toInt());
                    if (total != out->byteCount())
                        next(GhError::protocol(QStringLiteral("read %1 bytes, the hub reports %2").arg(out->byteCount()).arg(total)));
                    else
                        next({});
                });
            });
        }
        stages(list, close);
    });
}

// Iterates the link lists of a file this session has open (W§4.1).
void AssetServerClient::readLinks(const GhUuid &file, bool folders, bool referencedBy, bool references, Callback<GhFileLinks> cb)
{
    const qint32 s = m_session;
    const QVariant u = uuidValue(file);
    auto out = std::make_shared<GhFileLinks>();
    QList<std::function<void(Next)>> list;
    if (folders) {
        list.append([this, s, u, out](Next next) {
            auto cursor = std::make_shared<GhUuid>();
            repeat(
                [this, s, u, out, cursor](int, More more) {
                    invoke(QStringLiteral("ReadNextFolderLink"), {s, u, uuidValue(*cursor), 0}, nullptr,
                           [out, cursor, more](const GhError &e, const QVariantList &r) {
                               const GhUuid folder = r.value(0).value<GhUuid>();
                               if (e || r.value(3).toInt() == -1 || folder.isNull()) {
                                   more(e, false);
                                   return;
                               }
                               out->folders.append({folder, {}});
                               *cursor = folder;
                               more({}, true);
                           });
                },
                [this, s, u, out, next](const GhError &e) {
                    if (e) {
                        next(e);
                        return;
                    }
                    sequence(int(out->folders.size()),
                             [this, s, u, out](int i, Next nextName) {
                                 invoke(QStringLiteral("GetLinkName"), {s, uuidValue(out->folders[i].folder), u}, nullptr,
                                        [out, i, nextName](const GhError &e2, const QVariantList &n) {
                                            if (!e2)
                                                out->folders[i].linkName = n.value(0).toString();
                                            nextName({});
                                        });
                             },
                             next);
                },
                kMaxListEntries);
        });
    }
    if (referencedBy) {
        list.append([this, s, u, out](Next next) {
            auto cursor = std::make_shared<GhUuid>();
            repeat(
                [this, s, u, out, cursor](int, More more) {
                    invoke(QStringLiteral("ReadNextFileLink"), {s, u, uuidValue(*cursor), 0, 0}, nullptr,
                           [out, cursor, more](const GhError &e, const QVariantList &r) {
                               // end: state -1, the id repeats the cursor (W§4.1)
                               if (e || r.value(3).toInt() == -1) {
                                   more(e, false);
                                   return;
                               }
                               const GhUuid id = r.value(0).value<GhUuid>();
                               if (id.isNull() || id == *cursor) {
                                   more(GhError::protocol(QStringLiteral("ReadNextFileLink did not advance")), false);
                                   return;
                               }
                               out->referencedBy.append(id);
                               *cursor = id;
                               more({}, true);
                           });
                },
                next, kMaxListEntries);
        });
    }
    if (references) {
        list.append([this, s, u, out](Next next) {
            repeat(
                [this, s, u, out](int index, More more) {
                    invoke(QStringLiteral("ReadNextReferenceID"), {s, u, index, 0, 0}, nullptr,
                           [out, more](const GhError &e, const QVariantList &r) {
                               if (e || r.value(2).toInt() == -1) {
                                   more(e, false);
                                   return;
                               }
                               out->references.append(r.value(0).value<GhUuid>());
                               more({}, true);
                           });
                },
                next, kMaxListEntries);
        });
    }
    stages(list, [out, cb](const GhError &e) { cb(e, e ? GhFileLinks{} : *out); });
}

void AssetServerClient::fileLinks(const GhUuid &file, QObject *ctx, Callback<GhFileLinks> cbIn)
{
    auto cb = guard<const GhError &, GhFileLinks>(ctx, std::move(cbIn));
    enqueueFileJob([this, file, cb](std::function<void()> finished) {
        const qint32 s = m_session;
        const QVariant u = uuidValue(file);
        auto done = [cb, finished](const GhError &e, const GhFileLinks &l) {
            finished();
            cb(e, l);
        };
        invoke(QStringLiteral("OpenFileRead"), {s, u}, nullptr, [=, this](const GhError &e, const QVariantList &v) {
            if (e || v.value(0).toInt() != 0) {
                done(e ? e : status("OpenFileRead", v), {});
                return;
            }
            readLinks(file, true, true, true, [=, this](const GhError &e2, GhFileLinks l) {
                invoke(QStringLiteral("CloseFile"), {s, u}, nullptr, [=](const GhError &ce, const QVariantList &) {
                    done(e2 ? e2 : ce, l);
                });
            });
        });
    });
}

void AssetServerClient::readAssetClosure(const GhUuid &root, QObject *ctx, Callback<QList<GhFileContent>> cbIn, int maxFiles)
{
    auto cb = guard<const GhError &, QList<GhFileContent>>(ctx, std::move(cbIn));
    enqueueFileJob([this, root, maxFiles, cb](std::function<void()> finished) {
        struct Walk {
            QList<GhUuid> queue;
            QSet<GhUuid> seen;
            QList<GhFileContent> files;
        };
        auto w = std::make_shared<Walk>();
        w->queue.append(root);
        w->seen.insert(root);
        repeat(
            [this, w, maxFiles](int, More more) {
                if (w->queue.isEmpty()) {
                    more({}, false);
                    return;
                }
                if (w->files.size() >= maxFiles) {
                    more(GhError::refused(QStringLiteral("more than %1 files in the closure").arg(maxFiles)), false);
                    return;
                }
                const GhUuid id = w->queue.takeFirst();
                GhReadOptions opt;
                opt.links = true;
                doReadFile(id, opt, [w, id, more](const GhError &e, GhFileContent c) {
                    if (e) {
                        more(w->files.isEmpty() ? e
                                                : GhError::protocol(QStringLiteral("referenced file %1: %2")
                                                                        .arg(idText(id), e.message())),
                             false);
                        return;
                    }
                    for (const GhUuid &r : c.references)
                        if (!w->seen.contains(r)) {
                            w->seen.insert(r);
                            w->queue.append(r);
                        }
                    w->files.append(std::move(c));
                    more({}, true);
                });
            },
            [w, cb, finished](const GhError &e) {
                finished();
                cb(e, e ? QList<GhFileContent>{} : w->files);
            });
    });
}

void AssetServerClient::fileChecksum(const GhUuid &file, QObject *ctx, Callback<quint64> cbIn)
{
    auto cb = guard<const GhError &, quint64>(ctx, std::move(cbIn));
    invoke(QStringLiteral("GetFileChecksum"), {m_session, uuidValue(file)}, nullptr, [cb](const GhError &e, const QVariantList &v) {
        const QVariantList q = v.value(0).toList();
        cb(e, quint64(quint32(q.value(0).toInt())) | quint64(quint32(q.value(1).toInt())) << 32);
    });
}

void AssetServerClient::originalChecksum(const GhUuid &file, QObject *ctx, Callback<QByteArray> cbIn)
{
    auto cb = guard<const GhError &, QByteArray>(ctx, std::move(cbIn));
    invoke(QStringLiteral("GetFileOriginalChecksum"), {m_session, uuidValue(file), QByteArray()}, nullptr,
           [cb](const GhError &e, const QVariantList &v) { cb(e, v.value(1).toByteArray()); });
}

void AssetServerClient::modifiedUser(const GhUuid &file, QObject *ctx, Callback<int> cbIn)
{
    auto cb = guard<const GhError &, int>(ctx, std::move(cbIn));
    invoke(QStringLiteral("GetModifiedUser"), {m_session, uuidValue(file)}, nullptr,
           [cb](const GhError &e, const QVariantList &v) { cb(e, v.value(0).toInt()); });
}

void AssetServerClient::referencedByCounts(const QList<GhUuid> &files, QObject *ctx, Callback<QList<int>> cbIn)
{
    auto cb = guard<const GhError &, QList<int>>(ctx, std::move(cbIn));
    QByteArray ids;
    for (const GhUuid &f : files)
        ids += f.wire();
    const int n = int(files.size());
    // One field bit plus 0x10000, as probed (W§3.3, vector 135).
    invoke(QStringLiteral("GetSelectedFilePool"), {m_session, n, 16 * n, 0x8000 | 0x10000, QString(), 0, ids}, nullptr,
           [files, cb](const GhError &e, const QVariantList &v) {
               if (e) {
                   cb(e, {});
                   return;
               }
               bool ok = false;
               const auto recs = parseFieldValueRecords(v.value(2).toByteArray(), v.value(0).toInt(), &ok);
               QHash<GhUuid, int> byId;
               for (const FieldValueRecord &r : recs)
                   byId.insert(r.id, int(r.value));
               QList<int> out;
               for (const GhUuid &f : files)
                   out.append(byId.value(f, -1));
               cb(ok ? GhError{} : GhError::protocol(QStringLiteral("unexpected field records")), out);
           });
}

void AssetServerClient::objectTypes(QObject *ctx, Callback<QList<GhObjectType>> cbIn)
{
    auto cb = guard<const GhError &, QList<GhObjectType>>(ctx, std::move(cbIn));
    auto out = std::make_shared<QList<GhObjectType>>();
    auto prev = std::make_shared<int>(0);
    const qint32 s = m_session;
    repeat(
        [this, s, out, prev](int, More more) {
            invoke(QStringLiteral("GetNextObjectTypeID"), {s, *prev}, nullptr, [out, prev, more](const GhError &e, const QVariantList &v) {
                const int id = v.value(0).toInt();
                if (e || id == -1 || id == *prev || id <= 0) {
                    more(e, false);
                    return;
                }
                out->append(GhObjectType{id, {}});
                *prev = id;
                more({}, true);
            });
        },
        [this, s, out, cb](const GhError &e) {
            if (e) {
                cb(e, {});
                return;
            }
            sequence(int(out->size()),
                     [this, s, out](int i, Next next) {
                         invoke(QStringLiteral("GetObjectTypeName"), {s, (*out)[i].id}, nullptr,
                                [out, i, next](const GhError &e2, const QVariantList &n) {
                                    if (!e2)
                                        (*out)[i].name = n.value(0).toString();
                                    next(e2);
                                });
                     },
                     [out, cb](const GhError &e2) { cb(e2, *out); });
        },
        4096);
}

void AssetServerClient::objectTypeId(const QString &name, QObject *ctx, Callback<int> cbIn)
{
    auto cb = guard<const GhError &, int>(ctx, std::move(cbIn));
    invoke(QStringLiteral("ExistObjectTypeName"), {m_session, name}, nullptr,
           [cb](const GhError &e, const QVariantList &v) { cb(e, e ? 0 : v.value(0).toInt()); });
}

void AssetServerClient::ensureObjectType(const QString &name, QObject *ctx, Callback<int> cbIn)
{
    auto cb = guard<const GhError &, int>(ctx, std::move(cbIn));
    const qint32 s = m_session;
    // P§8.8: the name first; unknown -> AddObjectType(0 = allocate), then the name again.
    objectTypeId(name, nullptr, [this, s, name, cb](const GhError &e, int id) {
        if (e || id > 0) {
            cb(e, id);
            return;
        }
        invoke(QStringLiteral("AddObjectType"), {s, 0, name, false}, nullptr, [this, name, cb](const GhError &e2, const QVariantList &) {
            if (e2) {
                cb(e2, 0);
                return;
            }
            objectTypeId(name, nullptr, [name, cb](const GhError &e3, int id3) {
                if (!e3 && id3 <= 0) {
                    cb(GhError::refused(QStringLiteral("the server did not register the object type %1").arg(name)), 0);
                    return;
                }
                cb(e3, id3);
            });
        });
    });
}

// --- writing (W§5) ------------------------------------------------------------------------

// Attributes, fragments and references of a file this session opened for
// writing (W§5.2 steps 5–7).
void AssetServerClient::writeContent(const GhUuid &file, const GhFileWrite &content, Done cb)
{
    const qint32 s = m_session;
    const QVariant u = uuidValue(file);
    auto c = std::make_shared<GhFileWrite>(content);
    // What an archive import restores besides the content (GhFileMeta), on the
    // open file. A refusal does not stop the write: the file is stored with
    // what the server gave it.
    auto meta = std::make_shared<QList<QPair<QString, QVariantList>>>();
    // The order of Viz Artist's import: SetOwner puts the access mask back to
    // 0x0FFF on a Graphic Hub, so SetAccess is the last one (W§12a).
    if (c->meta.owner > 0)
        meta->append({QStringLiteral("SetOwner"), {s, u, c->meta.owner}});
    if (c->meta.created)
        meta->append({QStringLiteral("SetDate"), {s, u, 0, qint32(c->meta.created)}});
    if (c->meta.modified)
        meta->append({QStringLiteral("SetDate"), {s, u, 1, qint32(c->meta.modified)}});
    if (c->meta.access >= 0)
        meta->append({QStringLiteral("SetAccess"), {s, u, c->meta.access}});
    stages(
        {
            [this, meta](Next next) {
                sequence(int(meta->size()),
                         [this, meta](int i, Next nextCall) {
                             const QString op = meta->at(i).first;
                             invoke(op, meta->at(i).second, nullptr, [op, nextCall](const GhError &e, const QVariantList &) {
                                 if (e)
                                     qCWarning(lcGh) << op << "of an imported file refused:" << e.message();
                                 nextCall({});
                             });
                         },
                         next);
            },
            [this, s, u, c](Next next) {
                sequence(int(c->units.size()),
                         [this, s, u, c](int i, Next nextUnit) {
                             const GhUnit &unit = c->units[i];
                             sequence(int(unit.attributes.size()),
                                      [this, s, u, c, i](int k, Next nextAttr) {
                                          invoke(QStringLiteral("WriteAttribute"), {s, u, i, k, c->units[i].attributes[k]}, nullptr,
                                                 [nextAttr](const GhError &e, const QVariantList &v) {
                                                     nextAttr(e ? e : status("WriteAttribute", v));
                                                 });
                                      },
                                      nextUnit);
                         },
                         next);
            },
            [this, s, u, c](Next next) {
                // Empty units get no call at all (W§5.2 step 6).
                sequence(int(c->units.size()),
                         [this, s, u, c](int i, Next nextUnit) {
                             const GhUnit &unit = c->units[i];
                             sequence(unit.fragmentCount(),
                                      [this, s, u, c, i](int f, Next nextFrag) {
                                          const GhUnit &un = c->units[i];
                                          const QByteArray piece = un.bytes.mid(qsizetype(f) * kFragmentSize, kFragmentSize);
                                          invoke(QStringLiteral("WriteFileData"),
                                                 {s, u, i, f, int(piece.size()), un.framed, piece}, nullptr,
                                                 [nextFrag](const GhError &e, const QVariantList &v) {
                                                     nextFrag(e ? e : status("WriteFileData", v));
                                                 });
                                      },
                                      nextUnit);
                         },
                         next);
            },
            [this, s, u, c](Next next) {
                // In link-list-2 order: the order defines the reference indices (W§4.3).
                sequence(int(c->references.size()),
                         [this, s, u, c](int i, Next nextRef) {
                             invoke(QStringLiteral("WriteFileReference"), {s, u, uuidValue(c->references[i])}, nullptr,
                                    [nextRef](const GhError &e, const QVariantList &v) {
                                        nextRef(e ? e : status("WriteFileReference", v));
                                    });
                         },
                         next);
            },
        },
        cb);
}

void AssetServerClient::createFile(const GhNewFile &file, QObject *ctx, Callback<GhUuid> cbIn)
{
    auto cb = guard<const GhError &, GhUuid>(ctx, std::move(cbIn));
    enqueueFileJob([this, file, cb](std::function<void()> finished) {
        doCreateFile(file, [cb, finished](const GhError &e, GhUuid id) {
            finished();
            cb(e, id);
        });
    });
}

void AssetServerClient::doCreateFile(const GhNewFile &fileIn, Callback<GhUuid> cb)
{
    QString why;
    GhError bad;
    if (fileIn.folder.isNull())
        bad = GhError::refused(QStringLiteral("no folder"));
    else if (!fileIn.restored && !fileIn.engineName && !isValidName(fileIn.name, &why))
        bad = GhError::refused(why);
    else if (fileIn.type <= 0)
        bad = GhError::refused(QStringLiteral("no object type"));
    else if (fileIn.keywords.size() > kMaxKeywords)
        bad = GhError::refused(QStringLiteral("more than %1 keywords").arg(kMaxKeywords));
    else
        bad = validateContent(fileIn.content);
    if (bad) {
        QTimer::singleShot(0, this, [cb, bad] { cb(bad, {}); });
        return;
    }
    auto file = std::make_shared<GhNewFile>(fileIn);
    if (file->id.isNull())
        file->id = GhUuid::createRandom();
    const qint32 s = m_session;
    const QVariant u = uuidValue(file->id);
    const QVariant folder = uuidValue(file->folder);

    // 1. existence check (CantGetID = free), 2. the type exists (W§5.2).
    invoke(QStringLiteral("GetFileID"), {s, folder, file->name, file->type}, nullptr, [=, this](const GhError &e, const QVariantList &) {
        if (!e) {
            cb(GhError::refused(QStringLiteral("a file named \"%1\" already exists in that folder").arg(file->name)), {});
            return;
        }
        if (!e.is("CantGetID")) {
            cb(e, {});
            return;
        }
        invoke(QStringLiteral("ExistObjectTypeID"), {s, file->type}, nullptr, [=, this](const GhError &e2, const QVariantList &t) {
            if (e2 || !t.value(0).toBool()) {
                cb(e2 ? e2 : GhError::refused(QStringLiteral("object type %1 does not exist on this hub").arg(file->type)), {});
                return;
            }
            QVariantList kw = zeroKeywords();
            for (int i = 0; i < file->keywords.size(); ++i)
                kw[i] = file->keywords[i];
            const QVariantList args{s,
                                    u,
                                    folder,
                                    file->type,
                                    file->name,
                                    file->rights,
                                    int(file->keywords.size()),
                                    QVariant(kw),
                                    QVariant(qword(0, 0)), // the hub computes the checksum (W§2)
                                    int(file->content.units.size()),
                                    file->content.maxAttributes()};
            invoke(QStringLiteral("OpenFileCreate"), args, nullptr, [=, this](const GhError &e3, const QVariantList &o) {
                if (e3) {
                    cb(e3, {});
                    return;
                }
                if (o.value(0).value<GhUuid>() != file->id)
                    qCWarning(lcGh) << "OpenFileCreate returned" << o.value(0).value<GhUuid>().toEngineString()
                                    << "for" << file->id.toEngineString();
                writeContent(file->id, file->content, [=, this](const GhError &e4) {
                    invoke(QStringLiteral("CloseFile"), {s, u}, nullptr, [=, this](const GhError &e5, const QVariantList &) {
                        const GhError err = e4 ? e4 : e5;
                        if (!err) {
                            sendUpdateInFolder(file->folder, Update::FileAdded);
                            cb({}, file->id);
                            return;
                        }
                        // Abort: our own new file, linked once, used by nobody;
                        // removing its only link deletes it (W§7.1).
                        qCWarning(lcGh) << "create of" << file->name << "failed:" << err.message() << "- removing it again";
                        invoke(QStringLiteral("RemoveFolderLink"), {s, u, folder}, nullptr,
                               [file, err, cb](const GhError &e6, const QVariantList &) {
                                   GhError out = err;
                                   out.reason += e6 ? QStringLiteral(" (the partial file %1 could not be removed: %2)")
                                                          .arg(idText(file->id), e6.message())
                                                    : QStringLiteral(" (the partial file was removed)");
                                   cb(out, {});
                               });
                    });
                });
            });
        });
    });
}

void AssetServerClient::overwriteFile(const GhUuid &file, const GhFileWrite &content, const GhVersionUpdate &version,
                                      QObject *ctx, Done cbIn)
{
    auto cb = guard<const GhError &>(ctx, std::move(cbIn));
    enqueueFileJob([this, file, content, version, cb](std::function<void()> finished) {
        doOverwrite(file, content, version, [cb, finished](const GhError &e) {
            finished();
            cb(e);
        });
    });
}

void AssetServerClient::readVersionUnit(const GhUuid &file, Callback<QByteArray> cb)
{
    // Only the VERSION unit: find it by name, newest units last (V§5.2).
    const qint32 s = m_session;
    const QVariant u = uuidValue(file);
    invoke(QStringLiteral("OpenFileRead"), {s, u}, nullptr, [=, this](const GhError &e, const QVariantList &v) {
        if (e || v.value(0).toInt() != 0) {
            cb(e ? e : status("OpenFileRead", v), {});
            return;
        }
        auto bytes = std::make_shared<QByteArray>();
        auto index = std::make_shared<int>(-1);
        auto count = std::make_shared<int>(0);
        stages(
            {
                [this, s, u, count](Next next) {
                    invoke(QStringLiteral("GetFileUnitCount"), {s, u}, nullptr, [count, next](const GhError &e2, const QVariantList &n) {
                        *count = qBound(0, n.value(0).toInt(), kMaxUnits);
                        next(e2);
                    });
                },
                [this, s, u, count, index](Next next) {
                    repeat(
                        [this, s, u, count, index](int k, More more) {
                            const int i = *count - 1 - k;
                            if (i < 0) {
                                more({}, false);
                                return;
                            }
                            invoke(QStringLiteral("GetAttribute"), {s, u, i, 0}, nullptr,
                                   [index, i, more](const GhError &e2, const QVariantList &t) {
                                       if (e2) {
                                           more(e2, false);
                                           return;
                                       }
                                       if (t.value(0).toString() == QLatin1String("VERSION")) {
                                           *index = i;
                                           more({}, false);
                                           return;
                                       }
                                       more({}, true);
                                   });
                        },
                        next, kMaxUnits + 1);
                },
                [this, s, u, index, bytes](Next next) {
                    if (*index < 0) {
                        next({});
                        return;
                    }
                    repeat(
                        [this, s, u, index, bytes](int frag, More more) {
                            invoke(QStringLiteral("ReadFileData"), {s, u, *index, frag, QByteArray()}, nullptr,
                                   [bytes, more](const GhError &e2, const QVariantList &d) {
                                       const int ret = d.value(0).toInt();
                                       if (e2 || ret == kNoFragment) {
                                           more(e2, false);
                                           return;
                                       }
                                       if (ret != 0) {
                                           more(status("ReadFileData", d), false);
                                           return;
                                       }
                                       *bytes += d.value(4).toByteArray();
                                       more({}, true);
                                   });
                        },
                        next);
                },
            },
            [this, s, u, bytes, cb](const GhError &e2) {
                invoke(QStringLiteral("CloseFile"), {s, u}, nullptr, [bytes, cb, e2](const GhError &ce, const QVariantList &) {
                    cb(e2 ? e2 : ce, *bytes);
                });
            });
    });
}

void AssetServerClient::doOverwrite(const GhUuid &file, const GhFileWrite &contentIn, const GhVersionUpdate &version, Done cb)
{
    GhError bad = validateContent(contentIn);
    int versionIndex = -1;
    for (const GhUnit &u : contentIn.units)
        if (u.isVersion())
            versionIndex = u.index;
    if (!bad && version && versionIndex < 0)
        bad = GhError::refused(QStringLiteral("the new units have no VERSION unit"));
    if (file.isNull())
        bad = GhError::refused(QStringLiteral("no file"));
    if (bad) {
        QTimer::singleShot(0, this, [cb, bad] { cb(bad); });
        return;
    }
    const qint32 s = m_session;
    const QVariant u = uuidValue(file);
    auto content = std::make_shared<GhFileWrite>(contentIn);
    auto tookLock = std::make_shared<bool>(false);

    // Releases a lock taken only for this write, then reports.
    auto finish = [this, s, u, file, tookLock, cb](const GhError &e) {
        if (!*tookLock) {
            cb(e);
            return;
        }
        invoke(QStringLiteral("UnlockFileID"), {s, u}, nullptr, [this, file, e, cb](const GhError &ue, const QVariantList &) {
            if (ue)
                qCWarning(lcGh) << "UnlockFileID after the write:" << ue.message();
            else {
                m_ownLocks.remove(file);
                sendUpdateInFile(file, Update::LockChanged);
            }
            cb(e);
        });
    };

    // One complete write: OpenFileTruncate … CloseFile (W§5.3 steps 3–5).
    auto attempt = std::make_shared<std::function<void(int, Next)>>();
    std::weak_ptr<std::function<void(int, Next)>> weakAttempt = attempt;
    *attempt = [this, s, u, file, content, weakAttempt](int n, Next done) {
        const QVariantList args{s, u, QVariant(qword(0, 0)), int(content->units.size()), content->maxAttributes()};
        invoke(QStringLiteral("OpenFileTruncate"), args, nullptr, [=, this](const GhError &e, const QVariantList &v) {
            if (e || v.value(0).toInt() != 0) {
                done(e ? e : status("OpenFileTruncate", v)); // AccessDenied etc.: nothing changed
                return;
            }
            writeContent(file, *content, [=, this](const GhError &e2) {
                invoke(QStringLiteral("CloseFile"), {s, u}, nullptr, [=](const GhError &e3, const QVariantList &) {
                    const GhError err = e2 ? e2 : e3;
                    const bool transport = err.kind == GhError::Transport || err.kind == GhError::NotConnected;
                    auto again = weakAttempt.lock();
                    if (err && n == 0 && !transport && again) {
                        // The units written so far stay; repeat the whole write (W§5.3).
                        qCWarning(lcGh) << "overwrite of" << file.toEngineString() << "failed:" << err.message() << "- retrying";
                        (*again)(1, done);
                        return;
                    }
                    if (err)
                        done(GhError::protocol(QStringLiteral("%1; the stored file %2 is incomplete until it is written again")
                                                   .arg(err.message(), idText(file))));
                    else
                        done({});
                });
            });
        });
    };

    stages(
        {
            [this, s, u, file, tookLock](Next next) {
                // W§5.3 step 1: write only under this session's own lock.
                if (m_ownLocks.contains(file)) {
                    next({});
                    return;
                }
                invoke(QStringLiteral("LockFileID"), {s, u}, nullptr, [this, file, tookLock, next](const GhError &e, const QVariantList &v) {
                    if (!e && v.value(0).toInt() == 0) {
                        *tookLock = true;
                        m_ownLocks.insert(file);
                        sendUpdateInFile(file, Update::LockChanged);
                    }
                    next(e ? e : status("LockFileID", v));
                });
            },
            [this, file, content, version, versionIndex](Next next) {
                if (!version) {
                    next({});
                    return;
                }
                readVersionUnit(file, [content, version, versionIndex, next](const GhError &e, QByteArray stored) {
                    if (e) {
                        next(e);
                        return;
                    }
                    GhUnit &vu = content->units[versionIndex];
                    vu.bytes = version(stored);
                    vu.framed = false;
                    next(vu.bytes.isEmpty() ? GhError::refused(QStringLiteral("no VERSION unit could be made")) : GhError{});
                });
            },
            [attempt](Next next) { (*attempt)(0, next); },
        },
        [this, file, finish, attempt](const GhError &e) {
            if (!e)
                sendUpdateInFile(file, Update::FileOverwritten);
            finish(e);
        });
}

// --- locks (W§6) ------------------------------------------------------------------------------

void AssetServerClient::lockFile(const GhUuid &file, QObject *ctx, Done cbIn)
{
    auto cb = guard<const GhError &>(ctx, std::move(cbIn));
    invoke(QStringLiteral("LockFileID"), {m_session, uuidValue(file)}, nullptr, [this, file, cb](const GhError &e, const QVariantList &v) {
        const GhError err = e ? e : status("LockFileID", v);
        if (!err) {
            m_ownLocks.insert(file);
            sendUpdateInFile(file, Update::LockChanged);
        }
        cb(err);
    });
}

void AssetServerClient::iterateOwnLocks(Callback<QList<GhUuid>> cb)
{
    auto out = std::make_shared<QList<GhUuid>>();
    auto cursor = std::make_shared<GhUuid>();
    const qint32 s = m_session;
    repeat(
        [this, s, out, cursor](int, More more) {
            invoke(QStringLiteral("GetNextLockFileID"), {s, uuidValue(*cursor), 0}, nullptr,
                   [out, cursor, more](const GhError &e, const QVariantList &v) {
                       const GhUuid id = v.value(0).value<GhUuid>();
                       if (e || v.value(2).toInt() == -1 || id.isNull()) {
                           more(e, false);
                           return;
                       }
                       if (id == *cursor || out->contains(id)) {
                           more(GhError::protocol(QStringLiteral("GetNextLockFileID did not advance")), false);
                           return;
                       }
                       out->append(id);
                       *cursor = id;
                       more({}, true);
                   });
        },
        [out, cb](const GhError &e) { cb(e, *out); }, kMaxListEntries);
}

void AssetServerClient::listOwnLocks(QObject *ctx, Callback<QList<GhUuid>> cbIn)
{
    iterateOwnLocks(guard<const GhError &, QList<GhUuid>>(ctx, std::move(cbIn)));
}

void AssetServerClient::unlockFile(const GhUuid &file, QObject *ctx, Done cbIn)
{
    auto cb = guard<const GhError &>(ctx, std::move(cbIn));
    // W§6.2: the hub lets any session unlock; we only release our own locks.
    if (!m_ownLocks.contains(file)) {
        QTimer::singleShot(0, this, [cb, file] {
            cb(GhError::refused(QStringLiteral("%1 is not locked by this session; another session's lock is never released")
                                    .arg(idText(file))));
        });
        return;
    }
    iterateOwnLocks([this, file, cb](const GhError &e, QList<GhUuid> hubLocks) {
        if (e) {
            cb(e);
            return;
        }
        if (!hubLocks.contains(file)) {
            // Lost (e.g. released by someone else); whoever holds it now keeps it.
            m_ownLocks.remove(file);
            cb(GhError::refused(QStringLiteral("this session no longer holds the lock of %1").arg(idText(file))));
            return;
        }
        invoke(QStringLiteral("UnlockFileID"), {m_session, uuidValue(file)}, nullptr, [this, file, cb](const GhError &e2, const QVariantList &v) {
            const GhError err = e2 ? e2 : status("UnlockFileID", v);
            if (!err) {
                m_ownLocks.remove(file);
                sendUpdateInFile(file, Update::LockChanged);
            }
            cb(err);
        });
    });
}

// --- links and deletes (W§4.2, §7) ------------------------------------------------------------

void AssetServerClient::linkFile(const GhUuid &file, const GhUuid &folder, const QString &linkName, QObject *ctx, Done cbIn,
                                 bool asStored)
{
    auto cb = guard<const GhError &>(ctx, std::move(cbIn));
    QString why;
    if (!asStored && !isValidName(linkName, &why)) {
        QTimer::singleShot(0, this, [cb, why] { cb(GhError::refused(why)); });
        return;
    }
    const qint32 s = m_session;
    invoke(QStringLiteral("GetLinkName"), {s, uuidValue(folder), uuidValue(file)}, nullptr,
           [=, this](const GhError &e, const QVariantList &) {
               if (!e) {
                   cb(GhError::refused(QStringLiteral("the file is already linked in that folder")));
                   return;
               }
               invoke(QStringLiteral("WriteFolderLink"), {s, uuidValue(file), uuidValue(folder), linkName}, nullptr,
                      [this, folder, cb](const GhError &e2, const QVariantList &v) {
                          const GhError err = e2 ? e2 : status("WriteFolderLink", v);
                          if (!err)
                              sendUpdateInFolder(folder, Update::FileAdded);
                          cb(err);
                      });
           });
}

void AssetServerClient::inspectFile(const GhUuid &file, const QSet<GhUuid> &ownLocks, Callback<FileState> cb)
{
    const qint32 s = m_session;
    const QVariant u = uuidValue(file);
    auto st = std::make_shared<FileState>();
    st->id = file;
    stages(
        {
            [this, s, u, st](Next next) {
                invoke(QStringLiteral("GetName"), {s, u}, nullptr, [st, next](const GhError &e, const QVariantList &v) {
                    st->name = v.value(0).toString();
                    next(e);
                });
            },
            [this, s, u, file, st](Next next) {
                invoke(QStringLiteral("OpenFileRead"), {s, u}, nullptr, [=, this](const GhError &e, const QVariantList &v) {
                    if (e || v.value(0).toInt() != 0) {
                        next(e ? e : status("OpenFileRead", v));
                        return;
                    }
                    readLinks(file, true, true, true, [=, this](const GhError &e2, GhFileLinks l) {
                        st->links = l;
                        invoke(QStringLiteral("CloseFile"), {s, u}, nullptr,
                               [e2, next](const GhError &ce, const QVariantList &) { next(e2 ? e2 : ce); });
                    });
                });
            },
            [this, s, u, st](Next next) {
                invoke(QStringLiteral("GetLockingUserID"), {s, u}, nullptr, [st, next](const GhError &e, const QVariantList &v) {
                    st->lockedBy = v.value(0).toInt();
                    next(e);
                });
            },
            [this, s, u, st](Next next) {
                invoke(QStringLiteral("GetCheckedOutBy"), {s, u}, nullptr, [st, next](const GhError &e, const QVariantList &v) {
                    st->checkedOutBy = v.value(0).toInt();
                    next(e);
                });
            },
        },
        [st, ownLocks, cb](const GhError &e) {
            st->lockedByOther = st->lockedBy != 0 && !ownLocks.contains(st->id);
            cb(e, *st);
        });
}

void AssetServerClient::planDelete(const GhUuid &folder, const GhUuid &file, const GhDeleteOptions &options, QObject *ctx,
                                   Callback<GhDeletePlan> cbIn)
{
    auto cb = guard<const GhError &, GhDeletePlan>(ctx, std::move(cbIn));
    enqueueFileJob([this, folder, file, options, cb](std::function<void()> finished) {
        doPlanDelete(folder, file, options, [cb, finished](const GhError &e, GhDeletePlan p) {
            finished();
            cb(e, std::move(p));
        });
    });
}

void AssetServerClient::doPlanDelete(const GhUuid &folder, const GhUuid &file, const GhDeleteOptions &options,
                                     Callback<GhDeletePlan> cb)
{
    struct Work {
        QSet<GhUuid> own;
        QHash<GhUuid, FileState> states;
        QList<GhUuid> order; // root, then references breadth first
    };
    auto w = std::make_shared<Work>();
    iterateOwnLocks([=, this](const GhError &e, QList<GhUuid> own) {
        if (e) {
            cb(e, {});
            return;
        }
        w->own = QSet<GhUuid>(own.begin(), own.end());
        // W§7.2 steps 1–3 for the file, and (for "delete references") for
        // everything it uses, transitively; only reads.
        auto queue = std::make_shared<QList<GhUuid>>(QList<GhUuid>{file});
        repeat(
            [this, w, queue, options](int, More more) {
                if (queue->isEmpty()) {
                    more({}, false);
                    return;
                }
                const GhUuid id = queue->takeFirst();
                inspectFile(id, w->own, [w, queue, id, options, more](const GhError &e2, FileState st) {
                    if (e2) {
                        more(w->order.isEmpty() ? e2 : GhError::protocol(QStringLiteral("%1: %2").arg(idText(id), e2.message())),
                             false);
                        return;
                    }
                    w->states.insert(id, st);
                    w->order.append(id);
                    if (options.references)
                        for (const GhUuid &r : st.links.references)
                            if (!w->states.contains(r) && !queue->contains(r))
                                queue->append(r);
                    more({}, true);
                });
            },
            [w, folder, file, options, cb](const GhError &e2) {
                if (e2) {
                    cb(e2, {});
                    return;
                }
                GhDeletePlan plan;
                plan.root = file;
                const FileState &root = w->states[file];
                QList<GhUuid> rootFolders;
                for (const GhFolderLink &l : root.links.folders)
                    rootFolders.append(l.folder);
                if (!root.links.referencedBy.isEmpty()) {
                    plan.usedBy = root.links.referencedBy;
                    QStringList names;
                    for (const GhUuid &r : root.links.referencedBy)
                        names << idText(r);
                    plan.refusals << QStringLiteral("\"%1\" is used by %2 file(s): %3")
                                         .arg(root.name)
                                         .arg(root.links.referencedBy.size())
                                         .arg(names.join(QStringLiteral(", ")));
                }
                if (root.lockedByOther)
                    plan.refusals << QStringLiteral("\"%1\" is locked by another session (user %2)").arg(root.name).arg(root.lockedBy);
                if (root.checkedOutBy != 0)
                    plan.refusals << QStringLiteral("\"%1\" is checked out (user %2)").arg(root.name).arg(root.checkedOutBy);
                if (!rootFolders.contains(folder))
                    plan.refusals << QStringLiteral("\"%1\" is not linked in that folder").arg(root.name);
                // The file's own links: the selected folder last.
                QList<GhUuid> links{folder};
                if (options.allLinks) {
                    links.clear();
                    for (const GhUuid &f : rootFolders)
                        if (f != folder)
                            links.append(f);
                    links.append(folder);
                }
                const bool rootGoes = links.size() >= rootFolders.size();
                for (int i = 0; i < links.size(); ++i)
                    plan.steps.append({file, links[i], root.name, rootGoes && i == links.size() - 1});
                if (rootGoes)
                    plan.files.append(file);

                // Delete references: a used file goes only when every file that
                // uses it goes too, it is not locked or checked out, and all its
                // links lie inside the selection (W§7.2). Repeat until stable.
                if (options.references && rootGoes) {
                    QSet<GhUuid> planned{file};
                    QList<GhUuid> candidates;
                    for (const GhUuid &r : root.links.references)
                        if (!candidates.contains(r) && r != file)
                            candidates.append(r);
                    QHash<GhUuid, QString> keptWhy;
                    bool changed = true;
                    while (changed) {
                        changed = false;
                        for (int ci = 0; ci < candidates.size(); ++ci) { // grows while iterating
                            const GhUuid c = candidates[ci];
                            if (planned.contains(c) || keptWhy.contains(c))
                                continue;
                            const FileState &st = w->states[c];
                            if (st.lockedBy != 0) {
                                keptWhy.insert(c, QStringLiteral("locked"));
                                continue;
                            }
                            if (st.checkedOutBy != 0) {
                                keptWhy.insert(c, QStringLiteral("checked out"));
                                continue;
                            }
                            bool inside = !st.links.folders.isEmpty();
                            for (const GhFolderLink &l : st.links.folders)
                                inside = inside && options.folderAllowed && options.folderAllowed(l.folder);
                            if (!inside) {
                                keptWhy.insert(c, QStringLiteral("linked outside the selection"));
                                continue;
                            }
                            bool unused = true;
                            for (const GhUuid &by : st.links.referencedBy)
                                unused = unused && planned.contains(by);
                            if (!unused)
                                continue; // may become deletable once its users are planned
                            planned.insert(c);
                            changed = true;
                            for (int i = 0; i < st.links.folders.size(); ++i)
                                plan.steps.append({c, st.links.folders[i].folder, st.name, i == st.links.folders.size() - 1});
                            plan.files.append(c);
                            for (const GhUuid &r : st.links.references)
                                if (!candidates.contains(r) && !planned.contains(r))
                                    candidates.append(r);
                        }
                    }
                    for (const GhUuid &c : std::as_const(candidates))
                        if (!planned.contains(c))
                            plan.kept << QStringLiteral("%1 \"%2\": %3")
                                             .arg(idText(c), w->states.value(c).name,
                                                  keptWhy.value(c, QStringLiteral("still used by other files")));
                }
                cb({}, plan);
            },
            1000);
    });
}

void AssetServerClient::executeDelete(const GhDeletePlan &plan, QObject *ctx, Callback<GhDeleteResult> cbIn)
{
    auto cb = guard<const GhError &, GhDeleteResult>(ctx, std::move(cbIn));
    enqueueFileJob([this, plan, cb](std::function<void()> finished) {
        doExecuteDelete(plan, [cb, finished](const GhError &e, GhDeleteResult r) {
            finished();
            cb(e, std::move(r));
        });
    });
}

void AssetServerClient::doExecuteDelete(const GhDeletePlan &plan, Callback<GhDeleteResult> cb)
{
    if (!plan.ok()) {
        const GhError e = GhError::refused(plan.refusals.isEmpty() ? QStringLiteral("nothing to delete")
                                                                   : plan.refusals.join(QStringLiteral("; ")));
        QTimer::singleShot(0, this, [cb, e] { cb(e, {}); });
        return;
    }
    auto result = std::make_shared<GhDeleteResult>();
    auto p = std::make_shared<GhDeletePlan>(plan);
    iterateOwnLocks([=, this](const GhError &e, QList<GhUuid> ownList) {
        if (e) {
            cb(e, {});
            return;
        }
        const QSet<GhUuid> own(ownList.begin(), ownList.end());
        const qint32 s = m_session;
        sequence(
            int(p->steps.size()),
            [this, s, p, own, result](int i, Next next) {
                const GhDeletePlan::Step step = p->steps[i];
                auto remove = [this, s, step, result, next] {
                    invoke(QStringLiteral("RemoveFolderLink"), {s, uuidValue(step.file), uuidValue(step.folder)}, nullptr,
                           [this, step, result, next](const GhError &e2, const QVariantList &v) {
                               if (e2) {
                                   next(e2);
                                   return;
                               }
                               // 0: other links remain; 1: that was the last link, the file is gone (W§7.1)
                               ++result->linksRemoved;
                               if (v.value(0).toInt() == 1)
                                   result->deleted.append(step.file);
                               sendUpdateInFolder(step.folder, Update::FileRemoved);
                               sendUpdateInFile(step.file, Update::FileDeleted);
                               next({});
                           });
                };
                if (i > 0 && p->steps[i - 1].file == step.file) {
                    remove();
                    return;
                }
                // First link of a file: check again right before (W§7.2).
                inspectFile(step.file, own, [p, step, remove, next](const GhError &e2, FileState st) {
                    if (e2) {
                        next(e2);
                        return;
                    }
                    if (!st.links.referencedBy.isEmpty())
                        next(GhError::refused(QStringLiteral("\"%1\" is now used by %2 file(s)").arg(st.name).arg(st.links.referencedBy.size())));
                    else if (st.lockedByOther || (step.file != p->root && st.lockedBy != 0))
                        next(GhError::refused(QStringLiteral("\"%1\" is now locked").arg(st.name)));
                    else if (st.checkedOutBy != 0)
                        next(GhError::refused(QStringLiteral("\"%1\" is now checked out").arg(st.name)));
                    else
                        remove();
                });
            },
            [result, cb](const GhError &e2) { cb(e2, *result); });
    });
}

void AssetServerClient::deleteFileGuarded(const GhUuid &folder, const GhUuid &file, const GhDeleteOptions &options,
                                          QObject *ctx, Callback<GhDeleteResult> cbIn)
{
    auto cb = guard<const GhError &, GhDeleteResult>(ctx, std::move(cbIn));
    enqueueFileJob([this, folder, file, options, cb](std::function<void()> finished) {
        doPlanDelete(folder, file, options, [this, cb, finished](const GhError &e, GhDeletePlan plan) {
            if (e) {
                finished();
                cb(e, {});
                return;
            }
            doExecuteDelete(plan, [cb, finished](const GhError &e2, GhDeleteResult r) {
                finished();
                cb(e2, std::move(r));
            });
        });
    });
}

void AssetServerClient::killFileGuarded(const GhUuid &file, QObject *ctx, Done cbIn)
{
    auto cb = guard<const GhError &>(ctx, std::move(cbIn));
    enqueueFileJob([this, file, cb](std::function<void()> finished) {
        auto done = [cb, finished](const GhError &e) {
            finished();
            cb(e);
        };
        iterateOwnLocks([this, file, done](const GhError &e, QList<GhUuid> ownList) {
            if (e) {
                done(e);
                return;
            }
            inspectFile(file, QSet<GhUuid>(ownList.begin(), ownList.end()), [this, file, done](const GhError &e2, FileState st) {
                if (e2) {
                    done(e2);
                    return;
                }
                // KillFile ignores links and users (W§7.1): refuse anything in use.
                if (!st.links.referencedBy.isEmpty()) {
                    done(GhError::refused(QStringLiteral("\"%1\" is used by %2 file(s)").arg(st.name).arg(st.links.referencedBy.size())));
                    return;
                }
                if (st.lockedByOther || st.checkedOutBy != 0) {
                    done(GhError::refused(QStringLiteral("\"%1\" is locked or checked out").arg(st.name)));
                    return;
                }
                invoke(QStringLiteral("KillFile"), {m_session, uuidValue(file)}, nullptr,
                       [this, file, st, done](const GhError &e3, const QVariantList &v) {
                           const GhError err = e3 ? e3 : status("KillFile", v);
                           if (!err) {
                               for (const GhFolderLink &l : st.links.folders)
                                   sendUpdateInFolder(l.folder, Update::FileRemoved);
                               sendUpdateInFile(file, Update::FileDeleted);
                           }
                           done(err);
                       });
            });
        });
    });
}

// --- keywords (W§8) ----------------------------------------------------------------------------

void AssetServerClient::notifyKeywords(int id)
{
    // W§8 [I]: so that other clients reload the list; the `what` codes are
    // unknown (QUESTIONS.md G-K1), 0 as for the user collection.
    invoke(QStringLiteral("SendUpdateInKeywordCollection"), {m_session, id, 0, true}, nullptr,
           [](const GhError &e, const QVariantList &) {
               if (e)
                   qCInfo(lcGh) << "SendUpdateInKeywordCollection:" << e.message() << "(tolerated)";
           });
}

void AssetServerClient::listKeywords(QObject *ctx, Callback<QList<GhKeyword>> cbIn)
{
    auto cb = guard<const GhError &, QList<GhKeyword>>(ctx, std::move(cbIn));
    auto out = std::make_shared<QList<GhKeyword>>();
    auto prev = std::make_shared<int>(0);
    const qint32 s = m_session;
    repeat(
        [this, s, out, prev](int, More more) {
            invoke(QStringLiteral("GetNextKeywordID"), {s, *prev}, nullptr, [out, prev, more](const GhError &e, const QVariantList &v) {
                const int id = v.value(0).toInt();
                // 0 → first; -1 = no more (W§8)
                if (e || id == -1 || id == 0 || id == *prev) {
                    more(e, false);
                    return;
                }
                out->append(GhKeyword{id, {}});
                *prev = id;
                more({}, true);
            });
        },
        [this, s, out, cb](const GhError &e) {
            if (e) {
                cb(e, {});
                return;
            }
            sequence(int(out->size()),
                     [this, s, out](int i, Next next) {
                         invoke(QStringLiteral("GetKeyword"), {s, (*out)[i].id}, nullptr, [out, i, next](const GhError &e2, const QVariantList &t) {
                             if (!e2)
                                 (*out)[i].text = t.value(0).toString();
                             next(e2);
                         });
                     },
                     [out, cb](const GhError &e2) { cb(e2, *out); });
        },
        40000);
}

void AssetServerClient::fileKeywords(const GhUuid &file, QObject *ctx, Callback<QList<int>> cbIn)
{
    auto cb = guard<const GhError &, QList<int>>(ctx, std::move(cbIn));
    invoke(QStringLiteral("GetKeywords"), {m_session, uuidValue(file), QVariant(zeroKeywords())}, nullptr,
           [cb](const GhError &e, const QVariantList &v) {
               // Only the first `count` entries are meaningful (G§6.3).
               const int n = qBound(0, v.value(0).toInt(), kMaxKeywords);
               const QVariantList k = v.value(2).toList();
               QList<int> ids;
               for (int i = 0; i < n; ++i)
                   ids.append(k.value(i).toInt());
               cb(e, ids);
           });
}

void AssetServerClient::keywordId(const QString &text, QObject *ctx, Callback<int> cbIn)
{
    auto cb = guard<const GhError &, int>(ctx, std::move(cbIn));
    invoke(QStringLiteral("GetKeywordID"), {m_session, text}, nullptr, [cb](const GhError &e, const QVariantList &v) {
        if (e && (e.is("CantGetKeywordID") || e.is("CantGetKeyword"))) {
            cb({}, 0);
            return;
        }
        cb(e, v.value(0).toInt());
    });
}

void AssetServerClient::addKeyword(const QString &text, QObject *ctx, Callback<int> cbIn)
{
    auto cb = guard<const GhError &, int>(ctx, std::move(cbIn));
    if (text.trimmed().isEmpty() || hubBytes(text).size() > kMaxNameBytes) {
        QTimer::singleShot(0, this, [cb] { cb(GhError::refused(QStringLiteral("keyword is empty or too long")), 0); });
        return;
    }
    // Second argument: 0, as probed; its meaning is unknown (W§8, G-K1).
    invoke(QStringLiteral("AddKeyword"), {m_session, 0, text}, nullptr, [this, cb](const GhError &e, const QVariantList &v) {
        const int id = v.value(0).toInt();
        if (!e && id <= 0) {
            cb(GhError::protocol(QStringLiteral("AddKeyword returned %1").arg(id)), 0);
            return;
        }
        if (!e)
            notifyKeywords(id);
        cb(e, id);
    });
}

void AssetServerClient::renameKeyword(int id, const QString &text, QObject *ctx, Done cbIn)
{
    auto cb = guard<const GhError &>(ctx, std::move(cbIn));
    if (text.trimmed().isEmpty() || hubBytes(text).size() > kMaxNameBytes) {
        QTimer::singleShot(0, this, [cb] { cb(GhError::refused(QStringLiteral("keyword is empty or too long"))); });
        return;
    }
    invoke(QStringLiteral("SetKeyword"), {m_session, id, text}, nullptr, [this, id, cb](const GhError &e, const QVariantList &v) {
        const GhError err = e ? e : status("SetKeyword", v);
        if (!err)
            notifyKeywords(id);
        cb(err);
    });
}

void AssetServerClient::deleteKeyword(int id, QObject *ctx, Done cbIn)
{
    auto cb = guard<const GhError &>(ctx, std::move(cbIn));
    invoke(QStringLiteral("DeleteKeyword"), {m_session, id}, nullptr, [this, id, cb](const GhError &e, const QVariantList &v) {
        const GhError err = e ? e : status("DeleteKeyword", v);
        if (!err)
            notifyKeywords(id);
        cb(err);
    });
}

void AssetServerClient::setFileKeywords(const GhUuid &file, const QList<int> &ids, QObject *ctx, Done cbIn)
{
    auto cb = guard<const GhError &>(ctx, std::move(cbIn));
    if (ids.size() > kMaxKeywords) {
        QTimer::singleShot(0, this, [cb] { cb(GhError::refused(QStringLiteral("more than %1 keywords").arg(kMaxKeywords))); });
        return;
    }
    QVariantList k = zeroKeywords();
    for (int i = 0; i < ids.size(); ++i)
        k[i] = ids[i];
    invoke(QStringLiteral("SetTreeNodeKeywords"), {m_session, uuidValue(file), int(ids.size()), QVariant(k)}, nullptr,
           [cb](const GhError &e, const QVariantList &v) { cb(e ? e : status("SetTreeNodeKeywords", v)); });
}

void AssetServerClient::addFileKeyword(const GhUuid &file, const QString &text, QObject *ctx, Callback<QPair<int, bool>> cbIn)
{
    auto cb = guard<const GhError &, QPair<int, bool>>(ctx, std::move(cbIn));
    keywordId(text, nullptr, [this, file, text, cb](const GhError &e, int id) {
        if (e) {
            cb(e, {});
            return;
        }
        auto assign = [this, file, cb](int kw, bool added) {
            fileKeywords(file, nullptr, [this, file, kw, added, cb](const GhError &e2, QList<int> ids) {
                if (e2 || ids.contains(kw)) {
                    cb(e2, {kw, added});
                    return;
                }
                ids.append(kw);
                setFileKeywords(file, ids, nullptr, [kw, added, cb](const GhError &e3) { cb(e3, {kw, added}); });
            });
        };
        if (id > 0) {
            assign(id, false);
            return;
        }
        addKeyword(text, nullptr, [assign, cb](const GhError &e2, int newId) {
            if (e2) {
                cb(e2, {});
                return;
            }
            assign(newId, true);
        });
    });
}

void AssetServerClient::removeFileKeyword(const GhUuid &file, int id, QObject *ctx, Done cbIn)
{
    auto cb = guard<const GhError &>(ctx, std::move(cbIn));
    fileKeywords(file, nullptr, [this, file, id, cb](const GhError &e, QList<int> ids) {
        if (e || !ids.contains(id)) {
            cb(e);
            return;
        }
        ids.removeAll(id);
        setFileKeywords(file, ids, nullptr, cb);
    });
}

// --- session lifetime (W§9) --------------------------------------------------------------------

void AssetServerClient::scheduleReconnect()
{
    if (m_reconnectAttempt >= kMaxReconnectAttempts) {
        qCWarning(lcGh) << "giving up reconnecting after" << m_reconnectAttempt << "attempts";
        m_reconnecting = false;
        for (const GhUuid &f : std::as_const(m_locksToRetake))
            emit lockLost(f, tr("the connection to the asset server could not be restored"));
        m_locksToRetake.clear();
        return;
    }
    m_reconnecting = true;
    const int n = int(std::size(kReconnectDelays));
    const int delay = kReconnectDelays[std::min(m_reconnectAttempt, n - 1)];
    ++m_reconnectAttempt;
    const int attempt = m_reconnectAttempt;
    qCInfo(lcGh) << "reconnect attempt" << attempt << "in" << delay << "s";
    QTimer::singleShot(delay * 1000, this, [this, attempt] {
        if (!m_reconnecting || attempt != m_reconnectAttempt || m_state != State::Disconnected)
            return;
        emit reconnecting(attempt);
        // connectToServer() starts from a clean state; keep what the reconnect needs.
        const QList<GhUuid> locks = m_locksToRetake;
        const QString user = m_sessionUser;
        const QString password = m_sessionPassword;
        connectToServer(m_config);
        m_reconnecting = true;
        m_reconnectAttempt = attempt;
        m_locksToRetake = locks;
        login(user, password);
    });
}

void AssetServerClient::retakeLocks(QList<GhUuid> files, int round)
{
    if (files.isEmpty() || m_state != State::LoggedIn)
        return;
    auto left = std::make_shared<QList<GhUuid>>();
    auto list = std::make_shared<QList<GhUuid>>(files);
    sequence(
        int(list->size()),
        [this, list, left](int i, Next next) {
            const GhUuid f = (*list)[i];
            invoke(QStringLiteral("LockFileID"), {m_session, uuidValue(f)}, nullptr, [this, f, left, next](const GhError &e, const QVariantList &v) {
                if (!e && v.value(0).toInt() == 0) {
                    m_ownLocks.insert(f);
                    sendUpdateInFile(f, Update::LockChanged);
                } else if (e.is("AccessDenied")) {
                    // Most likely still held by our dead session (W§9): wait, never unlock it.
                    left->append(f);
                } else {
                    emit lockLost(f, e ? e.message() : status("LockFileID", v).message());
                }
                next({});
            });
        },
        [this, left, round](const GhError &) {
            if (left->isEmpty())
                return;
            if (round + 1 >= kRelockRounds) {
                for (const GhUuid &f : std::as_const(*left))
                    emit lockLost(f, tr("locked by another session"));
                return;
            }
            const QList<GhUuid> again = *left;
            QTimer::singleShot(30000, this, [this, again, round] { retakeLocks(again, round + 1); });
        });
}

void AssetServerClient::checkAlive()
{
    if (m_state != State::LoggedIn || m_liveCheckBusy || m_liveCheckSecs <= 0)
        return;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (now - m_lastPing < qint64(m_liveCheckSecs) * 1000)
        return;
    // The hub pings about every 61 s (G§4); none for a while: one cheap round trip.
    m_liveCheckBusy = true;
    GiopConnection *conn = m_db;
    callOn(m_db, m_dbKey, QStringLiteral("GetSessionCheckFrequency"), {m_session},
           [this, conn](const GhError &e, const QVariantList &) {
               m_liveCheckBusy = false;
               if (!e || e.kind == GhError::UserException || e.kind == GhError::SystemException) {
                   m_lastPing = QDateTime::currentMSecsSinceEpoch();
                   return;
               }
               if (conn != m_db || !m_db)
                   return;
               qCWarning(lcGh) << "asset server does not answer:" << e.message();
               m_db->disconnect(this);
               m_db->close();
               onHubDisconnected();
           },
           15000);
}

} // namespace obc::gh
