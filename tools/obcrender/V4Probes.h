// The R2 lab vectors of specs/render/v4/vectors (v4/testing.md R4X§1, §5):
// every experiment of recipes.json is rebuilt by replaying its command list
// through the native backend's interpreter, each shot rendered offscreen at
// 1920 × 1080, box-averaged to 960 × 540 and compared with the reference
// frame under the R4X§3.1 gate. Also the sphere fits of v4/materials.md R4M§1
// on ours and the reference. Used by `obcrender r2-probes` and tst_render_v4a.
#pragma once

#include "render/ImageDiff.h"
#include "render/RenderMath.h"

#include <QImage>
#include <QList>
#include <QString>
#include <QStringList>

#include <functional>
#include <memory>

namespace obc::render {
class OffscreenRenderer;
}

namespace obc::v4probes {

struct Shot {
    QString experiment; // "phong_diff"
    QString tag;        // "front"
    QString frameName;  // "phong_diff_front"
    QString framePath;  // the reference PNG
};

// The shots of recipes.json (every experiment, or those named in `experiments`).
QList<Shot> loadShots(const QString &vectorsDir, const QStringList &experiments = {}, QString *error = nullptr);

// The R2a families (README §6: phong_*, pbr_* except pbr_diel_ior*, tex_*
// except tex_env*, lights_plane_pt* / sp*, ptsp_*, phong2_*).
bool inR2aGate(const QString &frameName);
// The R2c families (README §6: ibl_def_*, ibl_mirror_*, tex_env*), gated with
// render::Gate::R2Ibl; the r = 1 metal (ibl_def_m_r100) with MAE ≤ 4 (R2-9).
bool inR2cGate(const QString &frameName);
// The R2d families (README §6: area_*, area_spec_*, lights_plane_ar*), gated
// with render::Gate::R2Area.
bool inR2dGate(const QString &frameName);
// The R2e frames (README §6: ssaossr_ao*, compared as AO ratio maps,
// render::compareAoRatio) and the frame each is divided by: ssaossr_off, or
// ssaossr_ao_noenv for ssaossr_ao_noenv_on (no environment: SSAO must change
// nothing). Empty for frames outside the gate.
QString r2eBaseFrame(const QString &frameName);

struct ShotResult {
    Shot shot;
    bool rendered = false;
    QString error;
    render::DiffMetrics metrics;
    QStringList approximations, warnings;
    QImage ours, reference, ids; // ours / reference at 960 × 540; ids at 1920 × 1080
};

// Replays one experiment (build list, then the shots cumulatively) and
// renders each shot; `each` is called per shot in order.
class Replay
{
public:
    Replay(const QString &vectorsDir, render::OffscreenRenderer &renderer);
    ~Replay();
    Replay(const Replay &) = delete;
    Replay &operator=(const Replay &) = delete;

    // Every shot of `experiment`, or only the tags listed.
    QList<ShotResult> run(const QString &experiment, const QStringList &tags = {}, QString *error = nullptr);

private:
    struct Private;
    std::unique_ptr<Private> d;
};

// Sphere fits (R4M§1): on a 960 × 540 frame, the linear value of every object
// pixel inside 0.92 × the radius against a model f(N, V, L) ≥ 0; returns the
// least-squares scale (c ≈ scale · f) and the relative rms residual.
struct SphereFit {
    double scale = 0, rms = 0;
    int pixels = 0;
};
using SphereModel = std::function<double(const render::Vec3d &N, const render::Vec3d &V, const render::Vec3d &L)>;
SphereFit fitSphere(const QImage &frame, render::Vec3d centreWorld, double radiusWorld, const render::Vec3d &L,
                    const render::Vec3d &camPos, const SphereModel &model, int channel = 1);
// Lab conventions (R4§1.2): 1.3037 px per unit at 960 × 540, the camera at (0 0 500).
constexpr double PxPerUnitHalf = 2.6074 / 2.0;

} // namespace obc::v4probes
