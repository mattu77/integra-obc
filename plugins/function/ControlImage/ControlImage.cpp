// The ControlImage template field (specs/plugins/control.md PCT§3.4). V3 scenes: image =
// image_prefix + input written to the container's classic texture, only when it has one [V];
// accepted forms IMAGE*/folder/name, /folder/name, folder/name, IMAGE*<uuid>, <uuid>; after a
// path without a prefix `input` becomes the canonical IMAGE*/folder/name [V]. An image that is
// not found reports "ERROR: Control image problem: Image not found: <image>" (to the
// ControlObject's `error`, CMND.report_error) and applies def_image when set [V].
// input_texture_position / _scaling ("x y"; a single number is ignored) go to TEXTURE*POSITION /
// SCALING and read back as "%f %f" [V]. V4 scenes: the classic texture is not written and the
// input is consumed [V]; the image goes only to the targets of specs/plugins/ts.md PTS§6 through
// SCEN.set_image_property (ABI 1.9): set_textureslot → the slot texture_slotname of the local
// Texture Slot plugin or of texture_slotcontainer's; pbr_set_basecolor / pbr_set_emissive → the
// V4 material's COLOR / EMISSIVE. A missing slot or an unknown image changes nothing there.
#include "ControlImageParams.h"

#include <DataKit.h>

#include <string>

using namespace obc::datakit;
using namespace obc::plugins::ControlImage;

namespace {

// The reference the command language resolves ("IMAGE*/folder/name" or "<uuid>").
std::string reference(std::string image)
{
    if (image.rfind("IMAGE*", 0) == 0)
        image.erase(0, 6);
    if (!image.empty() && image[0] == '<')
        return image;
    return "IMAGE*" + (image.empty() || image[0] == '/' ? image : "/" + image);
}

class ControlImage
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/ControlImage.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::ControlImage::params(); }

    void onLoad(obc::Context &) { m_loaded = true; }
    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (!m_loaded || m_writing)
            return;
        const bool v4 = (ctx.renderEngine() & OBC_ENGINE_V4) != 0;
        if (index == P_input)
            input(ctx, v4);
        else if ((index == P_input_texture_position || index == P_input_texture_scaling) && !v4)
            duplet(ctx, index);
    }

private:
    void store(obc::Context &ctx, uint32_t index, const std::string &v)
    {
        m_writing = true;
        ctx.setParamText(index, v);
        m_writing = false;
    }

    void input(obc::Context &ctx, bool v4)
    {
        const obc::Params p = ctx.params();
        const std::string raw = trim(p.str(P_input));
        const std::string prefix(p.str(P_image_prefix));
        const OBCNode self = ctx.self();
        const std::string h = handleOf(ctx, self);
        if (v4) {
            const std::string image = raw.empty() ? std::string(p.str(P_def_image)) : reference(prefix + raw);
            if (!raw.empty() || !image.empty())
                targets(ctx, image);
            if (!raw.empty())
                store(ctx, P_input, ""); // consumed [V]
            return;
        }
        std::string reply;
        if (!executeCommand(ctx, h + "*TEXTURE*IMAGE GET", &reply)) {
            // A draw-only host: the classic write as a posted command (SK-Q21).
            const std::string image = raw.empty() ? std::string(p.str(P_def_image)) : reference(prefix + raw);
            if (!image.empty())
                setProperty(ctx, self, "TEXTURE*IMAGE", image);
            targets(ctx, image);
            return;
        }
        if (isError(reply))
            return; // no classic texture: nothing is created [V]
        const std::string image = reference(prefix + raw);
        if (!raw.empty() && executeCommand(ctx, h + "*IMAGE SET " + image, &reply) && !isError(reply)) {
            // Without a prefix `input` becomes the canonical IMAGE*/folder/name [V], also after a uuid.
            std::string shown;
            if (prefix.empty() && executeCommand(ctx, h + "*TEXTURE*IMAGE GET", &shown) && shown.rfind("IMAGE*", 0) == 0 && shown.size() > 6
                && shown[6] != '#') {
                const std::string canonical = shown[6] == '/' ? shown : "IMAGE*/" + shown.substr(6);
                if (canonical != raw)
                    store(ctx, P_input, canonical);
            }
            targets(ctx, image);
            return;
        }
        ctx.reportError(raw.empty() ? std::string("ERROR: Control image problem: Image not found:")
                                                      : "ERROR: Control image problem: Image not found: " + image);
        const std::string def = trim(p.str(P_def_image));
        if (!def.empty())
            executeCommand(ctx, h + "*IMAGE SET " + reference(def));
    }

    // TEXTURE*POSITION / SCALING from "x y" (PCT§3.4).
    void duplet(obc::Context &ctx, uint32_t index)
    {
        std::string_view s = ctx.params().str(index);
        double x = 0, y = 0;
        if (!nextNumber(s, &x) || !nextNumber(s, &y))
            return; // a single number is ignored [V]
        const std::string b = fixed(x, 6) + " " + fixed(y, 6);
        const std::string where = index == P_input_texture_position ? "*TEXTURE*POSITION SET " : "*TEXTURE*SCALING SET ";
        std::string reply;
        if (executeCommand(ctx, handleOf(ctx, ctx.self()) + where + b, &reply) && !isError(reply))
            store(ctx, index, b);
    }

    // The Texture Slot / V4 material targets (PTS§6).
    static void targets(obc::Context &ctx, const std::string &image)
    {
        if (image.empty())
            return;
        const obc::Params p = ctx.params();
        if (p.b(P_set_textureslot)) {
            // The local plugin, or the container of texture_slotcontainer (a stored
            // container reference; the handle form is stored as one, PTS§6).
            const std::string where = trim(p.str(P_texture_slotcontainer));
            const OBCNode target = where.empty() || where == "\"\"" ? ctx.self() : ctx.containerParam(P_texture_slotcontainer);
            const std::string name = trim(p.str(P_texture_slotname));
            if (target.h && !name.empty())
                ctx.setImageProperty(target, "TEXTURE_SLOT_PLUGIN*SLOTS*" + name + "*TEXTURE", image);
        }
        if (p.b(P_pbr_set_basecolor))
            ctx.setImageProperty(ctx.self(), "MATERIAL_DEFINITION*COLOR", image);
        if (p.b(P_pbr_set_emissive))
            ctx.setImageProperty(ctx.self(), "MATERIAL_DEFINITION*EMISSIVE", image);
    }

    bool m_loaded = false;
    bool m_writing = false;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.controlimage", OBC_VERSION(1, 0, 0), "ControlImage (a template field for the texture image)", ControlImage)
