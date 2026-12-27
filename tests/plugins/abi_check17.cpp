// SKT A1, A2: the C ABI headers and the C++ layer as C++17 without Qt
// (-Wall -Wextra -Werror -pedantic), the layout checked again in C++.
#include <obc/math.hpp>
#include <obc/plugin.hpp>

#include <cstddef>

#include "abi_asserts.h"

static_assert(sizeof(OBCVertex) == 48, "OBCVertex is the renderer's vertex");
static_assert(OBC_ABI_VERSION(OBC_PLUGIN_ABI_MAJOR, OBC_PLUGIN_ABI_MINOR) == 0x10017u, "ABI 1.23");
// ABI 1.1 only appends (SKA§13): the 1.0 callback table is the prefix of the 1.1 one.
static_assert(offsetof(OBCCallbacks, on_data) == 160, "OBCCallbacks of ABI 1.0 ended at 160 bytes");
// ABI 1.2 only appends (SKA§14): TEXT version 1 is the prefix of version 2.
static_assert(offsetof(OBCTextApi, char_count) == 24, "OBCTextApi of ABI 1.1 ended at 24 bytes");
// ABI 1.3 only appends (SKA§15): the 1.2 callback table and SCEN version 2 are prefixes.
static_assert(offsetof(OBCCallbacks, adjust_color) == 176, "OBCCallbacks of ABI 1.2 ended at 176 bytes");
static_assert(offsetof(OBCSceneApi, copy_node) == 280, "OBCSceneApi of ABI 1.2 ended at 280 bytes");
// ABI 1.4 only appends (SKA§16): ANIM version 1 and the 1.2 character record are prefixes.
static_assert(offsetof(OBCAnimApi, wall_clock_ns) == 48, "OBCAnimApi of ABI 1.3 ended at 48 bytes");
static_assert(offsetof(OBCCharFx, shadow) == 152, "OBCCharFx of ABI 1.2 … 1.3 was 152 bytes");
// ABI 1.5 only appends (SKA§17): SCEN version 3 is the prefix of version 4.
static_assert(offsetof(OBCSceneApi, set_box_override) == 312, "OBCSceneApi of ABI 1.3 … 1.4 ended at 312 bytes");
// ABI 1.6 only appends values (SKA§18): the stored shader-uniform kinds and stage template 2.
static_assert(OBC_PARAM_UNIFORM_20 == 20 && OBC_PARAM_UNIFORM_23 == 23 && OBC_PARAM_UNIFORM_25 == 25 && OBC_PARAM_UNIFORM_26 == 26, "uniform kinds");
static_assert(OBC_STAGE_TEMPLATE_VERSION >= 2, "stage template 2");
// ABI 1.18 only appends (SKA§30): stage template 3, the texel hook (no struct changed; GSTG version 2).
static_assert(OBC_STAGE_TEMPLATE_VERSION >= 3, "stage template 3");
// ABI 1.19 only appends (SKA§31): stage template 4, the classic texture units (no struct changed; GSTG version 3).
static_assert(OBC_STAGE_TEMPLATE_VERSION == 5, "stage template 5");
// ABI 1.7 only appends (SKA§19): SCEN version 4 is the prefix of version 5; the stored FILE / DROPDOWN kinds.
static_assert(offsetof(OBCSceneApi, set_texture_override) == 384, "OBCSceneApi of ABI 1.5 … 1.6 ended at 384 bytes");
static_assert(OBC_PARAM_STORED_FILE == 7 && OBC_PARAM_STORED_DROPDOWN == 31 && OBC_PF_INT32_STRICT == 128, "stored kinds 7 / 31");
// ABI 1.8 only appends (SKA§20): OBC_CLASS_OWN_INFO, OBC_PF_INT32_WRAP and DATA version 2 (no struct changed).
static_assert(OBC_CLASS_OWN_INFO == 128 && OBC_PF_INT32_WRAP == 256, "own INFO entry, int32 wrap");
// ABI 1.20 only appends (SKA§32): the class flag OBC_CLASS_STAGE_ALPHA (no struct changed).
static_assert(OBC_CLASS_STAGE_ALPHA == 256, "stage lowers alpha");
// ABI 1.21 only appends (SKA§33): the scene event OBC_EVENT_ADDED (no struct changed).
static_assert(OBC_EVENT_ADDED == 5, "added by a client");
// ABI 1.22 only appends (SKA§34): the 1.21 callback table and SCEN version 11 are prefixes; PRTC is new.
static_assert(offsetof(OBCCallbacks, simulate) == 184, "OBCCallbacks of ABI 1.3 … 1.21 ended at 184 bytes");
static_assert(offsetof(OBCSceneApi, function_instances) == 472, "OBCSceneApi of ABI 1.17 … 1.21 ended at 472 bytes");
static_assert(sizeof(OBCParticle) == 64, "one particle record is 64 bytes");
static_assert(sizeof(OBCSimStep) == 48 && offsetof(OBCParticle, r) == 32 && offsetof(OBCParticle, tile) == 48, "OBCSimStep and the particle record (ParticleSystemCore Instance order)");
// ABI 1.23 only appends (SKA§35): SCEN version 12 is the prefix of version 13 (geometry_outline).
static_assert(offsetof(OBCSceneApi, geometry_outline) == 480, "OBCSceneApi of ABI 1.22 ended at 480 bytes");
// ABI 1.9 only appends (SKA§21): SCEN version 5 is the prefix of version 6 (set_image_property).
static_assert(offsetof(OBCSceneApi, set_image_property) == 408, "OBCSceneApi of ABI 1.7 … 1.8 ended at 408 bytes");
// ABI 1.10 only appends (SKA§22): SCEN version 6 is the prefix of version 7 (location), CMND version 1 of version 2.
static_assert(offsetof(OBCSceneApi, location) == 416, "OBCSceneApi of ABI 1.9 ended at 416 bytes");
// ABI 1.11 only appends (SKA§23): SCEN version 7 is the prefix of version 8 (instance_location).
static_assert(offsetof(OBCSceneApi, instance_location) == 424, "OBCSceneApi of ABI 1.10 ended at 424 bytes");
static_assert(offsetof(OBCCommandApi, report_error) == 24, "OBCCommandApi of ABI 1.0 … 1.9 ended at 24 bytes");
// ABI 1.12 only appends (SKA§24): DATA version 2 is the prefix of version 3 (register_field, unregister_field).
static_assert(offsetof(OBCDataApi, register_field) == 56, "OBCDataApi of ABI 1.8 … 1.11 ended at 56 bytes");
static_assert(OBC_DATA_STRUCTURE == 2, "structure registration flag");
// ABI 1.13 only appends (SKA§25): PARM version 1 is the prefix of version 2 (param_type).
static_assert(offsetof(OBCParamApi, param_type) == 96, "OBCParamApi of ABI 1.0 … 1.12 ended at 96 bytes");
// ABI 1.14 only appends (SKA§26): SCEN version 8 is the prefix of version 9 (create_node, set_classic_text).
static_assert(offsetof(OBCSceneApi, create_node) == 432, "OBCSceneApi of ABI 1.11 … 1.13 ended at 432 bytes");
static_assert(OBC_PARAM_STORED_FONT == 14, "stored FONT kind 14");
// ABI 1.15 only appends (SKA§27): DATA version 3 is the prefix of version 4 (the shared-memory maps).
static_assert(offsetof(OBCDataApi, shm_subscribe) == 72, "OBCDataApi of ABI 1.12 … 1.14 ended at 72 bytes");
static_assert(OBC_DATA_SHARED_MEMORY == 4 && OBC_SHM_DISTRIBUTED == 2, "shared-memory flag and scopes");

namespace {
// A class through the C++ layer: the detection idiom fills only what it defines.
class Probe
{
public:
    static obc::ClassSpec spec() { return {}; }
    static const obc::ParamList &params()
    {
        static const obc::ParamList p{obc::floatParam("speed", "Speed", 90, -3600, 3600)};
        return p;
    }
    OBCResult execute(obc::Context &) { return OBC_OK; }
};
} // namespace

int obc_abi_check_cpp17();
int obc_abi_check_cpp17()
{
    const OBCCallbacks &cb = obc::callbacksOf<Probe>();
    return (cb.execute != nullptr && cb.on_load == nullptr && cb.build_geometry == nullptr) ? 1 : 0;
}
