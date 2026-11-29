#include "BenchTraffic.h"

#include "engine/CommandBackend.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QRegularExpression>
#include <QTimer>

#include <cmath>
#include <memory>

namespace obc::native {

namespace {

// The PBR editor's reads (P§1.8: about 101 GETs per poll), as fields of the
// material definition and its image slots.
QStringList pbrFields()
{
    static const QStringList base{
        QStringLiteral("BASE_COLOR"), QStringLiteral("BASE_COLOR_SRGB"), QStringLiteral("EMISSIVE_COLOR"),
        QStringLiteral("EMISSIVE_INTENSITY"), QStringLiteral("NORMAL_MAP_INTENSITY"), QStringLiteral("ROUGHNESS_FACTOR"),
        QStringLiteral("METALLIC_FACTOR"), QStringLiteral("AO_INTENSITY"), QStringLiteral("DEPTH"),
        QStringLiteral("ENVIRONMENT_ROTATION"), QStringLiteral("ENVIRONMENT_INTENSITY"), QStringLiteral("ROUGHNESS_OFFSET"),
        QStringLiteral("ROUGHNESS_SCALE"), QStringLiteral("METALLIC_OFFSET"), QStringLiteral("METALLIC_SCALE"),
        QStringLiteral("EMISSIVE_COLOR_FACTOR"), QStringLiteral("RENDERING_METHOD"), QStringLiteral("PREMULTIPLY_ALPHA"),
        QStringLiteral("ALPHA_MASK*ENABLED"), QStringLiteral("ALPHA_MASK*THRESHOLD"), QStringLiteral("REFLECTIVE"),
        QStringLiteral("REFRACTIVE_INDEX"), QStringLiteral("ALPHA_FRESNEL_POWER"), QStringLiteral("ALPHA_FRESNEL_RANGE"),
        QStringLiteral("SAA_SCALE"), QStringLiteral("SAA_EXPONENT"), QStringLiteral("SAA_BIAS"), QStringLiteral("SHADING_RATE"),
        QStringLiteral("TILING"), QStringLiteral("TEX_GEN_MODE"), QStringLiteral("AXIS_ROTATION_UV*U"),
        QStringLiteral("AXIS_ROTATION_UV*V"), QStringLiteral("UV_ROTATION_PIVOT"), QStringLiteral("UV_POST_ROTATION_SCALING_PIVOT"),
        QStringLiteral("UV_SCALING_PIVOT"), QStringLiteral("UV_PRESERVE_TEXTURE_ASPECT"), QStringLiteral("POSITION_UV"),
        QStringLiteral("OFFSET_UV"), QStringLiteral("SCALE_UV"), QStringLiteral("POST_ROTATION_SCALE_UV"),
        QStringLiteral("ACTIVE"), QStringLiteral("OBJECT_TYPE")};
    static const QStringList imageSlots{QStringLiteral("COLOR"), QStringLiteral("EMISSIVE"), QStringLiteral("NORMAL"),
                                   QStringLiteral("ROUGHNESS"), QStringLiteral("METALLIC"), QStringLiteral("AMBIENT_OCCLUSION"),
                                   QStringLiteral("HEIGHT"), QStringLiteral("ENVIRONMENT"), QStringLiteral("SPECULAR_MASK")};
    static const QStringList slotFields{QString(), QStringLiteral("*WRAP_U"), QStringLiteral("*WRAP_V"), QStringLiteral("*ANISOTROPIC"),
                                        QStringLiteral("*BORDER_COLOR"), QStringLiteral("*FILTER")};
    QStringList out = base;
    for (const QString &s : imageSlots)
        for (const QString &f : slotFields)
            out << s + f;
    while (out.size() > 101)
        out.removeLast();
    return out;
}

} // namespace

BenchTraffic::BenchTraffic(CommandBackend *backend, const QString &scene, QObject *parent)
    : QObject(parent)
    , m_b(backend)
    , m_scene(scene)
{
}

QString BenchTraffic::sendSync(const QString &command)
{
    auto done = std::make_shared<bool>(false);
    auto reply = std::make_shared<QString>();
    m_b->send(command, this, [done, reply](const EngineReply &r) {
        *reply = r.payload;
        *done = true;
    });
    QElapsedTimer t;
    t.start();
    while (!*done && t.elapsed() < 10000)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    return *reply;
}

bool BenchTraffic::prepare(QString *error)
{
    const QString tree = sendSync(m_scene + QStringLiteral("*TREE GET_EX 1 0 0 1"));
    static const QRegularExpression row(QStringLiteral("\\{([0-9/]+) (\\d+) "));
    QStringList top, all;
    for (auto it = row.globalMatch(tree); it.hasNext();) {
        const auto m = it.next();
        all << u'#' + m.captured(2);
        if (!m.captured(1).contains(u'/'))
            top << u'#' + m.captured(2);
    }
    if (top.size() < 2) {
        if (error)
            *error = QStringLiteral("the scene needs two top-level containers");
        return false;
    }
    m_slider = top.value(0);
    m_gizmo = top.value(1);
    for (const QString &c : std::as_const(all))
        if (sendSync(c + QStringLiteral("*MATERIAL_DEFINITION*OBJECT_TYPE GET")) == QLatin1String("RenderSystemMaterialPBR")) {
            m_pbr = c;
            break;
        }
    if (m_pbr.isEmpty())
        m_pbr = m_slider; // the poll then reads errors, which costs the same
    for (const QString &f : pbrFields())
        m_pbrGets << m_pbr + QStringLiteral("*MATERIAL_DEFINITION*") + f + QStringLiteral(" GET");
    static const QRegularExpression dir(QStringLiteral("#\\d+"));
    for (auto it = dir.globalMatch(sendSync(m_scene + QStringLiteral("*STAGE GET_TOPLEVEL_DIRECTORS"))); it.hasNext();)
        m_directors << it.next().captured(0);
    m_storm = top.mid(2, 10);
    return true;
}

QStringList BenchTraffic::probeCommands() const
{
    QStringList out{m_pbrGets.value(0), m_pbrGets.value(50), m_slider + QStringLiteral("*TRANSFORMATION*POSITION GET"),
                    m_slider + QStringLiteral("*TRANSFORMATION*POSITION*X SET 12.5"), QStringLiteral("SCENE IS_CHANGED ") + m_scene,
                    QStringLiteral("@UNDOREDO*STACK GET"), m_scene + QStringLiteral("*STAGE GET ALL"), m_scene + QStringLiteral("*TREE GET_EX 1 1 0 1")};
    if (!m_directors.isEmpty())
        out << m_directors.first() + QStringLiteral("*STATUS GET") << m_directors.first() + QStringLiteral("*DATA GET")
            << m_directors.first() + QStringLiteral(" SHOW 0.37");
    out << m_pbr + QStringLiteral("*MATERIAL_DEFINITION*BASE_COLOR SET 0.3 0.5 0.2 1")
        << QStringLiteral("@UNDOREDO REMEMBER_START %1*TRANSFORMATION  &<Move Container").arg(m_gizmo)
        << m_gizmo + QStringLiteral("*TRANSFORMATION*POSITION SET 10 20 0") << QStringLiteral("@UNDOREDO REMEMBER_END");
    return out;
}

void BenchTraffic::playAll(bool on)
{
    for (const QString &d : std::as_const(m_directors))
        set(d + (on ? QStringLiteral(" START") : QStringLiteral(" STOP")));
}

void BenchTraffic::start(Phase phase)
{
    m_phase = phase;
    m_clock.start();
    for (qint64 &t : m_last)
        t = 0;
    if (!m_timer) {
        m_timer = new QTimer(this);
        m_timer->setTimerType(Qt::PreciseTimer);
        m_timer->setInterval(5);
        connect(m_timer, &QTimer::timeout, this, &BenchTraffic::tick);
    }
    m_timer->start();
}

void BenchTraffic::stop()
{
    if (m_timer)
        m_timer->stop();
    if (m_bracket)
        set(QStringLiteral("@UNDOREDO REMEMBER_END"));
    if (m_drag)
        set(QStringLiteral("@UNDOREDO REMEMBER_END"));
    m_bracket = m_drag = false;
}

QList<qint64> BenchTraffic::takeGetLatencies()
{
    QList<qint64> out;
    out.swap(m_latencies);
    return out;
}

void BenchTraffic::get(const QString &command)
{
    ++m_sent;
    const qint64 t0 = m_clock.nsecsElapsed();
    m_b->send(command, this, [this, t0, command](const EngineReply &r) {
        const qint64 ns = m_clock.nsecsElapsed() - t0;
        m_latencies << ns;
        if (r.error)
            ++m_errors;
        static const int slowUs = qEnvironmentVariableIntValue("OBC_BENCH_SLOW_GET_US");
        if (slowUs > 0 && ns >= slowUs * 1000LL)
            qInfo("bench: slow GET %.3f ms at %lld ms: %s", ns / 1e6, static_cast<long long>(m_clock.elapsed()), qPrintable(command.left(90)));
    });
}

void BenchTraffic::set(const QString &command)
{
    ++m_sent;
    m_b->post(command);
}

void BenchTraffic::tick()
{
    const qint64 now = m_clock.elapsed();
    auto due = [&](int slot, qint64 period) {
        if (now - m_last[slot] < period)
            return false;
        m_last[slot] = now;
        return true;
    };
    const bool playing = m_phase != Phase::Static;
    // The editor's idle polls (NF§4): dirty flag every 2 s, STATUS (50 ms while playing).
    if (due(0, 2000))
        get(QStringLiteral("SCENE IS_CHANGED ") + m_scene);
    if (!m_directors.isEmpty() && due(1, playing ? 50 : 500))
        get(m_directors.first() + QStringLiteral("*STATUS GET"));
    if (playing && due(2, 1000)) {
        // The Stage poll (GET ALL + every director's DATA) and the History poll.
        get(m_scene + QStringLiteral("*STAGE GET ALL"));
        for (const QString &d : std::as_const(m_directors))
            get(d + QStringLiteral("*DATA GET"));
        get(QStringLiteral("@UNDOREDO*STACK GET"));
    }
    if (m_phase == Phase::Editing || m_phase == Phase::Storm) {
        // A slider drag on Position X at 30 SETs/s, the bracket closing every 2 s.
        if (!m_bracket) {
            set(QStringLiteral("@UNDOREDO REMEMBER_START %1*TRANSFORMATION  &<Position X").arg(m_slider));
            m_bracket = true;
            m_bracketStart = now;
        }
        if (due(3, 33))
            set(QStringLiteral("%1*TRANSFORMATION*POSITION*X SET %2").arg(m_slider).arg(200 * std::sin(now / 700.0), 0, 'f', 3));
        if (now - m_bracketStart >= 2000) {
            set(QStringLiteral("@UNDOREDO REMEMBER_END"));
            m_bracket = false;
        }
        // A colour-well preview on the PBR material at 30 SETs/s.
        if (due(4, 33))
            set(QStringLiteral("%1*MATERIAL_DEFINITION*BASE_COLOR SET %2 0.5 0.2 1").arg(m_pbr).arg(0.5 + 0.5 * std::sin(now / 300.0), 0, 'f', 3));
        // The PBR editor's 101-GET poll every 500 ms.
        if (due(5, 500))
            for (const QString &g : std::as_const(m_pbrGets))
                get(g);
        // One gizmo drag of 2 s every 10 s (one undo step, SETs at the frame rate).
        if (!m_drag && (now % 10000) < 50) {
            set(QStringLiteral("@UNDOREDO REMEMBER_START %1*TRANSFORMATION  &<Move Container").arg(m_gizmo));
            m_drag = true;
            m_dragStart = now;
        }
        if (m_drag && due(6, 16))
            set(QStringLiteral("%1*TRANSFORMATION*POSITION SET %2 %3 0").arg(m_gizmo).arg(100 * std::cos(now / 400.0), 0, 'f', 3).arg(100 * std::sin(now / 400.0), 0, 'f', 3));
        if (m_drag && now - m_dragStart >= 2000) {
            set(QStringLiteral("@UNDOREDO REMEMBER_END"));
            m_drag = false;
        }
    }
    if (m_phase == Phase::Storm && due(7, 100)) {
        // Every 100 ms one structural edit (NF§5.2 P4), in rotation.
        switch (m_stormStep++ % 6) {
        case 0:
            set(QStringLiteral("@UNDOREDO BEGIN_TREE_OPERATION \"Create Container\""));
            for (int i = 0; i < 20; ++i)
                set(QStringLiteral("%1*TREE CREATE TOP").arg(m_scene));
            set(QStringLiteral("@UNDOREDO END_TREE_OPERATION"));
            break;
        case 1:
            set(QStringLiteral("@UNDOREDO UNDO"));
            break;
        case 2:
            set(QStringLiteral("@UNDOREDO REDO"));
            break;
        case 3:
            set(QStringLiteral("@UNDOREDO UNDO"));
            break;
        case 4:
            for (const QString &c : std::as_const(m_storm))
                set(c + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Cube"));
            break;
        default:
            for (const QString &c : std::as_const(m_storm))
                set(c + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Sphere"));
            break;
        }
    }
}

} // namespace obc::native
