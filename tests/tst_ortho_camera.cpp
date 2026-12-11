// The orthogonal camera end to end on the native interpreter (specs/render/camera.md
// RC§5, specs/ui/property-editors.md §8): VIEW SET ORTHOGONAL recomputes the
// frustum from the distance and ZOOM, the projection of known points, the
// frustum round trip through SCENE SAVE_AS / LOAD and the decoded file, the
// switch back to PERSPECTIVE and the rendered frame. Uses only OBC's own data.
// The render checks skip when no QRhi backend can be created.
#include "codec/SceneData.h"
#include "native/AssetStore.h"
#include "native/Interpreter.h"
#include "native/Runtime.h"
#include "native/Views.h"
#include "render/AssetLibrary.h"
#include "render/Camera.h"
#include "render/Renderer.h"
#include "render/SceneEvaluator.h"

#include <QGuiApplication>
#include <QTest>

#include <cmath>

using namespace obc;

namespace {

const QString kFolder = QStringLiteral("/obc-ortho-test");

QList<double> nums(const QString &s)
{
    QList<double> out;
    for (const QString &t : s.split(u' ', Qt::SkipEmptyParts))
        out << t.toDouble();
    return out;
}

struct Fixture {
    std::shared_ptr<native::MemoryAssetStore> store = std::make_shared<native::MemoryAssetStore>();
    native::Interpreter in;
    native::ClientContext client;

    Fixture()
    {
        store->addFolder(kFolder);
        in.setAssetStore(store);
    }
    QString run(const QString &command) { return in.run(command, client).wire(command); }
    QString newScene()
    {
        const QString s = run(QStringLiteral("SCENE NEW \"\" \"\"")).section(u'*', 1);
        run(s + QStringLiteral("*RENDERENGINE_VERSION SET V4"));
        return s;
    }
    // A 100 × 100 unlit white rectangle at (x, y, z).
    QString rect(const QString &s, double x, double y, double z)
    {
        const QString c = run(s + QStringLiteral("*TREE CREATE TOP"));
        run(c + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"));
        run(c + QStringLiteral("*GEOM*width SET 100"));
        run(c + QStringLiteral("*GEOM*height SET 100"));
        run(QStringLiteral("%1*TRANSFORMATION*POSITION SET %2 %3 %4").arg(c).arg(x).arg(y).arg(z));
        run(c + QStringLiteral("*MATERIAL_DEFINITION CREATE RenderSystemMaterialPhong"));
        run(c + QStringLiteral("*MATERIAL_DEFINITION*LIT SET 0"));
        run(c + QStringLiteral("*MATERIAL_DEFINITION*BASE_COLOR SET 1 1 1 1"));
        run(c + QStringLiteral("*MATERIAL_DEFINITION*DIFFUSE_COLOR SET 1 1 1 1"));
        return c;
    }
    std::optional<codec::SceneDocument> saved(const QString &s, const QString &name, QString *uuid = nullptr)
    {
        const QString u = run(QStringLiteral("SCENE SAVE_AS \"%1\" \"%2/%3\"").arg(s, kFolder, name));
        if (uuid)
            *uuid = u;
        bool ok = false;
        const codec::AssetId id = codec::AssetId::parse(u, &ok);
        const auto *f = ok ? store->file(id) : nullptr;
        if (!f)
            return std::nullopt;
        auto doc = codec::SceneDocument::decode(f->item.unit("Data")->decoded().raw, f->item.referenceIds());
        if (!doc)
            return std::nullopt;
        return std::move(*doc);
    }
};

#define CLOSE(a, b, tol, what) \
    QVERIFY2(std::fabs(double(a) - double(b)) <= (tol), qPrintable(QStringLiteral("%1: %2 vs %3").arg(what).arg(double(a), 0, 'f', 5).arg(double(b), 0, 'f', 5)))

} // namespace

class TstOrthoCamera : public QObject
{
    Q_OBJECT

    std::unique_ptr<render::OffscreenRenderer> m_renderer;

    QImage render(codec::SceneDocument &doc)
    {
        render::AssetLibrary lib;
        render::EvalOptions eo;
        eo.animate = false;
        const render::EvaluatedScene scene = render::SceneEvaluator::evaluate(doc, &lib, eo);
        render::RenderOptions ro;
        ro.size = QSize(320, 180);
        return m_renderer->render(scene, ro).image;
    }
    static bool lit(const QImage &img, int x, int y) { return qGray(img.pixel(x, y)) > 200; }

private slots:
    void initTestCase()
    {
        QString e;
        m_renderer = render::OffscreenRenderer::create(render::OffscreenRenderer::Backend::Auto, &e);
        if (!m_renderer)
            qInfo("no QRhi backend (%s): frame checks skipped", qPrintable(e));
    }

    // RC§5: the switch keeps the image at the camera's distance from the origin.
    void switchRecomputesFrustum()
    {
        Fixture f;
        const QString s = f.newScene();
        const QString C = s + QStringLiteral("*CAMERA1*");
        QCOMPARE(f.run(C + QStringLiteral("VIEW GET")), QStringLiteral("PERSPECTIVE"));
        QCOMPARE(f.run(C + QStringLiteral("VIEW SET ORTHOGONAL")), QString());
        QCOMPARE(f.run(C + QStringLiteral("VIEW GET")), QStringLiteral("ORTHOGONAL"));
        const QList<double> fr = nums(f.run(C + QStringLiteral("FRUSTUM GET")));
        QCOMPARE(fr.size(), 4);
        const double t = 500 * std::tan(22.5 * M_PI / 180);
        CLOSE(fr[3], t, 1e-3, "t");
        CLOSE(fr[2], -t, 1e-3, "b");
        CLOSE(fr[1], t * 16 / 9, 1e-3, "r");
        CLOSE(fr[0], -t * 16 / 9, 1e-3, "l");
        // Camera at 0 0 800 (RC§5 cam_ortho_pos800): −589.1 589.1 −331.4 331.4.
        f.run(C + QStringLiteral("VIEW SET PERSPECTIVE"));
        f.run(C + QStringLiteral("POSITION SET 0 0 800"));
        f.run(C + QStringLiteral("VIEW SET ORTHOGONAL"));
        const QList<double> f8 = nums(f.run(C + QStringLiteral("FRUSTUM GET")));
        CLOSE(f8[1], 589.1, 0.05, "r800");
        CLOSE(f8[3], 331.4, 0.05, "t800");
        // ZOOM is kept (only the frustum changes).
        CLOSE(nums(f.run(C + QStringLiteral("ZOOM GET"))).value(0), 45, 1e-4, "zoom");
    }

    // Projection of known points: size independent of depth, frustum centre on screen centre.
    void projection()
    {
        Fixture f;
        const QString s = f.newScene();
        const QString C = s + QStringLiteral("*CAMERA1*");
        const QString near = f.rect(s, 0, 0, 0), far = f.rect(s, 0, 0, -1000);
        auto size = [&](const QString &c) { return nums(f.run(c + QStringLiteral("*TRANSFORMATION*SCREEN_SIZE GET"))); };
        const QList<double> pn = size(near), pf = size(far);
        QVERIFY2(pf.value(0) < pn.value(0) * 0.5, "perspective: the far rectangle is smaller");
        f.run(C + QStringLiteral("VIEW SET ORTHOGONAL"));
        const QList<double> on = size(near), of = size(far);
        CLOSE(on.value(0), pn.value(0), 0.05, "ortho = perspective at the camera's distance");
        CLOSE(of.value(0), on.value(0), 1e-3, "ortho: depth does not change the size");
        // An explicit frustum: 600 units across the 16:9 frame.
        f.run(C + QStringLiteral("FRUSTUM SET -300 300 -168.75 168.75"));
        const QList<double> fx = size(near);
        QVERIFY2(fx.value(0) > on.value(0), "a smaller frustum shows the rectangle larger");
        // An off-centre frustum moves the image like a camera move.
        f.run(C + QStringLiteral("FRUSTUM SET -200 400 -168.75 168.75"));
        render::CameraParams cam;
        cam.view = render::CameraParams::Orthogonal;
        cam.frustum = {-200, 400, -168.75, 168.75};
        const render::Vec3d ndc = cam.projectNdc({100, 0, 0});
        CLOSE(ndc.x, 0, 1e-9, "frustum centre at x 100");
        const render::Vec3d n2 = cam.projectNdc({400, 168.75, -5000});
        CLOSE(n2.x, 1, 1e-9, "right edge");
        CLOSE(n2.y, 1, 1e-9, "top edge");
    }

    // The frustum and view survive SAVE_AS / LOAD; the file holds them (0274, 0285).
    void saveLoadRoundTrip()
    {
        Fixture f;
        const QString s = f.newScene();
        const QString C = s + QStringLiteral("*CAMERA1*");
        f.run(C + QStringLiteral("VIEW SET ORTHOGONAL"));
        f.run(C + QStringLiteral("FRUSTUM SET -300 300 -100 100"));
        QString uuid;
        const auto doc = f.saved(s, QStringLiteral("ortho_rt"), &uuid);
        QVERIFY(doc);
        const codec::SceneCamera &c0 = doc->cameras[0];
        QVERIFY(c0.view.present());
        QCOMPARE(int(c0.view.value), 2);
        QVERIFY(c0.orthoFrustum.present());
        QCOMPARE(c0.orthoFrustum.value[0], -300.0f);
        QCOMPARE(c0.orthoFrustum.value[3], 100.0f);
        // RC§3: 0278[0] (the derived horizontal value) is 0 in orthogonal view.
        QVERIFY(c0.fov.present());
        QCOMPARE(c0.fov.value[0], 0.0f);
        QCOMPARE(c0.fov.value[1], 45.0f);
        const render::CameraParams p = render::CameraParams::fromScene(c0, doc->globals);
        QCOMPARE(p.view, int(render::CameraParams::Orthogonal));
        QCOMPARE(p.frustum[1], 300.0);

        const QString l = f.run(QStringLiteral("SCENE LOAD \"%1\" -1").arg(uuid));
        QVERIFY2(l.startsWith(u'#'), qPrintable(l));
        const QString s2 = l;
        QCOMPARE(f.run(s2 + QStringLiteral("*CAMERA1*VIEW GET")), QStringLiteral("ORTHOGONAL"));
        const QList<double> fr = nums(f.run(s2 + QStringLiteral("*CAMERA1*FRUSTUM GET")));
        QCOMPARE(fr, (QList<double>{-300, 300, -100, 100}));

        // Back to perspective: the default camera's horizontal value is derived again.
        f.run(s2 + QStringLiteral("*CAMERA1*VIEW SET PERSPECTIVE"));
        const auto doc2 = f.saved(s2, QStringLiteral("ortho_rt2"));
        QVERIFY(doc2);
        CLOSE(doc2->cameras[0].fov.value[0], 72.734, 1e-3, "0278[0] perspective");
        QCOMPARE(int(doc2->cameras[0].view.value), 0);
    }

    // The rendered frame: ortho keeps a far rectangle as large as a near one;
    // switching back to perspective restores the perspective image.
    void renderedFrame()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        Fixture f;
        const QString s = f.newScene();
        const QString C = s + QStringLiteral("*CAMERA1*");
        f.rect(s, 0, 0, -1000); // 100 units at distance 1500
        auto doc = f.saved(s, QStringLiteral("frame_p"));
        QVERIFY(doc);
        const QImage persp = render(*doc);
        f.run(C + QStringLiteral("VIEW SET ORTHOGONAL"));
        f.run(C + QStringLiteral("FRUSTUM SET -160 160 -90 90")); // 1 unit = 1 pixel at 320 × 180
        doc = f.saved(s, QStringLiteral("frame_o"));
        QVERIFY(doc);
        const QImage ortho = render(*doc);
        // Ortho: the rectangle spans x 110…210 (pixel centre 160 ± 50).
        QVERIFY(lit(ortho, 160, 90));
        QVERIFY(lit(ortho, 115, 90));
        QVERIFY(lit(ortho, 205, 50));
        QVERIFY(!lit(ortho, 104, 90));
        QVERIFY(!lit(ortho, 216, 90));
        // Perspective at distance 1500: much smaller (half width ≈ 50·90/(1500·tan 22.5°) ≈ 7 px).
        QVERIFY(lit(persp, 160, 90));
        QVERIFY(!lit(persp, 140, 90));
        f.run(C + QStringLiteral("VIEW SET PERSPECTIVE"));
        doc = f.saved(s, QStringLiteral("frame_p2"));
        QVERIFY(doc);
        const QImage back = render(*doc);
        QCOMPARE(back, persp);
    }

    // NV§4.4 V / C: the view host's world box of the shown scene's visible geometry (inactive
    // containers left out), with the other cameras' positions for C; nothing for an empty scene.
    void sceneBounds()
    {
        Fixture f;
        const QString s = f.newScene();
        native::NativeViewHost host(f.in, 1, &f.client);
        f.run(QStringLiteral("EDITOR*1*MAIN_LAYER SET_OBJECT ") + s);
        double lo[3], hi[3];
        QVERIFY(!host.sceneBounds(false, lo, hi)); // empty
        QVERIFY(!host.sceneBounds(true, lo, hi));  // the cameras alone are no scene
        f.rect(s, -200, 0, 0);
        f.rect(s, 300, 50, -100);
        const QString hidden = f.rect(s, 5000, 5000, 0);
        f.run(hidden + QStringLiteral("*ACTIVE SET 0"));
        QVERIFY(host.sceneBounds(false, lo, hi));
        CLOSE(lo[0], -250, 1e-3, "min x");
        CLOSE(hi[0], 350, 1e-3, "max x");
        CLOSE(lo[1], -50, 1e-3, "min y");
        CLOSE(hi[1], 100, 1e-3, "max y");
        CLOSE(lo[2], -100, 1e-3, "min z");
        CLOSE(hi[2], 0, 1e-3, "max z");
        // C: camera 2 far to the right extends the box; the current camera 1 does not count.
        f.run(s + QStringLiteral("*CAMERA2*POSITION SET 2000 0 500"));
        f.run(s + QStringLiteral("*CAMERA1*POSITION SET -3000 0 500"));
        QVERIFY(host.sceneBounds(true, lo, hi));
        CLOSE(hi[0], 2000, 1e-3, "max x with cameras");
        QVERIFY2(lo[0] > -3000 + 1, "the view's own camera is left out");
    }
};

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    TstOrthoCamera test;
    return QTest::qExec(&test, argc, argv);
}
#include "tst_ortho_camera.moc"
