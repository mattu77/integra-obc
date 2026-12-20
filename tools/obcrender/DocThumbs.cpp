// obcrender doc-thumbs: the pictures of the geometry plugins for the user manual
// (docs/manual/plugin-reference.md, tools/manual/plugin-thumbs.sh). Every geometry class of
// the plugin host is put on a container of a new Legacy scene (through the native
// interpreter, in memory), with its default parameters and a plain material, rendered
// offscreen, cropped to what it drew and placed in a grid with its name: one PNG per
// category (the Plugins panel's folder), plugins-geometry-<category>.png. A category whose
// plugins mostly draw nothing without data (charts, tickers) gets no picture.
#include "DocThumbs.h"

#include "native/AssetStore.h"
#include "native/Interpreter.h"
#include "native/Runtime.h"

#include "codec/SceneData.h"
#include "pluginhost/PluginHost.h"
#include "render/AssetLibrary.h"
#include "render/Plugin.h"
#include "render/Renderer.h"
#include "render/SceneEvaluator.h"

#include <QDir>
#include <QFont>
#include <QImage>
#include <QMap>
#include <QPainter>
#include <QRegularExpression>
#include <QTextStream>

#include <algorithm>
#include <cstdlib>

namespace obc::doc {

namespace {

QTextStream &err()
{
    static QTextStream s(stderr);
    return s;
}

// Shapes that read better turned a little (a box seen from the front is a square).
bool isSolid(const QString &name)
{
    static const QStringList solid{QStringLiteral("Cube"), QStringLiteral("Cone"), QStringLiteral("Cylinder"),
                                   QStringLiteral("Cylinder3"), QStringLiteral("Sphere"), QStringLiteral("Torus"),
                                   QStringLiteral("Icosahedron"), QStringLiteral("Spring"), QStringLiteral("Cogwheel"),
                                   QStringLiteral("Globe"), QStringLiteral("Wave"), QStringLiteral("Cyc"),
                                   QStringLiteral("Wall"), QStringLiteral("MultiPanel"), QStringLiteral("DisplacementMap")};
    return solid.contains(name);
}

// The bounding box of the pixels that differ from the background (the corner pixel).
QRect drawnRect(const QImage &img)
{
    const QRgb bg = img.pixel(0, 0);
    auto differs = [bg](QRgb c) {
        return std::abs(qRed(c) - qRed(bg)) + std::abs(qGreen(c) - qGreen(bg)) + std::abs(qBlue(c) - qBlue(bg)) > 12;
    };
    int x0 = img.width(), y0 = img.height(), x1 = -1, y1 = -1;
    for (int y = 0; y < img.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(img.constScanLine(y));
        for (int x = 0; x < img.width(); ++x)
            if (differs(line[x])) {
                x0 = std::min(x0, x);
                x1 = std::max(x1, x);
                y0 = std::min(y0, y);
                y1 = std::max(y1, y);
            }
    }
    return x1 < 0 ? QRect() : QRect(QPoint(x0, y0), QPoint(x1, y1));
}

QString slug(const QString &s)
{
    static const QRegularExpression nonAlnum(QStringLiteral("[^a-z0-9]+"));
    QString out = s.toLower();
    out.replace(nonAlnum, QStringLiteral("-"));
    while (out.startsWith(u'-'))
        out.remove(0, 1);
    while (out.endsWith(u'-'))
        out.chop(1);
    return out;
}

struct Thumb {
    QString title;
    QImage image; // null: nothing drawn
};

} // namespace

int geometryThumbs(const QString &outDir, int cell)
{
    QString e;
    auto renderer = render::OffscreenRenderer::create(render::OffscreenRenderer::Backend::Auto, &e);
    if (!renderer) {
        err() << "doc-thumbs: no renderer: " << e << "\n";
        return 1;
    }
    render::pluginHost(); // loads the modules
    auto store = std::make_shared<native::MemoryAssetStore>();
    store->addFolder(QStringLiteral("/doc"));
    native::Interpreter in;
    in.setAssetStore(store);
    native::ClientContext client;
    auto run = [&](const QString &c) { return in.run(c, client).payload; };

    QMap<QString, QList<Thumb>> byFolder; // folder → thumbnails
    for (const auto &mod : pluginhost::PluginHost::instance().modules()) {
        if (!mod->refusal.isEmpty())
            continue;
        for (const pluginhost::ClassRecord *c : mod->classes) {
            if (!c->refusal.isEmpty() || c->kind != OBC_KIND_GEOMETRY || (c->flags & OBC_CLASS_HIDDEN))
                continue;
            const QString scene = run(QStringLiteral("SCENE NEW \"\" \"\"")).section(u'*', 1);
            run(QStringLiteral("%1*RENDERENGINE_VERSION SET V3").arg(scene));
            const QString box = run(QStringLiteral("%1*TREE CREATE TOP").arg(scene));
            run(QStringLiteral("%1*GEOM SET BUILT_IN*GEOM*%2").arg(box, c->name));
            run(QStringLiteral("%1*MATERIAL CREATE").arg(box));
            run(QStringLiteral("%1*MATERIAL*COLOR SET 0.45 0.68 0.95").arg(box));
            if (isSolid(c->name))
                run(QStringLiteral("%1*TRANSFORMATION*ROTATION SET 20 -30 0").arg(box));
            Thumb t;
            t.title = c->displayName.isEmpty() ? c->name : c->displayName;
            if (t.title.size() > 3 && t.title == t.title.toUpper()) // POLYGON → Polygon, as the reference
                t.title = t.title.left(1) + t.title.mid(1).toLower();
            native::Scene *s = in.runtime().scene(scene.mid(1).toLongLong());
            auto doc = s ? codec::SceneDocument::fromRoot(in.runtime().assembleRoot(*s), s->references, &e) : std::nullopt;
            if (doc) {
                render::AssetLibrary library;
                render::EvalOptions eo;
                eo.animate = false;
                const render::EvaluatedScene ev = render::SceneEvaluator::evaluate(*doc, &library, eo);
                render::RenderOptions ro;
                ro.size = QSize(1920, 1080);
                const render::RenderResult r = renderer->render(ev, ro);
                if (r.ok) {
                    const QImage img = r.image.convertToFormat(QImage::Format_ARGB32);
                    const QRect drawn = drawnRect(img);
                    if (!drawn.isNull()) {
                        // A square-ish crop around the shape, so that thin shapes are not blown up.
                        const int side = std::max({drawn.width(), drawn.height(), 24}) + 12;
                        QRect sq(0, 0, side, side);
                        sq.moveCenter(drawn.center());
                        t.image = QImage(side, side, QImage::Format_ARGB32);
                        t.image.fill(img.pixel(0, 0));
                        QPainter cp(&t.image);
                        cp.drawImage(QPoint(0, 0), img, sq);
                    }
                } else {
                    err() << "doc-thumbs: " << c->name << ": " << r.error << "\n";
                }
            }
            if (t.image.isNull())
                err() << "doc-thumbs: " << c->name << " drew nothing with its defaults\n";
            run(QStringLiteral("SCENE CLOSE %1").arg(scene));
            byFolder[c->folder].append(t);
        }
    }

    QDir().mkpath(outDir);
    const int label = 18, columns = 6, pad = 6;
    for (auto it = byFolder.begin(); it != byFolder.end(); ++it) {
        QList<Thumb> &list = it.value();
        // Categories whose plugins need data or a feed to draw anything (charts, tickers) get
        // no picture.
        const auto drawn = std::count_if(list.cbegin(), list.cend(), [](const Thumb &t) { return !t.image.isNull(); });
        if (drawn * 2 < list.size()) {
            err() << "doc-thumbs: no picture for " << it.key() << " (" << drawn << " of " << list.size() << " drew something)\n";
            continue;
        }
        std::sort(list.begin(), list.end(), [](const Thumb &a, const Thumb &b) {
            return QString::compare(a.title, b.title, Qt::CaseInsensitive) < 0;
        });
        const int n = int(list.size());
        const int cols = std::min(columns, n), rows = (n + columns - 1) / columns;
        QImage sheet(cols * (cell + pad) + pad, rows * (cell + label + pad) + pad, QImage::Format_ARGB32);
        sheet.fill(QColor(0x22, 0x26, 0x2b));
        QPainter p(&sheet);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.setRenderHint(QPainter::Antialiasing);
        QFont f = p.font();
        f.setPixelSize(12);
        p.setFont(f);
        for (int i = 0; i < n; ++i) {
            const QRect r(pad + (i % columns) * (cell + pad), pad + (i / columns) * (cell + label + pad), cell, cell + label);
            p.fillRect(r, QColor(0x30, 0x35, 0x3b));
            const QRect area = r.adjusted(4, 4, -4, -label);
            p.fillRect(area, Qt::black);
            if (!list[i].image.isNull()) {
                const QSize s = list[i].image.size().scaled(area.size(), Qt::KeepAspectRatio);
                p.drawImage(QRect(QPoint(area.center().x() - s.width() / 2, area.center().y() - s.height() / 2), s), list[i].image);
            } else {
                p.setPen(QColor(0x90, 0x98, 0xa0));
                p.drawText(area, Qt::AlignCenter, QStringLiteral("(nothing with\nthe defaults)"));
            }
            p.setPen(Qt::white);
            p.drawText(QRect(r.left(), r.bottom() - label, r.width(), label), Qt::AlignCenter,
                       p.fontMetrics().elidedText(list[i].title, Qt::ElideRight, r.width() - 4));
        }
        p.end();
        const QString file = QDir(outDir).filePath(QStringLiteral("plugins-geometry-%1.png").arg(slug(it.key())));
        if (!sheet.save(file)) {
            err() << "doc-thumbs: cannot write " << file << "\n";
            return 1;
        }
        QTextStream(stdout) << file << "\n";
    }
    return 0;
}

} // namespace obc::doc
