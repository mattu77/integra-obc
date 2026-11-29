// obcnative-bench: the native view benchmark of specs/native/performance.md
// §5 without the editor UI. Shows a scene in a real on-screen SceneView (its
// render thread and swapchain) at 1920 × 1080 device pixels and measures the
// phases P1 static, P2 playback, P3 editing while playing (container deltas
// at 30 Hz through the ViewFeed, as the native backend's publisher sends
// them) and P4 a structure storm while playing (a rebuild every 100 ms), with
// vsync on and off. Writes one JSON file with the per-phase metrics.
//
//   obcnative-bench [--scene nb1|nb2|nb3|<file.vdb>] [--phases P1,P2,P3,P4]
//                   [--seconds 20] [--warmup 300] [--vsync on|off|both]
//                   [--size 1920x1080] [--out <file.json>] [--keep-scene <file.vdb>]
//   obcnative-bench --backend --scene <scene.vdb> --assets <closure dir> […]
//       the editor's path instead: the scene loaded by the native backend, the
//       view fed by its publisher, P2–P4 driven by native::BenchTraffic (the
//       editor's commands and polls at their real rates, NF§5.2), GET latencies
//       measured on the interpreter thread.
//
// NB-2 / NB-3 are generated at codec level from the native templates
// (resources/native/parts_*.vdb) with a fixed seed until the backend's
// command-language generator (NF§5.1) replaces it.
#include "native/AssetStore.h"
#include "native/BenchTraffic.h"
#include "native/Interpreter.h"
#include "native/testing/NativeBackend.h"
#include "viewservice/SceneSources.h"
#include "nativeview/SceneView.h"
#include "viewservice/ViewRenderer.h"

#include "codec/AssetData.h"
#include "codec/AssetPackage.h"
#include "codec/SceneData.h"
#include "codec/VdbFile.h"
#include "render/AssetLibrary.h"
#include "render/RenderMath.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QRandomGenerator>
#include <QScreen>
#include <QSet>
#include <QTimer>
#include <QWindow>

#include <algorithm>
#include <cstdio>
#include <cmath>

using namespace obc;

namespace {

// --- scene generation --------------------------------------------------------------------------

struct Generated {
    std::unique_ptr<codec::SceneDocument> doc;
    render::AssetLibrary assets;
    QString description;
};

QString resource(const QString &name)
{
    return QStringLiteral(OBC_SOURCE_DIR "/resources/native/") + name;
}

QByteArray imageItemFrom(const codec::AssetItem &templ, const codec::AssetId &id, const QByteArray &name, int w, int h,
                         quint32 seed, codec::AssetItem *out)
{
    codec::ImagePicture pic;
    pic.width = quint32(w);
    pic.height = quint32(h);
    pic.glFormat = codec::ImagePicture::GlRgba;
    pic.pixels.resize(qsizetype(w) * h * 4);
    uchar *p = reinterpret_cast<uchar *>(pic.pixels.data());
    QRandomGenerator rng(seed);
    const int r = int(rng.bounded(256)), g = int(rng.bounded(256)), b = int(rng.bounded(256));
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x, p += 4) {
            const bool check = ((x / 64) + (y / 64)) % 2;
            p[0] = uchar(check ? r : 255 - r);
            p[1] = uchar(check ? g : (x * 255) / std::max(1, w - 1));
            p[2] = uchar(check ? b : (y * 255) / std::max(1, h - 1));
            p[3] = 255;
        }
    *out = templ;
    out->id = id;
    out->name = name;
    out->setUnitStream("Data", codec::ImageAsset::encodeData(name, pic));
    const QByteArray size = QStringLiteral("s=%1*%2").arg(w).arg(h).toLatin1();
    for (const char *unit : {"Data", "Original"})
        if (codec::AssetUnit *u = out->unit(unit); u && u->attributes.size() > 1)
            u->attributes[1] = size;
    return size;
}

std::optional<render::LoadedScene> load(const QString &path, render::AssetLibrary *assets)
{
    QString e;
    auto s = render::AssetLibrary::loadScene(path, {}, assets, &e);
    if (!s)
        std::fprintf(stderr, "%s: %s\n", qPrintable(path), qPrintable(e));
    return s;
}

// One container of the generated tree: a template copy and its edits.
struct Spec {
    QString templ;   // container name in the template scene
    QString plugin;  // geometry plugin replacing the template's (empty: keep)
    QString text;    // V4 / classic text
    int image = -1;  // reference index for a V4 colour texture / classic texture
    int depth = 0;   // 0 = top level
    render::Vec3d position, rotation, scaling{1, 1, 1};
    double hue = 0;
    bool animated = false; // keeps the template's channels (offset to its position)
};

// Removes every channel (02A0) of a container copy: a static container.
void dropChannels(codec::Element &e)
{
    for (int i = int(e.children.size()) - 1; i >= 0; --i) {
        if (e.children[size_t(i)].id == 0x02A0)
            e.removeChild(i);
        else
            dropChannels(e.children[size_t(i)]);
    }
}

// Builds the 07C5 tree of `specs` (pre-order with depths) from template elements.
void buildTree(codec::Element &list, const QList<Spec> &specs, const QHash<QString, codec::Element> &templ)
{
    QList<codec::Element *> stack{&list};
    for (qsizetype i = 0; i < specs.size(); ++i) {
        const Spec &s = specs[i];
        while (stack.size() > s.depth + 1)
            stack.removeLast();
        codec::Element *parent = stack.last();
        const bool hasChildren = i + 1 < specs.size() && specs[i + 1].depth > s.depth;
        codec::Element entry(0x07C4);
        entry.setPayload(QByteArray(1, hasChildren ? 1 : 0));
        codec::Element c = templ.value(s.templ);
        if (!s.animated)
            dropChannels(c);
        entry.appendChild(std::move(c));
        parent->appendChild(std::move(entry));
        if (hasChildren) {
            parent->appendChild(codec::Element(0x07C5));
            stack.append(&parent->children.back());
        }
    }
}

void applySpecs(codec::SceneDocument &doc, const QList<Spec> &specs)
{
    const QList<codec::SceneContainer *> all = doc.allContainers();
    for (qsizetype i = 0; i < all.size() && i < specs.size(); ++i) {
        codec::SceneContainer &c = *all[i];
        const Spec &s = specs[i];
        c.setName(QStringLiteral("%1_%2").arg(s.templ).arg(i));
        const codec::Vec3 p{float(s.position.x), float(s.position.y), float(s.position.z)};
        c.setPosition(p);
        c.setRotation({float(s.rotation.x), float(s.rotation.y), float(s.rotation.z)});
        c.setScaling({float(s.scaling.x), float(s.scaling.y), float(s.scaling.z)});
        // The template's animation moves around the container's own place.
        codec::SceneTransform &tf = c.transformCopy ? *c.transformCopy : c.transform;
        for (codec::SceneTransform *t : {&c.transform, c.transformCopy ? &*c.transformCopy : nullptr})
            if (t)
                for (codec::SceneChannel &ch : t->channels)
                    for (codec::ScenePathPoint &pp : ch.path)
                        for (int k = 0; k < 3; ++k)
                            pp.position.value[size_t(k)] += p[size_t(k)];
        Q_UNUSED(tf);
        if (c.geometry) {
            if (!s.plugin.isEmpty() && c.geometry->plugin)
                c.geometry->plugin->name.value = s.plugin.toUtf8();
            if (!s.text.isEmpty()) {
                c.geometry->text.value = s.text.toUtf8();
                c.geometry->classicText.value = (s.text + u'\n').toUtf8();
            }
        }
        const float r = float(0.5 + 0.5 * std::cos(s.hue)), g = float(0.5 + 0.5 * std::cos(s.hue + 2.1)),
                    b = float(0.5 + 0.5 * std::cos(s.hue + 4.2));
        if (c.v4Material) {
            c.v4Material->color.value = {r, g, b, 1};
            c.v4Material->diffuseColor.value = {r, g, b, 1};
            if (s.image >= 0)
                c.v4Material->colorTextureRef.value = quint32(s.image);
        }
        if (c.material) {
            c.material->diffuse.value = {r, g, b, 1};
            c.material->ambient.value = {r * 0.5f, g * 0.5f, b * 0.5f, 1};
        }
        if (c.texture && s.image >= 0)
            c.texture->imageRef.value = quint32(s.image);
        codec::writeContainerElement(c);
        codec::writeChannelList(c.transform.channels);
        if (c.transformCopy)
            codec::writeChannelList(c.transformCopy->channels);
    }
}

QString text40(int i)
{
    static const char *words[] = {"Studio", "Breaking", "News", "Weather", "Sport", "Live", "Election", "Market", "Update", "Headline"};
    QString t;
    for (int k = 0; t.size() < 40; ++k)
        t += QLatin1String(words[(i + k * 3) % 10]) + u' ';
    return t.left(40);
}

// NB-2-like V4 studio (NF§5.1): `count` containers, depth ≤ 8.
std::unique_ptr<Generated> generateV4(int count, int bigImages, int smallImages, QString *error)
{
    auto out = std::make_unique<Generated>();
    auto parts = load(resource(QStringLiteral("parts_v4.vdb")), &out->assets);
    if (!parts) {
        *error = QStringLiteral("parts_v4.vdb");
        return nullptr;
    }
    codec::SceneDocument &src = *parts->document;
    QHash<QString, codec::Element> templ;
    for (codec::SceneContainer *c : src.allContainers())
        templ.insert(c->nameText(), *c->el);
    // Images: the generated ones join the scene's list 2.
    QList<codec::AssetId> refs = src.references;
    const codec::AssetItem imgTemplate = out->assets.item(refs.value(0)).value_or(codec::AssetItem{});
    QList<int> imageIndex;
    for (int i = 0; i < bigImages + smallImages; ++i) {
        codec::AssetItem it;
        const int size = i < bigImages ? 2048 : 256;
        const codec::AssetId id = codec::AssetId::parse(QStringLiteral("{%1-0000-4000-8000-%2}")
                                                            .arg(0xB0000000u + quint32(i), 8, 16, QLatin1Char('0'))
                                                            .arg(quint64(i), 12, 16, QLatin1Char('0')));
        imageItemFrom(imgTemplate, id, QStringLiteral("bench_img_%1").arg(i).toUtf8(), size, size, quint32(i), &it);
        out->assets.addItem(it);
        imageIndex << int(refs.size());
        refs << id;
    }
    QRandomGenerator rng(20261019);
    QList<Spec> specs;
    static const char *plugins[] = {"Rectangle", "Cube", "Sphere", "Cylinder", "Torus", "Noggi", "2DRibbon"};
    int geom = 0, texts = 0, phong = 0, pbr = 0, lights = 0, funcs = 0, animated = 0;
    for (int i = 0; i < count; ++i) {
        Spec s;
        // Chains of up to 8 levels: every 8th container starts a new top-level chain.
        s.depth = (i % 8 == 0) ? 0 : std::min(7, specs.last().depth + int(rng.bounded(2)));
        if (i % 8 != 0 && rng.bounded(3) == 0)
            s.depth = std::max(0, specs.last().depth - 1);
        if (s.depth > 0 && i % 8 == 0)
            s.depth = 0;
        const double spread = s.depth == 0 ? 1 : 0.15;
        s.position = {(rng.generateDouble() - 0.5) * 1700 * spread, (rng.generateDouble() - 0.5) * 900 * spread,
                      (rng.generateDouble() - 0.5) * 300 * spread};
        s.rotation = {0, 0, rng.generateDouble() * 30};
        const double sc = s.depth == 0 ? 0.25 + rng.generateDouble() * 0.2 : 0.9;
        s.scaling = {sc, sc, sc};
        s.hue = rng.generateDouble() * 6.28;
        const int kind = i % 10;
        if (kind < 5 && geom < count / 2) {
            // Geometry: 300 animated (position path + a plugin parameter
            // channel), 200 Phong with images, 100 PBR, the rest plain.
            s.templ = QStringLiteral("rect");
            if (animated < 300) {
                s.animated = true;
                ++animated;
            } else if (phong < 200) {
                s.templ = QStringLiteral("phong_img");
                s.image = imageIndex.value(phong % std::max<qsizetype>(1, imageIndex.size()), 0);
                ++phong;
            } else if (pbr < 100) {
                s.templ = QStringLiteral("pbr");
                ++pbr;
            }
            s.plugin = QLatin1String(plugins[geom % 7]);
            ++geom;
        } else if (kind == 5 && texts < 300) {
            s.templ = QStringLiteral("text");
            s.text = text40(i);
            ++texts;
        } else if (kind == 6 && lights < 16) {
            s.templ = QStringLiteral("light");
            ++lights;
        } else if (kind == 7 && funcs < 60) {
            s.templ = QStringLiteral("func");
            ++funcs;
        } else {
            s.templ = QStringLiteral("builtins"); // alpha + its channel, key, expert
            s.animated = (i % 20) == 9;           // some alpha channels
        }
        specs << s;
    }
    // The tree replaces the template's containers (07C5 of the document).
    codec::Element root = src.root();
    codec::Element *list = root.path({0x0690, 0x07C0, 0x07C0, 0x07C3, 0x07C5});
    list->children.clear();
    list->parts.clear();
    buildTree(*list, specs, templ);
    QString e;
    auto doc = codec::SceneDocument::fromRoot(std::move(root), refs, &e);
    if (!doc) {
        *error = e;
        return nullptr;
    }
    out->doc = std::make_unique<codec::SceneDocument>(std::move(*doc));
    applySpecs(*out->doc, specs);
    out->description = QStringLiteral("generated V4: %1 containers, %2 geometry plugins (%3 animated), %4 texts, %5 Phong (images), "
                                      "%6 PBR, %7 lights, %8 function plugins, %9 images")
                           .arg(count)
                           .arg(geom)
                           .arg(animated)
                           .arg(texts)
                           .arg(phong)
                           .arg(pbr)
                           .arg(lights)
                           .arg(funcs)
                           .arg(bigImages + smallImages);
    return out;
}

// NB-3-like classic V3 scene.
std::unique_ptr<Generated> generateV3(int count, int images, QString *error)
{
    auto out = std::make_unique<Generated>();
    auto partsB = load(resource(QStringLiteral("parts_v3b.vdb")), &out->assets);
    auto parts = load(resource(QStringLiteral("parts_v3.vdb")), &out->assets);
    auto partsV4 = load(resource(QStringLiteral("parts_v4.vdb")), &out->assets);
    if (!partsB || !parts || !partsV4) {
        *error = QStringLiteral("parts_v3 / parts_v3b / parts_v4");
        return nullptr;
    }
    QHash<QString, codec::Element> templ;
    for (codec::SceneContainer *c : partsB->document->allContainers())
        templ.insert(c->nameText(), *c->el);
    for (codec::SceneContainer *c : parts->document->allContainers())
        templ.insert(QStringLiteral("v3_") + c->nameText(), *c->el);
    // Animated variants: the V4 rect's position channel in the classic transformation.
    codec::Element positionChannels(0x0223);
    for (codec::SceneContainer *c : partsV4->document->allContainers())
        if (c->nameText() == QLatin1String("rect")) {
            // The channels the host reads: those of the slot-26 copy in V4 (S§6.2).
            const codec::SceneTransform &tf = c->transform;
            if (tf.el)
                if (const codec::Element *list = tf.el->child(0x0223))
                    positionChannels = *list;
        }
    for (const QString &name : {QStringLiteral("tex"), QStringLiteral("v3_tex")}) {
        codec::Element e = templ.value(name);
        codec::SceneContainer d = codec::decodeContainerElement(&e);
        // Both transformation copies (the host reads slot 26's when present, S§6.2).
        for (codec::SceneTransform *t : {&d.transform, d.transformCopy ? &*d.transformCopy : nullptr})
            if (t && t->el) {
                if (codec::Element *old = t->el->child(0x0223))
                    *old = positionChannels;
                else
                    t->el->appendChild(positionChannels);
            }
        templ.insert(name + QStringLiteral("_anim"), e);
    }
    QList<codec::AssetId> refs = partsB->document->references;
    codec::AssetItem imgTemplate;
    for (const codec::AssetId &id : refs)
        if (auto it = out->assets.item(id); it && it->type == 49)
            imgTemplate = *it;
    QList<int> imageIndex;
    for (int i = 0; i < images; ++i) {
        codec::AssetItem it;
        const codec::AssetId id = codec::AssetId::parse(QStringLiteral("{%1-0000-4000-8000-%2}")
                                                            .arg(0xC0000000u + quint32(i), 8, 16, QLatin1Char('0'))
                                                            .arg(quint64(i), 12, 16, QLatin1Char('0')));
        imageItemFrom(imgTemplate, id, QStringLiteral("bench_v3_img_%1").arg(i).toUtf8(), 512, 512, quint32(1000 + i), &it);
        out->assets.addItem(it);
        imageIndex << int(refs.size());
        refs << id;
    }
    QRandomGenerator rng(20261020);
    QList<Spec> specs;
    int texts = 0, textured = 0, animated = 0;
    for (int i = 0; i < count; ++i) {
        Spec s;
        s.depth = (i % 4 == 0) ? 0 : 1;
        const double spread = s.depth == 0 ? 1 : 0.2;
        s.position = {(rng.generateDouble() - 0.5) * 1700 * spread, (rng.generateDouble() - 0.5) * 900 * spread, 0};
        const double sc = s.depth == 0 ? 0.2 + rng.generateDouble() * 0.2 : 0.8;
        s.scaling = {sc, sc, sc};
        s.rotation = {0, 0, rng.generateDouble() * 40};
        s.hue = rng.generateDouble() * 6.28;
        if (i % 4 == 3 && texts < 500) {
            s.templ = QStringLiteral("v3_ctext");
            s.text = text40(i).left(24);
            ++texts;
        } else if (textured < 400 && i % 4 == 1) {
            s.templ = QStringLiteral("tex");
            s.image = imageIndex.value(textured % std::max<qsizetype>(1, imageIndex.size()), 0);
            ++textured;
        } else {
            s.templ = QStringLiteral("v3_tex");
        }
        if (s.templ != QLatin1String("v3_ctext") && animated < 1200) {
            s.templ += QStringLiteral("_anim");
            s.animated = true;
            ++animated;
        }
        specs << s;
    }
    codec::Element root = partsB->document->root();
    // The stage of the V4 parts scene (director Main) so that channels have a director.
    if (codec::Element *stage = partsV4->document->root().path({0x0690, 0x0740}))
        if (codec::Element *mine = root.path({0x0690, 0x0740}))
            *mine = *stage;
    codec::Element *list = root.path({0x0690, 0x07C0, 0x07C0, 0x07C3, 0x07C5});
    list->children.clear();
    list->parts.clear();
    buildTree(*list, specs, templ);
    QString e;
    auto doc = codec::SceneDocument::fromRoot(std::move(root), refs, &e);
    if (!doc) {
        *error = e;
        return nullptr;
    }
    out->doc = std::make_unique<codec::SceneDocument>(std::move(*doc));
    applySpecs(*out->doc, specs);
    out->description = QStringLiteral("generated V3: %1 containers (%5 with a position channel), %2 classic texts, %3 classic textures (%4 images 512²)")
                           .arg(count)
                           .arg(texts)
                           .arg(textured)
                           .arg(images)
                           .arg(animated);
    return out;
}

// --- measurement ---------------------------------------------------------------------------------

struct Sample {
    double frameMs, workMs, cpuMs, gpuMs, applyMs, evalMs, animMs, settleMs, evaluateMs, scenePassMs;
    bool scenePass;
};

struct Collector {
    QMutex mutex;
    QList<Sample> samples;
    bool recording = false;
    qint64 frames = 0;
};

double percentile(QList<double> v, double p)
{
    if (v.isEmpty())
        return 0;
    std::sort(v.begin(), v.end());
    const qsizetype i = std::clamp<qsizetype>(qsizetype(std::ceil(p * double(v.size()))) - 1, 0, v.size() - 1);
    return v[i];
}

QJsonObject stats(const QList<double> &v)
{
    return {{QStringLiteral("p50"), percentile(v, 0.50)}, {QStringLiteral("p95"), percentile(v, 0.95)},
            {QStringLiteral("p99"), percentile(v, 0.99)}, {QStringLiteral("max"), v.isEmpty() ? 0.0 : *std::max_element(v.begin(), v.end())}};
}

double rssMb()
{
    QFile f(QStringLiteral("/proc/self/status"));
    if (!f.open(QIODevice::ReadOnly))
        return 0;
    for (const QByteArray &line : f.readAll().split('\n'))
        if (line.startsWith("VmRSS:"))
            return line.mid(6).trimmed().split(' ').value(0).toDouble() / 1024.0;
    return 0;
}

void spin(int ms)
{
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
}

} // namespace

// NF§5.2 through the native backend: real interpreter traffic, the publisher's deltas.
int runBackend(QApplication &app, const QCommandLineParser &cli)
{
    auto store = std::make_shared<native::MemoryAssetStore>();
    store->addFolder(QStringLiteral("/bench"));
    QString err;
    const QString scenePath = cli.value(QStringLiteral("scene"));
    if (!store->putFile(scenePath, QStringLiteral("/bench"), &err)) {
        std::fprintf(stderr, "obcnative-bench: %s\n", qPrintable(err));
        return 1;
    }
    for (const QFileInfo &f : QDir(cli.value(QStringLiteral("assets"))).entryInfoList({QStringLiteral("*.vdb")}, QDir::Files))
        store->putFile(f.absoluteFilePath(), QStringLiteral("/bench"));
    QFile f(scenePath);
    auto vdb = f.open(QIODevice::ReadOnly) ? codec::VdbFile::parse(f.readAll()) : std::nullopt;
    if (!vdb)
        return 1;
    const QStringList sz = cli.value(QStringLiteral("size")).split(u'x');
    const QSize devicePixels(sz.value(0).toInt(), sz.value(1).toInt());
    const QStringList phases = cli.value(QStringLiteral("phases")).split(u',', Qt::SkipEmptyParts);
    const int seconds = cli.value(QStringLiteral("seconds")).toInt();
    const bool vsync = cli.value(QStringLiteral("vsync")) != QLatin1String("off");

    native::NativeBackend b;
    b.setAssetStore(store);
    b.start();
    auto sync = [&](const QString &command) {
        QString reply;
        bool done = false;
        b.send(command, [&](const EngineReply &r) {
            reply = r.payload;
            done = true;
        });
        QElapsedTimer t;
        t.start();
        while (!done && t.elapsed() < 120000)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        return reply;
    };
    QElapsedTimer loadTimer;
    loadTimer.start();
    const QString scene = sync(QStringLiteral("SCENE LOAD \"%1\" -1").arg(vdb->id().toEngineString(true)));
    const double loadSeconds = loadTimer.elapsed() / 1000.0;
    sync(QStringLiteral("EDITOR CREATE SCENE"));
    native::Interpreter &in = b.interpreter();
    nativeview::SceneView::Options opt;
    opt.vsync = vsync;
    opt.continuous = true;
    auto view = std::make_unique<nativeview::SceneView>(nullptr, in.viewHost(1), in.viewFeed(1), opt);
    view->setWindowTitle(QStringLiteral("obcnative-bench (native backend)"));
    const qreal dpr = app.primaryScreen() ? app.primaryScreen()->devicePixelRatio() : 1.0;
    view->resize(QSize(int(devicePixels.width() / dpr), int(devicePixels.height() / dpr)));
    view->show();
    if (view->isOffscreen())
        view->setOffscreenSize(devicePixels);
    spin(500);
    Collector col;
    view->setFrameObserver([&col](const nativeview::FrameStats &s, qint64 frameNs, qint64 workNs, double gpuMs) {
        QMutexLocker lock(&col.mutex);
        ++col.frames;
        if (col.recording)
            col.samples.append({frameNs / 1e6, workNs / 1e6, s.cpuMs, gpuMs, s.applyMs, s.evalMs, s.animMs, s.settleMs, s.evaluateMs,
                                s.scenePassMs, s.scenePass});
    });
    sync(QStringLiteral("EDITOR*1*MAIN_LAYER SET_OBJECT \"%1\" USE_CONFIG_VALUE").arg(scene));
    QElapsedTimer residency;
    residency.start();
    view->grabFrame(false, 120000);
    const double residentSeconds = residency.elapsed() / 1000.0;
    std::printf("scene %s: loaded in %.2f s, resident after %.2f s, %s backend, vsync %s\n", qPrintable(scenePath), loadSeconds,
                residentSeconds, qPrintable(view->backendName()), vsync ? "on" : "off");
    if (cli.isSet(QStringLiteral("grab")))
        view->grabFrame(true, 30000).save(cli.value(QStringLiteral("grab")));
    native::BenchTraffic traffic(&b, scene);
    if (!traffic.prepare(&err)) {
        std::fprintf(stderr, "obcnative-bench: %s\n", qPrintable(err));
        return 1;
    }
    spin(cli.value(QStringLiteral("warmup")).toInt() * 17);
    QJsonArray runs;
    for (const QString &phase : phases) {
        const native::BenchTraffic::Phase ph = phase == QLatin1String("P1") ? native::BenchTraffic::Phase::Static
                                               : phase == QLatin1String("P2") ? native::BenchTraffic::Phase::Playback
                                               : phase == QLatin1String("P3") ? native::BenchTraffic::Phase::Editing
                                                                              : native::BenchTraffic::Phase::Storm;
        traffic.playAll(ph != native::BenchTraffic::Phase::Static);
        spin(300);
        in.viewFeed(1)->takeLatencies();
        traffic.takeGetLatencies();
        traffic.start(ph);
        {
            QMutexLocker lock(&col.mutex);
            col.samples.clear();
            col.recording = true;
        }
        spin(seconds * 1000);
        {
            QMutexLocker lock(&col.mutex);
            col.recording = false;
        }
        traffic.stop();
        traffic.playAll(false);
        b.flush(10000);
        spin(300);
        QList<double> frame, work, cpu, gpu, apply, eval;
        int missed = 0;
        {
            QMutexLocker lock(&col.mutex);
            for (const Sample &x : col.samples) {
                frame << x.frameMs;
                work << x.workMs;
                cpu << x.cpuMs;
                if (x.gpuMs > 0)
                    gpu << x.gpuMs;
                apply << x.applyMs;
                eval << x.evalMs;
                missed += x.frameMs > 1.5 * 16.667 ? 1 : 0;
            }
        }
        {
            // The longest frame and what it did (stall diagnosis).
            QMutexLocker lock(&col.mutex);
            const Sample *w = nullptr;
            for (const Sample &x : col.samples)
                if (!w || x.frameMs > w->frameMs)
                    w = &x;
            if (w)
                std::printf("    worst frame %.1f ms: work %.1f cpu %.1f apply %.1f eval %.1f anim %.1f function pass %.1f evaluator %.1f record %.1f\n",
                            w->frameMs, w->workMs, w->cpuMs, w->applyMs, w->evalMs, w->animMs, w->settleMs, w->evaluateMs, w->scenePassMs);
        }
        QList<double> e2p, gets;
        for (qint64 ns : in.viewFeed(1)->takeLatencies())
            e2p << ns / 1e6;
        for (qint64 ns : traffic.takeGetLatencies())
            gets << ns / 1e6;
        runs.append(QJsonObject{{QStringLiteral("phase"), phase},
                                {QStringLiteral("vsync"), vsync},
                                {QStringLiteral("frames"), int(frame.size())},
                                {QStringLiteral("presentIntervalMs"), stats(frame)},
                                {QStringLiteral("frameTimeMs"), stats(work)},
                                {QStringLiteral("renderThreadCpuMs"), stats(cpu)},
                                {QStringLiteral("gpuMs"), stats(gpu)},
                                {QStringLiteral("deltaApplyMs"), stats(apply)},
                                {QStringLiteral("evalMs"), stats(eval)},
                                {QStringLiteral("missedVsyncs"), missed},
                                {QStringLiteral("editToPhotonMs"), stats(e2p)},
                                {QStringLiteral("getLatencyMs"), stats(gets)},
                                {QStringLiteral("commands"), traffic.commandsSent()},
                                {QStringLiteral("rssMb"), rssMb()}});
        std::printf("%s frames %5lld | interval p50 %.2f p99 %.2f max %.2f ms | cpu p99 %.2f | gpu p99 %.2f | missed %d | e2p p99 %.1f ms "
                    "| GET p50 %.3f p99 %.3f ms (%lld) | RSS %.0f MB\n",
                    qPrintable(phase), qint64(frame.size()), percentile(frame, 0.5), percentile(frame, 0.99),
                    frame.isEmpty() ? 0.0 : *std::max_element(frame.begin(), frame.end()), percentile(cpu, 0.99), percentile(gpu, 0.99), missed,
                    percentile(e2p, 0.99), percentile(gets, 0.5), percentile(gets, 0.99), qint64(gets.size()), rssMb());
    }
    if (cli.isSet(QStringLiteral("out"))) {
        QFile o(cli.value(QStringLiteral("out")));
        if (o.open(QIODevice::WriteOnly))
            o.write(QJsonDocument(QJsonObject{{QStringLiteral("scene"), scenePath}, {QStringLiteral("loadSeconds"), loadSeconds},
                                              {QStringLiteral("residentSeconds"), residentSeconds}, {QStringLiteral("runs"), runs}})
                        .toJson());
    }
    view.reset();
    return 0;
}

int main(int argc, char **argv)
{
    obc::native::NativeBackend::preferLocalMemory(); // before any thread (A11)
    QApplication app(argc, argv);
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    QCommandLineParser cli;
    cli.addHelpOption();
    cli.addOption({QStringLiteral("scene"), QStringLiteral("nb1, nb2, nb3 or a scene .vdb"), QStringLiteral("scene"), QStringLiteral("nb2")});
    cli.addOption({QStringLiteral("phases"), QStringLiteral("P1,P2,P3,P4"), QStringLiteral("list"), QStringLiteral("P1,P2,P3,P4")});
    cli.addOption({QStringLiteral("seconds"), QStringLiteral("seconds per phase"), QStringLiteral("n"), QStringLiteral("20")});
    cli.addOption({QStringLiteral("warmup"), QStringLiteral("warm-up frames"), QStringLiteral("n"), QStringLiteral("300")});
    cli.addOption({QStringLiteral("vsync"), QStringLiteral("on, off or both"), QStringLiteral("mode"), QStringLiteral("both")});
    cli.addOption({QStringLiteral("size"), QStringLiteral("view size in device pixels"), QStringLiteral("WxH"), QStringLiteral("1920x1080")});
    cli.addOption({QStringLiteral("out"), QStringLiteral("JSON metrics file"), QStringLiteral("file")});
    cli.addOption({QStringLiteral("containers"), QStringLiteral("generated scene size"), QStringLiteral("n")});
    cli.addOption({QStringLiteral("grab"), QStringLiteral("save a frame with overlays to this PNG"), QStringLiteral("file")});
    cli.addOption({QStringLiteral("backend"), QStringLiteral("through the native backend with real editor traffic")});
    cli.addOption({QStringLiteral("assets"), QStringLiteral("directory with the scene's referenced .vdb files"), QStringLiteral("dir")});
    cli.process(app);
    if (cli.isSet(QStringLiteral("backend")))
        return runBackend(app, cli);

    // The scene.
    std::unique_ptr<Generated> gen;
    QString error;
    const QString which = cli.value(QStringLiteral("scene"));
    QElapsedTimer genTimer;
    genTimer.start();
    if (which == QLatin1String("nb2")) {
        gen = generateV4(cli.isSet(QStringLiteral("containers")) ? cli.value(QStringLiteral("containers")).toInt() : 3000, 64, 256, &error);
    } else if (which == QLatin1String("nb3")) {
        gen = generateV3(cli.isSet(QStringLiteral("containers")) ? cli.value(QStringLiteral("containers")).toInt() : 2000, 400, &error);
    } else {
        gen = std::make_unique<Generated>();
        const QString path = which == QLatin1String("nb1") ? resource(QStringLiteral("parts_v4.vdb")) : which;
        gen->assets.addPath(QStringLiteral(OBC_SOURCE_DIR "/specs/native/vectors/blobs"));
        auto s = load(path, &gen->assets);
        if (!s)
            return 1;
        gen->doc = std::move(s->document);
        gen->description = QStringLiteral("%1 (%2 containers)").arg(path).arg(gen->doc->allContainers().size());
    }
    if (!gen) {
        std::fprintf(stderr, "scene generation failed: %s\n", qPrintable(error));
        return 1;
    }
    const double genSeconds = genTimer.elapsed() / 1000.0;
    codec::SceneDocument &doc = *gen->doc;
    std::printf("scene: %s (built in %.1f s)\n", qPrintable(gen->description), genSeconds);

    const QStringList sz = cli.value(QStringLiteral("size")).split(u'x');
    const QSize devicePixels(sz.value(0).toInt(), sz.value(1).toInt());
    const QStringList phases = cli.value(QStringLiteral("phases")).split(u',', Qt::SkipEmptyParts);
    const int seconds = cli.value(QStringLiteral("seconds")).toInt();
    const int warmup = cli.value(QStringLiteral("warmup")).toInt();
    QList<bool> vsyncModes;
    const QString vs = cli.value(QStringLiteral("vsync"));
    if (vs == QLatin1String("on") || vs == QLatin1String("both"))
        vsyncModes << true;
    if (vs == QLatin1String("off") || vs == QLatin1String("both"))
        vsyncModes << false;

    QJsonObject report{{QStringLiteral("scene"), gen->description},
                       {QStringLiteral("containers"), int(doc.allContainers().size())},
                       {QStringLiteral("size"), cli.value(QStringLiteral("size"))}};
    QJsonArray runs;
    const qint64 sceneHandle = 50000;
    auto source = nativeview::sourceFromDocument(doc, sceneHandle, sceneHandle + 1, &gen->assets);
    const QList<codec::SceneContainer *> all = doc.allContainers();

    for (bool vsync : vsyncModes) {
        auto feed = std::make_shared<native::ViewFeed>();
        nativeview::SceneView::Options opt;
        opt.vsync = vsync;
        opt.continuous = true; // a frame every display refresh, also when idle (measuring)
        auto view = std::make_unique<nativeview::SceneView>(nullptr, nullptr, feed, opt);
        view->setWindowTitle(QStringLiteral("obcnative-bench"));
        const qreal dpr = app.primaryScreen() ? app.primaryScreen()->devicePixelRatio() : 1.0;
        view->resize(QSize(int(devicePixels.width() / dpr), int(devicePixels.height() / dpr)));
        view->show();
        if (view->isOffscreen())
            view->setOffscreenSize(devicePixels);
        spin(500);

        Collector col;
        nativeview::ViewRenderer *vr = view->renderer();
        bool forceScenePass = false;
        view->setFrameObserver([&col, &forceScenePass, &vr](const nativeview::FrameStats &s, qint64 frameNs, qint64 workNs, double gpuMs) {
            QMutexLocker lock(&col.mutex);
            ++col.frames;
            if (forceScenePass && vr)
                vr->markDirty();
            if (col.recording)
                col.samples.append({frameNs / 1e6, workNs / 1e6, s.cpuMs, gpuMs, s.applyMs, s.evalMs, s.animMs, s.settleMs, s.evaluateMs,
                                    s.scenePassMs, s.scenePass});
        });
        for (int i = 0; i < 250 && !view->renderer(); ++i)
            spin(20);
        vr = view->renderer();
        if (!vr) {
            std::fprintf(stderr, "no view renderer\n");
            return 1;
        }
        // Show the scene: view state, structure, stopped clocks.
        native::ViewDelta v;
        v.kind = native::ViewDelta::View;
        v.view.scene = sceneHandle;
        v.view.camera = 0;
        v.view.selection = {sceneHandle + 1};
        v.view.outputSize = {1920, 1080};
        feed->push(v);
        native::ViewDelta st;
        st.kind = native::ViewDelta::Structure;
        st.scene = sceneHandle;
        st.source = source;
        feed->push(st);
        native::ViewDelta clocks;
        clocks.kind = native::ViewDelta::Clocks;
        clocks.scene = sceneHandle;
        clocks.clocks = nativeview::clocksAt(doc, 0);
        feed->push(clocks);
        feed->commit(native::steadyNowNs());
        QElapsedTimer residency;
        residency.start();
        view->grabFrame(false, 120000); // waits until the mirror is built and every texture is resident
        const double residentSeconds = residency.elapsed() / 1000.0;
        std::printf("vsync %s: %s backend, resident after %.2f s\n", vsync ? "on" : "off", qPrintable(view->backendName()), residentSeconds);
        if (cli.isSet(QStringLiteral("grab")) && vsync == vsyncModes.first()) {
            const QImage g = view->grabFrame(true, 30000);
            g.save(cli.value(QStringLiteral("grab")));
        }
        auto waitFrames = [&](qint64 n) {
            qint64 start;
            {
                QMutexLocker lock(&col.mutex);
                start = col.frames;
            }
            while (true) {
                spin(20);
                QMutexLocker lock(&col.mutex);
                if (col.frames - start >= n)
                    break;
            }
        };
        waitFrames(warmup);

        for (const QString &phase : phases) {
            const bool playing = phase != QLatin1String("P1") && phase != QLatin1String("P1F");
            forceScenePass = phase == QLatin1String("P1F"); // static, but the scene pass every frame
            feed->takeLatencies();
            // Playback: every director from 0, re-based every second (a loop).
            auto restartClocks = [&] {
                native::ViewDelta c;
                c.kind = native::ViewDelta::Clocks;
                c.scene = sceneHandle;
                c.clocks = playing ? nativeview::runningClocks(doc, native::steadyNowNs()) : nativeview::clocksAt(doc, 0);
                feed->push(c);
                feed->commit(native::steadyNowNs());
            };
            restartClocks();
            QTimer loopTimer;
            QObject::connect(&loopTimer, &QTimer::timeout, restartClocks);
            if (playing)
                loopTimer.start(1000);
            // P3: container deltas at 30 Hz (a slider on Position X of one
            // container, a colour drag on another), as the publisher sends them.
            QTimer editTimer;
            int tick = 0;
            codec::Element slider = *all[0]->el, colour = *all[std::min<qsizetype>(all.size() - 1, 2)]->el;
            QObject::connect(&editTimer, &QTimer::timeout, [&] {
                ++tick;
                auto c = codec::decodeContainerElement(&slider);
                c.setPosition({float(-400 + (tick % 60) * 12), 0, 0});
                codec::writeContainerElement(c);
                native::ViewDelta d;
                d.kind = native::ViewDelta::Container;
                d.scene = sceneHandle;
                d.container = sceneHandle + 1;
                d.element = std::make_shared<const codec::Element>(slider);
                feed->push(d);
                auto c2 = codec::decodeContainerElement(&colour);
                if (c2.v4Material) {
                    c2.v4Material->color.value = {float((tick % 30) / 30.0), 0.5f, 1.0f - float((tick % 30) / 30.0), 1};
                    codec::writeContainerElement(c2);
                }
                native::ViewDelta d2 = d;
                d2.container = sceneHandle + 1 + std::min<qsizetype>(all.size() - 1, 2);
                d2.element = std::make_shared<const codec::Element>(colour);
                feed->push(d2);
                feed->commit(native::steadyNowNs());
            });
            if (phase == QLatin1String("P3"))
                editTimer.start(33);
            // P4: a structure rebuild every 100 ms (paste / delete / undo storms
            // are structural transactions, NF§3.3) alternating two revisions.
            QTimer stormTimer;
            int storm = 0;
            QObject::connect(&stormTimer, &QTimer::timeout, [&] {
                auto s = std::make_shared<native::SceneSource>(*source);
                s->revision = quint64(++storm + 1);
                native::ViewDelta d;
                d.kind = native::ViewDelta::Structure;
                d.scene = sceneHandle;
                d.source = s;
                feed->push(d);
                feed->commit(native::steadyNowNs());
            });
            if (phase == QLatin1String("P4"))
                stormTimer.start(100);

            {
                QMutexLocker lock(&col.mutex);
                col.samples.clear();
                col.recording = true;
            }
            spin(seconds * 1000);
            {
                QMutexLocker lock(&col.mutex);
                col.recording = false;
            }
            editTimer.stop();
            stormTimer.stop();
            loopTimer.stop();
            spin(300);

            QList<double> frame, work, cpu, gpu, apply, eval, anim, settle, evaluateL, scenePassL;
            int missed = 0, scenePasses = 0;
            {
                QMutexLocker lock(&col.mutex);
                for (const Sample &s : col.samples) {
                    frame << s.frameMs;
                    work << s.workMs;
                    cpu << s.cpuMs;
                    if (s.gpuMs > 0)
                        gpu << s.gpuMs;
                    apply << s.applyMs;
                    eval << s.evalMs;
                    anim << s.animMs;
                    settle << s.settleMs;
                    evaluateL << s.evaluateMs;
                    scenePassL << s.scenePassMs;
                    missed += s.frameMs > 1.5 * 16.667 ? 1 : 0;
                    scenePasses += s.scenePass ? 1 : 0;
                }
            }
            // The ten longest present intervals with what their frames did.
            QJsonArray worst;
            {
                QMutexLocker lock(&col.mutex);
                QList<Sample> sorted = col.samples;
                std::sort(sorted.begin(), sorted.end(), [](const Sample &a, const Sample &b) { return a.frameMs > b.frameMs; });
                for (qsizetype i = 0; i < std::min<qsizetype>(10, sorted.size()); ++i)
                    worst.append(QJsonObject{{QStringLiteral("interval"), sorted[i].frameMs}, {QStringLiteral("work"), sorted[i].workMs},
                                             {QStringLiteral("cpu"), sorted[i].cpuMs}, {QStringLiteral("gpu"), sorted[i].gpuMs},
                                             {QStringLiteral("eval"), sorted[i].evalMs}, {QStringLiteral("record"), sorted[i].scenePassMs}, {QStringLiteral("apply"), sorted[i].applyMs}});
            }
            QList<double> latency;
            for (qint64 ns : feed->takeLatencies())
                latency << ns / 1e6;
            QJsonObject r{{QStringLiteral("phase"), phase},
                          {QStringLiteral("vsync"), vsync},
                          {QStringLiteral("backend"), view->backendName()},
                          {QStringLiteral("frames"), int(frame.size())},
                          {QStringLiteral("scenePasses"), scenePasses},
                          {QStringLiteral("presentIntervalMs"), stats(frame)},
                          {QStringLiteral("frameTimeMs"), stats(work)},
                          {QStringLiteral("renderThreadCpuMs"), stats(cpu)},
                          {QStringLiteral("gpuMs"), stats(gpu)},
                          {QStringLiteral("deltaApplyMs"), stats(apply)},
                          {QStringLiteral("evalMs"), stats(eval)},
                          {QStringLiteral("animationMs"), stats(anim)},
                          {QStringLiteral("functionPassMs"), stats(settle)},
                          {QStringLiteral("evaluatorMs"), stats(evaluateL)},
                          {QStringLiteral("scenePassRecordMs"), stats(scenePassL)},
                          {QStringLiteral("missedVsyncs"), missed},
                          {QStringLiteral("editToPhotonMs"), stats(latency)},
                          {QStringLiteral("rssMb"), rssMb()},
                          {QStringLiteral("worstFrames"), worst},
                          {QStringLiteral("residentSeconds"), residentSeconds}};
            runs.append(r);
            std::printf("%s vsync %-3s frames %5lld | interval p50 %.2f p99 %.2f max %.2f ms | frame time p99 %.2f max %.2f | cpu p99 %.2f | gpu p99 %.2f | apply p99 %.2f | eval p99 %.2f "
                  "| missed %d | e2p p99 %.1f ms | RSS %.0f MB\n",
                  qPrintable(phase), vsync ? "on" : "off", qint64(frame.size()), percentile(frame, 0.5), percentile(frame, 0.99),
                  frame.isEmpty() ? 0.0 : *std::max_element(frame.begin(), frame.end()), percentile(work, 0.99),
                  work.isEmpty() ? 0.0 : *std::max_element(work.begin(), work.end()), percentile(cpu, 0.99), percentile(gpu, 0.99),
                  percentile(apply, 0.99), percentile(eval, 0.99), missed, percentile(latency, 0.99), rssMb());
            std::printf("    detail p99: animation %.2f, function pass %.2f, evaluator %.2f, scene pass recording %.2f ms\n",
                        percentile(anim, 0.99), percentile(settle, 0.99), percentile(evaluateL, 0.99), percentile(scenePassL, 0.99));
        }
        view.reset();
        spin(200);
    }
    report.insert(QStringLiteral("runs"), runs);
    if (cli.isSet(QStringLiteral("out"))) {
        QFile f(cli.value(QStringLiteral("out")));
        if (f.open(QIODevice::WriteOnly))
            f.write(QJsonDocument(report).toJson());
    }
    return 0;
}
