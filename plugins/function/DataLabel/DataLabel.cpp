// DataLabel (specs/plugins/b4n.md PB4N§5): labels for a data series. The values come from `Data`
// (SharedMem Inactive) or from the shared-memory key `KeyData` (SharedMem Scene / Global /
// Distributed; `Data` then ignored) [V]. The labels are the direct children in tree order; each gets
// one value as its text, written live at every SET [V]:
// - CopyContainer 1: missing labels are made as copies of the first child (same name, stored);
//   surplus children keep their place with the text "" (also with CopyContainer 0) [V].
// - The pipeline: split at DataDelim, items read with `.` (the engine host read `1.5` as 1,
//   PB4N-Q11 [I]), empty / non-numeric item 0; Fit (v·Scale + Offset; AutoScale over lo = min(0, min),
//   hi = max(0, max), with DetectLimits the actual limits; ChartKit applyFit); RemoveMultiples (the
//   first of exact duplicates kept); Sort (ascending / descending); NiceNubers (Heckbert's round nice
//   number: f < 1.5 → 1, < 3 → 2, < 7 → 5, else 10, times 10^⌊log10 v⌋; v ≤ 0 → 0) [V].
// - Text: Numeric = Prefix + `%.<Decimals>f` + Unit (CustomDecimalSymbol 1: `.` → DecimalSymbol;
//   DrawZero 0: a zero value → ""); Alphabetic = the raw item (no prefix / unit / decimals) [V].
// - Positions (only the axes set): Range p_i = Offset + i·Distance/(n − 1) (Center − Distance/2,
//   Right − Distance on X) ; Data p_i = Offset + v_i [V].
// - UseAlpha: an alpha of Alphamax/100; UseScaling: scaling (s, s, s) = Scalingmax [V].
// - AnimateValues (the engine's render writer): progress b = TotalLength %, label windows as the
//   BarChart progress windows (cumulative by default, equal with ConstSpeed, [100 i, 100 (i + 1)]
//   with RelativeLength); before its window a label is "" (alpha 0, scaling FLT_MIN), inside it the
//   value × the window fraction (alpha / scaling × the fraction), after it the full value [V]. OBC
//   writes the animated state live, with the texts (the engine shows "" until a render) [I].
// Writes go through the owning interpreter (the copies are made with TREE COPY there), in a
// draw-only host through SCEN (copy_node). TransferMode Array is not modelled [D].
#include "DataLabelParams.h"

#include <ChartKit.h>
#include <VdtKit.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <string>
#include <vector>

using namespace obc::plugins::DataLabel;
using obc::vdt::Target;

namespace {

double nice(double v)
{
    if (!(v > 0))
        return 0;
    const double e = std::floor(std::log10(v));
    const double p = std::pow(10.0, e);
    const double f = std::round(v / p * 1e9) / 1e9; // 0.3 / 0.1 is 2.9999…: the decimal value counts
    const double n = f < 1.5 ? 1 : f < 3 ? 2 : f < 7 ? 5 : 10;
    return n * p;
}

struct Values {
    std::vector<std::string> raw; // the items
    std::vector<double> v;        // after the pipeline
    bool alphabetic = false;
};

class DataLabel
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataLabel.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataLabel::params(); }

    void onLoad(obc::Context &ctx)
    {
        // The labels are written at a change (a SET, a shared-memory update), not at a load: the
        // stored scene holds the last writes (a rebuilt interpreter mirror must not write again).
        m_loaded = true;
        resubscribe(ctx);
    }
    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (!m_loaded || index == P_PosX || index == P_PosY || index == P_PosZ)
            return;
        if (index == P_SharedMem || index == P_KeyData)
            resubscribe(ctx);
        apply(ctx);
    }
    OBCResult onData(obc::Context &ctx, std::string_view, std::string_view, uint32_t flags)
    {
        if (flags & OBC_DATA_SHARED_MEMORY)
            apply(ctx);
        return OBC_OK;
    }

private:
    static void resubscribe(obc::Context &ctx)
    {
        ctx.shmUnsubscribeAll();
        const obc::Params p = ctx.params();
        const int scope = obc::vdt::shmScope(p.i(P_SharedMem));
        const std::string key = obc::datakit::trim(p.str(P_KeyData));
        if (scope >= 0 && !key.empty())
            ctx.shmSubscribe(uint32_t(scope), key);
    }

    static bool input(const obc::Context &ctx, std::string *out)
    {
        const obc::Params p = ctx.params();
        const int scope = obc::vdt::shmScope(p.i(P_SharedMem));
        if (scope < 0) {
            *out = std::string(p.str(P_Data));
            return true;
        }
        std::string_view v;
        if (!ctx.shmGet(uint32_t(scope), obc::datakit::trim(p.str(P_KeyData)), &v))
            return false; // the key was never written: nothing to show
        *out = std::string(v);
        return true;
    }

    static Values values(const obc::Params &p, const std::string &text)
    {
        Values r;
        r.alphabetic = p.i(P_LabelType) == 1;
        r.raw = obc::vdt::items(text, p.str(P_DataDelim));
        if (r.alphabetic)
            return r;
        for (const std::string &s : r.raw)
            r.v.push_back(obc::vdt::itemValue(s));
        obc::charts::Fit f;
        f.fit = p.b(P_DataFit);
        f.scale = p.f(P_DataScale);
        f.offset = p.f(P_DataOffset);
        f.autoScale = p.b(P_DataAutoScale);
        f.detect = p.b(P_DataDetectLimits);
        f.start = p.f(P_DataStart);
        f.stop = p.f(P_DataStop);
        r.v = obc::charts::applyFit(r.v, f);
        if (p.b(P_RemoveMultiples)) {
            std::vector<double> u;
            for (double x : r.v)
                if (std::find(u.begin(), u.end(), x) == u.end())
                    u.push_back(x);
            r.v = u;
        }
        if (p.i(P_Sort) == 1)
            std::sort(r.v.begin(), r.v.end());
        else if (p.i(P_Sort) == 2)
            std::sort(r.v.begin(), r.v.end(), [](double a, double b) { return a > b; });
        if (p.b(P_NiceNubers))
            for (double &x : r.v)
                x = nice(x);
        return r;
    }

    static std::string numeric(const obc::Params &p, double v)
    {
        if (!p.b(P_DrawZero) && v == 0)
            return {};
        std::string t = obc::datakit::fixed(v, int(std::clamp<long>(p.i(P_Decimals), 0, 100)));
        if (p.b(P_CustomDecimalSymbol)) {
            const size_t dot = t.find('.');
            if (dot != std::string::npos)
                t.replace(dot, 1, std::string(p.str(P_DecimalSymbol)));
        }
        return std::string(p.str(P_Prefix)) + t + std::string(p.str(P_Unit));
    }

    // The window fraction of label i (−1 before its window, 1 after, PB4N§5).
    static std::vector<double> fractions(const obc::Params &p, const std::vector<double> &v)
    {
        const size_t n = v.size();
        std::vector<double> out(n, 1.0);
        if (!p.b(P_AnimateValues))
            return out;
        const double b = p.f(P_TotalLength);
        double sum = 0, before = 0;
        for (double x : v)
            sum += std::abs(x);
        for (size_t i = 0; i < n; ++i) {
            double lo = 0, hi = 0;
            if (p.b(P_RelativeLength)) {
                lo = 100.0 * double(i);
                hi = lo + 100;
            } else if (p.b(P_ConstSpeed)) {
                lo = 100.0 * double(i) / double(n);
                hi = 100.0 * double(i + 1) / double(n);
            } else if (sum > 0) {
                lo = before / sum * 100;
                hi = (before + std::abs(v[i])) / sum * 100;
            }
            before += std::abs(v[i]);
            out[i] = b < lo ? -1.0 : b >= hi ? 1.0 : (hi > lo ? (b - lo) / (hi - lo) : 1.0);
        }
        return out;
    }

    // The label containers: the children, plus copies of the first when CopyContainer asks for more.
    std::vector<Target> labels(obc::Context &ctx, size_t want)
    {
        std::vector<Target> out;
        const OBCNode self = ctx.self();
        if (!self.h)
            return out;
        const uint32_t k = ctx.childCount(self);
        for (uint32_t i = 0; i < k; ++i)
            out.push_back(obc::vdt::targetOf(ctx, ctx.child(self, i)));
        for (const std::string &l : m_made)
            if (out.size() < size_t(-1))
                out.push_back(Target{OBCNode{0}, l});
        if (!ctx.params().b(P_CopyContainer) || out.empty())
            return out;
        while (out.size() < want) {
            const Target &first = out.front();
            std::string copy;
            if (!first.location.empty()
                && obc::datakit::executeCommand(ctx, "THIS_SCENE*TREE COPY " + first.location + " " + (out.back().location.empty() ? first.location : out.back().location) + " NEXT", &copy)
                && !obc::datakit::isError(copy) && copy.rfind('#', 0) == 0) {
                copy = obc::datakit::trim(copy);
                m_made.push_back(copy);
                out.push_back(Target{OBCNode{0}, copy});
                continue;
            }
            if (!first.location.empty() || !first.node.h || !ctx.hasTreeEdits())
                break; // an interpreter owns the scene: its copies only (never one of the mirror alone)
            const OBCNode c = ctx.copyNode(first.node, self, ctx.childCount(self));
            if (!c.h)
                break;
            out.push_back(obc::vdt::targetOf(ctx, c));
        }
        return out;
    }

    void apply(obc::Context &ctx)
    {
        if (m_running)
            return;
        std::string text;
        if (!input(ctx, &text))
            return;
        const obc::Params p = ctx.params();
        m_running = true;
        const Values val = values(p, text);
        const size_t n = val.alphabetic ? val.raw.size() : val.v.size();
        const std::vector<Target> all = labels(ctx, n);
        const std::vector<double> frac = fractions(p, val.v);
        bool v4 = (ctx.renderEngine() & OBC_ENGINE_V4) != 0;
        if (!all.empty() && all.front().node.h) {
            const OBCGeometryInfo g = ctx.geometryInfo(all.front().node);
            v4 = g.source == OBC_GEOMETRY_V4_TEXT || (g.source != OBC_GEOMETRY_CLASSIC_TEXT && v4);
        }
        const std::string textPath = v4 ? "GEOM*UTF8_TEXT" : "GEOM*TEXT";
        const double alphaMax = p.f(P_Alphamax), scaleMax = p.f(P_Scalingmax);
        for (size_t i = 0; i < all.size(); ++i) {
            const Target &t = all[i];
            std::string s;
            double f = 1;
            if (i < n) {
                if (val.alphabetic) {
                    s = val.raw[i];
                } else {
                    f = i < frac.size() ? frac[i] : 1.0;
                    s = f < 0 ? std::string() : numeric(p, val.v[i] * f);
                }
            }
            write(ctx, t, textPath, s);
            if (i >= n)
                continue;
            static const uint32_t types[3] = {P_PosXType, P_PosYType, P_PosZType};
            for (int a = 0; a < 3; ++a) {
                const long type = p.i(types[a]);
                if (type == 0)
                    continue;
                const double offset = p.f(types[a] + 1), distance = p.f(types[a] + 2);
                double pos = 0;
                if (type == 2) {
                    pos = offset + (val.alphabetic ? obc::vdt::itemValue(val.raw[i]) : val.v[i]);
                } else {
                    pos = offset + (n > 1 ? double(i) * distance / double(n - 1) : 0.0);
                    if (a == 0 && p.i(P_HAlignment) == 1)
                        pos -= distance / 2;
                    else if (a == 0 && p.i(P_HAlignment) == 2)
                        pos -= distance;
                }
                write(ctx, t, std::string("TRANSFORMATION*POSITION*") + "XYZ"[a], obc::vdt::num(pos));
            }
            const double g = f < 0 ? 0.0 : f;
            if (p.b(P_UseAlpha)) {
                if (!t.location.empty()) {
                    std::string reply;
                    if (obc::datakit::executeCommand(ctx, t.location + "*ALPHA*ALPHA GET", &reply) && obc::datakit::isError(reply))
                        obc::datakit::executeCommand(ctx, t.location + "*ALPHA SET ALPHA*ALPHA");
                }
                write(ctx, t, "ALPHA*ALPHA", obc::vdt::num(alphaMax * g));
            }
            if (p.b(P_UseScaling)) {
                const std::string sc = obc::vdt::num(obc::vdt::nonZeroScale(scaleMax * g));
                write(ctx, t, "TRANSFORMATION*SCALING", sc + " " + sc + " " + sc);
            }
        }
        m_running = false;
    }

    static void write(obc::Context &ctx, const Target &t, const std::string &path, const std::string &value)
    {
        if (path.compare(0, 5, "GEOM*") == 0 && t.node.h && !ctx.hasText(t.node))
            return; // a label without a text geometry keeps its geometry
        obc::vdt::write(ctx, t, path, value);
    }

    bool m_loaded = false;
    bool m_running = false;
    std::vector<std::string> m_made; // copies made in the owning interpreter (not in this mirror yet)
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datalabel", OBC_VERSION(1, 0, 0), "DataLabel (data values as label texts and positions)", DataLabel)
