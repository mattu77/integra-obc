// NC§2, §3, §23: engine-only objects, the handshake reads, the catalogue,
// the configuration store.
#include "AssetStore.h"
#include "Catalog.h"
#include "Commands.h"
#include "LiveInputControl.h"

#include "engine/CommandBackend.h"
#include "gh/GhAsset.h"
#include "platform/XdgDirs.h"

#include <QDir>
#include <QHash>
#include <QRegularExpression>
#include <QSettings>

namespace obc::native {

namespace {

// The recorded engine values (E§9.2), Linux paths where they are paths (NB§3.4).
const QHash<QString, QString> &configDefaults()
{
    static const QHash<QString, QString> d = [] {
        QHash<QString, QString> m{
            {QStringLiteral("TREE_COLORS"), QStringLiteral("36393d 607d8b EE6FFF FD7375 E91E63 2A2E31 6247CE 77EDF6 4CAF50 77F6AC F7DD72 F79C72 795548 FFFFFF FFE5B4 00ACC1")},
            {QStringLiteral("TREE_COLORS_ACTIVE_NUM"), QStringLiteral("4")},
            {QStringLiteral("TREE_COLORS_TEXT"), QStringLiteral(" {}  {}  {}  {}  {}  {}  {}  {}  {}  {}  {}  {}  {}  {}  {}  {}")},
            {QStringLiteral("MERGE_MODE"), QStringLiteral("M_W_ACT_EVENTS")},
            {QStringLiteral("SPLIT_MODE"), QStringLiteral("S")},
            {QStringLiteral("COLOR_SPACE"), QStringLiteral("RGB")},
            {QStringLiteral("UPDATE_CONTROL_TEXT"), QStringLiteral("0")},
            {QStringLiteral("SCENE_DEFAULTS*SHOW_MERGE_STYLE_DIALOG"), QStringLiteral("1")},
            {QStringLiteral("GUI_USE_CLASSIC_ICONS"), QStringLiteral("0")},
            {QStringLiteral("GUI_SHOW_BLUR_FONTS"), QStringLiteral("1")},
            {QStringLiteral("GUI_SHOW_OUTLINE_FONTS"), QStringLiteral("1")},
            {QStringLiteral("IMPORT_DEFAULT_TYPE"), QStringLiteral("ARCHIVE")},
            {QStringLiteral("DATABASE*FOLDER_MOVE_MODE"), QStringLiteral("NORMAL")},
            {QStringLiteral("GUI_TIMEOUT"), QStringLiteral("180000")},
            {QStringLiteral("COMMUNICATION*PERFORMANCE_GUI_INTERVAL"), QStringLiteral("50")},
            {QStringLiteral("IMPORT*PATH_DEFAULT"), QDir::homePath()},
            {QStringLiteral("SCENE_DEFAULTS*RENDERENGINE_VERSION"), QStringLiteral("V4")},
            {QStringLiteral("SCENE_DEFAULTS*ANIMATION_SPEED"), QStringLiteral("1")},
            {QStringLiteral("SCENE_DEFAULTS*CAMERA_NEAR"), QStringLiteral("50")},
            {QStringLiteral("SCENE_DEFAULTS*CAMERA_FAR"), QStringLiteral("20000")},
            {QStringLiteral("SCENE_DEFAULTS*BACKGROUND_COLOR"), QStringLiteral("000000")},
            // Global Media Assets (ui/global-media-assets.md GMA§2.1, §2.2 [V]).
            {QStringLiteral("SCENE_DEFAULTS*SHOW_DVE_CHANNELS"), QStringLiteral("1")},
            {QStringLiteral("VIDEO*VBI_CONTROL_LAYER"), QStringLiteral("-1")},
            {QStringLiteral("CLOCK_FORMAT*1"), QStringLiteral("hh:mm:ss")},
            {QStringLiteral("3DIMPORT_OPTIONS_OBJ*UNIFY"), QStringLiteral("1")},
            {QStringLiteral("3DIMPORT_OPTIONS_DXF*UNIFY"), QStringLiteral("1")},
            {QStringLiteral("3DIMPORT_OPTIONS_3DS*UNIFY"), QStringLiteral("1")},
            {QStringLiteral("DEFAULT_FONT_IMPORT_DB_LOCATION"), QStringLiteral("Fonts")},
            {QStringLiteral("RENDER_OPTION*KEEP_EDITING_ASPECT"), QStringLiteral("OFF")},
            {QStringLiteral("VIDEO*OUTPUT"), QStringLiteral("1080I_5000_SMPTE274")},
            {QStringLiteral("VIDEO*OUTPUT_INTERLACED"), QStringLiteral("1")},
            {QStringLiteral("VIDEO*SOFTWARE_IO_MODE"), QStringLiteral("NONE")},
            {QStringLiteral("GUI_SCRIPT_MIDDLEMOUSECOPY"), QStringLiteral("0")},
            {QStringLiteral("FONT_IMPORT_BLUR"), QStringLiteral("1 1 1 1")},
            {QStringLiteral("FONT_IMPORT_OUTLINE"), QStringLiteral("1 1 1")},
            {QStringLiteral("IMAGE_LAYER_IMPORT_STYLE"), QStringLiteral("FULLSIZE")},
            {QStringLiteral("LOCAL_DATA*RENDER_TO_DISK_PATH"), QDir::homePath()},
            {QStringLiteral("DATABASE*GLOBAL_TIMEOUT"), QStringLiteral("30")},
            {QStringLiteral("DATABASE*OPENSERVER_TIMEOUT"), QStringLiteral("15")},
            {QStringLiteral("DATABASE*FAILOVER"), QString()},
            {QStringLiteral("DATA_ROOT_DIRECTORY"), QStringLiteral("./data")},
            {QStringLiteral("CFG_FILE_PATH"), QString()},
        };
        static const char *types[] = {"FONT", "IMAGE", "GEOM", "SCENE", "AUDIO_CLIP", "ARCHIVE", "VIDEO_CLIP", "SUBSTANCE", "FONT", "IMAGE"};
        for (int i = 1; i <= 10; ++i) {
            m.insert(QStringLiteral("IMPORT*%1*ALIAS").arg(i), QString());
            m.insert(QStringLiteral("IMPORT*%1*PATH").arg(i), QString());
            m.insert(QStringLiteral("IMPORT*%1*TYPE").arg(i), QString::fromLatin1(types[i - 1]));
        }
        for (int i = 1; i <= 5; ++i) {
            m.insert(QStringLiteral("ARCHIVE*%1*ALIAS").arg(i), QString());
            m.insert(QStringLiteral("ARCHIVE*%1*PATH").arg(i), QString());
        }
        return m;
    }();
    return d;
}

QString configValue(const QString &key)
{
    QSettings s(obc::platform::userSettingsFormat(), QSettings::UserScope, QStringLiteral("Integra"), QStringLiteral("OBC Editor"));
    return s.value(QStringLiteral("native/config/") + QString(key).replace(u'*', u'/'), configDefaults().value(key)).toString();
}

} // namespace

QString engineConfigValue(const QString &key)
{
    return configValue(key);
}

Reply Commands::mainGroup(ParsedCommand &c)
{
    const QString loc = c.location;
    const QString &v = c.verb;
    const QString root = c.steps.first();
    const bool get = v == QLatin1String("GET");
    auto notAvailable = [] { return fail(why::notAvailable()); };
    // Live inputs: the hardware counts and the configuration's channel keys (live-inputs.md LI§2.7, §2.8).
    // Clip channels: hardware, the configuration's "Clip Input" keys, OBC's OBC_CLIPIN keys (CL§2.8, CP§4.1).
    if (std::optional<Reply> r = clipMainRead(c))
        return *r;
    if (std::optional<Reply> r = liveMainRead(c))
        return *r;

    if (root == QLatin1String("MAIN")) {
        if (loc == QLatin1String("MAIN") && v == QLatin1String("VERSION"))
            return ok(QStringLiteral("Version: OBC " OBC_VERSION));
        if (loc == QLatin1String("MAIN*STARTUP_MODE") && get)
            return ok(QStringLiteral("ARTIST"));
        if (loc == QLatin1String("MAIN") && v == QLatin1String("IS_ON_AIR"))
            return ok(QStringLiteral("0"));
        if (loc == QLatin1String("MAIN") && v == QLatin1String("IS_RENDERER_READY"))
            return ok(QStringLiteral("1"));
        if (loc == QLatin1String("MAIN*GUI*PID"))
            return ok();
        if (loc == QLatin1String("MAIN*SYSTEM_GLOBALS*OUTPUT_SIZE") && get) {
            const QString fmt = configValue(QStringLiteral("VIDEO*OUTPUT"));
            const int lines = fmt.section(u'_', 0, 0).left(fmt.section(u'_', 0, 0).size() - 1).toInt();
            const int h = lines > 0 ? lines : 1080;
            const int w = h == 720 ? 1280 : (h == 576 ? 720 : (h == 486 ? 720 : (h == 2160 ? 3840 : 1920)));
            return ok(QStringLiteral("%1 %2").arg(w).arg(h));
        }
        if (loc == QLatin1String("MAIN") && v == QLatin1String("GET_MOCKED_PLUGINS"))
            return ok(catalog().mockedPlugins());
        if (loc == QLatin1String("MAIN*OBC_SAVED_BY") && get) {
            // V§5.6 (an OBC addition): `MAIN*OBC_SAVED_BY GET <uuid>` → `app=<name>;ver=<version>` of the
            // application that saved the stored file last, plus `;warning=<text>` when overwriting it
            // with this renderer may lose data. Empty when the file or its writer is not known.
            AssetStore *store = m_in.assetStore();
            bool okId = false;
            const codec::AssetId id = codec::AssetId::parse(c.args.value(0), &okId);
            if (!okId || id.isNull())
                return fail(QStringLiteral("a file id expected"));
            if (!store || !store->isOnline())
                return fail(QStringLiteral("not logged in to the asset server"));
            return later([store, id](std::function<void(Reply)> done) {
                store->versionUnit(id, [done](const QByteArray &unit) {
                    const gh::SavedBy by = gh::savedBy(unit);
                    if (!by.known())
                        return done(ok());
                    QString text = QStringLiteral("app=%1;ver=%2").arg(by.app, by.version);
                    const QString warning = gh::overwriteWarning(by, QStringLiteral(OBC_VERSION));
                    if (!warning.isEmpty())
                        text += QStringLiteral(";warning=") + warning;
                    done(ok(text));
                });
            });
        }
        if (loc == QLatin1String("MAIN*ONAIR"))
            return notAvailable();
        if (loc == QLatin1String("MAIN*FILENAME_FROM_UUID"))
            return notAvailable();
        return fail(why::invalidCommand(v));
    }
    if (root == QLatin1String("KEY2"))
        return notAvailable(); // E-01: no licence of any kind (N§1.4)
    if (root == QLatin1String("TRIO") && loc == QLatin1String("TRIO*ACTIVE") && get)
        return ok(QStringLiteral("0"));
    if (root == QLatin1String("CONFIGURATION")
        && (c.steps.value(1) == QLatin1String("OBC_LIVEIN") || c.steps.value(1) == QLatin1String("OBC_LIVEIN_DEVICES"))) {
        // OBC's Live channel sources (live-sources.md LS§4): answered by the host's control.
        LiveInputControl *lc = m_in.liveInputControl();
        const QString key = c.steps.mid(1).join(u'*');
        if (!lc)
            return notAvailable();
        if (get) {
            const std::optional<QString> r = lc->get(key);
            return r ? ok(*r) : fail(why::invalidCommand(v));
        }
        if (v == QLatin1String("SET")) {
            const QString e = lc->set(key, fmt::engineString(c.raw));
            return e.isEmpty() ? ok() : fail(e);
        }
        return fail(why::invalidCommand(v));
    }
    if (root == QLatin1String("CONFIGURATION")) {
        const QString key = c.steps.mid(1).join(u'*');
        if (get) {
            if (!configDefaults().contains(key))
                return fail(why::invalidCommand(v));
            if (key == QLatin1String("VIDEO*OUTPUT_INTERLACED")) {
                const QString f = configValue(QStringLiteral("VIDEO*OUTPUT"));
                return ok(f.section(u'_', 0, 0).endsWith(u'I') ? QStringLiteral("1") : QStringLiteral("0"));
            }
            return ok(configValue(key));
        }
        if (v == QLatin1String("SET")) {
            if (!CommandBackend::isConfigurationWriteAllowed(key))
                return fail(why::notAvailable());
            QSettings s(obc::platform::userSettingsFormat(), QSettings::UserScope, QStringLiteral("Integra"), QStringLiteral("OBC Editor"));
            s.setValue(QStringLiteral("native/config/") + QString(key).replace(u'*', u'/'), fmt::engineString(c.raw));
            return ok();
        }
        return fail(why::invalidCommand(v));
    }
    if (root == QLatin1String("RENDER_TO_DISK")) {
        if (loc == QLatin1String("RENDER_TO_DISK") && v == QLatin1String("GET_BUILT_IN"))
            return ok();
        if (loc == QLatin1String("RENDER_TO_DISK*FRAME_FORMAT") && get)
            return ok(QStringLiteral("FRAMES_FULLRATE"));
        if (loc == QLatin1String("RENDER_TO_DISK*PIXEL_FORMAT") && get)
            return ok(QStringLiteral("RGB"));
        if (loc == QLatin1String("RENDER_TO_DISK*RESOLUTION") && get) {
            ParsedCommand size = ParsedCommand::parse(QStringLiteral("MAIN*SYSTEM_GLOBALS*OUTPUT_SIZE GET"));
            return mainGroup(size);
        }
        if (loc == QLatin1String("RENDER_TO_DISK*CLIP_NAME") && get)
            return ok();
        return notAvailable();
    }
    if (root == QLatin1String("RENDERER")) {
        if (c.steps.size() >= 2 && v == QLatin1String("GET_OBJECT"))
            return ok(); // E-10
        // `RENDERER*VIDEO*CLIPIN*…` reaches the main scene only on air; elsewhere the engine
        // answers with its function location (CL§1.1 [V]; MAIN_SCENE*… is the documented form).
        if (c.steps.value(1) == QLatin1String("VIDEO") && (c.steps.value(2) == QLatin1String("CLIPIN") || c.steps.value(2) == QLatin1String("VIDEOIN")))
            return fail(why::atLocation(QStringLiteral("<FUNC>")));
        if (loc == QLatin1String("RENDERER*UPDATE"))
            return ok(); // E-21
        return notAvailable();
    }
    if (loc == QLatin1String("GLOBAL*IGNORE_GUI_REBUILD") || loc == QLatin1String("SCENE_EDITOR*UPDATE"))
        return ok(); // E-19, E-20
    if (loc == QLatin1String("SCENE_EDITOR*COORDINATE_SYSTEM") && get)
        return ok(QStringLiteral("PARENT")); // X-15
    if (root == QLatin1String("EDITOR")) {
        // E-11 … E-13 (the editor uses createSceneView(); the Viz adapter sends these).
        if (loc == QLatin1String("EDITOR") && v == QLatin1String("INFO")) {
            QStringList lines;
            for (const Runtime::View &view : m_rt.views)
                if (view.editor)
                    lines << QStringLiteral("nr:%1 type=<SCENE_EDITOR>").arg(view.number);
            return ok(lines.join(QStringLiteral("\n ")));
        }
        if (loc == QLatin1String("EDITOR") && v == QLatin1String("CREATE")) {
            if (c.args.value(0) == QLatin1String("SCENE")) {
                m_rt.ensureView(1);
                return ok(QStringLiteral("EDITOR*1"));
            }
            return notAvailable();
        }
        return notAvailable();
    }
    if ((root == QLatin1String("GEOM") || root == QLatin1String("FUNCTION") || root == QLatin1String("SHADER")
         || root == QLatin1String("RENDERER_SHADER_PLUGIN") || root == QLatin1String("IMAGE"))
        && v == QLatin1String("GET_BUILT_IN_GROUPS")) {
        const QString key = c.text.simplified();
        return ok(catalog().builtInGroups(key));
    }
    return fail(why::invalidCommand(v));
}

Reply Commands::builtInGroup(ParsedCommand &c)
{
    // BUILT_IN*<KIND>*<Name>*GUI_TYPE|TABS|PARAMETER|DISPLAY_NAME (H-18 … H-21).
    if (c.steps.size() < 4)
        return fail(why::invalidCommand(c.verb));
    const QString id = c.steps.mid(0, 3).join(u'*');
    const QString prop = c.steps.mid(3).join(u'*');
    const PluginClass *p = catalog().plugin(id);
    const bool get = c.verb == QLatin1String("GET");
    if (prop == QLatin1String("DISPLAY_NAME") && get) {
        if (!p || p->displayNameError)
            return fail(why::invalidCommand(QStringLiteral("GET")));
        return ok(p->displayName);
    }
    if (!p)
        return fail(why::invalidCommand(c.verb));
    if (prop == QLatin1String("GUI_TYPE") && get) {
        if (p->guiTypeError)
            return fail(why::invalidCommand(QStringLiteral("GET")));
        return ok(p->guiType);
    }
    if (prop == QLatin1String("TABS") && get)
        return p->guiTypeError ? fail(why::invalidCommand(QStringLiteral("GET"))) : ok(p->tabs);
    if (prop == QLatin1String("PARAMETER") && c.verb == QLatin1String("GET_WITH_ESCAPED_CHARS")) {
        if (p->parameterError)
            return fail(why::invalidCommand(c.verb));
        QString r = p->parameterReply;
        // Our INFO entry at the end (H-20), and the level-of-detail flag the
        // engine appends to geometry plugin descriptors.
        r += QStringLiteral(" { \"info\" \"\" INFO \"Folder/Name: %1/%2\nOBC native backend\n\n\" } ")
                 .arg(p->kind == QLatin1String("GEOM") ? QStringLiteral("Default") : QStringLiteral("Container"), p->name);
        if (p->kind == QLatin1String("GEOM"))
            r += QStringLiteral("USE_LOD");
        return ok(r);
    }
    return fail(why::invalidCommand(c.verb));
}

} // namespace obc::native
