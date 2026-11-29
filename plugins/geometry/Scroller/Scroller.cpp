// The Scroller geometry (specs/plugins/b2-geometry.md PB2G§3): the Viz Ticker carousel. As
// loaded (no ticker feed) it draws only its bounds outline when showBounds [V box (w + 2) ×
// (h + 2)]; the engine's outline has 35 vertices / 8 primitives whose layout is not known:
// OBC draws four bars (16 / 4) and marks the layout unknown. Element instancing from the ticker
// source (SK-Q14, SK-Q19) is not available.
#include "ScrollerParams.h"

#include <BoundsOutline.h>

using namespace obc::geomkit;
using namespace obc::plugins::Scroller;

class ScrollerGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Scroller.svg";
        s.flags = OBC_CLASS_PURE_GEOMETRY;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Scroller::params(); }
    static OBCResult build(const obc::Params &params, obc::MeshBuilder &builder)
    {
        const Values p(params);
        MeshOut m(builder);
        if (p.flag(P_showBounds)) {
            boundsOutline(m, p.number(P_width), p.number(P_height));
            m.layoutKnown = false;
        }
        m.note = "Scroller: ticker elements not instanced (SK-Q14, SK-Q19)";
        m.finish();
        return OBC_OK;
    }
};

OBC_PLUGIN_MODULE("org.integra.obc.scroller", OBC_VERSION(1, 0, 0), "Scroller ticker geometry (bounds outline; no ticker feed)", ScrollerGeometry)
