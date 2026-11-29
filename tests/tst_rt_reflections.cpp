// Ray-traced reflections, an OBC extension (specs/render/v4/rt-reflections.md,
// cited RTR§n; render/RtDevice.h, render/RtReflections.h): hand-built V4
// scenes rendered with the screen-space trace and with ray queries.
//  - what is off screen or behind the camera appears in a mirror with
//    `raytraced` and not with `ssr`;
//  - an on-screen reflection agrees with the SSR one (mean ≤ 6/255 in the
//    reflection's region, VIGNETTE 0);
//  - rough reflections, a ray that misses (the environment stays), a
//    shadowed hit, the Invisible catcher's coverage, an orthographic camera,
//    half resolution, a textured hit, culled back faces, alpha;
//  - the selection (setting / OBC_REFLECTIONS), the capability, the fallback
//    where ray tracing is not available (OpenGL, a software Vulkan device);
//  - resize, scene switches, an animated mesh, eviction, repeated renderers.
// The ray-traced cases are skipped on a device without ray tracing; the
// fallback cases run everywhere. OBC_TEST_DUMP=<dir> writes the frames.
#include "render/Environment.h"
#include "render/PostPass.h"
#include "render/Renderer.h"
#include "render/RtDevice.h"
#include "render/RtReflections.h"

#include <QDir>
#include <QGuiApplication>
#include <QRegularExpression>
#include <QTest>
#include <rhi/qrhi.h>

#if QT_CONFIG(vulkan)
#include <QVulkanFunctions>
#include <QVulkanInstance>
#endif

#include <cmath>

using namespace obc::render;

namespace {

MeshVertex vertex(double x, double y, double z, double nx, double ny, double nz, double u, double v)
{
    MeshVertex m;
    m.px = float(x);
    m.py = float(y);
    m.pz = float(z);
    m.nx = float(nx);
    m.ny = float(ny);
    m.nz = float(nz);
    m.u = float(u);
    m.v = float(v);
    return m;
}

// A w × h rectangle in the xy plane, facing +z (counter-clockwise from there).
std::shared_ptr<const Mesh> quad(double w, double h)
{
    auto m = std::make_shared<Mesh>();
    m->beginPrimitive(MeshPrimitive::Triangles);
    const MeshVertex a = vertex(-w / 2, -h / 2, 0, 0, 0, 1, 0, 0), b = vertex(w / 2, -h / 2, 0, 0, 0, 1, 1, 0);
    const MeshVertex c = vertex(w / 2, h / 2, 0, 0, 0, 1, 1, 1), d = vertex(-w / 2, h / 2, 0, 0, 0, 1, 0, 1);
    for (const MeshVertex &v : {a, b, c, a, c, d})
        m->add(v);
    m->endPrimitive();
    return m;
}

// A box of the given size about the origin, outward faces.
std::shared_ptr<const Mesh> box(double sx, double sy, double sz)
{
    auto m = std::make_shared<Mesh>();
    const double h[3] = {sx / 2, sy / 2, sz / 2};
    m->beginPrimitive(MeshPrimitive::Triangles);
    for (int axis = 0; axis < 3; ++axis)
        for (int sign = -1; sign <= 1; sign += 2) {
            const int u = (axis + 1) % 3, v = (axis + 2) % 3;
            double n[3] = {0, 0, 0};
            n[axis] = sign;
            auto corner = [&](int su, int sv) {
                double p[3];
                p[axis] = sign * h[axis];
                p[u] = su * h[u];
                p[v] = sv * h[v];
                return vertex(p[0], p[1], p[2], n[0], n[1], n[2], (su + 1) / 2.0, (sv + 1) / 2.0);
            };
            // Counter-clockwise seen from outside: u × v = the axis for sign +.
            if (sign > 0) {
                for (const auto &c : {corner(-1, -1), corner(1, -1), corner(1, 1), corner(-1, -1), corner(1, 1), corner(-1, 1)})
                    m->add(c);
            } else {
                for (const auto &c : {corner(-1, -1), corner(1, 1), corner(1, -1), corner(-1, -1), corner(-1, 1), corner(1, 1)})
                    m->add(c);
            }
        }
    m->endPrimitive();
    return m;
}

// A sphere of radius r with `rings` × 2 · `rings` quads.
std::shared_ptr<const Mesh> sphere(double r, int rings)
{
    auto m = std::make_shared<Mesh>();
    const int segs = 2 * rings;
    auto at = [&](int i, int j) {
        const double theta = M_PI * i / rings, phi = 2 * M_PI * j / segs;
        const double x = std::sin(theta) * std::sin(phi), y = std::cos(theta), z = std::sin(theta) * std::cos(phi);
        return vertex(r * x, r * y, r * z, x, y, z, double(j) / segs, 1.0 - double(i) / rings);
    };
    m->beginPrimitive(MeshPrimitive::Triangles);
    for (int i = 0; i < rings; ++i)
        for (int j = 0; j < segs; ++j) {
            const MeshVertex a = at(i, j), b = at(i + 1, j), c = at(i + 1, j + 1), d = at(i, j + 1);
            for (const MeshVertex &v : {a, b, c, a, c, d})
                m->add(v);
        }
    m->endPrimitive();
    return m;
}

DrawItem item(const QString &path, std::shared_ptr<const Mesh> mesh, const Mat4d &world)
{
    DrawItem i;
    i.path = path;
    i.mesh = std::move(mesh);
    i.bounds = i.mesh->bounds();
    i.world = world;
    i.material.kind = MaterialInfo::Pbr;
    i.material.base = {0, 0, 0, 1};
    i.material.roughness = 1;
    return i;
}

// A black mirror (PBR, REFLECTIVE, roughness r).
DrawItem mirror(const QString &path, std::shared_ptr<const Mesh> mesh, const Mat4d &world, double roughness = 0)
{
    DrawItem i = item(path, std::move(mesh), world);
    i.material.reflective = true;
    i.material.roughness = roughness;
    i.castsShadow = false;
    return i;
}

DrawItem emitter(const QString &path, std::shared_ptr<const Mesh> mesh, const Mat4d &world, const Color4 &colour)
{
    DrawItem i = item(path, std::move(mesh), world);
    i.material.emissive = colour;
    return i;
}

EvaluatedScene baseScene()
{
    EvaluatedScene s;
    s.engine = RenderEngine::V4;
    s.v4.ssr = true;
    s.v4.ssrStrength = 1;
    s.v4.ssrVignette = 0;
    s.v4.ssrRoughnessScale = 1;
    s.v4.ssrMaxRoughness = 1;
    s.camera.position = {0, 150, 500};
    s.camera.aspect = 16.0 / 9.0;
    return s;
}

void finish(EvaluatedScene &s)
{
    // Opaque items first, as the evaluator orders them.
    std::stable_sort(s.items.begin(), s.items.end(), [](const DrawItem &a, const DrawItem &b) { return !a.transparent && b.transparent; });
    s.opaqueCount = int(std::count_if(s.items.begin(), s.items.end(), [](const DrawItem &i) { return !i.transparent; }));
}

// The floor mirror with something above the top of the frame (RTR§1's case).
EvaluatedScene aboveScene(bool catcher = false)
{
    EvaluatedScene s = baseScene();
    s.camera.tilt = -30;
    DrawItem floor = mirror(QStringLiteral("floor"), quad(3000, 3000), Mat4d::rotationX(-90));
    if (catcher) {
        floor.material.kind = MaterialInfo::Invisible;
        floor.transparent = true;
        floor.receiverAlpha = 0;
    }
    s.items.append(floor);
    s.items.append(emitter(QStringLiteral("above"), box(240, 240, 240), Mat4d::translation({0, 700, -300}), {1, 0, 0, 1}));
    finish(s);
    return s;
}

// A mirror wall facing the camera, something behind the camera.
EvaluatedScene behindScene()
{
    EvaluatedScene s = baseScene();
    s.camera.position = {0, 0, 500};
    s.items.append(mirror(QStringLiteral("wall"), quad(1600, 900), Mat4d::translation({0, 0, -300})));
    s.items.append(emitter(QStringLiteral("behind"), box(400, 400, 100), Mat4d::translation({0, 0, 1200}), {0, 1, 0, 1}));
    finish(s);
    return s;
}

// The floor mirror with an emissive panel standing on it, on screen.
EvaluatedScene onScreenScene(double roughness = 0)
{
    EvaluatedScene s = baseScene();
    s.camera.tilt = -15;
    s.items.append(mirror(QStringLiteral("floor"), quad(3000, 3000), Mat4d::rotationX(-90), roughness));
    s.items.append(emitter(QStringLiteral("panel"), quad(300, 240), Mat4d::translation({0, 120, -200}), {1, 0.5, 0, 1}));
    finish(s);
    return s;
}

QPoint pixelOf(const EvaluatedScene &s, const Vec3d &world, QSize size, bool *inFrame = nullptr)
{
    bool front = false;
    const Vec3d ndc = s.camera.projectNdc(world, &front);
    const auto p = CameraParams::ndcToPixel(ndc, size.width(), size.height());
    const QPoint px(int(std::floor(p[0])), int(std::floor(p[1])));
    if (inFrame)
        *inFrame = front && QRect(QPoint(0, 0), size).contains(px);
    return px;
}

struct Mean {
    double r = 0, g = 0, b = 0, a = 0;
};
Mean mean(const QImage &img, const QRect &rect)
{
    Mean m;
    int n = 0;
    const QRect r = rect.intersected(img.rect());
    for (int y = r.top(); y <= r.bottom(); ++y)
        for (int x = r.left(); x <= r.right(); ++x) {
            const QColor c = img.pixelColor(x, y);
            m.r += c.red();
            m.g += c.green();
            m.b += c.blue();
            m.a += c.alpha();
            ++n;
        }
    if (n) {
        m.r /= n;
        m.g /= n;
        m.b /= n;
        m.a /= n;
    }
    return m;
}

double meanAbsDiff(const QImage &a, const QImage &b, const QRect &rect)
{
    double sum = 0;
    int n = 0;
    const QRect r = rect.intersected(a.rect());
    for (int y = r.top(); y <= r.bottom(); ++y)
        for (int x = r.left(); x <= r.right(); ++x) {
            const QColor p = a.pixelColor(x, y), q = b.pixelColor(x, y);
            sum += (std::abs(p.red() - q.red()) + std::abs(p.green() - q.green()) + std::abs(p.blue() - q.blue())) / 3.0;
            ++n;
        }
    return n ? sum / n : 0;
}

const QSize kSize(480, 270);
// Frames after which the accumulated reflection of an earlier scene has faded out (MAX_HISTORY 2: × ⅔ per frame).
constexpr int Fade = 40;

} // namespace

class TstRtReflections : public QObject
{
    Q_OBJECT

    std::unique_ptr<OffscreenRenderer> m_renderer;
    bool m_rt = false; // the renderer's device traces rays

    // The frame after `frames` renders of the scene with the engine (the history and the accumulation settle).
    QImage render(const EvaluatedScene &scene, ReflectionsEngine engine, const QString &name = {}, QSize size = kSize, int frames = 8,
                  OffscreenRenderer *renderer = nullptr)
    {
        OffscreenRenderer *r = renderer ? renderer : m_renderer.get();
        setRequestedReflections(engine);
        RenderOptions ro;
        ro.size = size;
        QImage img;
        for (int i = 0; i < frames; ++i) {
            const RenderResult res = r->render(scene, ro);
            if (!res.ok) {
                qWarning("render failed: %s", qPrintable(res.error));
                return {};
            }
            img = res.image;
        }
        if (const QByteArray dir = qgetenv("OBC_TEST_DUMP"); !dir.isEmpty() && !name.isEmpty()) {
            QDir().mkpath(QString::fromLocal8Bit(dir));
            img.save(QString::fromLocal8Bit(dir) + u'/' + name + QStringLiteral("_")
                     + (r->sceneRenderer().reflectionsRayTraced() ? QStringLiteral("raytraced") : QStringLiteral("ssr")) + QStringLiteral(".png"));
        }
        return img;
    }
    bool traced() const { return m_renderer->sceneRenderer().reflectionsRayTraced(); }

private slots:
    void initTestCase()
    {
        // The device is made for ray tracing when it is asked for at creation (RTR§2).
        setRequestedReflections(ReflectionsEngine::RayTraced);
        QString e;
        m_renderer = OffscreenRenderer::create(OffscreenRenderer::Backend::Auto, &e);
        if (!m_renderer)
            return;
        m_rt = rtReflectionsEnabled(m_renderer->rhi());
        qInfo("QRhi backend %s on %s; ray-traced reflections %s", qPrintable(m_renderer->backendName()), qPrintable(m_renderer->deviceName()),
              m_rt ? "available" : "not available");
    }

    // ---- the selection (RTR§1) ----

    void names()
    {
        ReflectionsEngine e = ReflectionsEngine::Ssr;
        QVERIFY(parseReflectionsEngine(QStringLiteral("raytraced"), &e));
        QCOMPARE(e, ReflectionsEngine::RayTraced);
        QVERIFY(parseReflectionsEngine(QStringLiteral(" SSR "), &e));
        QCOMPARE(e, ReflectionsEngine::Ssr);
        QVERIFY(!parseReflectionsEngine(QStringLiteral("optix"), &e));
        QVERIFY(!parseReflectionsEngine(QString(), &e));
        QCOMPARE(reflectionsEngineName(ReflectionsEngine::RayTraced), QStringLiteral("raytraced"));
        QCOMPARE(reflectionsEngineName(ReflectionsEngine::Ssr), QStringLiteral("ssr"));
    }

    void environmentOverride()
    {
        const QByteArray before = qgetenv("OBC_REFLECTIONS");
        const bool wasSet = qEnvironmentVariableIsSet("OBC_REFLECTIONS");
        qunsetenv("OBC_REFLECTIONS");
        setRequestedReflections(ReflectionsEngine::Ssr);
        QCOMPARE(requestedReflections(), ReflectionsEngine::Ssr); // the default
        setRequestedReflections(ReflectionsEngine::RayTraced);
        QCOMPARE(requestedReflections(), ReflectionsEngine::RayTraced);
        qputenv("OBC_REFLECTIONS", "ssr");
        QCOMPARE(requestedReflections(), ReflectionsEngine::Ssr); // the environment wins
        setRequestedReflections(ReflectionsEngine::Ssr);
        qputenv("OBC_REFLECTIONS", "raytraced");
        QCOMPARE(requestedReflections(), ReflectionsEngine::RayTraced);
        if (wasSet)
            qputenv("OBC_REFLECTIONS", before);
        else
            qunsetenv("OBC_REFLECTIONS");
    }

    // The capability token's condition agrees with what the renderer got.
    void capability()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        if (qEnvironmentVariableIsSet("OBC_REFLECTIONS") && requestedReflections() == ReflectionsEngine::Ssr)
            QSKIP("OBC_REFLECTIONS=ssr");
        if (m_renderer->backendName() != QLatin1String("Vulkan")) {
            QVERIFY(!m_rt);
            return;
        }
        QCOMPARE(rtReflectionsSupported(), m_rt);
        QVERIFY(!rtReflectionsEnabled(nullptr));
    }

    // Asked for but not available (OpenGL, a device without ray tracing): the frames are the SSR ones.
    void fallback()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        if (m_rt)
            QSKIP("this device traces rays (the fallback runs under OBC_RHI=gl and on a software device)");
        const EvaluatedScene s = onScreenScene();
        const QImage asked = render(s, ReflectionsEngine::RayTraced, QStringLiteral("fallback"));
        QVERIFY(!asked.isNull());
        QVERIFY(!traced());
        const QImage ssr = render(s, ReflectionsEngine::Ssr);
        QVERIFY(meanAbsDiff(asked, ssr, asked.rect()) < 0.01);
        // And the reflection is there (SSR works as before).
        const QPoint p = pixelOf(s, {0, -120, -200}, kSize);
        QVERIFY(mean(ssr, QRect(p - QPoint(8, 4), QSize(16, 8))).r > 100);
    }

    // A software Vulkan device (llvmpipe) is not used for ray tracing (RTR§2): SSR, silently.
    void softwareDevice()
    {
#if QT_CONFIG(vulkan)
        const QString rhi = qEnvironmentVariable("OBC_RHI").toLower();
        if (rhi == QLatin1String("gl") || rhi == QLatin1String("opengl"))
            QSKIP("OpenGL");
        if (qEnvironmentVariableIsSet("QT_VK_PHYSICAL_DEVICE_INDEX") || qEnvironmentVariableIsSet("OBC_RT_ALLOW_CPU"))
            QSKIP("the device is chosen by the environment");
        int index = -1;
        {
            QVulkanInstance inst;
            if (!inst.create())
                QSKIP("no Vulkan");
            uint32_t n = 0;
            inst.functions()->vkEnumeratePhysicalDevices(inst.vkInstance(), &n, nullptr);
            QList<VkPhysicalDevice> devs(n);
            if (n)
                inst.functions()->vkEnumeratePhysicalDevices(inst.vkInstance(), &n, devs.data());
            for (uint32_t i = 0; i < n && index < 0; ++i) {
                VkPhysicalDeviceProperties props{};
                inst.functions()->vkGetPhysicalDeviceProperties(devs[i], &props);
                if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU)
                    index = int(i);
            }
        }
        if (index < 0)
            QSKIP("no software Vulkan device");
        qputenv("QT_VK_PHYSICAL_DEVICE_INDEX", QByteArray::number(index));
        setRequestedReflections(ReflectionsEngine::RayTraced);
        QString e;
        auto soft = OffscreenRenderer::create(OffscreenRenderer::Backend::Vulkan, &e);
        qunsetenv("QT_VK_PHYSICAL_DEVICE_INDEX");
        if (!soft)
            QSKIP("the software device gives no QRhi");
        QVERIFY(!rtReflectionsEnabled(soft->rhi()));
        const EvaluatedScene s = onScreenScene();
        const QImage img = render(s, ReflectionsEngine::RayTraced, {}, QSize(160, 90), 4, soft.get());
        QVERIFY(!img.isNull());
        QVERIFY(!soft->sceneRenderer().reflectionsRayTraced());
#else
        QSKIP("no Vulkan in this Qt");
#endif
    }

    // ---- what only rays can reflect (RTR§1) ----

    void offScreenAbove()
    {
        if (!m_rt)
            QSKIP("no ray tracing on this device");
        const EvaluatedScene s = aboveScene();
        bool in = true;
        pixelOf(s, {0, 700, -300}, kSize, &in);
        QVERIFY2(!in, "the box must be outside the frame");
        const QPoint p = pixelOf(s, {0, -700, -300}, kSize, &in); // its mirror image
        QVERIFY2(in, "the mirror image must be inside the frame");
        const QRect spot(p - QPoint(6, 4), QSize(12, 8));
        const QImage rt = render(s, ReflectionsEngine::RayTraced, QStringLiteral("above"));
        QVERIFY(traced());
        const Mean a = mean(rt, spot);
        QVERIFY2(a.r > 150 && a.g < 12 && a.b < 12, qPrintable(QStringLiteral("ray traced %1 %2 %3").arg(a.r).arg(a.g).arg(a.b)));
        const QImage ssr = render(s, ReflectionsEngine::Ssr, QStringLiteral("above"), kSize, Fade);
        QVERIFY(!traced());
        const Mean b = mean(ssr, spot);
        QVERIFY2(b.r < 4, qPrintable(QStringLiteral("ssr %1").arg(b.r))); // off screen: nothing to march to
        // Away from the mirror image the floor stays black with both.
        const Mean c = mean(rt, QRect(8, kSize.height() - 12, 16, 8));
        QVERIFY2(c.r < 4 && c.g < 4, qPrintable(QStringLiteral("%1").arg(c.r)));
    }

    void behindCamera()
    {
        if (!m_rt)
            QSKIP("no ray tracing on this device");
        const EvaluatedScene s = behindScene();
        const QRect spot(kSize.width() / 2 - 6, kSize.height() / 2 - 4, 12, 8);
        const Mean a = mean(render(s, ReflectionsEngine::RayTraced, QStringLiteral("behind")), spot);
        QVERIFY(traced());
        QVERIFY2(a.g > 150 && a.r < 12, qPrintable(QStringLiteral("ray traced %1 %2").arg(a.g).arg(a.r)));
        const Mean b = mean(render(s, ReflectionsEngine::Ssr, QStringLiteral("behind"), kSize, Fade), spot);
        QVERIFY2(b.g < 4, qPrintable(QStringLiteral("ssr %1").arg(b.g)));
    }

    // ---- agreement with SSR where SSR sees the reflection (RTR§5) ----

    void onScreenAgrees()
    {
        if (!m_rt)
            QSKIP("no ray tracing on this device");
        const EvaluatedScene s = onScreenScene();
        const QImage ssr = render(s, ReflectionsEngine::Ssr, QStringLiteral("onscreen"));
        const QImage rt = render(s, ReflectionsEngine::RayTraced, QStringLiteral("onscreen"));
        QVERIFY(traced());
        // The reflection's region: the panel mirrored in the floor.
        const QPoint tl = pixelOf(s, {-150, -30, -200}, kSize), br = pixelOf(s, {150, -210, -200}, kSize);
        const QRect region(tl, br);
        const Mean m = mean(rt, region);
        QVERIFY2(m.r > 150 && m.g > 80 && m.b < 12, qPrintable(QStringLiteral("%1 %2 %3").arg(m.r).arg(m.g).arg(m.b)));
        const double diff = meanAbsDiff(rt, ssr, region);
        QVERIFY2(diff <= 6.0, qPrintable(QStringLiteral("mean |ray traced − ssr| = %1 / 255 in the reflection").arg(diff)));
        // And over the whole frame (the panel itself, the floor without a reflection).
        const double all = meanAbsDiff(rt, ssr, rt.rect());
        QVERIFY2(all <= 2.0, qPrintable(QStringLiteral("whole frame %1").arg(all)));
    }

    void rough()
    {
        if (!m_rt)
            QSKIP("no ray tracing on this device");
        const EvaluatedScene sharp = onScreenScene(0), blurred = onScreenScene(0.35);
        const QImage a = render(sharp, ReflectionsEngine::RayTraced), b = render(blurred, ReflectionsEngine::RayTraced, QStringLiteral("rough"), kSize, 24);
        QVERIFY(traced());
        const QImage ssr = render(blurred, ReflectionsEngine::Ssr, QStringLiteral("rough"), kSize, 24);
        // The far edge of the reflection (the panel's top, mirrored): sharp in a mirror, a ramp on a rough floor.
        const QPoint edge = pixelOf(sharp, {0, -240, -200}, kSize);
        auto step = [&](const QImage &img) { return mean(img, QRect(edge.x() - 20, edge.y() - 5, 40, 3)).r - mean(img, QRect(edge.x() - 20, edge.y() + 3, 40, 3)).r; };
        QVERIFY2(step(a) > 150, qPrintable(QStringLiteral("mirror step %1").arg(step(a))));
        QVERIFY2(step(b) < 0.6 * step(a) && step(b) > 5, qPrintable(QStringLiteral("rough step %1 of %2").arg(step(b)).arg(step(a))));
        // The rough reflection agrees with the SSR one where both see it (looser: two noise patterns, the denoise).
        const QRect region(pixelOf(sharp, {-110, -60, -200}, kSize), pixelOf(sharp, {110, -150, -200}, kSize));
        const double diff = meanAbsDiff(b, ssr, region);
        QVERIFY2(diff <= 14.0, qPrintable(QStringLiteral("rough: mean |ray traced − ssr| = %1 / 255").arg(diff)));
        QVERIFY(mean(b, region).r > 60);
    }

    // A ray that hits nothing leaves the environment specular as it is (RTR§5).
    void environmentMiss()
    {
        if (!m_rt)
            QSKIP("no ray tracing on this device");
        EvaluatedScene s = baseScene();
        s.camera.tilt = -30;
        s.environment = defaultEnvironment();
        QVERIFY(s.environment);
        DrawItem floor = mirror(QStringLiteral("floor"), quad(3000, 3000), Mat4d::rotationX(-90));
        floor.material.base = {1, 1, 1, 1};
        floor.material.metallic = 1;
        s.items.append(floor);
        finish(s);
        const QImage rt = render(s, ReflectionsEngine::RayTraced, QStringLiteral("envmiss"), kSize, Fade);
        QVERIFY(traced());
        EvaluatedScene off = s;
        off.v4.ssr = false;
        const QImage none = render(off, ReflectionsEngine::RayTraced);
        QVERIFY(mean(none, none.rect()).g > 20); // the environment is reflected by the lighting
        const double diff = meanAbsDiff(rt, none, rt.rect());
        QVERIFY2(diff < 0.5, qPrintable(QStringLiteral("%1").arg(diff)));
    }

    // ---- hit shading (RTR§5) ----

    // A lit surface behind the camera, reflected in the wall: bright under the light, dark behind a shadow caster.
    void shadowedHit()
    {
        if (!m_rt)
            QSKIP("no ray tracing on this device");
        auto scene = [](bool occluder, bool shadows) {
            EvaluatedScene s = behindScene();
            s.items.removeLast();
            DrawItem panel = item(QStringLiteral("panel"), quad(600, 600), Mat4d::translation({0, 0, 1200}) * Mat4d::rotationY(180));
            panel.material.base = {1, 1, 1, 1};
            s.items.append(panel);
            if (occluder) {
                DrawItem o = item(QStringLiteral("occluder"), quad(900, 900), Mat4d::translation({0, 0, 900}) * Mat4d::rotationY(180));
                o.backside = true;
                s.items.append(o);
            }
            V4LightInfo l;
            l.type = V4LightInfo::Directional;
            l.direction = {0, 0, 1}; // travelling towards +z: onto the panel's face
            l.color = {3, 3, 3, 1};
            l.shadow = shadows;
            s.v4Lights.append(l);
            finish(s);
            return s;
        };
        const QRect spot(kSize.width() / 2 - 6, kSize.height() / 2 - 4, 12, 8);
        const Mean lit = mean(render(scene(false, true), ReflectionsEngine::RayTraced, QStringLiteral("lit")), spot);
        QVERIFY(traced());
        QVERIFY2(lit.r > 120 && std::abs(lit.r - lit.g) < 6, qPrintable(QStringLiteral("lit %1 %2").arg(lit.r).arg(lit.g)));
        const Mean shadowed = mean(render(scene(true, true), ReflectionsEngine::RayTraced, QStringLiteral("shadowed"), kSize, Fade), spot);
        QVERIFY2(shadowed.r < 8, qPrintable(QStringLiteral("shadowed %1").arg(shadowed.r))); // the occluder's own back is unlit
        // Without SHADOW on the light nothing casts, as in the colour pass: the occluder itself is seen (unlit side).
        const Mean ssr = mean(render(scene(false, true), ReflectionsEngine::Ssr, {}, kSize, Fade), spot);
        QVERIFY(ssr.r < 4);
    }

    // The colour texture of a hit: a two-coloured panel above the frame.
    void texturedHit()
    {
        if (!m_rt)
            QSKIP("no ray tracing on this device");
        EvaluatedScene s = aboveScene();
        s.items.removeLast();
        DrawItem panel = item(QStringLiteral("panel"), quad(600, 300), Mat4d::translation({0, 700, -300}) * Mat4d::rotationX(90)); // facing down
        panel.material.lit = false;
        panel.material.base = {1, 1, 1, 1};
        QImage tex(64, 64, QImage::Format_RGBA8888);
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 64; ++x)
                tex.setPixelColor(x, y, x < 32 ? QColor(255, 0, 0) : QColor(0, 0, 255));
        TextureInfo ti;
        ti.image = tex;
        ti.v4 = true;
        ti.linearMapping = false;
        panel.texture = ti;
        s.items.append(panel);
        finish(s);
        const QImage rt = render(s, ReflectionsEngine::RayTraced, QStringLiteral("textured"));
        QVERIFY(traced());
        const Mean left = mean(rt, QRect(pixelOf(s, {-150, -700, -300}, kSize) - QPoint(5, 3), QSize(10, 6)));
        const Mean right = mean(rt, QRect(pixelOf(s, {150, -700, -300}, kSize) - QPoint(5, 3), QSize(10, 6)));
        QVERIFY2(left.r > 150 && left.b < 20, qPrintable(QStringLiteral("left %1 %2").arg(left.r).arg(left.b)));
        QVERIFY2(right.b > 150 && right.r < 20, qPrintable(QStringLiteral("right %1 %2").arg(right.r).arg(right.b)));
    }

    // Culled back faces are not hit; BACKSIDE draws and reflects them (PRX§1.5).
    void backFaces()
    {
        if (!m_rt)
            QSKIP("no ray tracing on this device");
        auto scene = [](double turn, bool backside) {
            EvaluatedScene s = behindScene();
            s.items.removeLast();
            DrawItem panel = emitter(QStringLiteral("panel"), quad(600, 600), Mat4d::translation({0, 0, 1200}) * Mat4d::rotationY(turn), {0, 1, 0, 1});
            panel.backside = backside;
            s.items.append(panel);
            finish(s);
            return s;
        };
        const QRect spot(kSize.width() / 2 - 6, kSize.height() / 2 - 4, 12, 8);
        // Facing the wall (−z): seen. Facing away: culled, unless BACKSIDE.
        QVERIFY(mean(render(scene(180, false), ReflectionsEngine::RayTraced), spot).g > 150);
        QVERIFY(mean(render(scene(0, false), ReflectionsEngine::RayTraced, {}, kSize, Fade), spot).g < 4);
        QVERIFY(mean(render(scene(0, true), ReflectionsEngine::RayTraced), spot).g > 150);
        // A mirrored item (negative scale) shows its other side, as the colour pass culls by screen winding.
        EvaluatedScene m = scene(180, false);
        m.items.last().world = Mat4d::translation({0, 0, 1200}) * Mat4d::rotationY(180) * Mat4d::scaling({-1, 1, 1});
        QVERIFY(mean(render(m, ReflectionsEngine::RayTraced, {}, kSize, Fade), spot).g < 4);
    }

    // A Clipper's planes (PB4F§2) cut the reflected item as they cut the drawn one.
    void clipPlanes()
    {
        if (!m_rt)
            QSKIP("no ray tracing on this device");
        EvaluatedScene s = behindScene();
        s.items.last().clipPlanes.append({1, 0, 0, 0}); // kept: x ≥ 0
        const QImage rt = render(s, ReflectionsEngine::RayTraced, QStringLiteral("clip"), kSize, Fade);
        QVERIFY(traced());
        // The wall mirrors z only: the box's mirror image lies at z = −1800, its x ≥ 0 half on the x ≥ 0 side.
        const QPoint kept = pixelOf(s, {100, 0, -1800}, kSize), cut = pixelOf(s, {-100, 0, -1800}, kSize);
        QVERIFY2(mean(rt, QRect(kept - QPoint(3, 3), QSize(6, 6))).g > 150, "the kept half");
        QVERIFY2(mean(rt, QRect(cut - QPoint(3, 3), QSize(6, 6))).g < 4, "the cut half");
    }

    // A half-transparent surface covers half (stochastic, averaged by the accumulation).
    void alpha()
    {
        if (!m_rt)
            QSKIP("no ray tracing on this device");
        EvaluatedScene s = behindScene();
        s.v4.ssrMaxHistory = 16;
        s.items.last().alpha = 0.5;
        s.items.last().transparent = true;
        finish(s);
        const QRect spot(kSize.width() / 2 - 20, kSize.height() / 2 - 12, 40, 24);
        const Mean full = mean(render(behindScene(), ReflectionsEngine::RayTraced), spot);
        const Mean half = mean(render(s, ReflectionsEngine::RayTraced, QStringLiteral("alpha"), kSize, 48), spot);
        // Encoded values: half the linear radiance is ≈ 0.73 of the encoded one.
        QVERIFY2(half.g > 0.55 * full.g && half.g < 0.9 * full.g, qPrintable(QStringLiteral("half %1 of %2").arg(half.g).arg(full.g)));
        // Faded out altogether: not reflected.
        s.items.last().alpha = 0;
        s.v4.ssrMaxHistory = 2;
        QVERIFY(mean(render(s, ReflectionsEngine::RayTraced, {}, kSize, 3 * Fade), spot).g < 4);
    }

    // ---- the pipeline around the trace ----

    // An Invisible catcher (PIM§6.3): the reflection with its coverage as alpha.
    void invisibleCatcher()
    {
        if (!m_rt)
            QSKIP("no ray tracing on this device");
        const EvaluatedScene s = aboveScene(true);
        QVERIFY(ssrActive(s));
        const QPoint p = pixelOf(s, {0, -700, -300}, kSize);
        const QRect spot(p - QPoint(6, 4), QSize(12, 8));
        const QImage rt = render(s, ReflectionsEngine::RayTraced, QStringLiteral("catcher"));
        QVERIFY(traced());
        const Mean a = mean(rt, spot);
        QVERIFY2(a.r > 150 && a.a > 200, qPrintable(QStringLiteral("%1 alpha %2").arg(a.r).arg(a.a)));
        const Mean outside = mean(rt, QRect(8, kSize.height() - 12, 16, 8));
        QVERIFY2(outside.a < 2 && outside.r < 2, qPrintable(QStringLiteral("outside alpha %1").arg(outside.a)));
        const Mean b = mean(render(s, ReflectionsEngine::Ssr, QStringLiteral("catcher"), kSize, Fade), spot);
        QVERIFY2(b.a < 2, qPrintable(QStringLiteral("ssr alpha %1").arg(b.a)));
        // The catcher itself is never reflected: a second mirror sees through it.
        QVERIFY(!rtReflected(s.items.last().material.kind == MaterialInfo::Invisible ? s.items.last() : s.items.first()));
    }

    void orthographic()
    {
        if (!m_rt)
            QSKIP("no ray tracing on this device");
        EvaluatedScene s = behindScene();
        s.camera.view = CameraParams::Orthogonal;
        const QImage rt = render(s, ReflectionsEngine::RayTraced, QStringLiteral("ortho"));
        QVERIFY(traced());
        // Parallel rays: the 400 × 400 box behind the camera at its true size in the wall.
        const QPoint c = pixelOf(s, {0, 0, -300}, kSize), inside = pixelOf(s, {150, 150, -300}, kSize), outside = pixelOf(s, {260, 0, -300}, kSize);
        QVERIFY(mean(rt, QRect(c - QPoint(3, 3), QSize(6, 6))).g > 150);
        QVERIFY(mean(rt, QRect(inside - QPoint(2, 2), QSize(4, 4))).g > 150);
        QVERIFY(mean(rt, QRect(outside - QPoint(2, 2), QSize(4, 4))).g < 4);
    }

    void halfResolution()
    {
        if (!m_rt)
            QSKIP("no ray tracing on this device");
        EvaluatedScene s = aboveScene();
        s.v4.ssrHalfResolution = true;
        const QPoint p = pixelOf(s, {0, -700, -300}, kSize);
        const QImage rt = render(s, ReflectionsEngine::RayTraced, QStringLiteral("half"));
        QVERIFY(traced());
        const Mean a = mean(rt, QRect(p - QPoint(6, 4), QSize(12, 8)));
        QVERIFY2(a.r > 150 && a.g < 12, qPrintable(QStringLiteral("%1 %2").arg(a.r).arg(a.g)));
        const double diff = meanAbsDiff(rt, render(aboveScene(), ReflectionsEngine::RayTraced), rt.rect());
        QVERIFY2(diff < 3.0, qPrintable(QStringLiteral("half against full %1").arg(diff)));
        // An odd size (the half target rounds up).
        const QImage odd = render(s, ReflectionsEngine::RayTraced, {}, QSize(331, 187));
        QVERIFY(!odd.isNull());
        QVERIFY(traced());
    }

    // REFLECTIVE 0 and GLOBALS*SSR 0 trace nothing.
    void switches()
    {
        if (!m_rt)
            QSKIP("no ray tracing on this device");
        EvaluatedScene s = aboveScene();
        s.items[0].material.reflective = false;
        QVERIFY(!ssrActive(s));
        const QPoint p = pixelOf(s, {0, -700, -300}, kSize);
        QVERIFY(mean(render(s, ReflectionsEngine::RayTraced), QRect(p - QPoint(6, 4), QSize(12, 8))).r < 2);
        s = aboveScene();
        s.v4.ssr = false;
        QVERIFY(mean(render(s, ReflectionsEngine::RayTraced), QRect(p - QPoint(6, 4), QSize(12, 8))).r < 2);
        // STRENGTH scales the reflection.
        s = aboveScene();
        s.v4.ssrStrength = 0;
        QVERIFY(mean(render(s, ReflectionsEngine::RayTraced), QRect(p - QPoint(6, 4), QSize(12, 8))).r < 2);
        // FADE_DISTANCE ends the rays: the box 700 above is out of reach.
        s = aboveScene();
        s.v4.ssrFadeDistance = 300;
        QVERIFY(mean(render(s, ReflectionsEngine::RayTraced, {}, kSize, Fade), QRect(p - QPoint(6, 4), QSize(12, 8))).r < 2);
    }

    // ---- robustness (RTR§7) ----

    void resizeAndSceneSwitch()
    {
        if (!m_rt)
            QSKIP("no ray tracing on this device");
        const EvaluatedScene a = aboveScene(), b = behindScene();
        for (int round = 0; round < 3; ++round) {
            for (const QSize &size : {QSize(320, 180), QSize(640, 360), QSize(200, 300)}) {
                const QImage ia = render(a, ReflectionsEngine::RayTraced, {}, size, 3);
                QVERIFY(traced());
                const QPoint p = pixelOf(a, {0, -700, -300}, size);
                bool in = false;
                pixelOf(a, {0, -700, -300}, size, &in);
                if (in)
                    QVERIFY(ia.pixelColor(p).red() > 150);
                const QImage ib = render(b, ReflectionsEngine::RayTraced, {}, size, 3);
                QVERIFY(ib.pixelColor(size.width() / 2, size.height() / 2).green() > 150);
                // And through SSR in between (the targets change their kind).
                QVERIFY(!render(a, ReflectionsEngine::Ssr, {}, size, 1).isNull());
                QVERIFY(!traced());
            }
        }
    }

    // A mesh that changes every frame (a skinned or animated one): its old structures go at once.
    void animatedMesh()
    {
        if (!m_rt)
            QSKIP("no ray tracing on this device");
        EvaluatedScene s = behindScene();
        int owner = 0;
        s.items.last().owner = &owner;
        int meshes = 0;
        quint64 bytes = 0, first = 0;
        for (int i = 0; i < 60; ++i) {
            s.items.last().mesh = box(400 + i, 400, 100);
            QVERIFY(!render(s, ReflectionsEngine::RayTraced, {}, kSize, 1).isNull());
            QVERIFY(m_renderer->sceneRenderer().rayTracingStats(nullptr, &meshes, &bytes));
            if (i == 30)
                first = bytes;
        }
        QVERIFY(traced());
        QVERIFY2(meshes <= 6, qPrintable(QStringLiteral("%1 mesh structures").arg(meshes))); // the wall, the box (and other tests' leftovers until evicted)
        QVERIFY2(bytes <= first + (1u << 20), qPrintable(QStringLiteral("%1 → %2 bytes").arg(first).arg(bytes)));
        QVERIFY(mean(render(s, ReflectionsEngine::RayTraced, {}, kSize, 2), QRect(kSize.width() / 2 - 4, kSize.height() / 2 - 4, 8, 8)).g > 150);
    }

    // A mesh skinned on the card (specs/render/gpu-skinning.md): its structure is built from the
    // card's deformed vertices and built again for each new pose, with the picture of the mesh
    // deformed on the CPU.
    void skinnedOnTheCard()
    {
        if (!m_rt)
            QSKIP("no ray tracing on this device");
        EvaluatedScene s = behindScene();
        int owner = 0;
        Mesh stored = *s.items.last().mesh;
        stored.skinBones.fill({0, -1, -1, -1}, stored.vertices.size());
        stored.skinWeights.fill({1, 0, 0, 0}, stored.vertices.size());
        const auto mesh = std::make_shared<const Mesh>(stored);
        auto poseAt = [&](float x) {
            auto pose = std::make_shared<SkinPose>();
            pose->base = mesh;
            pose->matrices = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, x, 0, 0, 1};
            return pose;
        };
        const QRect centre(kSize.width() / 2 - 4, kSize.height() / 2 - 4, 8, 8);
        auto green = [&](const std::shared_ptr<const SkinPose> &pose, bool onCard) {
            EvaluatedScene v = s;
            DrawItem &item = v.items.last();
            item.owner = &owner;
            item.mesh = onCard ? mesh : pose->deformed();
            item.skin = onCard ? pose : nullptr;
            item.bounds = onCard ? skinnedBounds(*mesh, pose->matrices) : item.mesh->bounds();
            // Enough frames for the reflection's history to forget the previous picture.
            const QImage image = render(v, ReflectionsEngine::RayTraced, {}, kSize, 24);
            return image.isNull() ? -1.0 : double(mean(image, centre).g);
        };
        const auto here = poseAt(0), away = poseAt(5000);
        const double cpuHere = green(here, false), cpuAway = green(away, false);
        QVERIFY(traced());
        QVERIFY2(cpuHere > 150 && cpuAway < cpuHere - 40, qPrintable(QStringLiteral("CPU: here %1, away %2").arg(cpuHere).arg(cpuAway)));
        const double cardHere = green(here, true);
        QVERIFY2(std::abs(cardHere - cpuHere) < 6, qPrintable(QStringLiteral("here: card %1, CPU %2").arg(cardHere).arg(cpuHere)));
        const double cardAway = green(away, true); // the same structure, built again
        QVERIFY2(std::abs(cardAway - cpuAway) < 6, qPrintable(QStringLiteral("away: card %1, CPU %2").arg(cardAway).arg(cpuAway)));
        const double cardBack = green(poseAt(0), true);
        QVERIFY2(std::abs(cardBack - cpuHere) < 6, qPrintable(QStringLiteral("back: card %1, CPU %2").arg(cardBack).arg(cpuHere)));
        QVERIFY(traced());
    }

    // Meshes no frame uses are evicted with the renderer's mesh cache (120 frames).
    void eviction()
    {
        if (!m_rt)
            QSKIP("no ray tracing on this device");
        EvaluatedScene many = behindScene();
        for (int i = 0; i < 40; ++i)
            many.items.append(emitter(QStringLiteral("b%1").arg(i), box(20 + i, 20, 20), Mat4d::translation({-600.0 + 30 * i, 300, 900}), {0, 0, 1, 1}));
        finish(many);
        int meshes = 0, instances = 0;
        QVERIFY(!render(many, ReflectionsEngine::RayTraced, {}, kSize, 2).isNull());
        QVERIFY(m_renderer->sceneRenderer().rayTracingStats(&instances, &meshes, nullptr));
        QCOMPARE(instances, 42);
        QVERIFY(meshes >= 42);
        QVERIFY(!render(behindScene(), ReflectionsEngine::RayTraced, {}, QSize(160, 90), 140).isNull());
        QVERIFY(m_renderer->sceneRenderer().rayTracingStats(&instances, &meshes, nullptr));
        QCOMPARE(instances, 2);
        QCOMPARE(meshes, 2);
    }

    // Many items of one mesh share a structure; an empty reflective scene traces too.
    void instancesAndEmpty()
    {
        if (!m_rt)
            QSKIP("no ray tracing on this device");
        EvaluatedScene s = behindScene();
        const auto shared = box(30, 30, 30);
        for (int i = 0; i < 300; ++i)
            s.items.append(emitter(QStringLiteral("i%1").arg(i), shared, Mat4d::translation({-700.0 + 5 * i, -300, 900}), {0, 0, 1, 1}));
        finish(s);
        QVERIFY(!render(s, ReflectionsEngine::RayTraced, {}, kSize, 130).isNull());
        int meshes = 0, instances = 0;
        QVERIFY(m_renderer->sceneRenderer().rayTracingStats(&instances, &meshes, nullptr));
        QCOMPARE(instances, 302);
        QCOMPARE(meshes, 3);
        EvaluatedScene lone = baseScene();
        lone.items.append(mirror(QStringLiteral("wall"), quad(1600, 900), Mat4d::translation({0, 0, -300})));
        lone.items[0].castsShadow = false;
        finish(lone);
        const QImage img = render(lone, ReflectionsEngine::RayTraced, {}, kSize, Fade);
        QVERIFY(traced());
        QVERIFY(mean(img, img.rect()).g < 2);
    }

    // Renderers come and go (scenes loaded and closed, views opened and closed): nothing is left behind.
    void renderersComeAndGo()
    {
        if (!m_rt)
            QSKIP("no ray tracing on this device");
        const EvaluatedScene a = aboveScene(), b = behindScene();
        for (int i = 0; i < 12; ++i) {
            setRequestedReflections(ReflectionsEngine::RayTraced);
            QString e;
            auto r = OffscreenRenderer::create(OffscreenRenderer::Backend::Auto, &e);
            QVERIFY2(r, qPrintable(e));
            QVERIFY(rtReflectionsEnabled(r->rhi()));
            const QImage img = render(i % 2 ? a : b, ReflectionsEngine::RayTraced, {}, QSize(320, 180), 1 + i % 4, r.get());
            QVERIFY(!img.isNull());
            QVERIFY(r->sceneRenderer().reflectionsRayTraced());
            // A second scene renderer on the same QRhi (layers, views).
            SceneRenderer second(r->rhi());
            QVERIFY(second.isValid());
        }
        // The first renderer still works.
        QVERIFY(render(behindScene(), ReflectionsEngine::RayTraced).pixelColor(kSize.width() / 2, kSize.height() / 2).green() > 150);
    }

    // Many frames of changing scenes (a fixed pseudo-random sequence): item counts from none to
    // hundreds, shared and one-off meshes, nodes whose mesh changes, alpha, clip planes, textures,
    // lights, sizes, half resolution and the engine switched in between. Every frame must render.
    void stress()
    {
        if (!m_rt)
            QSKIP("no ray tracing on this device");
        quint32 state = 12345;
        auto rnd = [&state](int n) {
            state = state * 1664525u + 1013904223u;
            return int((state >> 8) % quint32(n));
        };
        QList<std::shared_ptr<const Mesh>> pool;
        for (int i = 0; i < 12; ++i)
            pool.append(i % 3 == 0 ? sphere(20 + 5 * i, 6 + i) : box(20 + 7 * i, 30, 20 + 3 * i));
        QList<QImage> textures;
        for (int i = 0; i < 5; ++i) {
            QImage t(8 << i, 8, QImage::Format_RGBA8888);
            t.fill(QColor(50 * i, 255 - 40 * i, 128, i == 2 ? 128 : 255));
            textures.append(t);
        }
        int owners[16] = {};
        const QSize sizes[] = {QSize(160, 90), QSize(320, 180), QSize(97, 61), QSize(256, 256)};
        QSize size = sizes[0];
        int tracedFrames = 0;
        for (int frame = 0; frame < 700; ++frame) {
            EvaluatedScene s = baseScene();
            s.camera.position = {0, 150, 500};
            s.camera.tilt = -20;
            s.v4.ssrHalfResolution = rnd(4) == 0;
            s.v4.ssrDenoise = rnd(5) != 0;
            if (rnd(3) == 0)
                s.environment = defaultEnvironment();
            s.items.append(mirror(QStringLiteral("floor"), quad(3000, 3000), Mat4d::rotationX(-90), 0.1 * rnd(5)));
            // Phases: mostly small scenes, sometimes none, sometimes hundreds of items.
            const int phase = (frame / 40) % 6;
            const int count = phase == 0 ? 0 : phase == 3 ? 150 + rnd(250) : rnd(30);
            for (int i = 0; i < count; ++i) {
                std::shared_ptr<const Mesh> mesh = pool[rnd(int(pool.size()))];
                const int kind = rnd(10);
                if (kind == 0)
                    mesh = box(10 + rnd(1000), 20, 20); // a one-off mesh
                DrawItem it = emitter(QStringLiteral("i%1").arg(i), mesh, Mat4d::translation({-800.0 + rnd(1600), double(rnd(600)), -900.0 + rnd(1700)}),
                                      {rnd(2) * 1.0, rnd(2) * 1.0, 1, 1});
                if (kind == 1) { // a node whose mesh changes every frame
                    it.owner = &owners[rnd(16)];
                    it.mesh = sphere(30 + frame % 17, 5 + rnd(6));
                }
                if (kind == 2) {
                    it.alpha = 0.1 * rnd(11);
                    it.transparent = true;
                }
                if (kind == 3)
                    it.clipPlanes.append({0, 1, 0, -double(rnd(300))});
                if (kind == 4)
                    it.backside = true;
                if (kind == 5)
                    it.world = it.world * Mat4d::scaling({-1, 1, rnd(2) ? 0.0 : 1.0}); // mirrored, sometimes collapsed
                if (kind == 6 || kind == 7) {
                    TextureInfo ti;
                    ti.image = textures[rnd(int(textures.size()))];
                    ti.hasAlpha = ti.image.pixelColor(0, 0).alpha() < 255;
                    ti.clampU = rnd(2);
                    ti.linearMapping = rnd(4) == 0;
                    it.texture = ti;
                    it.transparent = ti.hasAlpha;
                    it.material.lit = rnd(2);
                }
                if (kind == 8)
                    it.material.kind = rnd(2) ? MaterialInfo::Phong : MaterialInfo::Classic;
                if (kind == 9)
                    it.castsShadow = false;
                s.items.append(it);
            }
            for (int l = rnd(4); l > 0; --l) {
                V4LightInfo light;
                light.type = V4LightInfo::Type(rnd(4));
                light.position = {double(rnd(800)) - 400, 600, double(rnd(800)) - 400};
                light.direction = Vec3d{0.2, -1, 0.1}.normalized();
                light.radius = 2000;
                light.shadow = rnd(2);
                s.v4Lights.append(light);
            }
            finish(s);
            if (rnd(25) == 0)
                size = sizes[rnd(4)];
            const ReflectionsEngine engine = rnd(12) == 0 ? ReflectionsEngine::Ssr : ReflectionsEngine::RayTraced;
            setRequestedReflections(engine);
            RenderOptions ro;
            ro.size = size;
            ro.readback = frame % 50 == 0;
            const RenderResult res = m_renderer->render(s, ro);
            QVERIFY2(res.ok, qPrintable(QStringLiteral("frame %1: %2").arg(frame).arg(res.error)));
            QCOMPARE(traced(), engine == ReflectionsEngine::RayTraced);
            tracedFrames += traced();
        }
        QVERIFY(tracedFrames > 500);
        int meshes = 0;
        quint64 bytes = 0;
        QVERIFY(m_renderer->sceneRenderer().rayTracingStats(nullptr, &meshes, &bytes));
        // One-off meshes stay for the 120 frames of the eviction delay; the cap is 3000 structures.
        QVERIFY2(meshes <= 3000 && bytes < (200u << 20), qPrintable(QStringLiteral("%1 structures, %2 bytes").arg(meshes).arg(bytes)));
        // And the renderer is as good as before.
        QVERIFY(mean(render(behindScene(), ReflectionsEngine::RayTraced, {}, kSize, Fade), QRect(kSize.width() / 2 - 4, kSize.height() / 2 - 4, 8, 8)).g > 150);
    }

    // A failure while tracing (RTR§7): that renderer goes on with the screen-space trace, the frames stay valid.
    void runtimeFailure()
    {
        if (!m_rt)
            QSKIP("no ray tracing on this device");
        setRequestedReflections(ReflectionsEngine::RayTraced);
        qputenv("OBC_RT_FAIL_AFTER", "4");
        QString e;
        auto r = OffscreenRenderer::create(OffscreenRenderer::Backend::Auto, &e);
        QVERIFY2(r, qPrintable(e));
        const EvaluatedScene s = onScreenScene();
        const QPoint p = pixelOf(s, {0, -120, -200}, kSize);
        const QRect spot(p - QPoint(8, 4), QSize(16, 8));
        QVERIFY(mean(render(s, ReflectionsEngine::RayTraced, {}, kSize, 3, r.get()), spot).r > 100);
        QVERIFY(r->sceneRenderer().reflectionsRayTraced());
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("ray-traced reflections are not available \\(OBC_RT_FAIL_AFTER.*screen-space reflections are used")));
        // The failing frame and the ones after it: SSR (its history is the ray-traced frames'), no gap.
        for (int i = 0; i < 40; ++i) {
            const QImage img = render(s, ReflectionsEngine::RayTraced, {}, kSize, 1, r.get());
            QVERIFY(!img.isNull());
            QVERIFY(!r->sceneRenderer().reflectionsRayTraced());
            QVERIFY2(mean(img, spot).r > 100, qPrintable(QStringLiteral("frame %1").arg(i)));
        }
        qunsetenv("OBC_RT_FAIL_AFTER");
        const QImage ssr = render(s, ReflectionsEngine::Ssr, {}, kSize, 8, r.get());
        const QImage again = render(s, ReflectionsEngine::RayTraced, {}, kSize, 8, r.get()); // failed for good on this renderer
        QVERIFY(!r->sceneRenderer().reflectionsRayTraced());
        QVERIFY(meanAbsDiff(ssr, again, ssr.rect()) < 0.01);
    }

    // OBC_RT_BENCH=1: GPU and frame times at 1920 × 1080 of the two engines (RTR§8); not a test.
    void benchmark()
    {
        if (!qEnvironmentVariableIntValue("OBC_RT_BENCH"))
            QSKIP("OBC_RT_BENCH is not set");
        if (!m_renderer)
            QSKIP("no QRhi backend");
        // A studio: a reflective floor, 60 lit PBR objects (some outside the frame), three lights
        // (one with shadows), the default environment, the scene's default SSR parameters.
        auto studio = [](double floorRoughness, int sphereRings, bool half) {
            EvaluatedScene s;
            s.engine = RenderEngine::V4;
            s.v4.ssr = true;
            s.v4.ssrHalfResolution = half;
            s.camera.position = {0, 250, 900};
            s.camera.tilt = -15;
            s.camera.aspect = 16.0 / 9.0;
            s.environment = defaultEnvironment();
            DrawItem floor = mirror(QStringLiteral("floor"), quad(6000, 6000), Mat4d::rotationX(-90), floorRoughness);
            floor.material.base = {0.3, 0.3, 0.3, 1};
            floor.material.metallic = 1;
            s.items.append(floor);
            const auto ball = sphere(60, sphereRings), cube = box(100, 100, 100);
            for (int i = 0; i < 60; ++i) {
                const double x = -1400 + 280.0 * (i % 11), z = -900 + 420.0 * (i / 11);
                DrawItem it = item(QStringLiteral("o%1").arg(i), i % 2 ? ball : cube, Mat4d::translation({x, i % 2 ? 60.0 : 50.0, z}));
                it.material.base = {0.2 + 0.13 * (i % 7), 0.9 - 0.11 * (i % 5), 0.3 + 0.2 * (i % 3), 1};
                it.material.roughness = 0.2 + 0.1 * (i % 6);
                it.material.metallic = i % 4 == 0 ? 1 : 0;
                s.items.append(it);
            }
            for (int i = 0; i < 3; ++i) {
                V4LightInfo l;
                l.type = i == 0 ? V4LightInfo::Directional : V4LightInfo::Point;
                l.direction = Vec3d{-0.4, -1, -0.3}.normalized();
                l.position = {i == 1 ? -600.0 : 600.0, 500, 200};
                l.radius = 3000;
                l.color = {2, 2, 2, 1};
                l.shadow = i == 0;
                s.v4Lights.append(l);
            }
            finish(s);
            return s;
        };
        struct Case {
            const char *name;
            EvaluatedScene scene;
        };
        const QList<Case> cases = {{"studio, floor roughness 0.1 (3 rays / pixel)", studio(0.1, 24, false)},
                                   {"studio, floor roughness 0.6 (8 rays / pixel)", studio(0.6, 24, false)},
                                   {"studio, roughness 0.6, USE_HALF_RESOLUTION", studio(0.6, 24, true)},
                                   {"studio, 30 spheres of 180 000 triangles, roughness 0.1", studio(0.1, 212, false)}};
        const QSize size(1920, 1080);
        for (const Case &c : cases) {
            qint64 triangles = 0;
            for (const DrawItem &i : c.scene.items)
                triangles += i.mesh->triangleIndices().size() / 3;
            for (ReflectionsEngine engine : {ReflectionsEngine::Ssr, ReflectionsEngine::RayTraced}) {
                if (engine == ReflectionsEngine::RayTraced && !m_rt)
                    continue;
                setRequestedReflections(engine);
                RenderOptions ro;
                ro.size = size;
                ro.readback = false;
                QList<double> gpu, frame, cpu;
                double first = 0;
                for (int i = -60; i < 300; ++i) {
                    const RenderResult r = m_renderer->render(c.scene, ro);
                    QVERIFY2(r.ok, qPrintable(r.error));
                    if (i == -60)
                        first = r.frameMs;
                    if (i < 0)
                        continue;
                    gpu << r.gpuMs;
                    frame << r.frameMs;
                    cpu << r.cpuMs;
                }
                auto stat = [](QList<double> v) {
                    std::sort(v.begin(), v.end());
                    double sum = 0;
                    for (double x : v)
                        sum += x;
                    return QStringLiteral("mean %1 p99 %2").arg(sum / v.size(), 0, 'f', 2).arg(v[int(v.size() * 0.99)], 0, 'f', 2);
                };
                QCOMPARE(m_renderer->sceneRenderer().reflectionsRayTraced(), engine == ReflectionsEngine::RayTraced);
                qInfo("%-58s %-9s GPU ms %s | frame ms %s | record ms %s | first frame %.1f ms (%lld triangles)", c.name,
                      qPrintable(reflectionsEngineName(engine)), qPrintable(stat(gpu)), qPrintable(stat(frame)), qPrintable(stat(cpu)), first,
                      static_cast<long long>(triangles));
            }
            // The cost without reflections, for the difference.
            EvaluatedScene off = c.scene;
            off.v4.ssr = false;
            RenderOptions ro;
            ro.size = size;
            ro.readback = false;
            double sum = 0;
            for (int i = -30; i < 200; ++i) {
                const RenderResult r = m_renderer->render(off, ro);
                if (i >= 0)
                    sum += r.gpuMs;
            }
            qInfo("%-58s %-9s GPU ms mean %.2f", c.name, "none", sum / 200);
        }
    }

    void cleanupTestCase()
    {
        m_renderer.reset();
        setRequestedReflections(ReflectionsEngine::Ssr);
    }
};

// OBC_RHI=vulkan (tst_rt_reflections_vulkan) as tst_render_v4a: the offscreen platform has no Vulkan.
int main(int argc, char **argv)
{
    if (qEnvironmentVariable("OBC_RHI") == QLatin1String("vulkan") && !qEnvironmentVariableIsEmpty("DISPLAY"))
        qputenv("QT_QPA_PLATFORM", "xcb");
    qunsetenv("OBC_REFLECTIONS"); // the cases choose the engine themselves (environmentOverride() tests the variable)
    QGuiApplication app(argc, argv);
    TstRtReflections t;
    return QTest::qExec(&t, argc, argv);
}

#include "tst_rt_reflections.moc"
