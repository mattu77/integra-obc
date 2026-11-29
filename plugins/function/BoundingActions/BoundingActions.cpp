// The BoundingActions function plugin (specs/plugins/bounding-actions.md,
// PBA§2, §3), moved from the renderer (SKM§3.4): sends property commands with
// its container's box size when the box changes.
#include "BoundingActionsParams.h"

#include <string>
#include <LayoutKit.h>
#include <obc/math.hpp>

#include <algorithm>
#include <cmath>

using namespace obc::layout;
using namespace obc::plugins::BoundingActions;

namespace {

class BoundingActions
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/BoundingActions.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::BoundingActions::params(); }

    void onLoad(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (self.h)
            m_last = ctx.box(self);
    }

    OBCResult execute(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h)
            return OBC_OK;
        const obc::Params p = ctx.params();
        // Object-space box with the visible children; the own scaling does not enter [V].
        const OBCBox b = ctx.box(self);
        const bool same = b.valid == m_last.valid && std::equal(b.min, b.min + 3, m_last.min) && std::equal(b.max, b.max + 3, m_last.max);
        if (same)
            return OBC_OK; // the commands run only when the box changes [V]
        m_last = b;
        const double dx = sizeOf(b, 0) * p.f(P_scale_x) + p.f(P_offset_x);
        const double dy = sizeOf(b, 1) * p.f(P_scale_y) + p.f(P_offset_y);
        const double dz = sizeOf(b, 2) * p.f(P_scale_z) + p.f(P_offset_z);
        // Formatting of non-integer values is not known (PL-Q7): shortest form.
        // Member buffers: no allocation once they are large enough.
        auto num = [](std::string &out, double v) {
            out.clear();
            appendNumber(out, v, 10);
            return std::string_view(out);
        };
        m_text.assign(p.str(P_commands));
        std::replace(m_text.begin(), m_text.end(), '\n', ';');
        for (size_t start = 0; start <= m_text.size();) {
            const size_t end = std::min(m_text.find(';', start), m_text.size());
            m_cmd.assign(trimmed(std::string_view(m_text).substr(start, end - start)));
            start = end + 1;
            if (m_cmd.empty())
                continue;
            // %xbool etc.: 1 when the extent is positive [I, the guide's meaning not on file].
            replaceAll(m_cmd, "%xbool", dx > 0 ? "1" : "0");
            replaceAll(m_cmd, "%ybool", dy > 0 ? "1" : "0");
            replaceAll(m_cmd, "%zbool", dz > 0 ? "1" : "0");
            replaceAll(m_cmd, "%dx", num(m_number, dx));
            replaceAll(m_cmd, "%dy", num(m_number, dy));
            replaceAll(m_cmd, "%dz", num(m_number, dz));
            if (!startsWithNoCase(m_cmd, "THIS_SCENE*TREE*$")) {
                m_message.assign("BoundingActions command not supported: ");
                m_message += m_cmd;
                ctx.approximate(m_message);
                continue;
            }
            ctx.postCommand(m_cmd);
        }
        return OBC_OK;
    }

private:
    OBCBox m_last{};
    std::string m_text, m_cmd, m_number, m_message;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.boundingactions", OBC_VERSION(1, 0, 0), "Bounding Action function (commands with the box size)", BoundingActions)
