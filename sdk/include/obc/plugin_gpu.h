/* OBC Plugin SDK: the GPU interface of ABI 1.0 (specs/plugins/sdk/api.md SKA§10).
 *
 * Plugins never see QRhi, OpenGL, Vulkan, Metal or Direct3D objects: stage shaders are
 * composed by the host into its pipelines (SKA§10.2); render passes and compute use host
 * handles and multi-backend .qsb packs (SKA§10.3, §10.4). In a v1 host only the
 * container stage hook is available; the other hooks report "not available".
 */
#ifndef OBC_PLUGIN_GPU_H
#define OBC_PLUGIN_GPU_H

#include "plugin.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct OBCGpuCtx OBCGpuCtx;
typedef struct OBCGpuBuffer { uint64_t h; } OBCGpuBuffer;
typedef struct OBCGpuTexture { uint64_t h; } OBCGpuTexture;
typedef struct OBCGpuSampler { uint64_t h; } OBCGpuSampler;
typedef struct OBCGpuPipeline { uint64_t h; } OBCGpuPipeline;
typedef struct OBCGpuTarget { uint64_t h; } OBCGpuTarget;
typedef struct OBCShaderPack { uint64_t h; } OBCShaderPack;

enum OBCGpuFeature {
    OBC_GPU_COMPUTE = 1u << 0,
    OBC_GPU_STORAGE_BUFFERS = 1u << 1,
    OBC_GPU_FLOAT_TARGETS = 1u << 2,
    OBC_GPU_MSAA = 1u << 3,
    OBC_GPU_NPOT_MIPMAPS = 1u << 4
};

enum OBCGpuHook {
    OBC_HOOK_CONTAINER_STAGE = 1u << 0,     /* stage shaders (10.2) */
    OBC_HOOK_PRE_SCENE = 1u << 1,           /* before the scene is drawn */
    OBC_HOOK_POST_SCENE = 1u << 2,          /* on the scene colour */
    OBC_HOOK_CONTAINER_OFFSCREEN = 1u << 3, /* owner subtree drawn to a texture */
    OBC_HOOK_COMPUTE = 1u << 4              /* before drawing, compute work */
};

enum OBCSamplerMode {
    OBC_SAMPLER_LINEAR_CLAMP = 0,
    OBC_SAMPLER_LINEAR_REPEAT = 1,
    OBC_SAMPLER_NEAREST_CLAMP = 2,
    OBC_SAMPLER_NEAREST_REPEAT = 3
};

typedef struct OBCGpuInfo {
    uint32_t struct_size;
    uint32_t backend;  /* informative: 1 Vulkan, 2 OpenGL, 3 OpenGL ES, 4 Metal, 5 D3D11, 6 D3D12 */
    uint32_t features; /* OBCGpuFeature */
    int32_t frame_width, frame_height;
    float clip_correction[16];
    obc_bool y_up_framebuffer, y_up_ndc;
    uint8_t _pad[2];
    uint32_t max_texture_size;
} OBCGpuInfo;

/* --- 10.2 stage shaders ----------------------------------------------------------------- */
/* 2: ABI 1.6 (SKA§18), ObcStageIn fields appended. 3: ABI 1.18 (SKA§30), the texel hook: a stage source that
   defines OBC_STAGE_TEXEL implements obc_stage_texel(ObcStageTexel), which filters the container's texture
   sample inside the texturing step (GSTG version 2). 4: ABI 1.19 (SKA§31), the classic texture units of the
   drawing (obc_stage_unit_present, obc_stage_unit_texture) and the material alpha (obc_stage_material_alpha,
   obc_stage_material_alpha_pending), GSTG version 3. 5: ABI 1.22 (SKA§34.3), ObcStageIn.particle (random,
   normalised age, age, birth index) and ObcStageIn.time of a particle set's sprite (zero for other drawings;
   object_uv is then the sprite's own 0 … 1). Stages of older versions compile unchanged. */
#define OBC_STAGE_TEMPLATE_VERSION 5

typedef struct OBCStageParams {
    uint32_t struct_size;
    uint32_t texture_count;     /* 0 … 4 */
    float uniforms[64];         /* ObcStageBlock.v (std140 vec4 rows) */
    OBCImage images[4];         /* textures by image asset … */
    OBCGpuTexture textures[4];  /* … or by GPU texture (one of the two per slot) */
    uint32_t samplers[4];       /* OBCSamplerMode */
    uint32_t scope;             /* 0: owner and its subtree, 1: owner only */
    uint32_t _pad0;
} OBCStageParams;

typedef struct OBCGpuStageApi {
    uint32_t struct_size, version;
    /* init time: attach the stage source (bundle-relative GLSL 440) to a class. Version 2 (ABI 1.18): the
       host's template is version 3 (the texel hook, SKA§30); version 3 (ABI 1.19): template 4 (the texture
       units, SKA§31); the table itself is unchanged. */
    OBCResult (*register_stage)(OBCClass cls, OBCStr glsl_path);
} OBCGpuStageApi;

/* --- 10.3 resources and passes -------------------------------------------------------- */
enum OBCBufferType { OBC_BUFFER_UNIFORM = 1, OBC_BUFFER_STORAGE = 2, OBC_BUFFER_VERTEX = 3, OBC_BUFFER_INDEX = 4 };
enum OBCBufferUsage { OBC_USAGE_STATIC = 1, OBC_USAGE_DYNAMIC = 2 };
enum OBCTextureFormat {
    OBC_TEX_RGBA8 = 1,
    OBC_TEX_RGBA16F = 2,
    OBC_TEX_RGBA32F = 3,
    OBC_TEX_R8 = 4,
    OBC_TEX_R32F = 5,
    OBC_TEX_D24S8 = 6
};
enum OBCTextureFlags { OBC_TEXF_RENDER_TARGET = 1u << 0, OBC_TEXF_STORAGE = 1u << 1, OBC_TEXF_MIPMAPS = 1u << 2 };
enum OBCInput { OBC_INPUT_SCENE_COLOR = 1, OBC_INPUT_SCENE_DEPTH = 2, OBC_INPUT_CONTAINER_COLOR = 3 };

typedef struct OBCTextureDesc {
    uint32_t struct_size, format, flags, sample_count;
    int32_t width, height;
} OBCTextureDesc;

typedef struct OBCBinding {
    uint32_t struct_size;
    uint32_t binding; /* GLSL binding number */
    uint32_t stages;  /* 1 vertex, 2 fragment, 4 compute */
    uint32_t type;    /* 1 uniform buffer, 2 sampled texture, 3 storage buffer, 4 storage image */
    OBCGpuBuffer buffer;
    uint32_t offset, size;
    OBCGpuTexture texture;
    OBCGpuSampler sampler;
} OBCBinding;

typedef struct OBCPipelineDesc {
    uint32_t struct_size;
    uint32_t topology; /* 1 triangles, 2 strip, 3 lines */
    OBCShaderPack pack;
    OBCStr vertex_entry, fragment_entry;
    const uint32_t *vertex_attributes; /* per attribute: (location, format, offset) */
    uint32_t attribute_count;
    uint32_t vertex_stride;
    uint32_t blend; /* 0 none, 1 premultiplied over, 2 straight over, 3 additive */
    obc_bool depth_test, depth_write, cull_back;
    uint8_t _pad;
    uint32_t target_format; /* OBCTextureFormat; 0 = hook output */
    uint32_t _pad1;
    const OBCBinding *layout;
    uint32_t layout_count;
    uint32_t _pad2;
} OBCPipelineDesc;

typedef struct OBCGpuApi {
    uint32_t struct_size, version;
    const OBCGpuInfo *(*info)(OBCGpuCtx *g);
    uint32_t (*hooks_available)(OBCGpuCtx *g);
    OBCShaderPack (*load_pack)(OBCGpuCtx *g, OBCStr bundle_path);
    OBCGpuBuffer (*create_buffer)(OBCGpuCtx *g, uint32_t type, uint32_t usage, uint32_t size);
    void (*update_buffer)(OBCGpuCtx *g, OBCGpuBuffer b, uint32_t offset, const void *data, uint32_t size);
    OBCGpuTexture (*create_texture)(OBCGpuCtx *g, const OBCTextureDesc *d);
    void (*upload_texture)(OBCGpuCtx *g, OBCGpuTexture t, uint32_t level, const void *pixels, uint32_t stride);
    void (*generate_mipmaps)(OBCGpuCtx *g, OBCGpuTexture t);
    OBCGpuTexture (*image_texture)(OBCGpuCtx *g, OBCImage img);
    OBCGpuSampler (*create_sampler)(OBCGpuCtx *g, uint32_t mode);
    OBCGpuTarget (*create_target)(OBCGpuCtx *g, const OBCGpuTexture *colors, uint32_t count, OBCGpuTexture depth);
    OBCGpuPipeline (*create_pipeline)(OBCGpuCtx *g, const OBCPipelineDesc *d);
    OBCGpuPipeline (*create_compute)(OBCGpuCtx *g, OBCShaderPack pack, OBCStr entry, const OBCBinding *layout, uint32_t count);
    void (*destroy)(OBCGpuCtx *g, uint64_t handle);
    OBCGpuTexture (*input)(OBCGpuCtx *g, uint32_t which);
    void (*begin_pass)(OBCGpuCtx *g, OBCGpuTarget target, const OBCColor *clear);
    void (*set_pipeline)(OBCGpuCtx *g, OBCGpuPipeline p);
    void (*set_bindings)(OBCGpuCtx *g, const OBCBinding *b, uint32_t count);
    void (*set_viewport)(OBCGpuCtx *g, float x, float y, float w, float h);
    void (*draw)(OBCGpuCtx *g, OBCGpuBuffer vertices, uint32_t vertex_count, uint32_t instance_count);
    void (*draw_indexed)(OBCGpuCtx *g, OBCGpuBuffer vertices, OBCGpuBuffer indices, uint32_t index_count, uint32_t instance_count);
    void (*draw_fullscreen)(OBCGpuCtx *g);
    void (*end_pass)(OBCGpuCtx *g);
    void (*dispatch)(OBCGpuCtx *g, OBCGpuPipeline compute, uint32_t x, uint32_t y, uint32_t z);
    OBCResult (*read_back)(OBCGpuCtx *g, OBCGpuTexture t, void (*done)(void *user, const void *pixels, uint32_t stride), void *user);
} OBCGpuApi;

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* OBC_PLUGIN_GPU_H */
