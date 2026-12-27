// OBC Plugin SDK: the header-only C++ layer (specs/plugins/sdk/api.md SKA§12).
//
// Compiled into the module, never ABI: classes with typed parameter access, a
// CRTP base that fills the callback table with thunks for the members a class
// defines, an exception barrier around every callback, and OBC_PLUGIN_MODULE(),
// which defines the three entry points. C++17, no Qt, no RTTI needed.
#pragma once

#include "plugin.h"
#include "plugin_gpu.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <exception>
#include <initializer_list>
#include <new>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace obc {

// --- strings ---------------------------------------------------------------------------------

inline OBCStr str(std::string_view s) { return OBCStr{s.data(), s.size()}; }
inline std::string_view view(OBCStr s) { return s.ptr ? std::string_view(s.ptr, s.len) : std::string_view(); }

// --- the host tables -------------------------------------------------------------------------

class Host
{
public:
    static Host &get()
    {
        static Host h;
        return h;
    }

    // Queries every table this layer uses; false when a required one is missing.
    bool init(const OBCHost *host)
    {
        m_host = host;
        auto q = [host](uint32_t id) { return host->query(id, 1); };
        m_core = static_cast<const OBCCoreApi *>(q(OBC_IFACE_CORE));
        m_params = static_cast<const OBCParamApi *>(q(OBC_IFACE_PARM));
        m_scene = static_cast<const OBCSceneApi *>(q(OBC_IFACE_SCEN));
        m_geom = static_cast<const OBCGeomApi *>(q(OBC_IFACE_GEOM));
        m_text = static_cast<const OBCTextApi *>(q(OBC_IFACE_TEXT));
        m_assets = static_cast<const OBCAssetApi *>(q(OBC_IFACE_ASST));
        m_anim = static_cast<const OBCAnimApi *>(q(OBC_IFACE_ANIM));
        m_commands = static_cast<const OBCCommandApi *>(q(OBC_IFACE_CMND));
        m_stage = static_cast<const OBCGpuStageApi *>(q(OBC_IFACE_GPU_STAGE));
        m_data = static_cast<const OBCDataApi *>(q(OBC_IFACE_DATA));
        m_particles = static_cast<const OBCParticleApi *>(q(OBC_IFACE_PRTC));
        return m_core && m_params && m_scene && m_geom;
    }

    const OBCHost *host() const { return m_host; }
    const OBCCoreApi &core() const { return *m_core; }
    const OBCParamApi &params() const { return *m_params; }
    const OBCSceneApi &scene() const { return *m_scene; }
    const OBCGeomApi &geom() const { return *m_geom; }
    const OBCTextApi *text() const { return m_text; }
    const OBCAssetApi *assets() const { return m_assets; }
    const OBCAnimApi *anim() const { return m_anim; }
    const OBCCommandApi *commands() const { return m_commands; }
    const OBCGpuStageApi *stage() const { return m_stage; }
    const OBCDataApi *data() const { return m_data; } // ABI 1.1; null on a 1.0 host
    const OBCParticleApi *particles() const { return m_particles; } // ABI 1.22; null on an older host

private:
    const OBCHost *m_host = nullptr;
    const OBCCoreApi *m_core = nullptr;
    const OBCParamApi *m_params = nullptr;
    const OBCSceneApi *m_scene = nullptr;
    const OBCGeomApi *m_geom = nullptr;
    const OBCTextApi *m_text = nullptr;
    const OBCAssetApi *m_assets = nullptr;
    const OBCAnimApi *m_anim = nullptr;
    const OBCCommandApi *m_commands = nullptr;
    const OBCGpuStageApi *m_stage = nullptr;
    const OBCDataApi *m_data = nullptr;
    const OBCParticleApi *m_particles = nullptr;
};

// --- class and parameter specifications ---------------------------------------------------

struct ClassSpec {
    uint32_t kind = OBC_KIND_CONTAINER_FUNCTION;
    const char *name = "";
    const char *displayName = "";
    const char *folder = "";
    const char *icon = "";
    uint32_t flags = 0;
    uint32_t enginesListed = 0;
    uint32_t enginesEffective = 0;
    uint32_t version = OBC_VERSION(1, 0, 0);
    const char *info = "";
    const char *stage = ""; // bundle-relative stage source (shader kind)
};

// One parameter; strings must have static storage (literals).
struct Param {
    OBCParamDesc d{};
    std::vector<OBCStr> items;

    Param(uint32_t type, const char *name, const char *label)
    {
        d.struct_size = sizeof(OBCParamDesc);
        d.type = type;
        d.name = str(name);
        d.label = str(label);
    }
    Param &range(double def, double min, double max)
    {
        d.def = def;
        d.min = min;
        d.max = max;
        return *this;
    }
    Param &flags(uint32_t f)
    {
        d.flags |= f;
        return *this;
    }
    Param &text(const char *def)
    {
        d.def_text = str(def);
        return *this;
    }
    Param &size(int32_t width, int32_t height = 0)
    {
        d.width = width;
        d.height = height;
        return *this;
    }
    Param &maxLength(int32_t n)
    {
        d.max_length = n;
        return *this;
    }
    Param &charset(const char *c)
    {
        d.charset = str(c);
        return *this;
    }
    Param &color(float r, float g, float b, float a)
    {
        d.def_color = OBCColor{r, g, b, a};
        return *this;
    }
    Param &options(std::initializer_list<const char *> labels)
    {
        for (const char *l : labels)
            items.push_back(str(l));
        return *this;
    }
    Param &descriptor(const char *exact)
    {
        d.descriptor_override = str(exact);
        return *this;
    }
};

inline Param floatParam(const char *name, const char *label, double def, double min, double max)
{
    return Param(OBC_PARAM_FLOAT, name, label).range(def, min, max);
}
inline Param intParam(const char *name, const char *label, double def, double min, double max)
{
    return Param(OBC_PARAM_INT, name, label).range(def, min, max);
}
inline Param boolParam(const char *name, const char *label, bool def)
{
    return Param(OBC_PARAM_BOOL, name, label).range(def ? 1 : 0, 0, 1);
}
inline Param radioParam(const char *name, const char *label, int def, std::initializer_list<const char *> items)
{
    return Param(OBC_PARAM_RADIO, name, label).range(def, 0, 0).options(items);
}
inline Param colorParam(const char *name, const char *label, float r = 1, float g = 1, float b = 1, float a = 1)
{
    return Param(OBC_PARAM_COLOR, name, label).color(r, g, b, a);
}
inline Param stringParam(const char *name, const char *label, const char *def, int32_t width, int32_t maxLength, const char *charset = "")
{
    return Param(OBC_PARAM_STRING, name, label).text(def).size(width).maxLength(maxLength).charset(charset);
}
inline Param textParam(const char *name, const char *label, const char *def, int32_t width, int32_t height)
{
    return Param(OBC_PARAM_TEXT, name, label).text(def).size(width, height);
}
// ABI 1.7 (PB4H§0): FILE (stored 7, `0629`): the default value is the engine's default directory;
// the descriptor prints `"" "<directory>" "<filter>"`.
inline Param fileParam(const char *name, const char *label, const char *defaultDirectory, const char *filter)
{
    Param p(OBC_PARAM_STORED_FILE, name, label);
    p.d.filter = str(filter);
    return p.text(defaultDirectory);
}
// ABI 1.7: DROPDOWN (stored 31, `062D` index), clamped to its items like RADIO.
inline Param dropdownParam(const char *name, const char *label, int def, int32_t width, int32_t height, std::initializer_list<const char *> items)
{
    return Param(OBC_PARAM_STORED_DROPDOWN, name, label).range(def, 0, 0).size(width, height).options(items);
}
inline Param sliderParam(const char *name, const char *label, double def, double min, double max, int32_t width)
{
    return Param(OBC_PARAM_SLIDER_FLOAT, name, label).range(def, min, max).size(width);
}
inline Param containerParam(const char *name, const char *label) { return Param(OBC_PARAM_CONTAINER, name, label).text(""); }
// ABI 1.14 (PB4M§14): a FONT parameter stored as kind 14 (a font asset reference, "" = none).
inline Param fontParam(const char *name, const char *label) { return Param(OBC_PARAM_STORED_FONT, name, label).text(""); }
inline Param imageParam(const char *name, const char *label) { return Param(OBC_PARAM_IMAGE, name, label).text(""); }
inline Param buttonParam(const char *name, const char *label) { return Param(OBC_PARAM_PUSHBUTTON, name, label); }
inline Param infoParam(const char *name, const char *label) { return Param(OBC_PARAM_INFO, name, label); }
// A shader uniform the original stores by name and type only (kinds 18/19/21/22).
inline Param uniformParam(uint32_t code, const char *name)
{
    return Param(code, name, name).flags(OBC_PF_NOT_STORED | OBC_PF_NOT_IN_DESCRIPTOR | OBC_PF_HIDDEN);
}

// The declaration list of a class, kept for the life of the module.
class ParamList
{
public:
    ParamList() = default;
    ParamList(std::initializer_list<Param> params) : m_params(params) { finish(); }
    void append(Param p)
    {
        m_params.push_back(std::move(p));
        finish();
    }
    const OBCParamDesc *data() const { return m_descs.data(); }
    uint32_t size() const { return uint32_t(m_descs.size()); }

private:
    void finish()
    {
        m_descs.clear();
        for (Param &p : m_params) {
            p.d.items = p.items.empty() ? nullptr : p.items.data();
            p.d.item_count = uint32_t(p.items.size());
            m_descs.push_back(p.d);
        }
    }
    std::vector<Param> m_params;
    std::vector<OBCParamDesc> m_descs;
};

// --- values ---------------------------------------------------------------------------------

class Params
{
public:
    explicit Params(const OBCParamBlock *b) : m_b(b) {}
    const OBCParamBlock *block() const { return m_b; }
    bool valid() const { return m_b != nullptr; }
    uint32_t count() const { return m_b ? m_b->count : 0; }
    double f(uint32_t i) const { return m_b->values[i].f; }
    long i(uint32_t i) const { return std::lround(m_b->values[i].f); }
    bool b(uint32_t i) const { return m_b->values[i].f != 0; }
    OBCColor color(uint32_t i) const { return m_b->values[i].color; }
    std::string_view str(uint32_t i) const
    {
        const OBCValue &v = m_b->values[i];
        return v.s.ptr ? std::string_view(v.s.ptr, v.s.len) : std::string_view();
    }
    OBCNode node(uint32_t i) const { return m_b->nodes ? m_b->nodes[i] : OBCNode{0}; }
    bool changed(uint32_t i) const { return m_b->changed && (m_b->changed[i / 64] >> (i % 64)) & 1u; }
    uint64_t revision() const { return m_b->revision; }

private:
    const OBCParamBlock *m_b;
};

// --- geometry -------------------------------------------------------------------------------

class MeshBuilder
{
public:
    explicit MeshBuilder(OBCMeshBuilder *b) : m_b(b), m_g(&Host::get().geom()) {}
    void reserve(uint32_t vertices, uint32_t primitives) { m_g->reserve(m_b, vertices, primitives); }
    void begin(uint32_t type) { m_g->begin(m_b, type); }
    uint32_t add(const OBCVertex &v) { return m_g->add(m_b, &v); }
    void end() { m_g->end(m_b); }
    void setFlags(uint32_t flags) { m_g->set_flags(m_b, flags); }
    void setNote(std::string_view note) { m_g->set_note(m_b, obc::str(note)); }
    uint32_t vertexCount() const { return m_g->vertex_count(m_b); }
    OBCVertex *vertexAt(uint32_t i) { return m_g->vertex_at(m_b, i); }
    // Odd-even triangulation of a closed polygon (x, y pairs); three points per triangle.
    const double *triangulate(const double *xy, uint32_t points, uint32_t *outPoints)
    {
        return m_g->triangulate(m_b, xy, points, outPoints);
    }
    OBCMeshBuilder *raw() const { return m_b; }

private:
    OBCMeshBuilder *m_b;
    const OBCGeomApi *m_g;
};

// --- the callback context ---------------------------------------------------------------

class Context
{
public:
    explicit Context(OBCCtx *c) : m_c(c), m_h(Host::get()) {}
    OBCCtx *raw() const { return m_c; }

    OBCNode self() const { return m_h.core().self_node(m_c); }
    OBCInstance instance() const { return m_h.core().self_instance(m_c); }
    Params params() const { return Params(m_h.params().block(m_c)); }
    uint32_t renderEngine() const { return m_h.core().render_engine(m_c); }

    // Scene reads (recorded inside execute: one host call per read, SKA§6.3).
    OBCTransform transform(OBCNode n, uint32_t fields) const
    {
        OBCTransform t{};
        t.struct_size = sizeof t;
        m_h.scene().get_transform(m_c, n, fields, &t);
        return t;
    }
    OBCVec3 position(OBCNode n) const { return transform(n, OBC_TF_POSITION).position; }
    OBCVec3 rotation(OBCNode n) const { return transform(n, OBC_TF_ROTATION).rotation; }
    OBCVec3 scaling(OBCNode n) const { return transform(n, OBC_TF_SCALING).scaling; }
    OBCVec3 center(OBCNode n) const { return transform(n, OBC_TF_CENTER).center; }
    bool active(OBCNode n) const { return m_h.scene().get_active(m_c, n) != 0; }
    OBCBox box(OBCNode n, OBCNode exclude = OBCNode{0}) const { return m_h.scene().box(m_c, n, exclude); }
    OBCBox geometryBox(OBCNode n) const { return m_h.scene().geometry_box(m_c, n); }
    bool hasText(OBCNode n) const { return m_h.scene().has_text(m_c, n) != 0; }
    std::string_view text(OBCNode n) const { return view(m_h.scene().text(m_c, n)); }
    OBCGeometryInfo geometryInfo(OBCNode n) const
    {
        OBCGeometryInfo g{};
        g.struct_size = sizeof g;
        m_h.scene().geometry_info(m_c, n, &g);
        return g;
    }
    Params geometryParams(OBCNode n) const { return Params(m_h.scene().geometry_params(m_c, n)); }
    double geometryParam(OBCNode n, std::string_view name, double fallback) const
    {
        return m_h.scene().geometry_param(m_c, n, obc::str(name), fallback);
    }
    OBCNode containerParam(uint32_t index) const { return m_h.scene().container_param(m_c, index); }
    OBCNode findByName(std::string_view name) const { return m_h.scene().find_by_name(m_c, obc::str(name)); }
    OBCNode findByPath(std::string_view path) const { return m_h.scene().find_by_path(m_c, obc::str(path)); }

    // Navigation (not recorded).
    OBCNode parent(OBCNode n) const { return m_h.scene().parent(m_c, n); }
    uint32_t childCount(OBCNode n) const { return m_h.scene().child_count(m_c, n); }
    OBCNode child(OBCNode n, uint32_t i) const { return m_h.scene().child(m_c, n, i); }
    uint32_t index(OBCNode n) const { return m_h.scene().index(m_c, n); }
    uint32_t siblingCount(OBCNode n) const { return m_h.scene().sibling_count(m_c, n); }
    OBCNode sibling(OBCNode n, uint32_t i) const { return m_h.scene().sibling(m_c, n, i); }

    // Writes (deferred inside execute).
    void setTransform(OBCNode n, uint32_t fields, const OBCTransform &t) const { m_h.scene().set_transform(m_c, n, fields, &t); }
    void setPosition(OBCNode n, const OBCVec3 &v) const
    {
        OBCTransform t{};
        t.struct_size = sizeof t;
        t.position = v;
        setTransform(n, OBC_TF_POSITION, t);
    }
    void setRotation(OBCNode n, const OBCVec3 &v) const
    {
        OBCTransform t{};
        t.struct_size = sizeof t;
        t.rotation = v;
        setTransform(n, OBC_TF_ROTATION, t);
    }
    void setScaling(OBCNode n, const OBCVec3 &v) const
    {
        OBCTransform t{};
        t.struct_size = sizeof t;
        t.scaling = v;
        setTransform(n, OBC_TF_SCALING, t);
    }
    void setActive(OBCNode n, bool on) const { m_h.scene().set_active(m_c, n, on ? 1 : 0); }
    void setText(OBCNode n, std::string_view text) const { m_h.scene().set_text(m_c, n, obc::str(text)); }
    // SCEN v2 (ABI 1.1): a sibling move (not inside execute); OBC_ERR_NOT_AVAILABLE on an older host.
    OBCResult moveSibling(OBCNode n, uint32_t newIndex) const
    {
        const OBCSceneApi &s = m_h.scene();
        if (s.version < 2 || s.struct_size < offsetof(OBCSceneApi, move_sibling) + sizeof(s.move_sibling))
            return OBC_ERR_NOT_AVAILABLE;
        return s.move_sibling(m_c, n, newIndex);
    }
    // SCEN v2 (ABI 1.1): a display-only text; false on an older host.
    bool setTextOverride(OBCNode n, std::string_view text, bool on = true) const
    {
        const OBCSceneApi &s = m_h.scene();
        if (s.version < 2 || s.struct_size < offsetof(OBCSceneApi, set_text_override) + sizeof(s.set_text_override))
            return false;
        s.set_text_override(m_c, n, obc::str(text), on ? 1 : 0);
        return true;
    }
    void setGeometryParam(OBCNode n, std::string_view name, double v) const
    {
        m_h.scene().set_geometry_param(m_c, n, obc::str(name), v);
    }
    // SCEN v3 (ABI 1.3): tree edits of the evaluated scene (not inside execute); a null handle /
    // OBC_ERR_NOT_AVAILABLE on an older host.
    bool hasTreeEdits() const
    {
        const OBCSceneApi &s = m_h.scene();
        return s.version >= 3 && s.struct_size >= offsetof(OBCSceneApi, add_function) + sizeof(s.add_function);
    }
    OBCNode copyNode(OBCNode src, OBCNode parent, uint32_t index) const
    {
        return hasTreeEdits() ? m_h.scene().copy_node(m_c, src, parent, index) : OBCNode{0};
    }
    OBCResult removeNode(OBCNode n) const { return hasTreeEdits() ? m_h.scene().remove_node(m_c, n) : OBC_ERR_NOT_AVAILABLE; }
    OBCResult setName(OBCNode n, std::string_view name) const
    {
        return hasTreeEdits() ? m_h.scene().set_name(m_c, n, obc::str(name)) : OBC_ERR_NOT_AVAILABLE;
    }
    OBCInstance addFunction(OBCNode n, std::string_view cls) const
    {
        return hasTreeEdits() ? m_h.scene().add_function(m_c, n, obc::str(cls)) : OBCInstance{0};
    }
    // SCEN v4 (ABI 1.5, SKA§17): container-tool services; false / OBC_ERR_NOT_AVAILABLE on an older host.
    bool hasToolServices() const
    {
        const OBCSceneApi &s = m_h.scene();
        return s.version >= 4 && s.struct_size >= offsetof(OBCSceneApi, remove_function) + sizeof(s.remove_function);
    }
    void setRotationOrder(OBCNode n, uint32_t order) const
    {
        OBCTransform t{};
        t.struct_size = sizeof t;
        t.rotation_order = order;
        setTransform(n, OBC_TF_ROTATION_ORDER, t);
    }
    OBCResult setBoxOverride(OBCNode n, const OBCBox *box) const
    {
        return hasToolServices() ? m_h.scene().set_box_override(m_c, n, box) : OBC_ERR_NOT_AVAILABLE;
    }
    bool camera(OBCCameraInfo *out) const
    {
        if (!hasToolServices())
            return false;
        *out = OBCCameraInfo{};
        out->struct_size = sizeof(OBCCameraInfo);
        return m_h.scene().camera(m_c, out) == OBC_OK;
    }
    bool hasMaterial(OBCNode n) const { return hasToolServices() && m_h.scene().has_material(m_c, n) != 0; }
    OBCResult setMaterial(OBCNode n, const OBCMaterial *m) const
    {
        return hasToolServices() ? m_h.scene().set_material(m_c, n, m) : OBC_ERR_NOT_AVAILABLE;
    }
    bool hasAnimation(OBCNode n) const { return hasToolServices() && m_h.scene().has_animation(m_c, n) != 0; }
    OBCResult setTimeOffset(OBCNode n, double seconds) const
    {
        return hasToolServices() ? m_h.scene().set_time_offset(m_c, n, seconds) : OBC_ERR_NOT_AVAILABLE;
    }
    OBCResult setPathAnimation(OBCNode n, const OBCPathAnimation *a) const
    {
        return hasToolServices() ? m_h.scene().set_path_animation(m_c, n, a) : OBC_ERR_NOT_AVAILABLE;
    }
    OBCResult removeFunction(OBCInstance i) const
    {
        return hasToolServices() ? m_h.scene().remove_function(m_c, i) : OBC_ERR_NOT_AVAILABLE;
    }
    // SCEN v5 (ABI 1.7, SKA§19): texture services; false / OBC_ERR_NOT_AVAILABLE on an older host.
    bool hasTextureServices() const
    {
        const OBCSceneApi &s = m_h.scene();
        return s.version >= 5 && s.struct_size >= offsetof(OBCSceneApi, set_scene_background) + sizeof(s.set_scene_background);
    }
    OBCResult setTextureOverride(OBCNode n, const OBCTextureOverride *o) const
    {
        return hasTextureServices() ? m_h.scene().set_texture_override(m_c, n, o) : OBC_ERR_NOT_AVAILABLE;
    }
    bool textureState(OBCNode n, OBCTextureState *out) const
    {
        *out = OBCTextureState{};
        out->struct_size = sizeof(OBCTextureState);
        return hasTextureServices() && m_h.scene().texture_state(m_c, n, out) == OBC_OK;
    }
    // SCEN version 6 (ABI 1.9, SKA§21): an image property of n's container built-ins.
    bool hasImageProperties() const
    {
        const OBCSceneApi &s = m_h.scene();
        return s.version >= 6 && s.struct_size >= offsetof(OBCSceneApi, set_image_property) + sizeof(s.set_image_property);
    }
    OBCResult setImageProperty(OBCNode n, std::string_view property, std::string_view imageReference) const
    {
        return hasImageProperties() ? m_h.scene().set_image_property(m_c, n, obc::str(property), obc::str(imageReference)) : OBC_ERR_NOT_AVAILABLE;
    }
    // SCEN version 7 (ABI 1.10, SKA§22): n's command-language location ("#<handle>"); "" on an older host.
    bool hasLocations() const
    {
        const OBCSceneApi &s = m_h.scene();
        return s.version >= 7 && s.struct_size >= offsetof(OBCSceneApi, location) + sizeof(s.location);
    }
    std::string_view location(OBCNode n) const { return hasLocations() ? view(m_h.scene().location(m_c, n)) : std::string_view(); }
    // SCEN version 8 (ABI 1.11, SKA§23): a function instance's command-language location ("#<handle>");
    // "" on an older host or without an interpreter.
    bool hasInstanceLocations() const
    {
        const OBCSceneApi &s = m_h.scene();
        return s.version >= 8 && s.struct_size >= offsetof(OBCSceneApi, instance_location) + sizeof(s.instance_location);
    }
    std::string_view instanceLocation(OBCInstance i) const
    {
        return hasInstanceLocations() ? view(m_h.scene().instance_location(m_c, i)) : std::string_view();
    }
    // SCEN version 9 (ABI 1.14, SKA§26): containers a plugin makes (not inside execute); a null
    // handle / OBC_ERR_NOT_AVAILABLE on an older host.
    bool hasNodeCreation() const
    {
        const OBCSceneApi &s = m_h.scene();
        return s.version >= 9 && s.struct_size >= offsetof(OBCSceneApi, set_classic_text) + sizeof(s.set_classic_text);
    }
    OBCNode createNode(OBCNode parent, uint32_t index, std::string_view name) const
    {
        return hasNodeCreation() ? m_h.scene().create_node(m_c, parent, index, obc::str(name)) : OBCNode{0};
    }
    OBCResult setClassicText(OBCNode n, std::string_view text, std::string_view font = {}) const
    {
        return hasNodeCreation() ? m_h.scene().set_classic_text(m_c, n, obc::str(text), obc::str(font)) : OBC_ERR_NOT_AVAILABLE;
    }
    // SCEN version 10 (ABI 1.16, SKA§28): the bone matrices of a skinned mesh; false on an older host.
    bool setSkin(OBCNode n, const float *matrices, uint32_t bones) const
    {
        const OBCSceneApi &s = m_h.scene();
        if (s.version < 10 || s.struct_size < offsetof(OBCSceneApi, set_skin) + sizeof(s.set_skin))
            return false;
        s.set_skin(m_c, n, matrices, bones);
        return true;
    }
    OBCResult worldMatrix(OBCNode n, OBCMat4 *out) const { return m_h.scene().world_matrix(m_c, n, out); }
    // SCEN version 11 (ABI 1.17, SKA§29): the output frame's width / height (16:9 on an older host).
    double frameAspect() const
    {
        const OBCSceneApi &s = m_h.scene();
        if (s.version < 11 || s.struct_size < offsetof(OBCSceneApi, frame_aspect) + sizeof(s.frame_aspect))
            return 16.0 / 9.0;
        return s.frame_aspect(m_c);
    }
    // Where a world point appears in the output frame: x from the left, y from the top, as fractions
    // of the frame; false behind a perspective camera or on an older host.
    bool framePosition(const OBCVec3 &world, double *xy) const
    {
        const OBCSceneApi &s = m_h.scene();
        if (s.version < 11 || s.struct_size < offsetof(OBCSceneApi, frame_position) + sizeof(s.frame_position))
            return false;
        return s.frame_position(m_c, &world, xy) == OBC_OK;
    }
    // SCEN version 12 (ABI 1.22, SKA§34.3): the container-function instances of a class in the whole
    // scene, in tree order (empty on an older host).
    std::vector<OBCInstance> functionInstances(std::string_view className) const
    {
        const OBCSceneApi &s = m_h.scene();
        std::vector<OBCInstance> out;
        if (s.version < 12 || s.struct_size < offsetof(OBCSceneApi, function_instances) + sizeof(s.function_instances))
            return out;
        const uint32_t n = s.function_instances(m_c, obc::str(className), nullptr, 0);
        out.resize(n);
        if (n)
            out.resize(s.function_instances(m_c, obc::str(className), out.data(), n) < n ? 0 : n);
        return out;
    }
    // SCEN version 13 (ABI 1.23, SKA§35): the boundary edges of n's mesh in its object space, two points
    // per segment; false on an older host (the vector is then empty).
    bool geometryOutline(OBCNode n, std::vector<OBCVec3> *points) const
    {
        const OBCSceneApi &s = m_h.scene();
        points->clear();
        if (s.version < 13 || s.struct_size < offsetof(OBCSceneApi, geometry_outline) + sizeof(s.geometry_outline))
            return false;
        const uint32_t n2 = s.geometry_outline(m_c, n, nullptr, 0);
        points->resize(size_t(n2) * 2);
        if (n2 && s.geometry_outline(m_c, n, points->data(), n2) < n2)
            points->clear();
        return true;
    }
    // PRTC (ABI 1.22, SKA§34.1): the calling instance's particle set. begin() is null on an older host.
    OBCParticle *beginParticles(uint32_t capacity) const
    {
        const OBCParticleApi *p = m_h.particles();
        return p ? p->begin(m_c, capacity) : nullptr;
    }
    OBCResult publishParticles(uint32_t count, const OBCParticleSettings &settings) const
    {
        const OBCParticleApi *p = m_h.particles();
        return p ? p->publish(m_c, count, &settings) : OBC_ERR_NOT_AVAILABLE;
    }
    void clearParticles() const
    {
        if (const OBCParticleApi *p = m_h.particles())
            p->clear(m_c);
    }
    // Asks for OBC_SIM_RESET with the next simulate (a Reset button).
    void requestReset() const
    {
        if (const OBCParticleApi *p = m_h.particles())
            p->request_reset(m_c);
    }
    // PRTC.parallel_for: f(begin, end) over [0, count) on the host's worker pool (serial on a host without it).
    template<typename F> OBCResult parallelFor(uint32_t count, uint32_t chunk, F &&f) const
    {
        auto thunk = [](void *user, uint32_t b, uint32_t e) { (*static_cast<std::remove_reference_t<F> *>(user))(b, e); };
        if (const OBCParticleApi *p = m_h.particles(); p && p->parallel_for)
            return p->parallel_for(m_c, count, chunk, thunk, &f);
        if (count)
            f(uint32_t(0), count);
        return OBC_OK;
    }
    // PARM version 3 (ABI 1.17, SKA§29): the number a scene save writes for an own parameter in
    // place of its current value; false on an older host.
    bool setSavedNumber(uint32_t index, double v, bool on = true) const
    {
        const OBCParamApi &p = m_h.params();
        if (p.version < 3 || p.struct_size < offsetof(OBCParamApi, set_saved_number) + sizeof(p.set_saved_number))
            return false;
        return p.set_saved_number(m_c, index, v, on ? 1 : 0) == OBC_OK;
    }
    OBCResult setSceneBackground(std::string_view imageReference, bool key) const
    {
        return hasTextureServices() ? m_h.scene().set_scene_background(m_c, obc::str(imageReference), key ? 1 : 0) : OBC_ERR_NOT_AVAILABLE;
    }
    // n's path animation into the vectors (points, (time, percent) pairs); false when it has none.
    bool pathAnimation(OBCNode n, std::vector<OBCVec3> *points, std::vector<double> *keys, uint32_t *spline = nullptr) const
    {
        if (!hasToolServices())
            return false;
        OBCPathAnimation a{};
        a.struct_size = sizeof a;
        if (m_h.scene().path_animation(m_c, n, &a, 0) != OBC_OK)
            return false;
        points->assign(a.point_count, OBCVec3{0, 0, 0});
        keys->assign(size_t(a.key_count) * 2, 0.0);
        const uint32_t cap = std::max(a.point_count, a.key_count);
        a.points = points->data();
        a.keys = keys->data();
        if (m_h.scene().path_animation(m_c, n, &a, cap) != OBC_OK)
            return false;
        if (spline)
            *spline = a.spline;
        return true;
    }
    // A parameter of the running instance.
    OBCResult setParam(uint32_t index, double v) const { return m_h.params().set_number(m_c, instance(), index, v); }
    OBCResult setParamText(uint32_t index, std::string_view v) const
    {
        return m_h.params().set_text(m_c, instance(), index, obc::str(v));
    }
    OBCResult postCommand(std::string_view command) const
    {
        return m_h.commands() ? m_h.commands()->post_command(m_c, obc::str(command)) : OBC_ERR_NOT_AVAILABLE;
    }
    // CMND.execute_command (SKA§9.2): the reply in *reply; OBC_ERR_WRONG_DOMAIN where the host runs
    // no interpreter (draw-only hosts, inside execute), OBC_ERR_NOT_AVAILABLE without CMND.
    OBCResult executeCommand(std::string_view command, std::string *reply) const
    {
        reply->clear();
        if (!m_h.commands())
            return OBC_ERR_NOT_AVAILABLE;
        char local[512];
        OBCReplyBuf b{sizeof(OBCReplyBuf), 0, local, sizeof local, 0};
        OBCResult r = m_h.commands()->execute_command(m_c, obc::str(command), &b);
        if (r == OBC_ERR_TRUNCATED) {
            // Executed once: the same command again answers the kept reply (SKA§9.2).
            std::string big(b.length, '\0');
            OBCReplyBuf b2{sizeof(OBCReplyBuf), 0, big.data(), big.size(), 0};
            r = m_h.commands()->execute_command(m_c, obc::str(command), &b2);
            if (r == OBC_OK)
                *reply = std::move(big);
            reply->resize(b2.length < reply->size() ? b2.length : reply->size());
            return r;
        }
        if (r == OBC_OK)
            reply->assign(local, b.length);
        return r;
    }
    // CMND version 2 (ABI 1.10, SKA§22): the error of the parameter change being handled.
    bool hasErrorReports() const
    {
        const OBCCommandApi *c = m_h.commands();
        return c && c->version >= 2 && c->struct_size >= offsetof(OBCCommandApi, report_error) + sizeof(c->report_error);
    }
    void reportError(std::string_view message) const
    {
        if (hasErrorReports())
            m_h.commands()->report_error(m_c, obc::str(message));
    }

    // Other instances (SKA§5, §6).
    OBCInstance functionInstance(OBCNode n, std::string_view cls) const { return m_h.scene().function_instance(m_c, n, obc::str(cls)); }
    Params paramsOf(OBCInstance other) const { return Params(m_h.params().block_of(m_c, other)); }
    OBCNode owner(OBCInstance i) const { return m_h.scene().owner(m_c, i); }
    std::string_view name(OBCNode n) const { return view(m_h.scene().name(m_c, n)); }
    OBCResult setParamOf(OBCInstance other, uint32_t index, double v) const { return m_h.params().set_number(m_c, other, index, v); }
    OBCResult setParamTextOf(OBCInstance other, uint32_t index, std::string_view v) const
    {
        return m_h.params().set_text(m_c, other, index, obc::str(v));
    }

    // The scene's data fields (ABI 1.1, SKA§13); OBC_ERR_NOT_AVAILABLE on an older host.
    bool hasData() const { return m_h.data() != nullptr; }
    OBCResult subscribe(std::string_view field) const
    {
        return m_h.data() ? m_h.data()->subscribe(m_c, obc::str(field)) : OBC_ERR_NOT_AVAILABLE;
    }
    void unsubscribeAll() const
    {
        if (m_h.data())
            m_h.data()->unsubscribe_all(m_c);
    }
    int32_t assign(std::string_view assignments) const
    {
        return m_h.data() ? m_h.data()->assign(m_c, obc::str(assignments)) : OBC_ERR_NOT_AVAILABLE;
    }
    OBCResult setField(std::string_view field, std::string_view value) const
    {
        return m_h.data() ? m_h.data()->set_field(m_c, obc::str(field), obc::str(value)) : OBC_ERR_NOT_AVAILABLE;
    }
    bool field(std::string_view field, std::string_view *out) const
    {
        OBCStr v{nullptr, 0};
        if (!m_h.data() || !m_h.data()->get_field(m_c, obc::str(field), &v))
            return false;
        *out = view(v);
        return true;
    }
    void clearFields() const
    {
        if (m_h.data())
            m_h.data()->clear(m_c);
    }
    // PARM: a class by kind and name, a parameter index by name (-1 if not declared).
    OBCClass findClass(uint32_t kind, std::string_view name) const { return m_h.params().find_class(m_c, kind, obc::str(name)); }
    int32_t paramIndex(OBCClass cls, std::string_view name) const { return m_h.params().param_index(cls, obc::str(name)); }
    // PARM version 2 (ABI 1.13, SKA§25): a parameter's OBCParamType; 0 on an older host.
    bool hasParamTypes() const
    {
        const OBCParamApi &p = m_h.params();
        return p.version >= 2 && p.struct_size >= offsetof(OBCParamApi, param_type) + sizeof(p.param_type);
    }
    uint32_t paramType(OBCClass cls, uint32_t index) const { return hasParamTypes() ? m_h.params().param_type(cls, index) : 0u; }
    // DATA version 3 (ABI 1.12, SKA§24): writer / structure registrations; false / no-op on an older host.
    bool hasFieldRegistration() const
    {
        const OBCDataApi *d = m_h.data();
        return d && d->version >= 3 && d->struct_size >= offsetof(OBCDataApi, unregister_field) + sizeof(d->unregister_field);
    }
    OBCResult registerField(std::string_view field, uint32_t flags = 0) const
    {
        return hasFieldRegistration() ? m_h.data()->register_field(m_c, obc::str(field), flags) : OBC_ERR_NOT_AVAILABLE;
    }
    void unregisterField(std::string_view field) const
    {
        if (hasFieldRegistration())
            m_h.data()->unregister_field(m_c, obc::str(field));
    }
    // DATA version 4 (ABI 1.15, SKA§27): the shared-memory maps; false / OBC_ERR_NOT_AVAILABLE on an older host.
    bool hasSharedMemory() const
    {
        const OBCDataApi *d = m_h.data();
        return d && d->version >= 4 && d->struct_size >= offsetof(OBCDataApi, shm_get) + sizeof(d->shm_get);
    }
    OBCResult shmSubscribe(uint32_t scope, std::string_view key) const
    {
        return hasSharedMemory() ? m_h.data()->shm_subscribe(m_c, scope, obc::str(key)) : OBC_ERR_NOT_AVAILABLE;
    }
    void shmUnsubscribeAll() const
    {
        if (hasSharedMemory())
            m_h.data()->shm_unsubscribe_all(m_c);
    }
    OBCResult shmSet(uint32_t scope, std::string_view key, std::string_view value) const
    {
        return hasSharedMemory() ? m_h.data()->shm_set(m_c, scope, obc::str(key), obc::str(value)) : OBC_ERR_NOT_AVAILABLE;
    }
    bool shmGet(uint32_t scope, std::string_view key, std::string_view *out) const
    {
        OBCStr v{nullptr, 0};
        if (!hasSharedMemory() || !m_h.data()->shm_get(m_c, scope, obc::str(key), &v))
            return false;
        *out = view(v);
        return true;
    }

    // The characters of a text (TEXT v2, ABI 1.2, SKA§14); false / 0 on an older host.
    bool hasCharFx() const
    {
        const OBCTextApi *t = m_h.text();
        return t && t->version >= 2 && t->struct_size >= offsetof(OBCTextApi, reset_char_fx) + sizeof(t->reset_char_fx);
    }
    uint32_t charCount(OBCNode n) const { return hasCharFx() ? m_h.text()->char_count(m_c, n) : 0; }
    bool charInfo(OBCNode n, uint32_t i, OBCCharInfo *out) const
    {
        if (!hasCharFx())
            return false;
        *out = OBCCharInfo{};
        out->struct_size = sizeof(OBCCharInfo);
        return m_h.text()->char_info(m_c, n, i, out) == OBC_OK;
    }
    bool charFx(OBCNode n, uint32_t i, OBCCharFx *out) const
    {
        if (!hasCharFx())
            return false;
        *out = OBCCharFx{};
        out->struct_size = sizeof(OBCCharFx);
        return m_h.text()->get_char_fx(m_c, n, i, out) == OBC_OK;
    }
    OBCResult setCharFx(OBCNode n, uint32_t i, const OBCCharFx &fx) const
    {
        return hasCharFx() ? m_h.text()->set_char_fx(m_c, n, i, &fx) : OBC_ERR_NOT_AVAILABLE;
    }
    void resetCharFx(OBCNode n) const
    {
        if (hasCharFx())
            m_h.text()->reset_char_fx(m_c, n);
    }

    // Diagnostics, time.
    void approximate(std::string_view reason) const { m_h.core().approximate(m_c, obc::str(reason)); }
    void warn(std::string_view warning) const { m_h.core().warn(m_c, obc::str(warning)); }
    void fail(std::string_view message) const { m_h.core().fail(m_c, obc::str(message)); }
    void log(uint32_t level, std::string_view message) const { m_h.core().log(m_c, level, obc::str(message)); }
    double stageTime() const { return m_h.anim() ? m_h.anim()->stage_time(m_c) : 0.0; }
    // ANIM v2 (ABI 1.4, SKA§16): the host's wall clock and a civil time; false / 0 on an older host.
    bool hasWallClock() const
    {
        const OBCAnimApi *a = m_h.anim();
        return a && a->version >= 2 && a->struct_size >= offsetof(OBCAnimApi, local_time) + sizeof(a->local_time);
    }
    int64_t wallClockNs() const { return hasWallClock() ? m_h.anim()->wall_clock_ns(m_c) : 0; }
    bool localTime(int64_t unixNs, std::string_view zone, OBCLocalTime *out) const
    {
        if (!hasWallClock())
            return false;
        *out = OBCLocalTime{};
        out->struct_size = sizeof(OBCLocalTime);
        return m_h.anim()->local_time(m_c, unixNs, obc::str(zone), out) == OBC_OK;
    }
    OBCImage resolveImage(std::string_view reference) const
    {
        return m_h.assets() ? m_h.assets()->resolve_image(m_c, obc::str(reference)) : OBCImage{0};
    }

private:
    OBCCtx *m_c;
    const Host &m_h;
};

// --- the class base -------------------------------------------------------------------------

namespace detail {

template<typename, typename = void> struct HasOnLoad : std::false_type {};
template<typename T> struct HasOnLoad<T, std::void_t<decltype(std::declval<T &>().onLoad(std::declval<Context &>()))>> : std::true_type {};
template<typename, typename = void> struct HasOnParamChanged : std::false_type {};
template<typename T>
struct HasOnParamChanged<T, std::void_t<decltype(std::declval<T &>().onParamChanged(std::declval<Context &>(), uint32_t()))>> : std::true_type {};
template<typename, typename = void> struct HasOnButton : std::false_type {};
template<typename T>
struct HasOnButton<T, std::void_t<decltype(std::declval<T &>().onButton(std::declval<Context &>(), uint32_t()))>> : std::true_type {};
template<typename, typename = void> struct HasSimulate : std::false_type {};
template<typename T>
struct HasSimulate<T, std::void_t<decltype(std::declval<T &>().simulate(std::declval<Context &>(), std::declval<const OBCSimStep &>()))>> : std::true_type {};
template<typename, typename = void> struct HasExecute : std::false_type {};
template<typename T> struct HasExecute<T, std::void_t<decltype(std::declval<T &>().execute(std::declval<Context &>()))>> : std::true_type {};
template<typename, typename = void> struct HasShade : std::false_type {};
template<typename T>
struct HasShade<T, std::void_t<decltype(std::declval<const T &>().shade(std::declval<Context &>(), std::declval<OBCStageParams &>()))>>
    : std::true_type {};
template<typename, typename = void> struct HasAdjustMatrix : std::false_type {};
template<typename T>
struct HasAdjustMatrix<T, std::void_t<decltype(std::declval<const T &>().adjustMatrix(std::declval<Context &>(), OBCNode(), std::declval<OBCMat4 &>()))>>
    : std::true_type {};
template<typename, typename = void> struct HasAdjustAlpha : std::false_type {};
template<typename T>
struct HasAdjustAlpha<T, std::void_t<decltype(std::declval<const T &>().adjustAlpha(std::declval<Context &>(), OBCNode(), std::declval<double &>()))>>
    : std::true_type {};
template<typename, typename = void> struct HasGuiStatus : std::false_type {};
template<typename T>
struct HasGuiStatus<T, std::void_t<decltype(std::declval<T &>().guiStatus(std::declval<Context &>(), static_cast<OBCGuiFlags *>(nullptr)))>>
    : std::true_type {};
template<typename, typename = void> struct HasSceneEvent : std::false_type {};
template<typename T>
struct HasSceneEvent<T, std::void_t<decltype(std::declval<T &>().onSceneEvent(std::declval<Context &>(), uint32_t()))>> : std::true_type {};
template<typename, typename = void> struct HasOnData : std::false_type {};
template<typename T>
struct HasOnData<T, std::void_t<decltype(std::declval<T &>().onData(std::declval<Context &>(), std::string_view(), std::string_view(), uint32_t()))>>
    : std::true_type {};
template<typename, typename = void> struct HasAdjustColor : std::false_type {};
template<typename T>
struct HasAdjustColor<T, std::void_t<decltype(std::declval<const T &>().adjustColor(std::declval<Context &>(), OBCNode(), std::declval<OBCColor &>()))>>
    : std::true_type {};
template<typename, typename = void> struct HasAdjustTexture : std::false_type {};
template<typename T>
struct HasAdjustTexture<T, std::void_t<decltype(std::declval<const T &>().adjustTexture(std::declval<Context &>(), OBCNode(), static_cast<double *>(nullptr)))>>
    : std::true_type {};
template<typename, typename = void> struct HasBuild : std::false_type {};
template<typename T>
struct HasBuild<T, std::void_t<decltype(T::build(std::declval<const Params &>(), std::declval<MeshBuilder &>()))>> : std::true_type {};
// An impure geometry (no OBC_CLASS_PURE_GEOMETRY): build with the scene context (container
// references, images). The context is empty for a pure class.
template<typename, typename = void> struct HasBuildCtx : std::false_type {};
template<typename T>
struct HasBuildCtx<T, std::void_t<decltype(T::build(std::declval<const Params &>(), std::declval<MeshBuilder &>(), std::declval<Context &>()))>>
    : std::true_type {};

// The optional box of a geometry (OBCCallbacks.bounding_box, SKA§7): `static bool
// boundingBox(const Params &, OBCBox &)`; false = the box of the built mesh.
template<typename, typename = void> struct HasBoundingBox : std::false_type {};
template<typename T>
struct HasBoundingBox<T, std::void_t<decltype(T::boundingBox(std::declval<const Params &>(), std::declval<OBCBox &>()))>> : std::true_type {};

inline void failMessage(OBCCtx *ctx, const char *what)
{
    if (ctx)
        Host::get().core().fail(ctx, str(what ? what : "unknown exception"));
    else
        Host::get().core().log(nullptr, OBC_LOG_ERROR, str(what ? what : "unknown exception"));
}

// Every thunk is noexcept: exceptions end in the barrier (SK§7.4.1).
#define OBC_DETAIL_BARRIER(ctx, body)                                                                                  \
    try {                                                                                                              \
        body                                                                                                           \
    } catch (const std::exception &e) {                                                                                \
        ::obc::detail::failMessage(ctx, e.what());                                                                     \
        return OBC_ERR_EXCEPTION;                                                                                      \
    } catch (...) {                                                                                                    \
        ::obc::detail::failMessage(ctx, "unknown exception");                                                          \
        return OBC_ERR_EXCEPTION;                                                                                      \
    }

template<typename T> struct Thunks {
    static void *create(OBCCtx *ctx) noexcept
    {
        try {
            return new T();
        } catch (const std::exception &e) {
            failMessage(ctx, e.what());
        } catch (...) {
            failMessage(ctx, "unknown exception");
        }
        return nullptr;
    }
    static void destroy(void *self) noexcept { delete static_cast<T *>(self); }
    static OBCResult onLoad(OBCCtx *ctx, void *self) noexcept
    {
        OBC_DETAIL_BARRIER(ctx, {
            Context c(ctx);
            return invoke([&] { return static_cast<T *>(self)->onLoad(c); });
        })
    }
    static OBCResult onParamChanged(OBCCtx *ctx, void *self, uint32_t i) noexcept
    {
        OBC_DETAIL_BARRIER(ctx, {
            Context c(ctx);
            return invoke([&] { return static_cast<T *>(self)->onParamChanged(c, i); });
        })
    }
    static OBCResult onButton(OBCCtx *ctx, void *self, uint32_t i) noexcept
    {
        OBC_DETAIL_BARRIER(ctx, {
            Context c(ctx);
            return invoke([&] { return static_cast<T *>(self)->onButton(c, i); });
        })
    }
    static OBCResult simulate(OBCCtx *ctx, void *self, const OBCSimStep *s) noexcept
    {
        OBC_DETAIL_BARRIER(ctx, {
            Context c(ctx);
            return invoke([&] { return static_cast<T *>(self)->simulate(c, *s); });
        })
    }
    static OBCResult execute(OBCCtx *ctx, void *self) noexcept
    {
        OBC_DETAIL_BARRIER(ctx, {
            Context c(ctx);
            return invoke([&] { return static_cast<T *>(self)->execute(c); });
        })
    }
    static OBCResult onSceneEvent(OBCCtx *ctx, void *self, uint32_t event) noexcept
    {
        OBC_DETAIL_BARRIER(ctx, {
            Context c(ctx);
            return invoke([&] { return static_cast<T *>(self)->onSceneEvent(c, event); });
        })
    }
    static void adjustTexture(OBCCtx *ctx, const void *self, OBCNode owner, double *affine) noexcept
    {
        try {
            Context c(ctx);
            static_cast<const T *>(self)->adjustTexture(c, owner, affine);
        } catch (const std::exception &e) {
            failMessage(ctx, e.what());
        } catch (...) {
            failMessage(ctx, "unknown exception");
        }
    }
    static OBCResult onData(OBCCtx *ctx, void *self, OBCStr field, OBCStr value, uint32_t flags) noexcept
    {
        OBC_DETAIL_BARRIER(ctx, {
            Context c(ctx);
            return invoke([&] { return static_cast<T *>(self)->onData(c, view(field), view(value), flags); });
        })
    }
    static void guiStatus(OBCCtx *ctx, void *self, OBCGuiFlags *flags) noexcept
    {
        try {
            Context c(ctx);
            static_cast<T *>(self)->guiStatus(c, flags);
        } catch (...) {
        }
    }
    static obc_bool shade(OBCCtx *ctx, const void *self, OBCStageParams *out) noexcept
    {
        try {
            Context c(ctx);
            return static_cast<const T *>(self)->shade(c, *out) ? 1 : 0;
        } catch (const std::exception &e) {
            failMessage(ctx, e.what());
        } catch (...) {
            failMessage(ctx, "unknown exception");
        }
        return 0;
    }
    static void adjustMatrix(OBCCtx *ctx, const void *self, OBCNode owner, OBCMat4 *local) noexcept
    {
        try {
            Context c(ctx);
            static_cast<const T *>(self)->adjustMatrix(c, owner, *local);
        } catch (...) {
        }
    }
    static void adjustAlpha(OBCCtx *ctx, const void *self, OBCNode owner, double *alpha) noexcept
    {
        try {
            Context c(ctx);
            static_cast<const T *>(self)->adjustAlpha(c, owner, *alpha);
        } catch (...) {
        }
    }
    static void adjustColor(OBCCtx *ctx, const void *self, OBCNode owner, OBCColor *color) noexcept
    {
        try {
            Context c(ctx);
            static_cast<const T *>(self)->adjustColor(c, owner, *color);
        } catch (...) {
        }
    }
    static obc_bool boundingBox(const OBCGeomInput *in, OBCBox *out) noexcept
    {
        try {
            const Params p(in->params);
            return T::boundingBox(p, *out) ? 1 : 0;
        } catch (...) {
        }
        return 0;
    }
    static OBCResult build(const OBCGeomInput *in, OBCMeshBuilder *out) noexcept
    {
        OBC_DETAIL_BARRIER(in->ctx, {
            const Params p(in->params);
            MeshBuilder m(out);
            return invoke([&] { return T::build(p, m); });
        })
    }
    static OBCResult buildCtx(const OBCGeomInput *in, OBCMeshBuilder *out) noexcept
    {
        OBC_DETAIL_BARRIER(in->ctx, {
            const Params p(in->params);
            MeshBuilder m(out);
            Context c(in->ctx);
            return invoke([&] { return T::build(p, m, c); });
        })
    }

    template<typename F> static OBCResult invoke(F &&f)
    {
        if constexpr (std::is_void_v<decltype(f())>) {
            f();
            return OBC_OK;
        } else {
            return f();
        }
    }
};

} // namespace detail

// The callback table of a class, with thunks for the members it defines.
template<typename T> const OBCCallbacks &callbacksOf()
{
    static const OBCCallbacks cb = [] {
        using Th = detail::Thunks<T>;
        OBCCallbacks c{};
        c.struct_size = sizeof c;
        c.create = &Th::create;
        c.destroy = &Th::destroy;
        if constexpr (detail::HasOnLoad<T>::value)
            c.on_load = &Th::onLoad;
        if constexpr (detail::HasOnParamChanged<T>::value)
            c.on_param_changed = &Th::onParamChanged;
        if constexpr (detail::HasOnButton<T>::value)
            c.on_button = &Th::onButton;
        if constexpr (detail::HasExecute<T>::value)
            c.execute = &Th::execute;
        if constexpr (detail::HasSceneEvent<T>::value)
            c.on_scene_event = &Th::onSceneEvent;
        if constexpr (detail::HasGuiStatus<T>::value)
            c.gui_status = &Th::guiStatus;
        if constexpr (detail::HasShade<T>::value)
            c.shade = &Th::shade;
        if constexpr (detail::HasAdjustMatrix<T>::value)
            c.adjust_matrix = &Th::adjustMatrix;
        if constexpr (detail::HasAdjustAlpha<T>::value)
            c.adjust_alpha = &Th::adjustAlpha;
        if constexpr (detail::HasBuild<T>::value)
            c.build_geometry = &Th::build;
        else if constexpr (detail::HasBuildCtx<T>::value)
            c.build_geometry = &Th::buildCtx;
        if constexpr (detail::HasBoundingBox<T>::value)
            c.bounding_box = &Th::boundingBox;
        if constexpr (detail::HasOnData<T>::value)
            c.on_data = &Th::onData;
        if constexpr (detail::HasAdjustTexture<T>::value)
            c.adjust_texture = &Th::adjustTexture;
        if constexpr (detail::HasAdjustColor<T>::value)
            c.adjust_color = &Th::adjustColor;
        if constexpr (detail::HasSimulate<T>::value)
            c.simulate = &Th::simulate;
        return c;
    }();
    return cb;
}

// CRTP bases: a class derives from one of them, defines `static ClassSpec spec()`,
// `static const ParamList &params()` and the callbacks it implements.
template<typename Derived> class Plugin
{
};
template<typename Derived> class GeometryPlugin
{
};

// Registers one class with the registrar (module init).
template<typename T> OBCResult registerClass(const OBCRegistrar *reg)
{
    static const ClassSpec spec = T::spec();
    static const ParamList &params = T::params();
    static OBCClassDesc desc{};
    desc.struct_size = sizeof desc;
    desc.kind = spec.kind;
    desc.name = str(spec.name);
    desc.display_name = str(spec.displayName);
    desc.folder = str(spec.folder);
    desc.engines_listed = spec.enginesListed;
    desc.engines_effective = spec.enginesEffective;
    desc.class_version = spec.version;
    desc.flags = spec.flags;
    desc.params = params.data();
    desc.param_count = params.size();
    desc.info = str(spec.info);
    desc.icon = str(spec.icon);
    desc.callbacks = &callbacksOf<T>();
    OBCClass cls{0};
    const OBCResult r = reg->add_class(reg, &desc, &cls);
    if (r == OBC_OK && spec.stage && *spec.stage && Host::get().stage())
        Host::get().stage()->register_stage(cls, str(spec.stage));
    return r;
}

namespace detail {
template<typename... Classes> OBCResult initModule(const OBCHost *host, const OBCRegistrar *reg, const char *id, uint32_t version,
                                                    const char *description)
{
    if (!Host::get().init(host)) {
        reg->fail(reg, str("a required host interface is missing"));
        return OBC_ERR_NOT_AVAILABLE;
    }
    OBCModuleInfo info{};
    info.struct_size = sizeof info;
    info.id = str(id);
    info.version = version;
    info.description = str(description);
    if (reg->module(reg, &info) != OBC_OK)
        return OBC_ERR_GENERIC;
    try {
        (registerClass<Classes>(reg), ...); // a refused class is reported by the host; the others still load
    } catch (const std::exception &e) {
        reg->fail(reg, str(e.what()));
        return OBC_ERR_EXCEPTION;
    }
    return OBC_OK;
}
} // namespace detail

} // namespace obc

// Defines the three entry points of a module with the given classes.
#define OBC_PLUGIN_MODULE(id, version, description, ...)                                                               \
    extern "C" OBC_PLUGIN_EXPORT uint32_t obc_plugin_abi(void)                                                         \
    {                                                                                                                  \
        return OBC_ABI_VERSION(OBC_PLUGIN_ABI_MAJOR, OBC_PLUGIN_ABI_MINOR);                                            \
    }                                                                                                                  \
    extern "C" OBC_PLUGIN_EXPORT OBCResult obc_plugin_init(const OBCHost *host, const OBCRegistrar *reg)               \
    {                                                                                                                  \
        return ::obc::detail::initModule<__VA_ARGS__>(host, reg, id, version, description);                           \
    }                                                                                                                  \
    extern "C" OBC_PLUGIN_EXPORT void obc_plugin_exit(void) {}
