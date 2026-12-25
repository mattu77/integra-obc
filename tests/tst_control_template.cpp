// OBC Control's template actions (specs/control/README.md CT§5, CT§10
// tst_control_template): the ControlObject's LIST lines of every form PCT§2.3 lists
// (ControlText V4 / classic / richtext / upper / exposures, ControlParameter,
// ControlKeyframe and its _time field, ControlImage with its duplets, ControlGeom,
// entries lines, a description holding ':'), malformed lines skipped; the fields and
// values stored in the action; a value → its `ON <id> SET <value>` command (verbatim:
// spaces, quotes, a line break, empty); the Execute / Update / Continue / Out
// sequences against a fake engine, a non-empty `error` stopping the action before the
// director, a wrong ControlObject path; *Read fields* (the scene's tree, the first
// ControlObject, LIST, each field's value, the richtext wrapper unwrapped).
#include "ActionCommands.h"
#include "ControlExecutor.h"
#include "FakeEngine.h"
#include "SceneQueries.h"
#include "TemplateFields.h"

#include <QJsonArray>
#include <QTest>

using namespace obc::control;

namespace {
struct Result {
    bool done = false;
    bool ok = false;
    QString error;
};

const QString kList = QStringLiteral(
    "10:#7*FUNCTION*ControlParameter*input:integer::::Count\n"
    "2:#7*FUNCTION*ControlParameter*input:float:0:100::Size\n"
    "body:#9*FUNCTION*ControlText*input:richtext:::-1:Body:location_id=#9, location=1/3\n"
    "g:#12*FUNCTION*ControlGeom*input:geom::::Shape:location=2/1\n"
    "img:#11*FUNCTION*ControlImage*input:image::::Picture:location=1/4\n"
    "img.image_position:#11*FUNCTION*ControlImage*input_texture_position:duplet:-1000.0 -1000.0:1000.0 1000.0::Picture (Texture Position)\n"
    "kf.wk:#13*FUNCTION*ControlKeyframe*input:float:0:100::kf\n"
    "kf.wk_time:#13*FUNCTION*ControlKeyframe*key_time:float:0:100000::kf\n"
    "man:#5*TRANSFORMATION*POSITION*Y:float::::manual\n"
    "name:#6*GEOM*FUSION_TEXT*UTF8_TEXT:text:::8:Name:upper, single_line, location_id=#6, location=1/1/2\n"
    "score:#7*FUNCTION*ControlParameter*input:text::::Score: home\n"
    "title:#5*GEOM*FUSION_TEXT*UTF8_TEXT:text:::-1:Title:single_line, location_id=#5, location=1/2\n"
    "title.kerning:#5*GEOM*TEXT*EDITOR*LETTER_SPACING*EXTEND_ABS:float:-25.00000000:25.00000000::Letter Spacing\n"
    "v:#14*TRANSFORMATION*ROTATION:triplet::::Turn\n"
    "garbage\n"
    ":#1*GEOM*TEXT:text:::-1:no id\n");
} // namespace

class TstControlTemplate : public QObject
{
    Q_OBJECT

    FakeEngine *m_engine = nullptr;
    EnginePool *m_pool = nullptr;
    ControlExecutor *m_exec = nullptr;

    Result run(const Action &a, Verb v)
    {
        auto r = std::make_shared<Result>();
        m_exec->trigger(a, v, [r](bool ok, const QString &error) {
            r->done = true;
            r->ok = ok;
            r->error = error;
        });
        (void)QTest::qWaitFor([r] { return r->done; }, 5000);
        return *r;
    }

    // A template on MAIN with two fields and values.
    static Action tpl()
    {
        Action a = Action::create(ActionType::Template, QStringLiteral("Lower third"));
        a.setStr("scene", QStringLiteral("show/lower"));
        setContainerNames(a, {QStringLiteral("Group")}, "controlObject");
        setTemplateFields(a, parseFieldList(QStringLiteral("name:#6*GEOM*FUSION_TEXT*UTF8_TEXT:text:::-1:Name:single_line, location=1/1\n"
                                                           "title:#5*GEOM*FUSION_TEXT*UTF8_TEXT:text:::-1:Title:single_line, location=1/2\n"
                                                           "x:#7*FUNCTION*ControlParameter*input:float::::X")));
        setTemplateValue(a, QStringLiteral("name"), QStringLiteral("Anna \"Ann\" Nowak"));
        setTemplateValue(a, QStringLiteral("title"), QStringLiteral("line one\nline two"));
        return a;
    }

private slots:
    void init()
    {
        m_engine = new FakeEngine(this);
        QVERIFY(m_engine->listen());
        m_engine->setAnswerUnknownWithEmpty(true);
        m_pool = new EnginePool(this);
        m_pool->setTimings(200, 3000);
        m_exec = new ControlExecutor(m_pool, this);
        EngineSetup s;
        s.engines << EngineDef{QStringLiteral("e"), QStringLiteral("E"), QStringLiteral("127.0.0.1"), m_engine->port(), true};
        s.channels << ChannelDef{QStringLiteral("PGM"), ChannelRole::Program, {QStringLiteral("e")}};
        m_pool->apply(s);
        QVERIFY(QTest::qWaitFor([this] { return m_pool->connections().value(0)->state() == EngineConnection::State::Connected; }, 5000));
    }

    void cleanup()
    {
        delete m_exec;
        delete m_pool;
        delete m_engine;
    }

    void listLines()
    {
        const QList<TemplateField> f = parseFieldList(kList);
        QCOMPARE(f.size(), 14); // the last two lines do not parse
        QStringList ids;
        for (const TemplateField &x : f)
            ids << x.id;
        QCOMPARE(ids, (QStringList{"10", "2", "body", "g", "img", "img.image_position", "kf.wk", "kf.wk_time", "man", "name", "score",
                                   "title", "title.kerning", "v"}));
        // ControlParameter (no aux, no maxchar column value).
        QCOMPARE(f[0].type, QStringLiteral("integer"));
        QCOMPARE(f[0].description, QStringLiteral("Count"));
        QCOMPARE(f[0].maxchar, -1);
        QCOMPARE(f[1].min, QStringLiteral("0"));
        QCOMPARE(f[1].max, QStringLiteral("100"));
        // Classic richtext.
        QCOMPARE(f[2].type, QStringLiteral("richtext"));
        QCOMPARE(f[2].description, QStringLiteral("Body"));
        QVERIFY(!f[2].singleLine);
        // ControlGeom / ControlImage with their aux.
        QCOMPARE(f[3].type, QStringLiteral("geom"));
        QCOMPARE(f[3].description, QStringLiteral("Shape"));
        QCOMPARE(f[4].type, QStringLiteral("image"));
        QCOMPARE(f[4].description, QStringLiteral("Picture"));
        QCOMPARE(f[5].type, QStringLiteral("duplet"));
        QCOMPARE(f[5].min, QStringLiteral("-1000.0 -1000.0"));
        QCOMPARE(f[5].max, QStringLiteral("1000.0 1000.0"));
        QCOMPARE(f[5].description, QStringLiteral("Picture (Texture Position)"));
        // ControlKeyframe.
        QCOMPARE(f[7].max, QStringLiteral("100000"));
        // An entries line, as typed.
        QCOMPARE(f[8].location, QStringLiteral("#5*TRANSFORMATION*POSITION*Y"));
        QCOMPARE(f[8].description, QStringLiteral("manual"));
        // ControlText V4 with upper, maxchar and single_line.
        QCOMPARE(f[9].maxchar, 8);
        QVERIFY(f[9].upper);
        QVERIFY(f[9].singleLine);
        QCOMPARE(f[9].description, QStringLiteral("Name"));
        // A description with ':' (no aux after it).
        QCOMPARE(f[10].description, QStringLiteral("Score: home"));
        QVERIFY(!f[11].upper);
        QVERIFY(f[11].singleLine);
        QCOMPARE(f[12].min, QStringLiteral("-25.00000000"));
        QCOMPARE(f[13].type, QStringLiteral("triplet"));
        // The live result has no trailing newline, a stored one has (PCT§2.3, §7): both parse.
        QCOMPARE(parseFieldList(QStringLiteral("a:#1*GEOM*TEXT:text:::-1:A\n")).size(), 1);
        QVERIFY(parseFieldList(QString()).isEmpty());
        TemplateField one;
        QVERIFY(!parseFieldLine(QStringLiteral("a:b:c"), &one));
    }

    void storedFields()
    {
        Action a = Action::create(ActionType::Template);
        const QList<TemplateField> f = parseFieldList(kList);
        setTemplateFields(a, f);
        // The JSON keeps everything but the session's locations.
        const QList<TemplateField> back = templateFields(Action::fromJson(a.toJson()));
        QCOMPARE(back.size(), f.size());
        for (int i = 0; i < f.size(); ++i) {
            QVERIFY2(back[i] == f[i], qPrintable(f[i].id));
            QVERIFY(back[i].location.isEmpty());
        }
        setTemplateValue(a, QStringLiteral("2"), QStringLiteral("12.5"));
        QCOMPARE(templateValues(Action::fromJson(a.toJson())).value(QStringLiteral("2")), QStringLiteral("12.5"));
        // A number stored by hand in the file reads as text.
        QJsonObject values;
        values.insert(QStringLiteral("10"), 7);
        a.data.insert(QStringLiteral("values"), values);
        QCOMPARE(templateValues(a).value(QStringLiteral("10")), QStringLiteral("7"));
        QCOMPARE(unwrapFieldValue(QStringLiteral("<fo:wrapper xmlns:fo=\"http://www.w3.org/1999/XSL/Format\"><![CDATA[two\nlines]]></fo:wrapper>")),
                 QStringLiteral("two\nlines"));
        QCOMPARE(unwrapFieldValue(QStringLiteral("plain")), QStringLiteral("plain"));
    }

    void valueCommands()
    {
        const QString co = controlObjectLocation(QStringLiteral("RENDERER*FRONT_LAYER"), {QStringLiteral("Group"), QStringLiteral("CO")});
        QCOMPARE(co, QStringLiteral("RENDERER*FRONT_LAYER*TREE*$Group$CO*FUNCTION*ControlObject"));
        QVERIFY(controlObjectLocation(QStringLiteral("RENDERER*MAIN_LAYER"), {}).isEmpty());
        QCOMPARE(fieldSetCommand(co, QStringLiteral("t"), QStringLiteral("a \"b\"  {c}")),
                 co + QStringLiteral("*in SET ON t SET a \"b\"  {c}"));
        QCOMPARE(fieldSetCommand(co, QStringLiteral("t"), QString()), co + QStringLiteral("*in SET ON t SET"));
        QCOMPARE(fieldSetCommand(co, QStringLiteral("t"), QStringLiteral("x\ny")), co + QStringLiteral("*in SET ON t SET x\ny"));

        Action a = tpl();
        const QString C = QStringLiteral("RENDERER*MAIN_LAYER*TREE*$Group*FUNCTION*ControlObject");
        // Execute: load, the fields with a value (x has none), each error checked, then the stage.
        QString why;
        QCOMPARE(commandsFor(a, Verb::Execute, &why),
                 (QStringList{QStringLiteral("RENDERER*MAIN_LAYER SET_OBJECT SCENE*show/lower"),
                              C + QStringLiteral("*in SET ON name SET Anna \"Ann\" Nowak"), C + QStringLiteral("*error GET"),
                              C + QStringLiteral("*in SET ON title SET line one\nline two"), C + QStringLiteral("*error GET"),
                              QStringLiteral("RENDERER*MAIN_LAYER*STAGE START")}));
        // Update: the fields only.
        QCOMPARE(commandsFor(a, Verb::Update).size(), 4);
        QCOMPARE(commandsFor(a, Verb::Continue), QStringList{QStringLiteral("RENDERER*MAIN_LAYER*STAGE CONTINUE")});
        QCOMPARE(commandsFor(a, Verb::Out), QStringList{QStringLiteral("RENDERER*MAIN_LAYER SET_OBJECT \"NULL\"")});
        // Ops on a director, none on Continue, no load.
        a.setStr("director", QStringLiteral("In"));
        a.setStr("execOp", QStringLiteral("START REVERSE"));
        a.setStr("contOp", QString());
        a.setFlag("loadScene", false);
        const QStringList ex = commandsFor(a, Verb::Execute);
        QCOMPARE(ex.first(), C + QStringLiteral("*in SET ON name SET Anna \"Ann\" Nowak"));
        QCOMPARE(ex.last(), QStringLiteral("RENDERER*MAIN_LAYER*STAGE*DIRECTOR*In START REVERSE"));
        QVERIFY(!supports(a, Verb::Continue));
        QVERIFY(supports(a, Verb::Update) && supports(a, Verb::Out));
        // Values without a ControlObject path fail; Update without values fails.
        Action b = tpl();
        setContainerNames(b, {}, "controlObject");
        QVERIFY(commandsFor(b, Verb::Execute, &why).isEmpty());
        QVERIFY2(why.contains(QLatin1String("ControlObject")), qPrintable(why));
        Action c = Action::create(ActionType::Template);
        c.setStr("scene", QStringLiteral("s/t"));
        QVERIFY(commandsFor(c, Verb::Update, &why).isEmpty());
        QCOMPARE(commandsFor(c, Verb::Execute).size(), 2); // load + START
        // The error answer is the action's error; an empty one is not.
        QCOMPARE(followUp(a, Verb::Execute, C + QStringLiteral("*error GET"), QStringLiteral("ControlObject error. x")).error,
                 QStringLiteral("ControlObject error. x"));
        QVERIFY(followUp(a, Verb::Execute, C + QStringLiteral("*error GET"), QString()).error.isEmpty());
        QCOMPARE(summary(tpl()), QStringLiteral("Template · lower"));
    }

    // Execute against an engine: the order, the take, error replies.
    void execution()
    {
        Action a = tpl();
        const QString C = QStringLiteral("RENDERER*MAIN_LAYER*TREE*$Group*FUNCTION*ControlObject");
        Result r = run(a, Verb::Execute);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(m_engine->receivedNormalized(),
                 (QStringList{QStringLiteral("N RENDERER*MAIN_LAYER SET_OBJECT SCENE*show/lower"),
                              QStringLiteral("N ") + C + QStringLiteral("*in SET ON name SET Anna \"Ann\" Nowak"), QStringLiteral("N ") + C + QStringLiteral("*error GET"),
                              QStringLiteral("N ") + C + QStringLiteral("*in SET ON title SET line one\nline two"), QStringLiteral("N ") + C + QStringLiteral("*error GET"),
                              QStringLiteral("N RENDERER*MAIN_LAYER*STAGE START")}));
        // The raw line break reached the engine (no escaping).
        bool rawLf = false;
        for (const QByteArray &b : m_engine->receivedRaw())
            rawLf |= b.contains("line one\nline two");
        QVERIFY(rawLf);
        QCOMPARE(m_exec->state(a.id).kind, StateKind::OnAir); // the template owns its layer
        QVERIFY(run(a, Verb::Update).ok);
        QCOMPARE(m_exec->state(a.id).kind, StateKind::OnAir);
        QVERIFY(run(a, Verb::Out).ok);
        QCOMPARE(m_exec->state(a.id).kind, StateKind::Idle);

        // A field the ControlObject does not know: its `error` stops the action before the stage.
        m_engine->clearReceived();
        const QString err = QStringLiteral("ControlObject error. Invoking command on invalid field id.  No plugin with field id: 'name' registered with ControlObject. Command: 'ON name SET Anna \"Ann\" Nowak'");
        m_engine->setReply(C + QStringLiteral("*error GET"), err);
        r = run(a, Verb::Execute);
        QVERIFY(!r.ok);
        QCOMPARE(r.error, err);
        QCOMPARE(m_engine->receivedNormalized().size(), 3); // SET_OBJECT, in SET, error GET
        QCOMPARE(m_exec->state(a.id).kind, StateKind::Error);
        QCOMPARE(m_exec->state(a.id).error, err);

        // A wrong ControlObject path: the renderer's ERROR to the in SET.
        m_engine->setReply(C + QStringLiteral("*error GET"), QString());
        m_engine->clearReceived();
        m_engine->setReply(C + QStringLiteral("*in SET ON name SET Anna \"Ann\" Nowak"),
                           QStringLiteral("ERROR <%1*in SET ON name SET x > : invalid location").arg(C));
        r = run(a, Verb::Update);
        QVERIFY(!r.ok);
        QVERIFY2(r.error.contains(QLatin1String("invalid location")), qPrintable(r.error));
        QCOMPARE(m_engine->receivedNormalized().size(), 1);
    }

    // Read fields: the first ControlObject in tree order, LIST, the values; no layer touched.
    void readFields()
    {
        const QList<TreeNode> t = parseTree(QStringLiteral(
            " {1 10205 Group 1 0 {1 0 #10205*TRANSFORMATION #10205*FUNCTION*ControlObject}} {1/1 10207 Omo 1 0 {1 0 #10207*TRANSFORMATION IMAGE*#10251 #10207*FUNCTION*Omo}}"
            " {1/1/1 10209 noname -1 0 {1 0 #10209*TRANSFORMATION}} {1/2 10211 Title -1 0 {0 0 #10211*TRANSFORMATION GEOM*#10212 #10211*ALPHA #10211*FUNCTION*ControlText}}"));
        QCOMPARE(t.size(), 4);
        QCOMPARE(t[0].handle, QStringLiteral("#10205"));
        QCOMPARE(t[0].functions, QStringList{QStringLiteral("ControlObject")});
        QCOMPARE(t[2].names, (QStringList{QStringLiteral("Group"), QStringLiteral("Omo"), QStringLiteral("noname")}));
        QCOMPARE(t[3].names, (QStringList{QStringLiteral("Group"), QStringLiteral("Title")}));
        QVERIFY(t[3].hasGeometry);
        QCOMPARE(t[3].depth, 1);
        const QList<TreeNode> plain = parseTree(QStringLiteral(" {1 10205 Group 1} {1/1 10207 Omo 1} {2 10300 Back}"));
        QCOMPARE(plain.size(), 3);
        QCOMPARE(plain[2].names, QStringList{QStringLiteral("Back")});
        QVERIFY(parseTree(QString()).isEmpty());

        m_engine->setReply(QStringLiteral("SCENE LOAD SCENE*show/lower"), QStringLiteral("#90"));
        m_engine->setReply(QStringLiteral("#90*TREE GET_EX 1 1 0 1"),
                           QStringLiteral(" {1 91 Back -1 0 {1 0 #91*TRANSFORMATION}} {2 92 Lower 1 0 {1 0 #92*TRANSFORMATION #92*FUNCTION*ControlObject}}"
                                          " {2/1 93 Title -1 0 {1 0 #93*TRANSFORMATION GEOM*#94 #93*FUNCTION*ControlText}}"));
        const QString C = QStringLiteral("#90*TREE*$Lower*FUNCTION*ControlObject");
        m_engine->setReply(C + QStringLiteral("*result GET"), QStringLiteral("body:#9*FUNCTION*ControlText*input:richtext:::-1:Body:location=2/2\n"
                                                                              "title:#93*GEOM*FUSION_TEXT*UTF8_TEXT:text:::-1:Title:single_line, location=2/1"));
        // `result` after `ON <id> GET` (the fake answers the last scripted text: one per field in turn).
        m_engine->addReply(C + QStringLiteral("*result GET"), QStringLiteral("<fo:wrapper xmlns:fo=\"x\"><![CDATA[Rich\ntext]]></fo:wrapper>"));
        m_engine->addReply(C + QStringLiteral("*result GET"), QStringLiteral("Hello"));
        auto read = [this](const QStringList &co) {
            auto out = std::make_shared<TemplateRead>();
            auto done = std::make_shared<bool>(false);
            readTemplate(m_pool, QStringLiteral("show/lower"), co, this, [out, done](const TemplateRead &r) {
                *out = r;
                *done = true;
            });
            (void)QTest::qWaitFor([done] { return *done; }, 5000);
            return *out;
        };
        TemplateRead r = read({});
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(r.controlObject, QStringList{QStringLiteral("Lower")});
        QCOMPARE(r.fields.size(), 2);
        QCOMPARE(r.values.value(QStringLiteral("body")), QStringLiteral("Rich\ntext"));
        QCOMPARE(r.values.value(QStringLiteral("title")), QStringLiteral("Hello"));
        const QStringList sent = m_engine->receivedNormalized();
        QCOMPARE(sent.mid(0, 4), (QStringList{QStringLiteral("N SCENE LOAD SCENE*show/lower"), QStringLiteral("N #90*TREE GET_EX 1 1 0 1"),
                                              QStringLiteral("N ") + C + QStringLiteral("*in SET LIST"), QStringLiteral("N ") + C + QStringLiteral("*result GET")}));
        QVERIFY(sent.contains(QStringLiteral("N ") + C + QStringLiteral("*in SET ON body GET")));
        for (const QString &c : sent)
            QVERIFY2(!c.contains(QLatin1String("SET_OBJECT")) && !c.contains(QLatin1String("_LAYER")), qPrintable(c));

        // A given ControlObject: the tree is still read (the fields' targets, CT§12.1), the given path is used.
        m_engine->clearReceived();
        r = read({QStringLiteral("Lower")});
        QVERIFY(r.ok);
        QCOMPARE(m_engine->receivedNormalized().at(1), QStringLiteral("N #90*TREE GET_EX 1 1 0 1"));
        QCOMPARE(m_engine->receivedNormalized().at(2), QStringLiteral("N ") + C + QStringLiteral("*in SET LIST"));
        // Not a Transition Logic template: trio_loadable answers "" here.
        QVERIFY(!r.tl.on);
        // No ControlObject in the scene.
        m_engine->setReply(QStringLiteral("#90*TREE GET_EX 1 1 0 1"), QStringLiteral(" {1 91 Back -1 0 {1 0 #91*TRANSFORMATION}}"));
        r = read({});
        QVERIFY(!r.ok);
        QVERIFY2(r.error.contains(QLatin1String("no ControlObject")), qPrintable(r.error));
        // The scene does not load.
        m_engine->setReply(QStringLiteral("SCENE LOAD SCENE*show/lower"), QStringLiteral("ERROR <SCENE LOAD SCENE*show/lower > : could not load scene"));
        r = read({});
        QVERIFY(!r.ok);
        QVERIFY(r.error.contains(QLatin1String("could not load scene")));
    }
};

QTEST_GUILESS_MAIN(TstControlTemplate)
#include "tst_control_template.moc"
