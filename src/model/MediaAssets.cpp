#include "MediaAssets.h"

#include <QHash>

#include "TreeCommands.h"

#include "engine/CommandBackend.h"
#include "engine/ReplyParser.h"

#include <QHash>
#include <QRegularExpression>

namespace obc {

namespace media {

int Entry::liveChannel() const
{
    return liveChannelOf(id);
}

QList<Entry> parseList(const QString &payload)
{
    QList<Entry> out;
    static const QRegularExpression re(QStringLiteral("\\{\\s*(\\S+)\\s+([01])\\s+\"([^\"]*)\"\\s+\"([^\"]*)\"\\s+([01])\\s*\\}"));
    for (auto it = re.globalMatch(payload); it.hasNext();) {
        const auto m = it.next();
        Entry e;
        e.id = m.captured(1);
        e.active = m.captured(2) == QLatin1String("1");
        e.name = m.captured(3);
        e.fourth = m.captured(4);
        e.hybrid = m.captured(5) == QLatin1String("1");
        if (e.hybrid && !out.isEmpty() && out.last() == e)
            continue; // the HYBRID list repeats its entries (LI§2.5 [V])
        bool seen = false;
        for (const Entry &o : std::as_const(out))
            seen = seen || (o.hybrid && o == e);
        if (!seen)
            out.append(e);
    }
    return out;
}

int liveChannelOf(const QString &idIn)
{
    QString id = idIn.trimmed();
    if (id.startsWith(QLatin1String("BUILT_IN*IMAGE*")))
        id = id.mid(15);
    const bool image = id.startsWith(QLatin1String("IMAGECHANNEL"));
    const bool gfx = id.startsWith(QLatin1String("GFX"));
    const bool clip = id.startsWith(QLatin1String("CLIP"));
    if (!clip && !gfx && !image && !id.startsWith(QLatin1String("LIVE")))
        return 0;
    bool ok = false;
    const int n = id.mid(image ? 12 : gfx ? 3 : 4).toInt(&ok);
    if (!ok || n < 1 || n > 32)
        return 0;
    return image ? ImagePictureBase + n : gfx ? GfxPictureBase + n : clip ? ClipPictureBase + n : n;
}

QString liveAssetId(int channel)
{
    if (isImage(channel))
        return QStringLiteral("BUILT_IN*IMAGE*IMAGECHANNEL%1").arg(imageChannel(channel));
    if (isGfx(channel))
        return QStringLiteral("BUILT_IN*IMAGE*GFX%1").arg(gfxChannel(channel));
    return QStringLiteral("BUILT_IN*IMAGE*") + (isClip(channel) ? QStringLiteral("CLIP%1").arg(clipChannel(channel)) : QStringLiteral("LIVE%1").arg(channel));
}

QString channelIcon(int channel)
{
    return isImage(channel) ? QStringLiteral("image-channel")
           : isGfx(channel) ? QStringLiteral("gfx-channel")
           : isClip(channel) ? QStringLiteral("clip-input")
                             : QStringLiteral("live-input");
}

QString channelLabel(int channel)
{
    if (isImage(channel))
        return QStringLiteral("Image %1").arg(imageChannel(channel)); // IC§5: shown as "Image 1" …
    if (isGfx(channel))
        return QStringLiteral("GFX%1").arg(gfxChannel(channel));
    return isClip(channel) ? QStringLiteral("Clip%1").arg(clipChannel(channel)) : QStringLiteral("Live%1").arg(channel);
}

QString channelLocation(const QString &scene, int channel)
{
    if (isImage(channel))
        return QStringLiteral("%1*IMAGECHANNEL*%2").arg(scene).arg(imageChannel(channel));
    if (isGfx(channel))
        return QStringLiteral("%1*GFX*%2").arg(scene).arg(gfxChannel(channel));
    if (isClip(channel))
        return QStringLiteral("%1*VIDEO*CLIPIN*%2").arg(scene).arg(clipChannel(channel));
    return QStringLiteral("%1*VIDEO*VIDEOIN*%2").arg(scene).arg(channel);
}

QString graphicsTargetLocation(const QString &scene, bool foreground)
{
    return scene + (foreground ? QStringLiteral("*VIDEO*FOREGROUND_GRAPHICS_TARGET") : QStringLiteral("*VIDEO*BACKGROUND_GRAPHICS_TARGET"));
}

int graphicsEntryOf(const QString &id)
{
    if (id == QLatin1String("BUILT_IN*IMAGE*BACKGROUND") || id == QLatin1String("BACKGROUND"))
        return 0;
    if (id == QLatin1String("BUILT_IN*IMAGE*FOREGROUND") || id == QLatin1String("FOREGROUND"))
        return 1;
    return -1;
}

QString targetSet(const QString &scene, int channel, const QString &target)
{
    return channelLocation(scene, channel) + QStringLiteral("*TARGET SET ") + target;
}

QString propertySet(const QString &scene, int channel, const QString &property, const QString &value)
{
    return channelLocation(scene, channel) + u'*' + property + QStringLiteral(" SET ") + value;
}

QString propertyGet(const QString &scene, int channel, const QString &property)
{
    return channelLocation(scene, channel) + u'*' + property + QStringLiteral(" GET");
}

QString nameSet(const QString &scene, int channel, const QString &name)
{
    return propertySet(scene, channel, QStringLiteral("CHANNEL_NAME"), ReplyParser::quote(name));
}

QString centerSet(const QString &scene, int channel, bool x, double value, bool lockPos)
{
    // Float first: the enum-first form answers internal error (LI§2.4 [V]).
    return propertySet(scene, channel, x ? QStringLiteral("CENTER_X") : QStringLiteral("CENTER_Y"),
                       QString::number(value) + (lockPos ? QStringLiteral(" LOCK_POS") : QStringLiteral(" NO_LOCK_POS")));
}

QString deleteEntry(const QString &scene, const QString &list, int index)
{
    return QStringLiteral("%1*MEDIA_ASSETS*%2 DELETE_ENTRY %3").arg(scene, list).arg(index);
}

QString moveEntry(const QString &scene, int from, int to, bool after)
{
    return QStringLiteral("%1*MEDIA_ASSETS*DVE MOVE_ENTRY %2 %3 %4").arg(scene).arg(from).arg(to).arg(after ? QStringLiteral("AFTER") : QStringLiteral("BEFORE"));
}

QString listGet(const QString &scene, const QString &list)
{
    return QStringLiteral("%1*MEDIA_ASSETS*%2*DATA GET").arg(scene, list);
}

QString dveTargetFor(const QString &current)
{
    if (current == QLatin1String("TEXTURE") || current == QLatin1String("HYBRID"))
        return QStringLiteral("HYBRID");
    return QStringLiteral("DVE");
}

QStringList textureDrop(int container, int channel, bool v4)
{
    if (!v4)
        return {cmd::classicImage(container, liveAssetId(channel))};
    return cmd::imageMaterial(container, liveAssetId(channel));
}

QStringList gfxProperties()
{
    return {QStringLiteral("CURRENT_CAMERA"), QStringLiteral("FORCE_KEY"), QStringLiteral("CONTROLLED_ANIMATION"), QStringLiteral("RESOLUTION_DEFAULT"),
            QStringLiteral("REQUESTED_FORMAT"), QStringLiteral("ACTIVE_FORMAT"), QStringLiteral("COLOR_BLEND_MODE"), QStringLiteral("KEY_BLEND_MODE")};
}

QStringList imageProperties()
{
    return {QStringLiteral("IMAGE"), QStringLiteral("COLOR_BLEND_MODE"), QStringLiteral("KEY_BLEND_MODE")};
}

QString imageDisplayName(const QString &image)
{
    return image.startsWith(QLatin1String("IMAGE*")) ? image.mid(6) : image;
}

QString enumLabel(const QString &value)
{
    static const QHash<QString, QString> labels{
        {QStringLiteral("DVE_FOLLOWS_OBJECT"), QStringLiteral("DVE follows object")},
        {QStringLiteral("OBJECT_FOLLOWS_DVE"), QStringLiteral("Object follows DVE")},
        {QStringLiteral("SCALE_TO_FIT_MAX"), QStringLiteral("Scale to fit (whole picture)")},
        {QStringLiteral("SCALE_TO_FIT_MIN"), QStringLiteral("Scale to fit (cover)")},
        {QStringLiteral("MZONE"), QStringLiteral("MZone")},
        {QStringLiteral("LV"), QStringLiteral("LV")},
        {QStringLiteral("GREENSCREEN"), QStringLiteral("Green screen")},
        {QStringLiteral("BLUESCREEN"), QStringLiteral("Blue screen")},
    };
    if (const auto it = labels.constFind(value); it != labels.cend())
        return *it;
    // SCALE_TO_FILL → "Scale to fill"
    QString out = value.toLower().replace(u'_', u' ');
    if (!out.isEmpty())
        out[0] = out[0].toUpper();
    return out;
}

const QList<PanelField> &panelFields()
{
    static const QList<PanelField> f{
        {"POS_X", "Position X", "Transformation", PanelField::Float, nullptr, "0"},
        {"POS_Y", "Position Y", "Transformation", PanelField::Float, nullptr, "0"},
        {"CENTER_X", "Center X", "Transformation", PanelField::Float, nullptr, "0"},
        {"CENTER_Y", "Center Y", "Transformation", PanelField::Float, nullptr, "0"},
        {"SIZE_X", "Size X", "Transformation", PanelField::Float, nullptr, "100"},
        {"SIZE_Y", "Size Y", "Transformation", PanelField::Float, nullptr, "100"},
        {"KEEP_ASPECT", "Keep aspect", "Transformation", PanelField::Bool},
        {"CROP_LEFT", "Crop left", "Transformation", PanelField::Float, nullptr, "0"},
        {"CROP_RIGHT", "Crop right", "Transformation", PanelField::Float, nullptr, "0"},
        {"CROP_TOP", "Crop top", "Transformation", PanelField::Float, nullptr, "0"},
        {"CROP_BOTTOM", "Crop bottom", "Transformation", PanelField::Float, nullptr, "0"},
        {"ALPHA", "Alpha", "Transformation", PanelField::Float, nullptr, "100"},
        {"PRIORITY", "Order", "Transformation", PanelField::Float},
        {"TRACKINGMODE", "Tracking", "Transformation", PanelField::Enum, "DVE_FOLLOWS_OBJECT OBJECT_FOLLOWS_DVE"},
        {"BBOX*TRACK*ACTIVE", "BBox tracking", "Transformation", PanelField::Bool},
        {"BBOX*TRACK*OBJECT", "BBox object", "Transformation", PanelField::Text},
        {"ALPHA*TRACK*ACTIVE", "Alpha tracking", "Transformation", PanelField::Bool},
        {"ALPHA*TRACK*OBJECT", "Alpha object", "Transformation", PanelField::Text},
        {"CONTENT*POS_X", "Position X", "Content", PanelField::Float, nullptr, "50"},
        {"CONTENT*POS_Y", "Position Y", "Content", PanelField::Float, nullptr, "50"},
        {"CONTENT*CENTER_X", "Center X", "Content", PanelField::Float, nullptr, "50"},
        {"CONTENT*CENTER_Y", "Center Y", "Content", PanelField::Float, nullptr, "50"},
        {"CONTENT*SIZE_X", "Size X", "Content", PanelField::Float, nullptr, "100"},
        {"CONTENT*SIZE_Y", "Size Y", "Content", PanelField::Float, nullptr, "100"},
        {"CONTENT*CROP_LEFT", "Crop left", "Content", PanelField::Float, nullptr, "0"},
        {"CONTENT*CROP_RIGHT", "Crop right", "Content", PanelField::Float, nullptr, "0"},
        {"CONTENT*CROP_TOP", "Crop top", "Content", PanelField::Float, nullptr, "0"},
        {"CONTENT*CROP_BOTTOM", "Crop bottom", "Content", PanelField::Float, nullptr, "0"},
        {"CONTENT*ZOOM_MODE", "Zoom mode", "Content", PanelField::Enum, "ORIGINAL SCALE_TO_FILL SCALE_TO_FIT_MAX SCALE_TO_FIT_MIN"},
        {"CONTENT*BORDER*COLOR", "Border Color", "Content", PanelField::Color},
        {"CONTENT*BORDER*ALPHA", "Border alpha", "Content", PanelField::Float, nullptr, "100"},
        {"KEYING_MODE", "Keying mode", "Keyer", PanelField::Enum, "INACTIVE CHROMA LUMA MZONE LV EXTERNAL COLOR_DIFFERENCE EXTERNAL_PROCESSED_FOREGROUND"},
        {"KEYER_COLOR_MODE", "Matte color mode", "Keyer", PanelField::Enum, "GREENSCREEN BLUESCREEN EXTERNAL_MATTE"},
        {"KEYER_U", "U", "Keyer", PanelField::Float},
        {"KEYER_V", "V", "Keyer", PanelField::Float},
        {"PRIMARY_CC_MODE", "Mode", "Color Correction", PanelField::Enum, "OFF MASTER"},
        {"PRIMARY_CC_MASTER_GAIN", "Gain", "Color Correction", PanelField::Float},
        {"REFLECTION_MODE", "Mode", "Talent Reflection", PanelField::Enum, "INACTIVE SIMPLE"},
        {"REFLECTION_DAMPING", "Damping", "Talent Reflection", PanelField::Float},
        {"SHM_AUX*MODE", "Mode", "SHM Aux", PanelField::Enum, "INACTIVE SEND UNREAL"},
        {"SHM_AUX*TEXTURE", "Texture", "SHM Aux", PanelField::Enum, "DEFAULT ORIGINAL"},
        {"SHM_AUX*UNDISTORTED", "Undistort", "SHM Aux", PanelField::Bool},
    };
    return f;
}

} // namespace media

MediaAssetSession::MediaAssetSession(CommandBackend *link, QObject *parent) : QObject(parent), m_link(link) {}

void MediaAssetSession::setScene(const QString &scene)
{
    if (scene == m_scene)
        return;
    m_scene = scene;
    m_lists.clear();
    emit changed();
    refresh();
}

bool MediaAssetSession::liveInputs() const
{
    return m_link && m_link->capabilities().hasToken(QStringLiteral("live-inputs"));
}

bool MediaAssetSession::clipPlayers() const
{
    return m_link && m_link->capabilities().hasToken(QStringLiteral("clip-channels"));
}

const QList<media::Entry> &MediaAssetSession::list(const QString &name) const
{
    static const QList<media::Entry> none;
    auto it = m_lists.constFind(name);
    return it == m_lists.cend() ? none : *it;
}

void MediaAssetSession::refresh()
{
    if (!m_link || m_scene.isEmpty())
        return;
    const int gen = ++m_generation;
    static const QStringList zones{QStringLiteral("BACKGROUND"), QStringLiteral("FOREGROUND"), QStringLiteral("AUX")};
    auto remaining = std::make_shared<int>(3 + 2 * int(zones.size()));
    auto fresh = std::make_shared<QHash<QString, QList<media::Entry>>>();
    auto zoneNames = std::make_shared<QHash<QString, QString>>();
    auto zoneActive = std::make_shared<QHash<QString, bool>>();
    auto finish = [this, gen, remaining, fresh, zoneNames, zoneActive] {
        if (gen != m_generation || --*remaining > 0)
            return;
        QList<media::Entry> zl;
        for (const QString &z : zones) {
            const QString id = zoneNames->value(z);
            if (!media::liveChannelOf(id))
                continue; // empty, or a hub image
            media::Entry e;
            e.id = id;
            e.name = z == QLatin1String("BACKGROUND") ? tr("Background") : z == QLatin1String("FOREGROUND") ? tr("Foreground") : tr("Aux");
            e.fourth = z;
            e.active = zoneActive->value(z);
            zl << e;
        }
        fresh->insert(QStringLiteral("ZONES"), zl);
        // Only a change rebuilds the views (a poll keeps an edit in progress).
        if (*fresh == m_lists && !m_lists.isEmpty())
            return;
        m_lists = *fresh;
        emit changed();
    };
    for (const QString &l : {QStringLiteral("DVE"), QStringLiteral("TEXTURE"), QStringLiteral("HYBRID")})
        m_link->send(media::listGet(m_scene, l), this, [l, fresh, finish](const EngineReply &r) {
            fresh->insert(l, r.ok() ? media::parseList(r.payload) : QList<media::Entry>{});
            finish();
        });
    for (const QString &z : zones) {
        const QString loc = m_scene + u'*' + z + QStringLiteral("*IMAGE");
        m_link->send(loc + QStringLiteral("*NAME GET"), this, [z, zoneNames, finish](const EngineReply &r) {
            if (r.ok())
                zoneNames->insert(z, r.payload.trimmed());
            finish();
        });
        m_link->send(loc + QStringLiteral("*ACTIVE GET"), this, [z, zoneActive, finish](const EngineReply &r) {
            zoneActive->insert(z, r.ok() && r.payload.trimmed() == QLatin1String("1"));
            finish();
        });
    }
}

void MediaAssetSession::setZoneActive(const QString &zone, bool on)
{
    if (!m_link || m_scene.isEmpty())
        return;
    const QString loc = m_scene + u'*' + zone + QStringLiteral("*IMAGE*ACTIVE");
    m_link->send(cmd::rememberStart({loc}, zone == QLatin1String("BACKGROUND") ? tr("Background Active") : zone == QLatin1String("FOREGROUND") ? tr("Foreground Active") : tr("Aux Active")));
    m_link->send(loc + (on ? QStringLiteral(" SET 1") : QStringLiteral(" SET 0")));
    m_link->send(cmd::rememberEnd());
    refresh();
}

void MediaAssetSession::clearZone(const QString &zone)
{
    if (!m_link || m_scene.isEmpty())
        return;
    const QString loc = m_scene + u'*' + zone + QStringLiteral("*IMAGE*IMAGE");
    m_link->send(cmd::rememberStart({loc}, zone == QLatin1String("BACKGROUND") ? tr("Background") : zone == QLatin1String("FOREGROUND") ? tr("Foreground") : tr("Aux")));
    m_link->send(loc + QStringLiteral(" RESET"), this, [this](const EngineReply &r) {
        if (!r.ok())
            emit error(r.errorReason);
    });
    m_link->send(cmd::rememberEnd());
    refresh();
}

void MediaAssetSession::edit(int channel, const QString &label, const QStringList &commands)
{
    if (!m_link || m_scene.isEmpty() || commands.isEmpty())
        return;
    // One undo step per edit (the location: the channel object, LI§2.4).
    m_link->send(cmd::rememberStart({media::channelLocation(m_scene, channel)}, label));
    for (qsizetype i = 0; i + 1 < commands.size(); ++i)
        m_link->send(commands[i]);
    m_link->send(commands.last(), this, [this](const EngineReply &r) {
        if (!r.ok())
            emit error(r.errorReason);
    });
    m_link->send(cmd::rememberEnd());
    refresh();
}

void MediaAssetSession::setTarget(int channel, const QString &target)
{
    edit(channel, QStringLiteral("Set to %1").arg(target.left(1) + target.mid(1).toLower()), {media::targetSet(m_scene, channel, target)});
}

void MediaAssetSession::addAsDve(int channel)
{
    if (!m_link || m_scene.isEmpty())
        return;
    m_link->send(media::propertyGet(m_scene, channel, QStringLiteral("TARGET")), this, [this, channel](const EngineReply &r) {
        const QString now = r.ok() ? r.payload.trimmed() : QString();
        if (now == QLatin1String("DVE") || now == QLatin1String("HYBRID")) {
            emit error(tr("This Media Asset is in use in this scene already!"));
            return;
        }
        setTarget(channel, media::dveTargetFor(now));
    });
}

void MediaAssetSession::addAsHybrid(int channel)
{
    setTarget(channel, QStringLiteral("HYBRID"));
}

void MediaAssetSession::remove(const QString &list, int index)
{
    const QList<media::Entry> l = this->list(list);
    const int channel = index >= 0 && index < l.size() ? l[index].liveChannel() : 0;
    if (!channel)
        return;
    edit(channel, QStringLiteral("Remove"), {media::deleteEntry(m_scene, list, index)});
}

void MediaAssetSession::move(int from, int to, bool after)
{
    const QList<media::Entry> l = list(QStringLiteral("DVE"));
    if (from < 0 || from >= l.size() || from == to)
        return;
    if (l[from].id == QLatin1String("FOREGROUND") && m_link && !m_scene.isEmpty()) {
        // The Foreground moves like a channel (GMA§2.5): its priority is the bracket's location.
        m_link->send(cmd::rememberStart({m_scene + QStringLiteral("*VIDEO*FOREGROUND_GRAPHICS_PRIORITY")}, QStringLiteral("Move")));
        m_link->send(media::moveEntry(m_scene, from, to, after));
        m_link->send(cmd::rememberEnd());
        refresh();
        return;
    }
    const int channel = l[from].liveChannel();
    if (!channel)
        return;
    edit(channel, QStringLiteral("Move"), {media::moveEntry(m_scene, from, to, after)});
}

void MediaAssetSession::setGraphicsTarget(bool foreground, bool dve)
{
    if (!m_link || m_scene.isEmpty())
        return;
    const QString loc = media::graphicsTargetLocation(m_scene, foreground);
    const QString what = foreground ? QStringLiteral("Foreground") : QStringLiteral("Background");
    m_link->send(cmd::rememberStart({loc}, (dve ? QStringLiteral("Add ") : QStringLiteral("Remove ")) + what));
    m_link->send(loc + (dve ? QStringLiteral(" SET DVE") : QStringLiteral(" SET INACTIVE")), this, [this](const EngineReply &r) {
        if (!r.ok())
            emit error(r.errorReason);
    });
    m_link->send(cmd::rememberEnd());
    refresh();
}

void MediaAssetSession::setActive(int channel, bool on)
{
    edit(channel, QStringLiteral("Active"), {media::propertySet(m_scene, channel, QStringLiteral("ACTIVE"), on ? QStringLiteral("1") : QStringLiteral("0"))});
}

void MediaAssetSession::rename(int channel, const QString &name)
{
    edit(channel, QStringLiteral("Name"), {media::nameSet(m_scene, channel, name)});
}

void MediaAssetSession::setProperty(int channel, const QString &property, const QString &value, const QString &label)
{
    edit(channel, label.isEmpty() ? property : label, {media::propertySet(m_scene, channel, property, value)});
}

void MediaAssetSession::setCenter(int channel, bool x, double value, bool lockPos)
{
    edit(channel, x ? QStringLiteral("Center X") : QStringLiteral("Center Y"), {media::centerSet(m_scene, channel, x, value, lockPos)});
}

void MediaAssetSession::beginGesture(int channel, const QString &label)
{
    if (!m_link || m_scene.isEmpty() || !channel)
        return;
    if (m_gestureChannel)
        endGesture();
    m_gestureChannel = channel;
    m_link->send(cmd::rememberStart({media::channelLocation(m_scene, channel)}, label));
}

void MediaAssetSession::gestureProperty(const QString &property, const QString &value)
{
    if (m_gestureChannel && m_link)
        m_link->send(media::propertySet(m_scene, m_gestureChannel, property, value));
}

void MediaAssetSession::gestureCenter(bool x, double value, bool lockPos)
{
    if (m_gestureChannel && m_link)
        m_link->send(media::centerSet(m_scene, m_gestureChannel, x, value, lockPos));
}

void MediaAssetSession::endGesture()
{
    if (!m_gestureChannel || !m_link)
        return;
    m_gestureChannel = 0;
    m_link->send(cmd::rememberEnd());
    refresh();
}

void MediaAssetSession::setGfxScene(int channel, const QString &scene)
{
    // GFX§8.6: the Scene drop zone (`SET_OBJECT <uuid>` / `SCENE*<path>`), Clear (`SET_OBJECT`).
    if (!media::isGfx(channel))
        return;
    const QString loc = media::channelLocation(m_scene, channel);
    edit(channel, scene.isEmpty() ? QStringLiteral("Clear Scene") : QStringLiteral("Scene"),
         {scene.isEmpty() ? loc + QStringLiteral(" SET_OBJECT") : loc + QStringLiteral(" SET_OBJECT ") + scene});
}

void MediaAssetSession::setImage(int channel, const QString &image)
{
    // IC§5: the Image drop zone (`IMAGE SET <uuid>`), Clear (`IMAGE SET`).
    if (!media::isImage(channel))
        return;
    const QString loc = media::channelLocation(m_scene, channel) + QStringLiteral("*IMAGE SET");
    edit(channel, image.isEmpty() ? QStringLiteral("Clear Image") : QStringLiteral("Image"), {image.isEmpty() ? loc : loc + u' ' + image});
}

void MediaAssetSession::readImageInfo(const QString &image, std::function<void(const QString &name, const QString &size)> done)
{
    // A hub image by its uuid answers its name and size (`<uuid>*NAME GET`, `*SIZE GET`); a
    // path is shown as it is, any other string as stored — their size is not known here.
    if (!m_link || !image.startsWith(u'<')) {
        done(media::imageDisplayName(image), {});
        return;
    }
    m_link->send(image + QStringLiteral("*NAME GET"), this, [this, image, done](const EngineReply &n) {
        const QString name = n.ok() && !n.payload.trimmed().isEmpty() ? n.payload.trimmed() : image;
        m_link->send(image + QStringLiteral("*SIZE GET"), this, [name, done](const EngineReply &s) { done(name, s.ok() ? s.payload.trimmed() : QString()); });
    });
}

void MediaAssetSession::readGfxScene(int channel, std::function<void(const QString &instance, const QString &name)> done)
{
    if (!m_link || m_scene.isEmpty() || !media::isGfx(channel)) {
        done({}, {});
        return;
    }
    m_link->send(media::channelLocation(m_scene, channel) + QStringLiteral(" GET_OBJECT"), this, [this, done](const EngineReply &r) {
        const QString h = r.ok() ? r.payload.trimmed() : QString();
        if (!h.startsWith(u'#')) {
            done({}, {});
            return;
        }
        m_link->send(h + QStringLiteral("*NAME GET"), this, [h, done](const EngineReply &n) { done(h, n.ok() ? n.payload.trimmed() : QString()); });
    });
}

void MediaAssetSession::gfxStage(int channel, const QString &verb)
{
    // GFX§7 play controls on the channel's scene (GET_OBJECT): STAGE SHOW 0.0, START, STOP, CONTINUE.
    readGfxScene(channel, [this, verb](const QString &h, const QString &) {
        if (!h.isEmpty())
            m_link->send(h + QStringLiteral("*STAGE ") + verb);
    });
}

void MediaAssetSession::readChannel(int channel, std::function<void(const QHash<QString, QString> &)> done)
{
    if (!m_link || m_scene.isEmpty()) {
        done({});
        return;
    }
    QStringList props{QStringLiteral("TARGET"), QStringLiteral("ACTIVE"), QStringLiteral("CHANNEL_NAME"), QStringLiteral("RESOLUTION")};
    for (const media::PanelField &f : media::panelFields())
        props << QString::fromLatin1(f.property);
    if (media::isGfx(channel))
        props << media::gfxProperties();
    if (media::isImage(channel))
        props << media::imageProperties();
    auto values = std::make_shared<QHash<QString, QString>>();
    auto remaining = std::make_shared<int>(int(props.size()));
    for (const QString &p : std::as_const(props))
        m_link->send(media::propertyGet(m_scene, channel, p), this, [values, remaining, p, done](const EngineReply &r) {
            if (r.ok())
                values->insert(p, r.payload.trimmed());
            if (--*remaining == 0)
                done(*values);
        });
}

void MediaAssetSession::readStatus(const QList<int> &channels, std::function<void(const QHash<int, QString> &)> done)
{
    QList<int> asked;
    for (int n : channels)
        if (!media::isGfx(n) && !media::isImage(n) && (media::isClip(n) ? clipPlayers() : liveInputs()))
            asked << n;
    if (!m_link || asked.isEmpty()) {
        done({});
        return;
    }
    auto values = std::make_shared<QHash<int, QString>>();
    auto remaining = std::make_shared<int>(int(asked.size()));
    for (int n : std::as_const(asked))
        m_link->send(media::isClip(n) ? QStringLiteral("CONFIGURATION*OBC_CLIPIN*%1*STATUS GET").arg(media::clipChannel(n))
                                      : QStringLiteral("CONFIGURATION*OBC_LIVEIN*%1*STATUS GET").arg(n),
                     this, [values, remaining, n, done](const EngineReply &r) {
            if (r.ok())
                values->insert(n, r.payload.trimmed());
            if (--*remaining == 0)
                done(*values);
        });
}

} // namespace obc
