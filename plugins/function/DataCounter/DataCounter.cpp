// DataCounter (specs/plugins/b4i.md PB4I§3): every notification of FieldName (with
// ValChangeNotify only a changed value) advances n by `step`; past `to` or below `from` n restarts
// at `from`; n (`%d`) goes to `outfield` when outScope is Global (Local: invisible, PB4I§0) [V].
// n starts at 0 [V]. step 0 sets n to `from` [? PB4I§3: `0 0` measured with n = 3].
#include "DataCounterParams.h"

#include <DataKit.h>

#include <string>

using namespace obc::datakit;
using namespace obc::plugins::DataCounter;

namespace {

class DataCounter : public FieldReader<DataCounter>
{
public:
    static constexpr uint32_t kFieldName = P_FieldName;
    static constexpr bool kReapply = false; // a parameter change does not count

    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataCounter.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataCounter::params(); }

    void apply(obc::Context &ctx, std::string_view)
    {
        const obc::Params p = ctx.params();
        const long long from = p.i(P_from), to = p.i(P_to), step = p.i(P_step);
        m_n = step == 0 ? from : m_n + step;
        if (m_n > to || m_n < from)
            m_n = from;
        writeField(ctx, p.str(P_outfield), std::to_string(m_n), p.i(P_outScope) == 1);
    }

private:
    long long m_n = 0;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datacounter", OBC_VERSION(1, 0, 0), "DataCounter (counts the notifications of a data field)", DataCounter)
