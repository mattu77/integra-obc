#include "ScriptSession.h"

#include "TreeCommands.h"
#include "engine/CommandBackend.h"
#include "engine/ReplyParser.h"

#include <QRegularExpression>
#include <QTimer>

namespace obc::script {

State parseState(const QString &payload)
{
    const QString t = payload.trimmed().toUpper();
    if (t == QLatin1String("RUNNING"))
        return State::Running;
    if (t == QLatin1String("EDITING"))
        return State::Editing;
    if (t.contains(QLatin1String("ERROR")))
        return State::Error;
    return State::Unknown;
}

QString stateWord(State s)
{
    switch (s) {
    case State::Running:
        return QStringLiteral("RUNNING");
    case State::Editing:
        return QStringLiteral("EDITING");
    case State::Error:
        return QStringLiteral("RUN_TIME_ERROR");
    case State::Unknown:
        break;
    }
    return {};
}

CompileStatus parseCompileStatus(const QString &payload)
{
    CompileStatus s;
    const QList<ReplyValue> v = ReplyParser::parse(payload);
    if (v.size() < 3)
        return s;
    s.valid = true;
    s.message = v[2].toString();
    s.ok = !s.message.startsWith(QLatin1String("Error"), Qt::CaseInsensitive);
    if (!s.ok) {
        // The compiler's reply keeps the engine's text (VL§11.3), which for an incomplete
        // expression ("x = 1 +") or a misplaced Exit is "internal compiler error": the editor
        // shows it as the syntax error it is.
        s.message.replace(QLatin1String("internal compiler error"),
                          QStringLiteral("syntax error: incomplete expression or misplaced statement"));
        // "(l/c)" at the end is 1-based; the leading numbers are the same, 0-based.
        static const QRegularExpression pos(QStringLiteral(R"(\((\d+)/(\d+)\)\s*$)"));
        const auto m = pos.match(s.message);
        if (m.hasMatch()) {
            s.line = m.captured(1).toInt();
            s.column = m.captured(2).toInt();
        } else {
            s.line = v[0].toInt() + 1;
            s.column = v[1].toInt() + 1;
        }
    }
    return s;
}

QList<Function> parseFunctions(const QString &payload, bool *compileError)
{
    QList<Function> out;
    if (compileError)
        *compileError = payload.trimmed() == QLatin1String("ct_error");
    for (const ReplyValue &g : ReplyParser::parse(payload)) {
        if (!g.isList() || g.items.isEmpty())
            continue;
        out.append({g.at(0).toString(), g.at(1).toInt()});
    }
    return out;
}

QList<Callback> parseCallbacks(const QString &payload)
{
    QList<Callback> out;
    for (const ReplyValue &g : ReplyParser::parse(payload)) {
        if (!g.isList() || g.items.size() < 4)
            continue;
        out.append({g.at(0).toString(), g.at(1).toString(), g.at(2).toInt(), g.at(3).toInt() != 0});
    }
    return out;
}

QList<int> parseTracepoints(const QString &payload)
{
    QList<int> out;
    for (const QString &w : payload.split(u' ', Qt::SkipEmptyParts)) {
        bool ok = false;
        const int n = w.toInt(&ok);
        if (ok && !out.contains(n))
            out.append(n);
    }
    std::sort(out.begin(), out.end());
    return out;
}

TraceHit parseTraceHit(const QString &text)
{
    TraceHit h;
    const QList<ReplyValue> v = ReplyParser::parse(text);
    if (v.size() < 6 || v[0].toString() != QLatin1String("SCRIPT") || v[1].toString() != QLatin1String("VARIABLES"))
        return h;
    h.owner = v[2].toString();
    h.time = v[3].toString().toLongLong();
    h.line = v[4].toInt();
    for (const ReplyValue &g : v[5].items)
        if (g.isList() && g.items.size() >= 2)
            h.variables.append({g.at(0).toString(), g.at(1).toString()});
    h.valid = true;
    return h;
}

QString stripSource(const QString &payload)
{
    QString s = payload;
    if (s.endsWith(u'$'))
        s.chop(1);
    return s;
}

QString normalizeSource(const QString &text)
{
    QString s = text;
    s.remove(QChar(0));
    s.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    s.replace(u'\r', u'\n');
    return s;
}

QString plugin(const QString &owner)
{
    return owner + QStringLiteral("*SCRIPT*PLUGIN");
}

QString instance(const QString &owner)
{
    return owner + QStringLiteral("*SCRIPT*INSTANCE");
}

QString sourceGet(const QString &owner)
{
    return plugin(owner) + QStringLiteral("*SOURCE_CODE GET");
}

QString sourceSet(const QString &owner, const QString &text)
{
    // One pair of quotes around the whole text, no escaping (E§8.2).
    return plugin(owner) + QStringLiteral("*SOURCE_CODE SET \"") + normalizeSource(text) + u'"';
}

QString compile(const QString &owner)
{
    return plugin(owner) + QStringLiteral(" COMPILE");
}

QString compileOnly(const QString &owner)
{
    return plugin(owner) + QStringLiteral(" COMPILESCRIPT 0");
}

QString stop(const QString &owner)
{
    return plugin(owner) + QStringLiteral(" STOP");
}

QString status(const QString &owner)
{
    return plugin(owner) + QStringLiteral(" STATUS");
}

QString compileStatus(const QString &owner)
{
    return plugin(owner) + QStringLiteral(" COMPILESTATUS");
}

QString functions(const QString &owner)
{
    return plugin(owner) + QStringLiteral(" GETFUNCTIONS");
}

QString callbacks(const QString &owner)
{
    return plugin(owner) + QStringLiteral(" GETCALLBACKS");
}

QString tracepoints(const QString &owner)
{
    return plugin(owner) + QStringLiteral(" GET_TRACEPOINTS");
}

QString addTracepoint(const QString &owner, int line)
{
    return plugin(owner) + QStringLiteral(" ADD_TRACEPOINT %1 0").arg(line);
}

QString removeTracepoint(const QString &owner, int line)
{
    return plugin(owner) + QStringLiteral(" REMOVE_TRACEPOINT %1 0").arg(line);
}

QString clearTracepoints(const QString &owner)
{
    return plugin(owner) + QStringLiteral(" CLEAR_TRACEPOINTS");
}

QString nameGet(const QString &owner)
{
    return plugin(owner) + QStringLiteral("*NAME GET");
}

QString nameSet(const QString &owner, const QString &name)
{
    // G8: sanitized like a container name (the engine stores spaces as `_`,
    // T§8) and quoted, so the argument is always one word.
    QString n = cmd::sanitizeName(name);
    n.replace(QRegularExpression(QStringLiteral("\\s")), QStringLiteral("_"));
    return plugin(owner) + QStringLiteral("*NAME SET ") + ReplyParser::quote(n);
}

QString keywords(const QString &owner)
{
    return plugin(owner) + QStringLiteral(" KEYWORDS");
}

QString symbols(const QString &owner)
{
    return plugin(owner) + QStringLiteral(" SYMBOLS");
}

QString addScriptMutation(int container)
{
    return cmd::loc(container) + QStringLiteral("*SCRIPT SET SCRIPT*SCRIPT");
}

QString deleteScriptMutation(int container)
{
    return cmd::loc(container) + QStringLiteral("*SCRIPT DELETE");
}

QString compileAll(const QString &scene)
{
    return scene + QStringLiteral("*CONTAINERSCRIPTS COMPILE_ALL");
}

QString stopAll(const QString &scene)
{
    return scene + QStringLiteral("*CONTAINERSCRIPTS STOP_ALL");
}

QStringList parseKeywords(const QString &payload)
{
    QStringList out;
    for (const ReplyValue &g : ReplyParser::parse(payload))
        if (g.isList() && !g.items.isEmpty()) {
            const QString k = g.at(0).toString();
            if (!k.isEmpty() && !out.contains(k))
                out << k;
        }
    return out;
}

QList<Symbol> parseSymbols(const QString &payload)
{
    QList<Symbol> out;
    for (const ReplyValue &g : ReplyParser::parse(payload)) {
        if (!g.isList() || g.items.size() < 2)
            continue;
        const QString k = g.at(1).toString();
        out.append({g.at(0).toString(), k.isEmpty() ? QChar(u'?') : k.front()});
    }
    return out;
}

int findProcedureLine(const QString &source, const QString &name)
{
    const QRegularExpression re(QStringLiteral(R"(^\s*(sub|function)\s+%1\s*(\(|$))").arg(QRegularExpression::escape(name)),
                                QRegularExpression::CaseInsensitiveOption);
    const QStringList lines = source.split(u'\n');
    for (int i = 0; i < lines.size(); ++i)
        if (re.match(lines[i]).hasMatch())
            return i + 1;
    return 0;
}

// ---------------------------------------------------------------------------

ScriptSession::ScriptSession(CommandBackend *link, QObject *parent)
    : QObject(parent)
    , m_link(link)
{
    qRegisterMetaType<obc::script::CompileStatus>();
    qRegisterMetaType<obc::script::TraceHit>();
    if (m_link)
        connect(m_link, &CommandBackend::engineCommand, this, &ScriptSession::handleEngineCommand);
}

void ScriptSession::end()
{
    if (m_busy > 0)
        --m_busy;
}

void ScriptSession::setOwner(const QString &owner)
{
    if (owner == m_owner)
        return;
    ++m_gen;
    m_owner = owner;
    m_source.clear();
    m_name.clear();
    m_state = State::Unknown;
    m_compile = {};
    m_functions.clear();
    m_callbacks.clear();
    m_tracepoints.clear();
    m_busy = 0;
    if (!m_owner.isEmpty())
        load();
    else
        emit loaded();
}

void ScriptSession::load()
{
    if (!m_link || m_owner.isEmpty())
        return;
    const int gen = m_gen;
    const QString o = m_owner;
    begin();
    m_link->send(sourceGet(o), this, [this, gen](const EngineReply &r) {
        if (gen != m_gen)
            return;
        m_source = r.ok() ? stripSource(r.payload) : QString();
        if (!r.ok())
            emit errorMessage(tr("Cannot read the script: %1").arg(r.errorReason));
    });
    m_link->send(nameGet(o), this, [this, gen](const EngineReply &r) {
        if (gen == m_gen)
            m_name = r.ok() ? r.trimmed() : QString();
    });
    m_link->send(tracepoints(o), this, [this, gen](const EngineReply &r) {
        if (gen == m_gen && r.ok())
            m_tracepoints = parseTracepoints(r.payload);
    });
    readMeta([this, gen] {
        if (gen != m_gen)
            return;
        end();
        emit loaded();
        emit tracepointsChanged();
    });
}

void ScriptSession::readMeta(std::function<void()> after)
{
    const int gen = m_gen;
    const QString o = m_owner;
    m_link->send(status(o), this, [this, gen](const EngineReply &r) {
        if (gen != m_gen)
            return;
        const State s = r.ok() ? parseState(r.payload) : State::Unknown;
        if (s != m_state) {
            m_state = s;
            emit stateChanged(s);
        }
    });
    m_link->send(functions(o), this, [this, gen](const EngineReply &r) {
        if (gen == m_gen)
            m_functions = r.ok() ? parseFunctions(r.payload) : QList<Function>{};
    });
    m_link->send(callbacks(o), this, [this, gen, after](const EngineReply &r) {
        if (gen != m_gen)
            return;
        m_callbacks = r.ok() ? parseCallbacks(r.payload) : QList<Callback>{};
        emit functionsChanged();
        if (after)
            after();
    });
}

void ScriptSession::apply(const QString &textIn, Apply mode)
{
    if (!m_link || m_owner.isEmpty())
        return;
    const QString text = normalizeSource(textIn);
    const QString o = m_owner;
    const int gen = m_gen;
    begin();
    ++m_ownSets;
    // The engine does not broadcast every SET (E§11): forget the expectation
    // after a while so a later change by another client is still noticed.
    QTimer::singleShot(1500, this, [this, gen] {
        if (gen == m_gen)
            m_ownSets = 0;
    });
    m_link->send(sourceSet(o, text), this, [this, gen, text](const EngineReply &r) {
        if (gen != m_gen)
            return;
        if (r.ok())
            m_source = text;
        else
            emit errorMessage(tr("Cannot set the script source: %1").arg(r.errorReason));
    });
    // The engine kept tracepoints across a SET but line numbers may have
    // moved: re-send our list (UI §5.4).
    if (!m_tracepoints.isEmpty()) {
        m_link->send(clearTracepoints(o));
        for (int l : std::as_const(m_tracepoints))
            m_link->send(addTracepoint(o, l));
    }
    if (mode == Apply::SetOnly) {
        readMeta([this, gen] {
            if (gen == m_gen)
                end();
        });
        return;
    }
    if (mode == Apply::CompileAndRun) {
        m_link->send(compile(o));
        m_link->send(compileStatus(o), this, [this, gen](const EngineReply &r) {
            if (gen != m_gen)
                return;
            m_compile = r.ok() ? parseCompileStatus(r.payload) : CompileStatus{};
        });
    } else {
        // COMPILESCRIPT answers like COMPILESTATUS and leaves the run state alone.
        m_link->send(compileOnly(o), this, [this, gen](const EngineReply &r) {
            if (gen != m_gen)
                return;
            m_compile = r.ok() ? parseCompileStatus(r.payload) : CompileStatus{};
        });
    }
    readMeta([this, gen] {
        if (gen != m_gen)
            return;
        end();
        emit compiled(m_compile);
    });
}

void ScriptSession::stopScript()
{
    if (!m_link || m_owner.isEmpty())
        return;
    const int gen = m_gen;
    begin();
    m_link->send(stop(m_owner));
    readMeta([this, gen] {
        if (gen == m_gen)
            end();
    });
}

void ScriptSession::toggleTracepoint(int line)
{
    if (!m_link || m_owner.isEmpty() || line < 1)
        return;
    if (m_tracepoints.contains(line)) {
        m_tracepoints.removeAll(line);
        m_link->send(removeTracepoint(m_owner, line));
    } else {
        m_tracepoints.append(line);
        std::sort(m_tracepoints.begin(), m_tracepoints.end());
        m_link->send(addTracepoint(m_owner, line));
    }
    emit tracepointsChanged();
}

void ScriptSession::clearAllTracepoints()
{
    if (!m_link || m_owner.isEmpty())
        return;
    m_tracepoints.clear();
    m_link->send(clearTracepoints(m_owner));
    emit tracepointsChanged();
}

void ScriptSession::rename(const QString &name)
{
    if (!m_link || m_owner.isEmpty() || cmd::sanitizeName(name).isEmpty())
        return;
    m_link->post(nameSet(m_owner, name));
    m_name = cmd::sanitizeName(name);
}

void ScriptSession::handleEngineCommand(const QString &textIn)
{
    if (m_owner.isEmpty())
        return;
    const QString text = textIn.trimmed();
    if (text.startsWith(QLatin1String("SCRIPT SET "))) {
        if (text.section(u' ', 2, 2) != m_owner)
            return;
        // Our own SET broadcasts this too (not always, E§11): only a broadcast
        // with no own SET outstanding means another client changed it.
        if (m_ownSets > 0) {
            --m_ownSets;
            return;
        }
        emit changedElsewhere();
        return;
    }
    if (text.startsWith(QLatin1String("NO_DELAY SCRIPT REFRESH"))) {
        if (!busy()) {
            const int gen = m_gen;
            readMeta([this, gen] {
                if (gen == m_gen)
                    emit functionsChanged();
            });
        }
        return;
    }
    if (text.startsWith(QLatin1String("SCRIPT VARIABLES"))) {
        const TraceHit h = parseTraceHit(text);
        if (h.valid && h.owner == m_owner)
            emit traceHit(h);
    }
}

} // namespace obc::script
