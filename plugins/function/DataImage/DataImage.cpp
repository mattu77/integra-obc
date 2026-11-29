// The DataImage reader (specs/plugins/datapool.md PDP§4) [D]: image = Prefix [+ '/'] + value +
// Suffix (an `IMAGE*` prefix added unless the name is already a reference); empty → defImage
// (+ hidden with HideOnEmp; HideOnDef hides on the default image). An array field (FieldName
// `IMAGES[n]`) addresses the target's children in order. The write is the command
// `TEXTURE*IMAGE SET <image>` (SK-Q21: SCEN has no texture writer; the command reaches the
// owner of the scene through CMND.post_command). PBR slots (pbr_set_*) are warned.
#include "DataImageParams.h"

#include <DataKit.h>

using namespace obc::datakit;
using namespace obc::plugins::DataImage;

namespace {

class DataImage : public Reader<DataImage>
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataImage.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataImage::params(); }

    OBCResult onData(obc::Context &ctx, std::string_view field, std::string_view value, uint32_t flags)
    {
        if (ctx.params().b(R_ValChangeNotify) && !(flags & OBC_DATA_CHANGED))
            return OBC_OK;
        // "IMAGES[2]": the third child of the target.
        const size_t open = field.find('['), close = field.find(']');
        double index = -1;
        if (open != std::string_view::npos && close != std::string_view::npos && close > open
            && parseNumber(field.substr(open + 1, close - open - 1), &index)) {
            const OBCNode t = target(ctx);
            if (t.h && index >= 0 && uint32_t(index) < ctx.childCount(t))
                write(ctx, ctx.child(t, uint32_t(index)), value);
            return OBC_OK;
        }
        apply(ctx, value);
        return OBC_OK;
    }
    void apply(obc::Context &ctx, std::string_view value) { write(ctx, target(ctx), value); }

private:
    void write(obc::Context &ctx, OBCNode n, std::string_view value)
    {
        if (!n.h)
            return;
        const obc::Params p = ctx.params();
        const std::string v = trim(value);
        const std::string def(p.str(P_defImage));
        std::string image;
        bool hide = false;
        if (v.empty()) {
            image = def;
            hide = p.b(P_HideOnEmp);
        } else {
            image = std::string(p.str(P_Prefix)) + (p.b(P_isFolder) ? "/" : "") + v + std::string(p.str(P_Suffix));
            hide = p.b(P_HideOnDef) && image == def;
        }
        if (p.b(P_pbr_set_basecolor) || p.b(P_pbr_set_emissive))
            ctx.warn("DataImage: PBR material slots are not written (texture only)");
        if (!image.empty() && image.rfind("IMAGE*", 0) != 0 && image.rfind("BUILT_IN*", 0) != 0 && image[0] != '<')
            image = "IMAGE*" + image;
        if (!image.empty())
            setProperty(ctx, n, "TEXTURE*IMAGE", image);
        if (p.b(P_HideOnEmp) || p.b(P_HideOnDef))
            ctx.setActive(n, !hide);
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.dataimage", OBC_VERSION(1, 0, 0), "DataImage (a data field into the texture image)", DataImage)
