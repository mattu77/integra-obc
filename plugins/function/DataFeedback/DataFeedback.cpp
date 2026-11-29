// DataFeedback (specs/plugins/b4k.md PB4K§7): a reader meant to send its field's value (or Message) to
// DstHost:DstPort over UDP / TCP with optional CR LF / delimiter [D]. Measured: no byte was ever sent
// (assignments, Message, EOL, delimiter, with and without a render) and only `Connect` (TCP) opened a
// connection [V]. OBC stores everything, registers the field and opens no socket: `Connect` is
// reported as approximate (PB4K-Q3; the spec allows the connect, it is not built [I]).
#include "DataFeedbackParams.h"

#include <DataKit.h>

using namespace obc::datakit;
using namespace obc::plugins::DataFeedback;

namespace {

class DataFeedback : public FieldReader<DataFeedback>
{
public:
    static constexpr uint32_t kFieldName = P_FieldName;
    static constexpr bool kReapply = false;

    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataFeedback.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataFeedback::params(); }

    void apply(obc::Context &, std::string_view) {} // nothing is sent [V]

    void onButton(obc::Context &ctx, uint32_t index)
    {
        if (index == P_Connect && ctx.params().i(P_type) == 1)
            ctx.approximate("DataFeedback: Connect opens no TCP connection in OBC (PB4K-Q3)");
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datafeedback", OBC_VERSION(1, 0, 0), "DataFeedback (a data field to a network destination)", DataFeedback)
