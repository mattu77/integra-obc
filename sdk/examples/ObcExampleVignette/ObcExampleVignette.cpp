// OBC Plugin SDK example (SKA§10.3, SKB§7): a scene plugin with a post-scene
// render pass. It loads its own pack (shaders/vignette.frag.qsb), makes one
// pipeline in gpu_init and draws a full-screen triangle over the scene colour
// in gpu_render(OBC_HOOK_POST_SCENE).
#include <obc/plugin.hpp>

namespace {

const OBCGpuApi *gpu()
{
    return static_cast<const OBCGpuApi *>(obc::Host::get().host()->query(OBC_IFACE_GPU, 1));
}

struct Vignette {
    OBCGpuPipeline pipeline{0};
    OBCGpuBuffer uniforms{0};
    OBCGpuSampler sampler{0};
};

OBCResult gpuInit(OBCGpuCtx *g, void *self)
{
    const OBCGpuApi *api = gpu();
    if (!api)
        return OBC_ERR_NOT_AVAILABLE;
    auto *v = static_cast<Vignette *>(self);
    const OBCShaderPack pack = api->load_pack(g, OBC_STR("shaders/vignette.frag.qsb"));
    v->uniforms = api->create_buffer(g, OBC_BUFFER_UNIFORM, OBC_USAGE_DYNAMIC, 16);
    v->sampler = api->create_sampler(g, OBC_SAMPLER_LINEAR_CLAMP);
    OBCBinding layout[2] = {};
    layout[0].struct_size = sizeof(OBCBinding);
    layout[0].binding = 0;
    layout[0].stages = 2;
    layout[0].type = 1;
    layout[0].buffer = v->uniforms;
    layout[0].size = 16;
    layout[1].struct_size = sizeof(OBCBinding);
    layout[1].binding = 1;
    layout[1].stages = 2;
    layout[1].type = 2;
    layout[1].sampler = v->sampler;
    OBCPipelineDesc d{};
    d.struct_size = sizeof d;
    d.topology = 1;
    d.pack = pack;
    d.fragment_entry = OBC_STR("main");
    d.blend = 0;
    d.layout = layout;
    d.layout_count = 2;
    v->pipeline = api->create_pipeline(g, &d);
    return v->pipeline.h ? OBC_OK : OBC_ERR_GPU_VARIANT;
}

OBCResult gpuRender(OBCGpuCtx *g, void *self, uint32_t hook)
{
    const OBCGpuApi *api = gpu();
    auto *v = static_cast<Vignette *>(self);
    if (hook != OBC_HOOK_POST_SCENE || !api || !v->pipeline.h)
        return OBC_OK;
    OBCBinding b[2] = {};
    b[0].struct_size = sizeof(OBCBinding);
    b[0].binding = 0;
    b[0].type = 1;
    b[0].buffer = v->uniforms;
    b[0].size = 16;
    b[1].struct_size = sizeof(OBCBinding);
    b[1].binding = 1;
    b[1].type = 2;
    b[1].texture = api->input(g, OBC_INPUT_SCENE_COLOR);
    b[1].sampler = v->sampler;
    api->begin_pass(g, OBCGpuTarget{0}, nullptr);
    api->set_pipeline(g, v->pipeline);
    api->set_bindings(g, b, 2);
    api->draw_fullscreen(g);
    api->end_pass(g);
    return OBC_OK;
}

void gpuRelease(OBCGpuCtx *g, void *self)
{
    const OBCGpuApi *api = gpu();
    auto *v = static_cast<Vignette *>(self);
    if (!api)
        return;
    for (uint64_t h : {v->pipeline.h, v->uniforms.h, v->sampler.h})
        if (h)
            api->destroy(g, h);
}

void *create(OBCCtx *) { return new Vignette; }
void destroy(void *self) { delete static_cast<Vignette *>(self); }

const OBCCallbacks &callbacks()
{
    static const OBCCallbacks cb = [] {
        OBCCallbacks c{};
        c.struct_size = sizeof c;
        c.create = create;
        c.destroy = destroy;
        c.gpu_init = gpuInit;
        c.gpu_release = gpuRelease;
        c.gpu_render = gpuRender;
        c.gpu_hooks = OBC_HOOK_POST_SCENE;
        return c;
    }();
    return cb;
}

} // namespace

extern "C" OBC_PLUGIN_EXPORT uint32_t obc_plugin_abi(void)
{
    return OBC_ABI_VERSION(OBC_PLUGIN_ABI_MAJOR, OBC_PLUGIN_ABI_MINOR);
}

extern "C" OBC_PLUGIN_EXPORT OBCResult obc_plugin_init(const OBCHost *host, const OBCRegistrar *reg)
{
    obc::Host::get().init(host);
    OBCModuleInfo info{};
    info.struct_size = sizeof info;
    info.id = OBC_STR("org.integra.obc.example.vignette");
    info.version = OBC_VERSION(1, 0, 0);
    info.description = OBC_STR("Example scene plugin");
    reg->module(reg, &info);
    static const obc::ParamList params{obc::floatParam("strength", "Strength", 50, 0, 100)};
    static OBCClassDesc d{};
    d.struct_size = sizeof d;
    d.kind = OBC_KIND_SCENE_FUNCTION;
    d.name = OBC_STR("ObcExampleVignette");
    d.display_name = OBC_STR("Example Vignette");
    d.folder = OBC_STR("Examples");
    d.class_version = OBC_VERSION(1, 0, 0);
    d.params = params.data();
    d.param_count = params.size();
    d.icon = OBC_STR("icons/ObcExampleVignette.svg");
    d.callbacks = &callbacks();
    reg->add_class(reg, &d, nullptr); // refused by a host without the post-scene hook
    return OBC_OK;
}

extern "C" OBC_PLUGIN_EXPORT void obc_plugin_exit(void) {}
