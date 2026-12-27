// OBC's own data (the build without OBC_ENGINE_DATA): the templates a new
// scene and new objects are made from (native/OwnTemplates.cpp) and the plugin
// catalogue (native/OwnCatalog.cpp). Everything here is made by OBC itself:
// the test reads no recorded scene, catalogue, vector or fixture.
#include "native/AssetStore.h"
#include "native/Catalog.h"
#include "native/Commands.h"
#include "native/Elements.h"
#include "native/Interpreter.h"
#include "native/Runtime.h"
#include "native/SceneMirror.h"
#include "native/Templates.h"
#include "native/Thumbnails.h"
#include "native/V4Scene.h"
#include "native/ViewFeed.h"
#include "platform/XdgDirs.h"

#include "codec/AssetData.h"
#include "codec/AssetPackage.h"
#include "codec/ElementStream.h"
#include "codec/VdbFile.h"
#include "render/Environment.h"
#include "render/Renderer.h"
#include "render/SceneEvaluator.h"

#include <QElapsedTimer>
#include <QGuiApplication>
#include <QImage>
#include <QLoggingCategory>
#include <QRegularExpression>
#include <QSettings>
#include <QTemporaryDir>
#include <QThread>
#include <QtEndian>
#include <QTest>

#include <algorithm>
#include <cmath>

using namespace obc;
using namespace obc::native;

namespace {

const QString kFolder = QStringLiteral("/own-data");

struct Fixture {
    std::shared_ptr<MemoryAssetStore> store = std::make_shared<MemoryAssetStore>();
    Interpreter in;
    ClientContext client;

    Fixture()
    {
        store->addFolder(kFolder);
        in.setAssetStore(store);
    }
    QString run(const QString &command)
    {
        const Reply r = in.run(command, client);
        return r.wire(command);
    }
    QString newScene() { return run(QStringLiteral("SCENE NEW \"\" \"\"")).section(u'*', 1); }
    QString create(const QString &scene, const QString &name)
    {
        const QString c = run(QStringLiteral("%1*TREE CREATE TOP").arg(scene));
        run(QStringLiteral("%1*NAME SET %2").arg(c, name));
        return c;
    }
    // The handle of the container named `name` in a scene's tree.
    QString named(const QString &scene, const QString &name)
    {
        const QString tree = run(QStringLiteral("%1*TREE GET_EX 1 0 0 1").arg(scene));
        const QString h = QRegularExpression(QStringLiteral("\\{[\\d/]+ (\\d+) %1 ").arg(QRegularExpression::escape(name))).match(tree).captured(1);
        return h.isEmpty() ? QString() : u'#' + h;
    }
    // An image made here, stored as an image asset; its location for the commands.
    QString addImage(const QString &name, QRgb color)
    {
        QImage picture(16, 16, QImage::Format_RGBA8888);
        picture.fill(QColor::fromRgba(color)); // fill(uint) would take the value as raw RGBA8888 bytes
        auto item = importImageItem(in.runtime(), picture, name);
        if (!item)
            return {};
        item->id = codec::AssetId::createRandom();
        store->put(*item, kFolder);
        return item->id.toEngineString(true);
    }
};

void setDefaultEngine(const char *engine)
{
    // Where the engine reads it (the private XDG_CONFIG_HOME also on macOS / Windows).
    QSettings(obc::platform::userSettingsFormat(), QSettings::UserScope, QStringLiteral("Integra"), QStringLiteral("OBC Editor"))
        .setValue(QStringLiteral("native/config/SCENE_DEFAULTS/RENDERENGINE_VERSION"), QLatin1String(engine));
}

// One SET and the GET that must answer it.
struct Probe {
    QString location; // "<container name>*PROPERTY" or "*PROPERTY" for the scene
    QString set, get;
};

bool isError(const QString &reply)
{
    return reply.startsWith(QLatin1String("ERROR"));
}

} // namespace

class TestOwnData : public QObject
{
    Q_OBJECT

    // Builds the content every scenario uses; returns the probes to read back.
    QList<Probe> populate(Fixture &f, const QString &s, bool v4, QString *failure)
    {
        QList<Probe> probes;
        auto must = [&](const QString &command) {
            const QString r = f.run(command);
            if (isError(r) && failure->isEmpty())
                *failure = command + QStringLiteral(" -> ") + r;
            return r;
        };
        auto probe = [&](const QString &container, const QString &property, const QString &set, const QString &get) {
            const QString owner = container.isEmpty() ? s : f.named(s, container);
            must(QStringLiteral("%1*%2 SET %3").arg(owner, property, set));
            probes.append({container + u'*' + property, set, get});
        };

        // A rectangle with a transformation.
        const QString rect = f.create(s, QStringLiteral("rect"));
        must(rect + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"));
        probe(QStringLiteral("rect"), QStringLiteral("GEOM*width"), QStringLiteral("150"), QStringLiteral("150"));
        probe(QStringLiteral("rect"), QStringLiteral("TRANSFORMATION*POSITION"), QStringLiteral("10 20 30"), QStringLiteral("10.000000 20.000000 30.000000"));
        probe(QStringLiteral("rect"), QStringLiteral("TRANSFORMATION*ROTATION"), QStringLiteral("0 0 15"), QStringLiteral("0.000000 0.000000 15.000000"));
        probe(QStringLiteral("rect"), QStringLiteral("TRANSFORMATION*SCALING"), QStringLiteral("2 2 1"), QStringLiteral("2.000000 2.000000 1.000000"));

        // A text of the scene's engine.
        const QString text = f.create(s, QStringLiteral("text"));
        must(text + (v4 ? QStringLiteral("*GEOM SET BUILT_IN*GEOM*TEXT") : QStringLiteral("*GEOM SET BUILT_IN*GEOM*CLASSIC_TEXT")));
        // A classic text answers with the line feed it stores after the string.
        probe(QStringLiteral("text"), v4 ? QStringLiteral("GEOM*UTF8_TEXT") : QStringLiteral("GEOM*TEXT"), QStringLiteral("Own"),
              v4 ? QStringLiteral("Own") : QStringLiteral("Own\n"));
        probe(QStringLiteral("text"), QStringLiteral("TRANSFORMATION*POSITION"), QStringLiteral("-150 60 0"), QStringLiteral("-150.000000 60.000000 0.000000"));

        // Another geometry plugin, with a function plugin, a classic material and an alpha.
        const QString ball = f.create(s, QStringLiteral("ball"));
        must(ball + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Sphere"));
        must(ball + QStringLiteral("*FUNCTION SET BUILT_IN*FUNCTION*Coco"));
        probe(QStringLiteral("ball"), QStringLiteral("FUNCTION*Coco*number"), QStringLiteral("7"), QStringLiteral("7"));
        must(ball + QStringLiteral("*MATERIAL CREATE"));
        probe(QStringLiteral("ball"), QStringLiteral("MATERIAL*DIFFUSE"), QStringLiteral("1 0 0"), QStringLiteral("1.000000 0.000000 0.000000 1.000000"));
        probe(QStringLiteral("ball"), QStringLiteral("MATERIAL*SHININESS"), QStringLiteral("64"), QStringLiteral("64"));
        must(ball + QStringLiteral("*ALPHA SET ALPHA*ALPHA"));
        probe(QStringLiteral("ball"), QStringLiteral("ALPHA*ALPHA"), QStringLiteral("75"), QStringLiteral("75"));
        probe(QStringLiteral("ball"), QStringLiteral("TRANSFORMATION*POSITION"), QStringLiteral("150 -60 0"), QStringLiteral("150.000000 -60.000000 0.000000"));

        // A classic texture of an image made here.
        const QString textured = f.create(s, QStringLiteral("textured"));
        must(textured + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"));
        const QString image = f.addImage(QStringLiteral("own_green"), qRgba(0, 200, 0, 255));
        if (image.isEmpty() && failure->isEmpty())
            *failure = QStringLiteral("no image asset");
        must(QStringLiteral("%1*IMAGE SET %2").arg(textured, image));
        probe(QStringLiteral("textured"), QStringLiteral("TEXTURE*POSITION*X"), QStringLiteral("0.25"), QStringLiteral("0.25"));
        probe(QStringLiteral("textured"), QStringLiteral("TRANSFORMATION*POSITION"), QStringLiteral("-150 -60 0"), QStringLiteral("-150.000000 -60.000000 0.000000"));

        // The two lit material classes and a container light.
        const QString phong = f.create(s, QStringLiteral("phong"));
        must(phong + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Cube"));
        must(phong + QStringLiteral("*MATERIAL_DEFINITION CREATE RenderSystemMaterialPhong"));
        probe(QStringLiteral("phong"), QStringLiteral("MATERIAL_DEFINITION*DIFFUSE_COLOR"), QStringLiteral("0 0 1 1"), QStringLiteral("0.000000 0.000000 1.000000 1.000000"));
        probe(QStringLiteral("phong"), QStringLiteral("MATERIAL_DEFINITION*SHININESS"), QStringLiteral("77"), QStringLiteral("77"));
        const QString pbr = f.create(s, QStringLiteral("pbr"));
        must(pbr + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Sphere"));
        must(pbr + QStringLiteral("*MATERIAL_DEFINITION CREATE RenderSystemMaterialPBR"));
        probe(QStringLiteral("pbr"), QStringLiteral("MATERIAL_DEFINITION*BASE_COLOR"), QStringLiteral("1 0.5 0 1"), QStringLiteral("1.000000 0.500000 0.000000 1.000000"));
        probe(QStringLiteral("pbr"), QStringLiteral("MATERIAL_DEFINITION*ROUGHNESS_FACTOR"), QStringLiteral("0.5"), QStringLiteral("0.5"));
        const QString lamp = f.create(s, QStringLiteral("lamp"));
        must(lamp + QStringLiteral("*LIGHT CREATE PointLight"));
        probe(QStringLiteral("lamp"), QStringLiteral("LIGHT*COLOR"), QStringLiteral("1 0.5 0"), QStringLiteral("1.000000 0.500000 0.000000 1.000000"));
        probe(QStringLiteral("lamp"), QStringLiteral("LIGHT*INTENSITY"), QStringLiteral("3.5"), QStringLiteral("3.5"));

        // A container script.
        const QString scripted = f.create(s, QStringLiteral("scripted"));
        must(scripted + QStringLiteral("*SCRIPT SET SCRIPT*SCRIPT"));
        must(scripted + QStringLiteral("*SCRIPT*PLUGIN*SOURCE_CODE SET \"sub OnInit()\nend sub\n\""));

        // Scene-level objects.
        probe({}, QStringLiteral("CAMERA1*POSITION"), QStringLiteral("0 0 800"), QStringLiteral("0.000000 0.000000 800.000000"));
        probe({}, QStringLiteral("LIGHT1*POSITION"), QStringLiteral("100 200 300"), QStringLiteral("100.000000 200.000000 300.000000"));
        probe({}, QStringLiteral("BACKGROUND*COLOR*COLOR"), QStringLiteral("0 0 0.5"), QStringLiteral("0.000000 0.000000 0.500000 1.000000"));
        probe({}, QStringLiteral("CAMERA_NEAR"), QStringLiteral("10"), QStringLiteral("10"));
        probe({}, QStringLiteral("GLOBALS*BLOOM*INTENSITY"), QStringLiteral("3.5"), QStringLiteral("3.5"));

        // A director with an alpha channel and a position channel of two keys each. The channels
        // are created in tree order (ball is above rect): a scene keeps no actor order, a loaded
        // one lists its actors in tree order (VR§5.3), so only then is the stage the same after
        // the round trip.
        must(s + QStringLiteral("*STAGE ADD Main"));
        const QString fade = must(ball + QStringLiteral("*ALPHA CREATE_ANIMATION_CHANNEL ALPHA Main"));
        if (!fade.startsWith(u'#') && failure->isEmpty())
            *failure = QStringLiteral("no alpha channel: ") + fade;
        must(fade + QStringLiteral(" ADD_VALUE 0 75"));
        must(fade + QStringLiteral(" ADD_VALUE 2 25"));
        const QString channel = must(rect + QStringLiteral("*TRANSFORMATION CREATE_ANIMATION_CHANNEL POSITION Main"));
        if (!channel.startsWith(u'#') && failure->isEmpty())
            *failure = QStringLiteral("no position channel: ") + channel;
        must(channel + QStringLiteral(" ADD_VALUE 0 10 20 30"));
        must(channel + QStringLiteral(" ADD_VALUE 1 110 20 30"));
        return probes;
    }

    QString readBack(Fixture &f, const QString &s, const QList<Probe> &probes)
    {
        for (const Probe &p : probes) {
            const QString container = p.location.section(u'*', 0, 0), property = p.location.section(u'*', 1);
            const QString owner = container.isEmpty() ? s : f.named(s, container);
            if (owner.isEmpty())
                return QStringLiteral("container %1 not found").arg(container);
            const QString got = f.run(QStringLiteral("%1*%2 GET").arg(owner, property));
            if (got != p.get)
                return QStringLiteral("%1 GET: \"%2\", expected \"%3\"").arg(p.location, got, p.get);
        }
        return {};
    }

    // The stage of a scene as its commands describe it: the directors and the rows of every
    // channel, with the handles blanked.
    QString stageText(Fixture &f, const QString &s)
    {
        const QString directors = f.run(s + QStringLiteral("*STAGE GET_ALL_DIRECTORS"));
        QString rows = f.run(s + QStringLiteral("*STAGE GET ALL"));
        rows.replace(QRegularExpression(QStringLiteral("#\\d+")), QStringLiteral("#"));
        return QString(directors).replace(QRegularExpression(QStringLiteral("#\\d+")), QStringLiteral("#")) + u'\n' + rows;
    }

    void roundTrip(bool v4)
    {
        setDefaultEngine(v4 ? "V4" : "V3");
        Fixture f;
        const QString s = f.newScene();
        QVERIFY2(s.startsWith(u'#'), qPrintable(s));
        QCOMPARE(f.run(s + QStringLiteral("*RENDERENGINE_VERSION GET")), v4 ? QStringLiteral("V4") : QStringLiteral("V3"));
        // A new scene: no container, 16 cameras, 8 lights, the hidden root director.
        QCOMPARE(f.run(s + QStringLiteral("*TREE GET_EX 1 0 0 1")).trimmed(), QString());
        QVERIFY(!isError(f.run(s + QStringLiteral("*CAMERA16*POSITION GET"))));
        QVERIFY(!isError(f.run(s + QStringLiteral("*LIGHT8*POSITION GET"))));
        QCOMPARE(f.run(QStringLiteral("SCENE IS_CHANGED %1").arg(s)), QStringLiteral("0"));

        QString failure;
        const QList<Probe> probes = populate(f, s, v4, &failure);
        QVERIFY2(failure.isEmpty(), qPrintable(failure));
        QVERIFY(probes.size() > 20);
        const QString before = readBack(f, s, probes);
        QVERIFY2(before.isEmpty(), qPrintable(before));
        QVERIFY(f.run(f.named(s, QStringLiteral("scripted")) + QStringLiteral("*SCRIPT*PLUGIN*SOURCE_CODE GET")).contains(QLatin1String("OnInit")));
        const QString stage = stageText(f, s);
        QVERIFY2(stage.contains(QLatin1String("Main")) && stage.contains(QLatin1String("Position")) && stage.contains(QLatin1String("Alpha")),
                 qPrintable(stage));
        const QString keyLocation = QStringLiteral("*TRANSFORMATION*ANIMATION*CHANNEL*$Main$Position*KEYN*1*DATA GET");
        const QString key = f.run(f.named(s, QStringLiteral("rect")) + keyLocation);
        QVERIFY2(key.contains(QLatin1String("CKeyframePos")) && key.contains(QLatin1String("110.000000 20.000000 30.000000")), qPrintable(key));

        // Save to the store, close, load again: the same values.
        const QString uuid = f.run(QStringLiteral("SCENE SAVE_AS \"%1\" \"%2/own_%3\"").arg(s, kFolder, v4 ? QStringLiteral("v4") : QStringLiteral("v3")));
        QVERIFY2(uuid.startsWith(u'<'), qPrintable(uuid));
        QVERIFY(!isError(f.run(QStringLiteral("SCENE CLOSE \"%1\" DEFAULT").arg(s))));
        QVERIFY(isError(f.run(s + QStringLiteral("*RENDERENGINE_VERSION GET"))));
        const QString l = f.run(QStringLiteral("SCENE LOAD \"%1\" -1").arg(uuid));
        QVERIFY2(l.startsWith(u'#'), qPrintable(l));
        QCOMPARE(f.run(l + QStringLiteral("*RENDERENGINE_VERSION GET")), v4 ? QStringLiteral("V4") : QStringLiteral("V3"));
        const QString after = readBack(f, l, probes);
        QVERIFY2(after.isEmpty(), qPrintable(after));
        QVERIFY(f.run(f.named(l, QStringLiteral("scripted")) + QStringLiteral("*SCRIPT*PLUGIN*SOURCE_CODE GET")).contains(QLatin1String("OnInit")));
        QCOMPARE(stageText(f, l), stage);
        QCOMPARE(f.run(f.named(l, QStringLiteral("rect")) + keyLocation), key);
        // The animation runs: half way between the two keys of the position channel.
        const QString director = QRegularExpression(QStringLiteral("\\{(#\\d+) \\d+ Main\\}")).match(f.run(l + QStringLiteral("*STAGE GET_ALL_DIRECTORS"))).captured(1);
        QVERIFY(!director.isEmpty());
        f.run(director + QStringLiteral(" SHOW 0.5"));
        QCOMPARE(f.run(f.named(l, QStringLiteral("rect")) + QStringLiteral("*TRANSFORMATION*POSITION GET")), QStringLiteral("60.000000 20.000000 30.000000"));
        f.run(director + QStringLiteral(" SHOW 0"));
        QCOMPARE(f.run(f.named(l, QStringLiteral("ball")) + QStringLiteral("*FUNCTION GET")), QStringLiteral("FUNCTION*Coco"));
        QCOMPARE(f.run(f.named(l, QStringLiteral("phong")) + QStringLiteral("*MATERIAL_DEFINITION*OBJECT_TYPE GET")), QStringLiteral("RenderSystemMaterialPhong"));
        QCOMPARE(f.run(f.named(l, QStringLiteral("pbr")) + QStringLiteral("*MATERIAL_DEFINITION*OBJECT_TYPE GET")), QStringLiteral("RenderSystemMaterialPBR"));

        // The stored file names OBC as its writer and keeps the unit layout of a scene.
        bool okId = false;
        const auto *file = f.store->file(codec::AssetId::parse(uuid, &okId));
        QVERIFY(okId && file);
        const auto version = codec::VersionUnit::parse(file->item.unit("VERSION")->bytes);
        QVERIFY(version);
        QVERIFY2(version->xml.contains("<app><name>obc</name>") && version->xml.count("<name>") == 1, version->xml.constData());
        QVERIFY(!version->notes.isEmpty() && version->notes.first().text.startsWith("app=obc;"));
        for (const char *unit : {"IconSmall", "Icon", "IconLarge", "Data", "Dependencies", "TransparentIcon", "VERSION"})
            QVERIFY2(file->item.unit(unit), unit);
        QCOMPARE(file->item.references.size(), 1); // the texture's image

        // A frame of the loaded scene is not blank.
        if (!m_renderer)
            QSKIP("no QRhi backend: the frame is not rendered");
        std::shared_ptr<ViewFeed> feed = f.in.viewFeed(1);
        f.run(QStringLiteral("EDITOR*1*MAIN_LAYER SET_OBJECT \"%1\" USE_CONFIG_VALUE").arg(l));
        f.in.runtime().publish();
        std::shared_ptr<const SceneSource> source;
        for (const ViewDelta &x : feed->take())
            if (x.kind == ViewDelta::Structure && x.source)
                source = x.source;
        QVERIFY(source);
        SceneMirror mirror(source, nullptr);
        QVERIFY2(mirror.isValid(), qPrintable(mirror.error()));
        render::EvalOptions eo;
        eo.animate = false;
        const render::EvaluatedScene scene = render::SceneEvaluator::evaluate(mirror.live(), eo);
        QVERIFY2(scene.items.size() >= 4, qPrintable(QString::number(scene.items.size())));
        render::RenderOptions options;
        options.size = QSize(480, 270);
        const render::RenderResult frame = m_renderer->render(scene, options);
        QVERIFY2(frame.ok, qPrintable(frame.error));
        QCOMPARE(frame.image.size(), options.size);
        // Not one colour: the background and at least a few hundred pixels of something else.
        const QRgb corner = frame.image.pixel(0, 0);
        int different = 0;
        QSet<QRgb> colours;
        for (int y = 0; y < frame.image.height(); ++y)
            for (int x = 0; x < frame.image.width(); ++x) {
                const QRgb px = frame.image.pixel(x, y);
                different += px != corner;
                if (colours.size() < 64)
                    colours.insert(px);
            }
        QVERIFY2(different > 500, qPrintable(QStringLiteral("%1 pixels differ from the background").arg(different)));
        QVERIFY(colours.size() > 3);
    }

    std::unique_ptr<render::OffscreenRenderer> m_renderer;

private slots:
    void initTestCase()
    {
#ifdef OBC_ENGINE_DATA
        QSKIP("built with the engine-recorded data (OBC_ENGINE_DATA): the own data is not compiled in");
#endif
        QString error;
        m_renderer = render::OffscreenRenderer::create(render::OffscreenRenderer::Backend::Auto, &error);
        if (!m_renderer)
            qInfo("no QRhi backend (%s): frames are not rendered", qPrintable(error));
    }

    void cleanupTestCase() { m_renderer.reset(); }

    // The templates exist and every parts container the commands ask for resolves, with the
    // object that command copies from it.
    void templates()
    {
        const Templates t;
        QVERIFY2(t.isValid(), qPrintable(t.error()));
        for (bool v4 : {true, false}) {
            const codec::AssetItem &scene = t.scene(v4);
            QCOMPARE(int(scene.type), 48);
            const codec::AssetUnit *data = scene.unit("Data");
            QVERIFY(data);
            const codec::ParseResult parsed = codec::ElementStream::parse(data->decoded().raw);
            QVERIFY2(parsed.ok, qPrintable(parsed.error));
            const codec::Element *doc = parsed.root.child(0x0690);
            QVERIFY(doc);
            QCOMPARE(el::getU32(el::tableValue(doc, 11)), v4 ? 4u : 3u);
            // The stream is well formed: serializing the parsed tree gives the same bytes.
            QCOMPARE(codec::ElementStream::serialize(parsed.root), data->decoded().raw);
            const auto version = codec::VersionUnit::parse(scene.unit("VERSION")->bytes);
            QVERIFY(version && version->xml.contains("<name>obc</name>"));
        }
        struct Part {
            const char *parts, *container;
            std::initializer_list<quint16> path; // the element a command copies from it
        };
        const Part parts[] = {
            {"parts_v4", "rect", {0x030D, 0x030D, 0x0581, 0x0500, 0x0524}},
            {"parts_v4", "rect", {0x07B0, 0x07B0, 0x0223, 0x02A0}},
            {"parts_v4", "rect", {0x030D, 0x030D, 0x0581, 0x0500, 0x0524, 0x0223, 0x02A0}},
            {"parts_v4", "text", {0x030D, 0x030D, 0x0581, 0x0500, 0x20F3}},
            {"parts_v4", "func", {0x030C, 0x04E0, 0x04E1, 0x0001, 0x04E1}},
            {"parts_v4", "script_kid", {0x0700, 0x0700, 0x0704, 0x0704, 0x0702}},
            {"parts_v4", "builtins", {0x0302, 0x0220, 0x0223, 0x02A0}},
            {"parts_v4", "builtins", {0x0311, 0x05A0}},
            {"parts_v4", "light", {}},
            {"parts_v4", "phong_img", {}},
            {"parts_v4", "pbr", {}},
            {"parts_v3", "tex", {0x0314, 0x0600}},
            {"parts_v3", "ctext", {0x030D, 0x030D, 0x0581, 0x0500, 0x0550, 0x056E}},
            {"parts_v3", "ctext", {0x0302, 0x0220, 0x0226}},
            {"parts_v3", "ctext", {0x0308, 0x0460}},
            {"parts_v3b", "tex", {0x0322, 0x0770, 0x078B, 0x0004}},
            {"parts_ext", "obc_vsi_ext", {0x030A, 0x0470, 0x0479}},
        };
        for (const Part &p : parts) {
            const QByteArray what = QByteArray(p.parts) + '/' + p.container;
            QVERIFY2(t.parts(QString::fromLatin1(p.parts)), what.constData());
            const codec::Element *c = t.partsContainer(QString::fromLatin1(p.parts), QString::fromLatin1(p.container));
            QVERIFY2(c, what.constData());
            QCOMPARE(c->id, quint16(0x0300));
            QVERIFY2(el::path(c, p.path), what.constData());
        }
        // The slot objects: light (slot 3), Phong and PBR (slot 1) with their class ids.
        QCOMPARE(el::slotClass(el::tableValue(t.partsContainer(QStringLiteral("parts_v4"), QStringLiteral("light")), 3)), 0x0121u);
        QCOMPARE(el::slotClass(el::tableValue(t.partsContainer(QStringLiteral("parts_v4"), QStringLiteral("phong_img")), 1)), 0x0153u);
        QCOMPARE(el::slotClass(el::tableValue(t.partsContainer(QStringLiteral("parts_v4"), QStringLiteral("pbr")), 1)), 0x0116u);
        // The director "Main" with an event, the template of new directors and events.
        const codec::Element *root = t.partsRoot(QStringLiteral("parts_v4"));
        QVERIFY(root);
        bool main = false;
        if (const codec::Element *list = root->path({0x0690, 0x0740, 0x0740, 0x0744}))
            for (const codec::Element &e : list->children)
                if (e.id == 0x042F && el::getString(e.path({0x0429, 0x0422})) == QLatin1String("Main"))
                    main = e.path({0x0429, 0x042A, 0x02CE, 0x02AE, 0x05B7}) != nullptr;
        QVERIFY(main);
        // The asset layouts.
        for (const char *unit : {"IconSmall", "Icon", "IconLarge", "Data", "Original", "Dependencies", "VERSION"})
            QVERIFY2(t.image().unit(unit), unit);
        for (const char *unit : {"IconSmall", "Icon", "IconLarge", "Data", "VERSION"})
            QVERIFY2(t.material().unit(unit), unit);
        const codec::ParseResult material = codec::ElementStream::parse(t.material().unit("Data")->decoded().raw);
        QVERIFY(material.ok && material.root.child(0x0600));
    }

    // The catalogue lists the plugin modules with their parameters and the built-in classes.
    void catalogue()
    {
        Fixture f;
        const Catalog &cat = f.in.catalog();
        QVERIFY2(cat.isValid(), qPrintable(cat.error()));
        for (const char *id : {"BUILT_IN*GEOM*Rectangle", "BUILT_IN*GEOM*Cube", "BUILT_IN*GEOM*Sphere", "BUILT_IN*FUNCTION*Coco",
                               "BUILT_IN*FUNCTION*Autofollow", "BUILT_IN*SHADER*SoftMask"}) {
            const PluginClass *p = cat.plugin(QString::fromLatin1(id));
            QVERIFY2(p, id);
            QVERIFY2(!p->parameterError && !p->params.isEmpty(), id);
            QCOMPARE(p->guiType, QStringLiteral("PLUGIN_GUI_TYPE_GENERATED"));
            QVERIFY2(!p->displayName.isEmpty(), id);
        }
        const PluginClass *rectangle = cat.plugin(QStringLiteral("GEOM"), QStringLiteral("Rectangle"));
        QVERIFY(rectangle);
        const auto width = std::find_if(rectangle->params.cbegin(), rectangle->params.cend(), [](const ParamDescriptor &d) { return d.name == QLatin1String("width"); });
        QVERIFY(width != rectangle->params.cend());
        QCOMPARE(width->type, QStringLiteral("FLOAT"));
        QCOMPARE(width->def, 100.0);
        // Built-in classes: no descriptor, as a class without one answers.
        for (const char *id : {"BUILT_IN*GEOM*TEXT", "BUILT_IN*GEOM*CLASSIC_TEXT", "BUILT_IN*GEOM*RECT", "BUILT_IN*IMAGE*LIVE1", "BUILT_IN*IMAGE*CLIP32",
                               "BUILT_IN*IMAGE*GFX1", "BUILT_IN*IMAGE*IMAGECHANNEL32"}) {
            const PluginClass *p = cat.plugin(QString::fromLatin1(id));
            QVERIFY2(p, id);
            QVERIFY2(p->parameterError, id);
        }
        QVERIFY(!cat.plugin(QStringLiteral("BUILT_IN*GEOM*NoSuchPlugin")));
        // Many classes, every one with an id of three steps (BUILT_IN*<KIND>*<Name>).
        QVERIFY2(cat.ids().size() > 300, qPrintable(QString::number(cat.ids().size())));
        for (const QString &id : cat.ids())
            QVERIFY2(id.startsWith(QLatin1String("BUILT_IN*")) && id.count(u'*') >= 2, qPrintable(id));

        // The replies of the catalogue commands.
        const QString mocked = f.run(QStringLiteral("MAIN GET_MOCKED_PLUGINS"));
        for (const char *entry : {"{ALPHA \"Alpha\" \"\" { V3 V4} 1}", "{MATERIAL_DEFINITION*RenderSystemMaterialPBR \"PBRMaterial\" \"MATERIAL_DEFINITION\" { V4} 1}",
                                  "{BUILT_IN*GEOM*TEXT \"Text\" \"GEOM\" { V4} 1}", "{LIGHT \"Light\" \"\" { V4} 1}"})
            QVERIFY2(mocked.contains(QLatin1String(entry)), entry);
        const QString geometries = f.run(QStringLiteral("GEOM GET_BUILT_IN_GROUPS NO_VIP_NAME INCLUDE_DISPLAY_NAME"));
        QVERIFY2(geometries.contains(QLatin1String("{ BUILT_IN*GEOM*Rectangle {Default} {Rectangle} {}}")), qPrintable(geometries.left(400)));
        QVERIFY(geometries.contains(QLatin1String("{BUILT_IN*GEOM*TEXT {Default} {} {V4}}")));
        const QString functions = f.run(QStringLiteral("FUNCTION GET_BUILT_IN_GROUPS PLUGINTYPE_CONTAINER NO_VIP_NAME INCLUDE_DISPLAY_NAME"));
        QVERIFY(functions.contains(QLatin1String("{ BUILT_IN*FUNCTION*Coco {")));
        QVERIFY(f.run(QStringLiteral("FUNCTION GET_BUILT_IN_GROUPS PLUGINTYPE_SCENE NO_VIP_NAME INCLUDE_DISPLAY_NAME")).contains(QLatin1String("BUILT_IN*FUNCTION*")));
        QVERIFY(f.run(QStringLiteral("SHADER GET_BUILT_IN_GROUPS PLUGINTYPE_SHADER NO_VIP_NAME INCLUDE_DISPLAY_NAME")).contains(QLatin1String("BUILT_IN*SHADER*SoftMask")));
        // The renderer shaders of the loaded modules, in the Viz form (PRT§0).
        QCOMPARE(f.run(QStringLiteral("RENDERER_SHADER_PLUGIN GET_BUILT_IN_GROUPS PLUGINTYPE_SHADER NO_VIP_NAME INCLUDE_DISPLAY_NAME")),
                 QStringLiteral("{ BUILT_IN*RENDERER_SHADER*ParticleSystem {Material} {Particle System} {V4}}"));
        QVERIFY(f.run(QStringLiteral("IMAGE GET_BUILT_IN_GROUPS")).contains(QLatin1String("{BUILT_IN*IMAGE*LIVE1 {Live Channels} {}}")));
        const QString descriptor = f.run(QStringLiteral("BUILT_IN*GEOM*Rectangle*PARAMETER GET_WITH_ESCAPED_CHARS"));
        QVERIFY2(descriptor.contains(QLatin1String("{ \"width\" \"Width\" FLOAT 100.000000 0.000000 100000.000000 }")), qPrintable(descriptor));
        QCOMPARE(f.run(QStringLiteral("BUILT_IN*GEOM*Rectangle*DISPLAY_NAME GET")), QStringLiteral("Rectangle"));
        QCOMPARE(f.run(QStringLiteral("BUILT_IN*GEOM*Rectangle*GUI_TYPE GET")), QStringLiteral("PLUGIN_GUI_TYPE_GENERATED"));
        QVERIFY(isError(f.run(QStringLiteral("BUILT_IN*GEOM*TEXT*GUI_TYPE GET"))));
    }

    void sceneV4() { roundTrip(true); }
    void sceneV3() { roundTrip(false); }

    // A save draws the scene's icons with the host's renderer: IconLarge the frame, Icon and
    // IconSmall the frame between grey bars, TransparentIcon the frame with its key.
    void sceneIcons()
    {
        Fixture fx;
        QSize asked;
        fx.in.setSceneFrameRenderer([&asked](Scene &, QSize size) {
            asked = size;
            QImage frame(size, QImage::Format_RGBA8888);
            frame.fill(QColor(200, 40, 40, 255));
            for (int y = 0; y < size.height(); ++y)
                for (int x = 0; x < size.width() / 2; ++x)
                    frame.setPixelColor(x, y, QColor(0, 0, 0, 0)); // the left half is clear
            return frame;
        });
        const QString s = fx.newScene();
        const QString uuid = fx.run(QStringLiteral("SCENE SAVE_AS \"%1\" \"%2/own_icons\"").arg(s, kFolder));
        QCOMPARE(asked, QSize(640, 360));
        bool okId = false;
        const auto *file = fx.store->file(codec::AssetId::parse(uuid, &okId));
        QVERIFY(okId && file);
        const auto large = thumbs::storedIcon(file->item, QByteArrayLiteral("IconLarge"));
        QVERIFY(large);
        QCOMPARE(large->size(), QSize(640, 360));
        QVERIFY(qRed(large->pixel(480, 180)) > 170 && qGreen(large->pixel(480, 180)) < 80);
        QVERIFY(qRed(large->pixel(100, 180)) < 30);
        const auto icon = thumbs::storedIcon(file->item, QByteArrayLiteral("Icon"));
        QVERIFY(icon);
        QCOMPARE(icon->size(), QSize(153, 115));
        QVERIFY(qRed(icon->pixel(76, 3)) > 180 && qBlue(icon->pixel(76, 3)) > 190);     // the bar above the picture
        QVERIFY(qRed(icon->pixel(120, 57)) > 170 && qBlue(icon->pixel(120, 57)) < 80); // the picture
        const auto small = thumbs::storedIcon(file->item, QByteArrayLiteral("IconSmall"));
        QVERIFY(small);
        QCOMPARE(small->size(), QSize(64, 64));
        const codec::AssetUnit *t = file->item.unit("TransparentIcon");
        QVERIFY(t);
        const codec::ParseResult pr = codec::ElementStream::parse(t->decoded().raw);
        QVERIFY(pr.ok);
        const auto transparent = codec::TransparentIcon::decode(pr.root);
        QVERIFY(transparent && transparent->pixels.size() == 640 * 360 * 4);
        const auto px = [&](int x, int y) { return reinterpret_cast<const uchar *>(transparent->pixels.constData()) + (y * 640 + x) * 4; };
        QCOMPARE(int(px(100, 180)[3]), 0);
        QCOMPARE(int(px(480, 180)[0]), 200);
        QCOMPARE(int(px(480, 180)[3]), 255);
        // Without a renderer the stored icons stay as they are.
        fx.in.setSceneFrameRenderer({});
        const QString again = fx.run(QStringLiteral("SCENE SAVE_AS \"%1\" \"%2/own_icons2\"").arg(s, kFolder));
        const auto *file2 = fx.store->file(codec::AssetId::parse(again, &okId));
        QVERIFY(okId && file2 && file2->item.unit("IconLarge"));
    }

    // The Modern Particle System's `texture`: an image asset set on the material's plugin (the
    // editor's image slot) reaches the drawn particle set, also when it was not loaded with the scene.
    void particleTexture()
    {
        setDefaultEngine("V4");
        Fixture fx;
        const QString s = fx.newScene();
        Scene *scene = fx.in.runtime().scene(Handle(s.mid(1).toInt()));
        QVERIFY(scene);
        const QString c = fx.create(s, QStringLiteral("particles"));
        if (!fx.run(c + QStringLiteral("*RENDERER_SHADER_PLUGIN SET BUILT_IN*RENDERER_SHADER*ParticleSystem")).isEmpty())
            QSKIP("the ParticleSystem plugin is not loaded");
        const QString slot = c + QStringLiteral("*MATERIAL_DEFINITION*RENDERER_SHADER_PLUGIN*texture");
        auto drawnImage = [&] {
            SceneMirror &m = fx.in.runtime().mirror(*scene);
            render::LiveScene &live = m.live();
            if (live.iconParticles(25) == 0)
                return QImage();
            const render::LiveNode *n = m.node(Handle(c.mid(1).toInt()));
            const auto set = n ? live.particleSet(*n) : nullptr;
            return set ? set->image : QImage();
        };
        QVERIFY(drawnImage().isNull()); // no texture: white quads
        const QString red = fx.addImage(QStringLiteral("own_particle_red"), qRgba(250, 10, 10, 255));
        QCOMPARE(fx.run(QStringLiteral("%1 SET %2").arg(slot, red)), QString());
        QCOMPARE(fx.run(slot + QStringLiteral(" GET")), red);
        QImage img = drawnImage();
        QVERIFY2(!img.isNull(), "the particles have no texture");
        QCOMPARE(QColor(img.pixel(8, 8)).red(), 250);
        // Another image replaces it; an empty value removes it.
        const QString blue = fx.addImage(QStringLiteral("own_particle_blue"), qRgba(10, 10, 250, 255));
        QCOMPARE(fx.run(QStringLiteral("%1 SET %2").arg(slot, blue)), QString());
        img = drawnImage();
        QVERIFY(!img.isNull());
        QCOMPARE(QColor(img.pixel(8, 8)).blue(), 250);
        // A save keeps the image in the scene's reference list (as the uuid text names it); the loaded
        // scene draws it again.
        const QString uuid = fx.run(QStringLiteral("SCENE SAVE_AS \"%1\" \"%2/own_particle_scene\"").arg(s, kFolder));
        bool okId = false;
        const MemoryAssetStore::File *saved = fx.store->file(codec::AssetId::parse(uuid, &okId));
        QVERIFY2(okId && saved, qPrintable(uuid));
        bool referenced = false;
        for (const codec::AssetItem::Reference &r : saved->item.references)
            referenced = referenced || r.id.toEngineString(true) == blue;
        QVERIFY(referenced);
        const QString l = fx.run(QStringLiteral("SCENE LOAD \"%1\" -1").arg(uuid));
        QVERIFY2(l.startsWith(u'#'), qPrintable(l));
        {
            Scene *loaded = fx.in.runtime().scene(Handle(l.mid(1).toInt()));
            QVERIFY(loaded);
            const QString lc = fx.named(l, QStringLiteral("particles"));
            QCOMPARE(fx.run(lc + QStringLiteral("*MATERIAL_DEFINITION*RENDERER_SHADER_PLUGIN*texture GET")), blue);
            SceneMirror &m = fx.in.runtime().mirror(*loaded);
            QVERIFY(m.live().iconParticles(25) > 0);
            const render::LiveNode *n = m.node(Handle(lc.mid(1).toInt()));
            const auto set = n ? m.live().particleSet(*n) : nullptr;
            QVERIFY2(set && !set->image.isNull(), "the loaded scene's particles have no texture");
        }
        QCOMPARE(fx.run(slot + QStringLiteral(" SET")), QString());
        QVERIFY(drawnImage().isNull());
    }

    // The scene's environment image: set, read back, seen by the renderer's copy of the scene,
    // kept by a save, and cleared.
    void environmentMap()
    {
        setDefaultEngine("V4");
        Fixture fx;
        const QString s = fx.newScene();
        Scene *scene = fx.in.runtime().scene(Handle(s.mid(1).toInt()));
        QVERIFY(scene);
        const QString map = s + QStringLiteral("*ENVIRONMENT_MAP");
        QCOMPARE(fx.run(map + QStringLiteral(" GET")), QString());
        SceneMirror &before = fx.in.runtime().mirror(*scene);
        QVERIFY(!before.document().globals.environmentMapRef.present());
        const QString image = fx.addImage(QStringLiteral("own_env"), qRgba(40, 80, 200, 255));
        QVERIFY(!image.isEmpty());
        QCOMPARE(fx.run(QStringLiteral("%1 SET %2").arg(map, image)), QString());
        QVERIFY2(fx.run(map + QStringLiteral(" GET")).startsWith(QLatin1String("TEXTURE_IMAGE*#")), qPrintable(fx.run(map + QStringLiteral(" GET"))));
        const codec::SceneDocument &doc = fx.in.runtime().mirror(*scene).document();
        QVERIFY(doc.globals.environmentMapRef.present());
        QVERIFY(int(doc.globals.environmentMapRef.value) < doc.references.size());
        QCOMPARE(doc.references[int(doc.globals.environmentMapRef.value)].toEngineString(true), image);
        // The other environment settings are untouched.
        QCOMPARE(fx.run(map + QStringLiteral("*USE_DEFAULT GET")), QStringLiteral("1"));
        // A saved scene keeps the image.
        const QString uuid = fx.run(QStringLiteral("SCENE SAVE_AS \"%1\" \"%2/own_env_scene\"").arg(s, kFolder));
        const QString l = fx.run(QStringLiteral("SCENE LOAD \"%1\" -1").arg(uuid));
        QVERIFY2(l.startsWith(u'#'), qPrintable(l));
        QVERIFY(fx.run(l + QStringLiteral("*ENVIRONMENT_MAP GET")).startsWith(QLatin1String("TEXTURE_IMAGE*#")));
        // Cleared.
        QCOMPARE(fx.run(map + QStringLiteral(" SET \"\"")), QString());
        QCOMPARE(fx.run(map + QStringLiteral(" GET")), QString());
        QVERIFY(!fx.in.runtime().mirror(*scene).document().globals.environmentMapRef.present());
        QVERIFY(fx.run(map + QStringLiteral(" SET nothing")).contains(QLatin1String("ERROR")));
    }

    // The scene tree's drags: a property icon dropped on another container duplicates the
    // property with its settings (`#dst*X SET #src*X`), and a container dragged with Ctrl is
    // duplicated with everything on it (`TREE COPY`). The copies are independent of the source.
    //
    // Not exercised here: GLOBAL_ILLUM_SETTINGS (its CREATE makes nothing with OBC's own
    // templates, and the editor does not show the property) and a subscene with a scene
    // reference (the placeholder is copied; a reference is the same slot value).
    void copyPropertiesAndContainers_data()
    {
        QTest::addColumn<bool>("v4");
        QTest::newRow("V3") << false;
        QTest::newRow("V4") << true;
    }
    void copyPropertiesAndContainers()
    {
        QFETCH(bool, v4);
        setDefaultEngine(v4 ? "V4" : "V3");
        Fixture fx;
        QString s = fx.newScene();
        auto run = [&](const QString &c) { return fx.run(c); };
// A command that must not fail: the test stops at the first error.
#define MUST(command) \
    do { \
        const QString c_ = (command); \
        const QString r_ = fx.run(c_); \
        QVERIFY2(!isError(r_), qPrintable(c_ + QStringLiteral(" -> ") + r_)); \
    } while (false)
        // Two sources: a container is a mask source or a mask target, and holds a geometry or
        // a subscene. The target starts with properties of its own, which the copies replace.
        const QString src = fx.create(s, QStringLiteral("src"));
        const QString src2 = fx.create(s, QStringLiteral("src2"));
        const QString dst = fx.create(s, QStringLiteral("dst"));
        const QString image = fx.addImage(QStringLiteral("copy_image"), qRgba(0, 0, 200, 255));
        QVERIFY(!image.isEmpty());
        struct Field {
            QString name, value, other; // GET location; a non-default value and another one ("": read only)
            bool saved = true;          // false: the value is not written to the scene file
        };
        struct Prop {
            int from; // 0: src, 1: src2
            QString path;
            QStringList add; // the commands that make it, after "#c*"
            QList<Field> fields;
        };
        const QString source1 = QStringLiteral("\"sub OnInit()\nend sub\n\""), source2 = QStringLiteral("\"sub OnInit()\ndim i as integer\nend sub\n\"");
        const QList<Prop> props = {
            {0, "GEOM", {"GEOM SET BUILT_IN*GEOM*Rectangle"}, {{"GEOM*width", "321", "100"}, {"GEOM*height", "45", "46"}}},
            {0, "FUNCTION*Coco", {"FUNCTION SET BUILT_IN*FUNCTION*Coco"}, {{"FUNCTION*Coco*number", "7", "9"}}},
            {0, "FUNCTION*ControlText", {"FUNCTION SET BUILT_IN*FUNCTION*ControlText"}, {{"FUNCTION*ControlText*input", "abc", "def"}}},
            {0, "MATERIAL", {"MATERIAL CREATE"}, {{"MATERIAL*SHININESS", "64", "12"}, {"MATERIAL*DIFFUSE", "1 0 0", "0 1 0"}}},
            {0, "TEXTURE", {"IMAGE SET " + image}, {{"TEXTURE*POSITION*X", "0.25", "0.5"}, {"TEXTURE*IMAGE", "", ""}}},
            {0, "ALPHA", {"ALPHA SET ALPHA*ALPHA"}, {{"ALPHA*ALPHA", "40", "60"}}},
            {0, "KEY", {"KEY SET KEY*KEY"}, {{"KEY*DRAW_RGB", "0", "1"}}},
            {0, "EXPERT", {"EXPERT SET EXPERT*EXPERT"}, {{"EXPERT*WIREFRAME", "1", "0"}}},
            {0, "EXTRUSION", {"EXTRUSION SET EXTRUSION*EXTRUSION"}, {{"EXTRUSION*PATH*DEPTH", "33", "12"}}},
            {0, "MASK_SOURCE", {"MASK_SOURCE SET MASK_SOURCE*MASK_SOURCE"}, {{"MASK_SOURCE*LAYER", "3", "2"}}},
            {1, "MASK_TARGET", {"MASK_TARGET SET MASK_TARGET*MASK_TARGET"}, {{"MASK_TARGET*LAYER", "3", "2"}}},
            {0, "SHADOW_CASTER", {"SHADOW_CASTER SET SHADOW_CASTER*SHADOW_CASTER"}, {{"SHADOW_CASTER*ALPHA", "55", "20"}}},
            {0, "SHADOW_RECEIVER", {"SHADOW_RECEIVER SET SHADOW_RECEIVER*SHADOW_RECEIVER"}, {{"SHADOW_RECEIVER*ALPHA", "55", "20"}}},
            {0, "GLOW", {"GLOW SET GLOW*GLOW"}, {{"GLOW*STRENGTH", "3", "2"}}},
            {0, "CLIPPER_TARGET", {"CLIPPER_TARGET SET CLIPPER_TARGET*CLIPPER_TARGET"}, {{"CLIPPER_TARGET*PLANES", "5", "3"}}},
            {0, "LOOK_AT", {"LOOK_AT SET LOOK_AT*LOOK_AT"}, {{"LOOK_AT*AUTO_ROTATION", "BILLBOARD", "FOLLOW_PATH"}}},
            {0, "PRIORITY", {"PRIORITY SET PRIORITY*PRIORITY"}, {{"PRIORITY*ACTIVE", "0", "1"}}},
            {0, "WINDOW_MASK", {"WINDOW_MASK SET WINDOW_MASK*WINDOW_MASK"}, {{"WINDOW_MASK*SIZE", "30 40", "50 60"}}},
            {0, "PROJECTOR", {"PROJECTOR SET PROJECTOR*PROJECTOR"}, {{"PROJECTOR*FOVY", "33", "44"}, {"PROJECTOR*TEX_BIAS", "1 2 3 4", "4 3 2 1", false}}},
            {0, "PROJECTION_TARGET", {"PROJECTION_TARGET SET PROJECTION_TARGET*PROJECTION_TARGET"}, {{"PROJECTION_TARGET*LAYER", "3", "2"}}},
            {0, "SHADER", {"SHADER SET BUILT_IN*SHADER*Cartoon"}, {{"SHADER*EdgeWidth", "0.7", "0.3"}}},
            {0, "SCRIPT", {"SCRIPT SET SCRIPT*SCRIPT"}, {{"SCRIPT*PLUGIN*SOURCE_CODE", source1, source2}}},
            {0, "MATERIAL_DEFINITION", {"MATERIAL_DEFINITION CREATE RenderSystemMaterialPBR"}, {{"MATERIAL_DEFINITION*ROUGHNESS_FACTOR", "0.25", "0.75"}}},
            {0, "LIGHT", {"LIGHT CREATE PointLight"}, {{"LIGHT*INTENSITY", "3.5", "1.5"}, {"LIGHT*OBJECT_TYPE", "", ""}}},
            {0, "LIGHT_LAYER_PLUGIN", {"LIGHT_LAYER_PLUGIN CREATE"}, {{"LIGHT_LAYER_PLUGIN*MASK", "5", "6"}}},
            {0, "MASKING_PLUGIN", {"MASKING_PLUGIN CREATE"}, {{"MASKING_PLUGIN*GAMMA", "2", "3"}}},
            {0, "TEXTURE_SLOT_PLUGIN", {"TEXTURE_SLOT_PLUGIN CREATE", "TEXTURE_SLOT_PLUGIN*SLOTS CREATE Second"}, {{"TEXTURE_SLOT_PLUGIN*SLOTS", "", ""}}},
            {0, "INSTANCING_PLUGIN", {"INSTANCING_PLUGIN CREATE"}, {{"INSTANCING_PLUGIN*PRODUCER*TRACK*OBJECT*ACTIVE", "1", "0"}}},
            {0, "INSTANCING_PRODUCER_PLUGIN", {"INSTANCING_PRODUCER_PLUGIN CREATE"}, {{"INSTANCING_PRODUCER_PLUGIN", "", ""}}},
            {0, "VIRTUAL_WINDOW", {"VIRTUAL_WINDOW CREATE"}, {{"VIRTUAL_WINDOW*CAMERA", "3", "4"}}},
            // Last: on the target the subscene takes the geometry's place.
            {1, "SUBSCENE", {"SUBSCENE SET SUBSCENE*SUBSCENE"}, {{"SUBSCENE*REQUESTED_FORMAT", "abc", "def", false}, {"SUBSCENE*OBJECT_TYPE", "", ""}}},
        };
        // A GET with the container's own handle taken out of the answer.
        auto value = [&](const QString &of, const Field &f) {
            return run(QStringLiteral("%1*%2 GET").arg(of, f.name)).replace(of, QStringLiteral("#"));
        };
        auto owner = [&](const Prop &p) { return p.from ? src2 : src; };
        for (const Prop &p : props) {
            for (const QString &add : p.add)
                MUST(owner(p) + u'*' + add);
            for (const Field &f : p.fields) {
                if (!f.value.isEmpty())
                    MUST(QStringLiteral("%1*%2 SET %3").arg(owner(p), f.name, f.value));
                QVERIFY2(!isError(value(owner(p), f)), qPrintable(f.name + u' ' + value(owner(p), f)));
            }
        }
        const QString director = QStringLiteral("CopyDir");
        MUST(s + QStringLiteral("*STAGE ADD ") + director);
        const QString fade = run(src + QStringLiteral("*ALPHA CREATE_ANIMATION_CHANNEL ALPHA ") + director);
        QVERIFY2(fade.startsWith(u'#'), qPrintable(fade));
        QCOMPARE(run(src + QStringLiteral("*ANIMATION GET")), src + QStringLiteral("*ANIMATION"));
        QVERIFY(isError(run(dst + QStringLiteral("*ANIMATION GET")))); // no animation: the property does not exist
        MUST(dst + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Cube"));
        MUST(dst + QStringLiteral("*FUNCTION SET BUILT_IN*FUNCTION*Coco"));
        MUST(dst + QStringLiteral("*FUNCTION*Coco*number SET 1"));
        MUST(dst + QStringLiteral("*ALPHA SET ALPHA*ALPHA"));
        MUST(dst + QStringLiteral("*ALPHA*ALPHA SET 90"));
        MUST(dst + QStringLiteral("*EXTRUSION SET EXTRUSION*EXTRUSION"));
        MUST(dst + QStringLiteral("*EXTRUSION*PATH*DEPTH SET 5"));
        MUST(dst + QStringLiteral("*MATERIAL_DEFINITION CREATE RenderSystemMaterialPhong"));
        MUST(dst + QStringLiteral("*MASK_TARGET SET MASK_TARGET*MASK_TARGET"));
        MUST(dst + QStringLiteral("*PROJECTOR SET PROJECTOR*PROJECTOR"));
        MUST(dst + QStringLiteral("*PROJECTOR*TEX_BIAS SET 9 9 9 9"));
        const QString dstGeometry = run(dst + QStringLiteral("*GEOM GET"));

        // Each property icon dropped on the other container: the same values there, and a
        // change on either side stays on that side.
        for (const Prop &p : props) {
            const QString from = owner(p);
            MUST(QStringLiteral("%1*%3 SET %2*%3").arg(dst, from, p.path));
            for (const Field &f : p.fields) {
                const QString expected = value(from, f);
                QVERIFY2(value(dst, f) == expected, qPrintable(QStringLiteral("%1: %2 / %3").arg(f.name, value(dst, f), expected)));
                if (f.value.isEmpty())
                    continue;
                MUST(QStringLiteral("%1*%2 SET %3").arg(dst, f.name, f.other));
                QVERIFY2(value(dst, f) != expected, qPrintable(f.name));
                QVERIFY2(value(from, f) == expected, qPrintable(f.name + QStringLiteral(": the source followed the copy")));
                MUST(QStringLiteral("%1*%2 SET %3").arg(dst, f.name, f.value));
                MUST(QStringLiteral("%1*%2 SET %3").arg(from, f.name, f.other));
                QVERIFY2(value(dst, f) == expected, qPrintable(f.name + QStringLiteral(": the copy followed the source")));
                MUST(QStringLiteral("%1*%2 SET %3").arg(from, f.name, f.value));
            }
        }
        // The copy is an object of its own; the source's animation stayed with the source; a
        // mask source and a subscene took the place of the mask target and the geometry.
        const QString srcGeometry = run(src + QStringLiteral("*GEOM GET"));
        QVERIFY2(srcGeometry.startsWith(QLatin1String("GEOM*#")), qPrintable(srcGeometry));
        QVERIFY(dstGeometry != srcGeometry);
        QVERIFY(isError(run(dst + QStringLiteral("*ANIMATION GET"))));
        QCOMPARE(run(src + QStringLiteral("*ANIMATION GET")), src + QStringLiteral("*ANIMATION"));
        QCOMPARE(run(dst + QStringLiteral("*MASK_SOURCE GET")), QString());
        QCOMPARE(run(dst + QStringLiteral("*MASK_TARGET GET")), dst + QStringLiteral("*MASK_TARGET"));
        QCOMPARE(run(dst + QStringLiteral("*GEOM GET")), QString());
        // A second drop of the same icon changes nothing; one container onto itself neither.
        MUST(QStringLiteral("%1*FUNCTION*Coco SET %2*FUNCTION*Coco").arg(dst, src));
        QCOMPARE(run(dst + QStringLiteral("*FUNCTION GET")), run(src + QStringLiteral("*FUNCTION GET")));
        const QString sameHandle = run(src + QStringLiteral("*MATERIAL GET"));
        MUST(QStringLiteral("%1*MATERIAL SET %1*MATERIAL").arg(src));
        MUST(QStringLiteral("%1*GEOM SET %1*GEOM").arg(src));
        QCOMPARE(run(src + QStringLiteral("*MATERIAL GET")), sameHandle);
        QCOMPARE(run(src + QStringLiteral("*GEOM GET")), srcGeometry);
        // Invalid input: a source that does not exist is refused, one without the property
        // leaves the target as it is.
        for (const char *kind : {"ALPHA", "EXTRUSION", "MATERIAL", "FUNCTION*Coco", "LIGHT", "MATERIAL_DEFINITION", "GLOW", "VIRTUAL_WINDOW"}) {
            const QString r = run(QStringLiteral("%1*%2 SET #999999*%2").arg(dst, QLatin1String(kind)));
            QVERIFY2(isError(r), qPrintable(QLatin1String(kind) + u' ' + r));
        }
        QVERIFY(run(QStringLiteral("%1*ALPHA SET #999999*ALPHA").arg(dst)).contains(QLatin1String("invalid parameter")));
        const QString bare = fx.create(s, QStringLiteral("bare"));
        for (const Prop &p : props) {
            if (p.path == QLatin1String("MASK_SOURCE") || p.path == QLatin1String("GEOM"))
                continue; // replaced on the target by now
            MUST(QStringLiteral("%1*%3 SET %2*%3").arg(dst, bare, p.path));
            for (const Field &f : p.fields)
                QVERIFY2(value(dst, f) == value(owner(p), f), qPrintable(f.name));
        }

        // One step of the undo stack per drop, as the editor brackets it.
        auto bracketed = [&](const QString &target, const QString &label, const QString &command) {
            run(QStringLiteral("@UNDOREDO REMEMBER_START %1  &<%2").arg(target, label));
            const QString r = run(command);
            run(QStringLiteral("@UNDOREDO REMEMBER_END"));
            return r;
        };
        const QString undone = fx.create(s, QStringLiteral("undone"));
        for (const char *path : {"EXTRUSION", "FUNCTION*Coco", "GEOM", "LIGHT_LAYER_PLUGIN"}) {
            const Prop *p = nullptr;
            for (const Prop &x : props)
                if (x.path == QLatin1String(path))
                    p = &x;
            QVERIFY(p);
            const Field &f = p->fields.first();
            const QString before = value(undone, f);
            QVERIFY2(!isError(bracketed(undone, QStringLiteral("Add ") + QLatin1String(path), QStringLiteral("%1*%3 SET %2*%3").arg(undone, src, p->path))), path);
            QCOMPARE(value(undone, f), value(src, f));
            const QString handle = QLatin1String(path) == QLatin1String("GEOM") ? run(undone + QStringLiteral("*GEOM GET")) : QString();
            MUST(QStringLiteral("@UNDOREDO UNDO"));
            QVERIFY2(value(undone, f) == before, qPrintable(QLatin1String(path) + QStringLiteral(" after undo: ") + value(undone, f)));
            MUST(QStringLiteral("@UNDOREDO REDO"));
            QVERIFY2(value(undone, f) == value(src, f), qPrintable(QLatin1String(path) + QStringLiteral(" after redo: ") + value(undone, f)));
            if (!handle.isEmpty())
                QCOMPARE(run(undone + QStringLiteral("*GEOM GET")), handle);
        }

        // The container dragged with Ctrl: a duplicate with every property and its children.
        const QString child = run(QStringLiteral("%1*TREE CREATE DOWN %2").arg(s, src));
        QVERIFY2(child.startsWith(u'#'), qPrintable(child));
        MUST(child + QStringLiteral("*NAME SET kid"));
        MUST(child + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Cube"));
        MUST(child + QStringLiteral("*FUNCTION SET BUILT_IN*FUNCTION*Coco"));
        MUST(child + QStringLiteral("*FUNCTION*Coco*number SET 4"));
        auto tree = [&] { return run(s + QStringLiteral("*TREE GET")); };
        auto childrenOf = [&](const QString &of) {
            // The rows right below `of` in the tree.
            QStringList out;
            const QString rows = run(s + QStringLiteral("*TREE GET_EX 1 0 0 1"));
            QString prefix;
            auto it = QRegularExpression(QStringLiteral("\\{([\\d/]+) (\\d+) ")).globalMatch(rows);
            QList<std::pair<QString, QString>> all;
            while (it.hasNext()) {
                const auto m = it.next();
                all.append({m.captured(1), u'#' + m.captured(2)});
                if (all.last().second == of)
                    prefix = m.captured(1) + u'/';
            }
            for (const auto &[path, handle] : all)
                if (!prefix.isEmpty() && path.startsWith(prefix) && !path.mid(prefix.size()).contains(u'/'))
                    out << handle;
            return out;
        };
        QCOMPARE(childrenOf(src), QStringList{child});
        const QString before = tree();
        run(QStringLiteral("@UNDOREDO*INSTANCE PUSH %1").arg(s));
        run(QStringLiteral("@UNDOREDO BEGIN_TREE_OPERATION \"Create Containers\""));
        const QString copy = run(QStringLiteral("%1*TREE COPY %2 %3 BOTTOM").arg(s, src, dst));
        run(QStringLiteral("@UNDOREDO END_TREE_OPERATION"));
        QVERIFY2(copy.startsWith(u'#') && copy != src, qPrintable(copy));
        const QString after = tree();
        QVERIFY2(after != before && after.contains(copy.mid(1)), qPrintable(after));
        QCOMPARE(childrenOf(copy).size(), 1);
        const QString copiedChild = childrenOf(copy).first();
        QVERIFY(copiedChild != child);
        QCOMPARE(run(copiedChild + QStringLiteral("*FUNCTION*Coco*number GET")), QStringLiteral("4"));
        QCOMPARE(run(copiedChild + QStringLiteral("*NAME GET")), QStringLiteral("kid"));
        QVERIFY(run(copy + QStringLiteral("*GEOM GET")) != srcGeometry);
        QVERIFY(run(copy + QStringLiteral("*MATERIAL GET")) != run(src + QStringLiteral("*MATERIAL GET")));
        QVERIFY(run(copy + QStringLiteral("*UUID GET")) != run(src + QStringLiteral("*UUID GET")));
        // The animation is copied with the container [OBC rule: channels copied too].
        QCOMPARE(run(copy + QStringLiteral("*ANIMATION GET")), copy + QStringLiteral("*ANIMATION"));
        for (const Prop &p : props) {
            if (p.from)
                continue;
            for (const Field &f : p.fields) {
                const QString expected = value(src, f);
                QVERIFY2(value(copy, f) == expected, qPrintable(QStringLiteral("%1: %2 / %3").arg(f.name, value(copy, f), expected)));
                if (f.value.isEmpty())
                    continue;
                MUST(QStringLiteral("%1*%2 SET %3").arg(copy, f.name, f.other));
                QVERIFY2(value(src, f) == expected, qPrintable(f.name + QStringLiteral(": the source followed the copy")));
                MUST(QStringLiteral("%1*%2 SET %3").arg(copy, f.name, f.value));
                MUST(QStringLiteral("%1*%2 SET %3").arg(src, f.name, f.other));
                QVERIFY2(value(copy, f) == expected, qPrintable(f.name + QStringLiteral(": the copy followed the source")));
                MUST(QStringLiteral("%1*%2 SET %3").arg(src, f.name, f.value));
            }
        }
        MUST(copiedChild + QStringLiteral("*FUNCTION*Coco*number SET 5"));
        QCOMPARE(run(child + QStringLiteral("*FUNCTION*Coco*number GET")), QStringLiteral("4"));
        // Undo takes the duplicate away, redo brings it back.
        MUST(QStringLiteral("@UNDOREDO UNDO"));
        QCOMPARE(tree(), before);
        MUST(QStringLiteral("@UNDOREDO REDO"));
        QCOMPARE(tree(), after);
        QCOMPARE(run(copy + QStringLiteral("*GEOM*width GET")), QStringLiteral("321"));
        run(QStringLiteral("@UNDOREDO*INSTANCE POP"));
        // The other source, with its subscene and mask target; a duplicate next to the
        // original, and one inside the original's own subtree.
        const QString copy2 = run(QStringLiteral("%1*TREE COPY %2 %2 BOTTOM").arg(s, src2));
        QVERIFY2(copy2.startsWith(u'#') && copy2 != src2, qPrintable(copy2));
        for (const Prop &p : props)
            if (p.from)
                for (const Field &f : p.fields)
                    QVERIFY2(value(copy2, f) == value(src2, f), qPrintable(f.name));
        MUST(copy2 + QStringLiteral("*SUBSCENE*REQUESTED_FORMAT SET other"));
        QCOMPARE(run(src2 + QStringLiteral("*SUBSCENE*REQUESTED_FORMAT GET")), QStringLiteral("abc"));
        const QString inside = run(QStringLiteral("%1*TREE COPY %2 %3 RIGHT").arg(s, src, child));
        QVERIFY2(inside.startsWith(u'#'), qPrintable(inside));
        QCOMPARE(childrenOf(child), QStringList{inside});
        QCOMPARE(childrenOf(inside).size(), 1);
        QCOMPARE(childrenOf(childrenOf(inside).first()), QStringList());
        MUST(QStringLiteral("%1*TREE DELETE_CONTAINERS \"%2 \"").arg(s, inside));

        // A source in another scene: the image goes with the texture, by the icon and with
        // the container.
        const QString s2 = fx.newScene();
        const QString other = fx.create(s2, QStringLiteral("other"));
        const QString image2 = fx.addImage(QStringLiteral("copy_image_2"), qRgba(200, 200, 0, 255));
        MUST(QStringLiteral("%1*IMAGE SET %2").arg(other, image2));
        const QString far = fx.create(s2, QStringLiteral("far"));
        MUST(QStringLiteral("%1*TEXTURE SET %2*TEXTURE").arg(far, src));
        QCOMPARE(run(far + QStringLiteral("*TEXTURE*IMAGE GET")), run(src + QStringLiteral("*TEXTURE*IMAGE GET")));
        QVERIFY(run(other + QStringLiteral("*TEXTURE*IMAGE GET")) != run(src + QStringLiteral("*TEXTURE*IMAGE GET")));
        const QString farCopy = run(QStringLiteral("%1*TREE COPY %2 %3 BOTTOM").arg(s2, src, far));
        QVERIFY2(farCopy.startsWith(u'#'), qPrintable(farCopy));
        QCOMPARE(run(farCopy + QStringLiteral("*TEXTURE*IMAGE GET")), run(src + QStringLiteral("*TEXTURE*IMAGE GET")));
        QCOMPARE(run(farCopy + QStringLiteral("*GEOM*width GET")), QStringLiteral("321"));
        MUST(QStringLiteral("SCENE CLOSE \"%1\" DEFAULT").arg(s2));

        // Saved and loaded again: the copies are as they were (the values the scene file
        // holds), and the property copy still has no animation.
        MUST(copy + QStringLiteral("*NAME SET duplicate"));
        auto valuesOf = [&](const QString &of, int from) {
            QStringList out;
            for (const Prop &p : props)
                for (const Field &f : p.fields)
                    if (f.saved && (from < 0 || p.from == from))
                        out << f.name + QStringLiteral(" = ") + value(of, f);
            return out;
        };
        const QStringList savedDst = valuesOf(dst, -1), savedCopy = valuesOf(copy, 0);
        const QString uuid = run(QStringLiteral("SCENE SAVE_AS \"%1\" \"%2/own_copies_%3\"").arg(s, kFolder, v4 ? QStringLiteral("v4") : QStringLiteral("v3")));
        QVERIFY2(uuid.startsWith(u'<'), qPrintable(uuid));
        MUST(QStringLiteral("SCENE CLOSE \"%1\" DEFAULT").arg(s));
        s = run(QStringLiteral("SCENE LOAD \"%1\" -1").arg(uuid));
        QVERIFY2(s.startsWith(u'#'), qPrintable(s));
        const QString dst2 = fx.named(s, QStringLiteral("dst")), copyAgain = fx.named(s, QStringLiteral("duplicate"));
        QVERIFY(!dst2.isEmpty() && !copyAgain.isEmpty());
        QCOMPARE(valuesOf(dst2, -1), savedDst);
        QCOMPARE(valuesOf(copyAgain, 0), savedCopy);
        QVERIFY(isError(run(dst2 + QStringLiteral("*ANIMATION GET"))));
        QCOMPARE(run(copyAgain + QStringLiteral("*ANIMATION GET")), copyAgain + QStringLiteral("*ANIMATION"));
        QCOMPARE(run(fx.named(s, QStringLiteral("src")) + QStringLiteral("*ANIMATION GET")), fx.named(s, QStringLiteral("src")) + QStringLiteral("*ANIMATION"));
#undef MUST
    }

    // A reflective PBR material mirrors the scene's environment (V4): a metal sphere of
    // roughness 0 shows the environment image, a rougher one a blurred image, and the scene's
    // own image replaces the built-in environment.
    void environmentReflection()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend: the frame is not rendered");
        setDefaultEngine("V4");
        Fixture fx;
        const QString s = fx.newScene();
        Scene *scene = fx.in.runtime().scene(Handle(s.mid(1).toInt()));
        QVERIFY(scene);
        const QString ball = fx.create(s, QStringLiteral("ball"));
        QVERIFY(!isError(fx.run(ball + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Sphere"))));
        QVERIFY(!isError(fx.run(ball + QStringLiteral("*MATERIAL_DEFINITION CREATE RenderSystemMaterialPBR"))));
        fx.run(ball + QStringLiteral("*MATERIAL_DEFINITION*BASE_COLOR SET 1 1 1 1"));
        fx.run(ball + QStringLiteral("*MATERIAL_DEFINITION*METALLIC_FACTOR SET 1"));
        fx.run(ball + QStringLiteral("*TRANSFORMATION*SCALING SET 3 3 3"));
        const QSize size(320, 180);
        auto frame = [&] {
            render::EvalOptions eo;
            eo.animate = false;
            eo.waitForEnvironment = true;
            eo.v4 = v4Settings(*scene);
            const render::EvaluatedScene evaluated = render::SceneEvaluator::evaluate(fx.in.runtime().mirror(*scene).live(), eo);
            render::RenderOptions options;
            options.size = size;
            options.keepAlpha = true;
            const render::RenderResult r = m_renderer->render(evaluated, options);
            return r.ok ? r.image.convertToFormat(QImage::Format_RGBA8888) : QImage();
        };
        // The spread of the red channel over the sphere's middle column: how much detail the reflection has.
        auto spread = [&](const QImage &image) {
            int lo = 255, hi = 0, n = 0;
            for (int y = 0; y < size.height(); ++y) {
                const QRgb c = image.pixel(size.width() / 2, y);
                if (qAlpha(c) < 250)
                    continue;
                lo = std::min(lo, qRed(c));
                hi = std::max(hi, qRed(c));
                ++n;
            }
            return n > 20 ? hi - lo : -1;
        };
        auto roughness = [&](const char *r) { fx.run(ball + QStringLiteral("*MATERIAL_DEFINITION*ROUGHNESS_FACTOR SET ") + QLatin1String(r)); };
        roughness("0");
        const QImage mirror = frame();
        QVERIFY(!mirror.isNull());
        roughness("0.5");
        const QImage half = frame();
        roughness("1");
        const QImage rough = frame();
        qInfo("reflection detail over the sphere: roughness 0 %d, 0.5 %d, 1 %d", spread(mirror), spread(half), spread(rough));
        QVERIFY2(spread(mirror) > 60, qPrintable(QString::number(spread(mirror))));
        QVERIFY(spread(half) < spread(mirror));
        QVERIFY(spread(rough) < spread(half));
        // The scene's own image: one colour, so the mirror shows it everywhere.
        const QString image = fx.addImage(QStringLiteral("own_env_reflect"), qRgba(40, 80, 200, 255));
        QCOMPARE(fx.run(QStringLiteral("%1*ENVIRONMENT_MAP SET %2").arg(s, image)), QString());
        roughness("0");
        const QImage own = frame();
        const QRgb c = own.pixel(size.width() / 2, size.height() / 2);
        qInfo("mirror of a linear (40, 80, 200) environment: %d %d %d", qRed(c), qGreen(c), qBlue(c));
        // 8-bit environment texels are linear light, and the output encodes c^(1/2.2).
        QVERIFY2(std::abs(qRed(c) - 110) <= 4 && std::abs(qGreen(c) - 151) <= 4 && std::abs(qBlue(c) - 228) <= 4,
                 qPrintable(QStringLiteral("%1 %2 %3").arg(qRed(c)).arg(qGreen(c)).arg(qBlue(c))));
        QVERIFY(spread(own) <= 6);
        // Without an environment nothing is mirrored.
        fx.run(QStringLiteral("%1*ENVIRONMENT_MAP*INTENSITY SET 0").arg(s));
        QVERIFY(qBlue(frame().pixel(size.width() / 2, size.height() / 2)) < 10);
    }

    // A PBR material's own ENVIRONMENT image replaces the scene's environment for that material
    // (V4): of two metal spheres the one with the image mirrors it and the other the scene's
    // environment, also in a scene without one, at every roughness, and after a save.
    void materialEnvironment()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend: the frame is not rendered");
        setDefaultEngine("V4");
        Fixture fx;
        const QString s = fx.newScene();
        Scene *scene = fx.in.runtime().scene(Handle(s.mid(1).toInt()));
        QVERIFY(scene);
        auto ball = [&](const char *name, int x) {
            const QString b = fx.create(s, QLatin1String(name));
            fx.run(b + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Sphere"));
            fx.run(b + QStringLiteral("*MATERIAL_DEFINITION CREATE RenderSystemMaterialPBR"));
            fx.run(b + QStringLiteral("*MATERIAL_DEFINITION*BASE_COLOR SET 1 1 1 1"));
            fx.run(b + QStringLiteral("*MATERIAL_DEFINITION*METALLIC_FACTOR SET 1"));
            fx.run(b + QStringLiteral("*MATERIAL_DEFINITION*ROUGHNESS_FACTOR SET 0"));
            fx.run(b + QStringLiteral("*TRANSFORMATION*SCALING SET 2 2 2"));
            fx.run(b + QStringLiteral("*TRANSFORMATION*POSITION SET %1 0 0").arg(x));
            return b;
        };
        const QString mapped = ball("mapped", -150), plain = ball("plain", 150);
        const QSize size(320, 180);
        auto evaluate = [&](Scene *of, bool wait) {
            render::EvalOptions eo;
            eo.animate = false;
            eo.waitForEnvironment = wait;
            eo.v4 = v4Settings(*of);
            return render::SceneEvaluator::evaluate(fx.in.runtime().mirror(*of).live(), eo);
        };
        auto frame = [&](Scene *of) {
            render::RenderOptions options;
            options.size = size;
            options.keepAlpha = true;
            const render::RenderResult r = m_renderer->render(evaluate(of, true), options);
            return r.ok ? r.image.convertToFormat(QImage::Format_RGBA8888) : QImage();
        };
        // The middle of the sphere in the left (0) or right (1) half of the frame's middle row.
        auto centre = [&](const QImage &image, int half) {
            int first = -1, last = -1;
            for (int x = half * size.width() / 2; x < (half + 1) * size.width() / 2; ++x)
                if (qAlpha(image.pixel(x, size.height() / 2)) > 250) {
                    first = first < 0 ? x : first;
                    last = x;
                }
            return first < 0 || last - first < 20 ? QRgb(0) : image.pixel((first + last) / 2, size.height() / 2);
        };
        auto is = [](QRgb c, int r, int g, int b, int tolerance = 4) {
            return qAlpha(c) > 250 && std::abs(qRed(c) - r) <= tolerance && std::abs(qGreen(c) - g) <= tolerance && std::abs(qBlue(c) - b) <= tolerance;
        };
        auto text = [](QRgb c) { return QStringLiteral("%1 %2 %3 %4").arg(qRed(c)).arg(qGreen(c)).arg(qBlue(c)).arg(qAlpha(c)).toLocal8Bit(); };
        const QString slot = mapped + QStringLiteral("*MATERIAL_DEFINITION*ENVIRONMENT");

        // Both mirror the built-in environment.
        const QImage before = frame(scene);
        QVERIFY(!before.isNull());
        const QRgb skyLeft = centre(before, 0), skyRight = centre(before, 1);
        QVERIFY2(qAlpha(skyLeft) > 250 && qAlpha(skyRight) > 250, "the two spheres are not found in the frame");
        // The material's own image: a linear (200, 80, 40) mirrors as 228 151 110 (c^(1/2.2)).
        const QString own = fx.addImage(QStringLiteral("own_material_env"), qRgba(200, 80, 40, 255));
        QVERIFY(!own.isEmpty());
        QCOMPARE(fx.run(QStringLiteral("%1 SET %2").arg(slot, own)), QString());
        QVERIFY2(fx.run(slot + QStringLiteral(" GET")).startsWith(QLatin1String("TEXTURE_IMAGE*#")), qPrintable(fx.run(slot + QStringLiteral(" GET"))));
        {
            const render::EvaluatedScene evaluated = evaluate(scene, true);
            int withOwn = 0;
            for (const render::DrawItem &item : evaluated.items)
                withOwn += item.material.environment ? 1 : 0;
            QCOMPARE(withOwn, 1);
            QVERIFY(evaluated.environment && !evaluated.environmentPending);
            QVERIFY2(!evaluated.approximations.join(u'\n').contains(QLatin1String("ENVIRONMENT")), qPrintable(evaluated.approximations.join(u'\n')));
        }
        QImage f = frame(scene);
        qInfo("own image / built-in environment: %s | %s", text(centre(f, 0)).constData(), text(centre(f, 1)).constData());
        QVERIFY2(is(centre(f, 0), 228, 151, 110), text(centre(f, 0)).constData());
        QVERIFY2(is(centre(f, 1), qRed(skyRight), qGreen(skyRight), qBlue(skyRight), 1), text(centre(f, 1)).constData());
        // With the scene's own image each shows its own.
        const QString sceneImage = fx.addImage(QStringLiteral("own_material_env_scene"), qRgba(40, 80, 200, 255));
        QCOMPARE(fx.run(QStringLiteral("%1*ENVIRONMENT_MAP SET %2").arg(s, sceneImage)), QString());
        f = frame(scene);
        QVERIFY2(is(centre(f, 0), 228, 151, 110), text(centre(f, 0)).constData());
        QVERIFY2(is(centre(f, 1), 110, 151, 228), text(centre(f, 1)).constData());
        // The scene's intensity scales both; at 0 neither is lit by an environment.
        fx.run(QStringLiteral("%1*ENVIRONMENT_MAP*INTENSITY SET 0").arg(s));
        f = frame(scene);
        QVERIFY2(is(centre(f, 0), 0, 0, 0, 9) && is(centre(f, 1), 0, 0, 0, 9), text(centre(f, 0)).constData());
        fx.run(QStringLiteral("%1*ENVIRONMENT_MAP*INTENSITY SET 100").arg(s));
        // A scene without an environment: the material's image still lights its sphere.
        QCOMPARE(fx.run(QStringLiteral("%1*ENVIRONMENT_MAP SET \"\"").arg(s)), QString());
        QCOMPARE(fx.run(QStringLiteral("%1*ENVIRONMENT_MAP*USE_DEFAULT SET 0").arg(s)), QString());
        QVERIFY(!evaluate(scene, true).environment);
        f = frame(scene);
        qInfo("own image / no environment: %s | %s", text(centre(f, 0)).constData(), text(centre(f, 1)).constData());
        QVERIFY2(is(centre(f, 0), 228, 151, 110), text(centre(f, 0)).constData());
        QVERIFY2(is(centre(f, 1), 0, 0, 0, 9), text(centre(f, 1)).constData());
        // Fully rough: the image's (one) colour still, in its proportions 5 : 2 : 1 of linear light.
        fx.run(mapped + QStringLiteral("*MATERIAL_DEFINITION*ROUGHNESS_FACTOR SET 1"));
        f = frame(scene);
        {
            const QRgb c = centre(f, 0);
            qInfo("own image at roughness 1: %s", text(c).constData());
            const double r = std::pow(qRed(c) / 255.0, 2.2), g = std::pow(qGreen(c) / 255.0, 2.2), b = std::pow(qBlue(c) / 255.0, 2.2);
            QVERIFY2(qRed(c) > 120 && std::abs(r / g - 2.5) < 0.25 && std::abs(g / b - 2.0) < 0.25, text(c).constData());
            QVERIFY2(is(centre(f, 1), 0, 0, 0, 9), text(centre(f, 1)).constData());
        }
        fx.run(mapped + QStringLiteral("*MATERIAL_DEFINITION*ROUGHNESS_FACTOR SET 0"));
        // A saved scene keeps the material's image.
        const QString uuid = fx.run(QStringLiteral("SCENE SAVE_AS \"%1\" \"%2/own_material_env_scene\"").arg(s, kFolder));
        const QString l = fx.run(QStringLiteral("SCENE LOAD \"%1\" -1").arg(uuid));
        QVERIFY2(l.startsWith(u'#'), qPrintable(l));
        Scene *loaded = fx.in.runtime().scene(Handle(l.mid(1).toInt()));
        QVERIFY(loaded);
        f = frame(loaded);
        QVERIFY2(is(centre(f, 0), 228, 151, 110), text(centre(f, 0)).constData());
        QVERIFY2(is(centre(f, 1), 0, 0, 0, 9), text(centre(f, 1)).constData());
        // Without waiting (real-time frames) an image still being prepared leaves the scene's
        // environment for the material; the frame stays pending until an update sees it ready.
        {
            const QString late = fx.addImage(QStringLiteral("own_material_env_late"), qRgba(10, 250, 10, 255));
            QCOMPARE(fx.run(QStringLiteral("%1 SET %2").arg(slot, late)), QString());
            render::EvalOptions eo;
            eo.animate = false;
            eo.waitForEnvironment = false;
            eo.v4 = v4Settings(*scene);
            render::LiveScene &live = fx.in.runtime().mirror(*scene).live();
            render::EvaluatedScene evaluated = render::SceneEvaluator::evaluate(live, eo);
            auto withOwn = [&] {
                int n = 0;
                for (const render::DrawItem &item : evaluated.items)
                    n += item.material.environment ? 1 : 0;
                return n;
            };
            QElapsedTimer timer;
            timer.start();
            int pendingFrames = 0;
            while (withOwn() == 0 && timer.elapsed() < 20000) {
                QVERIFY(evaluated.environmentPending);
                QCOMPARE(evaluated.pendingMaterialEnvironments.size(), 1);
                ++pendingFrames;
                if (!render::SceneEvaluator::update(live, eo, evaluated)) // ready: evaluated in full again
                    evaluated = render::SceneEvaluator::evaluate(live, eo);
                else
                    QThread::msleep(2);
            }
            qInfo("material environment ready after %d pending frame(s)", pendingFrames);
            QCOMPARE(withOwn(), 1);
            QVERIFY(!evaluated.environmentPending && evaluated.pendingMaterialEnvironments.isEmpty());
            QVERIFY2(is(centre(frame(scene), 0), 59, 253, 59), text(centre(frame(scene), 0)).constData());
        }
        // Cleared: the sphere is lit by the scene's environment again.
        QCOMPARE(fx.run(slot + QStringLiteral(" SET \"\"")), QString());
        QCOMPARE(fx.run(slot + QStringLiteral(" GET")), QString());
        f = frame(scene);
        QVERIFY2(is(centre(f, 0), 0, 0, 0, 9), text(centre(f, 0)).constData());
        QCOMPARE(fx.run(QStringLiteral("%1*ENVIRONMENT_MAP*USE_DEFAULT SET 1").arg(s)), QString());
        f = frame(scene);
        QVERIFY2(is(centre(f, 0), qRed(skyLeft), qGreen(skyLeft), qBlue(skyLeft), 1), text(centre(f, 0)).constData());
        QVERIFY2(is(centre(f, 1), qRed(skyRight), qGreen(skyRight), qBlue(skyRight), 1), text(centre(f, 1)).constData());
    }

    // ENVIRONMENT_MAP*RENDER: the scene's environment as the frame's background. With the
    // built-in environment (a sky over a grey ground) the frame becomes opaque and is not one
    // colour; ROTATION turns it, INTENSITY scales it; without an environment, with RENDER 0
    // and in a classic scene the frame is as before.
    void environmentBackground()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend: the frame is not rendered");
        setDefaultEngine("V4");
        Fixture fx;
        const QString s = fx.newScene();
        Scene *scene = fx.in.runtime().scene(Handle(s.mid(1).toInt()));
        QVERIFY(scene);
        const QString rect = fx.create(s, QStringLiteral("rect"));
        QVERIFY(!isError(fx.run(rect + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"))));
        const QSize size(320, 180);
        auto evaluate = [&](Scene *of) {
            render::EvalOptions eo;
            eo.animate = false;
            eo.v4 = v4Settings(*of); // as the views get them (ViewDelta::Globals)
            return render::SceneEvaluator::evaluate(fx.in.runtime().mirror(*of).live(), eo);
        };
        // The last of `count` frames (an effect with a history settles over a few).
        auto frame = [&](Scene *of, int count = 1) {
            const render::EvaluatedScene evaluated = evaluate(of);
            render::RenderOptions options;
            options.size = size;
            options.keepAlpha = true;
            render::RenderResult r;
            for (int i = 0; i < count; ++i)
                r = m_renderer->render(evaluated, options);
            return r.ok ? r.image.convertToFormat(QImage::Format_RGBA8888) : QImage();
        };
        // What the background must show at pixels off the rectangle: the environment's mirror
        // level (the lighting's own lookup) along the pixel's ray, turned about +Y by
        // `rotation`, encoded as the output does by default (c^(1/2.2)). The worst difference
        // of a channel, in 8-bit steps.
        auto worstAgainstEnvironment = [&](Scene *of, const QImage &image, double rotation) {
            const render::EvaluatedScene evaluated = evaluate(of);
            if (!evaluated.environment)
                return 1e9;
            const render::Mat4d clipToWorld = evaluated.camera.viewProjection().inverted();
            const double t = rotation * 3.14159265358979323846 / 180, c = std::cos(t), sn = std::sin(t);
            double worst = 0;
            for (const QPoint &p : {QPoint(3, 2), QPoint(160, 5), QPoint(300, 20), QPoint(40, 70), QPoint(280, 100), QPoint(20, 120),
                                    QPoint(160, 150), QPoint(310, 176)}) {
                const double x = (p.x() + 0.5) / size.width() * 2 - 1, y = 1 - (p.y() + 0.5) / size.height() * 2;
                const render::Vec3d a = clipToWorld.mapPoint({x, y, 0}), b = clipToWorld.mapPoint({x, y, 0.5});
                const render::Vec3d w = (b - a).normalized();
                const auto v = evaluated.environment->prefiltered({c * w.x + sn * w.z, w.y, -sn * w.x + c * w.z}, 0);
                const QRgb px = image.pixel(p);
                const int got[3] = {qRed(px), qGreen(px), qBlue(px)};
                for (int k = 0; k < 3; ++k)
                    worst = std::max(worst, std::fabs(got[k] - 255 * std::pow(std::clamp(v[size_t(k)], 0.0, 1.0), 1 / 2.2)));
            }
            return worst;
        };
        auto set = [&](const QString &of, const char *property, const char *value) {
            return fx.run(QStringLiteral("%1*ENVIRONMENT_MAP*%2 SET %3").arg(of, QLatin1String(property), QLatin1String(value)));
        };
        auto opaque = [](const QImage &image) {
            for (int y = 0; y < image.height(); ++y)
                for (int x = 0; x < image.width(); ++x)
                    if (qAlpha(image.pixel(x, y)) != 255)
                        return false;
            return true;
        };
        auto differing = [](const QImage &a, const QImage &b) {
            int n = 0;
            for (int y = 0; y < a.height(); ++y)
                for (int x = 0; x < a.width(); ++x)
                    n += a.pixel(x, y) != b.pixel(x, y);
            return n;
        };

        // RENDER 0 (the default): the background stays transparent.
        QCOMPARE(fx.run(s + QStringLiteral("*ENVIRONMENT_MAP*RENDER GET")), QStringLiteral("0"));
        const QImage plain = frame(scene);
        QCOMPARE(plain.size(), size);
        QCOMPARE(qAlpha(plain.pixel(2, 2)), 0);
        QCOMPARE(qAlpha(plain.pixel(size.width() - 3, size.height() - 3)), 0);

        // RENDER 1: opaque everywhere; the sky at the top is bluish and differs from the bottom.
        QCOMPARE(set(s, "RENDER", "1"), QString());
        const QImage sky = frame(scene);
        QCOMPARE(sky.size(), size);
        if (const QString out = qEnvironmentVariable("OBC_RENDER_OUT"); !out.isEmpty())
            sky.save(out + QStringLiteral("/own_environment_background.png"));
        QVERIFY(opaque(sky));
        const QRgb top = sky.pixel(4, 1), bottom = sky.pixel(4, size.height() - 2);
        QVERIFY2(qBlue(top) > qRed(top) + 10, qPrintable(QStringLiteral("top %1").arg(top, 8, 16)));
        QVERIFY2(std::abs(qBlue(top) - qBlue(bottom)) + std::abs(qRed(top) - qRed(bottom)) > 20,
                 qPrintable(QStringLiteral("top %1 bottom %2").arg(top, 8, 16).arg(bottom, 8, 16)));
        QSet<QRgb> colours;
        for (int y = 0; y < size.height(); ++y)
            colours.insert(sky.pixel(4, y));
        QVERIFY2(colours.size() > 8, qPrintable(QString::number(colours.size())));
        const double worstSky = worstAgainstEnvironment(scene, sky, 0);
        QVERIFY2(worstSky <= 3, qPrintable(QStringLiteral("worst difference from the environment %1 / 255").arg(worstSky)));
        // The rectangle is drawn over it as before.
        const QPoint centre(size.width() / 2, size.height() / 2);
        QCOMPARE(qAlpha(plain.pixel(centre)), 255);
        QCOMPARE(sky.pixel(centre), plain.pixel(centre));

        // ROTATION turns the background: 210 degrees bring the sun's side of the built-in sky
        // (its glow, above the frame) in front of the default camera.
        QCOMPARE(set(s, "ROTATION", "210"), QString());
        const QImage turned = frame(scene);
        QVERIFY(opaque(turned));
        QVERIFY2(differing(turned, sky) > 500, qPrintable(QString::number(differing(turned, sky))));
        const double worstTurned = worstAgainstEnvironment(scene, turned, 210);
        QVERIFY2(worstTurned <= 3, qPrintable(QStringLiteral("worst difference from the turned environment %1 / 255").arg(worstTurned)));
        qInfo("background against the environment: worst %.2f / 255, rotated %.2f / 255", worstSky, worstTurned);
        QCOMPARE(set(s, "ROTATION", "0"), QString());
        QCOMPARE(differing(frame(scene), sky), 0);

        // The same background without multisampling, with the TRIANGLE resolve and under the
        // post effects: opaque everywhere, and where an effect has nothing to add to a plain
        // background the same picture (a few 8-bit steps: the effects' own filtering).
        struct Variant {
            const char *property, *on, *off;
            int frames, tolerance; // tolerance < 0: only opaque and not one colour
        };
        const Variant variants[] = {{"GLOBALS*MSAA", "1", "0", 1, 2}, // MSAA_SAMPLES 1: no multisampling
                                    {"GLOBALS*RESOLVE*FILTER", "TRIANGLE", "AVERAGE", 1, 2},
                                    {"AO*MODE", "SSAO", "INACTIVE", 1, 2},
                                    {"GLOBALS*SSR", "1", "0", 4, 2},
                                    {"GLOBALS*ANTIALIASING_MODE", "FXAA", "INACTIVE", 1, 6},
                                    {"GLOBALS*ANTIALIASING_MODE", "TAA", "INACTIVE", 12, 6},
                                    {"GLOBALS*BLOOM", "1", "0", 1, -1},
                                    {"DEFOCUS_MODE", "ACTIVE", "INACTIVE", 1, -1},
                                    {"GLOBALS*TONEMAPPING", "1", "0", 1, -1}};
        for (const Variant &v : variants) {
            const QString property = s + u'*' + QLatin1String(v.property);
            const QString was = fx.run(property + QStringLiteral(" GET"));
            QVERIFY2(!isError(fx.run(property + QStringLiteral(" SET ") + QLatin1String(v.on))), v.property);
            const QImage with = frame(scene, v.frames);
            QVERIFY2(!isError(fx.run(property + QStringLiteral(" SET ") + (was.isEmpty() || isError(was) ? QLatin1String(v.off) : was))), v.property);
            QVERIFY2(!with.isNull() && opaque(with), v.property);
            const QRgb t = with.pixel(4, 1), b = with.pixel(4, size.height() - 2);
            QVERIFY2(qBlue(t) > qRed(t) + 10 && std::abs(qBlue(t) - qBlue(b)) + std::abs(qRed(t) - qRed(b)) > 20, v.property);
            if (v.tolerance < 0)
                continue;
            int worst = 0;
            for (int y = 0; y < size.height(); ++y)
                for (int x = 0; x < size.width(); ++x) {
                    if (std::abs(x - centre.x()) < 40 && std::abs(y - centre.y()) < 40)
                        continue; // the rectangle and its surroundings (its edges, its shading)
                    const QRgb p = with.pixel(x, y), q = sky.pixel(x, y);
                    worst = std::max({worst, std::abs(qRed(p) - qRed(q)), std::abs(qGreen(p) - qGreen(q)), std::abs(qBlue(p) - qBlue(q))});
                }
            QVERIFY2(worst <= v.tolerance, qPrintable(QStringLiteral("%1 %2: worst %3 / 255").arg(QLatin1String(v.property), QLatin1String(v.on)).arg(worst)));
        }
        QCOMPARE(differing(frame(scene), sky), 0);

        // INTENSITY scales it: 0 is a black, still opaque background.
        QCOMPARE(set(s, "INTENSITY", "0"), QString());
        const QImage black = frame(scene);
        QVERIFY(opaque(black));
        QCOMPARE(black.pixel(4, 1), qRgba(0, 0, 0, 255));
        QCOMPARE(set(s, "INTENSITY", "100"), QString());

        // No environment (no image, USE_DEFAULT 0): nothing is drawn.
        QCOMPARE(set(s, "USE_DEFAULT", "0"), QString());
        QCOMPARE(qAlpha(frame(scene).pixel(2, 2)), 0);
        QCOMPARE(set(s, "USE_DEFAULT", "1"), QString());

        // A saved scene keeps the setting.
        const QString uuid = fx.run(QStringLiteral("SCENE SAVE_AS \"%1\" \"%2/own_env_background\"").arg(s, kFolder));
        const QString loaded = fx.run(QStringLiteral("SCENE LOAD \"%1\" -1").arg(uuid));
        QVERIFY2(loaded.startsWith(u'#'), qPrintable(loaded));
        QCOMPARE(fx.run(loaded + QStringLiteral("*ENVIRONMENT_MAP*RENDER GET")), QStringLiteral("1"));

        // RENDER 0 again: the frame as before.
        QCOMPARE(set(s, "RENDER", "0"), QString());
        QCOMPARE(differing(frame(scene), plain), 0);

        // A classic scene has no environment background.
        setDefaultEngine("V3");
        const QString c = fx.newScene();
        Scene *classic = fx.in.runtime().scene(Handle(c.mid(1).toInt()));
        QVERIFY(classic);
        QCOMPARE(fx.run(c + QStringLiteral("*RENDERENGINE_VERSION GET")), QStringLiteral("V3"));
        const QImage classicPlain = frame(classic);
        set(c, "RENDER", "1");
        QCOMPARE(differing(frame(classic), classicPlain), 0);
        QCOMPARE(qAlpha(classicPlain.pixel(2, 2)), 0);
        setDefaultEngine("V4");
    }

    // The cameras and lights of a new scene: cameras 2, 3 and 4 beside the default one and
    // panned towards the origin, the eight lights on the corners of a box, pointing at it.
    void camerasAndLights()
    {
        Fixture fx;
        const QString s = fx.newScene();
        auto get = [&](const QString &what) { return fx.run(s + u'*' + what + QStringLiteral(" GET")); };
        QCOMPARE(get(QStringLiteral("CAMERA1*POSITION")), QStringLiteral("0.000000 0.000000 500.000000"));
        QCOMPARE(get(QStringLiteral("CAMERA2*POSITION")), QStringLiteral("-100.000000 0.000000 500.000000"));
        QCOMPARE(get(QStringLiteral("CAMERA2*PAN")), QStringLiteral("-10"));
        QCOMPARE(get(QStringLiteral("CAMERA3*POSITION")), QStringLiteral("100.000000 0.000000 500.000000"));
        QCOMPARE(get(QStringLiteral("CAMERA4*POSITION")), QStringLiteral("200.000000 0.000000 500.000000"));
        QCOMPARE(get(QStringLiteral("CAMERA4*PAN")), QStringLiteral("20"));
        QCOMPARE(get(QStringLiteral("CAMERA5*POSITION")), QStringLiteral("0.000000 0.000000 500.000000"));
        QCOMPARE(get(QStringLiteral("LIGHT1*POSITION")), QStringLiteral("-650.000000 850.000000 1200.000000"));
        QCOMPARE(get(QStringLiteral("LIGHT2*POSITION")), QStringLiteral("650.000000 850.000000 1200.000000"));
        QCOMPARE(get(QStringLiteral("LIGHT3*POSITION")), QStringLiteral("-650.000000 850.000000 -1200.000000"));
        QCOMPARE(get(QStringLiteral("LIGHT8*POSITION")), QStringLiteral("650.000000 -850.000000 -1200.000000"));
        QCOMPARE(get(QStringLiteral("LIGHT8*ROTATION")), QStringLiteral("-650.000000 850.000000 1200.000000"));
    }

    // Color Correction (the scene's Color Space settings): exposure, saturation, contrast, then
    // gain, lift and gamma per channel; all of it only with GLOBALS*COLOR_CORRECTION on. The
    // values stay in the scene.
    void colorCorrection()
    {
        setDefaultEngine("V4");
        Fixture fx;
        QString s = fx.newScene();
        auto set = [&](const char *property, const char *value) {
            return fx.run(QStringLiteral("%1*GLOBALS*%2 SET %3").arg(s, QLatin1String(property), QLatin1String(value)));
        };
        auto get = [&](const char *property) { return fx.run(QStringLiteral("%1*GLOBALS*%2 GET").arg(s, QLatin1String(property))); };
        const QString rect = fx.create(s, QStringLiteral("rect"));
        QVERIFY(!isError(fx.run(rect + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"))));
        QVERIFY(!isError(fx.run(rect + QStringLiteral("*MATERIAL_DEFINITION CREATE RenderSystemMaterialPhong"))));
        fx.run(rect + QStringLiteral("*MATERIAL_DEFINITION*LIT SET 0"));
        fx.run(rect + QStringLiteral("*MATERIAL_DEFINITION*BASE_COLOR SET 0.5 0.3 0.15 1"));
        QCOMPARE(get("COLOR_CORRECTION"), QStringLiteral("0"));
        QCOMPARE(get("TONEMAPPING*SATURATION"), QStringLiteral("1"));
        QCOMPARE(get("TONEMAPPING*LIFT"), QStringLiteral("0 0 0"));
        if (!m_renderer)
            QSKIP("no QRhi backend: the frames are not rendered");
        struct Rgb {
            double r = 0, g = 0, b = 0;
        };
        // The rectangle's centre as linear light (the default output encodes c^(1/2.2)).
        auto centre = [&] {
            Scene *scene = fx.in.runtime().scene(Handle(s.mid(1).toInt()));
            render::EvalOptions eo;
            eo.animate = false;
            eo.v4 = v4Settings(*scene);
            const render::EvaluatedScene evaluated = render::SceneEvaluator::evaluate(fx.in.runtime().mirror(*scene).live(), eo);
            render::RenderOptions options;
            options.size = QSize(320, 180);
            const render::RenderResult r = m_renderer->render(evaluated, options);
            Rgb c;
            if (!r.ok)
                return c;
            const QRgb px = r.image.convertToFormat(QImage::Format_RGBA8888).pixel(160, 90);
            c = {std::pow(qRed(px) / 255.0, 2.2), std::pow(qGreen(px) / 255.0, 2.2), std::pow(qBlue(px) / 255.0, 2.2)};
            return c;
        };
        auto same = [](const Rgb &a, const Rgb &b) {
            auto code = [](double x) { return 255 * std::pow(std::clamp(x, 0.0, 1.0), 1 / 2.2); };
            return std::abs(code(a.r) - code(b.r)) <= 3 && std::abs(code(a.g) - code(b.g)) <= 3 && std::abs(code(a.b) - code(b.b)) <= 3;
        };
        auto text = [](const Rgb &c) { return QStringLiteral("%1 %2 %3").arg(c.r).arg(c.g).arg(c.b); };
#define SAME(a, b) QVERIFY2(same(a, b), qPrintable(text(a) + QStringLiteral(" / ") + text(b)))
        const Rgb x = centre();
        QVERIFY2(x.r > 0.1 && x.r < 0.6 && x.g < x.r && x.b < x.g && x.b > 0.01, qPrintable(text(x)));
        // Without the switch the values change nothing.
        set("TONEMAPPING*EXPOSURE", "1");
        SAME(centre(), x);
        set("COLOR_CORRECTION", "1");
        SAME(centre(), (Rgb{2 * x.r, 2 * x.g, 2 * x.b}));
        set("TONEMAPPING*EXPOSURE", "0");
        SAME(centre(), x);
        // Saturation 0: the Rec. 709 luma in every channel.
        set("TONEMAPPING*SATURATION", "0");
        const double luma = 0.2126 * x.r + 0.7152 * x.g + 0.0722 * x.b;
        SAME(centre(), (Rgb{luma, luma, luma}));
        set("TONEMAPPING*SATURATION", "1");
        // Contrast about the pivot 1.146.
        set("TONEMAPPING*CONTRAST", "1.5");
        auto contrast = [](double v) { return 1.146 * std::pow(v / 1.146, 1.5); };
        SAME(centre(), (Rgb{contrast(x.r), contrast(x.g), contrast(x.b)}));
        set("TONEMAPPING*CONTRAST", "1");
        // Gain, lift, gamma: (x · gain + lift) ^ gamma per channel.
        set("TONEMAPPING*GAIN", "0.5 1 1");
        set("TONEMAPPING*LIFT", "0 0.1 0");
        set("TONEMAPPING*GAMMA", "1 1 0.5");
        const Rgb graded{x.r * 0.5, x.g + 0.1, std::sqrt(x.b)};
        SAME(centre(), graded);
        // Saved with the scene.
        const QString uuid = fx.run(QStringLiteral("SCENE SAVE_AS \"%1\" \"%2/cc_v4\"").arg(s, kFolder));
        QVERIFY2(uuid.startsWith(u'<'), qPrintable(uuid));
        fx.run(QStringLiteral("SCENE CLOSE \"%1\" DEFAULT").arg(s));
        s = fx.run(QStringLiteral("SCENE LOAD \"%1\" -1").arg(uuid));
        QVERIFY2(s.startsWith(u'#'), qPrintable(s));
        QCOMPARE(get("COLOR_CORRECTION"), QStringLiteral("1"));
        QCOMPARE(get("TONEMAPPING*GAIN"), QStringLiteral("0.5 1 1"));
        QCOMPARE(get("TONEMAPPING*LIFT"), QStringLiteral("0 0.1 0"));
        QCOMPARE(get("TONEMAPPING*GAMMA"), QStringLiteral("1 1 0.5"));
        SAME(centre(), graded);
        set("COLOR_CORRECTION", "0");
        SAME(centre(), x);
#undef SAME
    }

    // The render sequence (BACKGROUND*ALPHA): the command and its file field, and the frame's
    // key (its alpha) in the three sequences drawn — AUTO_KEY (the geometry's alpha), FULLSCREEN
    // (1 everywhere, over the background colour) and OVERLAY (only what has a Key function).
    void renderSequence_data()
    {
        QTest::addColumn<bool>("v4");
        QTest::newRow("V3") << false;
        QTest::newRow("V4") << true;
    }
    void renderSequence()
    {
        QFETCH(bool, v4);
        setDefaultEngine(v4 ? "V4" : "V3");
        Fixture fx;
        QString s = fx.newScene();
        auto get = [&](const QString &of, const char *property) { return fx.run(QStringLiteral("%1*%2 GET").arg(of, QLatin1String(property))); };
        auto set = [&](const QString &of, const char *property, const char *value) {
            return fx.run(QStringLiteral("%1*%2 SET %3").arg(of, QLatin1String(property), QLatin1String(value)));
        };
        auto stored = [&](const QString &of) {
            Scene *scene = fx.in.runtime().scene(Handle(of.mid(1).toInt()));
            const codec::Element *e = scene && scene->document() ? scene->document()->child(0x06B0) : nullptr;
            e = e ? e->child(0x06B0) : nullptr;
            e = e ? e->child(0x0695) : nullptr;
            return e && e->payloadSize() == 4 ? int(qFromLittleEndian<quint32>(e->payload().constData())) : -1;
        };
        auto reload = [&](const char *name) {
            const QString uuid = fx.run(QStringLiteral("SCENE SAVE_AS \"%1\" \"%2/%3_%4\"").arg(s, kFolder, QLatin1String(name), v4 ? QStringLiteral("v4") : QStringLiteral("v3")));
            if (!uuid.startsWith(u'<'))
                return false;
            fx.run(QStringLiteral("SCENE CLOSE \"%1\" DEFAULT").arg(s));
            s = fx.run(QStringLiteral("SCENE LOAD \"%1\" -1").arg(uuid));
            return s.startsWith(u'#');
        };

        // The command: a new scene is AUTO_KEY (4 in the file); SET answers nothing, GET the name.
        QCOMPARE(get(s, "BACKGROUND*ALPHA"), QStringLiteral("AUTO_KEY"));
        QCOMPARE(stored(s), 4);
        QCOMPARE(set(s, "BACKGROUND*COLOR*COLOR", "0.2 0.4 0.6"), QString());
        QCOMPARE(get(s, "BACKGROUND*COLOR*ALPHA"), QStringLiteral("0"));
        QCOMPARE(set(s, "BACKGROUND*ALPHA", "OVERLAY"), QString());
        QCOMPARE(get(s, "BACKGROUND*ALPHA"), QStringLiteral("OVERLAY"));
        QCOMPARE(stored(s), 2);
        QCOMPARE(get(s, "BACKGROUND*COLOR*ALPHA"), QStringLiteral("0"));
        // FULLSCREEN makes the background material opaque (its alpha 100); leaving it, 0 again.
        QCOMPARE(set(s, "BACKGROUND*ALPHA", "FULLSCREEN"), QString());
        QCOMPARE(stored(s), 1);
        QCOMPARE(get(s, "BACKGROUND*COLOR*ALPHA"), QStringLiteral("100"));
        QVERIFY(reload("rs_full"));
        QCOMPARE(get(s, "BACKGROUND*ALPHA"), QStringLiteral("FULLSCREEN"));
        QCOMPARE(stored(s), 1);
        QCOMPARE(get(s, "BACKGROUND*COLOR*ALPHA"), QStringLiteral("100"));
        QCOMPARE(get(s, "BACKGROUND*COLOR*COLOR"), QStringLiteral("0.200000 0.400000 0.600000 1.000000"));
        QCOMPARE(set(s, "BACKGROUND*ALPHA", "AUTO_KEY"), QString());
        QCOMPARE(get(s, "BACKGROUND*COLOR*ALPHA"), QStringLiteral("0"));
        // A sequence OBC does not draw is kept all the same.
        QCOMPARE(set(s, "BACKGROUND*ALPHA", "VIRTUAL"), QString());
        QCOMPARE(get(s, "BACKGROUND*ALPHA"), QStringLiteral("VIRTUAL"));
        QCOMPARE(stored(s), 0);
        QVERIFY(reload("rs_virtual"));
        QCOMPARE(get(s, "BACKGROUND*ALPHA"), QStringLiteral("VIRTUAL"));
        QCOMPARE(set(s, "BACKGROUND*ALPHA", "MULTILAYER_EXTERNAL_VS"), QString());
        QCOMPARE(get(s, "BACKGROUND*ALPHA"), QStringLiteral("MULTILAYER_EXTERNAL_VS"));
        QCOMPARE(set(s, "BACKGROUND*ALPHA", "OVERLAY"), QString());
        QVERIFY(reload("rs_overlay"));
        QCOMPARE(get(s, "BACKGROUND*ALPHA"), QStringLiteral("OVERLAY"));
        QCOMPARE(set(s, "BACKGROUND*ALPHA", "AUTO_KEY"), QString());

        // The frames: a rectangle without a Key function on the left, one with it on the right,
        // and under that one a sub-container below it.
        if (!m_renderer)
            QSKIP("no QRhi backend: the frames are not rendered");
        const QString plain = fx.create(s, QStringLiteral("plain"));
        QVERIFY(!isError(fx.run(plain + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"))));
        set(plain, "TRANSFORMATION*POSITION", "-150 60 0");
        const QString keyed = fx.create(s, QStringLiteral("keyed"));
        QVERIFY(!isError(fx.run(keyed + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"))));
        set(keyed, "TRANSFORMATION*POSITION", "150 60 0");
        const QString child = fx.run(QStringLiteral("%1*TREE CREATE DOWN %2").arg(s, keyed));
        QVERIFY2(child.startsWith(u'#'), qPrintable(child));
        QVERIFY(!isError(fx.run(child + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"))));
        set(child, "TRANSFORMATION*POSITION", "0 -130 0");
        auto addKey = [&] { return !isError(fx.run(keyed + QStringLiteral("*KEY SET KEY*KEY"))); };
        QVERIFY(addKey());

        Scene *scene = fx.in.runtime().scene(Handle(s.mid(1).toInt()));
        QVERIFY(scene);
        const QSize size(480, 270);
        struct Pixels {
            QImage image;
            QRgb plain = 0, keyed = 0, child = 0, background = 0;
        };
        auto frame = [&] {
            render::EvalOptions eo;
            eo.animate = false;
            eo.v4 = v4Settings(*scene);
            const render::EvaluatedScene evaluated = render::SceneEvaluator::evaluate(fx.in.runtime().mirror(*scene).live(), eo);
            render::RenderOptions options;
            options.size = size;
            options.keepAlpha = true; // the key of a classic frame too
            const render::RenderResult r = m_renderer->render(evaluated, options);
            Pixels p;
            if (!r.ok)
                return p;
            p.image = r.image.convertToFormat(QImage::Format_RGBA8888);
            const render::Mat4d vp = evaluated.camera.viewProjection();
            auto at = [&](double x, double y) {
                const render::Vec3d c = vp.mapPoint({x, y, 0});
                return p.image.pixel(std::clamp(int((c.x + 1) / 2 * size.width()), 0, size.width() - 1),
                                     std::clamp(int((1 - c.y) / 2 * size.height()), 0, size.height() - 1));
            };
            p.plain = at(-150, 60);
            p.keyed = at(150, 60);
            p.child = at(150, -70);
            p.background = p.image.pixel(3, 3);
            return p;
        };
        // A pixel as "r g b a"; the frames are premultiplied, so a white object with the key k
        // reads k k k k, and white without key 255 255 255 0.
        auto text = [](QRgb c) { return QStringLiteral("%1 %2 %3 %4").arg(qRed(c)).arg(qGreen(c)).arg(qBlue(c)).arg(qAlpha(c)); };
        auto near = [](QRgb c, int r, int g, int b, int a, int tolerance = 2) {
            return std::abs(qRed(c) - r) <= tolerance && std::abs(qGreen(c) - g) <= tolerance && std::abs(qBlue(c) - b) <= tolerance
                && std::abs(qAlpha(c) - a) <= tolerance;
        };
#define PIXEL(c, r, g, b, a) QVERIFY2(near(c, r, g, b, a), qPrintable(QStringLiteral(#c ": ") + text(c)))

        // AUTO_KEY: the key is the geometry; a Key function with its defaults changes nothing.
        Pixels p = frame();
        QVERIFY(!p.image.isNull());
        const QImage automatic = p.image;
        PIXEL(p.plain, 255, 255, 255, 255);
        PIXEL(p.keyed, 255, 255, 255, 255);
        PIXEL(p.child, 255, 255, 255, 255);
        PIXEL(p.background, 0, 0, 0, 0);
        QVERIFY(!isError(fx.run(keyed + QStringLiteral("*KEY DELETE"))));
        QVERIFY2(frame().image == automatic, "a default Key function changes an AUTO_KEY frame");
        QVERIFY(addKey());
        // … and its switches apply: no key, no colour, a key of its own.
        set(keyed, "KEY*DRAW_KEY", "0");
        p = frame();
        PIXEL(p.keyed, 255, 255, 255, 0);
        PIXEL(p.child, 255, 255, 255, 0);
        PIXEL(p.plain, 255, 255, 255, 255);
        set(keyed, "KEY*DRAW_KEY", "1");
        set(keyed, "KEY*DRAW_RGB", "0");
        p = frame();
        PIXEL(p.keyed, 0, 0, 0, 255);
        set(keyed, "KEY*DRAW_RGB", "1");
        set(keyed, "KEY*AUTOMATIC_ALPHA", "0");
        set(keyed, "KEY*ALPHA", "50");
        p = frame();
        PIXEL(p.keyed, 255, 255, 255, 128);
        set(keyed, "KEY*AUTOMATIC_ALPHA", "1"); // ALPHA 50 stays: without effect in V3, applied in V4 (RQ§2.2)
        if (v4) {
            p = frame();
            PIXEL(p.keyed, 255, 255, 255, 128);
            set(keyed, "KEY*ALPHA", "100");
        }
        QVERIFY2(frame().image == automatic, "Key ALPHA applies with AUTOMATIC_ALPHA on");

        // OVERLAY: only the container with the Key function (and its sub-container) is in the
        // key; the other one still shows its colour; the fill is cleared to the background
        // colour with the key 0 (RQ§4 item 1; the V4 colour 0.2 0.4 0.6 reads 123 168 202).
        const int bgR = v4 ? 123 : 51, bgG = v4 ? 168 : 102, bgB = v4 ? 202 : 153;
        QCOMPARE(set(s, "BACKGROUND*ALPHA", "OVERLAY"), QString());
        p = frame();
        PIXEL(p.plain, 255, 255, 255, 0);
        PIXEL(p.keyed, 255, 255, 255, 255);
        PIXEL(p.child, 255, 255, 255, 255);
        PIXEL(p.background, bgR, bgG, bgB, 0);
        const QImage overlay = p.image;
        set(keyed, "KEY*AUTOMATIC_ALPHA", "0");
        p = frame();
        PIXEL(p.keyed, 255, 255, 255, v4 ? 255 : 128); // V4: ALPHA is back at 100
        set(keyed, "KEY*AUTOMATIC_ALPHA", "1");
        set(keyed, "KEY*DRAW_RGB", "0");
        p = frame();
        PIXEL(p.keyed, bgR, bgG, bgB, 255); // no colour drawn: the cleared background shows
        set(keyed, "KEY*DRAW_RGB", "1");
        set(keyed, "KEY*DRAW_KEY", "0");
        p = frame();
        PIXEL(p.keyed, 255, 255, 255, 0);
        set(keyed, "KEY*DRAW_KEY", "1");
        set(keyed, "KEY*ACTIVE", "0");
        p = frame();
        PIXEL(p.keyed, 255, 255, 255, 0);
        PIXEL(p.child, 255, 255, 255, 0);
        set(keyed, "KEY*ACTIVE", "1");

        // FULLSCREEN: the key is 1 everywhere, over the background colour, whatever the Key
        // function says.
        set(keyed, "KEY*DRAW_KEY", "0");
        QCOMPARE(set(s, "BACKGROUND*ALPHA", "FULLSCREEN"), QString());
        p = frame();
        PIXEL(p.plain, 255, 255, 255, 255);
        PIXEL(p.keyed, 255, 255, 255, 255);
        PIXEL(p.child, 255, 255, 255, 255);
        PIXEL(p.background, bgR, bgG, bgB, 255);
        for (int y = 0; y < p.image.height(); ++y)
            for (int x = 0; x < p.image.width(); ++x)
                if (qAlpha(p.image.pixel(x, y)) != 255)
                    QFAIL(qPrintable(QStringLiteral("FULLSCREEN: key %1 at %2, %3").arg(qAlpha(p.image.pixel(x, y))).arg(x).arg(y)));
        set(keyed, "KEY*DRAW_KEY", "1");

        // VIRTUAL draws the OVERLAY picture for the same background alpha (RQ§2.1).
        QCOMPARE(set(s, "BACKGROUND*ALPHA", "VIRTUAL"), QString());
        QVERIFY2(frame().image == overlay, "VIRTUAL is not drawn as OVERLAY");
        QCOMPARE(set(s, "BACKGROUND*ALPHA", "AUTO_KEY"), QString());
        QVERIFY2(frame().image == automatic, "back to AUTO_KEY: another frame");
#undef PIXEL
    }

    // The other objects a command makes from the parts: key, expert, extrusion, a shader,
    // a scene plugin, an event, a float channel on a plugin parameter.
    void otherParts()
    {
        setDefaultEngine("V3");
        Fixture f;
        const QString s = f.newScene();
        const QString c = f.create(s, QStringLiteral("box"));
        QVERIFY(!isError(f.run(c + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"))));
        QVERIFY(!isError(f.run(c + QStringLiteral("*KEY SET KEY*KEY"))));
        f.run(c + QStringLiteral("*KEY*ALPHA SET 40"));
        QCOMPARE(f.run(c + QStringLiteral("*KEY*ALPHA GET")), QStringLiteral("40"));
        QVERIFY(!isError(f.run(c + QStringLiteral("*EXPERT SET EXPERT*EXPERT"))));
        f.run(c + QStringLiteral("*EXPERT*WIREFRAME_WIDTH SET 2.5"));
        QCOMPARE(f.run(c + QStringLiteral("*EXPERT*WIREFRAME_WIDTH GET")), QStringLiteral("2.5"));
        f.run(c + QStringLiteral("*EXPERT*BACKSIDE SET 1"));
        QCOMPARE(f.run(c + QStringLiteral("*EXPERT*BACKSIDE GET")), QStringLiteral("1"));
        QVERIFY(!isError(f.run(c + QStringLiteral("*EXTRUSION SET EXTRUSION*EXTRUSION"))));
        f.run(c + QStringLiteral("*EXTRUSION*PATH*DEPTH SET 25"));
        QCOMPARE(f.run(c + QStringLiteral("*EXTRUSION*PATH*DEPTH GET")), QStringLiteral("25"));
        QVERIFY(!isError(f.run(c + QStringLiteral("*SHADER SET BUILT_IN*SHADER*SoftMask"))));
        QVERIFY(!f.run(c + QStringLiteral("*SHADER GET")).isEmpty());
        f.run(s + QStringLiteral("*STAGE ADD Main"));
        const QString width = c + QStringLiteral("*GEOM*ANIMATION*CHANNEL_FORCED*$Main$width");
        QVERIFY2(f.run(width + QStringLiteral(" ADD_VALUE 0 100")).startsWith(u'#'), qPrintable(f.run(width + QStringLiteral(" ADD_VALUE 0 100"))));
        QVERIFY(f.run(width + QStringLiteral(" ADD_VALUE 1 300")).startsWith(u'#'));
        QVERIFY(f.run(width + QStringLiteral("*KEYN*1*DATA GET")).contains(QLatin1String("300.000000 0.000000 100000.000000")));
        QVERIFY(!isError(f.run(s + QStringLiteral("*STAGE*$Main*EVENT ADD_AT_TIME 1 stop1 STOP"))));
        const QString stop = f.run(s + QStringLiteral("*STAGE*$Main*EVENT_CHANNEL*KEYN*0*DATA GET"));
        QVERIFY2(!isError(stop), qPrintable(stop));

        const QString uuid = f.run(QStringLiteral("SCENE SAVE_AS \"%1\" \"%2/own_parts\"").arg(s, kFolder));
        QVERIFY2(uuid.startsWith(u'<'), qPrintable(uuid));
        f.run(QStringLiteral("SCENE CLOSE \"%1\" DEFAULT").arg(s));
        const QString l = f.run(QStringLiteral("SCENE LOAD \"%1\" -1").arg(uuid));
        QVERIFY2(l.startsWith(u'#'), qPrintable(l));
        const QString k = f.named(l, QStringLiteral("box"));
        QVERIFY(!k.isEmpty());
        QCOMPARE(f.run(k + QStringLiteral("*KEY*ALPHA GET")), QStringLiteral("40"));
        QCOMPARE(f.run(k + QStringLiteral("*EXPERT*WIREFRAME_WIDTH GET")), QStringLiteral("2.5"));
        QCOMPARE(f.run(k + QStringLiteral("*EXPERT*BACKSIDE GET")), QStringLiteral("1"));
        QCOMPARE(f.run(k + QStringLiteral("*EXTRUSION*PATH*DEPTH GET")), QStringLiteral("25"));
        QVERIFY(!f.run(k + QStringLiteral("*SHADER GET")).isEmpty());
        QVERIFY(f.run(l + QStringLiteral("*STAGE GET ALL")).contains(QLatin1String("width")));
        QCOMPARE(f.run(l + QStringLiteral("*STAGE*$Main*EVENT_CHANNEL*KEYN*0*DATA GET")), stop);
    }
};

int main(int argc, char **argv)
{
    // Settings, data and the plugin host's state stay in a directory of this run.
    QTemporaryDir home;
    qputenv("XDG_CONFIG_HOME", home.path().toLocal8Bit() + "/config");
    qputenv("XDG_DATA_HOME", home.path().toLocal8Bit() + "/data");
    qputenv("OBC_PLUGIN_STATE_DIR", home.path().toLocal8Bit() + "/state");
    QLoggingCategory::setFilterRules(QStringLiteral("obc.plugin*.info=false")); // one line per loaded module
    QGuiApplication app(argc, argv);
    TestOwnData test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_own_data.moc"
