// VizScript runtime rules on the native backend, on built-in geometry only (no fonts, no
// measured data): the container frame of script/object-model.md VO§2.2.1 and
// property-commands.md §4.1 (local box, W(c), Π(c), the box and coordinate members), the
// keyframe members of VO§2.5.1, the key edits and evaluations of runtime.md VR§5.3–5.4,
// CONTAINERSCRIPTS COMPILE_ALL (VR§3.2), the geometry callbacks (VR§4.6) and the one-time note
// of a stub member (VO§1, T3).
#include "native/Interpreter.h"
#include "native/testing/NativeBackend.h"

#include <QRegularExpression>
#include <QTest>

using namespace obc;

namespace {

QString send(native::NativeBackend &b, const QString &command)
{
    QString reply;
    bool done = false;
    b.send(command, [&](const EngineReply &r) {
        reply = r.payload;
        done = true;
    });
    b.processPending(10000);
    return done ? reply : QStringLiteral("(no reply)");
}

// The messages of the script category, for the stub note.
QStringList *g_messages = nullptr;
QtMessageHandler g_previous = nullptr;
void collect(QtMsgType type, const QMessageLogContext &context, const QString &text)
{
    if (g_messages && type == QtInfoMsg)
        *g_messages << text;
    if (g_previous)
        g_previous(type, context, text);
}

const QString kLog = QStringLiteral("obc_cb_log");
const QString kAppend = QStringLiteral("System.Map[\"obc_cb_log\"]=CStr(System.Map[\"obc_cb_log\"])&");

} // namespace

class TestScriptRules : public QObject
{
    Q_OBJECT

    native::NativeBackend m_backend;
    QString m_scene;

    QString cmd(const QString &c) { return send(m_backend, c); }
    // The script log, emptied.
    QString log()
    {
        const QString r = cmd(QStringLiteral("GLOBAL*MAP GET_STRING_ELEMENT ") + kLog);
        cmd(QStringLiteral("GLOBAL*MAP DELETE_ELEMENT ") + kLog);
        return r;
    }
    QString create(const QString &name, const QString &where = QStringLiteral("TOP"))
    {
        const QString c = cmd(m_scene + QStringLiteral("*TREE CREATE ") + where);
        cmd(c + QStringLiteral("*NAME SET ") + name);
        return c;
    }
    QString rectangle(const QString &name, double w, double h, const QString &where = QStringLiteral("TOP"))
    {
        const QString c = create(name, where);
        cmd(c + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"));
        cmd(c + QStringLiteral("*GEOM*width SET %1").arg(w));
        cmd(c + QStringLiteral("*GEOM*height SET %1").arg(h));
        return c;
    }
    // Sets and compiles the script of `c`; the compile status.
    QString script(const QString &c, const QString &source)
    {
        cmd(c + QStringLiteral("*SCRIPT SET SCRIPT*SCRIPT"));
        cmd(c + QStringLiteral("*SCRIPT*PLUGIN*SOURCE_CODE SET \"") + source + u'"');
        cmd(c + QStringLiteral("*SCRIPT*PLUGIN COMPILE"));
        return cmd(c + QStringLiteral("*SCRIPT*PLUGIN COMPILESTATUS"));
    }
    // Runs `body` (sets R as String) in the probe container's Sub P; R.
    QString probe(const QString &body)
    {
        if (m_probe.isEmpty())
            m_probe = create(QStringLiteral("probe"));
        const QString status = script(m_probe, QStringLiteral("sub P()\ndim R as String\n") + body + QStringLiteral("\nSystem.Map[\"probe\"]=R\nend sub\n"));
        if (status != QLatin1String("0 0 {OK}"))
            return status;
        cmd(m_probe + QStringLiteral("*SCRIPT INVOKE P"));
        return cmd(QStringLiteral("GLOBAL*MAP GET_STRING_ELEMENT probe"));
    }
    QString m_probe;

    void newScene()
    {
        if (!m_scene.isEmpty())
            cmd(QStringLiteral("SCENE CLOSE \"%1\" DEFAULT").arg(m_scene));
        m_scene = cmd(QStringLiteral("SCENE NEW \"\" \"\"")).mid(6);
        QVERIFY(m_scene.startsWith(u'#'));
        cmd(m_scene + QStringLiteral("*RENDERENGINE_VERSION SET V3"));
        m_probe.clear();
        log();
    }

private slots:
    void initTestCase() { m_backend.start(); }
    void init() { newScene(); }

    void boundingBox()
    {
        // P: position 100, scaling 2, centre 10 → W(P)·p = (100 + 2(x − 10), 2y, 2z).
        // (CENTER SET first: the vector form moves POSITION to keep the object in place, P§3.3.)
        const QString p = create(QStringLiteral("P"));
        cmd(p + QStringLiteral("*TRANSFORMATION*SCALING SET 2 2 2"));
        cmd(p + QStringLiteral("*TRANSFORMATION*CENTER SET 10 0 0"));
        cmd(p + QStringLiteral("*TRANSFORMATION*POSITION SET 100 0 0"));
        const QString r = rectangle(QStringLiteral("R"), 100, 50, QStringLiteral("DOWN ") + p);
        cmd(r + QStringLiteral("*TRANSFORMATION*POSITION SET 10 20 0"));
        cmd(r + QStringLiteral("*TRANSFORMATION*SCALING SET 1 3 1"));
        const QString off = rectangle(QStringLiteral("OFF"), 1000, 1000, QStringLiteral("BOTTOM ") + r);
        cmd(off + QStringLiteral("*ACTIVE SET 0"));
        const QString e = create(QStringLiteral("E"), QStringLiteral("BOTTOM ") + p);

        // §4.1: local min, local max, (max − min) ⊙ Π.
        QCOMPARE(cmd(r + QStringLiteral("*BOUNDING_BOX GET")),
                 QStringLiteral("-50.000000 -25.000000 0.000000 50.000000 25.000000 0.000000 200.000000 300.000000 0.000000"));
        // P: R's corners through local(R) = T(10,20,0)·S(1,3,1); OFF is inactive, E empty.
        QCOMPARE(cmd(p + QStringLiteral("*BOUNDING_BOX GET")),
                 QStringLiteral("-40.000000 -55.000000 0.000000 60.000000 95.000000 0.000000 200.000000 300.000000 0.000000"));
        QCOMPARE(cmd(off + QStringLiteral("*BOUNDING_BOX GET")), QStringLiteral("0.000000 0.000000 0.000000 0.000000 0.000000 0.000000 0.000000 0.000000 0.000000"));
        QCOMPARE(cmd(e + QStringLiteral("*BOUNDING_BOX GET")), QStringLiteral("0.000000 0.000000 0.000000 0.000000 0.000000 0.000000 0.000000 0.000000 0.000000"));

        const QString members = QStringLiteral(
            "dim c as Container = Scene.FindContainer(\"R\")\ndim a as Vertex\ndim b as Vertex\ndim e as Vertex\ndim f as Vertex\n"
            "c.RecomputeMatrix()\nc.GetBoundingBox(a,b)\nc.GetTransformedBoundingBox(e,f)\n"
            "R=CStr(a)&\"|\"&CStr(b)&\" d=\"&CStr(c.GetBoundingBoxDimensions())&\" t=\"&CStr(e)&\"|\"&CStr(f)&\" td=\"&CStr(c.GetTransformedBoundingBoxDimensions())");
        QCOMPARE(probe(members), QStringLiteral("-50_-25_0|50_25_0 d=100_50_0 t=0_-110_0|200_190_0 td=200_300_0"));
        // W(R) = W(P)·local(R), the centres included.
        QCOMPARE(probe(QStringLiteral("R=CStr(Scene.FindContainer(\"R\").Matrix)")), QStringLiteral("2_0_0_0_0_6_0_0_0_0_2_0_100_40_0_1_"));
        QCOMPARE(probe(QStringLiteral("R=CStr(Scene.FindContainer(\"P\").Matrix)")), QStringLiteral("2_0_0_0_0_2_0_0_0_0_2_0_80_0_0_1_"));
        // A world point against the oriented box, inclusive; false for an empty box.
        QCOMPARE(probe(QStringLiteral("dim c as Container = Scene.FindContainer(\"R\")\n"
                                      "R=CStr(c.IsVertexInBoundingBox(CVertex(200,190,0)))&CStr(c.IsVertexInBoundingBox(CVertex(201,0,0)))"
                                      "&CStr(c.IsVertexInBoundingBox(CVertex(100,40,0)))&CStr(Scene.FindContainer(\"E\").IsVertexInBoundingBox(CVertex(80,0,0)))")),
                 QStringLiteral("1010"));
        // Positions in the parent's space: W(parent) and its inverse.
        QCOMPARE(probe(QStringLiteral("dim c as Container = Scene.FindContainer(\"R\")\n"
                                      "R=CStr(c.LocalPosToWorldPos(CVertex(0,0,0)))&\" \"&CStr(c.WorldPosToLocalPos(CVertex(80,0,0)))"
                                      "&\" \"&CStr(Scene.FindContainer(\"P\").LocalPosToWorldPos(CVertex(1,2,3)))")),
                 QStringLiteral("80_0_0 0_0_0 1_2_3"));
        // Always fresh (D7): a change reads at once, through the command and the members alike.
        cmd(r + QStringLiteral("*GEOM*width SET 60"));
        QCOMPARE(cmd(r + QStringLiteral("*BOUNDING_BOX GET")).section(u' ', 0, 5),
                 QStringLiteral("-30.000000 -25.000000 0.000000 30.000000 25.000000 0.000000"));
        QCOMPARE(probe(QStringLiteral("dim a as Vertex\ndim b as Vertex\nScene.FindContainer(\"P\").GetBoundingBox(a,b)\nR=CStr(a)&\"|\"&CStr(b)")),
                 QStringLiteral("-20_-55_0|40_95_0"));
        // World position: the world image of −centre.
        QCOMPARE(cmd(p + QStringLiteral("*TRANSFORMATION*W_POSITION GET")), QStringLiteral("60.000000 0.000000 0.000000"));
        QCOMPARE(cmd(p + QStringLiteral("*TRANSFORMATION*W_POSITION*X GET")), QStringLiteral("60"));
    }

    void classicTextWithoutFont()
    {
        // A classic text without a font has no box (VO§2.2.1).
        const QString t = create(QStringLiteral("T"));
        cmd(t + QStringLiteral("*GEOM SET BUILT_IN*GEOM*CLASSIC_TEXT"));
        cmd(t + QStringLiteral("*GEOM*TEXT SET Hello"));
        QCOMPARE(cmd(t + QStringLiteral("*BOUNDING_BOX GET")), QStringLiteral("0.000000 0.000000 0.000000 0.000000 0.000000 0.000000 0.000000 0.000000 0.000000"));
    }

    void keyEditsAndKeyframes()
    {
        const QString b = create(QStringLiteral("b"));
        QCOMPARE(script(b, QStringLiteral("sub OnInitParameters()\nRegisterParameterDouble(\"d\",\"D\",0.0,-1000.0,1000.0)\nend sub\n"
                                          "sub OnParameterChanged(p As String)\n")
                               + kAppend + QStringLiteral("p&\"=\"&CStr(GetParameterDouble(p))&\";\"\nend sub\n")),
                 QStringLiteral("0 0 {OK}"));
        cmd(m_scene + QStringLiteral("*STAGE ADD Main"));
        const QString d = QRegularExpression(QStringLiteral("#\\d+")).match(cmd(m_scene + QStringLiteral("*STAGE GET_ALL_DIRECTORS"))).captured();
        cmd(b + QStringLiteral("*SCRIPT*INSTANCE*ANIMATION*CHANNEL_FORCED*$Main$d ADD_KEYFRAME"));
        const QString ch = QRegularExpression(QStringLiteral("CChannelFloat (#\\d+)")).match(cmd(m_scene + QStringLiteral("*STAGE GET ALL"))).captured(1);
        QVERIFY(!ch.isEmpty());
        const QString k = cmd(ch + QStringLiteral(" ADD_VALUE 1 10"));
        cmd(k + QStringLiteral("*NAME SET K"));
        cmd(d + QStringLiteral(" SHOW 0.5"));
        QCOMPARE(cmd(b + QStringLiteral("*SCRIPT*INSTANCE*d GET")), QStringLiteral("5"));
        log();

        // VR§5.4: a key's VALUE / TIME edit re-evaluates its channel and always calls back.
        cmd(k + QStringLiteral("*VALUE SET 20"));
        QCOMPARE(log(), QStringLiteral("d=10;"));
        cmd(ch + QStringLiteral("*KEYN*1*VALUE SET 20"));
        QCOMPARE(log(), QStringLiteral("d=10;"));
        // SHOW: callbacks only on change.
        cmd(d + QStringLiteral(" SHOW 0.5"));
        QCOMPARE(log(), QString());
        QCOMPARE(cmd(b + QStringLiteral("*SCRIPT*INSTANCE*d GET")), QStringLiteral("10"));

        // VO§2.5.1: FindKeyframeOfObject, FloatValue / XyzValue / Time change the key only.
        QCOMPARE(probe(QStringLiteral("dim c as Container = Scene.FindContainer(\"b\")\ndim q as Keyframe = c.FindKeyframeOfObject(\"K\")\n"
                                      "R=CStr(q.Valid)&\" \"&CStr(q.FloatValue)&\" \"&CStr(q.XyzValue)&\" \"&CStr(q.Time)&\" \"&CStr(c.FindKeyframeOfObject(\"k\").Valid)")),
                 QStringLiteral("1 20 20_20_20 1 0"));
        QCOMPARE(probe(QStringLiteral("dim q as Keyframe = Scene.FindContainer(\"b\").FindKeyframeOfObject(\"K\")\nq.FloatValue = 30\nR=CStr(q.FloatValue)")),
                 QStringLiteral("30"));
        QCOMPARE(log(), QString());
        QCOMPARE(cmd(b + QStringLiteral("*SCRIPT*INSTANCE*d GET")), QStringLiteral("10"));
        // A value key stores the z of a vertex.
        QCOMPARE(probe(QStringLiteral("dim q as Keyframe = Scene.FindContainer(\"b\").FindKeyframeOfObject(\"K\")\nq.XyzValue = CVertex(1,2,40)\nR=CStr(q.FloatValue)")),
                 QStringLiteral("40"));
        // UpdateAnimation: the key's channel at the director's time, without a callback.
        QCOMPARE(probe(QStringLiteral("Scene.FindContainer(\"b\").FindKeyframeOfObject(\"K\").UpdateAnimation()\nR=\"u\"")), QStringLiteral("u"));
        QCOMPARE(log(), QString());
        QCOMPARE(cmd(b + QStringLiteral("*SCRIPT*INSTANCE*d GET")), QStringLiteral("20"));
        // A Time write moves the key and the director's end, nothing more.
        QCOMPARE(probe(QStringLiteral("dim q as Keyframe = Scene.FindContainer(\"b\").FindKeyframeOfObject(\"K\")\nq.Time = 3\nR=CStr(q.Time)")),
                 QStringLiteral("3"));
        QCOMPARE(log(), QString());
        QCOMPARE(cmd(b + QStringLiteral("*SCRIPT*INSTANCE*d GET")), QStringLiteral("20"));
        QVERIFY(cmd(d + QStringLiteral("*DATA GET")).contains(QLatin1String(" 3.000000 ")));

        // Vector keys; the sub-object views.
        const QString pos = cmd(b + QStringLiteral("*TRANSFORMATION CREATE_ANIMATION_CHANNEL POSITION Main"));
        cmd(pos + QStringLiteral(" ADD_VALUE 0 0 0 0"));
        const QString pk = cmd(pos + QStringLiteral(" ADD_VALUE 1 10 20 30"));
        cmd(pk + QStringLiteral("*NAME SET A1"));
        QCOMPARE(probe(QStringLiteral("dim c as Container = Scene.FindContainer(\"b\")\ndim q as Keyframe = c.FindKeyframeOfObject(\"A1\")\n"
                                      "R=CStr(q.XyzValue)&\" \"&CStr(q.FloatValue)&\" \"&CStr(c.Position.FindKeyframeOfObject(\"A1\").Valid)"
                                      "&CStr(c.Alpha.FindKeyframeOfObject(\"A1\").Valid)")),
                 QStringLiteral("10_20_30 100 00"));
        log();
    }

    void stageOrder()
    {
        // VR§5.3: actors in the order their first channel was created; a container's
        // transformation before its plugins; one plugin's channels by name.
        const QString b1 = create(QStringLiteral("b1"));
        const QString b2 = create(QStringLiteral("b2"), QStringLiteral("BOTTOM ") + b1);
        const QString src = QStringLiteral("sub OnInitParameters()\nRegisterParameterDouble(\"z\",\"Z\",0.0,-1000.0,1000.0)\n"
                                           "RegisterParameterDouble(\"a\",\"A\",0.0,-1000.0,1000.0)\nend sub\n"
                                           "sub OnParameterChanged(p As String)\n")
                            + kAppend + QStringLiteral("this.Name&\".\"&p&\";\"\nend sub\n");
        QCOMPARE(script(b1, src), QStringLiteral("0 0 {OK}"));
        QCOMPARE(script(b2, src), QStringLiteral("0 0 {OK}"));
        cmd(m_scene + QStringLiteral("*STAGE ADD Main"));
        const QString d = QRegularExpression(QStringLiteral("#\\d+")).match(cmd(m_scene + QStringLiteral("*STAGE GET_ALL_DIRECTORS"))).captured();
        cmd(b2 + QStringLiteral("*SCRIPT*INSTANCE*ANIMATION*CHANNEL_FORCED*$Main$z ADD_KEYFRAME"));
        cmd(b1 + QStringLiteral("*SCRIPT*INSTANCE*ANIMATION*CHANNEL_FORCED*$Main$z ADD_KEYFRAME"));
        cmd(b2 + QStringLiteral("*SCRIPT*INSTANCE*ANIMATION*CHANNEL_FORCED*$Main$a ADD_KEYFRAME"));
        const QString all = cmd(m_scene + QStringLiteral("*STAGE GET ALL"));
        auto chans = QRegularExpression(QStringLiteral("CChannelFloat (#\\d+)")).globalMatch(all);
        QStringList handles;
        while (chans.hasNext())
            handles << chans.next().captured(1);
        QCOMPARE(handles.size(), 3);
        for (const QString &h : std::as_const(handles))
            cmd(h + QStringLiteral(" ADD_VALUE 1 10"));
        log();
        cmd(d + QStringLiteral(" SHOW 0.5"));
        QCOMPARE(log(), QStringLiteral("b2.a;b2.z;b1.z;"));
    }

    void compileAll()
    {
        // VR§3.2: only the holders that are not running compile; callbacks before the reply.
        const QString src = QStringLiteral("sub OnInit()\n") + kAppend + QStringLiteral("this.Name&\"I;\"\nend sub\n");
        const QString run = create(QStringLiteral("run"));
        QCOMPARE(script(run, src), QStringLiteral("0 0 {OK}"));
        const QString edit = create(QStringLiteral("edit"), QStringLiteral("BOTTOM ") + run);
        cmd(edit + QStringLiteral("*SCRIPT SET SCRIPT*SCRIPT"));
        cmd(edit + QStringLiteral("*SCRIPT*PLUGIN*SOURCE_CODE SET \"") + src + u'"');
        const QString broken = create(QStringLiteral("err"), QStringLiteral("BOTTOM ") + edit);
        QVERIFY(script(broken, QStringLiteral("sub x(\n")) != QLatin1String("0 0 {OK}"));
        cmd(broken + QStringLiteral("*SCRIPT*PLUGIN*SOURCE_CODE SET \"") + src + u'"');
        QCOMPARE(cmd(run + QStringLiteral("*SCRIPT*PLUGIN STATUS")), QStringLiteral("RUNNING"));
        QCOMPARE(cmd(edit + QStringLiteral("*SCRIPT*PLUGIN STATUS")), QStringLiteral("EDITING"));
        log();
        cmd(m_scene + QStringLiteral("*CONTAINERSCRIPTS COMPILE_ALL"));
        QCOMPARE(log(), QStringLiteral("editI;errI;"));
        QCOMPARE(cmd(edit + QStringLiteral("*SCRIPT*PLUGIN STATUS")), QStringLiteral("RUNNING"));
        cmd(m_scene + QStringLiteral("*CONTAINERSCRIPTS COMPILE_ALL"));
        QCOMPARE(log(), QString());
    }

    void geometryCallbacks()
    {
        // VR§4.6.
        const QString t = create(QStringLiteral("t"));
        cmd(t + QStringLiteral("*GEOM SET BUILT_IN*GEOM*CLASSIC_TEXT"));
        const QString r = rectangle(QStringLiteral("r"), 100, 100, QStringLiteral("BOTTOM ") + t);
        const QString o = create(QStringLiteral("o"), QStringLiteral("BOTTOM ") + r);
        const QString cb = QStringLiteral("sub OnGeometryChanged(g As Geometry)\n") + kAppend
                           + QStringLiteral("this.Name&\":\"&CStr(g.VizId)&\"/\"&CStr(this.Geometry.VizId)&\"/\"&g.Text&\";\"\nend sub\n");
        QCOMPARE(script(t, QStringLiteral("sub OnInit()\nthis.Geometry.RegisterTextChangedCallback()\nthis.Geometry.RegisterTextChangedCallback()\nend sub\n") + cb),
                 QStringLiteral("0 0 {OK}"));
        QCOMPARE(script(r, QStringLiteral("sub OnInit()\nthis.Geometry.RegisterTextChangedCallback()\nthis.Geometry.RegisterChangedCallback()\nend sub\n") + cb),
                 QStringLiteral("0 0 {OK}"));
        // o watches t's geometry: both kinds.
        QCOMPARE(script(o, QStringLiteral("sub OnInit()\nScene.FindContainer(\"t\").Geometry.RegisterTextChangedCallback()\n"
                                          "Scene.FindContainer(\"t\").Geometry.RegisterChangedCallback()\nend sub\n") + cb),
                 QStringLiteral("0 0 {OK}"));
        const QString tg = cmd(t + QStringLiteral("*GEOM GET")).section(u'#', -1), rg = cmd(r + QStringLiteral("*GEOM GET")).section(u'#', -1);
        log();
        cmd(t + QStringLiteral("*GEOM*TEXT SET Hello"));
        QCOMPARE(log(), QStringLiteral("t:%1/%1/Hello;o:%1/-1/Hello;o:%1/-1/Hello;").arg(tg));
        cmd(t + QStringLiteral("*GEOM*TEXT SET Hello")); // the same text calls too
        QCOMPARE(log(), QStringLiteral("t:%1/%1/Hello;o:%1/-1/Hello;o:%1/-1/Hello;").arg(tg));
        cmd(t + QStringLiteral("*GEOM*ORIENTATION SET RIGHT"));
        cmd(t + QStringLiteral("*TRANSFORMATION*POSITION SET 1 2 3"));
        cmd(t + QStringLiteral("*ACTIVE SET 0"));
        QCOMPARE(log(), QString());
        // A parameter change: the plain kind only, and only when the value changes; never the
        // text kind on a rectangle.
        cmd(r + QStringLiteral("*GEOM*width SET 120"));
        QCOMPARE(log(), QStringLiteral("r:%1/%1/;").arg(rg));
        cmd(r + QStringLiteral("*GEOM*width SET 120"));
        QCOMPARE(log(), QString());
        QCOMPARE(probe(QStringLiteral("Scene.FindContainer(\"r\").Geometry.PluginInstance.SetParameterDouble(\"height\", 70)\nR=\"s\"")), QStringLiteral("s"));
        QCOMPARE(log(), QStringLiteral("r:%1/%1/;").arg(rg));
        // A script text assignment calls synchronously.
        QCOMPARE(probe(QStringLiteral("Scene.FindContainer(\"t\").Geometry.Text = \"S\"\nR=CStr(System.Map[\"obc_cb_log\"])")),
                 QStringLiteral("t:%1/%1/S;o:%1/-1/S;o:%1/-1/S;").arg(tg));
        log();
        // Unregister ends both kinds; a replaced geometry ends the subscription.
        QCOMPARE(script(o, QStringLiteral("sub OnInit()\nScene.FindContainer(\"t\").Geometry.RegisterChangedCallback()\n"
                                          "Scene.FindContainer(\"t\").Geometry.UnregisterChangedCallback()\nend sub\n") + cb),
                 QStringLiteral("0 0 {OK}"));
        cmd(t + QStringLiteral("*GEOM SET BUILT_IN*GEOM*CLASSIC_TEXT"));
        cmd(t + QStringLiteral("*GEOM*TEXT SET New"));
        QCOMPARE(log(), QString());
    }

    void stubNotedOnce()
    {
        // VO§1 T3: a member without an implementation answers its default and is noted once per
        // member and script at info level.
        QStringList messages;
        g_messages = &messages;
        g_previous = qInstallMessageHandler(collect);
        QCOMPARE(probe(QStringLiteral("R=CStr(IsKeyDown(65))&CStr(IsKeyDown(66))")), QStringLiteral("00"));
        QCOMPARE(probe(QStringLiteral("R=CStr(IsKeyDown(67))")), QStringLiteral("0"));
        qInstallMessageHandler(g_previous);
        g_messages = nullptr;
        int notes = 0;
        for (const QString &m : std::as_const(messages))
            if (m.contains(QLatin1String("IsKeyDown")) && m.contains(QLatin1String("not implemented")))
                ++notes;
        QCOMPARE(notes, 1);
    }
};

QTEST_GUILESS_MAIN(TestScriptRules)
#include "tst_script_rules.moc"
