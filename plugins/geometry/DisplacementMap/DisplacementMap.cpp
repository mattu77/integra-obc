// The DisplacementMap ("Displace") geometry plugin (specs/plugins/b4b.md PB4B§14): a height
// field over x, y ±xsize/2 × ±ysize/2. `detail` is the cell size in scene units: cols =
// floor(xsize/detail), rows = floor(ysize/detail), the grid covers cols·detail × rows·detail
// from the −x −y corner [V]. Triangle Strip: cols strips of 2·(rows + 1) vertices; Optimized
// Quads: one primitive of 6·cols·rows triangle vertices [V]. z = height · v / 100 with v the
// 8-bit grey of the image texel (`inverse`: 255 − v; no image: 0, or 255 with inverse) [V].
// Sampling [I]: vertex (i, j) reads the texel at ((i / cols)·txtxwidth% + txtxoffset%) ×
// width (likewise y), `clamp` Repeat wraps / Clamp clamps, `subtexel` interpolates between
// texels, `texelsize` n averages n × n texels; `texcoord` None / Full / Part sets the UVs.
// Needs the host's image pixels (ASST): an impure geometry built with the scene context.
#include "DisplacementMapParams.h"

#include <GeomKit.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace obc::geomkit;
using namespace obc::plugins::DisplacementMap;

namespace {

struct Image {
    const uint8_t *pixels = nullptr;
    size_t stride = 0;
    int w = 0, h = 0;
    bool valid() const { return pixels && w > 0 && h > 0; }
    double grey(int x, int y) const
    {
        const uint8_t *px = pixels + size_t(y) * stride + size_t(x) * 4;
        return (px[0] + px[1] + px[2]) / 3.0;
    }
};

class Sampler
{
public:
    Sampler(const Image &img, bool clampMode, bool subtexel, int texelsize) : m_img(img), m_clamp(clampMode), m_sub(subtexel), m_n(std::max(1, texelsize)) {}
    // Grey at the texture coordinates (s, t) in texels.
    double at(double s, double t) const
    {
        double sum = 0;
        for (int a = 0; a < m_n; ++a)
            for (int b = 0; b < m_n; ++b)
                sum += one(s + a - (m_n - 1) / 2.0, t + b - (m_n - 1) / 2.0);
        return sum / (m_n * m_n);
    }

private:
    int wrap(int i, int n) const
    {
        if (m_clamp)
            return std::clamp(i, 0, n - 1);
        i %= n;
        return i < 0 ? i + n : i;
    }
    double texel(int x, int y) const { return m_img.grey(wrap(x, m_img.w), wrap(y, m_img.h)); }
    double one(double s, double t) const
    {
        if (!m_sub)
            return texel(int(std::floor(s)), int(std::floor(t)));
        const double fs = std::floor(s - 0.5), ft = std::floor(t - 0.5);
        const double gs = s - 0.5 - fs, gt = t - 0.5 - ft;
        const int x = int(fs), y = int(ft);
        return (1 - gs) * (1 - gt) * texel(x, y) + gs * (1 - gt) * texel(x + 1, y) + (1 - gs) * gt * texel(x, y + 1) + gs * gt * texel(x + 1, y + 1);
    }
    const Image &m_img;
    bool m_clamp, m_sub;
    int m_n;
};

void displace(const obc::Params &p, obc::Context &ctx, MeshOut &m)
{
    const int detail = std::clamp(int(p.i(P_detail)), 1, 10000);
    const double xsize = std::max(0.0, p.f(P_xsize)), ysize = std::max(0.0, p.f(P_ysize));
    const double height = p.f(P_height);
    const double offX = p.f(P_txtxoffset) / 100, offY = p.f(P_txtyoffset) / 100, widX = p.f(P_txtxwidth) / 100, widY = p.f(P_txtywidth) / 100;
    const bool quads = p.i(P_patchmode) == 1, inverse = p.i(P_inverse) == 1, clampMode = p.i(P_clamp) == 1, subtexel = p.i(P_subtexel) == 1;
    const int texelsize = std::clamp(int(p.i(P_texelsize)), 1, 4), texcoord = std::clamp(int(p.i(P_texcoord)), 0, 2);
    const int cols = int(std::floor(xsize / detail + 1e-9)), rows = int(std::floor(ysize / detail + 1e-9));
    if (cols <= 0)
        return;
    Image img;
    const OBCAssetApi *assets = obc::Host::get().assets();
    const std::string_view ref = p.str(P_image);
    OBCImage handle{0};
    if (assets && ctx.raw() && !ref.empty()) {
        handle = ctx.resolveImage(ref);
        if (handle.h) {
            OBCImageInfo info{};
            info.struct_size = sizeof info;
            if (assets->image_info(ctx.raw(), handle, &info) == OBC_OK) {
                img.w = info.width;
                img.h = info.height;
                img.pixels = assets->image_pixels(ctx.raw(), handle, OBC_PIXELS_RGBA8, &img.stride);
            }
        }
    }
    const Sampler sampler(img, clampMode, subtexel, texelsize);
    auto z = [&](int i, int j) {
        double v = 0;
        if (img.valid()) {
            const double fs = (cols > 0 ? double(i) / cols : 0) * widX + offX, ft = (rows > 0 ? double(j) / rows : 0) * widY + offY;
            v = sampler.at(fs * img.w, ft * img.h);
        }
        if (inverse)
            v = 255 - v;
        return height * v / 100;
    };
    auto uv = [&](int i, int j, double &u, double &v) {
        if (texcoord == 0) {
            u = v = 0;
        } else if (texcoord == 1) {
            u = cols > 0 ? double(i) / cols : 0;
            v = rows > 0 ? double(j) / rows : 0;
        } else {
            u = (cols > 0 ? double(i) / cols : 0) * widX + offX;
            v = (rows > 0 ? double(j) / rows : 0) * widY + offY;
        }
    };
    const double x0 = -xsize / 2, y0 = -ysize / 2;
    // Normals from the height differences of the neighbours.
    auto vertex = [&](int i, int j) {
        double u, v;
        uv(i, j, u, v);
        const double zc = z(i, j);
        const double zl = z(std::max(0, i - 1), j), zr = z(std::min(cols, i + 1), j), zd = z(i, std::max(0, j - 1)), zu = z(i, std::min(rows, j + 1));
        Vec3d n{-(zr - zl) / (2.0 * detail), -(zu - zd) / (2.0 * detail), 1};
        const double l = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
        n = {n.x / l, n.y / l, n.z / l};
        return vtx(x0 + double(i) * detail, y0 + double(j) * detail, zc, u, v, n);
    };
    if (quads) {
        if (rows <= 0)
            return;
        if (!img.valid()) {
            // Flat: the optimisation merges everything into one quad (6 vertices [V]).
            m.beginPrimitive(P::Triangles);
            m.add(vertex(0, 0));
            m.add(vertex(cols, 0));
            m.add(vertex(cols, rows));
            m.add(vertex(0, 0));
            m.add(vertex(cols, rows));
            m.add(vertex(0, rows));
            m.endPrimitive();
            return;
        }
        m.builder().reserve(uint32_t(6 * cols * rows), 1);
        m.beginPrimitive(P::Triangles);
        for (int i = 0; i < cols; ++i)
            for (int j = 0; j < rows; ++j) {
                m.add(vertex(i, j));
                m.add(vertex(i + 1, j));
                m.add(vertex(i + 1, j + 1));
                m.add(vertex(i, j));
                m.add(vertex(i + 1, j + 1));
                m.add(vertex(i, j + 1));
            }
        m.endPrimitive();
        return;
    }
    m.builder().reserve(uint32_t(cols * 2 * (rows + 1)), uint32_t(cols));
    for (int i = 0; i < cols; ++i) {
        m.beginPrimitive(P::TriangleStrip);
        for (int j = 0; j <= rows; ++j) {
            m.add(vertex(i, j));
            m.add(vertex(i + 1, j));
        }
        m.endPrimitive();
    }
    if (handle.h && !img.valid())
        ctx.approximate("DisplacementMap: image pixels not available, drawn flat");
}

} // namespace

class DisplacementMapGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DisplacementMap.svg";
        s.flags = 0; // impure: reads the image through the scene context
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DisplacementMap::params(); }
    static OBCResult build(const obc::Params &params, obc::MeshBuilder &builder, obc::Context &ctx)
    {
        MeshOut m(builder);
        displace(params, ctx, m);
        m.finish();
        return OBC_OK;
    }
};

OBC_PLUGIN_MODULE("org.integra.obc.displacementmap", OBC_VERSION(1, 0, 0), "Displace geometry (height field from an image)", DisplacementMapGeometry)
