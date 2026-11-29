// The FBX reader (src/codec/FbxFile.h) on our own test files: a two-bone skinned
// strip with an animated bend, a textured material and an animated null, written
// as glTF (tests/data/fbx/obc_fbx_skin.gltf) and converted to binary and ASCII
// FBX 7.5 with the assimp command-line tool.
#include "codec/FbxFile.h"

#include <QFile>
#include <QTest>

using namespace obc::codec;

namespace {
QByteArray readFile(const QString &name)
{
    QFile f(QStringLiteral(OBC_TEST_DATA "/fbx/") + name);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}
const fbx::Model *byName(const fbx::Scene &s, const QString &name)
{
    for (const fbx::Model &m : s.models)
        if (m.name == name)
            return &m;
    return nullptr;
}
} // namespace

class TstCodecFbx : public QObject
{
    Q_OBJECT

private slots:
    void rejects()
    {
        fbx::Document d;
        QString err;
        QVERIFY(!fbx::parse(QByteArray("o cube\nv 0 0 0\n"), &d, &err));
        QVERIFY(!err.isEmpty());
        QVERIFY(!fbx::isFbx(QByteArray(100, 'x')));
        // A truncated binary file fails cleanly.
        const QByteArray bin = readFile(QStringLiteral("obc_fbx_skin_bin.fbx"));
        QVERIFY(bin.size() > 1000);
        for (qsizetype cut : {qsizetype(30), qsizetype(200), bin.size() / 2}) {
            fbx::Scene s;
            QString e;
            fbx::load(bin.left(cut), &s, &e); // must not crash
        }
    }

    void asciiSyntax()
    {
        const QByteArray text = "; c\nFBXHeaderExtension:  {\n\tFBXVersion: 7400\n}\nObjects:  {\n\tGeometry: 5, \"Geometry::g\", \"Mesh\" {\n"
                                "\t\tVertices: *6 {\n\t\t\ta: 0,0,0,1,\n2.5,-3e1\n\t\t}\n\t\tPolygonVertexIndex: *3 {\n\t\t\ta: 0,1,-3\n\t\t}\n"
                                "\t\tLayerElementUV: 0 {\n\t\t\tName: \"map &quot;1&quot;\"\n\t\t\tMappingInformationType: \"ByPolygonVertex\"\n"
                                "\t\t\tReferenceInformationType: \"IndexToDirect\"\n\t\t\tUV: *2 {\n a: 0.5,1\n}\n\t\t\tUVIndex: *3 {\n a: 0,0,0\n}\n\t\t}\n\t}\n"
                                "\tModel: 7, \"Model::m\", \"Mesh\" {\n\t\tShading: T\n\t\tProperties70:  {\n"
                                "\t\t\tP: \"Lcl Translation\", \"Lcl Translation\", \"\", \"A\",1,2,3\n\t\t}\n\t}\n}\n"
                                "Connections:  {\n\tC: \"OO\",5,7\n\tC: \"OO\",7,0\n}\n";
        fbx::Scene s;
        QString err;
        QVERIFY2(fbx::load(text, &s, &err), qPrintable(err));
        QCOMPARE(s.version, 7400);
        QCOMPARE(s.roots, QList<qint64>{7});
        const fbx::Model &m = s.models[7];
        QCOMPARE(m.name, QStringLiteral("m"));
        QCOMPARE(m.translation, (fbx::Vec3{1, 2, 3}));
        QCOMPARE(m.geometry, 5);
        const fbx::Mesh &g = s.meshes[5];
        QCOMPARE(g.vertices, (QList<double>{0, 0, 0, 1, 2.5, -30}));
        QCOMPARE(g.polygonVertexIndex, (QList<qint64>{0, 1, -3}));
        QCOMPARE(g.uvs.size(), 1);
        QCOMPARE(g.uvs[0].name, QStringLiteral("map \"1\""));
        QCOMPARE(g.uvs[0].index.size(), 3);
    }

    void skinned_data()
    {
        QTest::addColumn<QString>("file");
        QTest::newRow("binary") << QStringLiteral("obc_fbx_skin_bin.fbx");
        QTest::newRow("ascii") << QStringLiteral("obc_fbx_skin_ascii.fbx");
    }

    void skinned()
    {
        QFETCH(QString, file);
        const QByteArray data = readFile(file);
        QVERIFY(fbx::isFbx(data));
        fbx::Scene s;
        QString err;
        QVERIFY2(fbx::load(data, &s, &err), qPrintable(err));
        QCOMPARE(s.version, 7500);
        QCOMPARE(s.settings.upAxis, 1);

        const fbx::Model *strip = byName(s, QStringLiteral("obc_strip"));
        const fbx::Model *root = byName(s, QStringLiteral("obc_bone_root"));
        const fbx::Model *tip = byName(s, QStringLiteral("obc_bone_tip"));
        const fbx::Model *mover = byName(s, QStringLiteral("obc_mover"));
        const fbx::Model *child = byName(s, QStringLiteral("obc_child"));
        QVERIFY(strip && root && tip && mover && child);
        QCOMPARE(tip->parent, root->id);
        QCOMPARE(child->parent, mover->id);
        QCOMPARE(mover->children, QList<qint64>{child->id});
        QCOMPARE(child->translation, (fbx::Vec3{0, 0, 3}));
        QCOMPARE(child->scaling, (fbx::Vec3{2, 2, 2}));
        QCOMPARE(tip->translation, (fbx::Vec3{0, 1, 0}));

        // The mesh: 10 control points, 8 triangles, one UV set, one material with a texture.
        QVERIFY(strip->geometry != 0);
        const fbx::Mesh &mesh = s.meshes[strip->geometry];
        QCOMPARE(mesh.vertices.size(), 30);
        QCOMPARE(mesh.polygonVertexIndex.size(), 24);
        int polygons = 0;
        for (qint64 i : mesh.polygonVertexIndex)
            polygons += i < 0;
        QCOMPARE(polygons, 8);
        QCOMPARE(mesh.uvs.size(), 1);
        QCOMPARE(mesh.normals.size(), 1);
        QVERIFY(!mesh.uvs[0].values.isEmpty());
        QCOMPARE(strip->materials.size(), 1);
        const fbx::Material &mat = s.materials[strip->materials[0]];
        QCOMPARE(mat.name, QStringLiteral("obc_mat"));
        QVERIFY(mat.props.contains("DiffuseColor"));
        QVERIFY(std::abs(mat.props["DiffuseColor"][0] - 0.8) < 1e-5);
        QVERIFY2(!mat.textures.isEmpty(), "the material has a texture");
        const fbx::Texture &tex = s.textures[*mat.textures.begin()];
        QVERIFY(tex.fileName.endsWith(QLatin1String("obc_fbx_tex.png")) || tex.relativeFileName.endsWith(QLatin1String("obc_fbx_tex.png")));

        // The skin: two clusters whose weights add up to 1 on every control point.
        QCOMPARE(mesh.skins.size(), 1);
        const fbx::Skin &skin = s.skins[mesh.skins[0]];
        QCOMPARE(skin.geometry, mesh.id);
        QCOMPARE(skin.clusters.size(), 2);
        QList<double> sum(10, 0.0);
        QSet<qint64> bones;
        for (const fbx::Cluster &c : skin.clusters) {
            bones.insert(c.bone);
            QCOMPARE(c.indexes.size(), c.weights.size());
            for (int i = 0; i < c.indexes.size(); ++i)
                sum[c.indexes[i]] += c.weights[i];
            if (c.bone == tip->id)
                QVERIFY(std::abs(c.transformLink[13] - 1.0) < 1e-6); // the tip's bind position, y = 1
        }
        QCOMPARE(bones, (QSet<qint64>{root->id, tip->id}));
        for (double w : sum)
            QVERIFY(std::abs(w - 1.0) < 1e-5);

        // The animation: the tip's rotation about Z to 90 degrees, the mover's translation to (1, 2, 0).
        QCOMPARE(s.stacks.size(), 1);
        QCOMPARE(s.stacks[0].layers.size(), 1);
        const fbx::CurveNode *rot = nullptr, *move = nullptr;
        for (const fbx::CurveNode &n : s.stacks[0].layers[0].nodes) {
            if (n.target == tip->id && n.property == "Lcl Rotation")
                rot = &n;
            if (n.target == mover->id && n.property == "Lcl Translation")
                move = &n;
        }
        QVERIFY(rot && move);
        QVERIFY(rot->channels.contains("d|Z") && move->channels.contains("d|X") && move->channels.contains("d|Y"));
        const qint64 end = fbx::TicksPerSecond;
        QVERIFY(std::abs(fbx::evaluate(rot->channels["d|Z"], end) - 90.0) < 0.01);
        QVERIFY(std::abs(fbx::evaluate(rot->channels["d|Z"], 0)) < 0.01);
        QVERIFY(std::abs(fbx::evaluate(move->channels["d|X"], end / 2) - 1.0) < 0.01);
        QVERIFY(std::abs(fbx::evaluate(move->channels["d|Y"], end) - 2.0) < 0.01);
        QVERIFY(std::abs(fbx::evaluate(move->channels["d|Y"], end * 3 / 4) - 1.0) < 0.05);
    }

    void matrices()
    {
        fbx::Model m;
        m.rotationPivot = {1, 0, 0};
        // 90 degrees about Z around the pivot (1,0,0): the origin goes to (1,-1,0).
        const fbx::Mat4 x = fbx::localMatrix(m, {0, 0, 0}, {0, 0, 90}, {1, 1, 1});
        QVERIFY(std::abs(x[12] - 1) < 1e-9 && std::abs(x[13] + 1) < 1e-9 && std::abs(x[14]) < 1e-9);
        // Order XYZ: X is applied first. The Y axis after (90, 0, 90) is +Z then stays: (0,0,1).
        fbx::Model n;
        const fbx::Mat4 r = fbx::localMatrix(n, {5, 6, 7}, {90, 0, 90}, {2, 2, 2});
        QVERIFY(std::abs(r[4]) < 1e-9 && std::abs(r[5]) < 1e-9 && std::abs(r[6] - 2) < 1e-9);
        QCOMPARE(r[12], 5.0);
        QCOMPARE(r[14], 7.0);
    }
};

QTEST_GUILESS_MAIN(TstCodecFbx)
#include "tst_codec_fbx.moc"
