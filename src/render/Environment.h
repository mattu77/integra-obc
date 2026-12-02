// Image-based lighting of the V4 renderer (v4/ibl.md, cited R4E§n): the
// built-in default environment, prefiltered environment images, their GGX
// prefilter levels, SH9 irradiance and the split-sum DFG table. Everything
// here is CPU work done once per environment (cached by its source) and
// handed to the renderer as ready-to-upload data.
#pragma once

#include "RenderMath.h"

#include "codec/AssetId.h"

#include <QByteArray>
#include <QSize>
#include <QString>

#include <array>
#include <memory>
#include <vector>

namespace obc::render {

class AssetLibrary;

// A linear RGB latitude-longitude map in our convention (R4E§2, the mapping
// of default_env.pfm): texel (u, v) ↔ direction d with φ = atan2(d.x, d.z),
// u = (φ/2π + 0.5)·w, θ = acos(d.y), v = θ/π·h (v = 0 at the top row).
struct LatLongMap {
    int width = 0, height = 0;
    std::vector<float> rgb; // rows top-down
    bool isNull() const { return width <= 0 || height <= 0; }
    std::array<float, 3> bilinear(const Vec3d &dir) const;
};

// The environment prepared for the shader (R4E§3): GGX-prefiltered levels for
// roughness r = level / (Levels − 1) packed as horizontal bands into one
// RGBA16F atlas (each band with one wrap column on either side, so hardware
// bilinear filtering wraps in u), the SH9 irradiance and the identity the
// renderer caches its texture by.
struct PrefilteredEnvironment {
    static constexpr int Levels = 11;
    struct Band {
        int y = 0, width = 0, height = 0; // atlas row of the band's top, its size without the wrap columns
    };
    std::array<Band, Levels> bands;
    QSize atlasSize;
    QByteArray atlas; // RGBA16F texels, rows top-down
    // Irradiance coefficients Â_l·L_lm (Ramamoorthi–Hanrahan), real SH basis
    // in the order (0,0) (1,−1) (1,0) (1,1) (2,−2) (2,−1) (2,0) (2,1) (2,2)
    // over our direction (x, y, z): E(n) = Σ c_lm·Y_lm(n).
    std::array<std::array<float, 3>, 9> irradianceSh{};
    quint64 key = 0;  // unique per prepared environment
    QString source;   // "default" or the image's uuid

    // CPU references of what scene.frag computes (tests).
    std::array<double, 3> irradiance(const Vec3d &n) const;
    std::array<double, 3> prefiltered(const Vec3d &dir, double roughness) const;
};

// The built-in default environment ("blue sky", R4E§2): default_env.pfm
// shipped in the resources, prepared on a worker from the first call on;
// null while not ready unless `wait`.
std::shared_ptr<const PrefilteredEnvironment> defaultEnvironment(bool wait = true);

// An environment from a lat-long map in our convention.
std::shared_ptr<const PrefilteredEnvironment> prepareEnvironment(const LatLongMap &map, const QString &source);

// The environment of an image asset (R4E§4): of a prefiltered image (`pfem`)
// the largest stored MMLevel at most `maxWidth` wide, read as linear RGB8 in
// the image's own mapping u = fract(atan2(−x, z)/2π + 0.25), v = acos(y)/π;
// a plain picture the same way. Prepared on a worker, cached by uuid (the
// ImageEnvironmentCacheSize most recently used: the scene's and those of PBR
// ENVIRONMENT slots, R4M§2.1; one of 1024 texels' width holds an atlas of
// about 11 MB); null while not ready unless `wait`, and null with `error` set
// when the asset cannot be read.
constexpr int ImageEnvironmentCacheSize = 8;
std::shared_ptr<const PrefilteredEnvironment> environmentForImage(AssetLibrary &assets, const codec::AssetId &id, bool wait,
                                                                  QString *error = nullptr, int maxWidth = 1024);

// The split-sum DFG terms (R4E§3) on a size × size grid: texel (i, j) holds
// N·V = (i + 0.5)/size, roughness (j + 0.5)/size (so grazing N·V never
// reaches 0, where the masking term would darken a mirror's rim), RGBA16F
// with r = A, g = B.
constexpr int DfgSize = 64;
QByteArray dfgTable();
std::array<double, 2> dfg(double nv, double roughness, int samples = 1024);

// Measured diffuse IBL scale K_d (R4E§3, R2-9).
constexpr double DiffuseIblScale = 1.13;

} // namespace obc::render
