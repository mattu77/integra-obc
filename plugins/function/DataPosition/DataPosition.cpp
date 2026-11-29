// DataPosition (specs/plugins/b4j.md PB4J§3) into TRANSFORMATION*POSITION:
// - Formats 0–6 (X … X Y Z): the axis writer of PB4J§3 (format axes in order, repeat-last, extra
//   numbers ignored, incremental adds and doubles the axes outside the format) [V]. `separate` 0: every
//   number dataMin/Max → posMin/Max; 1: each axis its own x… / y… / z… range [V].
// - LL (7): ≥ 2 numbers → x y (z kept), no mapping; LLZ (8): ≥ 3 numbers → x y z [V].
// - Sphere (9): lat, lon in degrees (+ optional altitude n3), r = radius·(1 + n3/6378137),
//   x = r·cos(lat)·sin(lon), y = r·sin(lat), z = r·cos(lat)·cos(lon) [V; the altitude factor I].
//   The geo formats write absolute positions (incremental not measured there [I]).
#include "DataPositionParams.h"

#include <DataKit.h>

#include <cmath>

using namespace obc::datakit;
using namespace obc::plugins::DataPosition;

namespace {

class DataPosition : public FieldReader<DataPosition>
{
public:
    static constexpr uint32_t kFieldName = P_FieldName;
    static constexpr bool kReapply = false; // [I] incremental: a parameter change must not add again

    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataPosition.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataPosition::params(); }

    void apply(obc::Context &ctx, std::string_view value)
    {
        const obc::Params p = ctx.params();
        const OBCNode t = target(ctx, P_IsOther);
        if (!t.h)
            return;
        const long format = p.i(P_Format);
        if (format <= 6) {
            AxisRange ranges[3];
            for (int a = 0; a < 3; ++a) {
                const uint32_t base = P_xMin + uint32_t(4 * a); // xMin xMax posXMin posXMax, y…, z…
                ranges[a] = p.b(P_separate) ? AxisRange{p.f(base), p.f(base + 1), p.f(base + 2), p.f(base + 3)}
                                            : AxisRange{p.f(P_dataMin), p.f(P_dataMax), p.f(P_posMin), p.f(P_posMax)};
            }
            writeAxes(ctx, t, AxisKind::Position, value, format, p.b(P_incremental), ranges, p.b(P_clamp));
            return;
        }
        const std::vector<double> n = leadingNumbers(value);
        double xyz[3] = {0, 0, 0};
        bool keepZ = false;
        if (format == 7) { // LL
            if (n.size() < 2)
                return;
            xyz[0] = n[0], xyz[1] = n[1];
            keepZ = true;
        } else if (format == 8) { // LLZ
            if (n.size() < 3)
                return;
            xyz[0] = n[0], xyz[1] = n[1], xyz[2] = n[2];
        } else { // Sphere
            if (n.size() < 2)
                return;
            const double rad = 3.14159265358979323846 / 180.0, lat = n[0] * rad, lon = n[1] * rad;
            const double r = p.f(P_radius) * (1.0 + (n.size() > 2 ? n[2] : 0.0) / 6378137.0);
            xyz[0] = r * std::cos(lat) * std::sin(lon);
            xyz[1] = r * std::sin(lat);
            xyz[2] = r * std::cos(lat) * std::cos(lon);
        }
        if (keepZ) {
            const std::optional<std::string> now = query(ctx, t, "TRANSFORMATION*POSITION");
            const std::vector<double> cur = now ? leadingNumbers(*now) : std::vector<double>{};
            xyz[2] = cur.size() > 2 ? cur[2] : ctx.position(t).z;
        }
        const std::string text = floatText(float(xyz[0])) + " " + floatText(float(xyz[1])) + " " + floatText(float(xyz[2]));
        if (!command(ctx, t, "TRANSFORMATION*POSITION", "SET " + text))
            ctx.setPosition(t, {xyz[0], xyz[1], xyz[2]});
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.dataposition", OBC_VERSION(1, 0, 0), "DataPosition (a data field into the position)", DataPosition)
