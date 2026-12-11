// The interpreter side of the native views (specs/native/view.md NV§n): the
// ViewHost a SceneView calls back into, CPU picking and unprojection on the
// interpreter's mirror (NF§2.4), and the frame placement of NV§2.
#pragma once

#include "Interpreter.h"
#include "ViewFeed.h"

#include "render/RenderMath.h"

#include <QPointF>
#include <QSize>

namespace obc::render {
struct CameraParams;
} // namespace obc::render

namespace obc::native {

// A view pixel (device pixels, origin top-left) as normalised device
// coordinates of the output frame: V4 frames are letterboxed 16:9 and centred,
// V3 frames stretch over the view (NV§2 "Frame placement").
bool viewPixelToNdc(QPointF pixel, QSize view, QSize output, bool v4, double ndc[2]);
// The world-space ray through a view pixel.
bool viewRay(const render::CameraParams &camera, QPointF pixel, QSize view, QSize output, bool v4, render::Vec3d *origin,
             render::Vec3d *direction);

// The front-most pickable container under the pixel of the scene shown in
// view `v` (NV§4.1), 0 = none.
Handle pickContainer(Runtime &rt, Scene &s, const Runtime::View &v, QPointF pixel);
// The point on the z = 0 plane under the pixel (T§5.4).
bool unprojectZ0(Runtime &rt, Scene &s, const Runtime::View &v, QPointF pixel, double out[3]);

class NativeViewHost : public ViewHost
{
public:
    NativeViewHost(Interpreter &in, int number, ClientContext *client);

    QString editorLocation() const override;
    QString execute(const QString &command, bool *error = nullptr) override;
    void broadcast(const QString &payload) override;
    qint64 pick(QPointF devicePixel, QSize viewPixels) override;
    bool unproject(QPointF devicePixel, QSize viewPixels, double out[3]) override;
    bool camera(render::CameraParams *out) override;
    bool worldMatrix(qint64 container, double out[16]) override;
    bool parentWorldMatrix(qint64 container, double out[16]) override;
    bool boundingBox(qint64 container, double min[3], double max[3]) override;
    bool sceneBounds(bool withCameras, double min[3], double max[3]) override;
    bool isLocked(qint64 container) override;
    QString containerLocation(qint64 container) const override;
    void setViewStatus(const QString &text) override;
    void viewResized(QSize devicePixels) override;

    void setClient(ClientContext *client) { m_client = client; }

private:
    Runtime::View *view() const;
    Scene *shown() const;

    Interpreter &m_in;
    int m_number = 1;
    ClientContext *m_client = nullptr;
    ClientContext m_own; // used when the backend did not give its client
};

} // namespace obc::native
