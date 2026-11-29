// The CFxAlpha container effect (specs/plugins/b2-effects.md PB2E§1): fades the children of its
// container in sequence at draw time (no stored property changes [V]). The per-child factor is
// the ABI 1.1 child hook (OBC_CLASS_ADJUST_CHILDREN, SK-Q16); the formulas are [I] (PB2-Q3):
//   P = progress/100 · (Absolute ? n : 10), R = max(effect_range, ε)
//   k_i by direction (Start i, End n−1−i, Random a seeded permutation, Static 0, Center
//   |i − (n−1)/2|, 2 Center min(i, n−1−i)); t_i = clamp((P·(n − 1 + R)/n − k_i)/R, 0, 1);
//   Wave t' = 1 − |2t − 1| (the wave centre size is not applied); Soft = smoothstep;
//   alpha_i = (alpha_begin + s_i·(alpha_end − alpha_begin))/100.
// Children order: Tree, or by world x (Horizontal) / world y (Vertical, top first), Right
// reversed. The factors are computed in execute (so `--plugins off` draws without them).
#include "CFxAlphaParams.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numeric>
#include <utility>
#include <vector>

using namespace obc::plugins::CFxAlpha;

namespace {

class CFxAlpha
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/CFxAlpha.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_ADJUST_CHILDREN;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::CFxAlpha::params(); }

    OBCResult execute(obc::Context &ctx)
    {
        m_alpha.clear();
        const OBCNode self = ctx.self();
        const uint32_t n = self.h ? ctx.childCount(self) : 0;
        if (!n)
            return OBC_OK;
        const obc::Params p = ctx.params();
        std::vector<std::pair<double, OBCNode>> kids;
        const long order = p.i(P_container_order);
        for (uint32_t i = 0; i < n; ++i) {
            const OBCNode k = ctx.child(self, i);
            double key = i;
            if (order != 0) {
                OBCMat4 w{};
                obc::Host::get().scene().world_matrix(ctx.raw(), k, &w);
                key = order == 1 ? w.m[12] : -w.m[13]; // Vertical: top first [I]
            }
            kids.push_back({key, k});
        }
        std::stable_sort(kids.begin(), kids.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
        if (p.i(P_container_direction) == 1)
            std::reverse(kids.begin(), kids.end());
        const double count = double(n);
        const double P = p.f(P_progress) / 100.0 * (p.i(P_progress_type) == 0 ? count : 10.0);
        const double R = std::max(p.f(P_effect_range), 1e-6);
        std::vector<double> rank(n);
        std::iota(rank.begin(), rank.end(), 0.0);
        const long dir = p.i(P_direction);
        if (dir == 2) { // Random: a seeded permutation (not the original's sequence)
            uint64_t s = uint64_t(p.i(P_random_seed_base)) * 6364136223846793005ull + 1442695040888963407ull;
            for (uint32_t i = n - 1; i > 0; --i) {
                s = s * 6364136223846793005ull + 1442695040888963407ull;
                std::swap(rank[i], rank[uint32_t((s >> 33) % (i + 1))]);
            }
        }
        const double b = p.f(P_alpha_begin), e = p.f(P_alpha_end);
        for (uint32_t i = 0; i < n; ++i) {
            double k = rank[i];
            switch (dir) {
            case 1: k = count - 1 - i; break;
            case 3: k = 0; break;
            case 5: k = std::abs(double(i) - (count - 1) / 2); break;
            case 6: k = std::min(double(i), count - 1 - i); break;
            default: break;
            }
            double t = std::clamp((P * (count - 1 + R) / count - k) / R, 0.0, 1.0);
            if (dir == 4)
                t = 1 - std::abs(2 * t - 1);
            const double s = p.i(P_interpolate) == 1 ? t * t * (3 - 2 * t) : t;
            m_alpha.push_back({kids[i].second.h, (b + s * (e - b)) / 100.0});
        }
        if (dir == 4 || dir == 2)
            ctx.approximate("CFxAlpha: wave / random sequence inferred (PB2-Q3)");
        return OBC_OK;
    }

    void adjustAlpha(obc::Context &ctx, OBCNode owner, double &alpha) const
    {
        if (owner.h == ctx.self().h)
            return;
        for (const auto &[h, a] : m_alpha)
            if (h == owner.h) {
                alpha *= a;
                return;
            }
    }

private:
    std::vector<std::pair<uint64_t, double>> m_alpha; // child handle → factor
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.cfxalpha", OBC_VERSION(1, 0, 0), "CFxAlpha container effect (fades the children in sequence)", CFxAlpha)
