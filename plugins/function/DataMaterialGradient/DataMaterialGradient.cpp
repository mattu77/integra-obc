// DataMaterialGradient (specs/plugins/b4j.md PB4J§11): t = clamp((x − dataMin)/(dataMax − dataMin), 0, 1)
// (a value that is not a number: nothing) sets the chosen colour (`color`: AMBIENT, DIFFUSE, SPECULAR,
// EMISSION) of the target's classic material, alpha 1; no material → nothing (none is created) [V].
// - source Plugin: sColor → tColor in HSV, the hue linear without wrap (red → blue passes yellow,
//   green, cyan; red → magenta goes the long way), s and v linear, quantised to 8 bits (truncated) [V];
//   the colours' alpha is ignored [V].
// - source Palette: the `image` pixel at x = floor(t'·(w − 1)) of the top row,
//   t' = (imgMin + t·(imgMax − imgMin))/100 [V x; the imgMin/Max scaling and the row I].
#include "DataMaterialGradientParams.h"

#include <DataKit.h>

#include <algorithm>
#include <cmath>
#include <string>

using namespace obc::datakit;
using namespace obc::plugins::DataMaterialGradient;

namespace {

struct Hsv {
    double h = 0, s = 0, v = 0;
};

Hsv toHsv(double r, double g, double b)
{
    const double mx = std::max({r, g, b}), mn = std::min({r, g, b}), d = mx - mn;
    Hsv o;
    o.v = mx;
    o.s = mx > 0 ? d / mx : 0;
    if (d > 0) {
        if (mx == r)
            o.h = 60 * std::fmod((g - b) / d + 6, 6.0);
        else if (mx == g)
            o.h = 60 * ((b - r) / d + 2);
        else
            o.h = 60 * ((r - g) / d + 4);
    }
    return o;
}

void toRgb(const Hsv &c, double rgb[3])
{
    const double h = std::fmod(std::max(c.h, 0.0), 360.0) / 60.0;
    const int i = int(std::floor(h)) % 6;
    const double f = h - std::floor(h), p = c.v * (1 - c.s), q = c.v * (1 - c.s * f), t = c.v * (1 - c.s * (1 - f));
    const double table[6][3] = {{c.v, t, p}, {q, c.v, p}, {p, c.v, t}, {p, q, c.v}, {t, p, c.v}, {c.v, p, q}};
    for (int k = 0; k < 3; ++k)
        rgb[k] = table[i][k];
}

// 8-bit quantisation (truncation; the margin keeps an exact 8-bit level such as 128/255 in float).
int byteOf(double c) { return std::clamp(int(std::floor(c * 255.0 + 1e-3)), 0, 255); }

class DataMaterialGradient : public FieldReader<DataMaterialGradient>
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
        s.icon = "icons/DataMaterialGradient.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataMaterialGradient::params(); }

    void apply(obc::Context &ctx, std::string_view value)
    {
        static const char *const slots[] = {"MATERIAL*AMBIENT", "MATERIAL*DIFFUSE", "MATERIAL*SPECULAR", "MATERIAL*EMISSION"};
        const obc::Params p = ctx.params();
        const OBCNode t = target(ctx, P_IsOther);
        double x = 0;
        const char *slot = slots[std::clamp(p.i(P_color), 0L, 3L)];
        if (!t.h || !scanNumber(value, &x) || !query(ctx, t, slot))
            return;
        const double d = p.f(P_dataMax) - p.f(P_dataMin);
        const double tt = d != 0 && std::isfinite(x) ? std::clamp((x - p.f(P_dataMin)) / d, 0.0, 1.0) : 0.0;
        int rgb[3] = {0, 0, 0};
        if (p.i(P_source) == 1) {
            if (!palette(ctx, p, tt, rgb))
                return;
        } else {
            const OBCColor a = p.color(P_sColor), b = p.color(P_tColor);
            const Hsv ha = toHsv(a.r, a.g, a.b), hb = toHsv(b.r, b.g, b.b);
            const Hsv m{ha.h + tt * (hb.h - ha.h), ha.s + tt * (hb.s - ha.s), ha.v + tt * (hb.v - ha.v)};
            double c[3];
            toRgb(m, c);
            for (int k = 0; k < 3; ++k)
                rgb[k] = byteOf(c[k]);
        }
        std::string text;
        for (int k = 0; k < 3; ++k)
            text += general(rgb[k] / 255.0, 9) + " ";
        command(ctx, t, slot, "SET " + text + "1");
    }

private:
    // The palette pixel (top row) through the host's image pixels (ASST).
    static bool palette(obc::Context &ctx, const obc::Params &p, double t, int rgb[3])
    {
        const OBCAssetApi *assets = obc::Host::get().assets();
        const std::string_view ref = p.str(P_image);
        if (!assets || !ctx.raw() || ref.empty())
            return false;
        const OBCImage img = ctx.resolveImage(ref);
        if (!img.h)
            return false;
        OBCImageInfo info{};
        info.struct_size = sizeof info;
        bool ok = false;
        size_t stride = 0;
        if (assets->image_info(ctx.raw(), img, &info) == OBC_OK && info.width > 0 && info.height > 0) {
            if (const uint8_t *px = assets->image_pixels(ctx.raw(), img, OBC_PIXELS_RGBA8, &stride)) {
                const double tp = (p.f(P_imgMin) + t * (p.f(P_imgMax) - p.f(P_imgMin))) / 100.0;
                const int x = std::clamp(int(std::floor(tp * (info.width - 1) + 1e-9)), 0, info.width - 1);
                for (int k = 0; k < 3; ++k)
                    rgb[k] = px[size_t(x) * 4 + size_t(k)];
                ok = true;
            }
            assets->release_pixels(ctx.raw(), img);
        }
        return ok;
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datamaterialgradient", OBC_VERSION(1, 0, 0), "DataMaterialGradient (a data field into a material colour)", DataMaterialGradient)
