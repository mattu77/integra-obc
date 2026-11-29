#include "V4Probes.h"

#include "render/PostPass.h"

#include "native/AssetStore.h"
#include "native/Interpreter.h"
#include "native/Runtime.h"
#include "native/V4Scene.h"
#include "codec/SceneData.h"
#include "render/AssetLibrary.h"
#include "render/Renderer.h"
#include "render/SceneEvaluator.h"
#include "render/Shading.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

#include <algorithm>
#include <array>
#include <cmath>

namespace obc::v4probes {

using render::Vec3d;

namespace {

const QString kFolder = QStringLiteral("/vizartist-qt-test");

// The three test textures by their recording uuids (README §5).
struct TestImage {
    const char *uuid, *file;
};
const TestImage kImages[] = {{"<74622356-EC7C-BA4E-88CEBEFD8896F063>", "obc_r2_nrm.png"},
                             {"<3F8FA606-E24F-0946-9589742CD6EB4227>", "obc_r2_grey.png"},
                             {"<8E401E0A-7807-B346-A9B082BCD5370804>", "obc_r2_rg.png"}};

QJsonObject loadRecipes(const QString &vectorsDir, QString *error)
{
    QFile f(QDir(vectorsDir).filePath(QStringLiteral("recipes.json")));
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = f.fileName() + QStringLiteral(": ") + f.errorString();
        return {};
    }
    return QJsonDocument::fromJson(f.readAll()).object();
}

} // namespace

QList<Shot> loadShots(const QString &vectorsDir, const QStringList &experiments, QString *error)
{
    QList<Shot> out;
    const QJsonObject recipes = loadRecipes(vectorsDir, error);
    for (auto it = recipes.begin(); it != recipes.end(); ++it) {
        if (!experiments.isEmpty() && !experiments.contains(it.key()))
            continue;
        for (const QJsonValue &sv : it.value().toObject().value(QStringLiteral("shots")).toArray()) {
            Shot s;
            s.experiment = it.key();
            s.tag = sv.toObject().value(QStringLiteral("tag")).toString();
            s.frameName = s.experiment + u'_' + s.tag;
            s.framePath = QDir(vectorsDir).filePath(QStringLiteral("frames/") + s.frameName + QStringLiteral(".png"));
            out.append(s);
        }
    }
    return out;
}

bool inR2aGate(const QString &n)
{
    if (n.startsWith(QLatin1String("phong_diff_")) || n.startsWith(QLatin1String("phong_spec_")) || n.startsWith(QLatin1String("phong2_"))
        || n.startsWith(QLatin1String("pbr_dir_")) || n.startsWith(QLatin1String("ptsp_")))
        return true;
    if (n.startsWith(QLatin1String("pbr_diel_")))
        return true; // pbr_diel_ior* since the refraction of R2h (R4H§3)
    if (n.startsWith(QLatin1String("tex_")))
        return !n.startsWith(QLatin1String("tex_env"));
    if (n.startsWith(QLatin1String("lights_plane_")))
        return n.startsWith(QLatin1String("lights_plane_pt")) || n.startsWith(QLatin1String("lights_plane_sp"));
    return false;
}

bool inR2cGate(const QString &n)
{
    return n.startsWith(QLatin1String("ibl_def_")) || n.startsWith(QLatin1String("ibl_mirror_")) || n.startsWith(QLatin1String("tex_env"));
}

bool inR2dGate(const QString &n)
{
    return n.startsWith(QLatin1String("area_")) || n.startsWith(QLatin1String("lights_plane_ar"));
}

QString r2eBaseFrame(const QString &n)
{
    if (n == QLatin1String("ssaossr_ao_noenv_on"))
        return QStringLiteral("ssaossr_ao_noenv");
    if (n.startsWith(QLatin1String("ssaossr_ao")) && n != QLatin1String("ssaossr_ao_noenv"))
        return QStringLiteral("ssaossr_off");
    return {};
}

struct Replay::Private {
    QString vectorsDir;
    render::OffscreenRenderer *renderer = nullptr;
    QJsonObject recipes;
    std::shared_ptr<native::MemoryAssetStore> store = std::make_shared<native::MemoryAssetStore>();
    native::Interpreter in;
    native::ClientContext client;
    QHash<QString, QString> imageIds; // recording uuid → the imported image's uuid
    QString error;

    QString run(const QString &cmd)
    {
        const native::Reply r = in.run(cmd, client);
        return r.error ? QStringLiteral("ERROR ") + r.reason : r.payload;
    }

    bool importImages()
    {
        for (const TestImage &img : kImages) {
            const QString name = QFileInfo(QString::fromLatin1(img.file)).completeBaseName();
            const QString path = QDir(vectorsDir).filePath(QStringLiteral("images/") + QString::fromLatin1(img.file));
            const QString r = run(QStringLiteral("IMAGE IMPORT \"%1\" %2 \"%3\" NONE").arg(kFolder, name, path));
            if (r.startsWith(QLatin1String("ERROR"))) {
                error = QStringLiteral("%1: %2").arg(path, r);
                return false;
            }
            const auto id = store->idOf(kFolder + u'/' + name);
            if (!id) {
                error = QStringLiteral("%1: not in the store after the import").arg(name);
                return false;
            }
            imageIds.insert(QString::fromLatin1(img.uuid), id->toEngineString(true));
        }
        return true;
    }
};

Replay::Replay(const QString &vectorsDir, render::OffscreenRenderer &renderer) : d(std::make_unique<Private>())
{
    d->vectorsDir = vectorsDir;
    d->renderer = &renderer;
    d->recipes = loadRecipes(vectorsDir, &d->error);
    d->store->addFolder(kFolder);
    d->in.setAssetStore(d->store);
    if (d->error.isEmpty())
        d->importImages();
}

Replay::~Replay() = default;

QList<ShotResult> Replay::run(const QString &experiment, const QStringList &tags, QString *error)
{
    QList<ShotResult> out;
    auto fail = [&](const QString &e) {
        if (error)
            *error = e;
        return out;
    };
    if (!d->error.isEmpty())
        return fail(d->error);
    const QJsonObject recipe = d->recipes.value(experiment).toObject();
    if (recipe.isEmpty())
        return fail(QStringLiteral("no experiment %1 in recipes.json").arg(experiment));

    // Handles: recorded "#365418" → the replies of this run (the scene from
    // SCENE NEW, containers from TREE CREATE); names of the recipe's handle
    // table for the "#{name}" and "{S}" placeholders of the shots.
    QHash<QString, QString> handles;   // recorded number → actual number
    QString recordedScene = recipe.value(QStringLiteral("scene")).toString().mid(1), scene;
    static const QRegularExpression handleRe(QStringLiteral("#(\\d+)"));
    static const QRegularExpression uuidRe(QStringLiteral("<[0-9A-Fa-f-]+>"));
    auto substitute = [&](QString cmd) {
        QString outCmd;
        qsizetype pos = 0;
        for (auto m = handleRe.globalMatch(cmd); m.hasNext();) {
            const QRegularExpressionMatch h = m.next();
            outCmd += cmd.mid(pos, h.capturedStart() - pos);
            const QString rec = h.captured(1);
            outCmd += u'#' + handles.value(rec, rec);
            pos = h.capturedEnd();
        }
        outCmd += cmd.mid(pos);
        for (auto m = uuidRe.globalMatch(outCmd); m.hasNext();) {
            const QRegularExpressionMatch u = m.next();
            if (const QString id = d->imageIds.value(u.captured(0).toUpper()); !id.isEmpty())
                outCmd.replace(u.captured(0), id);
        }
        return outCmd;
    };
    auto execute = [&](const QString &cmdIn, const QString &recordedReply, QString *problem) {
        const QString cmd = substitute(cmdIn);
        const QString reply = d->run(cmd);
        if (reply.startsWith(QLatin1String("ERROR"))) {
            *problem = QStringLiteral("%1 → %2").arg(cmd, reply);
            return false;
        }
        if (recordedReply.startsWith(QLatin1String("SCENE*#"))) {
            scene = reply.section(u'#', 1);
            handles.insert(recordedReply.section(u'#', 1), scene);
        } else if (recordedReply.startsWith(u'#')) {
            handles.insert(recordedReply.mid(1), reply.mid(1));
        }
        return true;
    };
    QString problem;
    for (const QJsonValue &bv : recipe.value(QStringLiteral("build")).toArray()) {
        const QJsonArray pair = bv.toArray();
        if (!execute(pair.at(0).toString(), pair.at(1).toString(), &problem))
            return fail(problem);
    }
    if (scene.isEmpty())
        return fail(QStringLiteral("%1: the build made no scene").arg(experiment));
    const QJsonObject names = recipe.value(QStringLiteral("handles")).toObject();

    native::Runtime &rt = d->in.runtime();
    render::AssetLibrary library;
    for (const codec::AssetId &id : d->store->ids())
        if (const native::MemoryAssetStore::File *f = d->store->file(id))
            library.addItem(f->item);

    for (const QJsonValue &sv : recipe.value(QStringLiteral("shots")).toArray()) {
        const QJsonObject shot = sv.toObject();
        ShotResult r;
        r.shot.experiment = experiment;
        r.shot.tag = shot.value(QStringLiteral("tag")).toString();
        r.shot.frameName = experiment + u'_' + r.shot.tag;
        r.shot.framePath = QDir(d->vectorsDir).filePath(QStringLiteral("frames/") + r.shot.frameName + QStringLiteral(".png"));
        // The shots are cumulative: every shot's commands run, even when it is not reported.
        for (const QJsonValue &cv : shot.value(QStringLiteral("cmds")).toArray()) {
            QString cmd = cv.toString();
            cmd.replace(QStringLiteral("{S}"), u'#' + scene);
            for (auto it = names.begin(); it != names.end(); ++it)
                cmd.replace(QStringLiteral("#{%1}").arg(it.key()), u'#' + handles.value(it.value().toString(), it.value().toString()));
            if (!execute(cmd, {}, &problem)) {
                r.error = problem;
                break;
            }
        }
        if (!tags.isEmpty() && !tags.contains(r.shot.tag))
            continue;
        if (!r.error.isEmpty()) {
            out.append(r);
            continue;
        }
        r.reference = QImage(r.shot.framePath);
        if (r.reference.isNull()) {
            r.error = r.shot.framePath + QStringLiteral(": cannot read the reference");
            out.append(r);
            continue;
        }
        // The scene as the interpreter holds it → the document the renderer draws.
        native::Scene *s = rt.scene(scene.toLongLong());
        if (!s) {
            r.error = QStringLiteral("scene #%1 gone").arg(scene);
            out.append(r);
            continue;
        }
        QString e;
        auto doc = codec::SceneDocument::fromRoot(rt.assembleRoot(*s), s->references, &e);
        if (!doc) {
            r.error = QStringLiteral("cannot decode the assembled scene: ") + e;
            out.append(r);
            continue;
        }
        render::EvalOptions eo;
        eo.animate = false;
        eo.v4 = native::v4Settings(*s); // as the live renderer (native/V4Scene.h)
        render::EvaluatedScene evaluated = render::SceneEvaluator::evaluate(*doc, &library, eo);
        // A material's ENVIRONMENT_ROTATION is PBR key 0x0F (S§13.5); a
        // material table without the key keeps it in the side table, so the
        // named containers' values still come from the interpreter.
        for (auto it = names.begin(); it != names.end(); ++it) {
            const QString h = handles.value(it.value().toString(), it.value().toString());
            bool ok = false;
            const double rot = d->run(u'#' + h + QStringLiteral("*MATERIAL_DEFINITION*ENVIRONMENT_ROTATION GET")).toDouble(&ok);
            if (!ok || rot == 0)
                continue;
            for (render::DrawItem &item : evaluated.items)
                if (item.path == it.key() || item.path.endsWith(u'/' + it.key()))
                    item.material.environmentRotation = rot;
        }
        render::RenderOptions ro;
        ro.size = render::renderSizeFor(render::FrameKind::V4SnapshotHalf);
        ro.idPass = true;
        // SSR reads the previous frame (R4P§2): the reference snapshots were
        // taken ≥ 1 s after the last change, so the frame is drawn until it settles.
        const int frames = render::ssrActive(evaluated) ? render::SceneRenderer::SettleFrames : 1;
        render::RenderResult res;
        for (int f = 0; f < frames && (f == 0 || res.ok); ++f)
            res = d->renderer->render(evaluated, ro);
        if (!res.ok) {
            r.error = res.error;
            out.append(r);
            continue;
        }
        r.rendered = true;
        r.ours = render::toReferenceLayout(res.image, render::FrameKind::V4SnapshotHalf);
        r.ids = res.ids;
        r.approximations = evaluated.approximations;
        r.warnings = evaluated.warnings + library.errors();
        render::DiffOptions o;
        o.kind = render::FrameKind::V4SnapshotHalf;
        o.gate = inR2cGate(r.shot.frameName)   ? render::Gate::R2Ibl
                 : inR2dGate(r.shot.frameName) ? render::Gate::R2Area
                                               : render::Gate::R2Lab;
        o.iblMeanLimit = r.shot.frameName == QLatin1String("ibl_def_m_r100") ? 4 : 2;
        o.ids = res.ids;
        r.metrics = render::compareFrames(r.ours, r.reference, o);
        out.append(r);
    }
    // The scene is closed so the next experiment starts clean.
    d->run(QStringLiteral("SCENE CLOSE #%1").arg(scene));
    return out;
}

SphereFit fitSphere(const QImage &frameIn, Vec3d centreWorld, double radiusWorld, const Vec3d &L, const Vec3d &camPos,
                    const SphereModel &model, int channel)
{
    SphereFit fit;
    const QImage frame = frameIn.convertToFormat(QImage::Format_RGBA8888);
    const double k = PxPerUnitHalf;
    const double cx = frame.width() / 2.0 + centreWorld.x * k, cy = frame.height() / 2.0 - centreWorld.y * k;
    const double R = radiusWorld * k;
    double sxy = 0, sxx = 0;
    QList<std::pair<double, double>> samples;
    for (int y = 0; y < frame.height(); ++y) {
        const uchar *line = frame.constScanLine(y);
        for (int x = 0; x < frame.width(); ++x) {
            const double dx = (x + 0.5 - cx) / R, dy = -(y + 0.5 - cy) / R;
            const double rr = dx * dx + dy * dy;
            if (rr > 0.92 * 0.92 || line[4 * x + 3] != 255)
                continue;
            const Vec3d N{dx, dy, std::sqrt(1.0 - rr)};
            const Vec3d P = centreWorld + N * radiusWorld;
            const Vec3d V = (camPos - P).normalized();
            const double f = model(N, V, L.normalized());
            const double c = render::v4Decode(line[4 * x + channel] / 255.0);
            if (line[4 * x + channel] >= 254)
                continue; // saturated
            samples.append({f, c});
            sxy += f * c;
            sxx += f * f;
        }
    }
    if (sxx <= 0 || samples.isEmpty())
        return fit;
    fit.scale = sxy / sxx;
    fit.pixels = int(samples.size());
    double se = 0, sc = 0;
    for (const auto &[f, c] : samples) {
        se += (c - fit.scale * f) * (c - fit.scale * f);
        sc += c * c;
    }
    fit.rms = sc > 0 ? std::sqrt(se / sc) : 0;
    return fit;
}

} // namespace obc::v4probes
