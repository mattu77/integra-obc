// OBC Plugin SDK example (SKA§12.3, SKB§7): a pure geometry plugin. A disc
// (a fan) with `rays` triangular rays around it (one strip), coloured from
// the centre colour to the tip colour.
#include <obc/math.hpp>
#include <obc/plugin.hpp>

#include <cmath>

class ObcExampleStarburst
{
public:
    enum P : uint32_t { Rays, Radius, Length, Width, Centre, Tip, Count };

    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = "ObcExampleStarburst";
        s.displayName = "Example Starburst";
        s.folder = "Examples";
        s.icon = "icons/ObcExampleStarburst.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY;
        return s;
    }
    static const obc::ParamList &params()
    {
        static const obc::ParamList p{obc::intParam("rays", "Rays", 12, 3, 360), obc::floatParam("radius", "Disc Radius", 20, 0, 100000),
                                      obc::floatParam("length", "Ray Length", 60, 0, 100000),
                                      obc::floatParam("width", "Ray Width (deg)", 10, 0, 120),
                                      obc::colorParam("centre", "Centre Colour", 1, 1, 0.6f, 1),
                                      obc::colorParam("tip", "Tip Colour", 1, 0.4f, 0, 0)};
        return p;
    }

    static OBCVertex vertex(double x, double y, double u, double v, OBCColor c)
    {
        return OBCVertex{float(x), float(y), 0, 0, 0, 1, float(u), float(v), c.r, c.g, c.b, c.a};
    }

    static OBCResult build(const obc::Params &p, obc::MeshBuilder &m)
    {
        const int rays = int(p.i(Rays));
        const double r = p.f(Radius), len = p.f(Length), half = obc::math::radians(p.f(Width)) / 2;
        const OBCColor centre = p.color(Centre), tip = p.color(Tip);
        const double outer = r + len;
        auto uv = [outer](double x, double y) { return std::pair{x / (2 * outer) + 0.5, y / (2 * outer) + 0.5}; };
        // The disc: one fan.
        m.begin(OBC_PRIM_TRIANGLE_FAN);
        m.add(vertex(0, 0, 0.5, 0.5, centre));
        for (int k = 0; k <= 4 * rays; ++k) {
            const double a = 2 * obc::math::Pi * k / (4 * rays);
            const auto [u, v] = uv(r * std::cos(a), r * std::sin(a));
            m.add(vertex(r * std::cos(a), r * std::sin(a), u, v, centre));
        }
        m.end();
        // The rays: one triangle each.
        m.begin(OBC_PRIM_TRIANGLES);
        for (int k = 0; k < rays; ++k) {
            const double a = 2 * obc::math::Pi * k / rays;
            const double xs[3] = {r * std::cos(a - half), outer * std::cos(a), r * std::cos(a + half)};
            const double ys[3] = {r * std::sin(a - half), outer * std::sin(a), r * std::sin(a + half)};
            for (int i = 0; i < 3; ++i) {
                const auto [u, v] = uv(xs[i], ys[i]);
                m.add(vertex(xs[i], ys[i], u, v, i == 1 ? tip : centre));
            }
        }
        m.end();
        m.setFlags(OBC_MESH_VERTEX_COLORS);
        return OBC_OK;
    }
};

OBC_PLUGIN_MODULE("org.integra.obc.example.starburst", OBC_VERSION(1, 0, 0), "Example geometry plugin", ObcExampleStarburst)
