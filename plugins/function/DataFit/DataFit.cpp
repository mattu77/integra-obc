// DataFit (specs/plugins/b4n.md PB4N§4): up to five slots map a shared-memory source key into a
// destination key [V]. On a change of a source key (and on any DataFit parameter SET, ResendData) the
// source string is split at DataDelimSrc (blanks around items ignored, an empty or non-numeric item
// = 0), each value mapped v·Scale + Offset, or with Autoscale Start + (v − min)/(max − min)·(Stop −
// Start) over the actual min / max (Scale / Offset ignored; a single value or all equal → `-nan(ind)`
// items), printed `%f` and joined with DataDelimDest. SharedMem Inactive or TransferMode Array: nothing
// written (Array semantics [D]). Two slots reading the same source key: only the first delivers [V].
// Input numbers are read with `.` (the engine host's Polish locale truncated `1.5`, PB4N-Q11 [I]).
// Slot 5 delivered nothing in the measurement (PB4N-Q2): OBC's slot 5 is inert as measured [I].
#include "DataFitParams.h"

#include <VdtKit.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <vector>

using namespace obc::plugins::DataFit;

namespace {

constexpr uint32_t kSlotStride = P_KeyDataSrc2 - P_KeyDataSrc1;
constexpr int kSlots = 4; // slot 5: measured inert (PB4N-Q2)

class DataFit
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataFit.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataFit::params(); }

    void onLoad(obc::Context &ctx)
    {
        m_loaded = true;
        resubscribe(ctx); // written at a change, not at a load (a rebuilt mirror must not write again)
    }
    void onParamChanged(obc::Context &ctx, uint32_t)
    {
        if (!m_loaded)
            return;
        resubscribe(ctx);
        run(ctx, {});
    }
    void onButton(obc::Context &ctx, uint32_t index)
    {
        if (index == P_ResendData)
            run(ctx, {});
    }
    OBCResult onData(obc::Context &ctx, std::string_view key, std::string_view, uint32_t flags)
    {
        if (flags & OBC_DATA_SHARED_MEMORY)
            run(ctx, std::string(key));
        return OBC_OK;
    }

private:
    static void resubscribe(obc::Context &ctx)
    {
        ctx.shmUnsubscribeAll();
        const obc::Params p = ctx.params();
        const int scope = obc::vdt::shmScope(p.i(P_SharedMem));
        if (scope < 0)
            return;
        for (int k = 0; k < kSlots; ++k) {
            const std::string src = obc::datakit::trim(p.str(P_KeyDataSrc1 + uint32_t(k) * kSlotStride));
            if (!src.empty())
                ctx.shmSubscribe(uint32_t(scope), src);
        }
    }
    // Every slot (or only those reading `key`).
    void run(obc::Context &ctx, const std::string &key)
    {
        if (m_running)
            return;
        const obc::Params p = ctx.params();
        const int scope = obc::vdt::shmScope(p.i(P_SharedMem));
        if (scope < 0 || p.i(P_TransferMode) != 0)
            return;
        m_running = true;
        std::vector<std::string> seen;
        for (int k = 0; k < kSlots; ++k) {
            const uint32_t b = P_KeyDataSrc1 + uint32_t(k) * kSlotStride;
            const std::string src = obc::datakit::trim(p.str(b)), dst = obc::datakit::trim(p.str(b + 1));
            if (src.empty() || std::find(seen.begin(), seen.end(), src) != seen.end())
                continue; // the same source key in a later slot delivers nothing [V]
            seen.push_back(src);
            if (dst.empty() || (!key.empty() && key != src))
                continue;
            std::string_view in;
            if (!ctx.shmGet(uint32_t(scope), src, &in))
                continue;
            const double scale = p.f(b + 2), offset = p.f(b + 3), start = p.f(b + 5), stop = p.f(b + 6);
            const bool autoscale = p.b(b + 4);
            std::vector<double> v;
            for (const std::string &item : obc::vdt::items(in, p.str(P_DataDelimSrc)))
                v.push_back(obc::vdt::itemValue(item));
            double lo = 0, hi = 0;
            if (!v.empty()) {
                lo = *std::min_element(v.begin(), v.end());
                hi = *std::max_element(v.begin(), v.end());
            }
            std::string out;
            for (size_t i = 0; i < v.size(); ++i) {
                double x = v[i] * scale + offset;
                if (autoscale)
                    x = hi > lo ? start + (v[i] - lo) / (hi - lo) * (stop - start) : std::numeric_limits<double>::quiet_NaN();
                if (i)
                    out += std::string(p.str(P_DataDelimDest));
                out += obc::vdt::printfF(x);
            }
            ctx.shmSet(uint32_t(scope), dst, out);
        }
        m_running = false;
    }
    bool m_loaded = false;
    bool m_running = false;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datafit", OBC_VERSION(1, 0, 0), "DataFit (maps shared-memory number lists)", DataFit)
