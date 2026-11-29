// The Cora function (specs/plugins/b2-tools.md PB2T§2): sorts the children of its container
// in the tree when `execute` is pressed (a parameter change alone does nothing [V]). Keys: Name
// byte-wise [V], X / Y / Z position [V X Y, I Z], Vis active flag [V], Alpha (alpha %, 100
// without one) [D/I], Key (the key alpha is not modelled: 100 [I]), Rand: each child keeps its
// place with probability 1 − random_weight, else a seeded random key [D; not the original's
// sequence]. Stable ascending, "Highest first" stable descending [V]. The reorder is a tree edit
// through SCEN v2 move_sibling (SK-Q13).
#include "CoraParams.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

using namespace obc::plugins::Cora;

namespace {

class Cora
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Cora.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Cora::params(); }

    void onButton(obc::Context &ctx, uint32_t index)
    {
        if (index != P_execute)
            return;
        const OBCNode self = ctx.self();
        const uint32_t n = self.h ? ctx.childCount(self) : 0;
        if (n < 2)
            return;
        const obc::Params p = ctx.params();
        struct Item {
            OBCNode node;
            double key = 0;
            std::string name;
        };
        std::vector<Item> items;
        const long criteria = p.i(P_criteria);
        uint64_t seed = uint64_t(p.i(P_random_seed)) ^ (m_presses++ * 0x9E3779B97F4A7C15ull);
        auto rnd = [&seed] {
            seed = seed * 6364136223846793005ull + 1442695040888963407ull;
            return double(seed >> 11) / double(1ull << 53);
        };
        for (uint32_t i = 0; i < n; ++i) {
            Item it;
            it.node = ctx.child(self, i);
            it.name = std::string(ctx.name(it.node));
            const OBCTransform t = ctx.transform(it.node, OBC_TF_POSITION | OBC_TF_ALPHA);
            switch (criteria) {
            case 1: it.key = t.position.x; break;
            case 2: it.key = t.position.y; break;
            case 3: it.key = t.position.z; break;
            case 4: it.key = ctx.active(it.node) ? 1 : 0; break;
            case 5: it.key = t.alpha_on ? t.alpha * 100 : 100; break;
            case 6: it.key = 100; break;
            case 7: it.key = rnd() < p.f(P_random_weight) ? rnd() * n : double(i); break;
            default: break;
            }
            items.push_back(it);
        }
        const bool high = p.i(P_mode) == 1;
        std::stable_sort(items.begin(), items.end(), [&](const Item &a, const Item &b) {
            if (criteria == 0)
                return high ? b.name < a.name : a.name < b.name; // byte-wise: capitals first [V]
            return high ? b.key < a.key : a.key < b.key;
        });
        for (uint32_t k = 0; k < n; ++k)
            if (ctx.moveSibling(items[k].node, k) != OBC_OK) {
                ctx.warn("Cora: the host cannot reorder children (SCEN v2 missing)");
                return;
            }
    }

private:
    uint64_t m_presses = 0; // Rand: a new order on every press [V]
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.cora", OBC_VERSION(1, 0, 0), "Cora (sorts the children of its container)", Cora)
