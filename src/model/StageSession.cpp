#include "StageSession.h"

#include <limits>

#include "PropertyValues.h"
#include "TreeCommands.h"
#include "engine/CommandBackend.h"

#include <QLoggingCategory>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>
#include <memory>

namespace obc::anim {

Q_LOGGING_CATEGORY(lcStage, "obc.stage")

namespace {

bool isVectorKey(const QString &cls)
{
    return cls == QLatin1String("CKeyframePos") || cls == QLatin1String("CKeyframeRot")
           || cls == QLatin1String("CKeyframeScale");
}

QStringList dedupe(const QStringList &in)
{
    QStringList out;
    for (const QString &s : in)
        if (!s.isEmpty() && !out.contains(s))
            out << s;
    return out;
}

} // namespace

StageSession::StageSession(CommandBackend *link, QObject *parent)
    : QObject(parent)
    , m_link(link)
{
    m_index.setModel(&m_model);
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(100);
    connect(&m_debounce, &QTimer::timeout, this, &StageSession::refresh);
    m_timesDebounce.setSingleShot(true);
    m_timesDebounce.setInterval(50);
    connect(&m_timesDebounce, &QTimer::timeout, this, &StageSession::refreshTimes);
    m_poll.setInterval(1000);
    connect(&m_poll, &QTimer::timeout, this, &StageSession::poll);
    if (m_link)
        connect(m_link, &CommandBackend::engineCommand, this, &StageSession::handleEngineCommand);
}

StageSession::~StageSession() = default;

void StageSession::setScene(const QString &scene)
{
    ++m_readGen;
    ++m_opGen;
    m_ops.clear();
    m_opRunning = false;
    m_reading = false;
    m_again = false;
    m_pending = 0;
    m_pollOutstanding = false;
    m_debounce.stop();
    m_timesDebounce.stop();
    m_scene = scene;
    m_model.clear();
    m_handles.clear();
    m_clip.clear();
    m_hasData = false;
    m_signature.clear();
    m_index.clearTimes();
    m_index.setActiveDirector(QString());
    emit activeDirectorChanged(QString());
    m_index.notifyChanged();
    emit refreshed();
    if (!m_scene.isEmpty())
        refresh();
}

void StageSession::setRate(const FieldRate &r)
{
    m_rate = r;
    m_index.setRate(r);
}

// ---------------------------------------------------------------------------
// Reading (A§2.7)

void StageSession::scheduleRefresh()
{
    if (!m_scene.isEmpty())
        m_debounce.start();
}

void StageSession::refresh()
{
    if (!m_link || m_scene.isEmpty())
        return;
    m_debounce.stop();
    if (m_reading) {
        m_again = true;
        return;
    }
    m_reading = true;
    m_stale = false;
    const int gen = ++m_readGen;
    m_link->send(m_scene + QStringLiteral("*STAGE GET ALL"), this, [this, gen](const EngineReply &r) {
        if (gen != m_readGen)
            return;
        if (!r.ok()) {
            emit errorMessage(tr("Cannot read the stage: %1").arg(r.errorReason));
            m_reading = false;
            return;
        }
        m_allPayload = r.payload;
        m_model.setRows(parseStageAll(r.payload));
        m_incomingKeys.clear();
        m_incomingEvents.clear();
        m_bulk.clear();
        m_dataPayload.clear();
        m_pending = 1; // guard until every request is out
        auto req = [this, gen](const QString &cmd, std::function<void(const EngineReply &)> fn) {
            ++m_pending;
            m_link->send(cmd, this, [this, gen, fn](const EngineReply &rr) {
                if (gen != m_readGen)
                    return;
                fn(rr);
                readDone(gen);
            });
        };
        for (const QString &d : m_model.directorHandles()) {
            req(d + QStringLiteral("*DATA GET"), [this, d, req](const EngineReply &rr) {
                Director *dir = m_model.director(d);
                const auto data = rr.ok() ? parseDirectorData(rr.payload) : std::nullopt;
                if (!dir || !data)
                    return;
                m_dataPayload.insert(d, rr.payload);
                dir->data = *data;
                dir->hasData = true;
                m_index.setDirectorTime(d, data->time);
                if (data->infinite()) {
                    req(d + QStringLiteral("*INNER_END_TIME GET"), [this, d](const EngineReply &r2) {
                        if (Director *dd = m_model.director(d); dd && r2.ok())
                            dd->innerEnd = pv::parseNumber(r2.trimmed()).value_or(0);
                    });
                }
            });
            req(d + QStringLiteral("*EVENT GET"), [this, d, req](const EngineReply &rr) {
                if (!rr.ok())
                    return;
                QList<Event> evs;
                for (const EventEntry &e : parseEventList(rr.payload)) {
                    Event ev;
                    ev.handle = e.handle;
                    ev.time = e.time;
                    ev.type = e.typeCode == 1 ? QStringLiteral("TAG")
                              : e.typeCode == 3 ? QStringLiteral("PAUSE")
                              : e.typeCode == 0 ? QStringLiteral("STOP")
                                                : QStringLiteral("-1");
                    evs << ev;
                }
                m_incomingEvents.insert(d, evs);
                // Exact type, name, direction and pause from the event keys.
                for (int i = 0; i < evs.size(); ++i) {
                    req(d + QStringLiteral("*EVENT_CHANNEL*KEYN*%1*DATA GET").arg(i), [this, d, i](const EngineReply &r2) {
                        const auto k = r2.ok() ? parseKeyData(r2.payload) : std::nullopt;
                        QList<Event> &list = m_incomingEvents[d];
                        if (!k || i >= list.size())
                            return;
                        list[i].name = k->name;
                        list[i].type = k->eventType;
                        list[i].direction = k->eventDirection;
                        list[i].pauseLength = k->pauseLength;
                    });
                }
            });
        }
        for (const QString &a : m_model.actorHandles()) {
            req(a + QStringLiteral("*ANIMATION*OFFSET GET"), [this, a](const EngineReply &rr) {
                if (rr.ok())
                    m_model.setActorOffset(a, pv::parseNumber(rr.trimmed()).value_or(0));
            });
        }
        for (const QString &ch : m_model.channelHandles()) {
            req(ch + QStringLiteral("*DATA GET"), [this, ch](const EngineReply &rr) {
                Channel *c = m_model.channel(ch);
                const auto data = rr.ok() ? parseChannelData(rr.payload) : std::nullopt;
                if (c && data) {
                    c->data = *data;
                    c->hasData = true;
                }
            });
            req(ch + QStringLiteral(" GET_SPLINE_INFO"), [this, ch](const EngineReply &rr) {
                Channel *c = m_model.channel(ch);
                const auto n = rr.ok() ? pv::parseNumbers(rr.trimmed()) : std::nullopt;
                if (c)
                    c->splineCount = (n && !n->isEmpty()) ? int(n->first()) : defaultSplineCount(c->cls);
            });
            m_incomingKeys.insert(ch, {});
        }
        // Keys: the bulk read first (A§2.4), so that a channel it lists with its key handles
        // is read with exactly that many KEYN GETs and its end confirmed with
        // GET_NEXT_KEYFRAME (empty, no error); only channels it leaves out are probed until
        // "no keyframe at index i" (A§2.3), which the renderer logs as a failed command.
        auto readAllKeys = [this, gen] {
            for (const QString &ch : m_model.channelHandles()) {
                const Channel *c = m_model.channel(ch);
                const int known = c ? int(c->keys.size()) : 0;
                const int probe = c && c->keysLoaded ? std::clamp(known + 1, 2, 16) : 16;
                QList<QPair<QString, double>> keys;
                bool action = false;
                for (const BulkEntry &e : std::as_const(m_bulk))
                    if (e.handle == ch) {
                        keys = e.keys;
                        action = e.kind == QLatin1String("ACTION");
                        break;
                    }
                const bool counted = !keys.isEmpty()
                                     && std::none_of(keys.cbegin(), keys.cend(), [](const auto &k) { return k.first.size() < 2; });
                if (counted) {
                    const auto last = std::max_element(keys.cbegin(), keys.cend(),
                                                       [](const auto &a, const auto &b) { return a.second < b.second; });
                    // Action keys have no GET_NEXT_KEYFRAME (invalid command); their bulk row
                    // lists every key (A§4.8), so its count is taken as it is.
                    readCountedKeys(gen, ch, int(keys.size()), action ? QString() : last->first, probe);
                } else {
                    readKeys(gen, ch, 0, probe);
                }
            }
        };
        if (m_model.channelHandles().isEmpty()) {
            if (!m_model.isEmpty())
                req(m_scene + QStringLiteral("*STAGE*ANIMATION GET_DIRECTOR_DATA"), [this](const EngineReply &rr) {
                    if (rr.ok())
                        m_bulk = parseDirectorDataBulk(rr.payload);
                });
        } else {
            req(m_scene + QStringLiteral("*STAGE*ANIMATION GET_DIRECTOR_DATA"), [this, readAllKeys](const EngineReply &rr) {
                if (rr.ok())
                    m_bulk = parseDirectorDataBulk(rr.payload);
                readAllKeys(); // inside the request: m_pending still counts it
            });
        }
        readDone(gen); // drop the guard
    });
}

void StageSession::readKeys(int gen, const QString &channel, int start, int batch)
{
    // Pipelined KEYN reads, 16 at a time, until "no keyframe at index i" (A§2.3).
    const int kBatch = std::max(1, batch);
    auto replies = std::make_shared<int>(0);
    auto allOk = std::make_shared<bool>(true);
    for (int i = start; i < start + kBatch; ++i) {
        ++m_pending;
        m_link->send(channel + QStringLiteral("*KEYN*%1*DATA GET").arg(i), this,
                     [this, gen, channel, i, start, kBatch, replies, allOk](const EngineReply &r) {
                         if (gen != m_readGen)
                             return;
                         const auto k = r.ok() ? parseKeyData(r.payload) : std::nullopt;
                         if (k) {
                             QList<KeyData> &list = m_incomingKeys[channel];
                             while (list.size() <= i)
                                 list.append(KeyData{});
                             list[i] = *k;
                         } else {
                             *allOk = false;
                         }
                         if (++*replies == kBatch && *allOk)
                             readKeys(gen, channel, start + kBatch, 16);
                         readDone(gen);
                     });
    }
}

void StageSession::readCountedKeys(int gen, const QString &channel, int count, const QString &lastKey, int probe)
{
    // `count` keys known from GET_DIRECTOR_DATA: read them, then ask the last key for its
    // successor (not for an empty `lastKey`). Empty = the list is complete; a handle (a key
    // the bulk read missed) or an error falls back to probing from `count` on.
    for (int i = 0; i < count; ++i) {
        ++m_pending;
        m_link->send(channel + QStringLiteral("*KEYN*%1*DATA GET").arg(i), this, [this, gen, channel, i](const EngineReply &r) {
            if (gen != m_readGen)
                return;
            if (const auto k = r.ok() ? parseKeyData(r.payload) : std::nullopt) {
                QList<KeyData> &list = m_incomingKeys[channel];
                while (list.size() <= i)
                    list.append(KeyData{});
                list[i] = *k;
            }
            readDone(gen);
        });
    }
    if (lastKey.isEmpty())
        return;
    ++m_pending;
    m_link->send(lastKey + QStringLiteral(" GET_NEXT_KEYFRAME"), this, [this, gen, channel, count, probe](const EngineReply &r) {
        if (gen != m_readGen)
            return;
        if (!r.ok() || !r.trimmed().isEmpty())
            readKeys(gen, channel, count, std::max(2, probe - count));
        readDone(gen);
    });
}

void StageSession::readDone(int gen)
{
    if (gen != m_readGen)
        return;
    if (--m_pending == 0)
        finishRead(gen);
}

void StageSession::finishRead(int gen)
{
    if (gen != m_readGen)
        return;
    QHash<QString, QList<Key>> previous;
    for (const QString &ch : m_model.channelHandles()) {
        Channel *c = m_model.channel(ch);
        if (!c || !m_incomingKeys.contains(ch))
            continue;
        previous.insert(ch, c->keys);
        QList<Key> keys;
        for (const KeyData &k : m_incomingKeys.value(ch))
            if (!k.cls.isEmpty())
                keys.append(Key{QString(), k});
        c->keys = keys;
        c->keysLoaded = true;
    }
    m_model.applyKeyHandles(m_bulk);
    // GET_DIRECTOR_DATA omits sub-directors (A§2.4): keep handles we knew at
    // the same time; keys without any handle stay read-only.
    for (auto it = previous.constBegin(); it != previous.constEnd(); ++it) {
        Channel *c = m_model.channel(it.key());
        if (!c)
            continue;
        for (Key &k : c->keys) {
            if (!k.handle.isEmpty())
                continue;
            for (const Key &o : it.value())
                if (!o.handle.isEmpty() && std::abs(o.data.time - k.data.time) < 1e-6)
                    k.handle = o.handle;
        }
    }
    for (const QString &d : m_model.directorHandles())
        if (Director *dir = m_model.director(d))
            dir->events = m_incomingEvents.value(d);
    QStringList datas;
    for (const QString &d : m_model.directorHandles())
        datas << m_dataPayload.value(d);
    m_signature = StageModel::signatureOf(m_allPayload, datas);
    m_hasData = true;
    m_reading = false;
    ensureActive();
    m_index.notifyChanged();
    emit refreshed();
    if (m_again) {
        m_again = false;
        refresh();
    }
}

void StageSession::ensureActive()
{
    const QString a = m_index.activeDirector();
    if (!a.isEmpty() && m_model.director(a))
        return;
    const QStringList top = m_model.topLevelDirectors();
    setActiveDirector(top.isEmpty() ? QString() : top.first());
}

void StageSession::setPolling(bool on)
{
    if (on && !m_poll.isActive())
        m_poll.start();
    else if (!on)
        m_poll.stop();
}

void StageSession::poll()
{
    if (!m_link || m_scene.isEmpty() || m_reading || m_pollOutstanding || busy())
        return;
    if (m_gestureCheck && m_gestureCheck()) {
        m_stale = true;
        return;
    }
    if (m_stale) {
        refresh();
        return;
    }
    m_pollOutstanding = true;
    const int gen = m_readGen;
    const QStringList dirs = m_model.directorHandles();
    auto all = std::make_shared<QString>();
    auto datas = std::make_shared<QStringList>();
    auto left = std::make_shared<int>(1 + int(dirs.size()));
    auto finish = [this, gen, all, datas, left] {
        if (--*left > 0)
            return;
        m_pollOutstanding = false;
        if (gen != m_readGen || m_reading)
            return;
        const QString sig = StageModel::signatureOf(*all, *datas);
        if (sig != m_signature) {
            qCDebug(lcStage) << "stage poll: changed, re-reading";
            refresh();
        }
    };
    m_link->send(m_scene + QStringLiteral("*STAGE GET ALL"), this, [all, finish](const EngineReply &r) {
        *all = r.ok() ? r.payload : QStringLiteral("ERROR");
        finish();
    });
    for (int i = 0; i < dirs.size(); ++i) {
        datas->append(QString());
        const QString d = dirs[i];
        m_link->send(d + QStringLiteral("*DATA GET"), this, [this, gen, d, i, datas, finish](const EngineReply &r) {
            if (r.ok()) {
                (*datas)[i] = r.payload;
                if (gen == m_readGen)
                    if (const auto data = parseDirectorData(r.payload);
                        data && std::abs(data->time - directorTime(d)) > 1e-9)
                        setDirectorTime(d, data->time); // another client played or seeked
            }
            finish();
        });
    }
}

void StageSession::refreshTimes()
{
    if (!m_link || m_scene.isEmpty())
        return;
    for (const QString &d : m_model.directorHandles()) {
        m_link->send(d + QStringLiteral("*TIME GET"), this, [this, d](const EngineReply &r) {
            if (const auto t = r.ok() ? pv::parseNumber(r.trimmed()) : std::nullopt)
                setDirectorTime(d, *t);
        });
    }
}

void StageSession::handleEngineCommand(const QString &textIn)
{
    if (m_scene.isEmpty())
        return;
    QString text = textIn.trimmed();
    if (text.startsWith(QLatin1String("NO_DELAY ")))
        text = text.mid(9);
    if (text.startsWith(QLatin1String("ANIMATION OBJECT_CHANGED")) || text.startsWith(QLatin1String("STAGE_EDITOR REBUILD"))
        || text.startsWith(QLatin1String("UNDO_REDO UPDATE")) || text.startsWith(QLatin1String("ANIMATOR SELECT_CHANGED"))) {
        scheduleRefresh();
        return;
    }
    if (text.startsWith(QLatin1String("ANIMATOR SET_TIME")))
        m_timesDebounce.start(); // times only (A§10.2)
}

void StageSession::notifyUndoRedo(const QString &payload)
{
    // A CStage group restores the whole stage; keys, channels and directors
    // name themselves (A§9).
    static const QRegularExpression re(QStringLiteral(R"(\{(CStage|CV?Keyframe\w*|CV?Channel\w*|CDirectorTree)\s)"));
    if (re.match(payload).hasMatch())
        refresh();
}

void StageSession::loadHandles(const QString &channel)
{
    const Channel *c = m_model.channel(channel);
    if (!c || !m_link || c->isButton())
        return; // a button channel has no curve
    auto left = std::make_shared<int>(1);
    auto done = [this, channel, left] {
        if (--*left == 0)
            emit handlesLoaded(channel);
    };
    const int curves = std::max(1, c->splineCount > 0 ? c->splineCount : defaultSplineCount(c->cls));
    for (const Key &k : c->keys) {
        if (k.handle.isEmpty())
            continue;
        const int n = k.data.cls == QLatin1String("CKeyframePos") ? 1 : curves;
        for (int i = 0; i < n; ++i) {
            const QString obj = handleObject(k.data.cls, i);
            const QString key = k.handle;
            ++*left;
            m_link->send(key + u'*' + obj + QStringLiteral("*DATA GET"), this, [this, key, obj, done](const EngineReply &r) {
                if (const auto h = r.ok() ? parseHandleData(r.payload) : std::nullopt)
                    m_handles.insert(key + u'|' + obj, *h);
                done();
            });
        }
    }
    done();
}

// ---------------------------------------------------------------------------
// Active director, time

void StageSession::setActiveDirector(const QString &director)
{
    if (director == m_index.activeDirector())
        return;
    m_index.setActiveDirector(director);
    // Harmless (broadcast only) and needed by Set Key (A§3.4, ui §2.4). Never
    // read it back: the GET creates a director on an empty stage (§2.2).
    if (m_link && !director.isEmpty() && !m_scene.isEmpty())
        m_link->post(m_scene + QStringLiteral("*STAGE*CURRENT_DIRECTOR SET ") + director);
    emit activeDirectorChanged(director);
    m_index.notifyChanged();
}

void StageSession::setDirectorTime(const QString &d, double stageTime)
{
    m_index.setDirectorTime(d, stageTime);
    emit timeChanged(d, stageTime);
    m_index.notifyChanged();
}

double StageSession::localTime(const QString &director, double stageTime, const QString &actor) const
{
    return stageTime - m_model.totalOffset(director) - (actor.isEmpty() ? 0.0 : m_model.actorOffset(actor));
}

// ---------------------------------------------------------------------------
// Names

QString StageSession::sanitizeName(const QString &nameIn)
{
    QString n = nameIn.trimmed();
    n.replace(u' ', u'_');
    static const QRegularExpression bad(QStringLiteral(R"([/$*#"{}\\\x00-\x1f])"));
    if (n.isEmpty() || bad.match(n).hasMatch())
        return {};
    static const QRegularExpression digits(QStringLiteral(R"(^\d+$)"));
    if (digits.match(n).hasMatch())
        return {};
    return n;
}

QString StageSession::uniqueDirectorName(const QString &base) const
{
    QStringList names;
    for (const QString &d : m_model.directorHandles())
        if (const Director *dir = m_model.director(d))
            names << dir->name;
    if (!names.contains(base))
        return base;
    for (int i = 1;; ++i) {
        const QString n = base + QString::number(i);
        if (!names.contains(n))
            return n;
    }
}

// ---------------------------------------------------------------------------
// Operation queue: one edit at a time, so brackets never interleave.

void StageSession::enqueue(std::function<void(Done)> op)
{
    m_ops.push_back(std::move(op));
    if (!m_opRunning)
        runNext();
}

void StageSession::runNext()
{
    if (m_ops.empty()) {
        m_opRunning = false;
        return;
    }
    m_opRunning = true;
    auto op = std::move(m_ops.front());
    m_ops.pop_front();
    const int gen = m_opGen;
    auto finished = std::make_shared<bool>(false);
    op([this, gen, finished] {
        if (*finished || gen != m_opGen)
            return;
        *finished = true;
        QTimer::singleShot(0, this, &StageSession::runNext);
    });
}

void StageSession::bracketOp(const QStringList &locations, const QString &label, std::function<void(Done)> body)
{
    const QStringList locs = dedupe(locations);
    if (locs.isEmpty())
        return;
    enqueue([this, locs, label, body](Done opDone) {
        if (!m_link || m_scene.isEmpty())
            return opDone();
        // <id> REMEMBER_START, the edits, -1 REMEMBER_END, <id> STACK GET (A§9).
        m_link->send(cmd::rememberStart(locs, label));
        body([this, label, opDone] {
            m_link->post(cmd::rememberEnd());
            if (m_stackRefresher)
                m_stackRefresher();
            emit bracketClosed(label);
            refresh(); // A§10.2 item 1
            opDone();
        });
    });
}

void StageSession::runBracket(const QStringList &locations, const QString &label, const QStringList &commands)
{
    if (commands.isEmpty())
        return;
    bracketOp(locations, label, [this, commands](Done done) {
        for (const QString &c : commands)
            m_link->post(c);
        done();
    });
}

// ---------------------------------------------------------------------------
// Directors (A§3)

void StageSession::addDirector(const QString &nameIn, const QString &parent, std::function<void(const QString &)> done)
{
    const QString name = sanitizeName(nameIn);
    if (name.isEmpty()) {
        emit errorMessage(tr("Invalid director name \"%1\"").arg(nameIn));
        return;
    }
    const QString stage = m_scene + QStringLiteral("*STAGE");
    auto result = std::make_shared<QString>();
    bracketOp({stage}, QStringLiteral("Add Director"), [this, stage, name, parent, result](Done end) {
        m_link->send(stage + QStringLiteral(" GET_ALL_DIRECTORS"), this,
                     [this, stage, name, parent, result, end](const EngineReply &before) {
                         QSet<QString> known;
                         for (const DirectorEntry &e : parseAllDirectors(before.payload))
                             known.insert(e.handle);
                         m_link->send(stage + QStringLiteral(" ADD ") + name);
                         m_link->send(stage + QStringLiteral(" GET_ALL_DIRECTORS"), this,
                                      [this, stage, name, parent, result, known, end](const EngineReply &after) {
                                          QString created;
                                          for (const DirectorEntry &e : parseAllDirectors(after.payload))
                                              if (!known.contains(e.handle))
                                                  created = e.handle;
                                          if (created.isEmpty() || parent.isEmpty()) {
                                              *result = created;
                                              end();
                                              return;
                                          }
                                          // A sub-director: STAGE ADD, then move under the parent (A§3.2).
                                          m_link->send(QStringLiteral("%1 COPY_DIRECTOR %2 %3 UNDER 0 %4")
                                                           .arg(stage, created, parent, name),
                                                       this, [this, stage, created, result, end](const EngineReply &cp) {
                                                           const auto h = reply::toHandle(cp);
                                                           if (h) {
                                                               m_link->post(stage + QStringLiteral(" DELETE_DIRECTOR ") + created);
                                                               *result = *h;
                                                           } else {
                                                               *result = created;
                                                           }
                                                           end();
                                                       });
                                      });
                     });
    });
    if (done) {
        // After the bracket's re-read.
        enqueue([this, done, result](Done opDone) {
            if (m_reading) {
                auto conn = std::make_shared<QMetaObject::Connection>();
                *conn = connect(this, &StageSession::refreshed, this, [conn, done, result, opDone] {
                    QObject::disconnect(*conn);
                    done(*result);
                    opDone();
                });
                return;
            }
            done(*result);
            opDone();
        });
    }
}

void StageSession::renameDirector(const QString &director, const QString &nameIn)
{
    const QString name = sanitizeName(nameIn);
    if (name.isEmpty() || director.isEmpty()) {
        emit errorMessage(tr("Invalid director name \"%1\"").arg(nameIn));
        return;
    }
    runBracket({director}, QStringLiteral("Rename Director"), {director + QStringLiteral("*NAME SET ") + ReplyParser::quote(name)});
}

void StageSession::deleteDirector(const QString &director)
{
    if (director.isEmpty())
        return;
    const QString stage = m_scene + QStringLiteral("*STAGE");
    runBracket({stage}, QStringLiteral("Delete Director"), {stage + QStringLiteral(" DELETE_DIRECTOR ") + director});
}

void StageSession::copyDirector(const QString &director)
{
    const Director *d = m_model.director(director);
    if (!d)
        return;
    const QString stage = m_scene + QStringLiteral("*STAGE");
    const QString name = uniqueDirectorName(d->name + QStringLiteral("_copy"));
    bracketOp({stage}, QStringLiteral("Copy Director"), [this, stage, director, name](Done end) {
        m_link->send(QStringLiteral("%1 COPY_DIRECTOR %2 %2 AFTER 1 %3").arg(stage, director, name), this,
                     [end](const EngineReply &) { end(); });
    });
}

void StageSession::moveDirector(const QString &src, const QString &dest, const QString &where)
{
    const Director *d = m_model.director(src);
    if (!d || dest.isEmpty() || src == dest)
        return;
    const QString stage = m_scene + QStringLiteral("*STAGE");
    const QString name = d->name;
    bracketOp({stage}, QStringLiteral("Move Director"), [this, stage, src, dest, where, name](Done end) {
        m_link->send(QStringLiteral("%1 COPY_DIRECTOR %2 %3 %4 1 %5").arg(stage, src, dest, where, name), this,
                     [this, stage, src, end](const EngineReply &r) {
                         if (reply::toHandle(r))
                             m_link->post(stage + QStringLiteral(" DELETE_DIRECTOR ") + src);
                         end();
                     });
    });
}

void StageSession::setDirectorOffset(const QString &director, double offset)
{
    runBracket({director}, QStringLiteral("Director Offset"),
               {director + QStringLiteral("*OFFSET SET ") + wireTime(snapToField(offset, m_rate))});
}

void StageSession::setActorOffset(const QString &actor, double offset)
{
    runBracket({m_scene + QStringLiteral("*STAGE")}, QStringLiteral("Actor Offset"),
               {actor + QStringLiteral("*ANIMATION*OFFSET SET ") + wireTime(snapToField(offset, m_rate))});
}

// ---------------------------------------------------------------------------
// Per-field keys (A§11)

QStringList StageSession::valueSetCommands(const QString &key, const QString &keyClass, const QString &payload,
                                           bool pluginColor)
{
    const auto n = pv::parseNumbers(payload.trimmed());
    if (!n || n->isEmpty() || key.isEmpty())
        return {};
    QStringList parts;
    for (double d : *n)
        parts << pv::num(d);
    auto first = [&parts](int k) {
        QStringList p = parts.mid(0, k);
        while (p.size() < k)
            p << QStringLiteral("1"); // a missing alpha is 1
        return p.join(u' ');
    };
    if (isVectorKey(keyClass)) {
        if (parts.size() < 3)
            return {};
        return {key + QStringLiteral("*XYZ SET ") + parts.mid(0, 3).join(u' ')};
    }
    if (keyClass == QLatin1String("CKeyframeFloat") || keyClass == QLatin1String("CKeyframeInt")
        || keyClass == QLatin1String("CKeyframeBool"))
        return {key + QStringLiteral("*VALUE SET ") + parts.first()};
    if (keyClass == QLatin1String("CKeyframeColorRGBA"))
        return {key + QStringLiteral("*VALUE SET ") + first(4)};
    if (keyClass == QLatin1String("CKeyframeColorRGB"))
        return {key + QStringLiteral("*VALUE SET ") + first(3)};
    if (keyClass == QLatin1String("CKeyframeMaterial") && pluginColor)
        return {key + QStringLiteral("*VALUE*COLOR SET ") + first(4)};
    return {};
}

QString StageSession::addValueArgs(const KeyData &k)
{
    QStringList p;
    for (double d : k.values)
        p << pv::num(d);
    if (isVectorKey(k.cls))
        return p.size() >= 3 ? p.mid(0, 3).join(u' ') : QString();
    if (k.cls == QLatin1String("CKeyframeFloat") || k.cls == QLatin1String("CKeyframeInt")
        || k.cls == QLatin1String("CKeyframeBool"))
        return p.value(0);
    if (k.cls == QLatin1String("CKeyframeColorRGBA"))
        return p.size() >= 4 ? p.mid(0, 4).join(u' ') : QString();
    if (k.cls == QLatin1String("CKeyframeColorRGB"))
        return p.size() >= 3 ? p.mid(0, 3).join(u' ') : QString();
    return {};
}

QString StageSession::keyDirector()
{
    if (m_model.director(activeDirector()))
        return activeDirector();
    const QStringList top = m_model.topLevelDirectors();
    if (top.isEmpty())
        return {};
    setActiveDirector(top.first());
    return top.first();
}

void StageSession::setFieldKeys(const QList<AnimField> &fieldsIn, std::function<void(bool)> done)
{
    QString director = keyDirector();
    if (director.isEmpty()) {
        // No director yet: the first one is "Default" (guide), then key.
        addDirector(uniqueDirectorName(QStringLiteral("Default")), {}, [this, fieldsIn, done](const QString &h) {
            if (h.isEmpty()) {
                if (done)
                    done(false);
                return;
            }
            setActiveDirector(h);
            setFieldKeys(fieldsIn, done);
        });
        return;
    }
    const Director *dir = m_model.director(director);
    const QString dirPath = dir ? dir->namePath : QString();
    enum class Kind { Create, CreatePlugin, Add, Update, Replace };
    struct Item {
        Kind kind;
        AnimField f;
        QString channel;
        QString key;
        QString keyClass;
    };
    QList<Item> items;
    QList<AnimField> fields;
    for (const AnimField &f : fieldsIn)
        if (!fields.contains(f))
            fields << f;
    const double t = directorTime(director);
    for (const AnimField &f : std::as_const(fields)) {
        const FieldStatus s = m_index.status(f, director, t);
        switch (s.state) {
        case FieldState::NotAnimatable:
            break;
        case FieldState::Keyed: {
            if (s.key.isEmpty()) {
                emit statusMessage(tr("%1: the key at this time has no known handle (read-only)").arg(f.label));
                break;
            }
            const QString cls = s.keyData ? s.keyData->data.cls : QString();
            const bool pluginColor = f.plugin && cls == QLatin1String("CKeyframeMaterial");
            const bool direct = isVectorKey(cls) || cls == QLatin1String("CKeyframeFloat")
                                || cls == QLatin1String("CKeyframeInt") || cls == QLatin1String("CKeyframeBool")
                                || cls == QLatin1String("CKeyframeColorRGBA") || cls == QLatin1String("CKeyframeColorRGB")
                                || pluginColor;
            items.append({direct ? Kind::Update : Kind::Replace, f, s.channel, s.key, cls});
            break;
        }
        case FieldState::Animated:
            items.append({Kind::Add, f, s.channel, {}, {}});
            break;
        case FieldState::NotAnimated:
        case FieldState::AnimatedElsewhere:
            items.append({f.plugin ? Kind::CreatePlugin : Kind::Create, f, {}, {}, {}});
            break;
        }
    }
    if (items.isEmpty()) {
        if (done)
            done(false);
        return;
    }
    bool anyCreate = false, allUpdate = true;
    QStringList locs;
    for (const Item &it : std::as_const(items)) {
        anyCreate = anyCreate || it.kind == Kind::Create || it.kind == Kind::CreatePlugin;
        allUpdate = allUpdate && it.kind == Kind::Update;
        locs << (it.kind == Kind::Update ? it.key : it.channel);
    }
    if (anyCreate)
        locs = {m_scene + QStringLiteral("*STAGE")};
    const QString label = allUpdate ? QStringLiteral("Keyframe Value") : QStringLiteral("Add Keyframe");
    auto ok = std::make_shared<bool>(true);
    bracketOp(locs, label, [this, items, dirPath, ok](Done end) {
        auto step = std::make_shared<std::function<void(int)>>();
        *step = [this, items, dirPath, ok, end, step](int i) {
            if (i >= items.size()) {
                end();
                return;
            }
            const Item &it = items[i];
            auto next = [step, i] { (*step)(i + 1); };
            auto addOn = [this, ok, next](const QString &target) {
                m_link->send(target + QStringLiteral(" ADD_KEYFRAME"), this, [this, ok, next](const EngineReply &r) {
                    if (!reply::toHandle(r)) {
                        *ok = false;
                        emit errorMessage(tr("Add key failed: %1").arg(r.errorReason));
                    }
                    next();
                });
            };
            switch (it.kind) {
            case Kind::Add:
                addOn(it.channel);
                return;
            case Kind::Replace:
                // Values the key class cannot take directly (classic material): replace the key.
                m_link->post(it.key + QStringLiteral(" DELETE"));
                addOn(it.channel);
                return;
            case Kind::Update:
                m_link->send(it.f.valueLocation() + QStringLiteral(" GET"), this,
                             [this, it, ok, next](const EngineReply &r) {
                                 const QStringList cmds =
                                     r.ok() ? valueSetCommands(it.key, it.keyClass, r.payload,
                                                               it.f.plugin && it.keyClass == QLatin1String("CKeyframeMaterial"))
                                            : QStringList();
                                 if (cmds.isEmpty()) {
                                     *ok = false;
                                     emit errorMessage(tr("%1: cannot read the current value").arg(it.f.label));
                                 }
                                 for (const QString &c : cmds)
                                     m_link->post(c);
                                 next();
                             });
                return;
            case Kind::CreatePlugin:
                // Find-or-create by name plus the key in one command (A§5.1).
                addOn(QStringLiteral("%1*ANIMATION*CHANNEL_FORCED*$%2$%3").arg(it.f.owner, dirPath, it.f.property));
                return;
            case Kind::Create: {
                const QString name = knownChannelName(it.f);
                auto create = [this, it, dirPath, ok, next, addOn] {
                    m_link->send(QStringLiteral("%1 CREATE_ANIMATION_CHANNEL %2 %3").arg(it.f.owner, it.f.property, dirPath),
                                 this, [this, it, ok, next, addOn](const EngineReply &r) {
                                     const auto ch = reply::toHandle(r);
                                     if (!ch) {
                                         *ok = false;
                                         emit errorMessage(tr("%1 cannot be animated: %2").arg(it.f.label, r.errorReason));
                                         next();
                                         return;
                                     }
                                     addOn(*ch);
                                 });
                };
                if (name.isEmpty()) {
                    create();
                    return;
                }
                // Safety against a stale index: CREATE would replace an existing
                // channel and lose its keys (A§4.2). Look it up by name first.
                const QString path = QStringLiteral("%1*ANIMATION*CHANNEL*$%2$%3").arg(it.f.owner, dirPath, name);
                m_link->send(path + QStringLiteral("*DATA GET"), this, [path, create, addOn](const EngineReply &r) {
                    if (r.ok() && r.payload.startsWith(QLatin1String("CChannel")))
                        addOn(path);
                    else
                        create();
                });
                return;
            }
            }
        };
        (*step)(0);
    });
    if (done) {
        enqueue([done, ok](Done opDone) {
            done(*ok);
            opDone();
        });
    }
}

void StageSession::deleteFieldKeys(const QList<AnimField> &fields)
{
    QStringList locs, cmds;
    for (const AnimField &f : fields) {
        const FieldStatus s = m_index.status(f);
        if (s.state != FieldState::Keyed || s.key.isEmpty())
            continue;
        locs << s.channel;
        cmds << s.key + QStringLiteral(" DELETE");
    }
    runBracket(locs, QStringLiteral("Delete Keyframe"), dedupe(cmds));
}

void StageSession::deleteFieldAnimation(const QList<AnimField> &fields)
{
    QStringList chans;
    for (const AnimField &f : fields) {
        const FieldStatus s = m_index.status(f);
        if (!s.channel.isEmpty())
            chans << s.channel;
    }
    deleteChannels(dedupe(chans));
}

void StageSession::createChannel(const AnimField &f, const QString &director)
{
    const Director *dir = m_model.director(director);
    if (!dir || !f.valid())
        return;
    if (!m_index.channelIn(f, director).isEmpty()) {
        emit statusMessage(tr("%1 is already animated in %2").arg(f.label, dir->name));
        return;
    }
    const QString dirPath = dir->namePath;
    const QString stage = m_scene + QStringLiteral("*STAGE");
    bracketOp({stage}, QStringLiteral("Create Channel"), [this, f, dirPath](Done end) {
        auto twoKeys = [this](const QString &target) {
            m_link->post(target + QStringLiteral(" ADD 0"));
            m_link->post(target + QStringLiteral(" ADD 1"));
        };
        if (f.plugin) {
            const QString forced = QStringLiteral("%1*ANIMATION*CHANNEL_FORCED*$%2$%3").arg(f.owner, dirPath, f.property);
            m_link->send(forced + QStringLiteral("*DATA GET"), this, [twoKeys, forced, end](const EngineReply &r) {
                if (r.ok())
                    twoKeys(forced);
                end();
            });
            return;
        }
        m_link->send(QStringLiteral("%1 CREATE_ANIMATION_CHANNEL %2 %3").arg(f.owner, f.property, dirPath), this,
                     [this, f, twoKeys, end](const EngineReply &r) {
                         if (const auto ch = reply::toHandle(r) ; ch && f.property == QLatin1String("ID"))
                             m_link->post(*ch + QStringLiteral(" ADD 0")); // a Clip channel: one clip key (CL§4.2)
                         else if (ch)
                             twoKeys(*ch);
                         else
                             emit errorMessage(tr("%1 cannot be animated: %2").arg(f.label, r.errorReason));
                         end();
                     });
    });
}

// ---------------------------------------------------------------------------
// Keys (A§5)

void StageSession::addKeysAtMarker(const QStringList &channels)
{
    QStringList locs, cmds;
    for (const QString &ch : channels) {
        const Channel *c = m_model.channel(ch);
        if (!c || c->isEvent())
            continue;
        const double local = snapToField(localTime(c->director, directorTime(c->director), c->actorHandle), m_rate);
        bool occupied = false;
        for (const Key &k : c->keys)
            occupied = occupied || sameTime(k.data.time, local, m_rate);
        if (occupied)
            continue; // never add at an occupied time (A§5.1)
        locs << ch;
        cmds << ch + QStringLiteral(" ADD ") + wireTime(std::max(0.0, local));
    }
    if (cmds.isEmpty()) {
        emit statusMessage(tr("No key added (a key already exists at this time)"));
        return;
    }
    runBracket(locs, QStringLiteral("Add Keyframe"), cmds);
}

void StageSession::addKeyValue(const QString &channel, double localTime, const QString &valueArgs)
{
    const Channel *c = m_model.channel(channel);
    if (!c || valueArgs.isEmpty())
        return;
    const double t = std::max(0.0, snapToField(localTime, m_rate));
    for (const Key &k : c->keys)
        if (sameTime(k.data.time, t, m_rate))
            return;
    runBracket({channel}, QStringLiteral("Add Keyframe"),
               {channel + QStringLiteral(" ADD_VALUE ") + wireTime(t) + u' ' + valueArgs});
}

void StageSession::deleteKeys(const QStringList &keys)
{
    QStringList locs, cmds;
    for (const QString &k : keys) {
        QString ch;
        if (!m_model.findKey(k, &ch, nullptr))
            continue;
        locs << ch;
        cmds << k + QStringLiteral(" DELETE");
    }
    runBracket(locs, QStringLiteral("Delete Keyframe"), dedupe(cmds));
}

double StageSession::earliestKeyTime(const QStringList &keys) const
{
    double earliest = std::numeric_limits<double>::infinity();
    for (const QString &k : keys) {
        QString ch;
        int i = -1;
        if (m_model.findKey(k, &ch, &i))
            if (const Channel *c = m_model.channel(ch))
                earliest = std::min(earliest, c->keys[i].data.time);
    }
    return earliest;
}

StageSession::MovedItems StageSession::movedItems(const QStringList &keys, const QStringList &events,
                                                  const QStringList &directors) const
{
    auto carried = [&](QString d, bool self) {
        for (bool first = true; !d.isEmpty(); first = false) {
            if ((self || !first) && directors.contains(d))
                return true;
            const Director *dir = m_model.director(d);
            d = dir ? dir->parent : QString();
        }
        return false;
    };
    MovedItems out;
    out.earliest = std::numeric_limits<double>::infinity();
    for (const QString &k : keys) {
        QString ch;
        int i = -1;
        if (!m_model.findKey(k, &ch, &i))
            continue;
        if (const Channel *c = m_model.channel(ch); c && !carried(c->director, true)) {
            out.keys << k;
            out.earliest = std::min(out.earliest, c->keys[i].data.time);
        }
    }
    for (const QString &d : m_model.directorHandles()) {
        const Director *dir = m_model.director(d);
        if (!dir)
            continue;
        for (const Event &e : dir->events)
            if (events.contains(e.handle) && !carried(d, true)) {
                out.events << e.handle;
                out.earliest = std::min(out.earliest, e.time);
            }
        if (directors.contains(d) && !carried(d, false)) {
            out.directors << d;
            out.earliest = std::min(out.earliest, dir->data.offset);
        }
    }
    return out;
}

double StageSession::earliestItemTime(const QStringList &keys, const QStringList &events, const QStringList &directors) const
{
    return movedItems(keys, events, directors).earliest;
}

void StageSession::moveItems(const QStringList &keys, const QStringList &events, const QStringList &directors, double delta)
{
    const MovedItems m = movedItems(keys, events, directors);
    delta = std::max(delta, -m.earliest);
    if (std::abs(delta) < 1e-9)
        return;
    if (m.events.isEmpty() && m.directors.isEmpty()) {
        moveKeys(m.keys, delta);
        return;
    }
    QStringList locs = m.keys + m.events + m.directors, cmds;
    for (const QString &k : m.keys)
        cmds << k + QStringLiteral(" MOVE ") + wireTime(delta);
    for (const QString &d : m_model.directorHandles()) {
        const Director *dir = m_model.director(d);
        if (!dir)
            continue;
        for (const Event &e : dir->events)
            if (m.events.contains(e.handle))
                cmds << e.handle + QStringLiteral("*TIME SET ") + wireTime(e.time + delta);
        if (m.directors.contains(d))
            cmds << d + QStringLiteral("*OFFSET SET ") + wireTime(snapToField(dir->data.offset + delta, m_rate));
    }
    runBracket(locs, m.keys.isEmpty() && m.events.isEmpty() && m.directors.size() == 1 ? QStringLiteral("Director Offset")
               : m.keys.isEmpty() && m.directors.isEmpty() && m.events.size() == 1     ? QStringLiteral("Event Time")
                                                                                       : QStringLiteral("Move Selection"),
               cmds);
}

void StageSession::moveKeys(const QStringList &keys, double delta, Done done)
{
    delta = std::max(delta, -earliestKeyTime(keys)); // no key before 0
    QStringList locs, cmds;
    for (const QString &k : keys) {
        if (!m_model.findKey(k, nullptr, nullptr))
            continue;
        locs << k;
        cmds << k + QStringLiteral(" MOVE ") + wireTime(delta);
    }
    if (cmds.isEmpty() || std::abs(delta) < 1e-9) {
        if (done)
            done();
        return;
    }
    runBracket(locs, QStringLiteral("Move Keyframes"), dedupe(cmds));
    if (done) {
        enqueue([done](Done opDone) {
            done();
            opDone();
        });
    }
}

void StageSession::copyKeysBy(const QStringList &keys, double delta)
{
    delta = std::max(delta, -earliestKeyTime(keys)); // no key before 0
    struct Copy {
        QString source, channel, channelClass;
        double time;
        KeyData data;
    };
    QList<Copy> copies;
    QStringList locs;
    for (const QString &k : keys) {
        QString chH;
        int idx = -1;
        if (!m_model.findKey(k, &chH, &idx))
            continue;
        const Channel *c = m_model.channel(chH);
        const KeyData &d = c->keys[idx].data;
        const double t = std::max(0.0, snapToField(d.time + delta, m_rate));
        bool occupied = false;
        for (const Key &o : c->keys)
            occupied = occupied || sameTime(o.data.time, t, m_rate);
        if ((addValueArgs(d).isEmpty() && d.cls != QLatin1String("CKeyframeMaterial") && d.cls != QLatin1String("CVKeyframePushButton"))
            || occupied)
            continue;
        copies.append({k, chH, c->cls, t, d});
        locs << chH;
    }
    if (copies.isEmpty() || !m_link)
        return;
    // The copies keep the handles of their keys (A§5.8), as a paste does.
    bracketOp(locs, QStringLiteral("Copy Keyframes"), [this, copies](Done end) {
        auto left = std::make_shared<int>(int(copies.size()));
        for (const Copy &cp : copies) {
            auto handles = std::make_shared<QHash<QString, BezierHandle>>();
            readHandles(cp.source, cp.data.cls, cp.channelClass, handles);
            addKeyCopy(cp.channel, cp.time, cp.data, handles, [left, end] {
                if (--*left == 0)
                    end();
            });
        }
    });
}

void StageSession::reverseKeys(const QStringList &keys)
{
    struct Rev {
        QString key, channel;
        double local = 0, offset = 0;
    };
    QList<Rev> revs;
    QSet<QString> selected;
    double lo = std::numeric_limits<double>::infinity(), hi = -lo;
    for (const QString &k : keys) {
        QString chH;
        int idx = -1;
        if (k.isEmpty() || selected.contains(k) || !m_model.findKey(k, &chH, &idx))
            continue;
        const Channel *c = m_model.channel(chH);
        Rev r{k, chH, c->keys[idx].data.time, -localTime(c->director, 0, c->actorHandle)};
        lo = std::min(lo, r.local + r.offset);
        hi = std::max(hi, r.local + r.offset);
        selected.insert(k);
        revs << r;
    }
    if (revs.size() < 2) {
        emit statusMessage(tr("Select two or more keys to reverse"));
        return;
    }
    // Two passes in one bracket: every key is first parked after the end of its channel,
    // so that no key lands on another one that has not moved yet.
    double park = 0;
    for (const Rev &r : std::as_const(revs))
        for (const Key &k : m_model.channel(r.channel)->keys)
            park = std::max(park, k.data.time);
    park = std::ceil(park + (hi - lo) + 1);
    QStringList locs, parked, placed;
    int kept = 0;
    for (const Rev &r : std::as_const(revs)) {
        const double t = std::max(0.0, snapToField(lo + hi - (r.local + r.offset) - r.offset, m_rate));
        bool occupied = false;
        for (const Key &k : m_model.channel(r.channel)->keys)
            occupied = occupied || (!selected.contains(k.handle) && sameTime(k.data.time, t, m_rate));
        if (occupied) {
            ++kept;
            continue;
        }
        if (sameTime(t, r.local, m_rate))
            continue; // the middle of the span: stays
        locs << r.key;
        parked << r.key + QStringLiteral("*TIME SET ") + wireTime(park + t);
        placed << r.key + QStringLiteral("*TIME SET ") + wireTime(t);
    }
    if (kept)
        emit statusMessage(tr("%n key(s) not reversed: the time is taken by another key", nullptr, kept));
    if (!parked.isEmpty())
        runBracket(locs, QStringLiteral("Reverse Keyframes"), parked + placed);
}

void StageSession::setInterpolation(const QStringList &keys, const QString &preset)
{
    static const QStringList presets = {QStringLiteral("LINEAR_LINEAR"), QStringLiteral("SMOOTH_LINEAR"),
                                        QStringLiteral("LINEAR_SMOOTH"), QStringLiteral("SMOOTH_SMOOTH"),
                                        QStringLiteral("TANGENTIAL")};
    if (!presets.contains(preset))
        return;
    QStringList locs, cmds;
    for (const QString &k : keys) {
        if (k.isEmpty() || !m_model.findKey(k, nullptr, nullptr))
            continue;
        locs << k;
        // Always by handle: KEYN*i*INTERPOLATION_MODE SET is silently ignored (A§5.2).
        cmds << k + QStringLiteral("*INTERPOLATION_MODE SET ") + preset;
        for (auto it = m_handles.begin(); it != m_handles.end();)
            it = it.key().startsWith(k + u'|') ? m_handles.erase(it) : std::next(it);
    }
    runBracket(locs, QStringLiteral("Interpolation"), cmds);
}

void StageSession::addActionChannel(const QString &director)
{
    if (director.isEmpty())
        return;
    QSet<QString> used;
    for (const QString &ch : m_model.channelHandles())
        if (const Channel *c = m_model.channel(ch); c && c->isAction() && c->director == director)
            used.insert(c->name);
    int n = 1;
    while (used.contains(QStringLiteral("Action%1").arg(n)))
        ++n;
    runBracket({director}, QStringLiteral("Add Action Channel"), {director + QStringLiteral("*ACTION ADD Action%1").arg(n)});
}

void StageSession::renameActionChannel(const QString &channel, const QString &nameIn)
{
    QString name = nameIn;
    name.remove(u' '); // no spaces in a channel's name (the guide, Action Channels)
    if (!name.isEmpty())
        runBracket({channel}, QStringLiteral("Rename Action Channel"), {channel + QStringLiteral("*NAME SET ") + name});
}

void StageSession::deleteChannels(const QStringList &channels)
{
    QStringList locs, cmds;
    for (const QString &ch : channels) {
        const Channel *c = m_model.channel(ch);
        if (!c)
            continue;
        if (c->isAction()) { // an action channel goes itself (A§4.8)
            locs << c->director;
            cmds << c->director + QStringLiteral("*ACTION DELETE ") + c->name;
            continue;
        }
        locs << ch;
        // Deletes the keys; the empty channel stays (A§4.7, M5-Q2).
        cmds << ch + QStringLiteral(" DELETE");
    }
    runBracket(locs, QStringLiteral("Delete Channel"), cmds);
}

void StageSession::deleteActor(const QString &director, const QString &actor)
{
    QStringList cmds;
    bool elsewhere = false;
    QString cls;
    for (const QString &ch : m_model.channelHandles()) {
        const Channel *c = m_model.channel(ch);
        if (!c || c->actorHandle != actor)
            continue;
        cls = c->actorClass;
        if (c->director == director)
            cmds << ch + QStringLiteral(" DELETE");
        else
            elsewhere = true;
    }
    if (!elsewhere && cls == QLatin1String("CONTAINER"))
        cmds = {actor + QStringLiteral("*ANIMATION DELETE")}; // removes the actor completely (A§4.7)
    runBracket({m_scene + QStringLiteral("*STAGE")}, QStringLiteral("Delete Actor"), cmds);
}

void StageSession::deleteContainerAnimation(const QString &container)
{
    runBracket({m_scene + QStringLiteral("*STAGE")}, QStringLiteral("Delete Animation"),
               {container + QStringLiteral("*ANIMATION DELETE")});
}

// ---------------------------------------------------------------------------
// Clipboard (A§5.8)

void StageSession::copyKeys(const QStringList &keys)
{
    m_clip.clear();
    for (const QString &k : keys) {
        QString chH;
        int idx = -1;
        if (!m_model.findKey(k, &chH, &idx))
            continue;
        const Channel *c = m_model.channel(chH);
        ClipKey ck;
        ck.channel = chH;
        ck.channelClass = c->cls;
        ck.data = c->keys[idx].data;
        m_clip << ck;
        const int clipIndex = int(m_clip.size()) - 1;
        const int curves = ck.data.cls == QLatin1String("CKeyframePos")          ? 1
                           : ck.data.cls == QLatin1String("CVKeyframePushButton") ? 0 // no handles
                                                                                   : std::max(1, defaultSplineCount(c->cls));
        for (int i = 0; i < curves; ++i) {
            const QString obj = handleObject(ck.data.cls, i);
            if (m_handles.contains(k + u'|' + obj)) {
                m_clip[clipIndex].handles.insert(obj, m_handles.value(k + u'|' + obj));
                continue;
            }
            if (!m_link)
                continue;
            m_link->send(k + u'*' + obj + QStringLiteral("*DATA GET"), this, [this, clipIndex, obj, k](const EngineReply &r) {
                const auto h = r.ok() ? parseHandleData(r.payload) : std::nullopt;
                if (h && clipIndex < m_clip.size())
                    m_clip[clipIndex].handles.insert(obj, *h);
                if (h)
                    m_handles.insert(k + u'|' + obj, *h);
            });
        }
    }
    emit statusMessage(tr("%n key(s) copied", nullptr, int(m_clip.size())));
}

void StageSession::sendHandles(const QString &key, const QString &keyClass, const BezierHandle &h, const QString &object)
{
    Q_UNUSED(keyClass);
    const QString base = key + u'*' + object + u'*';
    // LOCK_MODE first, then modes, biases, weights (A§5.8).
    m_link->post(base + QStringLiteral("LOCK_MODE SET ") + h.lockMode);
    m_link->post(base + QStringLiteral("LEFT_MODE SET ") + h.left.mode);
    m_link->post(base + QStringLiteral("RIGHT_MODE SET ") + h.right.mode);
    m_link->post(base + QStringLiteral("LEFT_BIAS SET ") + pv::num(h.left.bias));
    m_link->post(base + QStringLiteral("RIGHT_BIAS SET ") + pv::num(h.right.bias));
    m_link->post(base + QStringLiteral("LEFT_WEIGHT SET ") + pv::num(h.left.weight));
    m_link->post(base + QStringLiteral("RIGHT_WEIGHT SET ") + pv::num(h.right.weight));
}

// A copy of a key (value, handles, name) added to `channel` at `time` (A§5.8); `handles`
// may still be filled by reads queued before the ADD.
void StageSession::addKeyCopy(const QString &channel, double time, const KeyData &data,
                              const std::shared_ptr<QHash<QString, BezierHandle>> &handles, Done done)
{
    const bool material = data.cls == QLatin1String("CKeyframeMaterial");
    const bool button = data.cls == QLatin1String("CVKeyframePushButton");
    const QString args = addValueArgs(data);
    const QString add = material || args.isEmpty() ? channel + QStringLiteral(" ADD ") + wireTime(time)
                                                   : channel + QStringLiteral(" ADD_VALUE ") + wireTime(time) + u' ' + args;
    m_link->send(add, this, [this, data, material, button, handles, done](const EngineReply &r) {
        if (const auto k = reply::toHandle(r)) {
            if (button && !data.eventDirection.isEmpty()) // a button key: its direction (TL§1.5)
                m_link->post(*k + QStringLiteral("*DIRECTION SET ") + data.eventDirection);
            if (material && data.values.size() >= 4) {
                const QList<double> &v = data.values;
                m_link->post(*k + QStringLiteral("*VALUE*COLOR SET %1 %2 %3 1").arg(pv::num(v[0]), pv::num(v[1]), pv::num(v[2])));
                m_link->post(*k + QStringLiteral("*VALUE*ALPHA SET ") + pv::num(v[3]));
            }
            for (auto it = handles->constBegin(); it != handles->constEnd(); ++it)
                sendHandles(*k, data.cls, it.value(), it.key());
            if (!data.name.isEmpty())
                m_link->post(pv::engineStringSet(*k + QStringLiteral("*NAME"), data.name));
        }
        if (done)
            done();
    });
}

// The handles of `key` into `out`: cached ones at once, the others read now (in order
// on the link, so before anything sent after this call).
void StageSession::readHandles(const QString &key, const QString &keyClass, const QString &channelClass,
                               const std::shared_ptr<QHash<QString, BezierHandle>> &out)
{
    if (keyClass == QLatin1String("CVKeyframePushButton"))
        return; // no curve, no handles (TL§1.5)
    const int curves = keyClass == QLatin1String("CKeyframePos") ? 1 : std::max(1, defaultSplineCount(channelClass));
    for (int i = 0; i < curves; ++i) {
        const QString obj = handleObject(keyClass, i);
        if (m_handles.contains(key + u'|' + obj)) {
            out->insert(obj, m_handles.value(key + u'|' + obj));
            continue;
        }
        if (!m_link)
            continue;
        m_link->send(key + u'*' + obj + QStringLiteral("*DATA GET"), this, [this, out, obj, key](const EngineReply &r) {
            if (const auto h = r.ok() ? parseHandleData(r.payload) : std::nullopt) {
                out->insert(obj, *h);
                m_handles.insert(key + u'|' + obj, *h);
            }
        });
    }
}

void StageSession::pasteKeys(const QStringList &targetChannels, double markerStageTime)
{
    if (m_clip.isEmpty())
        return;
    double minTime = m_clip.first().data.time;
    for (const ClipKey &c : std::as_const(m_clip))
        minTime = std::min(minTime, c.data.time);
    struct Paste {
        QString channel;
        double time;
        ClipKey clip;
    };
    QList<Paste> pastes;
    QStringList locs;
    for (const ClipKey &ck : std::as_const(m_clip)) {
        QString target;
        for (const QString &t : targetChannels)
            if (const Channel *c = m_model.channel(t); c && c->cls == ck.channelClass) {
                target = t;
                break;
            }
        if (target.isEmpty() && m_model.channel(ck.channel))
            target = ck.channel;
        const Channel *c = m_model.channel(target);
        if (!c)
            continue;
        const double t =
            std::max(0.0, snapToField(localTime(c->director, markerStageTime, c->actorHandle) + ck.data.time - minTime, m_rate));
        bool occupied = false;
        for (const Key &k : c->keys)
            occupied = occupied || sameTime(k.data.time, t, m_rate);
        if (occupied)
            continue; // skip occupied times (no overwrite confirmation in M5)
        pastes.append({target, t, ck});
        locs << target;
    }
    if (pastes.isEmpty()) {
        emit statusMessage(tr("Nothing pasted (no matching channel or the times are occupied)"));
        return;
    }
    bracketOp(locs, QStringLiteral("Paste Keyframes"), [this, pastes](Done end) {
        auto left = std::make_shared<int>(int(pastes.size()));
        auto oneDone = [left, end] {
            if (--*left == 0)
                end();
        };
        for (const Paste &p : pastes)
            addKeyCopy(p.channel, p.time, p.clip.data, std::make_shared<QHash<QString, BezierHandle>>(p.clip.handles), oneDone);
    });
}

// ---------------------------------------------------------------------------
// Events (A§7)

void StageSession::addEvent(const QString &director, double stageTime, const QString &type)
{
    Director *d = m_model.director(director);
    if (!d)
        return;
    const double t = std::max(0.0, snapToField(stageTime - m_model.totalOffset(director), m_rate));
    for (const Event &e : d->events) {
        if (sameTime(e.time, t, m_rate)) {
            // One event per time: a second one would replace it (A§7).
            emit statusMessage(tr("There is already an event at this time"));
            return;
        }
    }
    const QString prefix = type == QLatin1String("TAG") ? QStringLiteral("tag") : QStringLiteral("stop");
    QStringList names;
    for (const Event &e : d->events)
        names << e.name;
    QString name;
    for (int i = 1;; ++i) {
        name = prefix + QString::number(i);
        if (!names.contains(name))
            break;
    }
    const QString label = type == QLatin1String("TAG") ? QStringLiteral("Add Tag") : QStringLiteral("Add Stop");
    // Wire order: time, name, type (A§7).
    runBracket({m_scene + QStringLiteral("*STAGE")}, label,
               {QStringLiteral("%1*EVENT ADD_AT_TIME %2 %3 %4").arg(director, wireTime(t), name, type)});
}

void StageSession::deleteEvents(const QStringList &events)
{
    QStringList cmds;
    for (const QString &e : events)
        if (!e.isEmpty())
            cmds << e + QStringLiteral(" DELETE");
    runBracket({m_scene + QStringLiteral("*STAGE")}, QStringLiteral("Delete Event"), cmds);
}

// ---------------------------------------------------------------------------
// Set Key (A§8)

void StageSession::stageSetKey(int advanceFields)
{
    if (!m_link || m_scene.isEmpty())
        return;
    const QString stage = m_scene + QStringLiteral("*STAGE");
    const QString d = keyDirector();
    if (d.isEmpty()) {
        // No director yet: the first one is "Default" (guide), then key.
        addDirector(uniqueDirectorName(QStringLiteral("Default")), {}, [this, advanceFields](const QString &h) {
            if (h.isEmpty())
                return;
            setActiveDirector(h);
            stageSetKey(advanceFields);
        });
        return;
    }
    m_link->post(stage + QStringLiteral("*CURRENT_DIRECTOR SET ") + d);
    // SET_KEY records no undo step by itself: wrap it (A§8, §9).
    bracketOp({stage}, QStringLiteral("Set Key"), [this, stage, advanceFields](Done end) {
        const QString arg = advanceFields > 0 ? QStringLiteral(" %1").arg(advanceFields) : QString();
        m_link->send(stage + QStringLiteral(" SET_KEY") + arg, this, [this, end](const EngineReply &r) {
            if (!r.ok())
                emit errorMessage(tr("Set Key failed: %1").arg(r.errorReason));
            end();
        });
    });
}

} // namespace obc::anim
