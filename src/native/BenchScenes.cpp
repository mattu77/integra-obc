#include "BenchScenes.h"

#include "AssetStore.h"
#include "Interpreter.h"

#include "codec/AssetPackage.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QTemporaryDir>

#include <cmath>
#include <cstdio>

namespace obc::native {

namespace {

const QString kFolder = QStringLiteral("/bench");

class Gen
{
public:
    Gen(const BenchSceneOptions &o)
        : m_opt(o)
        , m_rng(o.seed)
    {
        m_store = std::make_shared<MemoryAssetStore>();
        m_store->addFolder(kFolder);
        m_in.setAssetStore(m_store);
    }

    int count(int n) const { return std::max(1, int(std::lround(n * m_opt.scale))); }
    double uniform(double a, double b) { return a + (b - a) * m_rng.generateDouble(); }
    int pick(int n) { return int(m_rng.bounded(quint32(n))); }

    QString run(const QString &command)
    {
        ++m_commands;
        QElapsedTimer t;
        t.start();
        const Reply r = m_in.run(command, m_client);
        if (m_profile) {
            static const QRegularExpression h(QStringLiteral("#\\d+|<[^>]+>|\"[^\"]*\"|-?\\d+(\\.\\d+)?"));
            QString key = command;
            key.replace(h, QStringLiteral("_"));
            auto &e = m_times[key.left(60)];
            e.first += t.nsecsElapsed();
            ++e.second;
        }
        if (r.error && m_firstError.isEmpty())
            m_firstError = command + QStringLiteral(" -> ") + r.reason;
        return r.error ? QString() : r.payload;
    }
    QString f(double v) const { return QString::number(v, 'f', 3); }
    // A command run by runLater(), after the commands of every earlier list (`list` 0 or 1).
    void later(const QString &command, int list = 0) { m_later[list] << command; }
    void runLater()
    {
        for (QStringList &l : m_later) {
            for (const QString &command : std::as_const(l))
                run(command);
            l.clear();
        }
    }

    // A container under `parent` (0 = top level), after its last child.
    QString create(int parent)
    {
        QString c;
        QList<int> &kids = parent ? m_children[parent] : m_roots;
        if (kids.isEmpty())
            c = parent ? run(QStringLiteral("%1*TREE CREATE RIGHT %2").arg(m_scene, m_nodes[parent].loc))
                       : run(QStringLiteral("%1*TREE CREATE TOP").arg(m_scene));
        else
            c = run(QStringLiteral("%1*TREE CREATE BOTTOM %2").arg(m_scene, m_nodes[kids.last()].loc));
        if (c.isEmpty())
            return {};
        Node n;
        n.loc = c;
        n.depth = parent ? m_nodes[parent].depth + 1 : 1;
        m_nodes.append(n);
        const int id = int(m_nodes.size()) - 1;
        kids.append(id);
        return c;
    }

    // A tree of `n` containers, depth ≤ 8, spread over the output frame.
    void tree(int n)
    {
        m_nodes = {Node{}}; // [0]: the scene level
        for (int i = 0; i < n; ++i) {
            int parent = 0;
            if (i > 0 && pick(3) != 0) {
                parent = 1 + pick(int(m_nodes.size()) - 1);
                while (parent && m_nodes[parent].depth >= 8)
                    parent = m_nodes[parent].parent;
            }
            const QString c = create(parent);
            if (c.isEmpty())
                return;
            m_nodes.last().parent = parent;
            m_nodes.last().index = i;
            m_order.append(int(m_nodes.size()) - 1);
            const bool top = parent == 0;
            run(QStringLiteral("%1*NAME SET c%2").arg(c).arg(i));
            run(QStringLiteral("%1*TRANSFORMATION*POSITION SET %2 %3 %4")
                    .arg(c, f(top ? uniform(-800, 800) : uniform(-60, 60)), f(top ? uniform(-420, 420) : uniform(-40, 40)),
                         f(uniform(-50, 50))));
            if (top)
                run(QStringLiteral("%1*TRANSFORMATION*SCALING SET %2 %2 %2").arg(c, f(uniform(0.15, 0.5))));
        }
    }

    QStringList images(int big, int small, int bigSize)
    {
        // The images through the import path (NC§22): generated PNGs.
        QTemporaryDir tmp;
        QStringList out;
        for (int i = 0; i < big + small; ++i) {
            const int size = i < big ? bigSize : 256;
            QImage im(size, size, QImage::Format_RGBA8888);
            const QColor a = QColor::fromHsv(pick(360), 200, 255), b = QColor::fromHsv(pick(360), 255, 120);
            for (int y = 0; y < size; ++y) {
                uchar *row = im.scanLine(y);
                for (int x = 0; x < size; ++x) {
                    const bool check = ((x / 32) + (y / 32)) % 2 == 0;
                    const double t = double(x + y) / (2 * size);
                    const QColor &c = check ? a : b;
                    row[4 * x + 0] = uchar(c.red() * (1 - t) + 255 * t * 0.3);
                    row[4 * x + 1] = uchar(c.green() * (1 - t));
                    row[4 * x + 2] = uchar(c.blue());
                    row[4 * x + 3] = 255;
                }
            }
            const QString file = tmp.filePath(QStringLiteral("img%1.png").arg(i));
            im.save(file, "PNG", 100); // stored, not compressed: fast
            const QString name = QStringLiteral("%1_img%2").arg(m_opt.kind).arg(i);
            const QString loc = run(QStringLiteral("IMAGE IMPORT \"%1\" %2 \"%3\" NONE").arg(kFolder, name, file));
            QFile::remove(file);
            if (const auto id = m_store->idOf(kFolder + u'/' + name); id && !loc.isEmpty())
                out << id->toEngineString(true);
        }
        return out;
    }

    void directors(int n)
    {
        for (int i = 0; i < n; ++i)
            run(QStringLiteral("%1*STAGE ADD D%2").arg(m_scene).arg(i));
        m_dirs.clear();
        for (int i = 0; i < n; ++i)
            m_dirs << QStringLiteral("D%1").arg(i);
    }

    // `n` channels of 10 keys over the containers, cycling the property kinds;
    // every channel loops so that playback never ends (NF§5.2 P2).
    void channels(int n, bool withAlpha)
    {
        const QStringList kinds{QStringLiteral("POSITION"), QStringLiteral("ROTATION"), QStringLiteral("SCALING"), QStringLiteral("ALPHA")};
        int made = 0;
        for (int i = 0; made < n && i < 4 * n; ++i) {
            const int node = m_order.value(pick(int(m_order.size())));
            const QString c = m_nodes[node].loc;
            const QString kind = kinds[made % (withAlpha ? 4 : 3)];
            const QString dir = m_dirs[made % m_dirs.size()];
            QString ch;
            if (kind == QLatin1String("ALPHA")) {
                run(QStringLiteral("%1*ALPHA SET ALPHA*ALPHA").arg(c));
                ch = run(QStringLiteral("%1*ALPHA CREATE_ANIMATION_CHANNEL ALPHA %2").arg(c, dir));
            } else {
                ch = run(QStringLiteral("%1*TRANSFORMATION CREATE_ANIMATION_CHANNEL %2 %3").arg(c, kind, dir));
            }
            if (ch.isEmpty() || !ch.startsWith(u'#'))
                continue;
            for (int k = 0; k < 10; ++k) {
                const double t = k * 0.4;
                QString v;
                if (kind == QLatin1String("POSITION"))
                    v = QStringLiteral("%1 %2 %3").arg(f(uniform(-300, 300)), f(uniform(-200, 200)), f(uniform(-50, 50)));
                else if (kind == QLatin1String("ROTATION"))
                    v = QStringLiteral("%1 %2 %3").arg(f(uniform(0, 360)), f(uniform(0, 360)), f(uniform(0, 360)));
                else if (kind == QLatin1String("SCALING")) {
                    const double s = uniform(0.5, 1.5);
                    v = QStringLiteral("%1 %1 %1").arg(f(s));
                } else
                    v = f(uniform(20, 100));
                run(QStringLiteral("%1 ADD_VALUE %2 %3").arg(ch, f(t), v));
            }
            run(QStringLiteral("%1*POST_LOOP SET 1").arg(ch));
            run(QStringLiteral("%1*POST_LOOP_INFINITE SET 1").arg(ch));
            ++made;
        }
        m_channels = made;
    }

    BenchSceneResult save(const QString &outDir, QElapsedTimer &timer)
    {
        BenchSceneResult r;
        const QString uuid = run(QStringLiteral("SCENE SAVE_AS \"%1\" \"%2/%3\"").arg(m_scene, kFolder, m_opt.kind));
        bool ok = false;
        const codec::AssetId id = codec::AssetId::parse(uuid, &ok);
        if (!ok) {
            r.error = QStringLiteral("SAVE_AS failed: ") + m_firstError;
            return r;
        }
        QList<codec::AssetItem> items;
        m_store->fetchClosure(id, [&](QList<codec::AssetItem> l, QString) { items = l; });
        QDir().mkpath(outDir + u'/' + m_opt.kind);
        for (int i = 0; i < items.size(); ++i) {
            const QString path = i == 0 ? outDir + u'/' + m_opt.kind + QStringLiteral(".vdb")
                                        : outDir + u'/' + m_opt.kind + u'/' + items[i].id.toFileName() + QStringLiteral(".vdb");
            QFile out(path);
            if (!out.open(QIODevice::WriteOnly) || out.write(codec::vdbFromItem(items[i])) < 0) {
                r.error = QStringLiteral("cannot write ") + path;
                return r;
            }
            r.files << path;
        }
        r.ok = true;
        r.sceneFile = r.files.value(0);
        r.commands = m_commands;
        r.containers = int(m_order.size());
        r.seconds = timer.elapsed() / 1000.0;
        if (!m_firstError.isEmpty())
            r.error = QStringLiteral("first command error: ") + m_firstError; // reported, not fatal
        return r;
    }

    struct Node {
        QString loc;
        int depth = 0, parent = 0, index = 0;
    };

    BenchSceneOptions m_opt;
    QRandomGenerator m_rng;
    std::shared_ptr<MemoryAssetStore> m_store;
    Interpreter m_in;
    ClientContext m_client;
    QString m_scene;
    QList<Node> m_nodes;
    QHash<int, QList<int>> m_children;
    QList<int> m_roots;
    QList<int> m_order; // creation order (node indices)
    QStringList m_dirs;
    int m_channels = 0;
    int m_commands = 0;
    QString m_firstError;
    QStringList m_later[2];
    bool m_profile = qEnvironmentVariableIntValue("OBC_GEN_PROFILE") != 0;
    QHash<QString, QPair<qint64, int>> m_times; // command shape → total ns, count

public:
    void printProfile() const
    {
        QList<QPair<qint64, QString>> l;
        for (auto it = m_times.begin(); it != m_times.end(); ++it)
            l.append({it->first, QStringLiteral("%1 x%2 avg %3 us").arg(it.key()).arg(it->second).arg(it->first / 1000.0 / it->second, 0, 'f', 1)});
        std::sort(l.begin(), l.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
        for (int i = 0; i < l.size() && i < 25; ++i)
            std::fprintf(stderr, "%8.1f ms  %s\n", l[i].first / 1e6, qPrintable(l[i].second));
    }
};

QString text40(Gen &g, int i)
{
    static const QString words = QStringLiteral("Lorem ipsum dolor sit amet consectetur adipiscing elit sed do eiusmod tempor");
    const int start = g.pick(int(words.size()) - 40);
    Q_UNUSED(i);
    return words.mid(start, 40);
}

BenchSceneResult studio(Gen &g, const QString &outDir, QElapsedTimer &timer)
{
    // NB-2 (NF§5.1).
    g.m_scene = g.run(QStringLiteral("SCENE NEW \"\" \"\"")).section(u'*', 1);
    const QStringList imgs = g.images(g.count(64), g.count(256), g.m_opt.fullSizeImages ? 2048 : 512);
    g.tree(g.count(3000));
    const QStringList geoms{QStringLiteral("Rectangle"), QStringLiteral("Cube"), QStringLiteral("Sphere"), QStringLiteral("Cylinder"),
                            QStringLiteral("Torus"), QStringLiteral("Noggi"), QStringLiteral("2DRibbon")};
    QList<int> nodes = g.m_order;
    int next = 0;
    auto take = [&]() -> QString { return next < nodes.size() ? g.m_nodes[nodes[next++]].loc : QString(); };
    QStringList geometry;
    for (int i = 0; i < g.count(1500); ++i) {
        const QString c = take();
        const QString kind = geoms[i % geoms.size()];
        g.run(QStringLiteral("%1*GEOM SET BUILT_IN*GEOM*%2").arg(c, kind));
        if (kind == QLatin1String("Sphere"))
            g.run(QStringLiteral("%1*GEOM*tesselation SET 64").arg(c));
        else if (kind == QLatin1String("2DRibbon"))
            g.run(QStringLiteral("%1*GEOM*nofControlPoints SET 200").arg(c));
        geometry << c;
    }
    QStringList texts;
    for (int i = 0; i < g.count(300); ++i) {
        const QString c = take();
        g.run(QStringLiteral("%1*GEOM SET BUILT_IN*GEOM*TEXT").arg(c));
        g.run(QStringLiteral("%1*GEOM*UTF8_TEXT SET %2").arg(c, text40(g, i)));
        g.run(QStringLiteral("%1*TRANSFORMATION*SCALING SET 0.2 0.2 0.2").arg(c));
        texts << c;
    }
    // Materials on geometry: Phong with an image, PBR with a colour.
    for (int i = 0; i < g.count(300) && i < geometry.size(); ++i) {
        const QString c = geometry[i];
        const bool phong = i % 3 != 2;
        g.run(QStringLiteral("%1*MATERIAL_DEFINITION CREATE %2").arg(c, phong ? QStringLiteral("RenderSystemMaterialPhong")
                                                                            : QStringLiteral("RenderSystemMaterialPBR")));
        if (phong) {
            if (!imgs.isEmpty())
                g.run(QStringLiteral("%1*MATERIAL_DEFINITION*COLOR SET %2").arg(c, imgs[i % imgs.size()]));
            g.run(QStringLiteral("%1*MATERIAL_DEFINITION*DIFFUSE_COLOR SET %2 %3 %4").arg(c, g.f(g.uniform(0, 1)), g.f(g.uniform(0, 1)), g.f(g.uniform(0, 1))));
        } else {
            g.run(QStringLiteral("%1*MATERIAL_DEFINITION*BASE_COLOR SET %2 %3 %4 1").arg(c, g.f(g.uniform(0, 1)), g.f(g.uniform(0, 1)), g.f(g.uniform(0, 1))));
        }
    }
    // 16 V4 lights.
    for (int i = 0; i < 16; ++i) {
        const QString c = take();
        if (c.isEmpty())
            break;
        g.run(QStringLiteral("%1*LIGHT CREATE %2").arg(c, i < 8 ? QStringLiteral("PointLight") : i < 12 ? QStringLiteral("SpotLight")
                                                                                                    : QStringLiteral("DirectionalLight")));
    }
    // 60 function plugins: Autofollow chains of 5 and the others.
    int fn = 0;
    for (int chain = 0; fn < g.count(60) && chain < 6; ++chain)
        for (int k = 0; k < 5 && fn < g.count(60); ++k, ++fn)
            g.run(QStringLiteral("%1*FUNCTION SET BUILT_IN*FUNCTION*Autofollow").arg(geometry.value(chain * 7 + k)));
    const QStringList others{QStringLiteral("Grid"), QStringLiteral("Maxsize"), QStringLiteral("Justifier"), QStringLiteral("Advanced_Counter")};
    for (int i = 0; fn < g.count(60); ++i, ++fn) {
        const QString kind = others[i % others.size()];
        const QString c = (kind == QLatin1String("Grid")) ? geometry.value(100 + i) : texts.value(i % std::max(1, int(texts.size())));
        g.run(QStringLiteral("%1*FUNCTION SET BUILT_IN*FUNCTION*%2").arg(c, kind));
    }
    g.directors(20);
    g.channels(g.count(600), true);
    g.run(QStringLiteral("%1*GLOBALS*BLOOM SET 1").arg(g.m_scene));
    return g.save(outDir, timer);
}

BenchSceneResult classic(Gen &g, const QString &outDir, QElapsedTimer &timer)
{
    // NB-3 (NF§5.1).
    g.m_scene = g.run(QStringLiteral("SCENE NEW \"\" \"\"")).section(u'*', 1);
    g.run(QStringLiteral("%1*RENDERENGINE_VERSION SET V3").arg(g.m_scene));
    // 400 classic textures of 512².
    const QStringList textures = g.images(g.count(400), 0, 512);
    g.tree(g.count(2000));
    const QStringList geoms{QStringLiteral("Rectangle"), QStringLiteral("Cube"), QStringLiteral("Sphere"), QStringLiteral("Cylinder")};
    int texts = 0, textured = 0;
    for (int i = 0; i < g.m_order.size(); ++i) {
        const QString c = g.m_nodes[g.m_order[i]].loc;
        if (texts < g.count(500) && i % 4 == 3) {
            g.run(QStringLiteral("%1*GEOM SET BUILT_IN*GEOM*CLASSIC_TEXT").arg(c));
            g.run(QStringLiteral("%1*GEOM*TEXT SET %2").arg(c, text40(g, i)));
            ++texts;
        } else {
            g.run(QStringLiteral("%1*GEOM SET BUILT_IN*GEOM*%2").arg(c, geoms[i % geoms.size()]));
        }
        g.run(QStringLiteral("%1*MATERIAL CREATE").arg(c));
        g.run(QStringLiteral("%1*MATERIAL*COLOR SET %2 %3 %4").arg(c, g.f(g.uniform(0, 1)), g.f(g.uniform(0, 1)), g.f(g.uniform(0, 1))));
        if (textured < textures.size() && i % 5 == 0) {
            g.run(QStringLiteral("%1*IMAGE SET %2").arg(c, textures[textured]));
            g.run(QStringLiteral("%1*TEXTURE*MAPPING SET %2").arg(c, textured % 2 ? QStringLiteral("VERTEX") : QStringLiteral("LINEAR")));
            ++textured;
        }
    }
    for (int n = 1; n <= 8; ++n)
        g.run(QStringLiteral("%1*LIGHT%2*ACTIVE SET 1").arg(g.m_scene).arg(n));
    g.directors(40);
    g.channels(g.count(1200), false);
    return g.save(outDir, timer);
}

// NS-1 (specs/script/testing.md VT§6.2): the per-field script benchmark.
BenchSceneResult scripts(Gen &g, const QString &outDir, QElapsedTimer &timer)
{
    g.m_scene = g.run(QStringLiteral("SCENE NEW \"\" \"\"")).section(u'*', 1);
    g.m_nodes = {Gen::Node{}};
    g.directors(1);
    const QString perField = QStringLiteral(
        "dim n as Integer\n"
        "sub OnExecPerField()\n"
        "\tn += 1\n"
        "\tPosition.x = Sin(n * 0.05) * 50.0\n"
        "\tRotation.z = n Mod 360\n"
        "\tAlpha.Value = 50.0 + 50.0 * Cos(n * 0.01)\n"
        "\tIf n Mod %1 = 0 Then Geometry.PluginInstance.SetParameterDouble(\"width\", 10.0 + (n Mod 7))\n"
        "\tScene.Map[\"c\"] = n\n"
        "end sub\n").arg(qEnvironmentVariableIsSet("OBC_NS1_BURST_EVERY") ? qEnvironmentVariableIntValue("OBC_NS1_BURST_EVERY") : 50);
    const QString animated = QStringLiteral(
        "sub OnInitParameters()\n"
        "\tRegisterParameterDouble(\"v\", \"V\", 1.0, 0.0, 10.0)\n"
        "end sub\n"
        "sub OnParameterChanged(p As String)\n"
        "\tSendCommand(\"#\" & CStr(this.VizId) & \"*TRANSFORMATION*SCALING SET \" & CStr(GetParameterDouble(p)))\n"
        "end sub\n");
    QList<int> groups;
    int containers = 0;
    auto geometry = [&](const QString &c, int i) {
        g.run(QStringLiteral("%1*NAME SET s%2").arg(c).arg(i));
        g.run(QStringLiteral("%1*GEOM SET BUILT_IN*GEOM*Rectangle").arg(c));
        g.run(QStringLiteral("%1*ALPHA SET ALPHA*ALPHA").arg(c));
        g.run(QStringLiteral("%1*TRANSFORMATION*SCALING SET 0.3 0.3 0.3").arg(c));
        ++containers;
    };
    auto script = [&](const QString &c, const QString &source) {
        g.run(QStringLiteral("%1*SCRIPT SET SCRIPT*SCRIPT").arg(c));
        g.run(QStringLiteral("%1*SCRIPT*PLUGIN*SOURCE_CODE SET \"%2\"").arg(c, source));
        g.run(QStringLiteral("%1*SCRIPT*PLUGIN COMPILE").arg(c));
    };
    // 400 containers in 20 groups with the per-field script.
    for (int k = 0; k < 20; ++k) {
        const QString grp = g.create(0);
        g.run(QStringLiteral("%1*NAME SET group%2").arg(grp).arg(k));
        g.run(QStringLiteral("%1*TRANSFORMATION*POSITION SET %2 %3 0").arg(grp, g.f(-760 + 80 * k), g.f(-380)));
        const int parent = int(g.m_nodes.size()) - 1;
        for (int i = 0; i < 20; ++i) {
            const QString c = g.create(parent);
            geometry(c, k * 20 + i);
            g.run(QStringLiteral("%1*TRANSFORMATION*POSITION SET 0 %2 0").arg(c, g.f(38 * i)));
            script(c, perField);
        }
    }
    // 100 containers with an animated script parameter.
    const QString grp = g.create(0);
    g.run(QStringLiteral("%1*NAME SET animated").arg(grp));
    const int parent = int(g.m_nodes.size()) - 1;
    for (int i = 0; i < 100; ++i) {
        const QString c = g.create(parent);
        geometry(c, 400 + i);
        g.run(QStringLiteral("%1*TRANSFORMATION*POSITION SET %2 %3 0").arg(c, g.f(-800 + 16 * i), g.f(420)));
        script(c, animated);
        const QString forced = QStringLiteral("%1*SCRIPT*INSTANCE*ANIMATION*CHANNEL_FORCED*$%2$v").arg(c, g.m_dirs[0]);
        g.run(forced + QStringLiteral(" ADD_KEYFRAME"));
        QString ch;
        const QString all = g.run(QStringLiteral("%1*STAGE GET ALL").arg(g.m_scene));
        static const QRegularExpression channel(QStringLiteral("CChannelFloat (#\\d+) \"v\""));
        for (auto it = channel.globalMatch(all); it.hasNext();)
            ch = it.next().captured(1);
        if (ch.isEmpty())
            continue;
        g.run(QStringLiteral("%1 ADD_VALUE 0 0.5").arg(ch));
        g.run(QStringLiteral("%1 ADD_VALUE 10 1.5").arg(ch));
        g.run(QStringLiteral("%1*POST_LOOP SET 1").arg(ch));
        g.run(QStringLiteral("%1*POST_LOOP_INFINITE SET 1").arg(ch));
        ++g.m_channels;
    }
    // The scene script: a countdown text (the census pattern).
    const QString clock = g.create(0);
    g.run(QStringLiteral("%1*NAME SET clock").arg(clock));
    g.run(QStringLiteral("%1*GEOM SET BUILT_IN*GEOM*TEXT").arg(clock));
    g.run(QStringLiteral("%1*GEOM*UTF8_TEXT SET 00:00").arg(clock));
    g.run(QStringLiteral("%1*TRANSFORMATION*POSITION SET 600 400 0").arg(clock));
    ++containers;
    g.run(QStringLiteral("%1*SCRIPT*PLUGIN*SOURCE_CODE SET \"%2\"").arg(g.m_scene, QStringLiteral(
        "dim t as Integer\n"
        "dim clock as Container\n"
        "sub OnInit()\n"
        "\tclock = FindContainer(\"clock\")\n"
        "end sub\n"
        "sub OnExecPerField()\n"
        "\tt += 1\n"
        "\tdim rest as Integer\n"
        "\trest = 360000 - t\n"
        "\tdim s as Integer\n"
        "\ts = CInt(rest / 50) Mod 60\n"
        "\tdim txt as String\n"
        "\ttxt = CStr(CInt(rest / 3000)) & \":\"\n"
        "\tIf s < 10 Then txt = txt & \"0\"\n"
        "\ttxt = txt & CStr(s)\n"
        "\tIf clock <> null Then clock.Geometry.Text = txt\n"
        "end sub\n")));
    g.run(QStringLiteral("%1*SCRIPT*PLUGIN COMPILE").arg(g.m_scene));
    BenchSceneResult r = g.save(outDir, timer);
    r.containers = containers;
    return r;
}


// NB-P (specs/plugins/sdk/testing.md SKT A12): plugin instances at scale.
// 4000 containers; 3000 geometry plugins over the 18 geometry classes (300 with
// a parameter animated every frame); 2000 function plugins (120 Autofollow
// chains of 5, 300 Maxsize, 200 Justifier, 100 Grid, 100 CircleArrange, 300
// Advanced_Counter with animated values, 200 HideOnEmpty, 100 TextBG, 50
// BoundingActions, 50 Omo); 500 texts; the V3 variant ("nbp3") adds 300 shader
// stages (FilterColorBalance, SoftMask, ImageMask).
BenchSceneResult pluginScale(Gen &g, const QString &outDir, QElapsedTimer &timer, bool v3)
{
    g.m_scene = g.run(QStringLiteral("SCENE NEW \"\" \"\"")).section(u'*', 1);
    if (v3)
        g.run(QStringLiteral("%1*RENDERENGINE_VERSION SET V3").arg(g.m_scene));
    g.m_nodes = {Gen::Node{}};
    g.directors(8);
    const QStringList geoms{QStringLiteral("Noggi"),    QStringLiteral("Rectangle"), QStringLiteral("Circle"),   QStringLiteral("Ring"),
                            QStringLiteral("Fade_Rectangle"), QStringLiteral("Cube"), QStringLiteral("Cylinder"), QStringLiteral("Cylinder3"),
                            QStringLiteral("Sphere"),   QStringLiteral("Cone"),      QStringLiteral("Torus"),    QStringLiteral("Star"),
                            QStringLiteral("Filecard"), QStringLiteral("Arrow"),     QStringLiteral("Triangle"), QStringLiteral("Pointer"),
                            QStringLiteral("POLYGON"),  QStringLiteral("2DRibbon")};
    // The parameter of each class that the animated instances move (none for POLYGON).
    const QStringList animatedParam{QStringLiteral("width"),       QStringLiteral("width"),      QStringLiteral("radius"),
                                    QStringLiteral("OuterRadius"), QStringLiteral("width"),      QStringLiteral("size_X"),
                                    QStringLiteral("height"),      QStringLiteral("angle"),      QStringLiteral("rotation_lon"),
                                    QStringLiteral("height"),      QStringLiteral("RadiusCross"), QStringLiteral("StarInnerFactor"),
                                    QStringLiteral("width"),       QStringLiteral("Width"),      QStringLiteral("x1"),
                                    QStringLiteral("thick"),       QString(),                    QStringLiteral("controlPointY_2")};
    const QList<std::pair<double, double>> animatedRange{{60, 140},  {60, 140}, {20, 60},  {40, 70}, {60, 140}, {40, 120},
                                                         {40, 120},  {90, 360}, {0, 360},  {40, 120}, {10, 40}, {1.5, 4},
                                                         {60, 140},  {2, 12},   {-80, -20}, {1, 10},  {0, 0},   {-60, 60}};
    int containers = 0, geometry = 0, animated = 0, texts = 0, functions = 0, shaders = 0;
    auto make = [&](int parent, const QString &name) {
        const QString c = g.create(parent);
        if (!c.isEmpty()) {
            g.run(QStringLiteral("%1*NAME SET %2").arg(c, name));
            ++containers;
        }
        return c;
    };
    auto place = [&](const QString &c, double spreadX, double spreadY) {
        g.run(QStringLiteral("%1*TRANSFORMATION*POSITION SET %2 %3 0").arg(c, g.f(g.uniform(-spreadX, spreadX)), g.f(g.uniform(-spreadY, spreadY))));
    };
    QStringList geometryNodes;
    auto setGeometry = [&](const QString &c, bool animate) {
        const int k = geometry % int(geoms.size());
        g.run(QStringLiteral("%1*GEOM SET BUILT_IN*GEOM*%2").arg(c, geoms[k]));
        ++geometry;
        geometryNodes << c;
        if (!animate || animatedParam[k].isEmpty())
            return;
        // A forced channel of the parameter (A§4.2 B), its keys looping.
        const QString ch = QStringLiteral("%1*GEOM*ANIMATION*CHANNEL_FORCED*$%2$%3").arg(c, g.m_dirs[animated % g.m_dirs.size()], animatedParam[k]);
        for (int key = 0; key < 6; ++key)
            g.run(QStringLiteral("%1 ADD_VALUE %2 %3").arg(ch, g.f(key * 0.8), g.f(g.uniform(animatedRange[k].first, animatedRange[k].second))));
        g.run(QStringLiteral("%1*POST_LOOP SET 1").arg(ch));
        g.run(QStringLiteral("%1*POST_LOOP_INFINITE SET 1").arg(ch));
        ++animated;
        ++g.m_channels;
    };
    auto setText = [&](const QString &c, const QString &text) {
        if (v3) {
            g.run(QStringLiteral("%1*GEOM SET BUILT_IN*GEOM*CLASSIC_TEXT").arg(c));
            g.run(QStringLiteral("%1*GEOM*TEXT SET %2").arg(c, text));
        } else {
            g.run(QStringLiteral("%1*GEOM SET BUILT_IN*GEOM*TEXT").arg(c));
            g.run(QStringLiteral("%1*GEOM*UTF8_TEXT SET %2").arg(c, text));
        }
        g.run(QStringLiteral("%1*TRANSFORMATION*SCALING SET 0.2 0.2 0.2").arg(c));
        ++texts;
    };
    auto function = [&](const QString &c, const QString &cls) {
        g.later(QStringLiteral("%1*FUNCTION SET BUILT_IN*FUNCTION*%2").arg(c, cls));
        ++functions;
    };
    // A function parameter's channel: after the functions (the second deferred list).
    auto animateParam = [&](const QString &c, const QString &slot, const QString &param, double lo, double hi) {
        const QString ch = QStringLiteral("%1*%2*ANIMATION*CHANNEL_FORCED*$%3$%4").arg(c, slot, g.m_dirs[g.m_channels % g.m_dirs.size()], param);
        for (int key = 0; key < 6; ++key)
            g.later(QStringLiteral("%1 ADD_VALUE %2 %3").arg(ch, g.f(key * 0.8), g.f(g.uniform(lo, hi))), 1);
        g.later(QStringLiteral("%1*POST_LOOP SET 1").arg(ch), 1);
        g.later(QStringLiteral("%1*POST_LOOP_INFINITE SET 1").arg(ch), 1);
        ++g.m_channels;
    };
    auto moving = [&](const QString &c) { // a position channel: boxes and layouts change every frame
        const QString ch = g.run(QStringLiteral("%1*TRANSFORMATION CREATE_ANIMATION_CHANNEL POSITION %2").arg(c, g.m_dirs[g.m_channels % g.m_dirs.size()]));
        if (!ch.startsWith(u'#'))
            return;
        for (int key = 0; key < 6; ++key)
            g.run(QStringLiteral("%1 ADD_VALUE %2 %3 %4 0").arg(ch, g.f(key * 0.8), g.f(g.uniform(-60, 60)), g.f(g.uniform(-40, 40))));
        g.run(QStringLiteral("%1*POST_LOOP SET 1").arg(ch));
        g.run(QStringLiteral("%1*POST_LOOP_INFINITE SET 1").arg(ch));
        ++g.m_channels;
    };
    int n = 0;
    auto nextName = [&](const char *prefix) { return QStringLiteral("%1%2").arg(QLatin1String(prefix)).arg(n++); };
    const QString words = QStringLiteral("Lorem ipsum dolor sit amet consectetur adipiscing elit sed do eiusmod tempor");

    // 120 Autofollow chains of 5 geometry containers (the head of each moves).
    for (int i = 0; i < g.count(120); ++i) {
        const QString grp = make(0, nextName("chain"));
        place(grp, 800, 400);
        const int parent = int(g.m_nodes.size()) - 1;
        for (int k = 0; k < 5; ++k) {
            const QString c = make(parent, nextName("af"));
            setGeometry(c, false);
            if (k == 0)
                moving(c);
            function(c, QStringLiteral("Autofollow"));
            g.later(QStringLiteral("%1*FUNCTION*Autofollow*DEFAULT_DISTANCE SET 5").arg(c));
        }
    }
    // 100 Grid and 100 CircleArrange groups of 8 geometry children.
    for (const QString &arrange : {QStringLiteral("Grid"), QStringLiteral("CircleArrange")})
        for (int i = 0; i < g.count(100); ++i) {
            const QString grp = make(0, nextName(arrange == QLatin1String("Grid") ? "grid" : "circ"));
            place(grp, 800, 400);
            g.run(QStringLiteral("%1*TRANSFORMATION*SCALING SET 0.3 0.3 0.3").arg(grp));
            const int parent = int(g.m_nodes.size()) - 1;
            function(grp, arrange);
            if (arrange == QLatin1String("Grid")) {
                g.later(QStringLiteral("%1*FUNCTION*Grid*num_row SET 3").arg(grp));
                g.later(QStringLiteral("%1*FUNCTION*Grid*num_col SET 3").arg(grp));
                g.later(QStringLiteral("%1*FUNCTION*Grid*row_offset SET 120").arg(grp));
                g.later(QStringLiteral("%1*FUNCTION*Grid*col_offset SET 120").arg(grp));
            } else {
                g.later(QStringLiteral("%1*FUNCTION*CircleArrange*n_of_el SET 8").arg(grp));
            }
            for (int k = 0; k < 8; ++k)
                setGeometry(make(parent, nextName("ag")), animated < g.count(300) && k == 0);
        }
    // 300 Advanced_Counter texts (animated values), 300 Maxsize on texts (the first 300 of
    // 500), 200 HideOnEmpty over a counter text, 100 TextBG backgrounds behind a text.
    QStringList counters;
    for (int i = 0; i < g.count(300); ++i) {
        const QString grp = make(0, nextName("hoe"));
        place(grp, 800, 400);
        const int parent = int(g.m_nodes.size()) - 1;
        const QString t = make(parent, nextName("cnt"));
        setText(t, QStringLiteral("0"));
        function(t, QStringLiteral("Advanced_Counter"));
        animateParam(t, QStringLiteral("FUNCTION*Advanced_Counter"), QStringLiteral("fnumber"), -50, 1000);
        if (i < g.count(200))
            function(grp, QStringLiteral("HideOnEmpty"));
        counters << t;
    }
    for (int i = 0; i < g.count(100); ++i) {
        const QString grp = make(0, nextName("tbg"));
        place(grp, 800, 400);
        const int parent = int(g.m_nodes.size()) - 1;
        const QString t = make(parent, nextName("txt"));
        setText(t, words.mid(g.pick(int(words.size()) - 24), 24));
        moving(t);
        function(t, QStringLiteral("Maxsize"));
        g.later(QStringLiteral("%1*FUNCTION*Maxsize*WIDTH_X SET 300").arg(t));
        const QString bg = make(parent, nextName("bg"));
        g.run(QStringLiteral("%1*GEOM SET BUILT_IN*GEOM*Rectangle").arg(bg));
        ++geometry;
        function(bg, QStringLiteral("TextBG"));
    }
    // The other texts (static), with the other Maxsize instances: on 100 of them and 100 geometry containers.
    int maxsize = g.count(100);
    for (; texts < g.count(500);) {
        const QString t = make(0, nextName("t"));
        place(t, 800, 400);
        setText(t, words.mid(g.pick(int(words.size()) - 30), 30));
        if (maxsize < g.count(200)) {
            function(t, QStringLiteral("Maxsize"));
            g.later(QStringLiteral("%1*FUNCTION*Maxsize*WIDTH_X SET 250").arg(t));
            ++maxsize;
        }
    }
    // 50 BoundingActions over a moving child; 50 Omo over 4 children; 200 Justifier.
    for (int i = 0; i < g.count(50); ++i) {
        const QString grp = make(0, nextName("ba"));
        place(grp, 800, 400);
        const int parent = int(g.m_nodes.size()) - 1;
        const QString child = make(parent, nextName("bak"));
        setGeometry(child, false);
        moving(child);
        const QString mark = make(0, nextName("bam"));
        setGeometry(mark, false);
        function(grp, QStringLiteral("BoundingActions"));
        g.later(QStringLiteral("%1*FUNCTION*BoundingActions*commands SET \"THIS_SCENE*TREE*$%2*TRANSFORMATION*SCALING SET 1 %%dy 1\"")
                  .arg(grp, mark.isEmpty() ? QString() : QStringLiteral("bam%1").arg(n - 1)));
    }
    for (int i = 0; i < g.count(50); ++i) {
        const QString grp = make(0, nextName("omo"));
        place(grp, 800, 400);
        const int parent = int(g.m_nodes.size()) - 1;
        for (int k = 0; k < 4; ++k)
            setGeometry(make(parent, nextName("omk")), false);
        function(grp, QStringLiteral("Omo"));
        animateParam(grp, QStringLiteral("FUNCTION*Omo"), QStringLiteral("vis_con"), 0, 3);
    }
    QStringList justified;
    for (int i = 0; i < g.count(200); ++i) {
        const QString c = make(0, nextName("jus"));
        place(c, 800, 400);
        setGeometry(c, false);
        if (maxsize < g.count(300)) {
            function(c, QStringLiteral("Maxsize"));
            ++maxsize;
        }
        function(c, QStringLiteral("Justifier"));
        g.later(QStringLiteral("%1*FUNCTION*Justifier*aox SET 1").arg(c));
        g.later(QStringLiteral("%1*FUNCTION*Justifier*xan SET %2").arg(c, g.f(g.uniform(-800, 800))));
        justified << c;
    }
    // The rest: plain geometry (animated until 300) to 3000 geometry plugins and 4000 containers.
    QStringList plain;
    while (geometry < g.count(3000) || containers < g.count(4000)) {
        const QString c = make(0, nextName("g"));
        if (c.isEmpty())
            break;
        place(c, 850, 450);
        g.run(QStringLiteral("%1*TRANSFORMATION*SCALING SET 0.25 0.25 0.25").arg(c));
        if (geometry < g.count(3000))
            setGeometry(c, animated < g.count(300));
        plain << c;
    }
    // The function plugins, their parameters, then their parameters' channels, once the tree is
    // complete: a function parameter SET reaches the plugin through the interpreter's mirror of
    // the scene, which every structure change (a container, a channel) discards, so interleaved
    // with the tree they rebuilt the whole mirror each time (quadratic: minutes). The values were
    // drawn above, in the same order as before.
    g.runLater();
    // V3: 300 shader stages over plain geometry.
    if (v3) {
        const QStringList imgs = g.images(0, 1, 256);
        const QStringList kinds{QStringLiteral("FilterColorBalance"), QStringLiteral("SoftMask"), QStringLiteral("ImageMask")};
        for (int i = 0; i < g.count(300) && i < geometryNodes.size(); ++i) {
            const QString &c = geometryNodes[geometryNodes.size() - 1 - i];
            const QString &kind = kinds[i % 3];
            g.run(QStringLiteral("%1*SHADER SET BUILT_IN*SHADER*%2").arg(c, kind));
            if (kind == QLatin1String("FilterColorBalance"))
                g.run(QStringLiteral("%1*SHADER*Hue SET %2").arg(c, g.f(g.uniform(0, 360))));
            else if (kind == QLatin1String("SoftMask"))
                g.run(QStringLiteral("%1*SHADER*Progress SET %2").arg(c, g.f(g.uniform(-50, 50))));
            else if (!imgs.isEmpty())
                g.run(QStringLiteral("%1*SHADER*Image SET %2").arg(c, imgs.first()));
            ++shaders;
        }
    }
    std::fprintf(stderr, "nbp%s: %d containers, %d geometry plugins (%d animated), %d texts, %d function plugins, %d shader stages, %d channels\n",
                 v3 ? "3" : "", containers, geometry, animated, texts, functions, shaders, g.m_channels);
    BenchSceneResult r = g.save(outDir, timer);
    r.containers = containers;
    return r;
}

} // namespace

BenchSceneResult generateBenchScene(const BenchSceneOptions &options, const QString &outDir)
{
    QElapsedTimer timer;
    timer.start();
    Gen g(options);
    if (options.kind == QLatin1String("ns1")) {
        BenchSceneResult r = scripts(g, outDir, timer);
        g.printProfile();
        return r;
    }
    if (options.kind == QLatin1String("nb2") || options.kind == QLatin1String("nb3")) {
        BenchSceneResult r = options.kind == QLatin1String("nb2") ? studio(g, outDir, timer) : classic(g, outDir, timer);
        g.printProfile();
        return r;
    }
    if (options.kind == QLatin1String("nbp") || options.kind == QLatin1String("nbp3")) {
        BenchSceneResult r = pluginScale(g, outDir, timer, options.kind == QLatin1String("nbp3"));
        g.printProfile();
        return r;
    }
    BenchSceneResult r;
    r.error = QStringLiteral("unknown benchmark scene %1 (nb2, nb3, ns1, nbp, nbp3)").arg(options.kind);
    return r;
}

} // namespace obc::native
