// Image channels as scenes use them (specs/render/image-channels.md IC§2–§4): the 32 channel
// objects `#S*IMAGECHANNEL*<n>` backed by the 18D0 records of 06E4. The common media-asset part
// (LI§2.4) is Commands::liveChannel with the Image defaults; here are the channel's own
// properties (IMAGE GET / SET / SETBGL, IMAGECHANNEL_DATA), the record's image string 18D1
// (IC§3), and the resolution of that string to the hub image the renderers show (IC§4.2,
// §4.3: a newly set image replaces the shown one only once it is resident).
#include "Commands.h"
#include "AssetStore.h"
#include "Elements.h"
#include "Persistence.h"

#include "codec/LiveChannels.h"

#include <functional>
#include <memory>

namespace obc::native {

using namespace el;
using codec::MediaKind;

namespace {

// 18D1 of a record, made when missing (a record without it has no image, IC§3): before the
// stage list / the object trailer [I].
Element *imageLeaf(Element *rec)
{
    if (!rec)
        return nullptr;
    if (Element *e = kid(rec, 0x18D1))
        return e;
    int at = indexOf(rec, 0x0223);
    if (at < 0)
        at = indexOf(rec, 0x2101);
    Element &e = at >= 0 ? rec->insertChild(rec->partOfChild(at), Element::leaf(0x18D1, stringBytes(QString())))
                         : rec->appendChild(Element::leaf(0x18D1, stringBytes(QString())));
    return &e;
}

// The channel shows hub image `id` (null: none); the renderers follow (a Globals delta).
void showImage(Runtime &rt, Scene &s, int n, const codec::AssetId *id)
{
    const auto it = s.channelImages.constFind(n);
    if (!id) {
        if (it == s.channelImages.cend())
            return;
        s.channelImages.remove(n);
    } else {
        if (it != s.channelImages.cend() && *it == *id)
            return;
        s.channelImages.insert(n, *id);
        rt.addAssetClosure(s, *id);
    }
    rt.globalsChanged(s, false); // what the record says did not change: not a scene edit
}

} // namespace

QString Commands::imageChannelImage(Scene &s, int n)
{
    return getString(kid(codec::mediaChannelRecord(s.document(), MediaKind::Image, n), 0x18D1));
}

Reply Commands::imageChannel(Scene &s, ParsedCommand &c, int first)
{
    const QStringList steps = c.steps.mid(first); // IMAGECHANNEL <n> …
    const QString &v = c.verb;
    bool okn = false;
    const int n = steps.value(1).toInt(&okn);
    if (steps.size() < 2 || !okn)
        return fail(why::invalidCommand(v));
    if (n < 1 || n > 32)
        return fail(why::outOfRange());
    const QString prop = steps.mid(2).join(u'*');
    if (prop == QLatin1String("IMAGE")) {
        if (v == QLatin1String("GET"))
            return ok(imageChannelImage(s, n));
        if (v == QLatin1String("SET") || v == QLatin1String("SETBGL")) {
            // Any string, stored verbatim and not checked; no argument or "" clears; TARGET is
            // not touched (IC§2 [V]). SETBGL = SET: OBC always loads in the background (IC§4.2).
            const QString image = fmt::engineString(c.raw);
            Element *rec = codec::mediaChannelRecord(s.document(), MediaKind::Image, n);
            if (Element *e = imageLeaf(rec))
                setString(e, image);
            // A Live / Clip / GFX channel as the image is used as a texture (IC§2 [V]: Live1
            // appeared in the TEXTURE list).
            if (image.startsWith(QLatin1String("BUILT_IN*IMAGE*")))
                if (const int picture = codec::mediaPictureOfImageName(image); picture >= 1 && picture <= codec::ImagePictureBase)
                    mediaTextureUser(s, picture);
            m_rt.globalsChanged(s);
            // The reply follows the load (as the engine's SET [V]; the views are told with it).
            struct Wait {
                bool finished = false;
                std::function<void(Reply)> done;
            };
            auto wait = std::make_shared<Wait>();
            syncImageChannels(s, n, [wait] {
                wait->finished = true;
                if (wait->done)
                    wait->done(ok());
            });
            if (!wait->finished && m_async)
                m_async->async = [wait](std::function<void(Reply)> done) {
                    if (wait->finished)
                        done(ok());
                    else
                        wait->done = std::move(done);
                };
            return ok();
        }
        return fail(why::invalidCommand(v));
    }
    if (prop == QLatin1String("IMAGECHANNEL_DATA") && v == QLatin1String("GET")) {
        const QString image = imageChannelImage(s, n);
        return ok(image.isEmpty() ? QStringLiteral("{}") : image);
    }
    return liveChannel(s, n, c, first + 2, MediaKind::Image);
}

void Commands::syncImageChannels(Scene &s, int waited, std::function<void()> settled)
{
    // `settled` runs once, when channel `waited` shows what its string names (or at once).
    auto finish = [settled](int n, int w) {
        if (n == w && settled)
            settled();
    };
    if (s.gfxChannel) {
        finish(waited, waited); // a GFX channel's scene shows no Image channel (IC§4.8)
        return;
    }
    Interpreter *in = &m_in;
    ClientContext *client = &m_client;
    const Handle sh = s.handle;
    for (int n = 1; n <= 32; ++n) {
        const QString image = imageChannelImage(s, n);
        if (s.imageRequested.value(n) == image) {
            finish(n, waited);
            continue;
        }
        if (image.isEmpty())
            s.imageRequested.remove(n);
        else
            s.imageRequested.insert(n, image);
        // The request is still the channel's when an answer of the store arrives.
        auto current = [in, sh, n, image]() -> Scene * {
            Scene *sc = in->runtime().scene(sh);
            return sc && sc->imageRequested.value(n) == image ? sc : nullptr;
        };
        auto show = [in, current, finish, n, waited](const codec::AssetId *id) {
            if (Scene *sc = current())
                showImage(in->runtime(), *sc, n, id);
            finish(n, waited);
        };
        // The image `id` once it is resident: shown, with the engine's loading note the first time.
        auto load = [in, client, current, show](const codec::AssetId &id) {
            Runtime &rt = in->runtime();
            AssetStore *store = in->assetStore();
            if (rt.assets.contains(id) || !store) {
                show(rt.assets.value(id).item ? &id : nullptr);
                return;
            }
            store->fetchClosure(id, [in, client, current, show, id](QList<codec::AssetItem> items, QString) {
                Runtime &r = in->runtime();
                for (const codec::AssetItem &it : items)
                    cacheItem(r, it);
                const bool have = r.assets.value(id).item.has_value();
                if (have && current()) {
                    Commands cmd(*in, *client);
                    cmd.loadingInformation(id, "IMAGE");
                }
                show(have ? &id : nullptr); // not in the hub: no picture (IC§4.2)
            });
        };
        if (image.startsWith(u'<')) {
            bool okId = false;
            const codec::AssetId id = codec::AssetId::parse(image, &okId);
            if (okId) {
                load(id);
                continue;
            }
        } else if (image.startsWith(QLatin1String("IMAGE*")) && m_in.assetStore()) {
            const QString rest = image.mid(6);
            m_in.assetStore()->findFile(rest.startsWith(u'/') ? rest : u'/' + rest, 0, [load, show](std::optional<codec::AssetId> id) {
                if (id)
                    load(*id);
                else
                    show(nullptr); // a name that does not exist
            });
            continue;
        }
        // Empty, another channel's picture (drawn from the string, IC§4.2), a file path, a URL:
        // no hub image.
        show(nullptr);
    }
}

} // namespace obc::native
