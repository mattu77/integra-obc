// The StockChart geometry (specs/plugins/b4m.md PB4M§3, §8): candle i at x = x0 + i·pitch … + w,
// w = CandleWidth (Single Candle) or CandleWidth / (n + (n − 1)·g) (Fit), pitch w·(1 + g), g =
// CandleGapRatio / 100, x0 from HAlignment [V]. The body spans open … close, the wick low … high
// with CandleWickRatio % of w, centred [V]; OBC draws their front faces at z = 0 (as BarChart's
// bars, PB4M§4: no measured view shows the depth faces) [I]. Colours (vertex colours with UseVertexColors): close > open =
// BullCandleColor, else BearCandleColor; wicks High / Low colours (style High/Low) or Bull / Bear
// [V]. DrawHigh / DrawLow 0 drop the upper / lower wick [V high]; DrawOpen 0 draws the body from
// close to high and the lower wick from low to open as measured [V one case, ?]; DrawClose 0 the
// mirror (body open … low) [I]. Per-series Fit (scale / offset) and the common AutoScale block over
// all four series [I]; ChangeType, pointers, bevels, RelativeLength / TotalLength and the
// animations are not modelled [D].
#include "StockChartParams.h"

#include <ChartKit.h>

#include <algorithm>
#include <cmath>

using namespace obc::geomkit;
using namespace obc::charts;
using namespace obc::plugins::StockChart;

namespace {

Rgba colorOf(const obc::Params &p, uint32_t i)
{
    const OBCColor c = p.color(i);
    return {c.r, c.g, c.b, c.a};
}

class StockChartGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/StockChart.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::StockChart::params(); }
    static OBCResult build(const obc::Params &p, obc::MeshBuilder &builder)
    {
        MeshOut m(builder);
        const bool custom = p.i(P_NumberFormat) == 1;
        auto series = [&](uint32_t data, uint32_t fit, uint32_t scale, uint32_t offset) {
            Fit f;
            f.fit = p.b(fit);
            f.scale = p.f(scale);
            f.offset = p.f(offset);
            return std::make_pair(parseData(p.str(data), p.str(P_DataDelim), custom, p.str(P_DecimalPoint)), f);
        };
        std::pair<std::vector<double>, Fit> s[4] = {series(P_DataOpen, P_DataOpenFit, P_DataOpenScale, P_DataOpenOffset),
                                                    series(P_DataClose, P_DataCloseFit, P_DataCloseScale, P_DataCloseOffset),
                                                    series(P_DataHigh, P_DataHighFit, P_DataHighScale, P_DataHighOffset),
                                                    series(P_DataLow, P_DataLowFit, P_DataLowScale, P_DataLowOffset)};
        size_t n = 0;
        double lo = 0, hi = 0;
        for (auto &[v, f] : s) {
            n = std::max(n, v.size());
            for (double x : v) {
                lo = std::min(lo, x);
                hi = std::max(hi, x);
            }
        }
        std::vector<double> val[4];
        for (int k = 0; k < 4; ++k) {
            auto &[v, f] = s[k];
            if (f.fit && p.b(P_DataAutoScale)) { // the common block over all series [I]
                const double l = p.b(P_DataDetectLimits) ? lo : std::min(0.0, lo), h = p.b(P_DataDetectLimits) ? hi : std::max(0.0, hi);
                for (double &x : v)
                    x = h > l ? p.f(P_DataStart) + (x - l) / (h - l) * (p.f(P_DataStop) - p.f(P_DataStart)) : p.f(P_DataStart);
            } else {
                v = applyFit(v, f);
            }
            val[k] = v;
            val[k].resize(n, 0.0);
        }
        if (n == 0) {
            m.finish();
            return OBC_OK;
        }
        const double g = std::max(0.0, p.f(P_CandleGapRatio)) / 100;
        const double w = p.i(P_WidthScaling) == 1 ? p.f(P_CandleWidth) / (double(n) + double(n - 1) * g) : p.f(P_CandleWidth);
        const double pitch = w * (1 + g), total = double(n) * w + double(n - 1) * w * g;
        const double x0 = alignShift(int(p.i(P_HAlignment)), total);
        const double ww = w * std::clamp(p.f(P_CandleWickRatio), 0.0, 100.0) / 100;
        const bool colors = p.b(P_UseVertexColors);
        m.vertexColors = colors;
        const Rgba bull = colorOf(p, P_BullCandleColor), bear = colorOf(p, P_BearCandleColor);
        const bool bbStyle = p.i(P_WickColorStyle) == 1;
        for (size_t i = 0; i < n; ++i) {
            const double o = val[0][i], c = val[1][i], h = val[2][i], l = val[3][i];
            const bool up = c > o;
            const Rgba body = up ? bull : bear;
            const Rgba hw = bbStyle ? colorOf(p, up ? P_BullWickColor : P_BearWickColor) : colorOf(p, P_HighWickColor);
            const Rgba lw = bbStyle ? colorOf(p, up ? P_BullWickColor : P_BearWickColor) : colorOf(p, P_LowWickColor);
            const double bx0 = x0 + double(i) * pitch, bx1 = bx0 + w, cx = (bx0 + bx1) / 2;
            double b0 = std::min(o, c), b1 = std::max(o, c);
            double upperFrom = b1, lowerTo = b0;
            bool drawUpper = p.b(P_DrawHigh), drawLower = p.b(P_DrawLow);
            if (!p.b(P_DrawOpen)) { // [V one case]
                b0 = c;
                b1 = h;
                drawUpper = false;
                lowerTo = o;
                m.note = "StockChart: DrawOpen / DrawClose 0 approximate (PB4M-Q11)";
            } else if (!p.b(P_DrawClose)) { // [I] the mirror
                b0 = l;
                b1 = o;
                drawLower = false;
                upperFrom = c;
                m.note = "StockChart: DrawOpen / DrawClose 0 approximate (PB4M-Q11)";
            }
            if (b1 > b0)
                box(m, bx0, bx1, b0, b1, 0, 0, colors ? &body : nullptr);
            if (drawUpper && h > upperFrom && ww > 0)
                box(m, cx - ww / 2, cx + ww / 2, upperFrom, h, 0, 0, colors ? &hw : nullptr);
            if (drawLower && lowerTo > l && ww > 0)
                box(m, cx - ww / 2, cx + ww / 2, l, lowerTo, 0, 0, colors ? &lw : nullptr);
        }
        m.finish();
        return OBC_OK;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.stockchart", OBC_VERSION(1, 0, 0), "StockChart geometry (VisualDataTools candles from open / close / high / low)", StockChartGeometry)
