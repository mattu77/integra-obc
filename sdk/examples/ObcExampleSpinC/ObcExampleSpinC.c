/* OBC Plugin SDK example (SKA§12.2, SKB§7): the Spin plugin in plain C99
   against obc/plugin.h only. */
#include <obc/plugin.h>

#include <stddef.h>

static const OBCCoreApi *g_core;
static const OBCParamApi *g_params;
static const OBCSceneApi *g_scene;
static const OBCAnimApi *g_anim;

static OBCResult execute(OBCCtx *ctx, void *self)
{
    const OBCParamBlock *p = g_params->block(ctx);
    const OBCNode node = g_core->self_node(ctx);
    OBCTransform t = {0};
    (void)self;
    t.struct_size = sizeof t;
    g_scene->get_transform(ctx, node, OBC_TF_ROTATION, &t);
    t.rotation.z = p->values[1].f + p->values[0].f * g_anim->stage_time(ctx);
    g_scene->set_transform(ctx, node, OBC_TF_ROTATION, &t);
    return OBC_OK;
}

static OBCParamDesc g_desc[2];
static OBCCallbacks g_callbacks;
static OBCClassDesc g_class;

OBC_PLUGIN_EXPORT uint32_t obc_plugin_abi(void)
{
    return OBC_ABI_VERSION(OBC_PLUGIN_ABI_MAJOR, OBC_PLUGIN_ABI_MINOR);
}

OBC_PLUGIN_EXPORT OBCResult obc_plugin_init(const OBCHost *host, const OBCRegistrar *reg)
{
    OBCModuleInfo info = {0};
    g_core = (const OBCCoreApi *)host->query(OBC_IFACE_CORE, 1);
    g_params = (const OBCParamApi *)host->query(OBC_IFACE_PARM, 1);
    g_scene = (const OBCSceneApi *)host->query(OBC_IFACE_SCEN, 1);
    g_anim = (const OBCAnimApi *)host->query(OBC_IFACE_ANIM, 1);
    if (!g_core || !g_params || !g_scene || !g_anim) {
        reg->fail(reg, OBC_STR("a required host interface is missing"));
        return OBC_ERR_NOT_AVAILABLE;
    }
    info.struct_size = sizeof info;
    info.id = OBC_STR("org.integra.obc.example.spinc");
    info.version = OBC_VERSION(1, 0, 0);
    info.description = OBC_STR("Example function plugin in C");
    reg->module(reg, &info);

    g_desc[0].struct_size = sizeof g_desc[0];
    g_desc[0].type = OBC_PARAM_FLOAT;
    g_desc[0].name = OBC_STR("speed");
    g_desc[0].label = OBC_STR("Speed (deg/s)");
    g_desc[0].def = 90;
    g_desc[0].min = -3600;
    g_desc[0].max = 3600;
    g_desc[1] = g_desc[0];
    g_desc[1].name = OBC_STR("offset");
    g_desc[1].label = OBC_STR("Offset");
    g_desc[1].def = 0;
    g_desc[1].min = -360;
    g_desc[1].max = 360;

    g_callbacks.struct_size = sizeof g_callbacks;
    g_callbacks.execute = execute;

    g_class.struct_size = sizeof g_class;
    g_class.kind = OBC_KIND_CONTAINER_FUNCTION;
    g_class.name = OBC_STR("ObcExampleSpinC");
    g_class.display_name = OBC_STR("Example Spin (C)");
    g_class.folder = OBC_STR("Examples");
    g_class.class_version = OBC_VERSION(1, 0, 0);
    g_class.params = g_desc;
    g_class.param_count = 2;
    g_class.icon = OBC_STR("icons/ObcExampleSpinC.svg");
    g_class.callbacks = &g_callbacks;
    return reg->add_class(reg, &g_class, NULL);
}

OBC_PLUGIN_EXPORT void obc_plugin_exit(void) {}
