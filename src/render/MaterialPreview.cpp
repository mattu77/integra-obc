#include "MaterialPreview.h"

#include "Environment.h"
#include "Renderer.h"
#include "Shading.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QMutex>
#include <QOffscreenSurface>
#include <rhi/qrhi.h>
#include <QThread>

#include <atomic>
#include <cmath>
#include <future>

namespace obc::render {

namespace preview {

Vec3d towardsLight()
{
    const double el = radians(LightElevationDeg), az = radians(LightAzimuthDeg);
    return {std::cos(el) * std::sin(az), std::sin(el), std::cos(el) * std::cos(az)};
}

double verticalFov(int w, int h)
{
    const double t = std::tan(radians(VerticalFovDeg) / 2);
    if (w >= h || w <= 0)
        return VerticalFovDeg;
    return 2 * std::atan(t * double(h) / w) * 180 / Pi;
}

std::shared_ptr<const Mesh> sphere()
{
    static const std::shared_ptr<const Mesh> mesh = [] {
        // 128 × 64 quads: round at 256 (the chord error stays below 0.03 px).
        constexpr int Seg = 128, Rings = 64;
        auto m = std::make_shared<Mesh>();
        for (int j = 0; j < Rings; ++j) {
            MeshPrimitive p;
            p.type = MeshPrimitive::TriangleStrip;
            p.first = int(m->vertices.size());
            for (int i = 0; i <= Seg; ++i) {
                for (int k = 0; k < 2; ++k) {
                    // From the north pole down; u = 0.5 + atan2(x, z)/2π (PMT§1.2).
                    const double lat = Pi / 2 - Pi * (j + k) / Rings;
                    const double lon = 2 * Pi * (double(i) / Seg - 0.5);
                    const double x = std::cos(lat) * std::sin(lon), y = std::sin(lat), z = std::cos(lat) * std::cos(lon);
                    MeshVertex v;
                    v.px = v.nx = float(x);
                    v.py = v.ny = float(y);
                    v.pz = v.nz = float(z);
                    v.u = float(double(i) / Seg);
                    v.v = float(0.5 + lat / Pi); // texel t = 1 − v: the image's top row at the pole
                    m->vertices.append(v);
                    // +U (east); N × T = B is +V (north), as for custom geometry (AD§3.1).
                    m->tangents.append({float(std::cos(lon)), 0.0f, float(-std::sin(lon))});
                }
            }
            p.count = int(m->vertices.size()) - p.first;
            m->primitives.append(p);
        }
        return m;
    }();
    return mesh;
}

DrawItem item(const MaterialInfo &material, const std::optional<TextureInfo> &texture, const V4Maps &maps)
{
    DrawItem it;
    it.path = QStringLiteral("preview");
    it.world = Mat4d::identity();
    it.mesh = sphere();
    it.material = material;
    it.texture = texture;
    it.v4Maps = maps;
    it.v4Maps.slot[V4Maps::Emissive].reset(); // PMT§2, PMT-Q1: not visible in the preview [V]
    it.alpha = std::clamp(material.base[3], 0.0, 1.0);
    it.castsShadow = false;
    it.transparent = it.alpha < 1.0 - 1e-6 || (texture && texture->hasAlpha) || material.alphaFresnelPower > 0;
    return it;
}

EvaluatedScene scene(const DrawItem &item, QSize size)
{
    EvaluatedScene s;
    s.engine = RenderEngine::V4;
    s.camera.position = {0, 0, CameraDistance};
    s.camera.fovy = verticalFov(size.width(), size.height());
    s.camera.aspect = double(size.width()) / std::max(1, size.height());
    s.camera.nearPlane = 0.5;
    s.camera.farPlane = 10;
    V4LightInfo l;
    l.type = V4LightInfo::Directional;
    const Vec3d t = towardsLight();
    l.direction = {-t.x, -t.y, -t.z};
    l.color = {1, 1, 1, 1};
    s.v4Lights.append(l);
    s.v4 = V4Settings{};
    s.environment = defaultEnvironment(true);
    s.items.append(item);
    s.opaqueCount = item.transparent ? 0 : 1;
    return s;
}

QRgb backgroundPixel(int x, int y, int w, bool checker)
{
    const QRgb bg = qRgb(Background[0], Background[1], Background[2]);
    if (!checker)
        return bg;
    const int cell = std::max(1, w / 8);
    return ((x / cell) + (y / cell)) % 2 == 0 ? qRgb(0, 0, 0) : bg;
}

int encode8(double linear)
{
    const double q = std::round(std::clamp(linear, 0.0, 1.0) * 255) / 255;
    return int(std::lround(255 * v4Encode(q)));
}

QImage compose(const QImage &in, bool checker)
{
    const QImage src = in.convertToFormat(QImage::Format_RGBA8888);
    QImage out(src.size(), QImage::Format_RGB32);
    static const auto decode = [] {
        std::array<double, 256> t{};
        for (int i = 0; i < 256; ++i)
            t[size_t(i)] = v4Decode(i / 255.0);
        return t;
    }();
    for (int y = 0; y < src.height(); ++y) {
        const uchar *s = src.constScanLine(y);
        QRgb *d = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = 0; x < src.width(); ++x) {
            const double a = s[4 * x + 3] / 255.0;
            const QRgb b = backgroundPixel(x, y, src.width(), checker);
            const int bc[3] = {qRed(b), qGreen(b), qBlue(b)};
            int c[3];
            for (int k = 0; k < 3; ++k)
                c[k] = encode8(decode[s[4 * x + k]] + (1 - a) * decode[size_t(bc[k])]);
            d[x] = qRgb(c[0], c[1], c[2]);
        }
    }
    return out;
}

} // namespace preview

namespace {

std::atomic<bool> g_enabled{false};
std::atomic<int> g_rendered{0};

// The worker thread and its renderer (made and used on that thread only).
struct Worker {
    QThread thread;
    QObject *context = nullptr;   // lives in `thread`
    std::unique_ptr<OffscreenRenderer> renderer;
    QString error, backend;
    bool tried = false;
};

QMutex g_mutex;
Worker *g_worker = nullptr;

// OpenGL fallback surfaces for the worker's QRhi, made on the GUI thread
// (QOffscreenSurface is a QWindow on some platforms): the core profile the
// renderer asks for first, then the default format.
std::unique_ptr<QOffscreenSurface> g_coreSurface, g_defaultSurface;

void makeSurfaces()
{
    if (g_coreSurface || QThread::currentThread() != QCoreApplication::instance()->thread())
        return;
    QSurfaceFormat core = QSurfaceFormat::defaultFormat();
    core.setVersion(4, 1);
    core.setProfile(QSurfaceFormat::CoreProfile);
    g_coreSurface.reset(QRhiGles2InitParams::newFallbackSurface(core));
    g_defaultSurface.reset(QRhiGles2InitParams::newFallbackSurface(QSurfaceFormat::defaultFormat()));
    qAddPostRoutine([] {
        g_coreSurface.reset();
        g_defaultSurface.reset();
    });
}

QOffscreenSurface *surfaceFor(const QSurfaceFormat &format)
{
    return format.profile() == QSurfaceFormat::CoreProfile ? g_coreSurface.get() : g_defaultSurface.get();
}

void shutdown()
{
    Worker *w = nullptr;
    {
        QMutexLocker lock(&g_mutex);
        std::swap(w, g_worker);
    }
    if (!w)
        return;
    if (w->context) {
        QMetaObject::invokeMethod(
            w->context, [w] { w->renderer.reset(); }, Qt::BlockingQueuedConnection);
        w->context->deleteLater();
    }
    w->thread.quit();
    w->thread.wait();
    delete w;
}

Worker *worker()
{
    QMutexLocker lock(&g_mutex);
    if (!g_worker && QCoreApplication::instance()) {
        g_worker = new Worker;
        g_worker->thread.setObjectName(QStringLiteral("obc-material-preview"));
        g_worker->context = new QObject;
        g_worker->context->moveToThread(&g_worker->thread);
        g_worker->thread.start(QThread::LowPriority);
        qAddPostRoutine(shutdown);
    }
    return g_worker;
}

} // namespace

void MaterialPreviewRenderer::setEnabled(bool on)
{
    if (on && qEnvironmentVariableIsSet("OBC_THUMBNAIL_GPU") && qEnvironmentVariableIntValue("OBC_THUMBNAIL_GPU") == 0)
        on = false;
    g_enabled = on && qobject_cast<QGuiApplication *>(QCoreApplication::instance());
    if (g_enabled)
        makeSurfaces();
}

bool MaterialPreviewRenderer::enabled() { return g_enabled; }

int MaterialPreviewRenderer::rendered() { return g_rendered; }

QString MaterialPreviewRenderer::backendName()
{
    QMutexLocker lock(&g_mutex);
    return g_worker ? g_worker->backend : QString();
}

std::optional<QImage> MaterialPreviewRenderer::render(const DrawItem &item, QSize size, QString *error)
{
    if (!g_enabled || size.isEmpty())
        return std::nullopt;
    Worker *w = worker();
    if (!w || QThread::currentThread() == &w->thread)
        return std::nullopt;
    auto promise = std::make_shared<std::promise<std::optional<QImage>>>();
    std::future<std::optional<QImage>> result = promise->get_future();
    const bool checker = item.transparent;
    QMetaObject::invokeMethod(
        w->context,
        [w, item, size, checker, promise] {
            if (!w->tried) {
                w->tried = true;
                w->renderer = OffscreenRenderer::create(OffscreenRenderer::Backend::Auto, &w->error, surfaceFor);
                if (w->renderer) {
                    QMutexLocker lock(&g_mutex);
                    w->backend = w->renderer->backendName();
                }
            }
            if (!w->renderer)
                return promise->set_value(std::nullopt);
            RenderOptions o;
            o.size = size;
            RenderResult r = w->renderer->render(preview::scene(item, size), o);
            if (!r.ok || r.image.isNull()) {
                w->error = r.error;
                qWarning("material preview: %s", qPrintable(r.error));
                return promise->set_value(std::nullopt);
            }
            ++g_rendered;
            promise->set_value(preview::compose(r.image, checker));
        },
        Qt::QueuedConnection);
    if (result.wait_for(std::chrono::seconds(10)) != std::future_status::ready) {
        if (error)
            *error = QStringLiteral("the preview worker did not answer");
        return std::nullopt;
    }
    std::optional<QImage> img = result.get();
    if (!img && error)
        *error = w->error;
    return img;
}

} // namespace obc::render
