// DataTemo (specs/plugins/b4j.md PB4J§9): positions the target's texture on one tile of a
// matrixWidth W × matrixHeight H sheet: TEXTURE*SCALING = W H and TEXTURE*POSITION =
// 10·((W−1)/2 − ix), 10·(iy − (H−1)/2) (ix, iy = trunc of the numbers, non-numeric 0, no wrap,
// negatives allowed; the factor 10 is fixed) [V]. Format X: ix = n1 (iy 0); Y: iy = n1 (ix 0); X Y:
// ix = n1, iy = n2 (one number: iy 0) [V]. The Temo plugin's `show_tile` is not touched [V]. Without
// a texture nothing [I]. The scaling is also written when W or H change (the probes read W H before the
// first value) [I].
#include "DataTemoParams.h"

#include <DataKit.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace obc::datakit;
using namespace obc::plugins::DataTemo;

namespace {

double tile(double v) { return std::isfinite(v) ? std::trunc(std::clamp(v, -1e9, 1e9)) : 0.0; }

class DataTemo : public FieldReader<DataTemo>
{
public:
    static constexpr uint32_t kFieldName = P_FieldName;
    static constexpr bool kReapply = false;

    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataTemo.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataTemo::params(); }

    void changed(obc::Context &ctx, uint32_t index)
    {
        if (index == P_matrixWidth || index == P_matrixHeight)
            scaling(ctx, target(ctx, P_IsOther));
    }

    void apply(obc::Context &ctx, std::string_view value)
    {
        const obc::Params p = ctx.params();
        const OBCNode t = target(ctx, P_IsOther);
        if (!scaling(ctx, t))
            return;
        const std::vector<double> n = leadingNumbers(value);
        const double a = n.empty() ? 0.0 : tile(n[0]), b = n.size() > 1 ? tile(n[1]) : 0.0;
        double ix = 0, iy = 0;
        switch (p.i(P_format)) {
        case 0: ix = a; break;
        case 1: iy = a; break;
        default:
            ix = a;
            iy = b;
            break;
        }
        const double w = double(p.i(P_matrixWidth)), h = double(p.i(P_matrixHeight));
        const double x = 10.0 * ((w - 1) / 2 - ix), y = 10.0 * (iy - (h - 1) / 2);
        command(ctx, t, "TEXTURE*POSITION", "SET " + floatText(float(x)) + " " + floatText(float(y)));
    }

private:
    // TEXTURE*SCALING = W H on an existing texture; false when there is none.
    static bool scaling(obc::Context &ctx, OBCNode t)
    {
        if (!t.h || !query(ctx, t, "TEXTURE*IMAGE"))
            return false;
        const obc::Params p = ctx.params();
        command(ctx, t, "TEXTURE*SCALING", "SET " + std::to_string(p.i(P_matrixWidth)) + " " + std::to_string(p.i(P_matrixHeight)));
        return true;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datatemo", OBC_VERSION(1, 0, 0), "DataTemo (a data field selects a texture tile)", DataTemo)
