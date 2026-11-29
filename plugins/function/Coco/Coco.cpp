// Coco (specs/plugins/b4e.md PB4E§3): `execute` makes `number` deep copies of the container
// (without the Coco plugin), named `name` + (index + i) with `#` runs as Corena; `same` inserts them
// directly after the source, `down` as its first children (copies of the source as it was before
// this execute); `clear` gives them the identity transformation [V].
#include "CocoParams.h"

#include <ContainerToolsKit.h>

using namespace obc::plugins::Coco;
namespace ct = obc::ctools;

namespace {

class Coco
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Coco.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Coco::params(); }

    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (index == P_name) {
            const std::string_view v = ctx.params().str(P_name);
            const std::string cut = ct::cutCodePoints(v, 120);
            if (cut.size() != v.size())
                ctx.setParamText(P_name, cut);
        }
    }

    void onButton(obc::Context &ctx, uint32_t index)
    {
        const OBCNode self = ctx.self();
        if (index != P_execute || !self.h)
            return;
        if (!ctx.hasTreeEdits()) {
            ctx.approximate("Coco: the host has no tree edits (SCEN v3)");
            return;
        }
        const obc::Params p = ctx.params();
        const long number = p.i(P_number), first = p.i(P_index);
        const bool down = p.i(P_level) == 1, clear = p.b(P_clear);
        const std::string name(p.str(P_name));
        const OBCNode parent = ctx.parent(self);
        OBCNode model{0}; // the first copy: the source as it was before this execute
        for (long i = 0; i < number; ++i) {
            OBCNode copy{0};
            if (down)
                copy = ctx.copyNode(model.h ? model : self, self, uint32_t(i));
            else // a null parent: among the roots (ABI 1.5)
                copy = ctx.copyNode(model.h ? model : self, parent, ctx.index(self) + 1 + uint32_t(i));
            if (!copy.h)
                break;
            // The copies do not carry the Coco plugin (PB4E§3) [V].
            const OBCInstance own = ctx.functionInstance(copy, Name);
            if (own.h && ctx.removeFunction(own) != OBC_OK)
                ctx.approximate("Coco: the copies keep a Coco plugin (the host cannot remove it, SCEN v4)");
            if (!model.h) {
                model = copy;
                if (clear) {
                    OBCTransform t{};
                    t.struct_size = sizeof t;
                    t.scaling = OBCVec3{1, 1, 1};
                    ctx.setTransform(copy, OBC_TF_POSITION | OBC_TF_ROTATION | OBC_TF_SCALING, t);
                }
            }
            ctx.setName(copy, ct::indexedName(name, first + i, true));
        }
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.coco", OBC_VERSION(1, 0, 0), "Coco (copies the container)", Coco)
