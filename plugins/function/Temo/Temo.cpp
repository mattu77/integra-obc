// The Temo tile animation (specs/plugins/b2-effects.md PB2E§2): shows tile `show_tile` of a
// texture split into no_horizontal × no_vertical tiles, as a draw-time texture coordinate
// transform of its container (ABI 1.1 adjust_texture, SK-Q17): k = show_tile − 1, column
// k mod h, row k div h counted from the top of the image [I]; st' = (st + (cx, v−1−cy)) / (h, v).
#include "TemoParams.h"

#include <algorithm>

using namespace obc::plugins::Temo;

namespace {

class Temo
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Temo.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Temo::params(); }

    // The tile of the last run: a switched-off Temo keeps it (PL§3.5).
    OBCResult execute(obc::Context &ctx)
    {
        m_tile = tileOf(ctx.params());
        m_haveTile = true;
        return OBC_OK;
    }

    void adjustTexture(obc::Context &ctx, OBCNode owner, double *a) const
    {
        if (owner.h != ctx.self().h)
            return;
        const auto [h, v, k] = m_haveTile ? m_tile : tileOf(ctx.params());
        const double cx = double(k % h), cy = double(k / h);
        a[0] /= double(h);
        a[1] /= double(h);
        a[2] = (a[2] + cx) / double(h);
        a[3] /= double(v);
        a[4] /= double(v);
        a[5] = (a[5] + double(v - 1) - cy) / double(v);
    }

private:
    struct Tile {
        long h = 1, v = 1, k = 0;
    };
    static Tile tileOf(const obc::Params &p)
    {
        const long h = std::max(1L, p.i(P_no_horizontal)), v = std::max(1L, p.i(P_no_vertical));
        return {h, v, std::clamp(p.i(P_show_tile) - 1, 0L, h * v - 1)};
    }
    Tile m_tile;
    bool m_haveTile = false;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.temo", OBC_VERSION(1, 0, 0), "Temo tile animation (one tile of a tiled texture)", Temo)
