// OBC Plugin SDK example (SKA§12.2): a container function plugin that rotates
// its container about Z by `speed` degrees per second of stage time.
#include <obc/plugin.hpp>

class ObcExampleSpin
{
public:
    enum P : uint32_t { Speed, Offset, Count };

    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = "ObcExampleSpin";
        s.displayName = "Example Spin";
        s.folder = "Examples";
        s.icon = "icons/ObcExampleSpin.svg";
        return s;
    }
    static const obc::ParamList &params()
    {
        static const obc::ParamList p{obc::floatParam("speed", "Speed (deg/s)", 90, -3600, 3600),
                                      obc::floatParam("offset", "Offset", 0, -360, 360)};
        return p;
    }

    OBCResult execute(obc::Context &ctx)
    {
        const obc::Params p = ctx.params();
        OBCTransform t = ctx.transform(ctx.self(), OBC_TF_ROTATION);
        t.rotation.z = p.f(Offset) + p.f(Speed) * ctx.stageTime();
        ctx.setTransform(ctx.self(), OBC_TF_ROTATION, t); // deferred, gated like any write
        return OBC_OK;
    }
};

OBC_PLUGIN_MODULE("org.integra.obc.example.spin", OBC_VERSION(1, 0, 0), "Example function plugin", ObcExampleSpin)
