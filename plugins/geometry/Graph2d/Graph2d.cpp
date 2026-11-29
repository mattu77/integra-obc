// The Graph2d geometry (specs/plugins/b4m.md PB4M§9): without a data source (a channel / the data
// file `fileName`, PB4M-Q8 [D]) the original answers a degenerate box 0 −1 0 … 0 1 0 with 4
// vertices / 1 primitive and draws nothing, in every graph type [V]; OBC builds the same
// zero-area strip. The data paths (channel, Remote, `refresh` of the data file, the Graph / Line /
// Bars drawing) are not implemented: store + inert, reported approximate.
#include "Graph2dParams.h"

#include <GeomKit.h>

using namespace obc::geomkit;
using namespace obc::plugins::Graph2d;

namespace {

class Graph2dGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Graph2d.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Graph2d::params(); }
    static OBCResult build(const obc::Params &, obc::MeshBuilder &builder)
    {
        MeshOut m(builder);
        m.beginPrimitive(P::TriangleStrip);
        m.add(vtx(0, -1, 0, 0, 0));
        m.add(vtx(0, 1, 0, 0, 1));
        m.add(vtx(0, -1, 0, 1, 0));
        m.add(vtx(0, 1, 0, 1, 1));
        m.endPrimitive();
        m.note = "Graph2d: no data source (channel / data file) is read; nothing drawn (PB4M-Q8)";
        m.finish();
        return OBC_OK;
    }
    void onButton(obc::Context &ctx, uint32_t) { ctx.approximate("Graph2d: Refresh Data File not implemented (PB4M-Q8)"); }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.graph2d", OBC_VERSION(1, 0, 0), "Graph2d geometry (data-file graph; inert without a data source)", Graph2dGeometry)
