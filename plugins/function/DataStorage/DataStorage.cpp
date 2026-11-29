// DataStorage (specs/plugins/b4n.md PB4N§3): five key / data pairs written into the shared-memory
// map of `SharedMem` (Scene, Global, Distributed; Inactive: nothing sent) [V]: a `Data<k>` SET writes
// that slot's string verbatim under `KeyData<k>` and the consumers (DataFit, DataLabel) update at
// once; ResendData writes every slot; OBC also writes them at load when the map holds another value
// (the scene start [D]). The map is not stored in the scene (PB4N§3 [V]). Slot 5 is written too (the
// measured slot-5 gap is modelled at DataFit's side, PB4N-Q2 [I]). Shared memory needs DATA v4 (ABI
// 1.15).
#include "DataStorageParams.h"

#include <VdtKit.h>

#include <string>

using namespace obc::plugins::DataStorage;

namespace {

class DataStorage
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataStorage.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataStorage::params(); }

    void onLoad(obc::Context &ctx)
    {
        m_loaded = true;
        for (int k = 0; k < 5; ++k)
            send(ctx, k, true);
    }
    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (!m_loaded || index < P_KeyData1 || index > P_Data5)
            return;
        if ((index - P_KeyData1) % 2 == 1) // a Data<k> SET
            send(ctx, int(index - P_KeyData1) / 2, false);
    }
    void onButton(obc::Context &ctx, uint32_t index)
    {
        if (index == P_ResendData)
            for (int k = 0; k < 5; ++k)
                send(ctx, k, false);
    }

private:
    static void send(obc::Context &ctx, int slot, bool onlyChanged)
    {
        const obc::Params p = ctx.params();
        const int scope = obc::vdt::shmScope(p.i(P_SharedMem));
        const std::string key = obc::datakit::trim(p.str(P_KeyData1 + uint32_t(2 * slot)));
        if (scope < 0 || key.empty())
            return;
        const std::string_view data = p.str(P_Data1 + uint32_t(2 * slot));
        std::string_view current;
        if (onlyChanged && (data.empty() || (ctx.shmGet(uint32_t(scope), key, &current) && current == data)))
            return;
        ctx.shmSet(uint32_t(scope), key, data);
    }
    bool m_loaded = false;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datastorage", OBC_VERSION(1, 0, 0), "DataStorage (strings into the shared-memory map)", DataStorage)
