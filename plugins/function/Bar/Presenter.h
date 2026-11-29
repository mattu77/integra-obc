// The Presenter plugins' shared part (specs/plugins/b4n.md PB4N§9 … §12): the descendants carrying a
// plugin, depth-first in tree order (containers without it are skipped, grandchildren count), and
// another instance's parameter by name.
#pragma once

#include <VdtKit.h>

#include <algorithm>
#include <initializer_list>
#include <vector>

namespace obc::presenter {

struct Hit {
    OBCNode node{0};
    OBCInstance inst{0};
};

inline void descendants(const obc::Context &ctx, OBCNode n, const char *cls, std::vector<Hit> &out)
{
    const uint32_t k = ctx.childCount(n);
    for (uint32_t i = 0; i < k; ++i) {
        const OBCNode c = ctx.child(n, i);
        if (const OBCInstance f = ctx.functionInstance(c, cls); f.h)
            out.push_back(Hit{c, f});
        descendants(ctx, c, cls, out);
    }
}

inline double number(const obc::Context &ctx, OBCInstance i, const char *name, double fallback = 0)
{
    const int32_t k = obc::vdt::paramOf(ctx, i, name);
    const obc::Params p = ctx.paramsOf(i);
    return k < 0 || !p.valid() ? fallback : p.f(uint32_t(k));
}

// Sets a parameter of another instance when it differs (deferred inside execute).
inline void setNumber(const obc::Context &ctx, OBCInstance i, const char *name, double v)
{
    const int32_t k = obc::vdt::paramOf(ctx, i, name);
    const obc::Params p = ctx.paramsOf(i);
    if (k < 0 || !p.valid() || p.f(uint32_t(k)) == v)
        return;
    ctx.setParamOf(i, uint32_t(k), v);
}

// The nearest ancestor of n carrying one of the classes (a null node when none).
inline OBCNode nearest(const obc::Context &ctx, OBCNode n, std::initializer_list<const char *> classes)
{
    for (OBCNode a = ctx.parent(n); a.h; a = ctx.parent(a))
        for (const char *c : classes)
            if (ctx.functionInstance(a, c).h)
                return a;
    return OBCNode{0};
}

} // namespace obc::presenter
