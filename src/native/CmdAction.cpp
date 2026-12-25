// Action channels of a director (specs/format/scene-data.md S§12.7, animation-commands.md A§4.8):
// the keys run commands when the timeline passes them, in the direction they ask for.
#include "Commands.h"
#include "Elements.h"
#include "Interpreter.h"
#include "Model.h"
#include "Stage.h"

#include <QRegularExpression>

#include <algorithm>
#include <cmath>

namespace obc::native {

using namespace el;
using stage::DirNode;

namespace stage {

QList<Element *> actionKeys(Element *channel)
{
    QList<Element *> out;
    if (Element *list = kid(channel, 0x02AE))
        for (Element &k : list->children)
            if (k.id == 0x05B0)
                out.append(&k);
    return out;
}

QList<ActionId> &actionIds(Runtime &rt, Scene &s, const DirNode &d)
{
    QList<ActionId> &ids = s.directors[d.index].actions;
    int count = 0;
    if (Element *actions = kid(d.dir, 0x042B))
        for (Element &a : actions->children) {
            if (a.id != 0x02CB)
                continue;
            if (count >= ids.size()) {
                ActionId id;
                id.handle = rt.allocate(Obj::ActionChannel, s.handle, d.handle);
                ids.append(id);
            }
            ActionId &id = ids[count++];
            const qsizetype keys = actionKeys(&a).size();
            while (id.keys.size() < keys)
                id.keys.append(rt.allocate(Obj::ActionKey, s.handle, d.handle));
        }
    return ids;
}

} // namespace stage

namespace {

const QStringList &actionModes()
{
    static const QStringList m{QStringLiteral("COMMAND"), QStringLiteral("TASK")};
    return m;
}

const QStringList &actionDirections()
{
    static const QStringList d{QStringLiteral("BOTH"), QStringLiteral("NORMAL"), QStringLiteral("REVERSE")};
    return d;
}

Element *channelAt(Element *director, int index)
{
    if (Element *actions = kid(director, 0x042B)) {
        int i = 0;
        for (Element &a : actions->children)
            if (a.id == 0x02CB && i++ == index)
                return &a;
    }
    return nullptr;
}

QString commandText(Element *key)
{
    QStringList parts;
    if (Element *list = kid(key, 0x05B1))
        for (Element &c : list->children)
            if (c.id == 0x0210)
                parts << getString(kid(&c, 0x0212));
    return parts.join(u'\n');
}

quint32 modeOf(Element *key)
{
    Element *first = kid(kid(key, 0x05B1), 0x0210);
    return first ? getU32(kid(first, 0x0211)) : 0;
}

// `;` is the only separator; of each part only the first line runs (A§4.8 [V]). Quoted text is
// kept together [I].
QStringList splitCommands(const QString &text)
{
    QStringList out;
    QString cur;
    bool quoted = false;
    for (QChar ch : text) {
        if (ch == u'"')
            quoted = !quoted;
        if (!quoted && ch == u';') {
            out << cur;
            cur.clear();
            continue;
        }
        cur += ch;
    }
    out << cur;
    QStringList kept;
    for (const QString &c : std::as_const(out)) {
        const QString line = c.trimmed().section(u'\n', 0, 0).trimmed();
        if (!line.isEmpty())
            kept << line;
    }
    return kept;
}

template<typename T> Element value(quint16 id, T v)
{
    return Element::leaf(id, QByteArray(reinterpret_cast<const char *>(&v), sizeof(T)));
}

// The fields of a fresh channel and key, in the stored order (S§12.7).
Element newChannel(const QString &name)
{
    Element c(0x02CB);
    c.appendChild(Element::leaf(0x02B1, stringBytes(name)));
    c.appendChild(value<quint32>(0x02DF, 0));
    c.appendChild(Element::leaf(0x02A3, stringBytes(QString())));
    c.appendChild(value<quint32>(0x02D5, 0));
    for (quint16 id : {quint16(0x02BA), quint16(0x02B6), quint16(0x02B8), quint16(0x02B4)})
        c.appendChild(value<quint8>(id, 0));
    c.appendChild(value<quint32>(0x02B9, 1));
    c.appendChild(value<quint32>(0x02B5, 1));
    c.appendChild(value<quint8>(0x02C8, 0));
    c.appendChild(value<quint8>(0x02C9, 0));
    c.appendChild(value<quint32>(0x02AE, 0));
    c.appendChild(value<quint32>(0x02A6, 0xFFFFFFFFu));
    for (quint16 id : {quint16(0x02D7), quint16(0x02D8), quint16(0x02DA)})
        c.appendChild(value<quint32>(id, 0));
    c.appendChild(value<quint8>(0x02D4, 0));
    return c;
}

Element newKey(double time, const QString &name, const QString &command)
{
    Element block(0x0210);
    block.appendChild(value<quint32>(0x0211, 0));
    block.appendChild(Element::leaf(0x0212, stringBytes(command)));
    Element list = value<quint32>(0x05B1, 1);
    list.appendChild(std::move(block));
    Element k(0x05B0);
    k.appendChild(Element::leaf(0x05BF, stringBytes(name)));
    k.appendChild(value<double>(0x05C6, time));
    k.appendChild(std::move(list));
    k.appendChild(value<quint32>(0x05D0, 0));
    return k;
}

} // namespace

int Commands::runActionCommands(Scene &s, Handle director, Handle parent, Element *key)
{
    if (modeOf(key) != 0) { // TASK starts an operating system process: never from a scene file here
        qWarning("action key %s: a Task is not run: %s", qPrintable(getString(kid(key, 0x05BF))), qPrintable(commandText(key)));
        return 0;
    }
    const QString scene = QStringLiteral("SCENE*#") + QString::number(s.handle);
    int count = 0;
    for (QString text : splitCommands(commandText(key))) {
        static const QRegularExpression parentWord(QStringLiteral("\\bTHIS_PARENT_DIRECTOR\\b"));
        static const QRegularExpression directorWord(QStringLiteral("\\bTHIS_DIRECTOR\\b"));
        static const QRegularExpression treeWord(QStringLiteral("\\bTHIS_SCENETREE\\*?"));
        static const QRegularExpression sceneWord(QStringLiteral("\\bTHIS_SCENE\\b"));
        if (text.contains(parentWord)) {
            if (!parent)
                continue; // a top-level director has none: nothing happens (A§4.8)
            text.replace(parentWord, QStringLiteral("#%1").arg(parent));
        }
        text.replace(directorWord, QStringLiteral("#%1").arg(director));
        text.replace(treeWord, scene + QStringLiteral("*TREE*"));
        text.replace(sceneWord, scene);
        ParsedCommand pc = ParsedCommand::parse(text);
        const Reply r = dispatch(pc);
        if (r.error)
            qWarning("action key %s: %s: %s", qPrintable(getString(kid(key, 0x05BF))), qPrintable(text), qPrintable(r.reason));
        ++count;
    }
    return count;
}

int Commands::runDirectorActions(qint64 nowNs)
{
    int fired = 0;
    struct Due {
        Handle director = 0, parent = 0;
        double time = 0;
        Element *key = nullptr;
        // A plugin button's key (TL§1.5, ABI 1.21): the container and the parameter it presses.
        Handle container = 0;
        QString plugin, button;
    };
    for (Scene *s : m_rt.scenes()) {
        const bool pending = std::any_of(s->runs.cbegin(), s->runs.cend(), [](const DirectorRun &r) { return !std::isnan(r.actionFrom); });
        if (!pending)
            continue;
        QList<Due> due;
        const QList<DirNode> tree = stage::directors(*s);
        for (const DirNode &d : tree) {
            if (d.depth == 0)
                continue;
            auto it = s->runs.find(d.handle);
            if (it == s->runs.end() || std::isnan(it->actionFrom))
                continue;
            Element *actions = kid(d.dir, 0x042B);
            QList<stage::ChannelRef> buttons;
            for (const stage::ChannelRef &ch : stage::channelsOf(m_rt, *s, d.path))
                if (stage::channelClassId(ch.channel) == 29 && ch.owner.startsWith(QLatin1String("FUNCTION*")) && ch.container)
                    buttons.append(ch);
            if (!actions && buttons.isEmpty())
                continue;
            DirectorRun &r = *it;
            DirectorClock ck;
            ck.baseTime = r.time;
            ck.baseNs = r.baseNs;
            ck.direction = r.direction;
            ck.stopAt = r.stopAt;
            ck.fieldRate = m_rt.fieldRate;
            const double to = ck.timeAt(nowNs), from = r.actionFrom;
            const int dir = r.direction != 0 ? r.direction : (to >= from ? 1 : -1);
            const double offset = stage::offsetChain(tree, d);
            const Handle parent = d.parent >= 0 && tree[d.parent].depth > 0 ? tree[d.parent].handle : 0;
            auto passed = [&](double t) { return dir > 0 ? (t > from && t <= to) : (t < from && t >= to); };
            if (actions)
                for (Element &a : actions->children) {
                    if (a.id != 0x02CB)
                        continue;
                    // A START runs over its first key; a CONTINUE from 0 only with the channel's flag.
                    const bool atStart = r.actionEntry == 2 || (r.actionEntry == 1 && dir > 0 && from == 0 && getU8(kid(&a, 0x02D4)) != 0);
                    for (Element *k : stage::actionKeys(&a)) {
                        const double t = stage::keyTime(k) + offset;
                        const quint32 only = getU32(kid(k, 0x05D0));
                        if ((only == 1 && dir < 0) || (only == 2 && dir > 0))
                            continue;
                        if (passed(t) || (atStart && t == from))
                            due.append({d.handle, parent, t, k, 0, {}, {}});
                    }
                }
            // A plugin button's keys press it when the run passes them in their direction (05D0 1
            // NORMAL, 2 REVERSE, 0 BOTH); a SHOW or a jump passes nothing (TL§1.5 [V]).
            for (const stage::ChannelRef &ch : std::as_const(buttons))
                for (Element *k : stage::keys(ch.channel)) {
                    const double t = stage::keyTime(k) + offset;
                    const quint32 only = getU32(kid(k, 0x05D0));
                    if ((only == 1 && dir < 0) || (only == 2 && dir > 0) || !passed(t))
                        continue;
                    due.append({d.handle, parent, t, nullptr, ch.container->handle, ch.owner.mid(9), stage::channelName(ch.channel)});
                }
            r.actionFrom = to;
            r.actionEntry = 0;
            if (r.direction == 0)
                r.actionFrom = std::numeric_limits<double>::quiet_NaN();
        }
        // In time order along the run (a reverse run passes the later keys first).
        std::stable_sort(due.begin(), due.end(), [&](const Due &a, const Due &b) {
            const DirectorRun r = s->runs.value(a.director);
            return r.direction < 0 && a.director == b.director ? a.time > b.time : a.time < b.time;
        });
        const Handle sh = s->handle;
        for (const Due &x : std::as_const(due)) {
            Scene *now = m_rt.scene(sh);
            if (!now)
                break;
            if (x.key) {
                fired += runActionCommands(*now, x.director, x.parent, x.key);
            } else if (Container *k = m_rt.container(x.container)) {
                if (model::functionItem(const_cast<Element *>(&k->get().el), x.plugin)) {
                    functionParamChanged(*k, x.plugin, x.button, true);
                    ++fired;
                }
            }
        }
        if (!m_rt.scene(sh))
            break; // the scene list changed under a callback
    }
    return fired;
}

Reply Commands::actionPath(Scene &s, Handle director, ParsedCommand &c, int first)
{
    const QList<DirNode> tree = stage::directors(s);
    const DirNode *d = stage::director(tree, director);
    if (!d)
        return fail(why::notInitialized());
    Element *actions = kid(d->dir, 0x042B);
    const QString &v = c.verb;
    const auto noSpaces = [](QString name) { return name.remove(u' '); };
    if (first >= c.steps.size() && c.steps.value(first - 1) == QLatin1String("ACTION")) {
        if (v == QLatin1String("GET")) {
            QString names;
            if (actions)
                for (Element &a : actions->children)
                    if (a.id == 0x02CB)
                        names += QStringLiteral("{%1} ").arg(getString(kid(&a, 0x02B1)));
            return ok(names.isEmpty() ? QStringLiteral("{}") : QStringLiteral("{%1}").arg(names));
        }
        if (v == QLatin1String("ADD")) {
            const QString name = noSpaces(fmt::engineString(c.raw));
            if (name.isEmpty())
                return fail(QStringLiteral("provided arguments do not match command"));
            if (!actions) {
                int at = 0;
                for (int i = 0; i < int(d->dir->children.size()); ++i)
                    if (d->dir->children[size_t(i)].id == 0x042A)
                        at = i + 1;
                d->dir->insertChild(at < int(d->dir->children.size()) ? d->dir->partOfChild(at) : -1, value<quint32>(0x042B, 0));
                actions = kid(d->dir, 0x042B);
            }
            stage::actionIds(m_rt, s, *d);
            actions->appendChild(newChannel(name));
            setU32(actions, getU32(actions) + 1);
            stage::actionIds(m_rt, s, *d);
            m_rt.touch(s);
            command(QStringLiteral("STAGE_EDITOR REBUILD"));
            return ok();
        }
        if (v == QLatin1String("DELETE")) {
            const QString name = noSpaces(fmt::engineString(c.raw));
            QList<ActionId> &ids = stage::actionIds(m_rt, s, *d);
            int index = 0;
            if (actions)
                for (int i = 0; i < int(actions->children.size()); ++i) {
                    Element &a = actions->children[size_t(i)];
                    if (a.id != 0x02CB)
                        continue;
                    if (getString(kid(&a, 0x02B1)) == name) {
                        for (Handle k : ids[index].keys)
                            m_rt.release(k);
                        m_rt.release(ids[index].handle);
                        ids.removeAt(index);
                        actions->removeChild(i);
                        setU32(actions, getU32(actions) - 1);
                        stage::touchLength(s, d->path);
                        m_rt.touch(s);
                        command(QStringLiteral("STAGE_EDITOR REBUILD"));
                        return ok();
                    }
                    ++index;
                }
            return ok(); // an unknown name is no error
        }
        return fail(why::invalidCommand(v));
    }
    QString name = c.steps.value(first);
    if (name.startsWith(u'$'))
        name.remove(0, 1);
    int index = 0;
    if (actions)
        for (Element &a : actions->children)
            if (a.id == 0x02CB) {
                if (getString(kid(&a, 0x02B1)) == name)
                    return actionObject(s, director, index, -1, c, first + 1);
                ++index;
            }
    const bool plain = c.steps.value(first - 1) == QLatin1String("CHANNEL");
    return fail(QStringLiteral("not valid %1 %2").arg(plain ? QStringLiteral("channel") : QStringLiteral("action channel"), name));
}

Reply Commands::actionHandleObject(Scene &s, Handle director, Handle h, ParsedCommand &c, int first)
{
    const QList<DirNode> tree = stage::directors(s);
    const DirNode *d = stage::director(tree, director);
    if (!d)
        return fail(why::notInitialized());
    const QList<ActionId> &ids = stage::actionIds(m_rt, s, *d);
    for (int i = 0; i < ids.size(); ++i) {
        if (ids[i].handle == h)
            return actionObject(s, director, i, -1, c, first);
        if (const int k = int(ids[i].keys.indexOf(h)); k >= 0)
            return actionObject(s, director, i, k, c, first);
    }
    return fail(why::notInitialized());
}

Handle Commands::addActionKey(Scene &s, const DirNode &d, int channel, double time, const QString &name, const QString &text)
{
    Element *ch = channelAt(d.dir, channel);
    Element *list = kid(ch, 0x02AE);
    ActionId &id = stage::actionIds(m_rt, s, d)[channel];
    // Sorted by time; at one time the newest comes first.
    int at = 0;
    for (Element *k : stage::actionKeys(ch)) {
        if (stage::keyTime(k) >= time)
            break;
        ++at;
    }
    list->insertChild(at < int(list->children.size()) ? list->partOfChild(at) : -1, newKey(time, name, text));
    setU32(list, quint32(list->children.size()));
    const Handle h = m_rt.allocate(Obj::ActionKey, s.handle, d.handle);
    id.keys.insert(at, h);
    stage::touchLength(s, d.path);
    m_rt.touch(s);
    command(QStringLiteral("ANIMATION OBJECT_CHANGED #%1 {CKeyframeAction} -1 1").arg(h));
    return h;
}

void Commands::placeActionKey(Scene &s, const DirNode &d, int channel, int key)
{
    Element *list = kid(channelAt(d.dir, channel), 0x02AE);
    ActionId &id = stage::actionIds(m_rt, s, d)[channel];
    Element moved = list->children[size_t(key)];
    const Handle h = id.keys[key];
    const double time = stage::keyTime(&moved);
    list->removeChild(key);
    id.keys.removeAt(key);
    int at = 0;
    for (Element &k : list->children) {
        if (stage::keyTime(&k) >= time)
            break;
        ++at;
    }
    list->insertChild(at < int(list->children.size()) ? list->partOfChild(at) : -1, std::move(moved));
    id.keys.insert(at, h);
    stage::touchLength(s, d.path);
    m_rt.touch(s);
}

Reply Commands::actionObject(Scene &s, Handle director, int channel, int key, ParsedCommand &c, int first)
{
    const QList<DirNode> tree = stage::directors(s);
    const DirNode *d = stage::director(tree, director);
    Element *ch = d ? channelAt(d->dir, channel) : nullptr;
    if (!ch)
        return fail(why::notInitialized());
    const QStringList steps = c.steps.mid(first);
    const QString &v = c.verb;
    const bool get = v == QLatin1String("GET"), set = v == QLatin1String("SET");
    const Handle parent = d->parent >= 0 && tree[d->parent].depth > 0 ? tree[d->parent].handle : 0;
    if (key < 0) {
        if (steps.value(0) == QLatin1String("KEYN")) {
            const int n = steps.value(1).toInt();
            if (n < 0 || n >= stage::actionKeys(ch).size())
                return fail(QStringLiteral("no keyframe at index %1").arg(n));
            return actionObject(s, director, channel, n, c, first + 2);
        }
        if (steps.value(0) == QLatin1String("KEY")) {
            QString name = steps.value(1);
            if (name.startsWith(u'$'))
                name.remove(0, 1);
            const QList<Element *> keys = stage::actionKeys(ch);
            for (int i = 0; i < keys.size(); ++i)
                if (getString(kid(keys[i], 0x05BF)) == name)
                    return actionObject(s, director, channel, i, c, first + 2);
            return fail(QStringLiteral("no keyframe %1").arg(name));
        }
        const QString prop = steps.join(u'*');
        if (prop.isEmpty()) {
            const double local = stage::directorTime(m_rt, s, director) - stage::offsetChain(tree, *d);
            if (v == QLatin1String("GET_SPLINE_INFO"))
                return ok(QStringLiteral("0 1"));
            if (v == QLatin1String("SUB_CHANNELS_POSSIBLE"))
                return ok(QStringLiteral("0"));
            if (v == QLatin1String("ADD_KEYFRAME"))
                return ok(QStringLiteral("#%1").arg(addActionKey(s, *d, channel, std::max(0.0, local), c.args.value(0), QString())));
            if (v == QLatin1String("ADD_KEYFRAME_AT_TIME") || v == QLatin1String("ADD"))
                return ok(QStringLiteral("#%1").arg(addActionKey(s, *d, channel, std::max(0.0, fmt::time(c.args.value(0), m_rt.fieldRate)), c.args.value(1), QString())));
            if (v == QLatin1String("ADD_VALUE"))
                return ok(QStringLiteral("#%1").arg(addActionKey(s, *d, channel, std::max(0.0, fmt::time(c.args.value(0), m_rt.fieldRate)), QString(),
                                                                 fmt::engineString(c.raw.section(u' ', 1)))));
            if (v == QLatin1String("DELETE")) { // the keys; the channel stays
                ActionId &id = stage::actionIds(m_rt, s, *d)[channel];
                for (Handle k : id.keys)
                    m_rt.release(k);
                id.keys.clear();
                Element *list = kid(ch, 0x02AE);
                while (!list->children.empty())
                    list->removeChild(int(list->children.size()) - 1);
                setU32(list, 0);
                stage::touchLength(s, d->path);
                m_rt.touch(s);
                command(QStringLiteral("ANIMATION OBJECT_CHANGED #%1 {CChannelAction} -1 1").arg(id.handle));
                command(QStringLiteral("STAGE_EDITOR REBUILD"));
                return ok();
            }
        }
        if (prop == QLatin1String("OBJECT_TYPE") && get)
            return ok(QStringLiteral("CChannelAction"));
        if (prop == QLatin1String("DATA") && get)
            return ok(QStringLiteral("CChannelAction 0 0 0 0 1 1 0 0 LOOP_FROM_ZERO %1").arg(getU8(kid(ch, 0x02D4))));
        if (prop == QLatin1String("NAME")) {
            if (get)
                return ok(getString(kid(ch, 0x02B1)));
            if (set) {
                setString(kid(ch, 0x02B1), fmt::engineString(c.raw).remove(u' '));
                m_rt.touch(s);
                return ok();
            }
        }
        if (prop == QLatin1String("ALWAYS_EXECUTE_ACTION_AT_0")) {
            if (get)
                return ok(QString::number(getU8(kid(ch, 0x02D4))));
            if (set) {
                setU8(kid(ch, 0x02D4), c.args.value(0).toInt() != 0);
                m_rt.touch(s);
                return ok();
            }
        }
        return fail(why::invalidCommand(v));
    }
    const QList<Element *> keys = stage::actionKeys(ch);
    if (key >= keys.size())
        return fail(QStringLiteral("no keyframe at index %1").arg(key));
    Element *k = keys[key];
    const quint32 mode = modeOf(k);
    const qint32 only = qint32(getU32(kid(k, 0x05D0)));
    const QString modeText = actionModes().value(int(mode), actionModes().first());
    const QString dirText = only >= 0 && only < actionDirections().size() ? actionDirections()[only] : QString::number(only);
    const QString prop = steps.join(u'*');
    if (prop.isEmpty() && v == QLatin1String("DELETE")) {
        ActionId &id = stage::actionIds(m_rt, s, *d)[channel];
        Element *list = kid(ch, 0x02AE);
        m_rt.release(id.keys[key]);
        id.keys.removeAt(key);
        list->removeChild(key);
        setU32(list, quint32(list->children.size()));
        stage::touchLength(s, d->path);
        m_rt.touch(s);
        command(QStringLiteral("ANIMATION OBJECT_CHANGED #%1 {CChannelAction} -1 1").arg(id.handle));
        command(QStringLiteral("STAGE_EDITOR REBUILD"));
        return ok();
    }
    if (prop.isEmpty() && v == QLatin1String("MOVE")) {
        setF64(kid(k, 0x05C6), std::max(0.0, stage::keyTime(k) + fmt::time(c.args.value(0), m_rt.fieldRate)));
        placeActionKey(s, *d, channel, key);
        return ok();
    }
    if (prop == QLatin1String("OBJECT_TYPE") && get)
        return ok(QStringLiteral("CKeyframeAction"));
    if (prop == QLatin1String("DATA") && get)
        return ok(QStringLiteral("KEYFRAME CKeyframeAction {%1} %2 {%3} %4   %5")
                      .arg(getString(kid(k, 0x05BF)), fmt::fixedN(stage::keyTime(k), 14), commandText(k), modeText, dirText));
    if ((prop.isEmpty() && v == QLatin1String("EXECUTE")) || (prop == QLatin1String("EXECUTE") && set)) {
        runActionCommands(s, director, parent, k);
        return ok();
    }
    if (prop == QLatin1String("NAME")) {
        if (get)
            return ok(getString(kid(k, 0x05BF)));
        if (set) {
            setString(kid(k, 0x05BF), fmt::engineString(c.raw));
            m_rt.touch(s);
            return ok();
        }
    }
    if (prop == QLatin1String("TIME")) {
        if (get)
            return ok(fmt::shortDouble(stage::keyTime(k)));
        if (set) {
            setF64(kid(k, 0x05C6), std::max(0.0, fmt::time(c.args.value(0), m_rt.fieldRate)));
            placeActionKey(s, *d, channel, key);
            return ok();
        }
    }
    if (prop == QLatin1String("VALUE")) {
        if (get)
            return ok(commandText(k));
        if (set) {
            Element *list = kid(k, 0x05B1);
            Element *one = kid(list, 0x0210);
            if (!one)
                return fail(why::notAvailable());
            while (list->children.size() > 1)
                list->removeChild(int(list->children.size()) - 1);
            setU32(list, 1);
            setString(kid(one, 0x0212), fmt::engineString(c.raw));
            m_rt.touch(s);
            return ok();
        }
    }
    if (prop == QLatin1String("MODE")) {
        if (get)
            return ok(modeText);
        if (set) {
            if (const int code = int(actionModes().indexOf(c.args.value(0))); code >= 0) // a bad word is ignored
                if (Element *list = kid(k, 0x05B1))
                    for (Element &e : list->children)
                        if (e.id == 0x0210)
                            setU32(kid(&e, 0x0211), quint32(code));
            m_rt.touch(s);
            return ok();
        }
    }
    if (prop == QLatin1String("DIRECTION")) {
        if (get)
            return ok(dirText);
        if (set) {
            setU32(kid(k, 0x05D0), quint32(actionDirections().indexOf(c.args.value(0)))); // a bad word stores −1
            m_rt.touch(s);
            return ok();
        }
    }
    return fail(why::invalidCommand(v));
}

} // namespace obc::native
