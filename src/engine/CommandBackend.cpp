#include "CommandBackend.h"

#include <QImage>
#include <QRegularExpression>

namespace obc {

namespace reply {

std::optional<int> toInt(const EngineReply &r)
{
    if (r.error || r.transportError)
        return std::nullopt;
    bool ok = false;
    const int v = r.payload.trimmed().toInt(&ok);
    if (!ok)
        return std::nullopt;
    return v;
}

bool isHandle(const QString &s)
{
    static const QRegularExpression re(QStringLiteral("^#\\d+$"));
    return re.match(s).hasMatch();
}

std::optional<QString> toHandle(const EngineReply &r)
{
    if (r.error || r.transportError)
        return std::nullopt;
    QString t = r.payload.trimmed();
    if (t.startsWith(QLatin1String("SCENE*")))
        t = t.mid(6);
    if (!t.isEmpty() && t.front().isDigit())
        t.prepend(u'#');
    if (!isHandle(t))
        return std::nullopt;
    return t;
}

std::optional<QString> toUuid(const EngineReply &r)
{
    if (r.error || r.transportError)
        return std::nullopt;
    static const QRegularExpression re(
        QStringLiteral("^<[0-9A-Fa-f]{8}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{16}>$"));
    const QString t = r.payload.trimmed();
    if (!re.match(t).hasMatch())
        return std::nullopt;
    return t;
}

std::optional<QString> toText(const EngineReply &r)
{
    if (r.error || r.transportError)
        return std::nullopt;
    return r.payload.trimmed();
}

} // namespace reply

namespace {

// Local paths as they are (the native backend; NB§3.2).
class IdentityPaths : public PathService
{
public:
    QString archivePath(const QString &localPath) const override { return localPath; }
    QString importPath(const QString &localPath) const override { return localPath; }
};

} // namespace

CommandBackend::CommandBackend(QObject *parent)
    : QObject(parent)
{
    qRegisterMetaType<obc::EngineInfo>();
    qRegisterMetaType<obc::EngineReply>();
    qRegisterMetaType<obc::BackendState>();
}

CommandBackend::~CommandBackend() = default;

QString CommandBackend::displayName() const
{
    const BackendCapabilities c = capabilities();
    const QString product = c.tokenValue(QStringLiteral("product"));
    if (!product.isEmpty())
        return QString(product).replace(u'_', u' ') + u' ' + c.tokenValue(QStringLiteral("version"));
    return QStringLiteral("Viz Engine %1").arg(engineInfo().version);
}

QString BackendCapabilities::tokenValue(const QString &name) const
{
    const QString prefix = name + u'=';
    for (const QString &t : tokens)
        if (t.startsWith(prefix))
            return t.mid(prefix.size());
    return {};
}

BackendCapabilities BackendCapabilities::fromEngineTokens(const QString &line)
{
    // SG§3.1: `name` or `name=value` tokens; the Viz column of NB§1.3 is the start.
    BackendCapabilities c;
    c.tokens = line.simplified().split(u' ', Qt::SkipEmptyParts);
    if (c.tokens.isEmpty())
        return c;
    // An OBC renderer: NB§1.3's native column unless a token says otherwise.
    c.hasScripting = c.hasToken(QStringLiteral("scripting"));
    c.canMergeGeometry = c.hasToken(QStringLiteral("merge-geometry"));
    c.canUngroupSubscene = c.hasToken(QStringLiteral("ungroup-subscene"));
    c.worldSpaceAlwaysValid = c.hasToken(QStringLiteral("world-space"));
    c.rendersWithoutView = c.hasToken(QStringLiteral("renders-without-view"));
    c.pushesPlaybackState = c.hasToken(QStringLiteral("push-state"));
    c.pushesPropertyChanges = false;
    c.perClientUndo = c.hasToken(QStringLiteral("per-client-undo"));
    c.rendererEditor = c.hasToken(QStringLiteral("renderer-editor"));
    c.localPaths = c.tokenValue(QStringLiteral("paths")) == QLatin1String("local");
    c.canWriteEngineConfig = c.tokenValue(QStringLiteral("config")) == QLatin1String("obc");
    // The view: a foreign window only when the engine offers window parenting (SV§10.3).
    c.hostsForeignWindow = c.hasToken(QStringLiteral("view=window-x11")) || c.hasToken(QStringLiteral("view=window-win32"));
    c.sharedWithOtherClients = true; // scenes are shared on the engine's GUI port (SG§6)
    c.iconSource = c.tokenValue(QStringLiteral("icons")) == QLatin1String("rendered") ? IconSource::OwnRendered : IconSource::Engine6998;
    return c;
}

QImage CommandBackend::snapshotFrame(QSize size)
{
    Q_UNUSED(size);
    return {};
}

QImage CommandBackend::grabSceneFrame(bool withOverlays)
{
    Q_UNUSED(withOverlays);
    return {};
}

const PathService *CommandBackend::paths() const
{
    static const IdentityPaths identity;
    return &identity;
}

QString CommandBackend::refusalReason(const QString &command)
{
    // Fast path for the bulk of the traffic (NF§1: a GET costs microseconds):
    // object locations ("#123*…") can only hit the POPUP_SELECT, NUL and
    // error-echo rules below.
    {
        qsizetype i = 0;
        while (i < command.size() && command[i].isSpace())
            ++i;
        if (command.mid(i, 3) == QLatin1String("-1 "))
            i += 3;
        while (i < command.size() && (command[i] == u'@' || command[i].isSpace()))
            ++i;
        if (i < command.size() && command[i] == u'#' && !command.contains(QLatin1String("POPUP_SELECT"), Qt::CaseInsensitive)
            && !command.contains(QLatin1String("ERROR"), Qt::CaseInsensitive) && !command.contains(QChar(0)))
            return {};
    }
    // Normalise: drop a leading "-1 " the caller may have added, '@' meta
    // prefixes, collapse whitespace, compare case-insensitively.
    QString c = command.simplified();
    if (c.startsWith(QLatin1String("-1 ")))
        c = c.mid(3);
    while (c.startsWith(u'@'))
        c.remove(0, 1);
    c = c.toUpper();
    static const QRegularExpression mainExit(QStringLiteral(R"(^MAIN\s*[ *]\s*EXIT(\s|$))"));
    static const QRegularExpression poolsCleanup(QStringLiteral(R"(^POOLS\s*[ *]\s*CLEANUP(\s|$))"));
    if (mainExit.match(c).hasMatch())
        return QStringLiteral("MAIN EXIT would stop the engine for every client");
    if (poolsCleanup.match(c).hasMatch())
        return QStringLiteral("POOLS CLEANUP can free scenes that other clients still use");
    // The engine's own director popup: a stray director appeared after it
    // (animation-commands.md §3.4).
    static const QRegularExpression popupSelect(QStringLiteral(R"((^|[ *])POPUP_SELECT(\s|$))"));
    if (popupSelect.match(c).hasMatch())
        return QStringLiteral("POPUP_SELECT drives the engine's own director popup (animation-commands.md §3.4)");
    // OBC draws its own Stage and never creates engine dopesheet editors (M5-Q1).
    static const QRegularExpression dopesheet(QStringLiteral(R"(^EDITOR\s+CREATE\s+DOPESHEET(\s|$))"));
    if (dopesheet.match(c).hasMatch())
        return QStringLiteral("OBC never creates an engine dopesheet editor (QUESTIONS.md M5-Q1)");
    // M6 hazards (editor-commands-m6.md §0).
    static const QRegularExpression modeSwitch(QStringLiteral(R"(^MAIN\s*[ *]\s*(SWITCH_\w*|ON_AIR)(\s|$))"));
    if (modeSwitch.match(c).hasMatch())
        return QStringLiteral("switches the whole engine into Post / Edit / External / On Air mode (E§0)");
    static const QRegularExpression restart(QStringLiteral(R"(^MAIN\s*[ *]\s*RESTART(\s|$))"));
    if (restart.match(c).hasMatch())
        return QStringLiteral("MAIN RESTART exits and restarts the engine (E§0)");
    static const QRegularExpression postMode(QStringLiteral(R"(^RENDERER\s*\*\s*POST_MODE\s+SET(\s|$))"));
    static const QRegularExpression record(QStringLiteral(R"(^RENDER_TO_DISK\s*[ *]\s*(RECORD|STOP)(\s|$))"));
    if (postMode.match(c).hasMatch() || record.match(c).hasMatch())
        return QStringLiteral("takes the renderer over / writes clips (E§0)");
    static const QRegularExpression cfgFile(QStringLiteral(R"(^CONFIGURATION\s*[ *]\s*(SAVE|LOAD|RESET)(\s|$))"));
    if (cfgFile.match(c).hasMatch())
        return QStringLiteral("rewrites or replaces the engine's configuration file (E§0)");
    static const QRegularExpression cfgSet(QStringLiteral(R"(^CONFIGURATION\s*\*\s*(\S+)\s+SET(\s|$))"));
    if (const auto m = cfgSet.match(c); m.hasMatch() && !isConfigurationWriteAllowed(m.captured(1)))
        return QStringLiteral("CONFIGURATION*%1 SET is not on the editor's whitelist; the engine may persist it (E§0, E§9.3)")
            .arg(m.captured(1));
    // Engine-side asset deletes by path: the asset-server client (with its
    // confirmations) is the only way OBC deletes assets. Container property
    // deletes (#c*SUBSCENE DELETE, #c*GEOM DELETE …) are not pool commands.
    static const QRegularExpression poolDelete(QStringLiteral(
        R"(^(MAIN|SCENE|IMAGE|GEOM|FONT|MATERIAL|MATERIAL_DEFINITION|AUDIO_CLIP|VIDEO_CLIP|CLIP|SUBSTANCE|ARCHIVE)(\*\S*)?\s+(FORCE_)?DELETE(\s|$))"));
    if (poolDelete.match(c).hasMatch())
        return QStringLiteral("deletes assets in the asset server by engine path; use the asset-server client (E§0)");
    static const QRegularExpression dbSession(QStringLiteral(
        R"(^DATABASE\s*(\s(CONNECT|DISCONNECT|RECONNECT|SYNC_CONNECTION)(\s|$)|\*\s*ROOT\s+SET(\s|$)|\*\s*USER\s+PWD(\s|$)|\*\s*EXPIRATION_DATE(\s|$)))"));
    if (dbSession.match(c).hasMatch())
        return QStringLiteral("changes the engine's own asset-server session (E§0)");
    static const QRegularExpression preview(QStringLiteral(R"(^(IMAGE|GEOM|FONT|SCENE|MAIN|SUBSTANCE)\s*[ *]\s*PREVIEW(\s|$))"));
    if (preview.match(c).hasMatch())
        return QStringLiteral("PREVIEW answers raw binary without a request id and breaks the text channel (E§0)");
    // SSE§6: no SNAPSHOT verb reaches an engine (EDITOR*n SNAPSHOT is a crash suspect,
    // E-crash 2026-10-19), except the Scene Editor's Snap: `IMAGE SNAPSHOT "IMAGE*<path>"
    // RGB|RGBA <w> <h>` with 1 <= w, h <= 8192.
    static const QRegularExpression snapshot(QStringLiteral(R"((^|[\s*])SNAPSHOT(\s|$))"));
    if (snapshot.match(c).hasMatch()) {
        static const QRegularExpression snap(QStringLiteral(R"(^IMAGE SNAPSHOT "IMAGE\*[^"*]+" RGBA? ([1-9]\d{0,3}) ([1-9]\d{0,3})$)"));
        const auto m = snap.match(c);
        if (!m.hasMatch() || m.captured(1).toInt() > 8192 || m.captured(2).toInt() > 8192)
            return QStringLiteral("only the Scene Editor's IMAGE SNAPSHOT (1…8192 pixels) is sent; other SNAPSHOT commands are refused (SSE§6)");
    }
    static const QRegularExpression undoOff(QStringLiteral(R"(^UNDOREDO\s*\*\s*ENABLED\s+SET(\s|$))"));
    if (undoOff.match(c).hasMatch())
        return QStringLiteral("OBC never switches the engine's undo recording (E§1.1)");
    if (command.contains(QChar(0)))
        return QStringLiteral("command contains a NUL character");
    // An engine error echo looks like "ERROR <cmd > : reason". Seeing it inside
    // a command means a failed reply was spliced into a location or argument.
    static const QRegularExpression errorEcho(QStringLiteral(R"(ERROR\s*<)"));
    if (errorEcho.match(command).hasMatch())
        return QStringLiteral("command contains an engine ERROR reply (refusing to splice it into a command)");
    return {};
}

bool CommandBackend::isCommunicationWrite(const QString &command)
{
    static const QRegularExpression re(QStringLiteral(
        R"(^\s*@*\s*CONFIGURATION\s*\*\s*COMMUNICATION\s*\*\s*(GFX_CHANNEL_TCP_PORT|SERVICE|ENABLE_UDP_MULTICAST|UDP_MULTICAST_PORT|MULTICAST_IP|)"
        R"(MUX_TCP_ISOLATED_PORT|MUX_TCP_SHARED_PORT|MUX_TCP_FIXED_PORT|PREVIEW_TCP_PORT|SMM_MULTICAST_ADDRESS|SMM_MULTICAST_SERVICE|)"
        R"(SMM_UDP_SERVICE|SMM_TCP_SERVICE|SMM_LOG_MODE)\s+SET\s+[0-9A-Za-z.]+\s*$)"));
    return re.match(command).hasMatch() && !command.contains(QChar(0)) && !command.contains(u'\n');
}

bool CommandBackend::isConfigurationWriteAllowed(const QString &keyIn)
{
    // The M6 whitelist (E§9.3): import / archive path aliases, the default
    // import path and the default import type. Everything else is read-only.
    const QString key = keyIn.trimmed().toUpper();
    static const QRegularExpression alias(QStringLiteral(R"(^IMPORT\*([1-9]|10)\*(ALIAS|PATH|TYPE)$)"));
    static const QRegularExpression archive(QStringLiteral(R"(^ARCHIVE\*[1-5]\*(ALIAS|PATH)$)"));
    static const QRegularExpression liveIn(QStringLiteral(
        R"(^OBC_LIVEIN\*([1-9]|[12][0-9]|3[0-2])\*(SOURCE|WIDTH|HEIGHT|FPS|PIXELFORMAT|INPUTFORMAT|LATENCY|LOOP|DEINTERLACE|RECONNECT)$)"));
    return alias.match(key).hasMatch() || archive.match(key).hasMatch()
           || key == QLatin1String("IMPORT*PATH_DEFAULT") || key == QLatin1String("IMPORT_DEFAULT_TYPE")
           || key == QLatin1String("OBC_REFLECTIONS") // OBC renderers only (capability rt-reflections)
           || key == QLatin1String("OBC_SAVE_AS_VIZ") // capability save-as-viz (vdb-container.md V§5.6)
           || liveIn.match(key).hasMatch() || key == QLatin1String("OBC_LIVEIN*INACTIVE_MODE") // capability live-inputs (live-sources.md LS§4)
           || key == QLatin1String("OBC_CLIPIN*ROOT") || key == QLatin1String("OBC_CLIPIN*ALIASES") || key == QLatin1String("OBC_CLIPIN*CHANNELS")
           || key == QLatin1String("OBC_CLIPIN*BUFFER") || key == QLatin1String("OBC_CLIPIN*LOAD_ON_SCENE_LOAD"); // capability clip-channels (clip-players.md CP§4)
}

} // namespace obc
