#include "RealFxParams.h"

#include <cmath>
#include <string>

namespace obc::rfx {

namespace {

using K = FieldKind;

template <typename T>
ParamRef ref(const char *name, K kind, T *field)
{
    return ParamRef{name, kind, static_cast<void *>(field)};
}
ParamRef none(const char *name, K kind) { return ParamRef{name, kind, nullptr}; }

uint8_t packFlags(bool f1, bool f2, bool f3, bool f4, bool f5, bool f6, bool f7, bool f8)
{
    return uint8_t((f1 ? 1 : 0) | (f2 ? 2 : 0) | (f3 ? 4 : 0) | (f4 ? 8 : 0) | (f5 ? 16 : 0) | (f6 ? 32 : 0)
                   | (f7 ? 64 : 0) | (f8 ? 128 : 0));
}

} // namespace

uint8_t ColliderTgtParams::mask() const { return packFlags(Flag1, Flag2, Flag3, Flag4, Flag5, Flag6, Flag7, Flag8); }
uint8_t ColliderSrcParams::mask() const { return packFlags(Flag1, Flag2, Flag3, Flag4, Flag5, Flag6, Flag7, Flag8); }

// PRT§2.1, the 66 entries in descriptor order.
size_t smokeParamCount() { return 66; }
ParamRef smokeParam(SmokeParams &p, size_t i)
{
    switch (i) {
    case 0: return ref("number_of_particles", K::Int, &p.number_of_particles);
    case 1: return ref("birth_rate", K::Float, &p.birth_rate);
    case 2: return ref("size_birth_x", K::Float, &p.size_birth_x);
    case 3: return ref("size_death_x", K::Float, &p.size_death_x);
    case 4: return ref("size_birth_y", K::Float, &p.size_birth_y);
    case 5: return ref("size_death_y", K::Float, &p.size_death_y);
    case 6: return ref("size_lock", K::Bool, &p.size_lock);
    case 7: return ref("rot_start", K::Float, &p.rot_start);
    case 8: return ref("rot_start_spread", K::Float, &p.rot_start_spread);
    case 9: return ref("rot_change", K::Float, &p.rot_change);
    case 10: return ref("rot_change_spread", K::Float, &p.rot_change_spread);
    case 11: return ref("rot_follow_path", K::Bool, &p.rot_follow_path);
    case 12: return ref("alpha_curve", K::String, &p.alpha_curve);
    case 13: return ref("color", K::String, &p.color);
    case 14: return ref("life_time", K::Float, &p.life_time);
    case 15: return ref("life_time_spread", K::Float, &p.life_time_spread);
    case 16: return ref("spawn_type", K::Radio, &p.spawn_type);
    case 17: return ref("spawn_range_x", K::Float, &p.spawn_range_x);
    case 18: return ref("spawn_range_y", K::Float, &p.spawn_range_y);
    case 19: return ref("spawn_range_z", K::Float, &p.spawn_range_z);
    case 20: return ref("spawn_offset", K::Float, &p.spawn_offset);
    case 21: return ref("opening_angle_x", K::Float, &p.opening_angle_x);
    case 22: return ref("opening_angle_z", K::Float, &p.opening_angle_z);
    case 23: return ref("opening_angle_twist", K::Float, &p.opening_angle_twist);
    case 24: return ref("opening_angle_lock", K::Bool, &p.opening_angle_lock);
    case 25: return ref("initial_speed", K::Float, &p.initial_speed);
    case 26: return ref("initial_speed_spread", K::Float, &p.initial_speed_spread);
    case 27: return ref("initial_rot_x", K::Float, &p.initial_rot_x);
    case 28: return ref("initial_rot_z", K::Float, &p.initial_rot_z);
    case 29: return ref("initial_align_to_spawn_center", K::Bool, &p.initial_align_to_spawn_center);
    case 30: return ref("gravity", K::Float, &p.gravity);
    case 31: return ref("turbulence_x", K::Float, &p.turbulence_x);
    case 32: return ref("turbulence_y", K::Float, &p.turbulence_y);
    case 33: return ref("turbulence_z", K::Float, &p.turbulence_z);
    case 34: return ref("wind_force", K::Float, &p.wind_force);
    case 35: return ref("wind_rot_x", K::Float, &p.wind_rot_x);
    case 36: return ref("wind_rot_z", K::Float, &p.wind_rot_z);
    case 37: return ref("air_resistance", K::Float, &p.air_resistance);
    case 38: return ref("reference", K::Radio, &p.reference);
    case 39: return ref("billboard", K::Radio, &p.billboard);
    case 40: return ref("show_forces", K::Bool, &p.show_forces);
    case 41: return ref("sort", K::Bool, &p.sort);
    case 42: return ref("disable_depth", K::Bool, &p.disable_depth);
    case 43: return ref("use_array", K::Bool, &p.use_array);
    case 44: return ref("freeze_motion", K::Bool, &p.freeze_motion);
    case 45: return none("return_value", K::Unmodelled);
    case 46: return none("spawn_cont_name", K::Container);
    case 47: return ref("spawn_cont_ref_plane", K::Radio, &p.spawn_cont_ref_plane);
    case 48: return ref("spawn_cont_coord", K::Radio, &p.spawn_cont_coord);
    case 49: return ref("life_time_scale", K::Float, &p.life_time_scale);
    case 50: return ref("size_birth_spread_x", K::Float, &p.size_birth_spread_x);
    case 51: return ref("size_birth_spread_y", K::Float, &p.size_birth_spread_y);
    case 52: return ref("size_death_spread_x", K::Float, &p.size_death_spread_x);
    case 53: return ref("size_death_spread_y", K::Float, &p.size_death_spread_y);
    case 54: return none("wind_image", K::Image);
    case 55: return ref("wind_image_range_x", K::Float, &p.wind_image_range_x);
    case 56: return ref("wind_image_range_y", K::Float, &p.wind_image_range_y);
    case 57: return ref("use_wind_image", K::Bool, &p.use_wind_image);
    case 58: return none("spawn_image", K::Image);
    case 59: return ref("spawn_image_bool", K::Bool, &p.spawn_image_bool);
    case 60: return ref("preroll_fields", K::Int, &p.preroll_fields);
    case 61: return ref("ParticlePlane", K::Radio, &p.ParticlePlane);
    case 62: return ref("NormSpeed", K::Float, &p.NormSpeed);
    case 63: return ref("NormSize", K::Float, &p.NormSize);
    case 64: return none("reset", K::PushButton);
    case 65: return none("build_alpha", K::PushButton);
    default: return none("", K::Unmodelled);
    }
}

size_t turbParamCount() { return 4; }
ParamRef turbParam(TurbParams &p, size_t i)
{
    switch (i) {
    case 0: return ref("Amount", K::Float, &p.Amount);
    case 1: return ref("Inertia", K::Float, &p.Inertia);
    case 2: return ref("Wavelength", K::Float, &p.Wavelength);
    case 3: return ref("UpdateRate", K::Float, &p.UpdateRate);
    default: return none("", K::Unmodelled);
    }
}

size_t vortexParamCount() { return 7; }
ParamRef vortexParam(VortexParams &p, size_t i)
{
    switch (i) {
    case 0: return ref("Amount", K::Float, &p.Amount);
    case 1: return ref("Inertia", K::Float, &p.Inertia);
    case 2: return ref("CenterX", K::Float, &p.CenterX);
    case 3: return ref("CenterY", K::Float, &p.CenterY);
    case 4: return ref("CenterZ", K::Float, &p.CenterZ);
    case 5: return ref("RotX", K::Float, &p.RotX);
    case 6: return ref("RotY", K::Float, &p.RotY);
    default: return none("", K::Unmodelled);
    }
}

size_t magnetParamCount() { return 6; }
ParamRef magnetParam(MagnetParams &p, size_t i)
{
    switch (i) {
    case 0: return ref("Amount", K::Float, &p.Amount);
    case 1: return ref("CenterX", K::Float, &p.CenterX);
    case 2: return ref("CenterY", K::Float, &p.CenterY);
    case 3: return ref("CenterZ", K::Float, &p.CenterZ);
    case 4: return ref("PowerLaw", K::Float, &p.PowerLaw);
    case 5: return ref("MinClamp", K::Float, &p.MinClamp);
    default: return none("", K::Unmodelled);
    }
}

size_t latLongParamCount() { return 11; }
ParamRef latLongParam(LatLongParams &p, size_t i)
{
    switch (i) {
    case 0: return ref("Radius", K::Float, &p.Radius);
    case 1: return ref("SpawnLong0", K::Float, &p.SpawnLong0);
    case 2: return ref("SpawnLong1", K::Float, &p.SpawnLong1);
    case 3: return ref("SpawnLat0", K::Float, &p.SpawnLat0);
    case 4: return ref("SpawnLat1", K::Float, &p.SpawnLat1);
    case 5: return ref("UpdateFromGlobe", K::Bool, &p.UpdateFromGlobe);
    case 6: return ref("SpawnAlt0", K::Float, &p.SpawnAlt0);
    case 7: return ref("SpawnAlt1", K::Float, &p.SpawnAlt1);
    case 8: return ref("Orientation", K::Radio, &p.Orientation);
    case 9: return ref("TrimRadius", K::Float, &p.TrimRadius);
    case 10: return ref("NormSize", K::Bool, &p.NormSize);
    default: return none("", K::Unmodelled);
    }
}

size_t colliderTgtParamCount() { return 11; }
ParamRef colliderTgtParam(ColliderTgtParams &p, size_t i)
{
    switch (i) {
    case 0: return ref("Flag1", K::Bool, &p.Flag1);
    case 1: return ref("Flag2", K::Bool, &p.Flag2);
    case 2: return ref("Flag3", K::Bool, &p.Flag3);
    case 3: return ref("Flag4", K::Bool, &p.Flag4);
    case 4: return ref("Flag5", K::Bool, &p.Flag5);
    case 5: return ref("Flag6", K::Bool, &p.Flag6);
    case 6: return ref("Flag7", K::Bool, &p.Flag7);
    case 7: return ref("Flag8", K::Bool, &p.Flag8);
    case 8: return ref("IsBounce", K::Bool, &p.IsBounce);
    case 9: return ref("ProximityFade", K::Bool, &p.ProximityFade);
    case 10: return ref("FadeRange", K::Float, &p.FadeRange);
    default: return none("", K::Unmodelled);
    }
}

size_t colliderSrcParamCount() { return 11; }
ParamRef colliderSrcParam(ColliderSrcParams &p, size_t i)
{
    switch (i) {
    case 0: return ref("ObjectType", K::Radio, &p.ObjectType);
    case 1: return ref("Bounce", K::Float, &p.Bounce);
    case 2: return ref("Random", K::Float, &p.Random);
    case 3: return ref("Flag1", K::Bool, &p.Flag1);
    case 4: return ref("Flag2", K::Bool, &p.Flag2);
    case 5: return ref("Flag3", K::Bool, &p.Flag3);
    case 6: return ref("Flag4", K::Bool, &p.Flag4);
    case 7: return ref("Flag5", K::Bool, &p.Flag5);
    case 8: return ref("Flag6", K::Bool, &p.Flag6);
    case 9: return ref("Flag7", K::Bool, &p.Flag7);
    case 10: return ref("Flag8", K::Bool, &p.Flag8);
    default: return none("", K::Unmodelled);
    }
}

size_t collisionManagerParamCount() { return 2; }
ParamRef collisionManagerParam(CollisionManagerParams &p, size_t i)
{
    switch (i) {
    case 0: return ref("Spheres", K::Int, &p.Spheres);
    case 1: return ref("Boxes", K::Int, &p.Boxes);
    default: return none("", K::Unmodelled);
    }
}

bool assign(const ParamRef &r, double value)
{
    if (!r.field || !std::isfinite(value))
        return false;
    switch (r.kind) {
    case K::Int:
    case K::Radio: *static_cast<int *>(r.field) = int(value); return true;
    case K::Float: *static_cast<double *>(r.field) = value; return true;
    case K::Bool: *static_cast<bool *>(r.field) = value == 1.0; return true;
    default: return false;
    }
}

bool assign(const ParamRef &r, std::string_view text)
{
    if (!r.field || r.kind != K::String)
        return false;
    *static_cast<std::string *>(r.field) = std::string(text);
    return true;
}

bool setSmoke(SmokeParams &p, std::string_view name, double value)
{
    for (size_t i = 0; i < smokeParamCount(); ++i) {
        const ParamRef r = smokeParam(p, i);
        if (name == r.name)
            return assign(r, value);
    }
    return false;
}

bool setSmoke(SmokeParams &p, std::string_view name, std::string_view text)
{
    for (size_t i = 0; i < smokeParamCount(); ++i) {
        const ParamRef r = smokeParam(p, i);
        if (name == r.name)
            return assign(r, text);
    }
    return false;
}

} // namespace obc::rfx
