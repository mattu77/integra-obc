/* OBC Plugin SDK: the C ABI, version 1.22 (specs/plugins/sdk/api.md, cited SKA§n; 1.1 appends the DATA
 * table, OBCCallbacks.on_data / adjust_texture and OBC_CLASS_ADJUST_CHILDREN, SKA§13; 1.2 appends the
 * per-character text interface, TEXT version 2, SKA§14 / SK-Q22; 1.3 appends the draw-time colour hook
 * adjust_color and the SCEN version 3 tree edits (copy_node, remove_node, set_name, add_function),
 * SKA§15 / SK-Q14; 1.4 appends the wall-clock time service (ANIM version 2, OBCLocalTime) and the
 * character record's shadow / mark channels (OBCCharFx.shadow, OBC_CHARFX_SHADOW, OBCCharUse bits),
 * SKA§16 / PB4D; 1.5 appends the SCEN version 4 container-tool services (bounding-box override, camera
 * read, classic material write, time offset, Position path animation; set_transform writes
 * OBC_TF_ROTATION_ORDER), SKA§17 / PB4E; 1.6 appends the stored shader-uniform kinds 20, 23, 25, 26
 * and stage template version 2 (ObcStageIn fields, container texture / light / material access), SKA§18 /
 * PB4G; 1.7 appends the stored parameter kinds 7 FILE and 31 DROPDOWN, the parameter flag
 * OBC_PF_INT32_STRICT and the SCEN version 5 texture services (a plugin-owned texture image and the
 * container texture's drawn state, the scene background), SKA§19 / PB4H; 1.8 appends the class flag
 * OBC_CLASS_OWN_INFO, the parameter flag OBC_PF_INT32_WRAP and DATA version 2 (field writes inside execute, applied after the pass), SKA§20 /
 * PB4I; 1.9 appends SCEN version 6 (set_image_property: Texture Slot / V4 material images), SKA§21 / PTS;
 * 1.10 appends SCEN version 7 (location: a container's command-language location) and CMND version 2
 * (report_error), SKA§22 / PCT; 1.11 appends SCEN version 8 (instance_location: a function instance's
 * command-language location), SKA§23 / PC2; 1.12 appends DATA version 3 (register_field / unregister_field:
 * writer and structure registrations of the engine-wide field table) and OBC_DATA_STRUCTURE, SKA§24 /
 * PC4C; 1.13 appends PARM version 2 (param_type: a class's parameter kinds), SKA§25 / PB4K; 1.14 appends
 * SCEN version 9 (create_node, set_classic_text: containers a plugin makes) and the stored FONT kind 14,
 * SKA§26 / PB4M; 1.16 appends SCEN version 10 (set_skin, SKA§28); 1.17 appends SCEN version 11 (frame_aspect,
 * frame_position) and PARM version 3 (set_saved_number), SKA§29 / PSH§2; 1.18 appends stage template 3
 * (the texel hook obc_stage_texel, GSTG version 2; no struct changed), SKA§30 / PSH§1, PB4G§2.1; 1.19 appends
 * stage template 4 (the classic texture units obc_stage_unit_present / obc_stage_unit_texture and the
 * material alpha, GSTG version 3; no struct changed), SKA§31 / MTX§6; 1.20 appends the class flag
 * OBC_CLASS_STAGE_ALPHA (a shader stage that lowers the drawing's alpha), SKA§32 / PSH§0.1; 1.21 appends the
 * scene event OBC_EVENT_ADDED and the push-button keys (a key on a PUSHBUTTON parameter's animation channel
 * calls on_button when a director run passes it; no struct changed), SKA§33 / TL§6.1; 1.22 appends the
 * particle draw service PRTC (OBCParticleApi, OBCParticle, OBCParticleSettings), the per-frame simulation
 * callback OBCCallbacks.simulate (OBCSimStep), SCEN version 12 (function_instances) and the RENDERER_SHADER kind,
 * SKA§34; 1.23 appends SCEN version 13 (geometry_outline: another container's mesh boundary), SKA§35;
 * 1.15 appends DATA version 4 (the shared-memory maps: shm_subscribe, shm_unsubscribe_all,
 * shm_set, shm_get) and OBC_DATA_SHARED_MEMORY, SKA§27 / PB4N; modules built for 1.0 … 1.22 keep loading).
 *
 * Plain C99, includes only <stdint.h> and <stddef.h>. A plugin module exports exactly
 * the three entry points of SKA§1 and talks to the host only through the interface
 * tables it queries at init (SKA§2). 64-bit targets only. Booleans are obc_bool
 * (uint8_t), enum values travel as uint32_t, every growable struct starts with
 * struct_size, every interface table with struct_size and version; a minor version
 * only appends (SK§7.1). The GPU interface is in obc/plugin_gpu.h.
 */
#ifndef OBC_PLUGIN_H
#define OBC_PLUGIN_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define OBC_PLUGIN_ABI_MAJOR 1
#define OBC_PLUGIN_ABI_MINOR 23
#define OBC_ABI_VERSION(maj, min) (((uint32_t)(maj) << 16) | (uint32_t)(min))
#define OBC_MAKE_VERSION(maj, min, patch) (((uint32_t)(maj) << 16) | ((uint32_t)(min) << 8) | (uint32_t)(patch))
#ifndef OBC_VERSION /* the OBC sources define their own release string under this name */
#define OBC_VERSION(maj, min, patch) OBC_MAKE_VERSION(maj, min, patch)
#endif

#if defined(_WIN32)
#define OBC_PLUGIN_EXPORT __declspec(dllexport)
#else
#define OBC_PLUGIN_EXPORT __attribute__((visibility("default")))
#endif

typedef uint8_t obc_bool;
typedef int32_t OBCResult;

/* --- SKA§0 base types ------------------------------------------------------------------------ */
typedef struct OBCStr { const char *ptr; size_t len; } OBCStr;               /* UTF-8, borrowed */
typedef struct OBCVec3 { double x, y, z; } OBCVec3;
typedef struct OBCMat4 { double m[16]; } OBCMat4;                            /* column-major m[col*4 + row] */
typedef struct OBCColor { float r, g, b, a; } OBCColor;                      /* 0 … 1 */
typedef struct OBCBox { double min[3], max[3]; obc_bool valid; uint8_t _pad[7]; } OBCBox;

typedef struct OBCNode { uint64_t h; } OBCNode;          /* a container */
typedef struct OBCInstance { uint64_t h; } OBCInstance;  /* a plugin instance (any kind) */
typedef struct OBCClass { uint64_t h; } OBCClass;        /* a registered class */
typedef struct OBCImage { uint64_t h; } OBCImage;        /* an image asset */
typedef struct OBCCtx OBCCtx;                            /* opaque callback context (SKA§4) */

#ifdef __cplusplus
#define OBC_STR(lit) (OBCStr{(lit), sizeof(lit) - 1})
#else
#define OBC_STR(lit) ((OBCStr){(lit), sizeof(lit) - 1})
#endif

/* --- SKA§11 results ------------------------------------------------------------------------- */
#define OBC_OK 0
#define OBC_ERR_GENERIC -1
#define OBC_ERR_INVALID_ARG -2
#define OBC_ERR_TYPE -3           /* parameter kind mismatch */
#define OBC_ERR_STALE_HANDLE -4
#define OBC_ERR_WRONG_DOMAIN -5   /* execute_command in the render domain, GPU call outside gpu_* */
#define OBC_ERR_WRONG_THREAD -6
#define OBC_ERR_NOT_AVAILABLE -7  /* interface, kind, hook or feature missing */
#define OBC_ERR_TRUNCATED -8
#define OBC_ERR_OUT_OF_MEMORY -9
#define OBC_ERR_EXCEPTION -10     /* set by the C++ layer's exception barrier */
#define OBC_ERR_GPU_VARIANT -11
#define OBC_ERR_GPU_FEATURE -12
#define OBC_ERR_PLUGIN_BASE -1000 /* plugin-defined codes are <= this */

/* --- SKA§2 the host object --------------------------------------------------------------- */
enum OBCPlatform { OBC_PLATFORM_LINUX = 1, OBC_PLATFORM_WINDOWS = 2, OBC_PLATFORM_MACOS = 3 };

typedef struct OBCHost {
    uint32_t struct_size;
    uint32_t abi;           /* the host's OBC_ABI_VERSION */
    OBCStr host_name;       /* "OBC Renderer" */
    uint32_t host_version;  /* (major << 16) | (minor << 8) | patch */
    uint32_t platform;      /* OBCPlatform */
    OBCStr module_dir;      /* this module's bundle directory, absolute, UTF-8 */
    /* The interface table `iface` with version >= min_version, or NULL. Valid until
       obc_plugin_exit. Free-threaded. */
    const void *(*query)(uint32_t iface, uint32_t min_version);
} OBCHost;

#define OBC_FOURCC(a, b, c, d) ((uint32_t)(a) | ((uint32_t)(b) << 8) | ((uint32_t)(c) << 16) | ((uint32_t)(d) << 24))
#define OBC_IFACE_CORE OBC_FOURCC('C', 'O', 'R', 'E')      /* SKA§4   OBCCoreApi */
#define OBC_IFACE_PARM OBC_FOURCC('P', 'A', 'R', 'M')      /* SKA§5   OBCParamApi */
#define OBC_IFACE_SCEN OBC_FOURCC('S', 'C', 'E', 'N')      /* SKA§6   OBCSceneApi */
#define OBC_IFACE_GEOM OBC_FOURCC('G', 'E', 'O', 'M')      /* SKA§7   OBCGeomApi */
#define OBC_IFACE_TEXT OBC_FOURCC('T', 'E', 'X', 'T')      /* SKA§8.1 OBCTextApi */
#define OBC_IFACE_ASST OBC_FOURCC('A', 'S', 'S', 'T')      /* SKA§8.2 OBCAssetApi */
#define OBC_IFACE_ANIM OBC_FOURCC('A', 'N', 'I', 'M')      /* SKA§9.1 OBCAnimApi */
#define OBC_IFACE_CMND OBC_FOURCC('C', 'M', 'N', 'D')      /* SKA§9.2 OBCCommandApi */
#define OBC_IFACE_GPU OBC_FOURCC('G', 'P', 'U', '_')       /* SKA§10.3 OBCGpuApi */
#define OBC_IFACE_GPU_STAGE OBC_FOURCC('G', 'S', 'T', 'G') /* SKA§10.2 OBCGpuStageApi */
#define OBC_IFACE_DATA OBC_FOURCC('D', 'A', 'T', 'A')      /* SKA§13  OBCDataApi (ABI 1.1) */
#define OBC_IFACE_PRTC OBC_FOURCC('P', 'R', 'T', 'C')      /* SKA§34  OBCParticleApi (ABI 1.22) */

typedef struct OBCModuleInfo {
    uint32_t struct_size;
    uint32_t _pad0;
    OBCStr id;          /* reverse-DNS module id, equal to the manifest's */
    uint32_t version;   /* module version (major << 16) | (minor << 8) | patch */
    uint32_t _pad1;
    OBCStr description; /* one line */
} OBCModuleInfo;

struct OBCClassDesc;

typedef struct OBCRegistrar {
    uint32_t struct_size;
    uint32_t _pad0;
    void *opaque;
    OBCResult (*module)(const struct OBCRegistrar *r, const OBCModuleInfo *info); /* once, first */
    OBCResult (*add_class)(const struct OBCRegistrar *r, const struct OBCClassDesc *desc, OBCClass *out);
    void (*fail)(const struct OBCRegistrar *r, OBCStr message); /* reason for a failed init */
} OBCRegistrar;

/* --- SKA§3 classes ----------------------------------------------------------------------- */
enum OBCPluginKind {
    OBC_KIND_GEOMETRY = 1,           /* geometry slot (0524) */
    OBC_KIND_CONTAINER_FUNCTION = 2, /* container function list (030C) */
    OBC_KIND_SCENE_FUNCTION = 3,     /* scene function list (0690) */
    OBC_KIND_SHADER = 4,             /* classic container shader slot (0335) */
    OBC_KIND_RENDERER_SHADER = 5,    /* ABI 1.22: the V4 container's material slot (SKA§34.4); draws through PRTC */
    OBC_KIND_GEOMETRY_MODIFIER = 6,  /* reserved */
    OBC_KIND_CAMERA_FUNCTION = 7,    /* reserved */
    OBC_KIND_LIGHT_FUNCTION = 8,     /* reserved */
    OBC_KIND_IMAGE = 9               /* reserved */
};

enum OBCClassFlags {
    OBC_CLASS_PURE_GEOMETRY = 1u << 0,    /* build_geometry depends only on the parameter snapshot */
    OBC_CLASS_LOGIC_DOMAIN = 1u << 1,     /* runs in the interpreter's logic tick (SK§5.3) */
    OBC_CLASS_HIDDEN = 1u << 2,           /* not listed in the Plugins panel */
    OBC_CLASS_SINGLE_PER_OWNER = 1u << 3, /* a second FUNCTION SET of the class on one container is refused */
    OBC_CLASS_NO_DESCRIPTOR = 1u << 4,    /* PARAMETER GET answers "" */
    OBC_CLASS_RAW_HOST_WRITES = 1u << 5,  /* host writes (animation, set_geometry_param, the scene's property
                                             interpreter) are stored as given; editor SETs still clamp */
    OBC_CLASS_ADJUST_CHILDREN = 1u << 6,  /* ABI 1.1: the draw-time hooks (adjust_matrix, adjust_alpha,
                                             adjust_texture, adjust_color) are also called for every direct
                                             child of the owner, with that child as `owner` (SK-Q16) */
    OBC_CLASS_OWN_INFO = 1u << 7,         /* ABI 1.8: the stored block has no trailing INFO entry; a declared
                                             INFO parameter is stored at its own place (PB4I§1) */
    OBC_CLASS_STAGE_ALPHA = 1u << 8       /* ABI 1.20: the shader stage can lower the drawing's alpha below what
                                             the host computed (a mask, a keyer): a drawing it shades is drawn
                                             with the blended items (SKA§32) */
};

enum OBCEngine { OBC_ENGINE_V3 = 1u << 0, OBC_ENGINE_V4 = 1u << 1 };

typedef struct OBCGuiFlags { obc_bool show, enabled, update, _pad; } OBCGuiFlags;

enum OBCSceneEvent {
    OBC_EVENT_POST_LOAD = 1,
    OBC_EVENT_PRE_SAVE = 2,
    OBC_EVENT_POST_SAVE = 3,
    OBC_EVENT_CLOSE = 4,
    OBC_EVENT_ADDED = 5 /* ABI 1.21: a client added this container function (FUNCTION SET); delivered once to a
                           logic-domain class, with CMND.execute_command answered (SKA§33) */
};

struct OBCGeomInput;
struct OBCMeshBuilder;
struct OBCStageParams;
struct OBCGpuCtx;
struct OBCParamDesc;
struct OBCSimStep;

typedef struct OBCCallbacks {
    uint32_t struct_size;
    uint32_t _pad1;
    /* life cycle (all kinds) */
    void *(*create)(OBCCtx *ctx);  /* returns self (NULL for stateless classes) */
    void (*destroy)(void *self);   /* no host calls allowed */
    OBCResult (*copy)(OBCCtx *ctx, void *dst_self, const void *src_self);
    OBCResult (*on_load)(OBCCtx *ctx, void *self);
    OBCResult (*on_param_changed)(OBCCtx *ctx, void *self, uint32_t param_index);
    OBCResult (*on_button)(OBCCtx *ctx, void *self, uint32_t param_index);
    void (*gui_status)(OBCCtx *ctx, void *self, OBCGuiFlags *flags /* [param_count], prefilled 1 1 1 */);
    OBCResult (*on_scene_event)(OBCCtx *ctx, void *self, uint32_t event);
    /* function kinds; hot: once per evaluated frame */
    OBCResult (*execute)(OBCCtx *ctx, void *self);
    /* draw-time container hooks (container functions); hot */
    void (*adjust_matrix)(OBCCtx *ctx, const void *self, OBCNode owner, OBCMat4 *local);
    void (*adjust_alpha)(OBCCtx *ctx, const void *self, OBCNode owner, double *alpha);
    /* geometry kind */
    OBCResult (*build_geometry)(const struct OBCGeomInput *in, struct OBCMeshBuilder *out);
    obc_bool (*bounding_box)(const struct OBCGeomInput *in, OBCBox *out);
    /* shader kind; hot; false = no effect */
    obc_bool (*shade)(OBCCtx *ctx, const void *self, struct OBCStageParams *out);
    /* GPU (any kind, render thread) */
    OBCResult (*gpu_init)(struct OBCGpuCtx *g, void *self);
    void (*gpu_release)(struct OBCGpuCtx *g, void *self);
    OBCResult (*gpu_prepare)(struct OBCGpuCtx *g, void *self);
    OBCResult (*gpu_render)(struct OBCGpuCtx *g, void *self, uint32_t hook);
    uint32_t gpu_hooks; /* OBCGpuHook bits the class uses */
    uint32_t _pad0;
    /* ABI 1.1: a field the instance subscribed to (DATA.subscribe) was assigned; flags
       OBCDataFlags. Writes apply at once (as in on_param_changed). */
    OBCResult (*on_data)(OBCCtx *ctx, void *self, OBCStr field, OBCStr value, uint32_t flags);
    /* ABI 1.1, container functions; hot: the texture coordinate transform of the container's
       drawing, st' = A·st + b with affine = {a00, a01, b0, a10, a11, b1} (SK-Q17). */
    void (*adjust_texture)(OBCCtx *ctx, const void *self, OBCNode owner, double *affine /* [6] */);
    /* ABI 1.3, container functions; hot: the drawn colour of a container without a material of its
       own (the classic pipeline's plain white drawing, PB4C§4): rgb replaces the colour, a multiplies
       the opacity. Starts as 1 1 1 1; not called for containers with a material or in V4 (SKA§15). */
    void (*adjust_color)(OBCCtx *ctx, const void *self, OBCNode owner, OBCColor *color);
    /* ABI 1.22, GEOMETRY and RENDERER_SHADER kinds: the simulation (SKA§34.2), called once per drawn field
       after the function pass (animated parameters and the container functions' values are current) and
       before drawing, on the scene's evaluation thread: run `s->steps` steps of `s->dt` (OBCSimStep). A
       GEOMETRY class with simulate may leave build_geometry NULL: it draws what it publishes through
       PRTC. Writes apply at once (as in on_button). */
    OBCResult (*simulate)(OBCCtx *ctx, void *self, const struct OBCSimStep *s);
} OBCCallbacks;

typedef struct OBCClassDesc {
    uint32_t struct_size;
    uint32_t kind;              /* OBCPluginKind */
    OBCStr name;                /* stored name (0623), [A-Za-z0-9_]{1,63} */
    OBCStr display_name;        /* DISPLAY_NAME */
    OBCStr folder;              /* GET_BUILT_IN_GROUPS category */
    uint32_t engines_listed;    /* OBCEngine bits printed in GET_BUILT_IN_GROUPS */
    uint32_t engines_effective; /* engines in which the plugin acts; 0 = both */
    uint32_t class_version;     /* (major << 16) | (minor << 8) | patch */
    uint32_t flags;             /* OBCClassFlags */
    const struct OBCParamDesc *params;
    uint32_t param_count;       /* declaration order = stored order */
    uint32_t _pad0;
    OBCStr info;                /* INFO text (H-20); may be empty */
    OBCStr icon;                /* bundle-relative SVG path; empty = kind fallback */
    const OBCStr *aliases;      /* other stored names accepted on load */
    uint32_t alias_count;
    uint32_t _pad1;
    const uint32_t *required_ifaces; /* pairs (iface, min_version), flattened */
    uint32_t required_count;
    uint32_t _pad2;
    const OBCCallbacks *callbacks;
    void *class_user;           /* returned by CORE.class_user */
} OBCClassDesc;

/* --- SKA§4 context and CORE --------------------------------------------------------------- */
enum OBCLogLevel { OBC_LOG_DEBUG = 0, OBC_LOG_INFO = 1, OBC_LOG_WARNING = 2, OBC_LOG_ERROR = 3 };
enum OBCDomain { OBC_DOMAIN_RENDER = 0, OBC_DOMAIN_LOGIC = 1 };
enum OBCPluginMode { OBC_MODE_OFF = 0, OBC_MODE_ANIMATED = 1, OBC_MODE_LIVE = 2 };

typedef struct OBCCoreApi {
    uint32_t struct_size, version;
    OBCInstance (*self_instance)(const OBCCtx *c);
    OBCNode (*self_node)(const OBCCtx *c); /* owner container; none for scene plugins */
    OBCClass (*self_class)(const OBCCtx *c);
    void *(*class_user)(const OBCCtx *c);
    uint32_t (*domain)(const OBCCtx *c);        /* OBCDomain */
    uint32_t (*render_engine)(const OBCCtx *c); /* OBC_ENGINE_V3 or _V4 */
    uint32_t (*plugin_mode)(const OBCCtx *c);   /* OBCPluginMode */
    void (*log)(const OBCCtx *c /* may be NULL */, uint32_t level, OBCStr message); /* free-threaded */
    void (*approximate)(OBCCtx *c, OBCStr reason);
    void (*warn)(OBCCtx *c, OBCStr warning);
    void (*fail)(OBCCtx *c, OBCStr message);
    uint64_t (*monotonic_ns)(void);    /* free-threaded */
    uint64_t (*random_u64)(OBCCtx *c); /* per-instance deterministic stream */
    double (*random_unit)(OBCCtx *c);  /* [0, 1) */
    void *(*scratch)(OBCCtx *c, size_t bytes, size_t align); /* hot: valid until the callback returns */
    void *(*alloc)(size_t bytes, size_t align);              /* free-threaded */
    void (*free)(void *p);
} OBCCoreApi;

/* --- SKA§5 parameters --------------------------------------------------------------------- */
enum OBCParamType {
    OBC_PARAM_FLOAT = 1,
    OBC_PARAM_INT = 2,
    OBC_PARAM_BOOL = 3,
    OBC_PARAM_COLOR = 4,
    OBC_PARAM_RADIO = 5,
    OBC_PARAM_PUSHBUTTON = 6,
    OBC_PARAM_STRING = 8,
    OBC_PARAM_INFO = 10,
    OBC_PARAM_TEXT = 11,
    OBC_PARAM_LIST = 12,
    OBC_PARAM_IMAGE = 13,
    OBC_PARAM_CONTAINER = 16,
    OBC_PARAM_DATA = 17,
    OBC_PARAM_UNIFORM_18 = 18,
    OBC_PARAM_UNIFORM_19 = 19,
    OBC_PARAM_UNIFORM_21 = 21,
    OBC_PARAM_UNIFORM_22 = 22,
    OBC_PARAM_UNIFORM_20 = 20, /* ABI 1.6 (PB4G§0): vec3 */
    OBC_PARAM_UNIFORM_23 = 23, /* ABI 1.6: int vec2 / size */
    OBC_PARAM_UNIFORM_25 = 25, /* ABI 1.6: light set (uActiveLights) */
    OBC_PARAM_UNIFORM_26 = 26, /* ABI 1.6: sampler */
    OBC_PARAM_SLIDER_FLOAT = 29,
    OBC_PARAM_STORED_FILE = 7,      /* ABI 1.7 (PB4H§0): FILE, stored `0629` string; def_text = the default directory */
    OBC_PARAM_STORED_DROPDOWN = 31, /* ABI 1.7 (PB4H§0): DROPDOWN, stored `062D` i32 index; width, height, items */
    OBC_PARAM_STORED_FONT = 14,     /* ABI 1.14 (PB4M§14): FONT, stored kind 14 string (a font asset reference) */
    OBC_PARAM_SLIDER_INT = 0x101,
    OBC_PARAM_DROPDOWN = 0x102,
    OBC_PARAM_HLIST = 0x103,
    OBC_PARAM_FONT = 0x104,
    OBC_PARAM_FILE = 0x105,
    OBC_PARAM_DIRECTORY = 0x106,
    OBC_PARAM_LABEL = 0x107,
    OBC_PARAM_SEPARATOR = 0x108,
    OBC_PARAM_SPACER = 0x109
};

enum OBCParamFlags {
    OBC_PF_ANIMATABLE = 1u << 0,
    OBC_PF_NOT_ANIMATABLE = 1u << 1,
    OBC_PF_HIDDEN = 1u << 2,            /* stored, not shown */
    OBC_PF_NOT_STORED = 1u << 3,        /* name + type stored without value */
    OBC_PF_NOT_IN_DESCRIPTOR = 1u << 4, /* left out of PARAMETER GET */
    OBC_PF_NO_CLAMP = 1u << 5,          /* min/max shown but not enforced */
    OBC_PF_GUI_READONLY = 1u << 6,
    OBC_PF_INT32_STRICT = 1u << 7,      /* ABI 1.7: INT: any SET value outside int32 is refused, the value kept (PB4H§0) */
    OBC_PF_INT32_WRAP = 1u << 8         /* ABI 1.8: INT: a SET value outside int32 wraps (two's complement), then
                                           clamps to the range (2147483648.0 → −2147483647, PB4I§0) */
};

typedef struct OBCParamDesc {
    uint32_t struct_size;
    uint32_t type;      /* OBCParamType */
    OBCStr name;        /* stored name, unique in the class */
    OBCStr label;       /* GUI label */
    uint32_t flags;     /* OBCParamFlags */
    uint32_t _pad0;
    double def, min, max; /* numeric kinds; min == max == 0: no range */
    OBCColor def_color;   /* COLOR */
    OBCStr def_text;      /* STRING TEXT IMAGE CONTAINER FONT FILE DIRECTORY */
    const OBCStr *items;  /* RADIO LIST DROPDOWN HLIST labels exactly as recorded */
    uint32_t item_count;
    int32_t width, height; /* STRING: width; TEXT: width, height */
    int32_t max_length;    /* STRING */
    int32_t button_id;     /* PUSHBUTTON */
    uint32_t _pad1;
    OBCStr charset;        /* STRING allowed characters ("" = any) */
    OBCStr filter;         /* FILE */
    const OBCStr *aliases; /* other stored names accepted on load */
    uint32_t alias_count;
    uint32_t _pad2;
    OBCStr descriptor_override; /* exact PARAMETER entry text; normally empty */
} OBCParamDesc;

typedef union OBCValue {
    double f;       /* every numeric kind */
    OBCColor color; /* COLOR */
    struct { const char *ptr; uint32_t len; uint32_t rev; } s; /* string kinds, UTF-8, host-owned */
} OBCValue;

typedef struct OBCParamBlock {
    uint32_t count;           /* = param_count */
    uint32_t words;           /* (count + 63) / 64 */
    uint64_t revision;        /* bumped on every change of any value */
    const OBCValue *values;   /* [count] */
    const uint64_t *changed;  /* [words]: changed since this callback kind's last call */
    const OBCNode *nodes;     /* [count]: CONTAINER parameters resolved */
} OBCParamBlock;

typedef struct OBCParamApi {
    uint32_t struct_size, version;
    const OBCParamBlock *(*block)(OBCCtx *c);                       /* hot */
    const OBCParamBlock *(*block_of)(OBCCtx *c, OBCInstance other); /* hot; records the other's revision */
    /* writes: clamp (unless NO_CLAMP), store, bump revision, on_param_changed of the target when changed.
       Deferred inside execute. OBC_ERR_TYPE on a kind mismatch. */
    OBCResult (*set_number)(OBCCtx *c, OBCInstance target, uint32_t index, double v);
    OBCResult (*set_color)(OBCCtx *c, OBCInstance target, uint32_t index, OBCColor v);
    OBCResult (*set_text)(OBCCtx *c, OBCInstance target, uint32_t index, OBCStr v);
    OBCResult (*set_container)(OBCCtx *c, OBCInstance target, uint32_t index, OBCNode n);
    OBCClass (*find_class)(OBCCtx *c, uint32_t kind, OBCStr name);
    int32_t (*param_index)(OBCClass cls, OBCStr name); /* -1 if not declared */
    uint32_t (*param_count)(OBCClass cls);
    void (*gui_refresh)(OBCCtx *c);
    obc_bool (*is_animated)(OBCCtx *c, OBCInstance inst, uint32_t index);
    /* --- version 2 (ABI 1.13, SKA§25, PB4K§5) ---
       The OBCParamType of parameter `index` of `cls` (0 when out of range or unknown). */
    uint32_t (*param_type)(OBCClass cls, uint32_t index);
    /* --- version 3 (ABI 1.17, SKA§29, specs/plugins/shaders.md PSH§2.4) ---
       The number a scene save writes for FLOAT / INT / BOOL parameter `index` of the calling instance
       in place of its current value (SoftMask stores the tracked centre); the parameter itself, its
       GET and its animation are not touched. on = 0 removes it. Not deferred; OBC_ERR_TYPE on
       another kind. */
    OBCResult (*set_saved_number)(OBCCtx *c, uint32_t index, double v, obc_bool on);
} OBCParamApi;

/* --- SKA§6 scene access ----------------------------------------------------------------- */
enum OBCTransformField {
    OBC_TF_POSITION = 1u << 0,
    OBC_TF_ROTATION = 1u << 1,
    OBC_TF_SCALING = 1u << 2,
    OBC_TF_CENTER = 1u << 3,
    OBC_TF_ACTIVE = 1u << 4,
    OBC_TF_ALPHA = 1u << 5,
    OBC_TF_ROTATION_ORDER = 1u << 6
};

typedef struct OBCTransform {
    uint32_t struct_size;
    uint32_t rotation_order;
    OBCVec3 position, rotation, scaling, center; /* rotation in degrees */
    double alpha;                                 /* 0 … 1 */
    obc_bool active, alpha_on;
    uint8_t _pad[6];
} OBCTransform;

enum OBCGeometrySource {
    OBC_GEOMETRY_NONE = 0,
    OBC_GEOMETRY_PLUGIN = 1,
    OBC_GEOMETRY_CLASSIC_TEXT = 2,
    OBC_GEOMETRY_V4_TEXT = 3,
    OBC_GEOMETRY_IMAGE_QUAD = 4,
    OBC_GEOMETRY_RECT = 5,
    OBC_GEOMETRY_QUAD = 6,
    OBC_GEOMETRY_ASSET = 7,
    OBC_GEOMETRY_OTHER = 8
};

typedef struct OBCGeometryInfo {
    uint32_t struct_size;
    uint32_t source;        /* OBCGeometrySource */
    OBCClass cls;           /* plugin geometry: its class (none if opaque) */
    OBCStr plugin_name;     /* plugin geometry: stored name, also for opaque ones */
    OBCInstance instance;   /* plugin geometry instance (none if opaque) */
    int32_t generation;     /* bumped when the geometry is replaced */
    obc_bool on, is_text;
    uint8_t _pad[2];
    uint64_t revision;      /* parameters / text revision */
} OBCGeometryInfo;

/* ABI 1.5 (SKA§17, PB4E): the scene's current camera as plugins read it. */
typedef struct OBCCameraInfo {
    uint32_t struct_size;
    uint32_t view;            /* 0 perspective, 2 orthogonal */
    OBCVec3 position;         /* world units */
    double pan, tilt, twist;  /* degrees: R_cam = Ry(pan)·Rx(tilt)·Rz(−twist) */
    double fovy;              /* ZOOM: the vertical field of view, degrees */
    OBCVec3 right, up, forward; /* the camera's world axes (unit); forward = the viewing direction */
} OBCCameraInfo;

/* ABI 1.5: a classic material (the container's own MATERIAL, RM§1). */
typedef struct OBCMaterial {
    uint32_t struct_size;
    uint32_t _pad;
    OBCColor ambient, diffuse, specular, emission;
    double shininess; /* 0 … 128 */
    double alpha;     /* 0 … 1 */
} OBCMaterial;

/* ABI 1.5: a Position path animation (channel class 5, PB4E§11): the path points and the value
   keys (time in seconds, percent along the path) eased with the default Bézier handles; the position
   at time t is the point at arc-length fraction v(t)/100 of the path's spline. */
enum OBCPathSpline { OBC_PATH_LINEAR = 0, OBC_PATH_SMOOTH = 1 /* Catmull-Rom through the points */ };
typedef struct OBCPathAnimation {
    uint32_t struct_size;
    uint32_t spline;          /* OBCPathSpline */
    const OBCVec3 *points;
    uint32_t point_count;
    uint32_t key_count;
    const double *keys;       /* key_count (time, percent) pairs, times increasing */
} OBCPathAnimation;

struct OBCTextureOverride; /* ABI 1.7, below */
struct OBCTextureState;

typedef struct OBCSceneApi {
    uint32_t struct_size, version;
    /* reads (recorded inside execute, SKA§6.3) */
    void (*get_transform)(OBCCtx *c, OBCNode n, uint32_t fields, OBCTransform *out); /* hot */
    obc_bool (*get_active)(OBCCtx *c, OBCNode n);                                     /* hot */
    OBCBox (*geometry_box)(OBCCtx *c, OBCNode n);
    OBCBox (*box)(OBCCtx *c, OBCNode n, OBCNode exclude);
    OBCResult (*world_matrix)(OBCCtx *c, OBCNode n, OBCMat4 *out);
    obc_bool (*has_text)(OBCCtx *c, OBCNode n);   /* not recorded */
    OBCStr (*text)(OBCCtx *c, OBCNode n);         /* without the trailing newline */
    void (*geometry_info)(OBCCtx *c, OBCNode n, OBCGeometryInfo *out); /* not recorded */
    const OBCParamBlock *(*geometry_params)(OBCCtx *c, OBCNode n);
    double (*geometry_param)(OBCCtx *c, OBCNode n, OBCStr name, double fallback);
    /* navigation (never recorded; no allocation) */
    OBCNode (*parent)(OBCCtx *c, OBCNode n);
    uint32_t (*child_count)(OBCCtx *c, OBCNode n);
    OBCNode (*child)(OBCCtx *c, OBCNode n, uint32_t i);
    uint32_t (*root_count)(OBCCtx *c);
    OBCNode (*root)(OBCCtx *c, uint32_t i);
    uint32_t (*index)(OBCCtx *c, OBCNode n);
    uint32_t (*sibling_count)(OBCCtx *c, OBCNode n);
    OBCNode (*sibling)(OBCCtx *c, OBCNode n, uint32_t i);
    OBCStr (*name)(OBCCtx *c, OBCNode n);
    OBCStr (*tree_path)(OBCCtx *c, OBCNode n); /* "T0/1/2" (1-based) */
    /* lookups (recorded: the looked-up string) */
    OBCNode (*find_by_name)(OBCCtx *c, OBCStr name);
    /* "a/b" from a root; a tree path ("T0/1/2" or "CONTAINER|T0/1/2", S§8.5) is resolved as such */
    OBCNode (*find_by_path)(OBCCtx *c, OBCStr path);
    OBCNode (*container_param)(OBCCtx *c, uint32_t param_index);
    /* other plugin instances */
    OBCInstance (*function_instance)(OBCCtx *c, OBCNode n, OBCStr class_name);
    OBCInstance (*shader_instance)(OBCCtx *c, OBCNode n);
    OBCInstance (*scene_instance)(OBCCtx *c, OBCStr class_name);
    OBCNode (*owner)(OBCCtx *c, OBCInstance i);
    OBCClass (*instance_class)(OBCCtx *c, OBCInstance i);
    /* writes (deferred inside execute; applied at once elsewhere) */
    void (*set_transform)(OBCCtx *c, OBCNode n, uint32_t fields, const OBCTransform *v);
    void (*set_active)(OBCCtx *c, OBCNode n, obc_bool on);
    void (*set_text)(OBCCtx *c, OBCNode n, OBCStr text);
    void (*set_geometry_param)(OBCCtx *c, OBCNode n, OBCStr name, double v);
    /* --- version 2 (ABI 1.1) ---
       A display-only text of a text geometry: drawn and measured, never stored and not read back
       by `text` (SK-Q15); on = 0 removes it. Deferred inside execute like the other writes. */
    void (*set_text_override)(OBCCtx *c, OBCNode n, OBCStr text, obc_bool on);
    /* Moves `n` to position `new_index` among its siblings (SK-Q13, Cora): a tree edit of the
       evaluated scene, applied at once; not inside execute (OBC_ERR_WRONG_DOMAIN). */
    OBCResult (*move_sibling)(OBCCtx *c, OBCNode n, uint32_t new_index);
    /* --- version 3 (ABI 1.3), tree edits of the evaluated scene (SK-Q14, Cloner / CFxPlusPlus) ---
       Applied at once; not inside execute (OBC_ERR_WRONG_DOMAIN / a null handle). The scene document
       is not edited (an editor host maps them to its own tree commands, SKA§15).
       copy_node: a deep copy of `src` (its live transformation, flags, geometry, plugins and subtree)
       as child `index` of `parent` (index >= child count appends); returns the copy or a null node.
       From ABI 1.5 a null `parent` inserts among the scene's roots, and `parent` may lie in src's own
       subtree (the subtree is copied as it was before the call, Coco "down"). */
    OBCNode (*copy_node)(OBCCtx *c, OBCNode src, OBCNode parent, uint32_t index);
    OBCResult (*remove_node)(OBCCtx *c, OBCNode n);                 /* with its subtree; handles go stale */
    OBCResult (*set_name)(OBCCtx *c, OBCNode n, OBCStr name);
    /* Adds a function plugin of class `class_name` at the end of n's function list and returns its
       instance (the existing one for a SINGLE_PER_OWNER class already on n; null: no such class). */
    OBCInstance (*add_function)(OBCCtx *c, OBCNode n, OBCStr class_name);
    /* --- version 4 (ABI 1.5), container-tool services (SKA§17, PB4E) ---
       Applied at once, also inside execute (none of them changes a value the function pass reads,
       except the box override, which later readers of `box` / `geometry_box` see). From 1.5 on
       set_transform also writes OBC_TF_ROTATION_ORDER (0 XYZ, 1 ZYX, 2 ZXY, 3 YXZ, 4 YZX, 5 XZY).
       set_box_override: the box every consumer of n's geometry box sees (BoundingBox); NULL removes. */
    OBCResult (*set_box_override)(OBCCtx *c, OBCNode n, const OBCBox *box);
    OBCResult (*camera)(OBCCtx *c, OBCCameraInfo *out); /* the scene's current camera (not recorded) */
    obc_bool (*has_material)(OBCCtx *c, OBCNode n);    /* n has a classic material of its own */
    /* The drawn classic material of n (not stored, the document is not edited); NULL removes. */
    OBCResult (*set_material)(OBCCtx *c, OBCNode n, const OBCMaterial *m);
    obc_bool (*has_animation)(OBCCtx *c, OBCNode n);   /* n's own transformation / flags are animated */
    /* n's animation runs `seconds` later (channel time = director time − seconds; TimeDisplace). */
    OBCResult (*set_time_offset)(OBCCtx *c, OBCNode n, double seconds);
    /* n's Position channel as a path animation (copied); NULL removes it (PathFinder). */
    OBCResult (*set_path_animation)(OBCCtx *c, OBCNode n, const OBCPathAnimation *a);
    /* n's path animation: point and key counts in *out, the first `capacity` points / key pairs into
       the caller's arrays (out->points / out->keys cast away const; either may be NULL).
       OBC_ERR_GENERIC when n has none. */
    OBCResult (*path_animation)(OBCCtx *c, OBCNode n, OBCPathAnimation *out, uint32_t capacity);
    /* Removes a function plugin instance from its container (Coco's copies without Coco); a tree
       edit: not inside execute (OBC_ERR_WRONG_DOMAIN), never the calling instance (OBC_ERR_INVALID_ARG). */
    OBCResult (*remove_function)(OBCCtx *c, OBCInstance i);
    /* --- version 5 (ABI 1.7), texture services (SKA§19, PB4H) ---
       Applied at once, also inside execute; they change the drawn scene only (never stored, the
       document is not edited). set_texture_override: the given `fields` of `o` replace those of n's
       current override (the others stay); NULL removes the whole override. */
    OBCResult (*set_texture_override)(OBCCtx *c, OBCNode n, const struct OBCTextureOverride *o);
    /* n's classic texture as drawn (the stored one with the override applied). Not recorded. */
    OBCResult (*texture_state)(OBCCtx *c, OBCNode n, struct OBCTextureState *out);
    /* Scene plugins: an image (an IMAGE parameter value) drawn stretched over the whole frame behind
       the scene; `key`: it contributes to the key signal. An empty reference removes it. */
    OBCResult (*set_scene_background)(OBCCtx *c, OBCStr image_reference, obc_bool key);
    /* --- version 6 (ABI 1.9), image properties of container built-ins (SKA§21, specs/plugins/ts.md PTS§6) ---
       Sets an image-valued property of n: "TEXTURE_SLOT_PLUGIN*SLOTS*<name>*TEXTURE" (a Texture Slot),
       "MATERIAL_DEFINITION*COLOR" / "MATERIAL_DEFINITION*EMISSIVE" (the V4 material's base colour / emissive
       texture). Applied after the pass like a posted command. OBC_ERR_GENERIC, nothing changed: n has no
       such slot / V4 material; an image reference that does not resolve keeps the current image. */
    OBCResult (*set_image_property)(OBCCtx *c, OBCNode n, OBCStr property, OBCStr image_reference);
    /* --- version 7 (ABI 1.10), command locations (SKA§22, specs/plugins/control.md PCT§2.3) ---
       n's location in the command language ("#<handle>", the handle a client of the owning interpreter
       addresses the container with; a host without one answers "#" and the plugin host's own handle).
       Not recorded. */
    OBCStr (*location)(OBCCtx *c, OBCNode n);
    /* --- version 8 (ABI 1.11), instance locations (SKA§23, specs/plugins/c2.md PC2§2.3) ---
       i's location in the command language ("#<handle>": the handle of the function instance that
       a client of the owning interpreter addresses; its GET answers "#<container>*FUNCTION*<Name>");
       "" without an interpreter or for an instance of another scene. Not recorded. */
    OBCStr (*instance_location)(OBCCtx *c, OBCInstance i);
    /* --- version 9 (ABI 1.14), containers a plugin makes (SKA§26, specs/plugins/b4m.md PB4M§2, §12) ---
       create_node: a new empty container (no geometry, active, identity transformation) named `name`
       at `index` among parent's children (clamped; a null parent: a root). A tree edit like copy_node:
       at once, not inside execute (a null handle there); the document is not edited. */
    OBCNode (*create_node)(OBCCtx *c, OBCNode parent, uint32_t index, OBCStr name);
    /* n's geometry becomes a classic text `text` in the font `font` (a font asset reference "<uuid>"
       the scene links; "" or an unknown one: the default font). At once, not inside execute
       (OBC_ERR_WRONG_DOMAIN). */
    OBCResult (*set_classic_text)(OBCCtx *c, OBCNode n, OBCStr text, OBCStr font);
    /* --- version 10 (ABI 1.16, SKA§28, specs/plugins/vertex-skin.md) ---
       The bone matrices of n's skinned mesh, 16 floats per bone, m[col*4 + row], in the mesh's own
       space: drawn v = sum(weight * matrix[bone] * v). Bones 0: as stored. Deferred inside execute
       like the other writes. */
    void (*set_skin)(OBCCtx *c, OBCNode n, const float *matrices, uint32_t bones);
    /* --- version 11 (ABI 1.17, SKA§29, specs/plugins/shaders.md PSH§2.2, §2.4) ---
       frame_aspect: width / height of the scene's output frame (16:9 = 1.777…). Not recorded.
       frame_position: where the world point `world` appears in the output frame through the scene's
       current camera (perspective included): out_xy[0] from the left, out_xy[1] from the TOP, both as
       fractions of the frame (0 … 1 inside it, beyond outside). OBC_ERR_GENERIC, out_xy untouched: the
       point lies behind a perspective camera. Not recorded. */
    double (*frame_aspect)(OBCCtx *c);
    OBCResult (*frame_position)(OBCCtx *c, const OBCVec3 *world, double *out_xy);
    /* --- version 12 (ABI 1.22, SKA§34.3) ---
       The container-function instances of class `class_name` in the whole scene, in tree order (pre-order,
       a container's own list in stored order): the first `capacity` into `out` (may be NULL with capacity
       0); returns how many there are. Their containers: `owner`, their boxes `box` / `geometry_box`, their
       transforms `world_matrix`, their parameters PARM.block_of. Records the answer (the gate). */
    uint32_t (*function_instances)(OBCCtx *c, OBCStr class_name, OBCInstance *out, uint32_t capacity);
    /* --- version 13 (ABI 1.23, SKA§35) ---
       The boundary of n's geometry: the mesh edges that belong to exactly one triangle (vertices joined by
       position), in n's object space, as point pairs: segment k is out[2k] → out[2k + 1]. The first
       `capacity` segments into `out` (may be NULL with capacity 0); returns how many there are (0: no mesh,
       a text, or a closed surface). Records the answer (the gate). */
    uint32_t (*geometry_outline)(OBCCtx *c, OBCNode n, OBCVec3 *out, uint32_t capacity);
} OBCSceneApi;

/* ABI 1.7 (SKA§19): an override of a container's classic texture (OBCSceneApi.set_texture_override). */
enum OBCTextureField {
    OBC_TEX_IMAGE = 1u << 0,     /* a plugin-owned image (copied) replaces the container's; a texture is created when it has none */
    OBC_TEX_REMOVED = 1u << 1,   /* removed = 1: the container draws no classic texture */
    OBC_TEX_QUALITY = 1u << 2,   /* quality: 1 nearest, 2 linear, 3 mipmap (TEXTURE*QUALITY) */
    OBC_TEX_MAPPING = 1u << 3,   /* mapping (1 LINEAR, 2 VERTEX), scaling, position (TEXTURE*MAPPING / SCALING / POSITION) */
    OBC_TEX_BORDER = 1u << 4,    /* clamp to border with `border` (alpha honoured) */
    OBC_TEX_COMPONENT = 1u << 5, /* texel filter: component 0 Alpha (rgb = grey), 1 Color (alpha = alpha), 2 both kept */
    OBC_TEX_IMAGE_OF = 1u << 6   /* the image container `image_of` draws (only when n has a texture); null node: off */
};

typedef struct OBCTextureOverride {
    uint32_t struct_size;
    uint32_t fields;            /* OBCTextureField bits */
    int32_t width, height;      /* IMAGE */
    const uint8_t *pixels;      /* IMAGE: OBC_PIXELS_RGBA8, rows top-down */
    size_t stride;              /* IMAGE: bytes per row */
    obc_bool removed;           /* REMOVED */
    uint8_t _pad0[3];
    uint32_t quality;           /* QUALITY */
    uint32_t mapping;           /* MAPPING */
    uint32_t component;         /* COMPONENT */
    double scaling[2], position[2]; /* MAPPING */
    OBCColor border;            /* BORDER */
    float grey, alpha;          /* COMPONENT: the constant colour (grey level) and alpha, 0 … 1 */
    OBCNode image_of;           /* IMAGE_OF */
} OBCTextureOverride;

typedef struct OBCTextureState {
    uint32_t struct_size;
    obc_bool has_texture;       /* the container draws a classic texture */
    obc_bool overridden;        /* an override is set */
    uint8_t _pad0[2];
    int32_t width, height;      /* the drawn image's size (0 0 when it cannot be resolved) */
    uint32_t mapping, quality;
    double scaling[2], position[2];
} OBCTextureState;

/* --- SKA§7 geometry ----------------------------------------------------------------------- */
typedef struct OBCVertex {
    float px, py, pz;
    float nx, ny, nz; /* default 0 0 1 */
    float u, v;
    float r, g, b, a; /* default 1 1 1 1 */
} OBCVertex;

enum OBCPrimitiveType { OBC_PRIM_TRIANGLE_STRIP = 0, OBC_PRIM_TRIANGLE_FAN = 1, OBC_PRIM_TRIANGLES = 2 };

enum OBCMeshFlags {
    OBC_MESH_VERTEX_COLORS = 1u << 0,
    OBC_MESH_VERTEX_ALPHA = 1u << 1,
    OBC_MESH_LAYOUT_UNKNOWN = 1u << 2
};

typedef struct OBCGeomInput {
    uint32_t struct_size;
    uint32_t _pad0;
    const OBCParamBlock *params; /* snapshot; for pure classes the only input */
    const void *self;            /* NULL for pure classes */
    OBCCtx *ctx;                 /* NULL for pure classes */
} OBCGeomInput;

typedef struct OBCMeshBuilder OBCMeshBuilder; /* host-owned, reused between builds */

typedef struct OBCGeomApi {
    uint32_t struct_size, version;
    void (*reserve)(OBCMeshBuilder *b, uint32_t vertices, uint32_t primitives);
    void (*begin)(OBCMeshBuilder *b, uint32_t type);
    uint32_t (*add)(OBCMeshBuilder *b, const OBCVertex *v);
    void (*add_n)(OBCMeshBuilder *b, const OBCVertex *v, uint32_t n);
    void (*end)(OBCMeshBuilder *b); /* closes the primitive (an empty one stays, as the renderer's Mesh) */
    void (*set_flags)(OBCMeshBuilder *b, uint32_t flags);
    void (*set_note)(OBCMeshBuilder *b, OBCStr note);
    uint32_t (*vertex_count)(const OBCMeshBuilder *b);
    OBCVertex *(*vertex_at)(OBCMeshBuilder *b, uint32_t i);
    /* Triangles of a closed polygon (x, y pairs) with the odd-even fill rule, as x, y pairs,
       three per triangle; host-owned until the next call or the end of the build. */
    const double *(*triangulate)(OBCMeshBuilder *b, const double *xy, uint32_t points, uint32_t *out_points);
} OBCGeomApi;

/* --- SKA§8 text and assets ---------------------------------------------------------------- */
/* ABI 1.2 (SKA§14, SK-Q22): the characters of a text geometry (classic and V4 text) and their
   per-character effect state, the classic text's per-character record (specs/plugins/b4a.md PB4A§2.2). */
typedef struct OBCCharInfo {
    uint32_t struct_size;
    uint32_t code;          /* Unicode scalar value; 10 for a line break */
    uint32_t line;          /* 0-based line */
    obc_bool has_outline;   /* drawn (not a space or a line break) */
    uint8_t _pad[3];
    OBCVec3 origin;         /* pen position on the baseline, object units, after alignment */
    double advance;         /* pen advance, object units */
    OBCBox ink;             /* the glyph's ink box relative to `origin` (invalid: no outline) */
} OBCCharInfo;

enum OBCCharFxField {        /* OBCCharFx.fields: the values a set_char_fx writes */
    OBC_CHARFX_SCALE = 1u << 0,
    OBC_CHARFX_POSITION = 1u << 1,
    OBC_CHARFX_ROTATION = 1u << 2,
    OBC_CHARFX_SIZE = 1u << 3,
    OBC_CHARFX_ANCHOR = 1u << 4,   /* anchor and anchor_offset */
    OBC_CHARFX_ALPHA_FG = 1u << 5,
    OBC_CHARFX_ALPHA_BG = 1u << 6,
    OBC_CHARFX_COLOR_FG = 1u << 7,
    OBC_CHARFX_COLOR_BG = 1u << 8,
    OBC_CHARFX_USED = 1u << 9,     /* channel bits: used_clear removed, then `used` added */
    OBC_CHARFX_SHADOW = 1u << 10   /* ABI 1.4: the shadow record (direction, distance, z offset) */
};

enum OBCCharUse {            /* OBCCharFx.used: the channels in use (record element 0565) */
    OBC_CHARUSE_MARK_FG = 0x4u,        /* ABI 1.4: a front-layer mark (MarkText, PB4D§8) */
    OBC_CHARUSE_MARK_BG = 0x8u,        /* ABI 1.4: a shadow-layer mark */
    OBC_CHARUSE_GLYPH = 0x10u,         /* a drawn character took part */
    OBC_CHARUSE_SHADOW = 0x60u,        /* ABI 1.4: the drop shadow of `shadow` is drawn (TextParam, PB4D§5) */
    OBC_CHARUSE_BG_LAYER_COLOR = 0x400u, /* ABI 1.4: color[1] is the shadow layer's colour */
    OBC_CHARUSE_TRANSFORM = 0x8000u,   /* scale / position / rotation / size */
    OBC_CHARUSE_ABSOLUTE = 0x10000u,   /* position is the absolute character origin (TFxArrange) */
    OBC_CHARUSE_ALPHA_FG = 0x20000u,
    OBC_CHARUSE_ALPHA_BG = 0x40000u,
    OBC_CHARUSE_COLOR_FG = 0x80000u,
    OBC_CHARUSE_COLOR_BG = 0x100000u,
    OBC_CHARUSE_EFFECT = 0x200000u     /* ABI 1.4: a vertex effect took part (TFxColorPerVertex / TFxVertexExplode) */
};

typedef struct OBCCharFx {
    uint32_t struct_size;
    uint32_t fields;        /* OBCCharFxField bits (set_char_fx); every field on get_char_fx */
    OBCVec3 scale;          /* about the anchor; neutral 1 1 1 */
    OBCVec3 position;       /* offset (scene units), or the origin with OBC_CHARUSE_ABSOLUTE; neutral 0 */
    OBCVec3 rotation;       /* degrees about the anchor; neutral 0 */
    double size;            /* character size factor; neutral 1 */
    OBCVec3 anchor_offset;  /* minus the anchor point relative to the origin */
    uint32_t anchor;        /* anchor code h + 3·v (h Left 0 / Center 1 / Right 2; v Top 1 / Base 2 /
                               Center 3 / Bottom 4); 0 = none */
    uint32_t used;          /* OBCCharUse bits */
    uint32_t used_clear;    /* OBCCharUse bits removed before `used` is added (a plugin's own
                               channels, so that several TFx plugins stack) */
    uint32_t _pad0;
    double alpha[2];        /* percent, [0] foreground, [1] background */
    uint32_t color[2];      /* 0xRRGGBBAA per layer; 0 = none */
    /* --- ABI 1.4 (a struct_size of 152 is the 1.2 record without it) ---
       The drop shadow record 0564: x = direction (degrees counter-clockwise from +x), y = distance,
       z = z offset; drawn with OBC_CHARUSE_SHADOW in `used`. */
    OBCVec3 shadow;
} OBCCharFx;

typedef struct OBCTextApi {
    uint32_t struct_size, version;
    OBCBox (*layout_box)(OBCCtx *c, OBCNode n);
    obc_bool (*system_font_measured)(OBCCtx *c, OBCNode n);
    /* --- version 2 (ABI 1.2) ---
       Characters of the node's text (every character including line breaks, without the
       trailing newline); 0 for a node without text. Recorded (the text and its layout). */
    uint32_t (*char_count)(OBCCtx *c, OBCNode n);
    OBCResult (*char_info)(OBCCtx *c, OBCNode n, uint32_t index, OBCCharInfo *out);
    /* The character's effect state (as stored, or as written by plugins). Recorded. */
    OBCResult (*get_char_fx)(OBCCtx *c, OBCNode n, uint32_t index, OBCCharFx *out);
    /* Writes the `fields` of `fx` (deferred inside execute like the SCEN writes). Drawn at
       draw time (V3 and V4) and stored in the classic text's record on save. */
    OBCResult (*set_char_fx)(OBCCtx *c, OBCNode n, uint32_t index, const OBCCharFx *fx);
    /* Every character back to the neutral state (deferred inside execute). */
    void (*reset_char_fx)(OBCCtx *c, OBCNode n);
} OBCTextApi;

enum OBCPixelFormat { OBC_PIXELS_RGBA8 = 1 };

typedef struct OBCImageInfo {
    uint32_t struct_size;
    int32_t width, height;
    obc_bool has_alpha;
    uint8_t _pad[3];
} OBCImageInfo;

typedef struct OBCAssetApi {
    uint32_t struct_size, version;
    OBCImage (*resolve_image)(OBCCtx *c, OBCStr reference);
    OBCResult (*image_info)(OBCCtx *c, OBCImage img, OBCImageInfo *out);
    const uint8_t *(*image_pixels)(OBCCtx *c, OBCImage img, uint32_t format, size_t *stride);
    void (*release_pixels)(OBCCtx *c, OBCImage img);
} OBCAssetApi;

/* --- SKA§9 animation and commands -------------------------------------------------------- */
/* ABI 1.4 (SKA§16): a civil time of a zone, as the clock plugins read it (PB4D§0, §2, §3). */
typedef struct OBCLocalTime {
    uint32_t struct_size;
    int32_t year;         /* e.g. 2026 */
    int32_t month, day;   /* 1-based */
    int32_t hour, minute, second;
    int32_t nanosecond;   /* 0 … 999999999 */
    int32_t weekday;      /* 0 Sunday … 6 Saturday */
    int32_t yearday;      /* 0 … 365 */
    int32_t utc_offset;   /* seconds east of UTC */
    obc_bool dst;
    uint8_t _pad[3];
    char zone[16];        /* the zone's abbreviation, NUL-terminated ("CET", "PDT") */
} OBCLocalTime;

typedef struct OBCAnimApi {
    uint32_t struct_size, version;
    double (*stage_time)(OBCCtx *c);
    double (*director_time)(OBCCtx *c, OBCStr director);
    obc_bool (*director_running)(OBCCtx *c, OBCStr director);
    int64_t (*field_number)(OBCCtx *c);
    double (*field_rate)(OBCCtx *c);
    /* --- version 2 (ABI 1.4), the wall clock (SKA§16) ---
       The host's wall clock as Unix time in nanoseconds: one value per frame (every call inside one
       function pass answers the same instant), pinned by a test host. */
    int64_t (*wall_clock_ns)(OBCCtx *c);
    /* `unix_ns` as the civil time of `zone`: "" = the host's zone, an IANA id ("Europe/Warsaw") or a
       POSIX TZ string ("PST8PDT", "CET-1CEST", "UTC0"; without rules the US daylight rule applies, as
       the C runtime does). Never changes the process zone. OBC_ERR_INVALID_ARG for an unknown zone. */
    OBCResult (*local_time)(OBCCtx *c, int64_t unix_ns, OBCStr zone, OBCLocalTime *out);
} OBCAnimApi;

typedef struct OBCReplyBuf {
    uint32_t struct_size;
    uint32_t _pad;
    char *data;
    size_t capacity;
    size_t length;
} OBCReplyBuf;

typedef struct OBCCommandApi {
    uint32_t struct_size, version;
    OBCResult (*post_command)(OBCCtx *c, OBCStr command);
    /* Synchronous: the reply as a client receives it ("" / the payload / the full "ERROR …" line;
       THIS_SCENE is the plugin's scene). Answered outside execute by a host that runs on a command
       interpreter (the native interpreter's scene mirror, ABI 1.10); OBC_ERR_WRONG_DOMAIN inside execute
       and in a draw-only host. A reply longer than capacity: length = the needed size, OBC_ERR_TRUNCATED; the
       next call with the same command text then answers the kept reply without executing again. */
    OBCResult (*execute_command)(OBCCtx *c, OBCStr command, OBCReplyBuf *reply);
    /* --- version 2 (ABI 1.10, SKA§22, PCT§2.2) ---
       The error of the parameter change being handled (inside on_param_changed): a caller that set the
       parameter through execute_command receives it as the reply "ERROR <command > : <message>"; a
       client's own SET still answers "". Ignored elsewhere. */
    void (*report_error)(OBCCtx *c, OBCStr message);
} OBCCommandApi;

/* --- SKA§13 the scene's data fields (ABI 1.1) ---------------------------------------------
   A per-scene table of named fields owned by the host (DataPool, specs/plugins/datapool.md
   PDP§1, §5; SK-Q20). Values are UTF-8 strings. Assignments notify the subscribed instances
   synchronously, in the order of the assignment text, before the call returns. Version 2 (ABI 1.8):
   assign / set_field inside execute are accepted and applied in call order after the function pass
   (a render writer such as DataClock, PB4I§0); version 1 answers OBC_ERR_WRONG_DOMAIN there. Since ABI
   1.12 the table is the engine's (every open scene, PC4C§10): a field exists only while a subscription or a
   registration holds it (starting as " "), assignments to other names are dropped, a writer's assignment
   needs a DataPool scene plugin in its own scene, and readers of every scene are notified. */
enum OBCDataFlags {
    OBC_DATA_CHANGED = 1u << 0,  /* on_data: the value differs from the field's previous one */
    OBC_DATA_STRUCTURE = 1u << 1, /* register_field (ABI 1.12): the field is a structure (DataStructure) */
    OBC_DATA_SHARED_MEMORY = 1u << 2 /* on_data (ABI 1.15): `field` is a shared-memory key the instance subscribed
                                        (DATA.shm_subscribe); bits 8..15 of the flags carry its OBCShmScope */
};

/* ABI 1.15 (SKA§27, specs/plugins/b4n.md PB4N§3, §16): the shared-memory maps of the VisualDataTools
   plugins (`SharedMem` Scene / Global / Distributed). Scene: one map per scene; Global: one per engine
   (OBC: per host process); Distributed: OBC serves it as the Global map [I]. */
enum OBCShmScope {
    OBC_SHM_SCENE = 0,
    OBC_SHM_GLOBAL = 1,
    OBC_SHM_DISTRIBUTED = 2
};

typedef struct OBCDataApi {
    uint32_t struct_size, version;
    /* Adds `field` to the calling instance's subscriptions ("A", "Arr[2]/F"; a name with an
       index or a path also matches assignments to its base name). */
    OBCResult (*subscribe)(OBCCtx *c, OBCStr field);
    void (*unsubscribe_all)(OBCCtx *c);
    /* An assignment text "name=value; …" (PDP§2: scalars, a[0-3]=v0, v1, …; a[2]=v;
       S={F=…;}; paths S[2]/F=v;). Returns the number of fields assigned (>= 0) or an error. */
    int32_t (*assign)(OBCCtx *c, OBCStr assignments);
    OBCResult (*set_field)(OBCCtx *c, OBCStr field, OBCStr value);
    /* The current value; 0 when the field was never assigned. Borrowed until the callback returns. */
    obc_bool (*get_field)(OBCCtx *c, OBCStr field, OBCStr *out);
    /* Removes every field (the DataPool's Clear). */
    void (*clear)(OBCCtx *c);
    /* --- version 3 (ABI 1.12, SKA§24, PC4C§10) ---
       Registers `field` (its base name) for the calling instance as a writer or a structure does: the
       field exists while the registration lasts (" " when new; OBC_DATA_STRUCTURE: an empty structure)
       and the instance is not notified of it. Released by unregister_field and when the instance goes
       (unsubscribe_all keeps it). */
    OBCResult (*register_field)(OBCCtx *c, OBCStr field, uint32_t flags);
    void (*unregister_field)(OBCCtx *c, OBCStr field);
    /* --- version 4 (ABI 1.15, SKA§27, PB4N§3, §16): the shared-memory maps (key → UTF-8 string) ---
       shm_subscribe: the calling instance hears every shm_set of `key` in the map of `scope` (on_data with
       OBC_DATA_SHARED_MEMORY | scope << 8, OBC_DATA_CHANGED when the value differs), until
       shm_unsubscribe_all or the instance goes. shm_set stores the value (also for keys nobody
       subscribed) and notifies the subscribers synchronously, before it returns (the setter too when it
       subscribed); not inside execute (OBC_ERR_WRONG_DOMAIN). shm_get: the current value (borrowed until
       the callback returns); 0 for a key never set. An empty key is refused (OBC_ERR_INVALID_ARG). */
    OBCResult (*shm_subscribe)(OBCCtx *c, uint32_t scope, OBCStr key);
    void (*shm_unsubscribe_all)(OBCCtx *c);
    OBCResult (*shm_set)(OBCCtx *c, uint32_t scope, OBCStr key, OBCStr value);
    obc_bool (*shm_get)(OBCCtx *c, uint32_t scope, OBCStr key, OBCStr *out);
} OBCDataApi;

/* --- SKA§34 particles (ABI 1.22) ---------------------------------------------------------------
   A GEOMETRY or RENDERER_SHADER instance simulates in OBCCallbacks.simulate and publishes a particle set per
   frame; the host draws it on the instance's container as camera-facing or planar quads, instanced, in the
   scene's pipeline (V3: the container's classic material, texture and shader stage; V4: unlit, colour ×
   the set's texture). The set stays drawn until the next publish or clear. */
enum OBCSimFlags {
    OBC_SIM_RESET = 1u << 0,  /* start over first (the scene was loaded or rewound, a reset button, a new
                                 instance): restore the initial state, run the class's own preroll, then
                                 the `steps` */
    OBC_SIM_OFFLINE = 1u << 1 /* offline and test renders: the steps are exact (state(t) = reset + preroll
                                 + round(t · field_rate) steps), deterministic */
};

typedef struct OBCSimStep {
    uint32_t struct_size;
    uint32_t flags;     /* OBCSimFlags */
    uint32_t steps;     /* steps to run, each `dt`: live 0 … 4 (a view drawing slower than the field rate
                           catches up with at most 4 per field, then slows down), offline any count;
                           0 with OBC_SIM_RESET: restart only */
    uint32_t _pad0;
    double dt;          /* seconds per step: 1 / field_rate */
    double field_rate;  /* steps per second (the output's field rate) */
    double time;        /* simulated seconds since the last reset, after these steps */
    uint64_t field;     /* steps since the last reset, after these steps */
} OBCSimStep;

enum OBCParticleSpace {
    OBC_PARTICLES_LOCAL = 0, /* positions in the container's space: the set follows the container */
    OBC_PARTICLES_WORLD = 1  /* positions in world space: later container moves do not move them */
};

enum OBCParticleBillboard {
    OBC_BILLBOARD_PLANE_XY = 0, /* a quad in the space's XY plane (rotation about Z) */
    OBC_BILLBOARD_PLANE_XZ = 1, /* a quad in the space's XZ plane (rotation about Y) */
    OBC_BILLBOARD_CAMERA = 2    /* a quad facing the camera (rotation about the view axis) */
};

enum OBCParticleFlags {
    OBC_PARTICLES_SORT = 1u << 0,          /* drawn back to front (by view depth) */
    OBC_PARTICLES_DEPTH_WRITE = 1u << 1,   /* the quads write depth (the depth test is always on) */
    OBC_PARTICLES_PREMULTIPLIED = 1u << 2, /* V4: the texture's colour is premultiplied by its alpha */
    OBC_PARTICLES_SRGB = 1u << 3           /* V4: the texture is sRGB-encoded (decoded before blending) */
};

typedef struct OBCParticle {   /* 64 bytes */
    float x, y, z;             /* the centre, in the set's space */
    float rotation;            /* radians, counter-clockwise about the quad's normal */
    float width, height;       /* full sizes, in the set's units (the container's or the world's) */
    float random;              /* a per-particle random value 0 … 1 (the stage's particle.x) */
    float life;                /* normalised age 0 (birth) … 1 (death) (particle.y) */
    float r, g, b, a;          /* colour and opacity, 0 … 1, straight alpha; V4 linear, V3 as the classic vertex colour */
    uint32_t tile;             /* atlas tile, row-major from the top-left (tiles_h × tiles_v; taken modulo) */
    float age;                 /* seconds since birth (particle.z) */
    uint32_t index;            /* birth index (the stage's particle.w, modulo 2^24) */
    float _reserved;           /* 0 */
} OBCParticle;

typedef struct OBCParticleSettings {
    uint32_t struct_size;
    uint32_t space;            /* OBCParticleSpace */
    uint32_t billboard;        /* OBCParticleBillboard */
    uint32_t flags;            /* OBCParticleFlags */
    uint32_t tiles_h, tiles_v; /* the texture atlas (0 counts as 1) */
    float alpha_threshold;     /* > 0: fragments whose alpha is below it are discarded (alpha mask) */
    uint32_t _pad0;
    OBCImage image;            /* V4: the texture (ASST.resolve_image of an IMAGE parameter); 0: none (white).
                                  V3 draws the container's own classic texture and ignores it */
} OBCParticleSettings;

#define OBC_PARTICLES_MAX 1048576u

typedef struct OBCParticleApi {
    uint32_t struct_size, version;
    /* A host buffer for the calling instance's next set, room for `capacity` particles (at most
       OBC_PARTICLES_MAX; NULL beyond, or for a kind other than GEOMETRY / RENDERER_SHADER). Valid until
       publish, clear or the end of the callback; its contents are undefined (fill what you publish). */
    OBCParticle *(*begin)(OBCCtx *c, uint32_t capacity);
    /* The first `count` particles of the begun buffer become the set drawn from the next frame on, with
       `s` (copied). OBC_ERR_INVALID_ARG: no buffer begun or count > capacity. */
    OBCResult (*publish)(OBCCtx *c, uint32_t count, const OBCParticleSettings *s);
    void (*clear)(OBCCtx *c);  /* nothing drawn until the next publish */
    /* Asks for OBC_SIM_RESET with the calling instance's next simulate (a Reset button; after a change that
       invalidates the state). */
    void (*request_reset)(OBCCtx *c);
    /* Runs fn(user, begin, end) over [0, count) in chunks of `chunk` (0: one per worker) on the host's
       particle worker pool, the calling thread taking part; returns when all are done. Chunks run
       concurrently and in any order: fn must only touch its own range (plus read-only shared data) and
       must not call the host. Serial when the pool has no worker or when called from inside a chunk.
       Each chunk is fault-guarded: OBC_ERR_GENERIC when one faulted. Allowed in simulate (and any
       callback with a context). */
    OBCResult (*parallel_for)(OBCCtx *c, uint32_t count, uint32_t chunk, void (*fn)(void *user, uint32_t begin, uint32_t end),
                              void *user);
} OBCParticleApi;

/* --- SKA§1 entry points (the only exported symbols) ------------------------------------ */
OBC_PLUGIN_EXPORT uint32_t obc_plugin_abi(void);
OBC_PLUGIN_EXPORT OBCResult obc_plugin_init(const OBCHost *host, const OBCRegistrar *reg);
OBC_PLUGIN_EXPORT void obc_plugin_exit(void);

typedef uint32_t (*OBCPluginAbiFn)(void);
typedef OBCResult (*OBCPluginInitFn)(const OBCHost *host, const OBCRegistrar *reg);
typedef void (*OBCPluginExitFn)(void);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* OBC_PLUGIN_H */
