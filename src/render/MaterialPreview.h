// The preview of a V4 material definition (render/mt.md, cited PMT§n): an
// ordinary V4 render of a fixed scene — a unit sphere seen from +z at 3.2
// with a vertical field of view of 42.2°, the default environment (rotation
// 0, intensity 100), one white directional light from the upper right and
// the default colour pipeline — composed over #35383D, or over the size/8
// checkerboard when the material is drawn in the transparent pass (PMT§1).
//
// MaterialPreviewRenderer draws it with the scene shaders (SceneRenderer) on
// a QRhi of its own on a worker thread, so a preview never shares a context
// or a thread with the program output (PMT§5.1).
#pragma once

#include "SceneEvaluator.h"

#include <QImage>
#include <QSize>
#include <QString>

#include <optional>

namespace obc::render {

namespace preview {

// PMT§1.1–1.3 (radius and camera [V]/[I fitted], light [I fitted]).
constexpr double RadiusOverMinSize = 0.4265;
constexpr double CameraDistance = 3.2;
constexpr double VerticalFovDeg = 42.2;
constexpr double LightElevationDeg = 36, LightAzimuthDeg = 42;
constexpr int Background[3] = {53, 56, 61};

// The direction towards the light (az from +z towards +x).
Vec3d towardsLight();
// The vertical field of view at w × h: fixed for landscape frames (the
// sphere keeps 0.4265·h), widened for portrait ones so it keeps 0.4265·w.
double verticalFov(int w, int h);
// The unit sphere with the PMT§1.2 longitude / latitude UVs (mesh v from the
// bottom, as the scene meshes; the image's top row at the north pole).
std::shared_ptr<const Mesh> sphere();

// The material as one draw item (`transparent` per the renderer's rule,
// R4M§6; the emissive map is left out until PMT-Q1 is settled).
DrawItem item(const MaterialInfo &material, const std::optional<TextureInfo> &texture, const V4Maps &maps);
// The whole preview scene at w × h (environment prepared, waited for).
EvaluatedScene scene(const DrawItem &item, QSize size);

// The background pixel (x, y) at width w as 8-bit RGB: flat #35383D, or the
// checkerboard of w/8 cells, black at (0, 0) (PMT§1.5).
QRgb backgroundPixel(int x, int y, int w, bool checker);
// The 8-bit code of a linear value: quantised to 8-bit linear first, then
// encoded ^(1/2.2) — the replies hold only the codes 0, 20, 28, 34, 39 … of
// linear 0, 1/255, 2/255 … in their dark parts (ref/pbr_tc, pbr_tao) [I].
int encode8(double linear);
// The renderer's encoded premultiplied RGBA (linear alpha) composed over the
// background in linear space and encoded again: the RGB preview.
QImage compose(const QImage &encodedPremultiplied, bool checker);

} // namespace preview

class MaterialPreviewRenderer
{
public:
    // Process-wide switch: the OBC Renderer turns the GPU previews on at
    // start (it has a QGuiApplication); off, render() answers nothing and
    // the callers use the CPU fallback. OBC_THUMBNAIL_GPU=0 keeps it off.
    static void setEnabled(bool on);
    static bool enabled();
    // Renders on the worker (created on first use) and waits for it; the
    // calling thread must not be the worker. Null when no backend could be
    // created (error set) or the worker did not answer in time.
    static std::optional<QImage> render(const DrawItem &item, QSize size, QString *error = nullptr);
    // The backend name once the worker has made its QRhi ("" before / none).
    static QString backendName();
    // Renders done on the GPU (tests).
    static int rendered();
};

} // namespace obc::render
