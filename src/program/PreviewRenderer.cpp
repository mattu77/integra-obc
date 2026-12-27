#include "PreviewRenderer.h"

#include "native/SceneMirror.h"
#include "render/LiveScene.h"
#include "render/Renderer.h"
#include "render/SceneEvaluator.h"

#include <QBuffer>
#include <QFile>
#include <QLoggingCategory>
#include <QPointer>
#include <QtEndian>

#include <cstring>

namespace obc::program {

Q_LOGGING_CATEGORY(lcPreview, "obc.preview")

namespace {

void putI32(QByteArray &out, qint32 v)
{
    const qint32 le = qToLittleEndian(v);
    out.append(reinterpret_cast<const char *>(&le), 4);
}

void putTag(QByteArray &out, const char *tag)
{
    char t[6] = {0, 0, 0, 0, 0, 0};
    std::memcpy(t, tag, std::min<size_t>(6, std::strlen(tag)));
    out.append(t, 6);
}

} // namespace

struct PreviewRenderer::Private {
    std::unique_ptr<render::OffscreenRenderer> renderer;
    QString rendererError;
    struct Cached {
        quint64 revision = 0, content = 0;
        std::shared_ptr<native::SceneMirror> mirror;
        quint64 used = 0;
    };
    QHash<qint64, Cached> mirrors; // per scene handle (a few)
    quint64 useCounter = 0;
};

PreviewRenderer::PreviewRenderer(GlSurfaceFactory glSurface, bool openGL)
    : m_glSurface(std::move(glSurface)), m_openGL(openGL), d(std::make_unique<Private>())
{
    m_thread = std::thread([this] { run(); });
}

PreviewRenderer::~PreviewRenderer()
{
    stop();
}

void PreviewRenderer::stop()
{
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_stop && !m_thread.joinable())
            return;
        m_stop = true;
    }
    m_cond.notify_all();
    if (m_thread.joinable())
        m_thread.join();
}

bool PreviewRenderer::submit(PreviewRequest request)
{
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_stop || int(m_queue.size()) >= MaxQueued)
            return false;
        m_queue.push_back(std::move(request));
        ++m_pending;
    }
    m_cond.notify_one();
    return true;
}

void PreviewRenderer::run()
{
    for (;;) {
        PreviewRequest r;
        {
            std::unique_lock<std::mutex> lock(m_mutex);
            m_cond.wait(lock, [this] { return m_stop || !m_queue.empty(); });
            if (m_stop) {
                // Unanswered requests: their clients get an error.
                for (PreviewRequest &q : m_queue)
                    if (q.done && q.context)
                        QMetaObject::invokeMethod(q.context, [done = q.done] { done({}, QStringLiteral("shutting down")); }, Qt::QueuedConnection);
                m_queue.clear();
                break;
            }
            r = std::move(m_queue.front());
            m_queue.pop_front();
        }
        QString error;
        QImage img = render(r, &error);
        ++m_rendered;
        --m_pending;
        if (r.done && !r.context) {
            r.done(img, error); // the requester waits for it (a scene save's icons)
        } else if (r.done) {
            QPointer<QObject> ctx = r.context;
            QMetaObject::invokeMethod(r.context, [ctx, done = r.done, img, error] {
                if (ctx)
                    done(img, error);
            }, Qt::QueuedConnection);
        }
    }
    // The GPU objects die on their thread.
    d->mirrors.clear();
    d->renderer.reset();
}

QImage PreviewRenderer::render(const PreviewRequest &r, QString *error)
{
    if (!d->renderer && d->rendererError.isEmpty()) {
        render::OffscreenRenderer::GlSurfaceFactory gl;
        if (m_glSurface)
            gl = m_glSurface;
        const auto backend = !qEnvironmentVariableIsEmpty("OBC_RHI") ? render::OffscreenRenderer::Backend::Auto
                           : m_openGL                              ? render::OffscreenRenderer::Backend::OpenGL
                                                                   : render::OffscreenRenderer::Backend::Vulkan;
        d->renderer = render::OffscreenRenderer::create(backend, &d->rendererError, gl);
        if (!d->renderer && backend != render::OffscreenRenderer::Backend::Auto)
            d->renderer = render::OffscreenRenderer::create(render::OffscreenRenderer::Backend::Auto, &d->rendererError, gl);
        if (d->renderer)
            qCInfo(lcPreview).noquote() << "preview renderer:" << d->renderer->backendName() << d->renderer->deviceName();
        else
            qCWarning(lcPreview).noquote() << "no preview renderer:" << d->rendererError;
    }
    if (!d->renderer) {
        *error = QStringLiteral("no preview renderer: ") + d->rendererError;
        return {};
    }
    const QSize size = r.renderSize.isEmpty() ? QSize(1920, 1080) : r.renderSize;
    QList<QImage> images;
    for (const PreviewLayer &l : r.layers) {
        if (!l.source) {
            images << QImage();
            continue;
        }
        Private::Cached &c = d->mirrors[l.source->scene];
        if (!c.mirror || c.revision != l.source->revision || c.content != l.contentRevision) {
            c.mirror = std::make_shared<native::SceneMirror>(l.source);
            c.revision = l.source->revision;
            c.content = l.contentRevision;
        }
        c.used = ++d->useCounter;
        if (!c.mirror->isValid()) {
            *error = QStringLiteral("cannot build the preview copy: ") + c.mirror->error();
            d->mirrors.remove(l.source->scene);
            return {};
        }
        render::LiveScene &live = c.mirror->live();
        live.applyAnimation(l.times);
        live.settle();
        if (r.iconParticleSteps > 0)
            live.iconParticles(quint32(r.iconParticleSteps));
        render::EvalOptions eo;
        eo.v4 = c.mirror->v4Settings();
        eo.waitForEnvironment = true; // offscreen: complete image-based lighting
        eo.camera = l.camera;
        eo.directorTimes = &l.times;
        eo.outputSize = r.renderSize; // Window Mask pixels (PWM§3)
        const render::EvaluatedScene evaluated = render::SceneEvaluator::evaluate(live, eo);
        render::RenderOptions ro;
        ro.size = size;
        ro.samples = r.samples;
        ro.classicSamples = 8;
        render::RenderResult res = d->renderer->render(evaluated, ro);
        // A still frame that reads its history (SSR) settles after a few more frames.
        for (int i = 0; res.ok && i < d->renderer->sceneRenderer().settleFrames(); ++i)
            res = d->renderer->render(evaluated, ro);
        if (!res.ok) {
            *error = res.error.isEmpty() ? QStringLiteral("preview render failed") : res.error;
            return {};
        }
        images << res.image.convertToFormat(QImage::Format_RGBA8888);
    }
    // Keep a few mirrors (the most recently used).
    while (d->mirrors.size() > 6) {
        auto oldest = d->mirrors.begin();
        for (auto it = d->mirrors.begin(); it != d->mirrors.end(); ++it)
            if (it->used < oldest->used)
                oldest = it;
        d->mirrors.erase(oldest);
    }
    QImage out;
    int shown = 0;
    for (const QImage &i : std::as_const(images))
        shown += i.isNull() ? 0 : 1;
    if (shown == 1 && images.size() == 1)
        out = images.first(); // one scene: OffscreenRenderer's image as it is
    else
        out = composeOver(images, size);
    if (!r.outputSize.isEmpty() && r.outputSize != out.size())
        out = boxScale(out, r.outputSize);
    return out;
}

QImage PreviewRenderer::composeOver(const QList<QImage> &layers, QSize size)
{
    // Premultiplied RGBA8: dst = src + dst·(1 − αsrc), back to front, on black transparent.
    QImage out(size, QImage::Format_RGBA8888);
    out.fill(0);
    for (const QImage &l0 : layers) {
        if (l0.isNull())
            continue;
        const QImage l = l0.size() == size ? l0.convertToFormat(QImage::Format_RGBA8888) : boxScale(l0, size);
        for (int y = 0; y < size.height(); ++y) {
            const uchar *s = l.constScanLine(y);
            uchar *dst = out.scanLine(y);
            for (int x = 0; x < size.width() * 4; x += 4) {
                const int a = s[x + 3];
                for (int k = 0; k < 4; ++k)
                    dst[x + k] = uchar(std::min(255, s[x + k] + (dst[x + k] * (255 - a) + 127) / 255));
            }
        }
    }
    return out;
}

QImage PreviewRenderer::boxScale(const QImage &in0, QSize size)
{
    if (in0.isNull() || size.isEmpty())
        return {};
    const QImage in = in0.convertToFormat(QImage::Format_RGBA8888);
    if (in.size() == size)
        return in;
    // Exact area average: each output pixel covers [x·sx, (x+1)·sx) of the input.
    const int W = in.width(), H = in.height(), w = size.width(), h = size.height();
    const double sx = double(W) / w, sy = double(H) / h;
    QImage out(size, QImage::Format_RGBA8888);
    std::vector<double> acc(size_t(w) * 4);
    for (int y = 0; y < h; ++y) {
        std::fill(acc.begin(), acc.end(), 0.0);
        const double y0 = y * sy, y1 = (y + 1) * sy;
        double wsum = 0;
        for (int yy = int(y0); yy < std::min(H, int(std::ceil(y1))); ++yy) {
            const double wy = std::min(y1, double(yy + 1)) - std::max(y0, double(yy));
            if (wy <= 0)
                continue;
            wsum += wy;
            const uchar *row = in.constScanLine(yy);
            for (int x = 0; x < w; ++x) {
                const double x0 = x * sx, x1 = (x + 1) * sx;
                for (int xx = int(x0); xx < std::min(W, int(std::ceil(x1))); ++xx) {
                    const double wx = std::min(x1, double(xx + 1)) - std::max(x0, double(xx));
                    if (wx <= 0)
                        continue;
                    for (int k = 0; k < 4; ++k)
                        acc[size_t(x) * 4 + k] += wx * wy * row[xx * 4 + k];
                }
            }
        }
        uchar *dst = out.scanLine(y);
        const double area = wsum * sx;
        for (int x = 0; x < w * 4; ++x)
            dst[x] = uchar(std::clamp(int(acc[size_t(x)] / area + 0.5), 0, 255));
    }
    return out;
}

QByteArray PreviewRenderer::answerBlock(const QImage &image0)
{
    const QImage image = image0.convertToFormat(QImage::Format_RGBA8888);
    const int w = image.width(), h = image.height();
    const qint32 pixels = qint32(w) * h * 4;
    QByteArray out;
    out.reserve(4 + 6 + 4 + 6 + 4 * 5 + pixels);
    putI32(out, 1);
    putTag(out, "RAW");
    putI32(out, pixels + 22);
    putTag(out, "RGBA");
    putI32(out, 8);
    putI32(out, w);
    putI32(out, h);
    putI32(out, pixels);
    for (int y = h - 1; y >= 0; --y) // rows bottom-up (O5§4.3)
        out.append(reinterpret_cast<const char *>(image.constScanLine(y)), w * 4);
    return out;
}

QByteArray PreviewRenderer::answerBlockPng(const QImage &image)
{
    QByteArray png;
    QBuffer b(&png);
    b.open(QIODevice::WriteOnly);
    image.convertToFormat(QImage::Format_RGBA8888).save(&b, "PNG");
    QByteArray out;
    putI32(out, 1);
    putTag(out, "PNG");
    putI32(out, qint32(png.size()) + 22);
    putTag(out, "RGBA");
    putI32(out, 8);
    putI32(out, image.width());
    putI32(out, image.height());
    putI32(out, qint32(png.size()));
    out += png;
    return out;
}

QByteArray PreviewRenderer::errorBlock(const QString &text)
{
    QByteArray out;
    putI32(out, 0);
    out += text.toUtf8();
    out += '\0';
    return out;
}

bool PreviewRenderer::writeTga(const QImage &image0, const QString &path)
{
    const QImage image = image0.convertToFormat(QImage::Format_RGBA8888);
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    uchar header[18] = {};
    header[2] = 2; // uncompressed true colour
    header[12] = uchar(image.width() & 255);
    header[13] = uchar(image.width() >> 8);
    header[14] = uchar(image.height() & 255);
    header[15] = uchar(image.height() >> 8);
    header[16] = 32;
    header[17] = 8; // 8 alpha bits, bottom-left origin
    f.write(reinterpret_cast<const char *>(header), 18);
    QByteArray row(image.width() * 4, 0);
    for (int y = image.height() - 1; y >= 0; --y) {
        const uchar *s = image.constScanLine(y);
        for (int x = 0; x < image.width(); ++x) {
            row[x * 4 + 0] = char(s[x * 4 + 2]);
            row[x * 4 + 1] = char(s[x * 4 + 1]);
            row[x * 4 + 2] = char(s[x * 4 + 0]);
            row[x * 4 + 3] = char(s[x * 4 + 3]);
        }
        f.write(row);
    }
    return f.error() == QFileDevice::NoError;
}

} // namespace obc::program
