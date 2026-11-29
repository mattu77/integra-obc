// Material definitions assigned by reference (format/scene-data.md §6.2 keys
// 1/2, §3.4) and material inheritance from containers without geometry, V4
// and V3. Synthetic scenes built with the native interpreter:
//   - V4: a geometry-less parent P with `MATERIAL_DEFINITION SET <md asset>`,
//     child A (rectangle, no material) and child B (rectangle, own inline MD).
//     The save writes P's slot 1 as `<0004 [i]>` with list2[i] = the asset;
//     the codec decodes / encodes it byte for byte and dumps it to JSON; the
//     renderer draws A with the asset's colour and B with its own; a LOAD
//     links P again (UUID GET = the asset).
//   - V3: a geometry-less parent with `MATERIAL SET <material asset>` (an
//     embedded copy, §9.1) colours a child rectangle; the child with its own
//     material keeps it.
// The render checks skip when no QRhi backend can be created.
#include "native/AssetStore.h"
#include "native/Interpreter.h"
#include "native/Runtime.h"
#include "native/V4Scene.h"

#include "codec/ElementStream.h"
#include "codec/SceneData.h"
#include "render/AssetLibrary.h"
#include "render/Renderer.h"
#include "render/SceneEvaluator.h"

#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>

#include <cmath>

using namespace obc;

namespace {

const QString kFolder = QStringLiteral("/vizartist-qt-test");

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
    QString newScene(bool v4)
    {
        const QString s = run(QStringLiteral("SCENE NEW \"\" \"\"")).section(u'*', 1);
        run(QStringLiteral("%1*RENDERENGINE_VERSION SET %2").arg(s, v4 ? QStringLiteral("V4") : QStringLiteral("V3")));
        return s;
    }
    native::Scene *scene(const QString &s) { return in.runtime().scene(s.mid(1).toLongLong()); }
    QString rectChild(const QString &s, const QString &parent, double x)
    {
        const QString c = run(QStringLiteral("%1*TREE CREATE DOWN %2").arg(s, parent));
        run(c + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"));
        run(c + QStringLiteral("*GEOM*width SET 80"));
        run(c + QStringLiteral("*GEOM*height SET 80"));
        run(QStringLiteral("%1*TRANSFORMATION*POSITION SET %2 0 0").arg(c).arg(x));
        return c;
    }
    // An unlit Phong definition of one colour.
    void phong(const QString &c, const QString &rgb)
    {
        run(c + QStringLiteral("*MATERIAL_DEFINITION CREATE RenderSystemMaterialPhong"));
        run(c + QStringLiteral("*MATERIAL_DEFINITION*LIT SET 0"));
        run(c + QStringLiteral("*MATERIAL_DEFINITION*BASE_COLOR SET ") + rgb + QStringLiteral(" 1"));
        run(c + QStringLiteral("*MATERIAL_DEFINITION*DIFFUSE_COLOR SET ") + rgb + QStringLiteral(" 1"));
    }
    const codec::AssetItem *item(const QString &uuid)
    {
        bool ok = false;
        const codec::AssetId id = codec::AssetId::parse(uuid, &ok);
        const auto *f = ok ? store->file(id) : nullptr;
        return f ? &f->item : nullptr;
    }
    void feed(render::AssetLibrary &lib)
    {
        for (const codec::AssetId &id : store->ids())
            lib.addItem(store->file(id)->item);
    }
};

int dominant(const QColor &c) // 0 red, 1 green, 2 blue, -1 dark / mixed
{
    const int v[3] = {c.red(), c.green(), c.blue()};
    for (int i = 0; i < 3; ++i)
        if (v[i] > 100 && v[i] > 2 * v[(i + 1) % 3] + 20 && v[i] > 2 * v[(i + 2) % 3] + 20)
            return i;
    return -1;
}

} // namespace

class TstMdRef : public QObject
{
    Q_OBJECT

    std::unique_ptr<render::OffscreenRenderer> m_renderer;

    struct Frame {
        QImage image;
        render::EvaluatedScene scene;
    };
    Frame render(codec::SceneDocument &doc, render::AssetLibrary &lib, const std::optional<render::V4Settings> &v4)
    {
        Frame out;
        render::EvalOptions eo;
        eo.animate = false;
        eo.v4 = v4;
        if (eo.v4)
            eo.v4->ssr = false;
        out.scene = render::SceneEvaluator::evaluate(doc, &lib, eo);
        render::RenderOptions ro;
        ro.size = QSize(256, 256);
        out.image = m_renderer->render(out.scene, ro).image;
        return out;
    }
    static QColor at(const Frame &fr, double x, double y)
    {
        const render::Vec3d n = fr.scene.camera.viewProjection().mapPoint({x, y, 0});
        return fr.image.pixelColor(int(std::floor((n.x + 1) / 2 * fr.image.width())), int(std::floor((1 - n.y) / 2 * fr.image.height())));
    }
    // The draw item's material of the container path ending in `name`.
    static const render::DrawItem *itemOf(const render::EvaluatedScene &e, const QString &name)
    {
        for (const render::DrawItem &it : e.items)
            if (it.path.endsWith(name))
                return &it;
        return nullptr;
    }

private slots:
    void initTestCase()
    {
        QString e;
        m_renderer = render::OffscreenRenderer::create(render::OffscreenRenderer::Backend::Auto, &e);
        if (!m_renderer)
            qInfo("no QRhi backend (%s): frame colour checks skipped", qPrintable(e));
    }

    void v4ReferencedDefinitionInherited()
    {
        Fixture f;
        const QString s = f.newScene(true);
        // The MD asset (red), saved from a scratch container that is removed again.
        const QString d0 = f.run(s + QStringLiteral("*TREE CREATE TOP"));
        f.phong(d0, QStringLiteral("1 0 0"));
        const QString md = f.run(d0 + QStringLiteral("*MATERIAL_DEFINITION GET")).section(u'*', 1);
        const QString mdu = f.run(QStringLiteral("MATERIAL_DEFINITION SAVE_AS \"%1\" \"%2/red_md\"").arg(md, kFolder));
        QVERIFY2(mdu.startsWith(u'<'), qPrintable(mdu));
        f.run(d0 + QStringLiteral(" DELETE"));

        const QString p = f.run(s + QStringLiteral("*TREE CREATE TOP"));
        f.run(p + QStringLiteral("*NAME SET P"));
        QCOMPARE(f.run(p + QStringLiteral("*MATERIAL_DEFINITION SET ") + mdu), QString());
        QCOMPARE(f.run(p + QStringLiteral("*MATERIAL_DEFINITION*UUID GET")), mdu);
        const QString a = f.rectChild(s, p, -60);
        f.run(a + QStringLiteral("*NAME SET A"));
        const QString b = f.rectChild(s, p, 60);
        f.run(b + QStringLiteral("*NAME SET B"));
        f.phong(b, QStringLiteral("0 1 0"));

        const QString su = f.run(QStringLiteral("SCENE SAVE_AS \"%1\" \"%2/md_ref\"").arg(s, kFolder));
        QVERIFY2(su.startsWith(u'<'), qPrintable(su));
        const codec::AssetItem *si = f.item(su);
        QVERIFY(si);
        bool okId = false;
        const codec::AssetId mid = codec::AssetId::parse(mdu, &okId);
        QVERIFY(si->referenceIds().contains(mid)); // the hub records the link

        const QByteArray raw = si->unit("Data")->decoded().raw;
        auto doc = codec::SceneDocument::decode(raw, si->referenceIds());
        QVERIFY(doc);
        const codec::SceneContainer *pc = nullptr;
        for (const codec::SceneContainer &c : doc->containers)
            if (codec::fieldText(c.name) == QLatin1String("P"))
                pc = &c;
        QVERIFY(pc);
        QVERIFY(!pc->v4Material);
        QVERIFY(pc->v4MaterialRef.present());
        QCOMPARE(si->referenceIds().value(int(pc->v4MaterialRef.value)), mid);
        QCOMPARE(pc->children.size(), 2);
        int own = 0;
        for (const codec::SceneContainer &c : pc->children)
            own += c.v4Material ? 1 : 0;
        QCOMPARE(own, 1); // B's own definition stays inline
        // Byte-identical round trip; the JSON dump names the asset.
        QCOMPARE(doc->encode(), raw);
        const QByteArray json = QJsonDocument(doc->toJson()).toJson(QJsonDocument::Compact);
        QVERIFY2(json.contains("\"materialDefinition\""), json.left(400).constData());
        QVERIFY(json.contains(mid.toHex().toLatin1()));

        // The renderer resolves the asset: A inherits red, B keeps green.
        render::AssetLibrary lib;
        f.feed(lib);
        auto settings = native::v4Settings(*f.scene(s));
        if (m_renderer) {
            const Frame fr = render(*doc, lib, settings);
            const render::DrawItem *ia = itemOf(fr.scene, QStringLiteral("A")), *ib = itemOf(fr.scene, QStringLiteral("B"));
            QVERIFY(ia && ib);
            QCOMPARE(int(ia->material.kind), int(render::MaterialInfo::Phong));
            QCOMPARE(dominant(at(fr, -60, 0)), 0);
            QCOMPARE(dominant(at(fr, 60, 0)), 1);
        } else {
            const render::EvaluatedScene e = render::SceneEvaluator::evaluate(*doc, &lib, {});
            const render::DrawItem *ia = itemOf(e, QStringLiteral("A"));
            QVERIFY(ia);
            QCOMPARE(int(ia->material.kind), int(render::MaterialInfo::Phong));
        }

        // LOAD links P again; a second save keeps the reference and the list entry.
        const QString l = f.run(QStringLiteral("SCENE LOAD \"%1\" -1").arg(su));
        QVERIFY2(l.startsWith(u'#'), qPrintable(l));
        const QString ls = l;
        QCOMPARE(f.run(ls + QStringLiteral("*TREE*$P*MATERIAL_DEFINITION*UUID GET")), mdu);
        QVERIFY(f.run(ls + QStringLiteral("*TREE*$P*MATERIAL_DEFINITION GET")).startsWith(QLatin1String("MATERIAL_DEFINITION*#")));
        const QString su2 = f.run(QStringLiteral("SCENE SAVE_AS \"%1\" \"%2/md_ref2\"").arg(ls, kFolder));
        const codec::AssetItem *si2 = f.item(su2);
        QVERIFY(si2);
        QVERIFY(si2->referenceIds().contains(mid));
        auto doc2 = codec::SceneDocument::decode(si2->unit("Data")->decoded().raw, si2->referenceIds());
        QVERIFY(doc2);
        bool ref = false;
        for (const codec::SceneContainer &c : doc2->containers)
            ref = ref || (codec::fieldText(c.name) == QLatin1String("P") && c.v4MaterialRef.present());
        QVERIFY(ref);

        // An edited linked copy is saved inline (QUESTIONS MD-REF-1).
        f.run(ls + QStringLiteral("*TREE*$P*MATERIAL_DEFINITION*BASE_COLOR SET 0 0 1 1"));
        const QString su3 = f.run(QStringLiteral("SCENE SAVE_AS \"%1\" \"%2/md_ref3\"").arg(ls, kFolder));
        auto doc3 = codec::SceneDocument::decode(f.item(su3)->unit("Data")->decoded().raw, f.item(su3)->referenceIds());
        QVERIFY(doc3);
        for (const codec::SceneContainer &c : doc3->containers)
            if (codec::fieldText(c.name) == QLatin1String("P"))
                QVERIFY(c.v4Material && !c.v4MaterialRef.present());
    }

    void v3EmbeddedMaterialInherited()
    {
        Fixture f;
        const QString s = f.newScene(false);
        const QString m0 = f.run(s + QStringLiteral("*TREE CREATE TOP"));
        f.run(m0 + QStringLiteral("*MATERIAL CREATE"));
        f.run(m0 + QStringLiteral("*MATERIAL*COLOR SET 1 0 0"));
        f.run(m0 + QStringLiteral("*MATERIAL*AMBIENT SET 1 0 0"));
        f.run(m0 + QStringLiteral("*MATERIAL*DIFFUSE SET 1 0 0"));
        const QString m = f.run(m0 + QStringLiteral("*MATERIAL GET")).section(u'*', 1);
        const QString mu = f.run(QStringLiteral("MATERIAL SAVE_AS \"%1\" \"%2/red_mat\"").arg(m, kFolder));
        QVERIFY2(mu.startsWith(u'<'), qPrintable(mu));
        f.run(m0 + QStringLiteral(" DELETE"));

        const QString p = f.run(s + QStringLiteral("*TREE CREATE TOP"));
        f.run(p + QStringLiteral("*NAME SET P"));
        QCOMPARE(f.run(p + QStringLiteral("*MATERIAL SET ") + mu), QString());
        QVERIFY(f.run(p + QStringLiteral("*MATERIAL GET")).startsWith(QLatin1String("MATERIAL*#")));
        const QString a = f.rectChild(s, p, -60);
        f.run(a + QStringLiteral("*NAME SET A"));
        const QString b = f.rectChild(s, p, 60);
        f.run(b + QStringLiteral("*NAME SET B"));
        f.run(b + QStringLiteral("*MATERIAL CREATE"));
        f.run(b + QStringLiteral("*MATERIAL*COLOR SET 0 1 0"));
        f.run(b + QStringLiteral("*MATERIAL*AMBIENT SET 0 1 0"));
        f.run(b + QStringLiteral("*MATERIAL*DIFFUSE SET 0 1 0"));

        const QString su = f.run(QStringLiteral("SCENE SAVE_AS \"%1\" \"%2/mat_v3\"").arg(s, kFolder));
        const codec::AssetItem *si = f.item(su);
        QVERIFY(si);
        const QByteArray raw = si->unit("Data")->decoded().raw;
        auto doc = codec::SceneDocument::decode(raw, si->referenceIds());
        QVERIFY(doc);
        QCOMPARE(doc->encode(), raw);
        const codec::SceneContainer *pc = nullptr;
        for (const codec::SceneContainer &c : doc->containers)
            if (codec::fieldText(c.name) == QLatin1String("P"))
                pc = &c;
        QVERIFY(pc && pc->material && !pc->geometry);
        render::AssetLibrary lib;
        f.feed(lib);
        const render::EvaluatedScene e = render::SceneEvaluator::evaluate(*doc, &lib, {});
        const render::DrawItem *ia = itemOf(e, QStringLiteral("A")), *ib = itemOf(e, QStringLiteral("B"));
        QVERIFY(ia && ib);
        QCOMPARE(int(ia->material.kind), int(render::MaterialInfo::Classic));
        QVERIFY(ia->material.diffuse[0] > 0.9 && ia->material.diffuse[1] < 0.1);
        QVERIFY(ib->material.diffuse[1] > 0.9 && ib->material.diffuse[0] < 0.1);
        if (m_renderer) {
            const Frame fr = render(*doc, lib, std::nullopt);
            QCOMPARE(dominant(at(fr, -60, 0)), 0);
            QCOMPARE(dominant(at(fr, 60, 0)), 1);
        }
    }
};

QTEST_MAIN(TstMdRef)
#include "tst_md_ref.moc"
